/* Widening integer multiply, with optional accumulate or subtract.
 * Read both input halves before writing, including for overlapping operands. */
static bool long_multiply(Cpu *c,uint32_t op,unsigned d,unsigned n,unsigned m)
{
    unsigned width=8u<<((op>>22)&3),half=(op>>30)&1;
    if (width==64) return false;
    Reg left=c->v[n][half],right=c->v[m][half],mask=UINT64_MAX>>(64-width);
    for (unsigned i=0;i<64;i+=width) {
        Reg a=(left>>i)&mask,b=(right>>i)&mask;
        if (!(op&(1u<<29))) {a=sx(a,width);b=sx(b,width);}
        Reg product=a*b;
        unsigned char *dst=(unsigned char*)c->v[d]+i/4;
        if (!(op&0x4000)) {
            Reg addend=0;
            memcpy(&addend,dst,width/4);
            product=op&0x2000?addend-product:addend+product;
        }
        memcpy(dst,&product,width/4);
    }
    return true;
}

static bool vector_shift(Cpu *c,uint32_t op,unsigned d,unsigned n)
{
    unsigned imm=(op>>16)&127,kind=(op>>11)&31;
    if (imm<8) return false;
    unsigned width=1u<<(31-__builtin_clz(imm)),bytes=width/8;
    bool q=(op>>30)&1,u=(op>>29)&1;
    unsigned char src[16],dst[16]={0};
    memcpy(src,c->v[n],16);
    if (kind==16 || kind==17 || kind==20) {
        /* SHRN, RSHRN and S/USHLL, including their high-half forms. */
        if (width==64 || (kind!=20 && u)) return false;
        if (kind!=20 && q) memcpy(dst,c->v[d],8);
        for (unsigned i=0;i<8;i+=bytes) {
            Reg v=0;
            if (kind==20) {
                memcpy(&v,src+8*q+i,bytes);
                v=(u?v:sx(v,width))<<(imm-width);
                memcpy(dst+i*2,&v,bytes*2);
            } else {
                memcpy(&v,src+i*2,bytes*2);
                unsigned sh=width*2-imm;
                if (kind==17) v+=UINT64_C(1)<<(sh-1);
                v>>=sh;
                memcpy(dst+8*q+i,&v,bytes);
            }
        }
    } else {
        /* SSHR/USHR, SSRA/USRA, their rounded forms, SRI, SHL and SLI. */
        if (kind>10 || (kind&1) || (kind==8 && !u) || (width==64 && !q)) return false;
        for (unsigned i=0;i<(q?16:8);i+=bytes) {
            Reg v=0,old=0;
            memcpy(&v,src+i,bytes);
            memcpy(&old,(unsigned char*)c->v[d]+i,bytes);
            if (kind==10) {
                unsigned sh=imm-width;
                v=(v<<sh)|(u?old&((UINT64_C(1)<<sh)-1):0);
            } else {
                unsigned sh=2*width-imm;
                Reg round=(v>>(sh-1))&1;
                if (sh==64) v=u?0:(Reg)((int64_t)v>>63);
                else v=u?v>>sh:(Reg)((int64_t)sx(v,width)>>sh);
                if (kind==8) v|=old&(UINT64_MAX<<(width-sh));
                if (kind&4) v+=round;
                if (kind&2) v+=old;
            }
            memcpy(dst+i,&v,bytes);
        }
    }
    memcpy(c->v[d],dst,16);
    return true;
}

