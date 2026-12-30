/* Integer and literal-pool operations used by position-independent AArch64 code.
 * All shifts and arithmetic take place at the selected W or X width. */
static bool integer_op(Cpu *c,uint32_t op,Reg pc)
{
    unsigned d=op&31,n=op>>5&31,m=op>>16&31;
    bool big=op>>31;
    unsigned width=big?64:32;
    Reg mask=big?UINT64_MAX:UINT32_MAX,sign=UINT64_C(1)<<(width-1);
    Reg a=read_gpr(c,n)&mask,b=read_gpr(c,m)&mask,v;
    if ((op&0x3b000000)==0x18000000) {
        unsigned kind=op>>30;
        bool vec=(op>>26)&1;
        if (kind==3) return !vec; // PRFM literal is only a hint
        unsigned bytes=vec?(4u<<kind):kind==1?8:4;
        return transfer(c,pc+4*sx((op>>5)&0x7ffff,19),d,bytes,true,vec,!vec && kind==2);
    }
    if ((op&0x1fe0fc00)==0x1a000000) { // ADC(S), SBC(S)
        if (op&(1u<<30)) b^=mask;
        Reg sum=(a+b)&mask;
        v=(sum+c->carry)&mask;
        if (op&(1u<<29)) {
            c->neg=(v&sign)!=0; c->zero=!v;
            c->carry=sum<a || v<sum;
            c->overflow=((a^v)&~(a^b)&sign)!=0;
        }
    } else if ((op&0x3fe00410)==0x3a400000) { // CCMP/CCMN, immediate or register
        if (cond(c,op>>12&15)) arithmetic(c,op,a,(op&2048)?m:b);
        else {
            c->neg=!!(op&8); c->zero=!!(op&4);
            c->carry=!!(op&2); c->overflow=!!(op&1);
        }
        return true;
    } else if ((op&0x7fe0f800)==0x1ac00800) { // UDIV, SDIV
        if (!b) v=0;
        else if (!(op&1024)) v=a/b;
        else if (a==sign && b==mask) v=a;
        else v=(Reg)((int64_t)sx(a,width)/(int64_t)sx(b,width));
    } else if ((op&0xff600000)==0x9b200000) { // SMADDL/UMADDL, SMSUBL/UMSUBL
        Reg product=(op&(1u<<23))?(Reg)(uint32_t)a*(uint32_t)b:
                    (Reg)((int64_t)(int32_t)a*(int32_t)b);
        Reg base=read_gpr(c,op>>10&31);
        v=(op&0x8000)?base-product:base+product;
    } else if ((op&0xff60fc00)==0x9b407c00) { // UMULH/SMULH
        v=(Reg)(((__uint128_t)a*b)>>64);
        if (!(op&(1u<<23))) {
            if (a&sign) v-=b;
            if (b&sign) v-=a;
        }
    } else if ((op&0x7fa00000)==0x13800000) { // EXTR
        unsigned shift=op>>10&63;
        if (((op>>22)&1)!=big || shift>=width) return false;
        v=shift?(b>>shift)|(a<<(width-shift)):b;
    } else if ((op&0x7ffffc00)==0x5ac01000 || (op&0x7ffffc00)==0x5ac01400) {
        bool cls=(op&1024)!=0;
        if (cls && (a&sign)) a^=mask;
        v=(a?(unsigned)__builtin_clzll(a)-(64-width):width)-cls;
    } else if ((op&0x7ffff000)==0x5ac00000) { // RBIT and REV{16,32,64}
        unsigned k=op>>10&3;
        if (k==3 && !big) return false;
        v=0;
        if (k==0) {
            for (unsigned i=0;i<width;i++) v=(v<<1)|((a>>i)&1);
        } else {
            unsigned flip=(1u<<k)-1;
            for (unsigned i=0;i<width/8;i++) v|=((a>>(8*i))&255)<<(8*(i^flip));
        }
    } else return false;
    set_gpr(c,d,v,big);
    return true;
}
