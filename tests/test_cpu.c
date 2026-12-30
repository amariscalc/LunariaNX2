/* Compile the same private decoder used by the runtime. Only test data is read. */
#include "ndk_image.c"
#include <assert.h>

static unsigned char ops[]={
#include "ops.inc"
};

static bool find(void *ctx,const char *name)
{
    return !strcmp(name,"probe/Run") && *(int*)ctx!=1;
}
static bool resolve(void *ctx,const char *name,const char *sig)
{
    return !strcmp(name,"scale") && !strcmp(sig,"(J)J") && *(int*)ctx!=2;
}
static void registration(void)
{
    int failure=1;
    JniIntBridge bridge={.context=&failure,.find=find,.resolve=resolve};
    assert(!ndk_register_fixture(&bridge));
    failure=2;
    assert(!ndk_register_fixture(&bridge));
    failure=0;
    GuestRegistration *r=ndk_register_fixture(&bridge);
    assert(r);
    Reg v=88;
    assert(!ndk_invoke_long(r,"probe/Run","wrong","(J)J",0,&v));
    assert(!ndk_invoke_long(r,"probe/Run","scale","(I)I",0,&v));
    assert(!ndk_invoke_long(r,"other","scale","(J)J",0,&v));
    assert(v==88);
    for (unsigned i=0;i<64;i++) {
        Reg x=UINT64_C(1)<<i;
        assert(ndk_invoke_long(r,"probe/Run","scale","(J)J",x,&v));
        assert(v==(x^UINT64_C(0x1122334455667788)));
    }
    ndk_unregister_fixture(r);
}

int main(void)
{
    registration();
    unsigned idx,carry;
    Reg a,b,k;
    Cpu *c=calloc(1,sizeof *c);
    assert(c);
    unsigned char data[24]={0};
    for (int i=0;i<16;i++) data[8+i]=(unsigned char)(0x80+i);
    NdkImage im;
    init_fixture(&im,c,data,sizeof data);
    while (scanf("%u %" SCNx64 " %" SCNx64 " %" SCNx64 " %u",&idx,&a,&b,&k,&carry)==5) {
        assert(idx<sizeof ops/4);
        uint32_t op;
        memcpy(&op,ops+idx*4,4);
        c->neg=c->zero=c->overflow=false;
        c->carry=carry;
        c->pc=im.bias;
        c->x[0]=0; c->x[1]=a; c->x[2]=b; c->x[3]=k;
        c->v[0][0]=c->v[0][1]=0;
        if (idx==23 || idx==24) c->x[1]=im.bias+8;
        assert(insn(c,op));
        unsigned flags=c->neg*8+c->zero*4+c->carry*2+c->overflow;
        printf("%" PRIx64 " %x %" PRIx64 " %" PRIx64 "\n",c->x[0],flags,c->v[0][0],c->v[0][1]);
    }
    free(c);
}
