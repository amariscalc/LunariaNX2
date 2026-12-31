"""Resume un único arranque de Lunaria a partir de probe.log o check-launch.sh."""
import argparse
import re
from pathlib import Path

STEPS = (
    ("apple_oncreate_called", "entrada en Application.onCreate"),
    ("apple_created", "retorno de Application.onCreate"),
    ("launcher_oncreate_called", "entrada en MainActivity.onCreate"),
    ("launcher_created", "retorno de MainActivity.onCreate"),
    ("window_presented", "presentación de la ventana"),
)


def diagnose(lines):
    fields = {}
    provider = ""
    pending = ""
    last_call = None
    returned = 0
    steps = 0
    final = {"boot_final_loads", "boot_final_jni", "boot_jni_steps"}
    entered = None
    display = {"window_content", "window_rendered"}
    allowed = {key for key, _ in STEPS} | {"apple_startup", "dex_jni_status", "jni_completed", "boot_cancelled", "boot_worker"} | display | final | {"apple_loads_returned"}
    for line in lines:
        key, sep, value = line.rstrip("\r\n").partition("=")
        if sep and key == "provider_start" and re.fullmatch(r"[a-zA-Z0-9_/$]+", value):
            provider = value.rsplit("/", 1)[-1]
        if sep and key == "dex_jni_steps":
            if not re.fullmatch(r"[0-9]{1,10}", value):
                return 2, "Número de pasos ARM64 inválido."
            steps += int(value)
        if sep and key == "native_enter":
            if entered or not re.fullmatch(r"[a-zA-Z0-9_/$]+\.[a-zA-Z0-9_$]+", value):
                return 2, "Secuencia de llamadas JNI incompleta o inválida."
            entered = value
            pending = ""
        if sep and key == "dex_jni_status":
            pending = value
        if sep and key == "dex_jni":
            match = re.fullmatch(r"[a-zA-Z0-9_/$]+\.([a-zA-Z0-9_$]+) result=(returned|blocked)", value)
            if entered and (not match or value.partition(" ")[0] != entered):
                return 2, "El retorno JNI no corresponde con la última llamada."
            entered = None
            if match:
                name, outcome = match.groups()
                returned += outcome == "returned"
                last_call = (name, outcome, pending)
            pending = ""
        if not sep or key not in allowed:
            continue
        if key in fields and key != "dex_jni_status":
            return 2, "Hay registros duplicados. Usa un solo arranque."
        fields[key] = value
    if entered:
        name = entered.rsplit(".", 1)[1]
        return 2, f"Registro incompleto tras {returned} llamadas JNI. Falta el retorno de {name}."
    if fields.get("jni_completed", str(returned)) != str(returned):
        return 2, "El total JNI no coincide con los retornos registrados."
    if final & fields.keys():
        if not final <= fields.keys():
            return 2, "El resumen de contadores está incompleto."
        if (fields["boot_final_jni"] != str(returned) or fields["boot_jni_steps"] != str(steps)
                or fields["boot_final_loads"] != fields.get("apple_loads_returned", "0")):
            return 2, "Los contadores finales no coinciden con la ejecución registrada."
    status = fields.get("apple_startup", "")
    if not re.fullmatch(r"[a-z0-9_]+", status):
        return 2, "Falta un estado de arranque válido."
    if fields.get("boot_cancelled", "no") not in ("yes", "no"):
        return 2, "Valor de cancelación inválido."
    if fields.get("boot_cancelled") == "yes" or status == "cancelled":
        if fields.get("boot_cancelled") != "yes" or fields.get("boot_worker") != "joined":
            return 2, "Falta el cierre del hilo de arranque."
        return 3, f"Salida solicitada durante el arranque. El hilo terminó tras {returned} llamadas JNI."
    values = [fields.get(key) for key, _ in STEPS]
    if not any(values) and status.startswith(("skip_", "invalid_", "fail_")):
        return 3, f"El arranque se detuvo antes de crear la aplicación ({status})."
    if any(v not in ("yes", "no") for v in values):
        return 2, "El registro de arranque está incompleto."
    if values != sorted(values, reverse=True):
        return 2, "El registro contiene fases incompatibles."
    if fields.keys() & display:
        content = fields.get("window_content")
        drawn = fields.get("window_rendered")
        if content not in ("yes", "no") or drawn not in ("yes", "no"):
            return 2, "Faltan datos de la ventana."
        if ((drawn == "yes" and (content != "yes" or fields["launcher_created"] != "yes"))
                or (values[-1] == "yes" and drawn != "yes")):
            return 2, "El registro de presentación contradice el estado de la actividad."
        if fields["launcher_created"] == "yes" and values[-1] == "no":
            if content == "no":
                return 3, "La actividad terminó onCreate sin una vista de contenido compatible."
            if drawn == "no":
                return 3, "Se registró contenido pero no se pudo dibujar la vista."
            return 3, "Fotograma generado en memoria. Presentación en pantalla pendiente."
    if "no" not in values:
        if status.startswith(("blocked_", "skip_", "invalid_", "fail_")) or status.endswith("_failed"):
            return 2, "El estado de bloqueo contradice la ventana presentada."
        return 0, "Ventana presentada. Inicio de sesión y reproducción sin comprobar."
    if status in ("blocked_provider", "isolated_provider_returned"):
        if "yes" in values:
            return 2, "La prueba de proveedores contradice el estado de la aplicación."
        if status == "isolated_provider_returned":
            return 3, f"Prueba aislada completada para {provider}. No se ejecutó Application.onCreate."
        return 3, f"Arranque detenido en el proveedor {provider or 'sin identificar'} antes de Application.onCreate."
    phase = STEPS[values.index("no")][1]
    result = f"Primera fase pendiente — {phase} ({status})."
    code = fields.get("dex_jni_status", "")
    if last_call:
        name, outcome, code = last_call
        result += f" Llamadas JNI completadas — {returned}."
        if steps:
            result += f" Pasos ARM64 en JNI — {steps:,}.".replace(",", ".")
        if outcome == "blocked":
            return 3, result + f" {name} se detuvo sin devolver un resultado."
        if re.fullmatch(r"-?[0-9]{1,20}", code):
            return 3, result + f" {name} devolvió {code}."
        return 3, result + f" {name} finalizó sin código entero registrado."
    if re.fullmatch(r"-?[0-9]{1,20}", code):
        result += f" Último resultado JNI registrado {code}."
    return 3, result


