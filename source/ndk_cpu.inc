/* Bounded ARMv8-A base instruction interpreter for NDK C++ initialization.
 * Only reads instructions in the copied executable segment. No host code
 * mappings, direct function pointers, OS traps or native ARM execution. */
#include <inttypes.h>
#include <math.h>
#include <stdatomic.h>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <unistd.h>
#endif
#define JNI_TABLE_BASE UINT64_C(0x700060000000)
#define STACK_START UINT64_C(0x700030000000)
#define STACK_BYTES 131072u
#define RETURN_SENTINEL UINT64_C(0x700040000000)
typedef uint64_t Reg;
typedef struct GuestCPU {
    NdkImage *im,*xml,*support[SUPPORT_MAX];
    BionicBus bus;
    Reg vm_tables[272];
    bool in_onload; AndroidJNI app_call; void *app_context;
    JniIntBridge *jni;
    struct GuestRegistration *registration;
    BionicHeap heap;
    BionicExits exits;
    Reg exclusive;unsigned exclusive_size;
    Reg x[32],pc,v[32][2];
    BootControl *control;
    unsigned steps,step_limit,completed,imports,nesting;
    bool neg,zero,carry,overflow,ready;
    
    unsigned char tls[16][512];
    unsigned char stack[STACK_BYTES];
    FILE *log;
} Cpu;
static void cpu_free(Cpu *c)
{
    if (!c) return;
    for (int i=SUPPORT_MAX-1;i>=0;i--) ndk_discard(c->support[i]);
    bionic_heap_clear(&c->heap);
    android_destroy(c->bus.runtime);
    free(c);
}
static NdkImage *module_for(Cpu *c,Reg p)
{
    for (int i=0;i<SUPPORT_MAX;i++) if (c->support[i] && p-c->support[i]->bias<c->support[i]->size) return c->support[i];
    if (c->xml && p-XML_BASE<c->xml->size) return c->xml;
    return c->im;
}
static void *cpu_mem(void *ctx,Reg p,size_t n,bool write)
{
    Cpu *c=ctx;
    
    if (p>=JNI_TABLE_BASE+4096 && p-(JNI_TABLE_BASE+4096)<sizeof c->vm_tables) {
        Reg off=p-(JNI_TABLE_BASE+4096);
        if (write || n>sizeof c->vm_tables-off) return NULL;
        return (unsigned char *)c->vm_tables+off;
    }
    if (p>=STACK_START-8192 && p<STACK_START && n<=STACK_START-p) return (unsigned char *)c->tls+(p-(STACK_START-8192));
    if (p>=STACK_START && p-STACK_START<STACK_BYTES && n<=STACK_BYTES-(p-STACK_START))
        return c->stack+(p-STACK_START);
    NdkImage *im=module_for(c,p);
    const Elf64_Phdr *ph=segment(im,p-im->bias,n);
    if (!ph || !(ph->p_flags&(write?PF_W:PF_R))) return NULL;
    return im->data+(p-im->bias);
}
static Reg sx(Reg v,unsigned bits)
{
    Reg sign=UINT64_C(1)<<(bits-1);
    return (v^sign)-sign;
}
static Reg read_gpr(Cpu *c,unsigned reg) { return reg==31?0:c->x[reg]; }
static void set_gpr(Cpu *c,unsigned reg,Reg value,bool big)
{
    if (reg!=31) c->x[reg]=big?value:(uint32_t)value;
}
static bool cond(Cpu *c,unsigned k)
{
    bool table[]={c->zero,c->carry,c->neg,c->overflow,c->carry && !c->zero,
                  c->neg==c->overflow,!c->zero && c->neg==c->overflow,true};
    return k>=14 || (table[k/2]!=(bool)(k&1));
}
static Reg arithmetic(Cpu *c,uint32_t op,Reg a,Reg b)
{
    bool sub=(op>>30)&1,big=op>>31;
    Reg mask=big?UINT64_MAX:UINT32_MAX,sign=big?UINT64_C(1)<<63:UINT64_C(1)<<31;
    a&=mask;b&=mask;
    Reg t=(sub?a-b:a+b)&mask;
    if (op&(1u<<29)) {
        c->neg=!!(t&sign);c->zero=!t;c->carry=sub?a>=b:t<a;
        c->overflow=!!((a^t)&(sub?(a^b):~(a^b))&sign);
    }
    return t;
}
static bool transfer(Cpu *c,Reg addr,unsigned reg,unsigned bytes,bool load,bool vector,bool sign)
{
    void *p=bionic_address(&c->bus,addr,bytes,!load);
    if (!p || (!vector && bytes>8)) return false;
    Reg value[2]={0};
    if (load) {
        memcpy(value,p,bytes);
        if (vector) memcpy(c->v[reg],value,16);
        else set_gpr(c,reg,sign?sx(value[0],bytes*8):value[0],true);
    } else {
        c->exclusive_size=0;
        value[0]=read_gpr(c,reg);
        memcpy(p,vector?c->v[reg]:value,bytes);
    }
    return true;
}
#include "arm64_integer.inc"
#include "arm64_vector.inc"
static bool insn(Cpu *c,uint32_t op)
{
    unsigned d=op&31,n=op>>5&31,m=op>>16&31;
    bool big=op>>31;
    Reg pc=c->pc;
    c->pc+=4;
    if ((op&0xbf3ffc00)==0x2e213800) { /* SHLL, SHLL2 */
        unsigned bytes=1u<<((op>>22)&3);
        if (bytes==8) return false;
        unsigned char result[16]={0},*src=(unsigned char*)&c->v[n][(op>>30)&1];
        for (unsigned i=0;i<8;i+=bytes) memcpy(result+i*2+bytes,src+i,bytes);
        memcpy(c->v[d],result,16);return true;
    }
    if ((op&0xbf000000)==0x0d000000) return lane_transfer(c,op,d,n,m);
    if ((op&0xbf200000)==0x0c000000) return structures(c,op,d,n,m);
    if ((op&0x9f20fc00)==0x0e20c000 || (op&0x9f20dc00)==0x0e208000)
        return long_multiply(c,op,d,n,m);
    if ((op&0x9f20fc00u)==0x0e204400 || (op&0xbf20fc00u)==0x0e209c00 || (op&0x9f20fc00u)==0x0e209400 ||
        (op&0x9f20fc00u)==0x0e208400 || (op&0x9f20fc00u)==0x0e208c00 ||
        (op&0x9f20fc00u)==0x0e203400 || (op&0x9f20fc00u)==0x0e203c00) {
        unsigned width=8u<<(op>>22&3),count=(op>>30&1)?2:1,how=op>>10&63;
        if (width==64 && (count==1 || how==37 || how==39)) return false;
        bool u=op>>29&1;
        Reg mask=UINT64_MAX>>(64-width),result[2]={0};
        for (unsigned j=0;j<count;j++) for (unsigned i=0;i<64;i+=width) {
            Reg a=(c->v[n][j]>>i)&mask,b=(c->v[m][j]>>i)&mask,v;
            if (how==33) v=u?a-b:a+b;
            else if (how==17) {
                int shift=(int8_t)b;
                if (shift>=0) v=shift>=(int)width?0:a<<shift;
                else if (u) v=-shift>=(int)width?0:a>>(-shift);
                else v=(Reg)((int64_t)sx(a,width)>>(-shift>=64?63:-shift));
            }
            else if (how==39) v=a*b;
            else if (how==37) v=u?(c->v[d][j]>>i)-a*b:(c->v[d][j]>>i)+a*b;
            else if (how==35) v=(u?a==b:(a&b)!=0)?mask:0;
            else {
                if (!u) { a^=UINT64_C(1)<<(width-1);b^=UINT64_C(1)<<(width-1); }
                v=(a>b || (how==15 && a==b))?mask:0;
            }
            result[j]|=(v&mask)<<i;
        }
        memcpy(c->v[d],result,sizeof result);
        return true;
    }
    if ((op&0x9f800400)==0x0f000400 && (op&0x780000)) return vector_shift(c,op,d,n);
    if ((op&0x9ff80c00u)==0x0f000400u) {
        unsigned cm=op>>12&15,imm=((op>>16&7)<<5)|(op>>5&31);
        bool inv=op>>29&1,q=op>>30&1;
        Reg v=0;
        if (cm<12) {
            unsigned width=cm<8?32:16;
            for (unsigned i=0;i<64;i+=width) v|=(Reg)imm<<(i+8*((cm>>1)%(width/8)));
        } else if (cm<14) {
            unsigned sh=8*(cm-11);
            v=((Reg)imm<<sh)|((1u<<sh)-1);v|=v<<32;
        } else if (cm==14) {
            for (unsigned i=0;i<8;i++) v|=(Reg)(inv?((imm>>i&1)?255:0):imm)<<(8*i);
            inv=false;
        } else return false;
        for (unsigned i=0;i<2;i++) {
            if (i && !q) c->v[d][i]=0;
            else if (cm<12 && (cm&1)) c->v[d][i]=inv?(c->v[d][i]&~v):(c->v[d][i]|v);
            else c->v[d][i]=inv?~v:v;
        }
        return true;
    }
    if ((op&0xfffff0ffu)==0xd50330bfu || (op&0xfffff0ffu)==0xd503309fu || op==0xd5033fdfu) {
        atomic_thread_fence(memory_order_seq_cst);return true;
    }
    if ((op&0xfffff01fu)==0xd503201fu) return true; /* base ISA HINT */
    if ((op&0x7c000000)==0x14000000) {
        if (big) c->x[30]=pc+4;
        c->pc=pc+4*sx(op&0x3ffffff,26);return true;
    }
    if ((op&0xfffffc1f)==0xd61f0000 || (op&0xfffffc1f)==0xd65f0000 || (op&0xfffffc1f)==0xd63f0000) {
        c->pc=read_gpr(c,n);
        if ((op&0xfffffc1f)==0xd63f0000) c->x[30]=pc+4;
        return true;
    }
    if ((op&0xff000010)==0x54000000) {
        if (cond(c,op&15)) c->pc=pc+4*sx(op>>5&0x7ffff,19);
        return true;
    }
    if ((op&0x7e000000)==0x34000000) {
        Reg val=read_gpr(c,d)&(big?UINT64_MAX:UINT32_MAX);
        if (!!val==((op>>24)&1)) c->pc=pc+4*sx(op>>5&0x7ffff,19);
        return true;
    }
    if ((op&0x7e000000)==0x36000000) {
        unsigned bit=(big?32:0)+(op>>19&31);
        if (((read_gpr(c,d)>>bit)&1)==((op>>24)&1)) c->pc=pc+4*sx(op>>5&0x3fff,14);
        return true;
    }
    if ((op&0x1f000000)==0x10000000) {
        Reg delta=sx(((op>>5&0x7ffff)<<2)|(op>>29&3),21);
        set_gpr(c,d,big?(pc&~UINT64_C(4095))+4096*delta:pc+delta,true);return true;
    }
    if ((op&0x1f800000)==0x11000000) {
        Reg imm=(op>>10&4095)<<((op>>22&1)?12:0);
        Reg value=arithmetic(c,op,c->x[n],imm);
        if (d==31 && !(op&(1u<<29))) c->x[d]=value;
        else set_gpr(c,d,value,big);
        return true;
    }
    if ((op&0x1f800000)==0x12800000) {
        unsigned sh=(op>>21&3)*16,mode=op>>29&3;
        if ((!big && sh>=32)||mode==1) return false;
        Reg v=(Reg)(op>>5&0xffff)<<sh;
        if (mode==0) v=~v;
        if (mode==3) v|=read_gpr(c,d)&~(UINT64_C(65535)<<sh);
        set_gpr(c,d,v,big);return true;
    }
    if ((op&0x1f200000)==0x0b000000 || (op&0x1f000000)==0x0a000000) {
        unsigned sh=op>>10&63,how=op>>22&3;
        if ((how==3 && ((op>>24)&1)) || (!big && sh>=32)) return false;
        Reg a=read_gpr(c,n),v=read_gpr(c,m)&(big?UINT64_MAX:UINT32_MAX);
        if (how==3) v=sh?(v>>sh)|(v<<((big?64:32)-sh)):v;
        else if (how==2) v=(Reg)((big?(int64_t)v:(int64_t)(int32_t)v)>>sh);
        else v=how?v>>sh:v<<sh;
        if ((op>>24)&1) v=arithmetic(c,op,a,v);
        else {
            unsigned k=op>>29&3;
            if (op>>21&1) v=~v;
            v=k==1?a|v:k==2?a^v:a&v;
            if (k==3) { arithmetic(c,(op&0x80000000)|0x20000000,v,0);c->carry=false; }
        }
        set_gpr(c,d,v,big);return true;
    }
    if ((op&0x1f800000)==0x12000000) {
        unsigned S=op>>10&63,R=op>>16&63,width=big?64:32;
        unsigned field=((op>>22&1)<<6)|(~S&63);
        if (field<2) return false;
        unsigned size=1u<<(31-__builtin_clz(field));
        unsigned len=(S&(size-1))+1;
        if (size>width || len==size) return false;
        Reg mask=0;
        for (unsigned i=0;i<width;i++)
            if (((i+R)&(size-1))<len) mask|=UINT64_C(1)<<i;
        unsigned k=op>>29&3;
        Reg a=read_gpr(c,n),v=k==1?a|mask:k==2?a^mask:a&mask;
        if (k==3) arithmetic(c,(op&0x80000000)|0x20000000,v,0);
        set_gpr(c,d,v,big);return true;
    }
    /* DUP from general register or indexed element, INS from register or lane. */
    if ((op&0xbfe0f400)==0x0e000400 || (op&0xffe0fc00)==0x4e001c00 ||
        (op&0xffe08400)==0x6e000400) {
        if (!(m&15)) return false;
        unsigned bytes=1u<<__builtin_ctz(m),offset=(m>>1)&~(bytes-1);
        bool q=(op>>30)&1;
        unsigned char *dst=(unsigned char*)c->v[d],*src=(unsigned char*)c->v[n];
        if ((op>>29)&1) {
            unsigned index=(op>>11)&15;
            if (index%bytes) return false;
            memmove(dst+offset,src+index,bytes);return true;
        }
        Reg value=read_gpr(c,n);
        if (op&0x1000) {memcpy(dst+offset,&value,bytes);return true;}
        if (!q && bytes==8) return false;
        if (!(op&0x800)) memcpy(&value,src+offset,bytes);
        for (unsigned i=0;i<(q?16:8);i+=bytes) memcpy(dst+i,&value,bytes);
        if (!q) c->v[d][1]=0;
        return true;
    }
    if ((op&0xfffffc00)==0x9e660000 || (op&0xffeffc00)==0x4e083c00) {
        set_gpr(c,d,c->v[n][(op>>20)&1],true);return true;
    }
    if ((op&0xbf3ffc00)==0x0e212800 || (op&0xbf208c00)==0x0e000800)
        return permute(c,op,d,n,m);
    if ((op&0xbfe08c00)==0x0e000000) { /* TBL, TBX */
        unsigned size=16*(1+((op>>13)&3));
        unsigned char result[16]={0};
        for (unsigned i=0;i<((op>>30)&1?16:8);i++) {
            unsigned k=((unsigned char*)c->v[m])[i];
            if (k<size) result[i]=((unsigned char*)c->v[(n+k/16)%32])[k%16];
            else if (op&0x1000) result[i]=((unsigned char*)c->v[d])[i];
        }
        memcpy(c->v[d],result,16);return true;
    }
    if ((op&0xbfe08400)==0x2e000000) { /* EXT */
        unsigned char pair[32];
        unsigned count=(op>>30)&1?16:8,start=(op>>11)&15;
        if (start>=count) return false;
        memcpy(pair,c->v[n],count);memcpy(pair+count,c->v[m],count);
        memcpy(c->v[d],pair+start,count);
        if (count==8) c->v[d][1]=0;
        return true;
    }
    /* AND/BIC/ORR/ORN and EOR/BSL/BIT/BIF. */
    if ((op&0x9f20fc00)==0x0e201c00) {
        for (int i=0;i<2;i++) {
            Reg a=c->v[n][i],b=c->v[m][i];
            Reg old=c->v[d][i];
            switch (((op>>27)&4)|((op>>22)&3)) {
            case 0:c->v[d][i]=a&b;break;
            case 1:c->v[d][i]=a&~b;break;
            case 2:c->v[d][i]=a|b;break;
            case 3:c->v[d][i]=a|~b;break;
            case 4:c->v[d][i]=a^b;break;
            case 5:c->v[d][i]=(a&old)|(b&~old);break;
            case 6:c->v[d][i]=(a&b)|(old&~b);break;
            case 7:c->v[d][i]=(old&b)|(a&~b);break;
            }
        }
        if (!(op>>30&1)) c->v[d][1]=0;
        return true;
    }
    if ((op&0x1f800000)==0x13000000) {
        unsigned w=big?64:32,mode=op>>29&3,s=op>>10&63,r=op>>16&63;
        if (s>=w || r>=w || mode==3) return false;
        unsigned start=r>s?w-r:0,lsb=r>s?0:r,len=s-lsb+1;
        Reg mask=(UINT64_MAX>>(64-len))<<start;
        Reg val=((read_gpr(c,n)>>lsb)<<start)&mask;
        if (mode==1) val|=read_gpr(c,d)&~mask;
        if (mode==0) val=sx(val,len+start);
        set_gpr(c,d,val,big);return true;
    }
    if ((op&0x3fe00800)==0x1a800000) {
        Reg v=read_gpr(c,m);
        if (op>>30&1) v=~v;
        if (op>>10&1) v++;
        set_gpr(c,d,cond(c,op>>12&15)?read_gpr(c,n):v,big);
        return true;
    }
    /* Exclusive monitor for one guest CPU, no concurrent writers. */
    if ((op&0x3ffffc00)==0x08dffc00 || (op&0x3ffffc00)==0x089ffc00)
        return transfer(c,c->x[n],d,1u<<(op>>30),op>>22&1,false,false);
    if ((op&0xffffffe0)==0x6f00e400 || (op&0xffffffe0)==0x4f00e400) {
        c->v[d][0]=c->v[d][1]=0;return true;
    }
    if ((op&0x3fff7c00)==0x085f7c00) {
        c->exclusive=c->x[n];c->exclusive_size=1u<<(op>>30);
        return transfer(c,c->x[n],d,c->exclusive_size,true,false,false);
    }
    if ((op&0x3fe07c00)==0x08007c00) {
        unsigned bytes=1u<<(op>>30);
        bool match=c->exclusive==c->x[n] && bytes==c->exclusive_size;
        c->exclusive_size=0;
        if (match && !transfer(c,c->x[n],d,bytes,false,false,false)) return false;
        set_gpr(c,m,!match,false);return true;
    }

    if ((op&0x3b200c00)==0x38200800) {
        unsigned kind=op>>22&3,scale=op>>30,ext=op>>13&7;
        Reg idx=read_gpr(c,m);
        if (ext==2) idx=(uint32_t)idx;
        else if (ext==6) idx=(Reg)(int32_t)idx;
        else if (ext!=3 && ext!=7) return false;
        if ((op>>26)&1) {
            if (kind>=2 && scale) return false;
            if (kind>=2) scale=4;
            if (op>>12&1) idx<<=scale;
            return transfer(c,c->x[n]+idx,d,1u<<scale,kind&1,true,false);
        }
        if ((kind==3 && scale>1) || (kind==2 && scale>2)) return false;
        if (op>>12&1) idx<<=scale;
        if (!transfer(c,c->x[n]+idx,d,1u<<scale,kind!=0,false,kind>=2)) return false;
        if (kind==3 && d!=31) c->x[d]=(uint32_t)c->x[d];
        return true;
    }
    if ((op&0x1fe00000)==0x0b200000) {
        unsigned shift=op>>10&7,ext=op>>13&7,bits=8u<<(ext&3);
        if (shift>4) return false;
        Reg v=read_gpr(c,m)&(UINT64_MAX>>(64-bits));
        if (ext>=4) v=sx(v,bits);
        Reg value=arithmetic(c,op,c->x[n],v<<shift);
        if (d==31 && !(op&(1u<<29))) c->x[d]=value;
        else set_gpr(c,d,value,big);
        return true;
    }
    if ((op&0x7fe00000)==0x1b000000) {
        Reg product=read_gpr(c,n)*read_gpr(c,m),base=read_gpr(c,op>>10&31);
        set_gpr(c,d,(op>>15&1)?base-product:base+product,big);return true;
    }
    if ((op&0x9fbffc00)==0x0ea0f800) { /* Vector FABS / FNEG */
        bool q=(op>>30)&1,dbl=(op>>22)&1,negate=(op>>29)&1;
        if (dbl && !q) return false;
        Reg sign=dbl?UINT64_C(0x8000000000000000):UINT64_C(0x8000000080000000);
        for (int i=0;i<2;i++) c->v[d][i]=negate?c->v[n][i]^sign:c->v[n][i]&~sign;
        if (!q) c->v[d][1]=0;
        return true;
    }
    /* Scalar FMOV, FABS, FNEG and FSQRT (S/D). Keep sign operations bit-exact. */
    if ((op&0xffbe7c00)==0x1e204000) {
        bool dbl=(op>>22)&1;
        unsigned mode=(op>>15)&3;
        Reg bits=c->v[n][0],sign=(Reg)1<<(dbl?63:31);
        if (mode==1) bits&=~sign;
        if (mode==2) bits^=sign;
        if (mode==3) {
            if (dbl) {
                double x;memcpy(&x,&bits,8);x=sqrt(x);memcpy(&bits,&x,8);
            } else {
                float x;memcpy(&x,&bits,4);x=sqrtf(x);memcpy(&bits,&x,4);
            }
        }
        c->v[d][0]=dbl?bits:(uint32_t)bits;
        c->v[d][1]=0;return true;
    }
    if ((op&0xffe01fe0)==0x1e601000) {
        unsigned imm=op>>13&255;
        Reg exponent=((imm&64)?0x3fc:0x400)|((imm>>4)&3);
        c->v[d][0]=((Reg)(imm>>7)<<63)|(exponent<<52)|((Reg)(imm&15)<<48);
        c->v[d][1]=0;return true;
    }
    if ((op&0x7ffffc00)==0x1e620000) {
        double val=big?(double)(int64_t)read_gpr(c,n):(double)(int32_t)read_gpr(c,n);
        memcpy(c->v[d],&val,8);c->v[d][1]=0;return true;
    }
    if ((op&0xffe0cc00)==0x1e600800) {
        double a,b;
        memcpy(&a,c->v[n],8);memcpy(&b,c->v[m],8);
        unsigned k=op>>12&3;
        double v=k==0?a*b:k==1?a/b:k==2?a+b:a-b;
        memcpy(c->v[d],&v,8);c->v[d][1]=0;return true;
    }
    if ((op&0xffffffe0)==0xd53bd040) {
        set_gpr(c,d,STACK_START-8192+android_current(c->bus.runtime)*512+64,true);
        return true;
    }


    if ((op&0x7fe0f000)==0x1ac02000) {
        unsigned w=big?64:32,sh=read_gpr(c,m)&(w-1),k=op>>10&3;
        Reg v=read_gpr(c,n)&(big?UINT64_MAX:UINT32_MAX);
        if (sh) {
            if (k==0) v<<=sh;
            if (k==1) v>>=sh;
            if (k==2) v=(Reg)((int64_t)sx(v,w)>>sh);
            if (k==3) v=(v>>sh)|(v<<(w-sh));
        }
        set_gpr(c,d,v,big);return true;
    }
    if ((op&0x7f3efc00)==0x1e220000 && !(op&(1u<<23))) {
        Reg x=read_gpr(c,n);
        double value=(op>>16&1)?(big?(double)x:(double)(uint32_t)x):
                                (big?(double)(int64_t)x:(double)(int32_t)x);
        c->v[d][0]=c->v[d][1]=0;
        if (op>>22&1) memcpy(c->v[d],&value,8);
        else {float f=(float)value;memcpy(c->v[d],&f,4);}
        return true;
    }
    if ((op&0xffe0cc00)==0x1e200800) {
        float a,b;
        memcpy(&a,c->v[n],4);memcpy(&b,c->v[m],4);
        unsigned k=op>>12&3;
        float v=k==0?a*b:k==1?a/b:k==2?a+b:a-b;
        c->v[d][0]=c->v[d][1]=0;memcpy(c->v[d],&v,4);return true;
    }
    if ((op&0x7f26fc00)==0x1e200000 && !(op&(1u<<23))) {
        float f;double v;
        if (op>>22&1) memcpy(&v,c->v[n],8);
        else {memcpy(&f,c->v[n],4);v=f;}
        unsigned mode=op>>19&3;
        v=mode==0?nearbyint(v):mode==1?ceil(v):mode==2?floor(v):trunc(v);
        bool uns=op>>16&1;
        double max=ldexp(1.0,(big?64:32)-(uns?0:1));
        if (!isfinite(v) || v>=max || v<(uns?0:-max)) return false;
        set_gpr(c,d,uns?(Reg)v:(Reg)(int64_t)v,big);
        return true;
    }
    if ((op&0xfffffc00)==0x9e670000 || (op&0xfffffc00)==0x1e270000) {
        c->v[d][0]=read_gpr(c,n)&(big?UINT64_MAX:UINT32_MAX);
        c->v[d][1]=0;return true;
    }
    if ((op&0xbffffc00)==0x0e205800 || (op&0xbffffc00)==0x0e31b800) {
        unsigned char src[16],dst[16]={0};
        memcpy(src,c->v[n],16);
        for (int i=0;i<((op>>30&1)?16:8);i++) {
            if (op>>16&1) dst[0]+=src[i];else dst[i]=__builtin_popcount(src[i]);
        }
        memcpy(c->v[d],dst,16);return true;
    }
    if ((op&0xbffffc00)==0x2e303800) {
        unsigned char src[16];Reg sum=0;
        memcpy(src,c->v[n],16);
        for (int i=0;i<((op>>30&1)?16:8);i++) sum+=src[i];
        c->v[d][0]=sum;c->v[d][1]=0;return true;
    }
    if ((op&0xffe0fc00)==0x0e003c00 && (m&7)) {
        unsigned bytes=1u<<__builtin_ctz(m);
        unsigned index=m/(2*bytes);
        Reg value=0;
        memcpy(&value,(unsigned char*)c->v[n]+index*bytes,bytes);
        set_gpr(c,d,value,false);return true;
    }
    if ((op&0xfffffc00)==0x1e260000) {
        set_gpr(c,d,c->v[n][0],false);return true;
    }
    if ((op&0xffa0fc17)==0x1e202000) {
        double a,b;
        if (op>>22&1) {memcpy(&a,c->v[n],8);memcpy(&b,c->v[m],8);}
        else {float l,h;memcpy(&l,c->v[n],4);memcpy(&h,c->v[m],4);a=l;b=h;}
        if (op&8) b=0;
        c->neg=a<b;c->zero=a==b;c->carry=!c->neg;c->overflow=isnan(a)||isnan(b);
        return true;
    }
    if ((op&0x3a000000)==0x28000000) {
        unsigned mode=op>>23&3,scale=op>>30;
        bool vec=(op>>26)&1,load=(op>>22)&1;
        if (scale==3 || (!vec && scale==1)) return false;
        unsigned bytes=vec?(4u<<scale):(scale==2?8:4);
        Reg base=c->x[n],delta=sx(op>>15&127,7)*bytes;
        Reg addr=mode==1?base:base+delta;
        if (!transfer(c,addr,d,bytes,load,vec,false) ||
            !transfer(c,addr+bytes,op>>10&31,bytes,load,vec,false)) return false;
        if (mode&1) c->x[n]=base+delta;
        return true;
    }
    if ((op&0x3b000000)==0x39000000 || (op&0x3b200000)==0x38000000) {
        bool vec=op>>26&1,scaled=op>>24&1;
        unsigned kind=op>>22&3,bytes=1u<<(op>>30);
        if (vec && kind>=2) bytes=16;
        if (!vec && ((kind==3 && bytes>2) || (kind==2 && bytes>4))) return false;
        unsigned mode=scaled?0:op>>10&3;
        Reg base=c->x[n],delta=scaled?(Reg)(op>>10&4095)*bytes:sx(op>>12&511,9);
        if (!transfer(c,mode==1?base:base+delta,d,bytes,vec?(kind&1):kind!=0,vec,!vec&&kind>=2)) return false;
        if (!vec && kind==3 && d!=31) c->x[d]=(uint32_t)c->x[d];
        if (mode&1) c->x[n]=base+delta;
        return true;
    }
    return integer_op(c,op,pc);
}
static bool jni_dispatch(Cpu *c);
#define APP_VM (JNI_TABLE_BASE+4096)
#define APP_ENV (APP_VM+8)
static bool jni_load_call(Cpu *c)
{
    Reg *x=c->x;
    unsigned slot=(c->pc-JNI_TABLE_BASE)/8;
    if (c->pc&7) return false;
    if (slot==240 && x[0]==APP_VM) {
        uint32_t version=x[2];
        bool supported=version==0x10006 || version==0x10004 || version==0x10002;
        Reg ref=supported?APP_ENV:0;
        void *out=bionic_address(&c->bus,x[1],8,true);
        if (!out) return false;
        memcpy(out,&ref,8);
        x[0]=supported?0:(uint32_t)-3;
        return true;
    }
    if (slot==4 && x[0]==APP_ENV) { x[0]=0x10006;return true; }
    if (x[0]==APP_ENV && c->app_call && c->app_call(c->app_context,&c->bus,slot,x)) return true;
    if (c->log) fprintf(c->log,"jni_unimplemented_slot=%u\n",slot);
    return false;
}
static bool guest_args(Cpu *c,Reg address,const Reg *args,unsigned n)
{
    if (n>8 || (n && !args) || boot_cancelled(c->control)) return false;
    Reg start_sp=c->nesting?c->x[31]:STACK_START+STACK_BYTES;
    memset(c->x,0,sizeof c->x);
    c->x[31]=start_sp;
    c->x[30]=RETURN_SENTINEL;
    c->pc=address;
    if (n) memcpy(c->x,args,n*8);
    /* Modules stay mapped for a call. Cache the bounds, never decoded bytes. */
    NdkImage *module=NULL;
    Reg start=0,span=0;
    while (++c->steps<=(c->step_limit?c->step_limit:2000000u)) {
        if (!(c->steps & 0xffffu) && c->control) {
            atomic_store(&c->control->steps,c->steps);
            if (boot_cancelled(c->control)) return false;
        }
        if (c->pc==RETURN_SENTINEL) return c->x[31]==start_sp;
        if ((c->jni || c->in_onload) && c->pc-JNI_TABLE_BASE<2048) {
            if (!(c->in_onload?jni_load_call(c):jni_dispatch(c))) return false;
            c->pc=c->x[30];continue;
        }
        const char *name=bionic_name(c->pc);
        if (name) {
            
            Reg r=0;
            if (c->log && c->imports<64) fprintf(c->log,"ndk_call=%s\n",name);
            ++c->imports;
            android_math_args(c->bus.runtime,c->v[0][0],c->v[1][0]);
            if (!bionic_dispatch_args(&c->bus,c->pc,c->x,8,&r)) { if (c->log) fprintf(c->log,"ndk_import_failed=%s\n",name);return false; }
            if (!strcmp(name,"exp2f") || !strcmp(name,"powf") || !strcmp(name,"logf") || !strcmp(name,"log10f") || !strcmp(name,"atan2f") || !strcmp(name,"exp") || !strcmp(name,"scalbn") || !strcmp(name,"sin") || !strcmp(name,"cos") || !strcmp(name,"tan") || !strcmp(name,"atan") || !strcmp(name,"acos") || !strcmp(name,"asin") || !strcmp(name,"atan2") || !strcmp(name,"log") || !strcmp(name,"modf") ||
                !strcmp(name,"pow") || !strcmp(name,"log10") || !strcmp(name,"fmod") ||
                !strncmp(name,"strtod",6) || !strncmp(name,"strtof",6) || !strncmp(name,"strtold",7) ||
                !strncmp(name,"wcstod",6) || !strncmp(name,"wcstof",6) || !strncmp(name,"wcstold",7))
                android_fp_result(c->bus.runtime,c->v[0]);
            c->x[0]=r;c->pc=c->x[30];continue;
        }
        if (c->pc-start>=span || (c->pc&3)) {
            module=module_for(c,c->pc);
            Reg offset=c->pc-module->bias;
            const Elf64_Phdr *p=segment(module,offset,4);
            if (!p || !(p->p_flags&PF_X) || (offset&3)) {
                if (c->log) fprintf(c->log,"ndk_invalid_pc=%" PRIx64 "\n",offset);
                return false;
            }
            start=module->bias+p->p_vaddr;
            span=p->p_memsz-3;
        }
        Reg off=c->pc-module->bias;
        uint32_t op;
        memcpy(&op,module->data+off,4);
        if (!insn(c,op)) {
            if (c->log) fprintf(c->log,"ndk_stop_offset=%" PRIx64 " op=%08x\n",off,op);
            return false;
        }
    }
    if (c->log) fprintf(c->log,"ndk_step_limit=%u\n",c->steps-1);
    return false;
}
static bool guest_call(Cpu *c,Reg address,Reg arg)
{
    return guest_args(c,address,&arg,1);
}
static bool invoke_nested(void *ctx,Reg fn,const Reg *args,size_t count,Reg *result)
{
    Cpu *c=ctx;
    
    if (count>8 || c->nesting>=8) return false;
    Reg saved[32],vec[32][2],pc=c->pc;
    bool neg=c->neg,zero=c->zero,carry=c->carry,overflow=c->overflow;
    memcpy(saved,c->x,sizeof saved);memcpy(vec,c->v,sizeof vec);
    ++c->nesting;
    bool ok=guest_args(c,fn,args,count);
    *result=c->x[0];
    --c->nesting;
    memcpy(c->x,saved,sizeof saved);memcpy(c->v,vec,sizeof vec);
    c->neg=neg;c->zero=zero;c->carry=carry;c->overflow=overflow;
    c->pc=pc;c->exclusive_size=0;
    return ok;
}
static bool record_exit(void *ctx,Reg fn,Reg arg)
{
    Reg result;
    return invoke_nested(ctx,fn,&arg,1,&result);
}
void ndk_attach_control(NdkImage *im,BootControl *control)
{
    if (im && im->cpu) im->cpu->control=control;
}
bool ndk_initialize(NdkImage *im,FILE *log)
{
    if (!im || im->unresolved || im->jni || im->xml || im->cpu || im->init || !im->init_count || im->init_count>32) return false;
    Cpu *c=calloc(1,sizeof *c);
    if (!c) return false;
    im->cpu=c;c->im=im;c->log=log;
    for (unsigned i=0;i<16;i++) {
        Reg tp=STACK_START-8192+i*512+64;
        memcpy(c->tls[i]+64,&tp,8);
#ifdef __SWITCH__
        randomGet(c->tls[i]+104,8);
#else
        if (getentropy(c->tls[i]+104,8)) return false;
#endif
    }
    c->exits.call=record_exit;c->exits.context=c;
    c->bus=(BionicBus){.runtime=android_create(),.heap=&c->heap,.exits=&c->exits,.context=c,.memory=cpu_mem};
    if (!c->bus.runtime) return false;
    android_callback(c->bus.runtime,invoke_nested,c);
    Reg entries[32];
    for (unsigned i=0;i<im->init_count;i++)
        if (!ndk_read64(im,im->init_array+8*i,&entries[i])) return false;
    for (unsigned i=0;i<im->init_count;i++) {
        if (!guest_call(c,entries[i],0)) break;
        ++c->completed;
    }
    c->ready=c->completed==im->init_count;
    if (c->ready) c->ready=android_publish_library(c->bus.runtime,"libc++_shared.so",im,guest_export);
    if (log) fprintf(log,"ndk_steps=%u\nndk_calls=%u\nndk_atexit=%u\nndk_completed=%u\nndk_init=%s\n",
        c->steps,c->imports,c->exits.used,c->completed,c->ready?"returned":"blocked");
    return c->ready;
}
#include "jni_fixture.inc"