static bool permute(Cpu *c,uint32_t op,unsigned d,unsigned n,unsigned m)
{
    unsigned bytes=1u<<((op>>22)&3),q=(op>>30)&1;
    unsigned char result[16]={0},*a=(unsigned char*)c->v[n],*b=(unsigned char*)c->v[m];
    if ((op&0xbf3ffc00)==0x0e212800) { /* XTN, XTN2 */
        if (bytes==8) return false;
        if (q) memcpy(result,c->v[d],8);
        for (unsigned i=0;i<8;i+=bytes) memcpy(result+8*q+i,a+i*2,bytes);
    } else {
        unsigned count=(q?16:8)/bytes,part=(op>>14)&1,kind=(op>>12)&3;
        if (count==1 || !kind) return false;
        for (unsigned i=0;i<count;i++) {
            unsigned char *src;
            unsigned lane;
            if (kind==1) { /* UZP */
                src=i<count/2?a:b;lane=(2*i)%count+part;
            } else {
                src=(i&1)?b:a;
                lane=kind==2?(i&~1u)+part:i/2+part*count/2; /* TRN, ZIP */
            }
            memcpy(result+i*bytes,src+lane*bytes,bytes);
        }
    }
    memcpy(c->v[d],result,16);return true;
}

/* LD1..4 and ST1..4, multiple structures. Validate the entire transfer
 * before writing a register, changing guest memory or advancing the base. */
static bool structures(Cpu *c,uint32_t op,unsigned d,unsigned n,unsigned m)
{
    unsigned width=(op&(1u<<30))?16:8,bytes=1u<<((op>>10)&3);
    bool post=(op>>23)&1,load=(op>>22)&1;
    unsigned regs,ways;
    switch ((op>>12)&15) {
    case 0:regs=ways=4;break;
    case 4:regs=ways=3;break;
    case 8:regs=ways=2;break;
    case 2:regs=4;ways=1;break;
    case 6:regs=3;ways=1;break;
    case 10:regs=2;ways=1;break;
    case 7:regs=ways=1;break;
    default:return false;
    }
    if ((!post && m) || (ways>1 && bytes==8 && width==8)) return false;
    unsigned char *p=bionic_address(&c->bus,c->x[n],width*regs,!load);
    if (!p) return false;
    for (unsigned i=0;i<regs;i++) {
        unsigned char *v=(unsigned char*)c->v[(d+i)%32];
        if (load && width==8) memset(v+8,0,8);
        for (unsigned j=0;j<width;j+=bytes) {
            unsigned off=ways==1?width*i+j:j*ways+i*bytes;
            if (load) memcpy(v+j,p+off,bytes);
            else memcpy(p+off,v+j,bytes);
        }
    }
    if (post) c->x[n]+=m==31?width*regs:read_gpr(c,m);
    return true;
}

/* LD1..4 and ST1..4 (one lane) and LD1R..4R (replicate). */
static bool lane_transfer(Cpu *c,uint32_t op,unsigned d,unsigned n,unsigned m)
{
    unsigned q=(op>>30)&1,s=(op>>12)&1,size=(op>>10)&3,scale=(op>>14)&3;
    unsigned regs=1+((op>>21)&1)+2*((op>>13)&1);
    bool load=(op>>22)&1,post=(op>>23)&1,replicate=scale==3;
    unsigned off=q*8+s*4+size;
    if (!post && m) return false;
    if (replicate) {
        if (!load || s) return false;
        scale=size;
    } else if (scale==1 && (size&1)) return false;
    else if (scale==2) {
        if (size>1 || (size && s)) return false;
        scale+=size;off&=~3u;
    }
    unsigned bytes=1u<<scale;
    unsigned char *p=bionic_address(&c->bus,c->x[n],regs*bytes,!load);
    if (!p) return false;
    for (unsigned i=0;i<regs;i++,p+=bytes) {
        unsigned char *v=(unsigned char*)c->v[(d+i)%32];
        if (replicate) {
            for (unsigned j=0;j<(q?16:8);j+=bytes) memcpy(v+j,p,bytes);
            if (!q) memset(v+8,0,8);
        } else if (load) memcpy(v+off,p,bytes);
        else memcpy(p,v+off,bytes);
    }
    if (post) c->x[n]+=m==31?regs*bytes:read_gpr(c,m);
    return true;
}
