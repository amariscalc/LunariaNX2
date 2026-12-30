#!/usr/bin/env python3
"""Build a tiny original AudioTrack client using Android's published DEX 035 format.
No Android SDK or Apple files required. Only the methods declared below are emitted.
"""
from pathlib import Path
import hashlib
import struct
import sys
import zlib

TRACK = "Landroid/media/AudioTrack;"
PROBE = "Lprobe/Audio;"
OBJECT = "Ljava/lang/Object;"

def ule(n):
    assert n >= 0
    return bytes([n]) if n < 128 else bytes([128 | (n & 127)]) + ule(n >> 7)

def pack(fmt, *args):
    return struct.pack("<" + fmt, *args)

def shorty(proto):
    return "".join(t if len(t)==1 else "L" for t in (proto[0],)+proto[1])

def build():
    # A wrapper method has one more parameter (the receiver), except for the
    # static call and constructor. All arguments occupy one DEX register.
    defs = [
        ("open", "<init>", "V", ("I",)*6, "ctor"),
        ("minimum", "getMinBufferSize", "I", ("I",)*3, "static"),
        ("shorts", "write", "I", ("[S","I","I","I"), "virtual"),
        ("bytes", "write", "I", ("[B","I","I","I"), "virtual"),
        ("head", "getPlaybackHeadPosition", "I", (), "virtual"),
        ("status", "getPlayState", "I", (), "virtual"),
        ("ready", "getState", "I", (), "virtual"),
        ("begin", "play", "V", (), "virtual"),
        ("pause", "pause", "V", (), "virtual"),
        ("flush", "flush", "V", (), "virtual"),
        ("stop", "stop", "V", (), "virtual"),
        ("close", "release", "V", (), "virtual"),
    ]
    wrappers = {}
    for wrapper, method, result, params, kind in defs:
        ret = TRACK if kind=="ctor" else result
        inputs = ((TRACK,)+params) if kind=="virtual" else params
        wrappers[(PROBE,wrapper,(ret,inputs))]=((TRACK,method,(result,params)),kind)

    methods = set(wrappers) | {v[0] for v in wrappers.values()}
    profiles = {m[2] for m in methods}
    types = sorted({TRACK,PROBE,OBJECT}|{t for r,ps in profiles for t in (r,)+ps})
    strings = sorted(set(types)|{m[1] for m in methods}|{shorty(p) for p in profiles})
    profiles = sorted(profiles)
    methods = sorted(methods)
    data = bytearray(112)
    sections = [(0,1,0)]
    def reserve(section,items,size):
        offset = len(data)
        sections.append((section,len(items),offset))
        data.extend(bytes(size*len(items)))
        return offset
    def align():
        data.extend(bytes(-len(data)%4))
    so=reserve(1,strings,4)
    to=reserve(2,types,4)
    po=reserve(3,profiles,12)
    mo=reserve(5,methods,8)
    co=reserve(6,[PROBE],32)
    start=len(data)
    sections.append((0x2002,len(strings),start))
    for i,s in enumerate(strings):
        data[so+4*i:so+4*i+4]=pack("I",len(data))
        data.extend(ule(len(s))+s.encode("ascii")+b"\0")
    for i,t in enumerate(types):
        data[to+4*i:to+4*i+4]=pack("I",strings.index(t))
    align()
    params=sorted({ps for _,ps in profiles if ps})
    sections.append((0x1001,len(params),len(data)))
    lists={():0}
    for ps in params:
        lists[ps]=len(data)
        data.extend(pack("I"+"H"*len(ps),len(ps),*(types.index(t) for t in ps)))
        align()
    for i,p in enumerate(profiles):
        data[po+12*i:po+12*i+12]=pack("III",strings.index(shorty(p)),types.index(p[0]),lists[p[1]])
    for i,(owner,name,proto) in enumerate(methods):
        data[mo+8*i:mo+8*i+8]=pack("HHI",types.index(owner),profiles.index(proto),strings.index(name))
    sections.append((0x2001,len(wrappers),len(data)))
    encoded=bytearray()
    last=0
    for m in sorted(wrappers):
        callee,kind=wrappers[m]
        n=len(m[2][1])
        words=[]
        if kind=="ctor":  # new-instance v0, invoke-direct/range v0..v6
            words=[0x22,types.index(TRACK),0x776,methods.index(callee),0,0x11]
            regs=outs=n+1
        else:
            # invoke-static/range or invoke-virtual/range, incoming args from v0.
            words=[(n<<8)|(0x77 if kind=="static" else 0x74),methods.index(callee),0]
            words += [0x0e] if m[2][0]=="V" else [0x0a,0x0f]
            regs=outs=n
        align()
        idx=methods.index(m)
        encoded+=ule(idx-last)+ule(0x9)+ule(len(data))
        last=idx
        data.extend(pack("HHHHII",regs,n,outs,0,0,len(words)))
        data.extend(pack("H"*len(words),*words))
    sections.append((0x2000,1,len(data)))
    data[co:co+32]=pack("8I",types.index(PROBE),0x11,types.index(OBJECT),0,0xffffffff,0,len(data),0)
    data.extend(b"\0\0"+ule(len(wrappers))+b"\0"+encoded)
    align()
    map_offset=len(data)
    sections.append((0x1000,1,map_offset))
    data.extend(pack("I",len(sections)))
    for kind,count,off in sections:
        data.extend(pack("HHII",kind,0,count,off))
    data[:8]=b"dex\n035\0"
    data[32:112]=pack("20I",len(data),112,0x12345678,0,0,map_offset,
                       len(strings),so,len(types),to,len(profiles),po,0,0,
                       len(methods),mo,1,co,len(data)-start,start)
    data[12:32]=hashlib.sha1(data[32:]).digest()
    data[8:12]=pack("I",zlib.adler32(data[12:]))
    return data

if __name__=="__main__":
    Path(sys.argv[1]).write_bytes(build())
