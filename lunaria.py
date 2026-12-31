"""Lunaria NX2 0.27.0 · Apple Music en Android de Ouncarium."""
import argparse
import hashlib
import ipaddress
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import zipfile

PACKAGE = "com.apple.android.music"
BASE = PACKAGE + ".apk"
ARM = "config.arm64_v8a.apk"
# Identifica la copia de prueba. No certifica la procedencia del distribuidor.
PROFILE = {
    BASE: "d56b8cfbda542474e77bdc3d7f7a037714e143a27107123fda824ab352541518",
    ARM: "ca704a7049fbb0410f392500608350cd2e7fac1417b409974b6cbc3d0e5d01dd",
    "config.xhdpi.apk": "5e51fbce9d562214c1d945279f17995214c437d24c7edb98a101290d44704184",
    "config.xxhdpi.apk": "4f81c5d81131e99caadf92da1ff647fb78432c44fd2eabf31eb05a462ad9897e",
}

PROFILE710 = {
    "com.apple.android.music.apk": "04663f3d5bdedea2d2f939ee12e5ce8ccf606bcfd1299683020f509992736bd2",
    "config.arm64_v8a.apk": "b10b5e707543cf5647a111a5e7922eb599b42082964b160d725f736cb6282647",
    "config.xhdpi.apk": "19364ba17353b1909fe00a3f6bbd947d873a551ebda836fbc736aa78fbb8b68c",
    "config.xxhdpi.apk": "3b6ed427a85efe6540fa058682f1d1805727ca20f1538dd259497b823aec8dc3",
}

def prepare(source, folder):
    with zipfile.ZipFile(source) as bundle:
        names = bundle.namelist()
        if len(set(names)) != len(names):
            raise ValueError("Componentes duplicados.")
        modern = "base.apk" in names
        mapping = {n: ("base.apk" if n == BASE else "split_" + n) if modern else n for n in PROFILE}
        if (not modern and set(names) != set(PROFILE)) or not set(mapping.values()).issubset(names):
            raise ValueError("Se necesita el APKM 7.1.0 o XAPK 7.0.3 con ARM64 y ambas densidades.")
        profile = PROFILE710 if modern else PROFILE
        for name, digest in profile.items():
            member = mapping[name]
            dest = folder / name
            sha = hashlib.sha256()
            if bundle.getinfo(member).file_size > 100_000_000:
                raise ValueError("Tamaño fuera del perfil.")
            with bundle.open(member) as src, dest.open("xb") as out:
                for block in iter(lambda: src.read(524288), b""):
                    sha.update(block)
                    out.write(block)
            if sha.hexdigest() != digest:
                raise ValueError("No coincide con el perfil local: " + name)
            with zipfile.ZipFile(dest) as apk:
                apk.getinfo("AndroidManifest.xml")
                if name == ARM:
                    apk.getinfo("lib/arm64-v8a/libCoreADI.so")

    return profile

def select(dpi):
    if not 72 <= dpi <= 1200:
        raise ValueError("Densidad de pantalla fuera de rango.")
    # Prefer downscaling when the two alternatives are equally close.
    return [BASE, ARM, "config.xxhdpi.apk" if dpi >= 400 else "config.xhdpi.apk"]

def endpoint(value):
    host, _, port = value.partition(":")
    host = ipaddress.IPv4Address(host)
    number = int(port or "5555")
    if not 1 <= number <= 65535:
        raise ValueError("Puerto incorrecto.")
    return f"{host}:{number}"

class Adb:
    def __init__(self, binary, target):
        self.binary = binary
        self.target = endpoint(target)

    def call(self, *args, timeout=30):
        connect = args[0] == "connect"
        prefix = [] if connect else ["-s", self.target]
        proc = subprocess.run([self.binary, *prefix, *args], stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, encoding="utf-8", errors="replace",
                              timeout=timeout)
        result = proc.stdout.strip()
        if proc.returncode or "Failure [" in result or "failed to install" in result:
            code = re.search(r"INSTALL_[A-Z_]+|unauthorized|offline", result)
            raise ValueError("ADB " + args[0] + ": " + (code[0] if code else "falló la operación"))
        return result

    def connect(self):
        self.call("connect", self.target)
        for _ in range(20):
            try:
                if self.call("get-state", timeout=5) == "device":
                    return
            except ValueError:
                pass
            time.sleep(2)
        raise ValueError("Comprueba la IP y acepta la autorización de Android.")

