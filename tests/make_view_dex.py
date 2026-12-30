"""A standalone Activity that builds a view hierarchy from Dalvik instructions."""
from pathlib import Path
import sys
from dex_writer import emit

ACT = "Landroid/app/Activity;"
PROBE = "Lprobe/Window;"
VIEW = "Landroid/view/View;"
LINEAR = "Landroid/widget/LinearLayout;"
TEXT = "Landroid/widget/TextView;"
CTX = "Landroid/content/Context;"
BUNDLE = "Landroid/os/Bundle;"
TITLE = "LUNARIA NX2"

def method(owner, name, *params):
    return owner, name, ("V", params)

init = method(PROBE, "<init>")
create = method(PROBE, "onCreate", BUNDLE)
methods = {init, create, method(ACT,"<init>"), method(ACT,"onCreate",BUNDLE),
           method(ACT,"setContentView",VIEW), method(LINEAR,"<init>",CTX),
           method(LINEAR,"setOrientation","I"), method(VIEW,"<init>",CTX),
           method(VIEW,"setBackgroundColor","I"), method(TEXT,"<init>",CTX),
           method(TEXT,"setText","Ljava/lang/CharSequence;"),
           method(LINEAR,"addView",VIEW,"I","I")}

def body(m, table, types, strings):
    words=[]
    def invoke(op, target, *regs):
        packed=sum(reg << (4*i) for i,reg in enumerate(regs))
        words.extend([op|(len(regs)<<12),table.index(target),packed])
    def new(reg, typ):
        words.extend([0x22|(reg<<8),types.index(typ)])
        invoke(0x70,method(typ,"<init>",CTX),reg,4)
    def const(reg, value):
        words.extend([0x14|(reg<<8),value&65535,(value>>16)&65535])
    if m == init:
        invoke(0x70,method(ACT,"<init>"),0)
        return 1,1,1,words+[0x0e]
    invoke(0x6f,method(ACT,"onCreate",BUNDLE),4,5)
    new(0,LINEAR)
    const(2,1)
    invoke(0x6e,method(LINEAR,"setOrientation","I"),0,2)
    const(2,0xff102040)
    invoke(0x6e,method(VIEW,"setBackgroundColor","I"),0,2)
    new(1,VIEW)
    const(2,0xff20d090)
    invoke(0x6e,method(VIEW,"setBackgroundColor","I"),1,2)
    const(2,-1)
    const(3,8)
    invoke(0x6e,method(LINEAR,"addView",VIEW,"I","I"),0,1,2,3)
    new(1,TEXT)
    words.extend([0x31a,strings.index(TITLE)])
    invoke(0x6e,method(TEXT,"setText","Ljava/lang/CharSequence;"),1,3)
    const(3,36)
    invoke(0x6e,method(LINEAR,"addView",VIEW,"I","I"),0,1,2,3)
    invoke(0x6e,method(ACT,"setContentView",VIEW),4,0)
    return 6,2,4,words+[0x0e]

if __name__=="__main__":
    Path(sys.argv[1]).write_bytes(emit(PROBE,ACT,methods,{init:0x10001},{create:4},body,[TITLE]))
    # Separate DEX to exercise cross-DEX lookup and both lifecycle callbacks.
    app, parent = "Lprobe/Application;", "Landroid/app/Application;"
    constructor, startup = method(app,"<init>"), method(app,"onCreate")
    base_init, base_start = method(parent,"<init>"), method(parent,"onCreate")
    def app_body(m, table, types, strings):
        opcode, target = (0x1070,base_init) if m==constructor else (0x106f,base_start)
        return 1,1,1,[opcode,table.index(target),0,0x0e]
    Path(sys.argv[2]).write_bytes(emit(app,parent,{constructor,startup,base_init,base_start},
                                      {constructor:0x10001},{startup:1},app_body))
