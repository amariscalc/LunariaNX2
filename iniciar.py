"""Asistente de escritorio para la prueba de Ouncarium."""
from datetime import datetime
from pathlib import Path
import shutil
import sys
import lunaria
import minimal


def start():
    root = Path(__file__).resolve().parent
    print("Lunaria NX2 0.28.0 | Preparación local")
    print("0. Preparar Apple Music sin Android (por defecto)\n1. Validar APKM o XAPK sin consola\n2. Prueba opcional con Ouncarium: instalar y abrir\n3. Ouncarium: abrir sin instalar")
    mode = {"0": "minimal", "1": "check", "2": "install", "3": "open"}.get(input("> ").strip() or "0")
    if not mode:
        return 1
    args = [mode]
    if mode not in ("check", "minimal"):
        adb = shutil.which("adb")
        if not adb:
            local = root / "platform-tools" / ("adb.exe" if sys.platform == "win32" else "adb")
            if not local.is_file():
                print("Falta ADB. Extrae platform-tools junto a iniciar.py.")
                return 1
            adb = str(local)
        args.append(input("IP de tu consola en Ouncarium > ").strip())
    if mode != "open":
        candidates = sorted(root.glob("*.apkm"))
        xapk = candidates[0] if len(candidates) == 1 else root / "apple-music-7-0-3.xapk"
        if not xapk.is_file():
            xapk = Path(input("Ruta completa del APKM o XAPK > ").strip().strip('"'))
        if mode == "minimal":
            dest = root / "stage" / "switch" / "lunaria-probe" / "apple"
            try:
                profile = minimal.stage(xapk, dest)
            except Exception as exc:
                print("No se pudo preparar la app:", exc)
                return 1
            print("APK preparados:", profile["apk_bytes"], "bytes en", dest)
            print("Copia stage a la SD junto al diagnóstico 0.28.0 compilado con zlib.")
            return 0
        args.append(str(xapk.resolve()))
    if mode not in ("check", "minimal"):
        args.extend(["--adb", adb])
    output = root / datetime.now().strftime("lunaria-%Y%m%d-%H%M%S.json")
    result = lunaria.main(args + ["--report", str(output)])
    if output.exists():
        print("Informe:", output.name)
    return result


if __name__ == "__main__":
    try:
        sys.exit(start())
    finally:
        input("Pulsa Intro para salir.")