def run(args, report, folder):
    if args.xapk:
        report["stage"] = "validate"
        profile = prepare(args.xapk, folder)
        report["profile"] = "7.1.0-local-4-apks" if profile == PROFILE710 else "7.0.3-local-4-apks"
        if args.action == "check":
            report["selected"] = select(args.dpi)
            return
    adb = Adb(args.adb, args.device)
    report["stage"] = "connect"
    print("Acepta en Android la conexión de tu PC si aparece el aviso.", flush=True)
    adb.connect()
    def shell(*cmd):
        return adb.call("shell", *cmd)
    report["stage"] = "android"
    if shell("getprop", "sys.boot_completed") != "1":
        raise ValueError("Android aún está arrancando.")
    if "arm64-v8a" not in shell("getprop", "ro.product.cpu.abilist").split(","):
        raise ValueError("Falta compatibilidad ARM64.")
    api = int(shell("getprop", "ro.build.version.sdk"))
    report["android_api"] = api
    if args.action == "install":
        minimum = 32 if profile == PROFILE710 else 30
        if api < minimum:
            raise ValueError(f"El paquete necesita Android API {minimum} o superior.")
        report["stage"] = "density"
        values = re.findall(r"density:\s*(\d+)", shell("wm", "density"), re.I)
        dpi = args.dpi or (int(values[-1]) if values else 0)
        files = select(dpi)
        report.update(dpi=dpi, selected=files, stage="install")
        output = adb.call("install-multiple", "-r", *(str(folder / n) for n in files), timeout=300)
        if not re.search(r"(?m)^Success\s*$", output):
            raise ValueError("Android no confirmó la instalación.")
        report["installed"] = True
    report["stage"] = "resolve"
    intent = ["-a", "android.intent.action.MAIN", "-c", "android.intent.category.LAUNCHER", "-p", PACKAGE]
    resolved = shell("cmd", "package", "resolve-activity", "--brief", *intent)
    if not any(re.fullmatch(re.escape(PACKAGE) + r"/[\w.$]+", s.strip()) for s in resolved.splitlines()):
        raise ValueError("No se encontró la actividad de inicio de Apple Music.")
    report["stage"] = "launch"
    launch = shell("am", "start", "-W", *intent)
    if not re.search(r"(?im)^Status:\s*ok\s*$", launch):
        raise ValueError("Android no confirmó el arranque.")
    report["stage"] = "observe"
    report["foreground_samples"] = []
    for delay in (1, 4, 5):
        time.sleep(delay)
        activities = shell("dumpsys", "activity", "activities")
        visible = any(re.search(r"(?:topResumedActivity|mResumedActivity|ResumedActivity)\s*[:=]", line)
                      and PACKAGE + "/" in line for line in activities.splitlines())
        report["foreground_samples"].append(visible)
    if not report["foreground_samples"][-1]:
        raise ValueError("No se confirmó Apple Music en primer plano al final. Revisa la pantalla.")

def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    for action in ("check", "install", "open"):
        p = sub.add_parser(action)
        if action != "check":
            p.add_argument("device", help="IPv4 de Ouncarium, opcionalmente con puerto")
            p.add_argument("--adb", default="adb")
        if action != "open":
            p.add_argument("xapk", type=Path)
            p.add_argument("--dpi", type=int, default=320 if action == "check" else None)
        p.add_argument("--report", type=Path, help="Nuevo JSON, sin sobrescribir archivos")
    args = parser.parse_args(argv)
    args.xapk = getattr(args, "xapk", None)
    report = dict(version="0.27.0", action=args.action, stage="init", login="untested", playback="untested")
    try:
        with tempfile.TemporaryDirectory(prefix="lunaria-") as tmp:
            run(args, report, Path(tmp))
        report["ok"] = True
    except (OSError, ValueError, RuntimeError, KeyError, zipfile.BadZipFile, subprocess.TimeoutExpired) as exc:
        report["ok"] = False
        print(str(exc) if isinstance(exc, ValueError) else type(exc).__name__ + " · Comprueba el archivo y las herramientas.", file=sys.stderr)
        code = re.search(r"INSTALL_[A-Z_]+", str(exc))
        if code:
            report["install_error"] = code[0]
    data = json.dumps(report, indent=2)
    print(data)
    if args.report:
        try:
            with args.report.open("x", encoding="utf-8") as out:
                out.write(data + "\n")
        except OSError:
            print("No se pudo crear el informe. El resultado figura arriba.", file=sys.stderr)
            return 2
    return int(not report["ok"])

if __name__ == "__main__":
    sys.exit(main())
