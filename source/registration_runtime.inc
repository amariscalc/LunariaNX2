/* Each instance belongs to one test VM. Only a guest offset is retained.
 * No writable guest mapping can be used as a registered entry point. */
static unsigned char registration_code[]={
#include "registration.inc"
};
struct GuestRegistration {
    Cpu *cpu;
    NdkImage image;
    Reg method;
    bool found,resolved,in_java;
};

static void init_fixture(NdkImage *im,Cpu *cpu,unsigned char *data,size_t bytes)
{
    *im=(NdkImage){.bias=NDK_GUEST_BASE,.data=data,.size=bytes,.count=1};
    im->load[0]=(Elf64_Phdr){.p_type=PT_LOAD,.p_flags=PF_R|PF_X,.p_filesz=bytes,.p_memsz=bytes};
    cpu->im=im;
    cpu->bus=(BionicBus){.memory=cpu_mem,.context=cpu};
}

static bool register_method(Cpu *c)
{
    GuestRegistration *r=c->registration;
    Reg *x=c->x,record[3];
    if (!r || !r->found || r->method || x[1]!=CLASS_REF || x[3]!=1 || (x[2]&7)) return false;
    const void *src=cpu_mem(c,x[2],sizeof record,false);
    if (!src) return false;
    memcpy(record,src,sizeof record);
    const char *name=jni_text(c,record[0]),*sig=jni_text(c,record[1]);
    const Elf64_Phdr *ph=segment(&r->image,record[2]-r->image.bias,4);
    if (!name || !sig || strcmp(name,"scale") || strcmp(sig,"(J)J") ||
        (record[2]&3) || !ph || !(ph->p_flags&PF_X) || (ph->p_flags&PF_W) ||
        !c->jni->resolve(c->jni->context,name,sig)) return false;
    r->method=record[2];
    x[0]=0;
    return true;
}

void ndk_unregister_fixture(GuestRegistration *r)
{
    if (r) { free(r->cpu); free(r); }
}

GuestRegistration *ndk_register_fixture(JniIntBridge *j)
{
    if (!j || !j->find || !j->resolve) return NULL;
    GuestRegistration *r=calloc(1,sizeof *r);
    if (!r) return NULL;
    Cpu *c=r->cpu=calloc(1,sizeof *c);
    if (!c) { free(r); return NULL; }
    init_fixture(&r->image,c,registration_code,sizeof registration_code);
    c->jni=j; c->registration=r;
    Reg tables[32+216]={[0]=STACK_START+128,[1]=STACK_START+256,
        [16+6]=ENTRY(VM_GET_ENV_TOKEN),[32+FIND_CLASS]=ENTRY(FIND_CLASS),
        [32+STATIC_ID]=ENTRY(STATIC_ID),[32+STATIC_LONG_A]=ENTRY(STATIC_LONG_A),
        [32+REGISTER_NATIVES]=ENTRY(REGISTER_NATIVES)};
    memcpy(c->stack,tables,sizeof tables);
    Reg args[]={STACK_START,0};
    if (!guest_args(c,r->image.bias,args,2) || c->x[0]!=0x10006 || !r->method) {
        ndk_unregister_fixture(r);
        return NULL;
    }
    c->jni=NULL;
    return r;
}

bool ndk_invoke_long(GuestRegistration *r,const char *cls,const char *name,
                     const char *sig,uint64_t input,uint64_t *result)
{
    if (!r || !r->method || !result || !cls || !name || !sig ||
        strcmp(cls,"probe/Run") || strcmp(name,"scale") || strcmp(sig,"(J)J")) return false;
    Reg args[]={ENV_REF,CLASS_REF,input};
    if (r->in_java) return invoke_nested(r->cpu,r->method,args,3,result);
    r->cpu->steps=0;
    if (!guest_args(r->cpu,r->method,args,3)) return false;
    *result=r->cpu->x[0];
    return true;
}

/* The caller verifies the exact bundled ELF before selecting JNI_OnLoad. */
bool ndk_fixture_onload(const unsigned char *code,size_t bytes,uint32_t *value,size_t *steps)
{
    if (!code || !bytes || bytes>256 || bytes%4 || !value || !steps) return false;
    unsigned char copy[256];
    memcpy(copy,code,bytes);
    Cpu *c=calloc(1,sizeof *c);
    if (!c) return false;
    NdkImage im;
    init_fixture(&im,c,copy,bytes);
    Reg args[]={STACK_START,0};
    bool ok=guest_args(c,im.bias,args,2);
    if (ok) { *value=(uint32_t)c->x[0]; *steps=c->steps-1; }
    free(c);
    return ok;
}

bool ndk_roundtrip(GuestRegistration *r,JniIntBridge *j,uint64_t *result)
{
    if (!r || !j || !j->resolve || !j->invoke_long || !result || r->in_java) return false;
    Cpu *c=r->cpu;
    c->steps=0;
    c->jni=j;
    r->resolved=false;
    Reg args[]={ENV_REF,CLASS_REF};
    bool ok=guest_args(c,r->image.bias+4,args,2);
    c->jni=NULL;
    if (ok) *result=c->x[0];
    return ok;
}
