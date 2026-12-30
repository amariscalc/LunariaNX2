#!/usr/bin/env python3
"""Compare staged ELF data. Also interpret a tiny synthetic constructor."""
from pathlib import Path
import hashlib
import re
import struct
import subprocess
import sys
import tempfile

BASE = 0x700010000000
TOKEN = 0x7000F0000000
CHECK = Path(sys.argv[1]).resolve()

def check(path, offsets):
    proc = subprocess.run([CHECK, path], input="".join(f"{o:x}\n" for o in offsets),
                          capture_output=True, text=True, check=True)
    stats = dict(re.findall(r"^(ndk_\w+)=(\d+)$", proc.stdout, re.M))
    slots = {int(k,16): int(v,16) for k,v in re.findall(
        r"^slot=([0-9a-f]+) value=([0-9a-f]+)$", proc.stdout, re.M)}
    assert len(slots) == len(offsets)
    return slots, {k: int(v) for k,v in stats.items()}

def sample():
    # A self-contained data fixture. No AArch64 instructions.
    b = bytearray(0x1900)
    def put(off, fmt, *values):
        struct.pack_into("<"+fmt, b, off, *values)
    put(0, "16sHHIQQQIHHHHHH", b"\x7fELF\x02\x01\x01", 3, 183, 1, 0, 64, 0, 0,
        64, 56, 3, 0, 0, 0)
    for i, ph in enumerate([(1,4,0,0,0,0x1000,0x1000,0x1000),
                            (1,6,0x1000,0x2000,0,0x900,0x1000,0x1000),
                            (2,6,0x1000,0x2000,0,0x100,0x100,8)]):
        put(64+i*56, "IIQQQQQQ", *ph)
    names=b"\0libc++_shared.so\0libc.so\0LIBC\0memcpy\0strlen\0absent\0weak\0"
    b[0x200:0x200+len(names)]=names
    tags=[(5,0x200),(10,len(names)),(14,1),(4,0x300),(6,0x400),(11,24),
          (7,0x500),(8,6*24),(9,24),(0x6ffffff0,0x600),
          (0x6ffffffe,0x620),(0x6fffffff,1),(1,names.index(b"libc.so")),(0,0)]
    for i, pair in enumerate(tags):
        put(0x1000+16*i,"qQ",*pair)
    put(0x300,"II",1,6)
    for i,name in enumerate((b"memcpy",b"strlen",b"absent",b"weak",b"local"),1):
        put(0x400+24*i,"IBBHQQ",names.index(name) if i<5 else 0,
            0x22 if i==4 else 0x12,0,int(i==5),0x800 if i==5 else 0,0)
    put(0x600,"6H",0,2,2,2,1,1)
    put(0x620,"HHIII",1,1,names.index(b"libc.so"),16,0)
    put(0x630,"IHHII",0,0,2,names.index(b"LIBC"),0)
    for i,(sym,kind,add) in enumerate([(0,1027,0x111),(1,1026,0),(2,1025,0),
                                        (3,1026,0),(4,1026,0),(5,257,8)]):
        put(0x500+i*24,"QQq",0x2200+i*8,(sym<<32)|kind,add)
    return b

def test_sample():
    with tempfile.TemporaryDirectory() as d:
        path=Path(d)/"libc++_shared.so"
        b=sample()
        path.write_bytes(b)
        offsets=[0x2200+i*8 for i in range(6)]+[0x2ff8]
        values,r=check(path,offsets)
        assert [values[k] for k in offsets]==[BASE+0x111,TOKEN,TOKEN+80,0,0,BASE+0x808,0]
        assert r["ndk_bridged_symbols"]==2 and r["ndk_missing_symbols"]==1
        assert r["ndk_pending_slots"]==r["ndk_weak_zero"]==r["ndk_local"]==1
        # A signed RELATIVE addend produces an address, not a dereference.
        negative=b.copy()
        struct.pack_into("<q",negative,0x510,-1)
        path.write_bytes(negative)
        assert check(path,[0x2200])[0][0x2200]==BASE-1
        # Reject the wrong ABI, incomplete tables and unsupported formats.
        for change in [(18,"H",62),(0x500,"Q",0x2208),
                       (0x508,"Q",1032),(0x508,"Q",42<<32|1026),
                       (0x500,"Q",0x300),(0x604,"H",66),(0x1000,"q",36),
                       (0x300+4,"I",0xffffffff),(0x1028,"Q",12)]:
            data=b.copy()
            struct.pack_into("<"+change[1],data,change[0],change[2])
            path.write_bytes(data)
            subprocess.run([CHECK,path,"--reject"],stdout=subprocess.DEVNULL,check=True)
        path.write_bytes(b[:63])
        subprocess.run([CHECK,path,"--reject"],stdout=subprocess.DEVNULL,check=True)
    print("PASS model, BSS, RELA, versioned imports, incomplete/unsupported files")

