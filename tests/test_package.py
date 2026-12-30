from io import BytesIO
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory
from zipfile import ZipFile
from sys import executable
import json

script=Path(__file__).resolve().parents[1]/"preparar-apple-dex.py"

def apk(entries):
    data=BytesIO()
    with ZipFile(data,"w") as z:
        for name,content in entries.items():
            z.writestr(name,content)
    return data.getvalue()

with TemporaryDirectory() as work:
    root=Path(work)
    file=root/"synthetic.xapk"
    dest=root/"sd"
    out=dest/"switch/lunaria-probe/apple"
    lib="lib/arm64-v8a/libndk_sample.so"
    base={"classes"+v+".dex":b"dex\n035\0" for v in ("","2","3","4")}
    base[lib]=b"\x7fELF123"
    def prepare(extra):
        file.write_bytes(apk({"base.apk":apk(base),"split.apk":apk({lib:extra})}))
        return run([executable,script,file,dest],text=True,capture_output=True)
    result=prepare(b"\x7fELF124")
    assert result.returncode and "Conflicting ABI library" in result.stderr
    assert not out.exists()
    assert prepare(base[lib]).returncode==0
    manifest=json.loads((out/"native-manifest.json").read_text())
    assert len(manifest["libraries"])==1 and len(manifest["dex"])==4
    (out/"local").write_bytes(b"keep")
    result=prepare(base[lib])
    assert result.returncode and "already contains files" in result.stderr
    assert (out/"local").read_bytes()==b"keep"
print("PASS XAPK staging, duplicate detection and preservation of existing files")
