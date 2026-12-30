#!/usr/bin/env python3
"""Build a tiny original AudioTrack client using Android's published DEX 035 format.
No Android SDK or Apple files required. Only the methods declared below are emitted.
"""
from pathlib import Path
import sys
from dex_writer import emit

TRACK = "Landroid/media/AudioTrack;"
PROBE = "Lprobe/Audio;"
OBJECT = "Ljava/lang/Object;"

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
    def audio_body(m,methods,types,strings):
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
        return regs,n,outs,words
    return emit(PROBE,OBJECT,methods,{m:9 for m in wrappers},{},audio_body)

if __name__=="__main__":
    Path(sys.argv[1]).write_bytes(build())
