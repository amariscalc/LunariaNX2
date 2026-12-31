/* Compile the same private decoder used by the runtime. Only test data is read. */
#include "ndk_image.c"
#include <assert.h>
static void vector_cases(Cpu *c)
{
    c->v[1][0]=UINT64_C(0x7ff8123400005678);
    assert(insn(c,0x1e614020) && c->v[0][0]==UINT64_C(0xfff8123400005678));
    c->v[1][0]=UINT64_C(0xffffffff80000000);
    assert(insn(c,0x1e20c020) && !c->v[0][0] && !c->v[0][1]);
    c->v[1][0]=0x40800000;
    assert(insn(c,0x1e21c020) && c->v[0][0]==0x40000000);
    c->x[1]=0x1234;
    assert(insn(c,0x0e040c20) && c->v[0][0]==0x123400001234ULL && !c->v[0][1]);
    c->v[1][0]=0x700000005ULL;c->v[1][1]=11;
    assert(insn(c,0x4e0c0420) && c->v[0][1]==0x700000007ULL);
    assert(insn(c,0x4e0c1c20) && c->v[0][0]==0x123400000007ULL);
    assert(insn(c,0x6e0c4420) && c->v[0][0]==0xb00000007ULL);
    c->v[2][0]=0x300000002ULL;
    assert(insn(c,0x2e221c20) && c->v[0][0]==0x400000007ULL);
    assert(insn(c,0x0ea29c20) && c->v[0][0]==0x150000000aULL);
    c->v[2][0]=UINT64_MAX;
    assert(insn(c,0x2ea2c022) && c->v[2][1]==7ull*UINT32_MAX && c->v[2][0]==5ull*UINT32_MAX);
    assert(insn(c,0x0f208442) && c->v[2][0]==0x600000004ULL && !c->v[2][1]);
    c->v[2][0]=0xff00000002ULL;
    assert(insn(c,0x2ea24420) && c->v[0][0]==0x300000014ULL);
    assert(insn(c,0x0e612820) && c->v[0][0]==0xb00070005ULL);
    assert(insn(c,0x2e613820) && c->v[0][0]==0x50000 && c->v[0][1]==0x70000);
    c->v[1][0]=0x0706050403020100ULL;c->v[2][0]=0x0f0e0d0c0b0a0908ULL;
    assert(insn(c,0x0e021820) && c->v[0][0]==0x0e0c0a0806040200ULL);
    assert(insn(c,0x0e023820) && c->v[0][0]==0x0b030a0209010800ULL);
    assert(insn(c,0x0e022820) && c->v[0][0]==0x0e060c040a020800ULL);
    c->v[2][0]=0xff100204;
    assert(insn(c,0x4e020020) && c->v[0][0]==0x204);
    c->x[1]=STACK_START;
    for (unsigned i=0;i<64;i++) c->stack[i]=i;
    assert(insn(c,0x4c400020) && c->v[0][0]==0x1c1814100c080400ULL);
    memset(c->stack,0,64);
    assert(insn(c,0x4c000020));
    for (unsigned i=0;i<64;i++) assert(c->stack[i]==i);
    c->x[2]=8;
    assert(insn(c,0x3ce26820) && c->v[0][0]==0x0f0e0d0c0b0a0908ULL);
    c->x[1]++;
    assert(insn(c,0x0d400420) && c->v[0][0]==0x0f0e0d0c0b0a0108ULL);
    assert(insn(c,0x0d40c020) && c->v[0][0]==0x0101010101010101ULL && !c->v[0][1]);
    c->x[1]=STACK_START+STACK_BYTES-63;
    assert(!insn(c,0x4c400020));
    assert(!insn(c,0x0e080c20));
    assert(!insn(c,0x0ee29c20));
}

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
    vector_cases(c);memset(c->v,0,sizeof c->v);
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