def milestones(lines):
    # Exclude addresses, timings, private paths and nondeterministic instruction counts.
    keys = {"manifest_version", "package_mode", "load_library_request", "application_class_init",
            "provider_start", "provider_oncreate", "provider_installed", "lifecycle", "native_enter", "dex_jni", "dex_jni_status", "apple_startup",
            "window_rendered", "window_presented"}
    for line in lines:
        key, sep, value = line.rstrip().partition("=")
        if sep and key in keys and not (key == "load_library_request" and value.startswith("nx2probe")):
            yield key, value


def compare(lines, reference):
    from itertools import zip_longest
    count = 0
    for actual, baseline in zip_longest(milestones(lines), milestones(reference)):
        if actual != baseline:
            if actual is None:
                return f"El registro termina tras {count} coincidencias, antes de {baseline[0]}."
            if baseline is None:
                return f"Hay pasos adicionales tras {count} coincidencias. El primero es {actual[0]}."
            return f"Primera diferencia en el paso {count+1} ({actual[0]}, referencia {baseline[0]})."
        count += 1
    return f"Coinciden los {count} pasos registrados." if count else "Sin pasos comparables."


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--compare", type=Path, help="Registro de referencia del mismo paquete")
    args = parser.parse_args()
    try:
        lines = args.log.read_text(encoding="utf-8", errors="replace").splitlines()
        rc, message = diagnose(lines)
        if args.compare:
            reference = args.compare.read_text(encoding="utf-8", errors="replace").splitlines()
            message += " " + compare(lines, reference)
    except OSError as exc:
        parser.error(str(exc))
    print(message)
    raise SystemExit(rc)