def test_cpu():
    # Build an original test ELF from the data fixture. The new constructor
    # lives in a read/execute segment. Its address is stored in .init_array.
    b = sample()
    def put(off, fmt, *values):
        struct.pack_into("<"+fmt, b, off, *values)
    put(64+4, "I", 5)
    put(0x500+16, "q", 0x800)
    put(0x400+3*24+4, "B", 0x22)
    put(0x1000+13*16, "qQqQqQ", 25, 0x2200, 27, 8, 0, 0)
    # sub sp,sp,16 / mov w0,7 / add sp,sp,16 / ret
    put(0x800, "IIII", 0xd10043ff, 0x528000e0, 0x910043ff, 0xd65f03c0)
    with tempfile.TemporaryDirectory() as d:
        path=Path(d)/"libc++_shared.so"
        def run():
            path.write_bytes(b)
            return subprocess.run([CHECK,path,"--init"],text=True,capture_output=True)
        result=run()
        assert result.returncode==0 and "ndk_completed=1" in result.stdout, result.stdout
        for word in (0,0x14000000,0xd65f03c0):
            put(0x808, "I", word)
            result=run()
            assert result.returncode==1 and "ndk_init=blocked" in result.stdout, result.stdout
    print("PASS guest constructor, unsupported instruction, step limit and stack balance")

def test_actual(path):
    before=hashlib.sha256(path.read_bytes()).digest()
    symbols=subprocess.check_output(["readelf","-W","--dyn-syms",path],text=True)
    relocs=subprocess.check_output(["readelf","-Wr",path],text=True)
    syms={}
    for line in symbols.splitlines():
        p=line.split()
        if len(p)>=8 and p[0].rstrip(":").isdigit():
            syms[int(p[0][:-1])] = (int(p[1],16),p[4],p[6],p[7].split("@")[0])
    expected={}
    external={}
    required=set()
    for line in relocs.splitlines():
        p=line.split()
        if len(p)<4 or not p[2].startswith("R_AARCH64_"):
            continue
        off=int(p[0],16)
        assert off not in expected and off not in external
        if p[2]=="R_AARCH64_RELATIVE":
            expected[off]=BASE+int(p[3],16)
            continue
        assert p[2] in ("R_AARCH64_ABS64","R_AARCH64_GLOB_DAT","R_AARCH64_JUMP_SLOT")
        idx=int(p[1],16)>>32
        sym,bind,section,name=syms[idx]
        assert p[-2] in ("+","-")
        addend=int(p[-1],16)*(1 if p[-2]=="+" else -1)
        if section=="UND" and bind!="WEAK":
            required.add(idx)
            external[off]=name
        else:
            expected[off]=(0 if section in ("UND","ABS") else BASE)+sym+addend
    slots,r=check(path,list(expected)+list(external))
    for k,v in expected.items():
        assert slots[k]==v,hex(k)
    documented={row.split("\t")[0] for row in
                (Path(__file__).resolve().parents[1]/"docs/ndk-imports.tsv").read_text().splitlines()
                if row.endswith("\tbridge")}
    # IDs come from the complete Bionic dispatch table. The C++ subset is
    # non-contiguous because other Android libraries share this namespace.
    src=Path(__file__).resolve().parents[1]/"source"
    prefix=(src/"bionic.c").read_text().split("names[COUNT] = {",1)[1].split("#define IMPORT",1)[0]
    names=re.findall(r'"([^"]+)"',prefix)+re.findall(r'^IMPORT\((\w+)\)',(src/"imports.inc").read_text(),re.M)
    assert len(names)==len(set(names))
    addresses={name:TOKEN+16*i for i,name in enumerate(names)}
    addresses["__sF"]=0x7000F1000000
    bridges={name for k,name in external.items() if slots[k]==addresses.get(name)}
    assert bridges==set(external.values()) & documented
    tokens={}
    for off,name in external.items():
        if name in bridges:
            assert tokens.setdefault(name,slots[off])==slots[off]
        else:
            assert slots[off]==0
    assert len(set(tokens.values()))==len(tokens)
    assert r["ndk_required_symbols"]==len(required)
    assert r["ndk_bridged_symbols"]==len(bridges)
    assert r["ndk_local"]+r["ndk_relative"]+r["ndk_weak_zero"]==len(expected)
    assert r["ndk_pending_slots"]+r["ndk_bridge_slots"]==len(external)
    assert {"strlen","memcpy"}.issubset(bridges)
    assert hashlib.sha256(path.read_bytes()).digest()==before
    print(f"PASS readelf comparison: {len(expected)} internal/weak values, "
          f"{len(external)} external slots, {len(bridges)}/{len(required)} symbols modeled")
    print("PASS original NDK runtime unchanged")

if __name__=="__main__":
    test_sample()
    test_cpu()
    if len(sys.argv)>2:
        test_actual(Path(sys.argv[2]))
