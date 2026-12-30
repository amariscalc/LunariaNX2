"""Optional maintainer tool. Assemble the local AArch64 test with system LLVM."""
import ctypes as c
from ctypes.util import find_library
from pathlib import Path
import struct
import sys

root=Path(__file__).resolve().parents[1]
lib=c.CDLL(next(name for i in range(22,14,-1) if (name:=find_library('LLVM-'+str(i)))))
P,S,I=c.c_void_p,c.c_char_p,c.c_int
def api(name,ret,*args):
    f=getattr(lib,'LLVM'+name)
    f.argtypes=args
    f.restype=ret
    return f
for suffix in ['TargetInfo','Target','TargetMC','AsmParser','AsmPrinter']:
    api('InitializeAArch64'+suffix,None)()
triple=b'aarch64-unknown-linux-gnu'
target=P()
error=S()
if api('GetTargetFromTriple',I,S,P,P)(triple,c.byref(target),c.byref(error)):
    raise RuntimeError(error.value)
tm=api('CreateTargetMachine',P,P,S,S,S,I,I,I)(target,triple,b'generic',b'',0,0,0)
module=api('ModuleCreateWithName',P,S)(b'probe')
api('SetTarget',None,P,S)(module,triple)
src='tests/ops' if '--ops' in sys.argv else 'source/registration'
asm=(root/(src+'.S')).read_bytes()
api('SetModuleInlineAsm2',None,P,S,c.c_size_t)(module,asm,len(asm))
buf=P()
if api('TargetMachineEmitToMemoryBuffer',I,P,P,I,P,P)(tm,module,1,c.byref(error),c.byref(buf)):
    raise RuntimeError(error.value)
elf=c.string_at(api('GetBufferStart',P,P)(buf),api('GetBufferSize',c.c_size_t,P)(buf))
off=struct.unpack_from('<Q',elf,40)[0]
size,n,si=struct.unpack_from('<HHH',elf,58)
sections=[struct.unpack_from('<IIQQQQIIQQ',elf,off+size*i) for i in range(n)]
def data(sh):
    return elf[sh[4]:sh[4]+sh[5]]
names=data(sections[si])
assert not any(sh[1] in (4,9) for sh in sections)
text=next(data(sh) for sh in sections if names[sh[0]:].split(b'\0')[0]==b'.text')
header=f'/* Generated from {src}.S by tests/assemble_guest.py */\n'
for i in range(0,len(text),12):
    header+='    '+', '.join('0x%02x'%x for x in text[i:i+12])+',\n'
path=root/(src+'.inc')
if '--write' in sys.argv:
    path.write_text(header)
elif header!=path.read_text():
    raise RuntimeError('Registration fixture needs regeneration')
print('PASS AArch64 '+src+':',len(text),'bytes, no relocations')
