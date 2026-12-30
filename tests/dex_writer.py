"""Single-class DEX 035 writer for original host test clients."""
import hashlib
import struct
import zlib

def ule(n):
    assert n >= 0
    return bytes([n]) if n < 128 else bytes([128 | (n & 127)]) + ule(n >> 7)

def pack(fmt, *args):
    return struct.pack("<" + fmt, *args)

def shorty(proto):
    return "".join(t if len(t)==1 else "L" for t in (proto[0],)+proto[1])


def emit(owner, parent, methods, direct, virtual, body, literals=()):
    # body supplies register, incoming and outgoing counts and code units.
    methods = sorted(methods)
    profiles = {m[2] for m in methods}
    types = sorted({owner,parent}|{m[0] for m in methods}|{t for r,ps in profiles for t in (r,)+ps})
    strings = sorted(set(literals)|set(types)|{m[1] for m in methods}|{shorty(p) for p in profiles})
    profiles = sorted(profiles)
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
    co=reserve(6,[owner],32)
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
    for i,(declaring,name,proto) in enumerate(methods):
        data[mo+8*i:mo+8*i+8]=pack("HHI",types.index(declaring),profiles.index(proto),strings.index(name))
    sections.append((0x2001,len(direct)+len(virtual),len(data)))
    encoded=bytearray()
    for group in (direct,virtual):
        last=0
        for m in sorted(group):
            regs,n,outs,words=body(m,methods,types,strings)
            align()
            idx=methods.index(m)
            encoded+=ule(idx-last)+ule(group[m])+ule(len(data))
            last=idx
            data.extend(pack("HHHHII",regs,n,outs,0,0,len(words)))
            data.extend(pack("H"*len(words),*words))
    sections.append((0x2000,1,len(data)))
    data[co:co+32]=pack("8I",types.index(owner),0x11,types.index(parent),0,0xffffffff,0,len(data),0)
    data.extend(b"\0\0"+ule(len(direct))+ule(len(virtual))+encoded)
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
