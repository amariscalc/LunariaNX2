#!/usr/bin/env python3
"""Package only the console build and the four local probe fixtures."""
from hashlib import sha256
from pathlib import Path
from tempfile import NamedTemporaryFile
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
SD = Path("switch") / "lunaria-probe"
FIXTURES = ("audio.dex", "execute.dex", "fixture.dex", "libnx2probe.so")
NRO = "lunaria-probe.nro"
OUTPUT = "Lunaria-NX2-0.23.0-SD.zip"


def package(root):
    dest = root / "build" / OUTPUT
    expected = {}
    for line in (root / "tests" / "fixtures.sha256").read_text().splitlines():
        digest, name = line.split()
        expected[name] = digest
    entries = {}
    for leaf in (NRO, *FIXTURES):
        relative = SD / leaf
        path = root / relative
        if path.is_symlink() or path.resolve() != path or not path.is_file():
            raise ValueError(f"Expected a local regular file at {relative}")
        data = path.read_bytes()
        if leaf == NRO:
            if len(data) < 0x80 or data[16:20] != b"NRO0":
                raise ValueError("Invalid NRO header")
            if data != (root / "build" / NRO).read_bytes():
                raise ValueError("Installed NRO differs from build")
        elif sha256(data).hexdigest() != expected[relative.as_posix()]:
            raise ValueError(f"Fixture checksum mismatch for {leaf}")
        entries[relative.as_posix()] = data
    with NamedTemporaryFile(dir=dest.parent, delete=False) as handle:
        temp = Path(handle.name)
    try:
        with ZipFile(temp, "w", compression=ZIP_DEFLATED) as archive:
            for name, data in entries.items():
                archive.writestr(name, data)
        with ZipFile(temp) as archive:
            if archive.testzip() is not None or archive.namelist() != list(entries):
                raise ValueError("Unexpected contents in SD archive")
        temp.replace(dest)
    finally:
        temp.unlink(missing_ok=True)
    return dest


if __name__ == "__main__":
    print(package(ROOT).relative_to(ROOT))
