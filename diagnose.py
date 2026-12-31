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
    pending = ""
    last_call = None
    returned = 0
    entered = None
    display = {"window_content", "window_rendered"}
    allowed = {key for key, _ in STEPS} | {"apple_startup", "dex_jni_status", "jni_completed"} | display
    for line in lines:
        key, sep, value = line.rstrip("\r\n").partition("=")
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
    status = fields.get("apple_startup", "")
    if not re.fullmatch(r"[a-z0-9_]+", status):
        return 2, "Falta un estado de arranque válido."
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
    phase = STEPS[values.index("no")][1]
    result = f"Primera fase pendiente — {phase} ({status})."
    code = fields.get("dex_jni_status", "")
    if last_call:
        name, outcome, code = last_call
        result += f" Llamadas JNI completadas — {returned}."
        if outcome == "blocked":
            return 3, result + f" {name} se detuvo sin devolver un resultado."
        if re.fullmatch(r"-?[0-9]{1,20}", code):
            return 3, result + f" {name} devolvió {code}."
        return 3, result + f" {name} finalizó sin código entero registrado."
    if re.fullmatch(r"-?[0-9]{1,20}", code):
        result += f" Último resultado JNI registrado {code}."
    return 3, result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    try:
        with parser.parse_args().log.open(encoding="utf-8", errors="replace") as stream:
            rc, message = diagnose(stream)
    except OSError as exc:
        parser.error(str(exc))
    print(message)
    raise SystemExit(rc)
