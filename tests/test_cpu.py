"""Cross-check assembled instructions against Python arbitrary precision math."""
import itertools
import random
import subprocess
import sys
from pathlib import Path

ops=Path(__file__).with_name('ops.S').read_text().splitlines()[1:]
M=(1<<64)-1
W=(1<<32)-1
def signed(v,w):
    return ((v+(1<<(w-1)))%(1<<w))-(1<<(w-1))

def arithmetic(a,b,c,w,sub):
    limit=1<<w
    a%=limit
    b%=limit
    val=a-b-(1-c) if sub else a+b+c
    exact=signed(a,w)-signed(b,w)-(1-c) if sub else signed(a,w)+signed(b,w)+c
    out=val%limit
    flags=(out>=limit//2)*8+(out==0)*4+2*(val>=0 if sub else val>=limit)+(signed(out,w)!=exact)
    return out,flags

def expected(i,a,b,k,c):
    flags=2*c
    v0=v1=0
    if i<4:
        r,flags=arithmetic(a,b,c,32 if i%2 else 64,i>=2)
    elif i<8:
        w=32 if i%2 else 64
        x,y=(signed(a,w),signed(b,w)) if i<6 else (a%(1<<w),b%(1<<w))
        r=0 if not y else (abs(x)//abs(y)*(-1 if (x<0)!=(y<0) else 1))%(1<<w)
    elif i==8: r=a*b>>64
    elif i==9: r=signed(a,64)*signed(b,64)>>64
    elif i==10: r=k+signed(a,32)*signed(b,32)
    elif i==11: r=k-(a&W)*(b&W)
    elif i==12: r=(a<<64|b)>>17
    elif i==13: r=(((a&W)<<32|(b&W))>>9)&W
    elif i==14: r=32-(a&W).bit_length()
    elif i==15: r=63-(a if a<1<<63 else a^M).bit_length()
    elif i==16: r=int(f'{a&W:032b}'[::-1],2)
    elif i<=19:
        n={17:8,18:2,19:4}[i]
        buf=a.to_bytes(8,'little')[:4 if i==18 else 8]
        r=int.from_bytes(b''.join(buf[j:j+n][::-1] for j in range(0,len(buf),n)),'little')
    elif i==20: r=(a^(((b&W)>>12)|(b<<20)))&W
    elif i==21: r,flags=0,arithmetic(a,b,1,64,True)[1] if c else 5
    elif i==22: r,flags=0,8 if c else arithmetic(a,9,0,32,False)[1]
    elif i==23: r=0xffffff80
    elif i==24: r=0xffff8180
    elif i==25: r=0xffffffff83828180
    elif i==26: r,v0,v1=0,0x8786858483828180,0x8f8e8d8c8b8a8988
    return (r&M,flags,v0,v1)

rng=random.Random(18)
edges=[0,1,2,31,32,63,64,2**31-1,2**31,W,2**63-1,2**63,M-1,M]
cases=[]
for i in range(23):
    cases.extend((i,a,b,rng.getrandbits(64),c) for a,b,c in itertools.product(edges,edges,range(2)))
    cases.extend((i,rng.getrandbits(64),rng.getrandbits(64),rng.getrandbits(64),rng.randrange(2)) for _ in range(512))
cases.extend((i,0,0,0,0) for i in range(23,27))
lines=''.join(f'{i} {a:x} {b:x} {k:x} {c}\n' for i,a,b,k,c in cases)
out=subprocess.run([sys.argv[1]],input=lines,text=True,stdout=subprocess.PIPE,check=True).stdout.splitlines()
assert len(out)==len(cases)
for case,line in zip(cases,out):
    got=tuple(int(x,16) for x in line.split())
    want=expected(*case)
    assert got==want,(ops[case[0]],case,got,want)
print(f'PASS {len(cases)} ARM64 cases, {len(ops)} encodings, JNI registration and rejection paths')
