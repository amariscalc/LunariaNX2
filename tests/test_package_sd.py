from pathlib import Path
from shutil import copyfile
from subprocess import run
from sys import executable
from tempfile import TemporaryDirectory
from zipfile import ZipFile

source = Path(__file__).resolve().parents[1]
sd = Path("switch/lunaria-probe")
fixtures = {"audio.dex", "execute.dex", "fixture.dex", "libnx2probe.so"}

with TemporaryDirectory() as work:
    root = Path(work)
    script = root / "source/package_sd.py"
    for rel in [Path("source/package_sd.py"), Path("tests/fixtures.sha256"),
                *(sd / f for f in fixtures)]:
        (root / rel).parent.mkdir(parents=True, exist_ok=True)
        copyfile(source / rel, root / rel)
    (root / "build").mkdir()
    (root / sd / "apple").mkdir()
    (root / sd / "apple/classes.dex").write_bytes(b"private")
    (root / sd / "probe.log").write_bytes(b"private")
    installed = root / sd / "lunaria-probe.nro"
    compiled = root / "build/lunaria-probe.nro"
    def build():
        return run([executable, script], text=True, capture_output=True)
    assert build().returncode
    synthetic = bytes(16) + b"NRO0" + bytes(108)
    installed.write_bytes(synthetic)
    compiled.write_bytes(b"invalid")
    assert build().returncode
    compiled.write_bytes(synthetic)
    result = build()
    assert result.returncode == 0, result.stderr
    archive = root / result.stdout.strip()
    with ZipFile(archive) as z:
        want = {(sd / name).as_posix() for name in fixtures | {installed.name}}
        assert set(z.namelist()) == want and len(z.namelist()) == 5
        for name in z.namelist():
            assert z.read(name) == (root / name).read_bytes()
    previous = archive.read_bytes()
    (root / sd / "audio.dex").write_bytes(b"changed")
    assert build().returncode and previous == archive.read_bytes()
print("PASS SD allowlist and checksums with synthetic NRO header, no console build")
