#!/usr/bin/env python3
"""Prepare the user's own Apple Music XAPK for the Lunaria NX2 runtime probe.

Usage: python3 preparar-apple-dex.py /path/to/apple-music.xapk /path/to/sd-card
Only copies ARM64 libraries; does not alter, patch or decrypt the application.
"""
import argparse
import hashlib
import json
import re
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile, BadZipFile

DEX_NAMES = tuple("classes.dex" if i == 1 else f"classes{i}.dex" for i in range(1, 5))
LIB_PATTERN = re.compile(r"^(?:lib/)?arm64-v8a/(lib[A-Za-z0-9_+.-]+\.so)$")
MAX_FILE = 150 * 1024 * 1024


def copy_member(zf: ZipFile, member: str, destination: Path, first_bytes: bytes) -> dict:
    record = zf.getinfo(member)
    if not record.file_size or record.file_size > MAX_FILE:
        raise ValueError(f"{member}: unexpectedly large ({record.file_size} bytes)")
    destination.parent.mkdir(parents=True, exist_ok=True)
    tmp = destination.with_name(destination.name + ".tmp")
    sha256 = hashlib.sha256()
    size = 0
    try:
        with zf.open(record) as source, tmp.open("wb") as output:
            while chunk := source.read(256 * 1024):
                if size == 0 and not chunk.startswith(first_bytes):
                    raise ValueError(f"{member}: bad signature")
                output.write(chunk)
                sha256.update(chunk)
                size += len(chunk)
        if size != record.file_size:
            raise ValueError(f"{member}: truncated member")
        tmp.replace(destination)
    finally:
        tmp.unlink(missing_ok=True)
    return {"bytes": size, "sha256": sha256.hexdigest()}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("xapk", type=Path)
    parser.add_argument("sd_root", type=Path, help="SD card root, not the app directory")
    args = parser.parse_args()
    root = args.sd_root / "switch" / "lunaria-probe" / "apple"
    target = root
    if target.exists() and any(target.iterdir()):
        raise ValueError(f"{target} already contains files. Use a fresh staging directory.")
    target.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="lunaria-") as workdir, ZipFile(args.xapk) as xapk, \
         TemporaryDirectory(prefix=".prepare-", dir=target.parent) as stage:
        root = Path(stage) / "apple"
        apk_names = [n for n in xapk.namelist() if n.lower().endswith(".apk") and "/" not in n]
        if len(apk_names) != len(set(apk_names)):
            raise ValueError("Duplicate APK entry in XAPK")
        if not apk_names:
            raise ValueError("The XAPK contains no APK files")
        apk_files = []
        for i, name in enumerate(apk_names):
            output = Path(workdir) / f"{i}.apk"
            copy_member(xapk, name, output, b"PK")
            apk_files.append((name, output))
        source_apk = None
        for name, path in apk_files:
            with ZipFile(path) as apk:
                members = set(apk.namelist())
                if len(members) != len(apk.namelist()):
                    raise ValueError(f"Duplicate entries in {name}")
                if set(DEX_NAMES).issubset(members):
                    source_apk = (name, path)
                    break
        if not source_apk:
            raise ValueError(f"No APK contains all four DEX files: {', '.join(DEX_NAMES)}")
        dex = {}
        with ZipFile(source_apk[1]) as apk:
            dex_names = DEX_NAMES + (("classes5.dex",) if "classes5.dex" in apk.namelist() else ())
            for name in dex_names:
                dex[name] = copy_member(apk, name, root / name, bytes((100, 101, 120, 10)))
                print(f"DEX: {name}")
        libraries = {}
        for apk_name, apk_path in apk_files:
            with ZipFile(apk_path) as apk:
                if len(set(apk.namelist())) != len(apk.namelist()):
                    raise ValueError(f"Duplicate entries in {apk_name}")
                for member in apk.namelist():
                    match = LIB_PATTERN.fullmatch(member)
                    if not match:
                        continue
                    libname = match.group(1)
                    path = root / "lib" / "arm64-v8a" / libname
                    # Reject duplicate names with conflicting contents, rather
                    # than letting ZIP member order determine which one runs.
                    if libname in libraries:
                        if libraries[libname]["uncompressed_bytes"] != apk.getinfo(member).file_size:
                            raise ValueError(f"Conflicting ABI library: {libname}")
                        other = copy_member(apk, member, Path(workdir) / "repeat.so",
                                            bytes((127, 69, 76, 70)))
                        if other["sha256"] != libraries[libname]["sha256"]:
                            raise ValueError(f"Conflicting ABI library: {libname}")
                        continue
                    result = copy_member(apk, member, path, bytes((127, 69, 76, 70)))
                    libraries[libname] = {"apk": apk_name, "uncompressed_bytes": result["bytes"],
                                          "sha256": result["sha256"]}
                    print(f"ARM64: {libname}")
        if not libraries:
            raise ValueError("No lib/arm64-v8a/*.so was found in the XAPK")
        manifest = {"schema": 1, "source_xapk": args.xapk.name,
                    "base_apk": source_apk[0], "dex": dex,
                    "libraries": dict(sorted(libraries.items()))}
        out = root / "native-manifest.json"
        pending = out.with_suffix(".json.tmp")
        pending.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
        pending.replace(out)
        if target.exists():
            target.rmdir()  # empty only
        root.rename(target)
        print(f"Prepared: {len(dex)} DEX + {len(libraries)} ARM64 libraries")
        print(f"Manifest: {target / out.name}")


if __name__ == "__main__":
    try:
        main()
    except (BadZipFile, OSError, ValueError, KeyError) as exc:
        raise SystemExit(f"ERROR: {exc}") from exc
