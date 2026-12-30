/* Single class and method scope per fixture. Only opaque IDs cross the ABI. */
enum { ENV_VERSION=4, FIND_CLASS=6, STATIC_ID=113, STATIC_INT_A=131, STATIC_LONG_A=134,
       REGISTER_NATIVES=215, VM_GET_ENV_TOKEN=240, CLASS_REF=1, METHOD_ID=2 };
#define ENTRY(i) (JNI_TABLE_BASE+8*(i))
#define ENV_REF (STACK_START+8)
static const char *jni_text(Cpu *c,Reg addr)
{
    for (unsigned len=0;len<128;len++) {
        const char *s=cpu_mem(c,addr,len+1,false);
        if (!s) return NULL;
        if (!s[len]) return s;
    }
    return NULL;
}
#include "registration_runtime.inc"
static bool jni_dispatch(Cpu *c)
{
    JniIntBridge *j=c->jni;
    Reg *x=c->x;
    if (c->pc==ENTRY(VM_GET_ENV_TOKEN)) {
        if (x[0]!=STACK_START || (x[1]&7) || x[1]<STACK_START ||
            x[1]>STACK_START+STACK_BYTES-8) return false;
        Reg env=x[2]==0x10006 ? ENV_REF : 0;
        memcpy(c->stack+(x[1]-STACK_START),&env,8);
        x[0]=env?0:(uint32_t)-3;
        return true;
    }
    if (x[0]!=ENV_REF) return false;
    switch(c->pc) {
    case ENTRY(REGISTER_NATIVES): return register_method(c);
    case ENTRY(ENV_VERSION): x[0]=0x10006; return true;
    case ENTRY(FIND_CLASS): {
        const char *name=jni_text(c,x[1]);
        if (!name || !j->find(j->context,name)) return false;
        if (c->registration) c->registration->found=true;
        x[0]=CLASS_REF; return true;
    }
    case ENTRY(STATIC_ID): {
        const char *name=jni_text(c,x[2]),*sig=jni_text(c,x[3]);
        const char *expected=c->registration?"()J":"(I)I";
        if (x[1]!=CLASS_REF || !name || !sig || strcmp(sig,expected) ||
            !j->resolve(j->context,name,sig)) return false;
        if (c->registration) c->registration->resolved=true;
        x[0]=METHOD_ID; return true;
    }
    case ENTRY(STATIC_LONG_A): {
        GuestRegistration *r=c->registration;
        if (!r || !r->resolved || r->in_java || !j->invoke_long ||
            x[1]!=CLASS_REF || x[2]!=METHOD_ID || x[3]) return false;
        uint64_t result=0;
        r->in_java=true;
        bool ok=j->invoke_long(j->context,&result);
        r->in_java=false;
        if (ok) x[0]=result;
        return ok;
    }
    case ENTRY(STATIC_INT_A): {
        if (x[1]!=CLASS_REF || x[2]!=METHOD_ID || x[3]!=STACK_START+24) return false;
        int32_t arg,result;
        memcpy(&arg,c->stack+24,4);
        if (!j->invoke(j->context,arg,&result)) return false;
        x[0]=(uint32_t)result; return true;
    }
    default: return false;
    }
}
/* AArch64 leaf harness with nested BLR calls through JavaVM and JNIEnv. */
#define MOVE(d,s) (0xaa0003e0u|((s)<<16)|(d))
#define LOAD(d,b,i) (0xf9400000u|((i)<<10)|((b)<<5)|(d))
#define CALL(i) LOAD(16,24,i),0xd63f0200u
bool ndk_jni_fixture(JniIntBridge *j,uint32_t version,int32_t input,int32_t *output)
{
    if (!j || !j->find || !j->resolve || !j->invoke || !output) return false;
    uint32_t program[]={
        MOVE(28,30),MOVE(19,1),MOVE(20,3),MOVE(21,4),MOVE(22,5),MOVE(27,6),
        LOAD(24,0,0),CALL(6),MOVE(18,0),
        0x34000040u,0xd65f0380u, /* cbz w0,+8, otherwise ret x28 */
        LOAD(23,19,0),LOAD(24,23,0),MOVE(0,23),CALL(ENV_VERSION),MOVE(25,0),
        MOVE(0,23),MOVE(1,20),CALL(FIND_CLASS),MOVE(26,0),
        MOVE(0,23),MOVE(1,26),MOVE(2,21),MOVE(3,22),CALL(STATIC_ID),
        MOVE(2,0),MOVE(1,26),MOVE(0,23),MOVE(3,27),CALL(STATIC_INT_A),
        MOVE(30,28),0xd65f03c0u
    };
    NdkImage im={.bias=NDK_GUEST_BASE,.data=(unsigned char *)program,.size=sizeof program,.count=1};
    im.load[0]=(Elf64_Phdr){.p_type=PT_LOAD,.p_flags=PF_R|PF_X,.p_filesz=sizeof program,.p_memsz=sizeof program};
    Cpu *c=calloc(1,sizeof *c);
    if (!c) return false;
    c->im=&im;c->jni=j;
    c->bus.memory=cpu_mem;c->bus.context=c;
    Reg tables[180]={[0]=STACK_START+128,[1]=STACK_START+256,[16+6]=ENTRY(VM_GET_ENV_TOKEN),
        [32+ENV_VERSION]=ENTRY(ENV_VERSION),[32+FIND_CLASS]=ENTRY(FIND_CLASS),
        [32+STATIC_ID]=ENTRY(STATIC_ID),[32+STATIC_INT_A]=ENTRY(STATIC_INT_A)};
    memcpy(c->stack,tables,sizeof tables);
    memcpy(c->stack+24,&input,4);
    memcpy(c->stack+1500,"probe/Run",10);
    memcpy(c->stack+1520,"evaluate",9);
    memcpy(c->stack+1540,"(I)I",5);
    Reg args[]={STACK_START,STACK_START+16,version,STACK_START+1500,
                STACK_START+1520,STACK_START+1540,STACK_START+24};
    bool ok=guest_args(c,im.bias,args,7) && !c->x[18] && c->x[25]==0x10006;
    if (ok) *output=(int32_t)c->x[0];
    free(c);
    return ok;
}
#undef MOVE
#undef LOAD
#undef CALL
#undef ENTRY
#undef ENV_REF
