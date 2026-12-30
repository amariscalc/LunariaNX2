#include "bionic_heap.h"
#include <string.h>

/* Tokens deliberately live outside the ranges reserved for images. The caller
 * passes guest registers, and the memory bus translates every read and write. */
#define TOKEN_BASE UINT64_C(0x7000f0000000)
#define STRING_LIMIT (1024u * 1024u)
enum op { COPY, MOVE, SET, COMPARE, FIND, LENGTH, STRCMP, STRNCMP,
          WLENGTH, WFIND, WCOMPARE, ALLOCATE, RESIZE, RELEASE, ALIGNED, ERRNO_CELL,
          TO_L, TO_LL, TO_UL, TO_ULL, TO_LL_L, TO_ULL_L,
          W_TO_L, W_TO_LL, W_TO_UL, W_TO_ULL, ATEXIT_GUEST, FINALIZE_GUEST, MB_MAX, BTOW, WTOB, WCRTOMB, MBTOW, MBRLEN, MBRTOW,
#define IMPORT(n) OP_##n,
#include "imports.inc"
#undef IMPORT
COUNT };
static const char *const names[COUNT] = {
    "memcpy", "memmove", "memset", "memcmp", "memchr", "strlen",
    "strcmp", "strncmp", "wcslen", "wmemchr", "wmemcmp",
    "malloc", "realloc", "free", "posix_memalign", "__errno",
    "strtol", "strtoll", "strtoul", "strtoull", "strtoll_l", "strtoull_l",
    "wcstol", "wcstoll", "wcstoul", "wcstoull",
    "__cxa_atexit", "__cxa_finalize", "__ctype_get_mb_cur_max", "btowc", "wctob", "wcrtomb", "mbtowc", "mbrlen", "mbrtowc",
#define IMPORT(n) #n,
#include "imports.inc"
#undef IMPORT
};

uint64_t bionic_lookup(const char *provider, const char *version, const char *name)
{
    if (!provider || !version || !name) return 0;
    for (unsigned i=0;i<COUNT;i++) {
        if (strcmp(name,names[i])) continue;
        if (i>=OP_crc32 && i<=OP_gzclose) {
#ifdef LUNARIA_ZLIB
            if (strcmp(provider,"libz.so") || strcmp(version,"-")) return 0;
#else
            return 0;
#endif
        } else {
            const char *want=(i==OP___android_log_vprint || i==OP___android_log_print || i==OP___android_log_write)?"liblog.so":i==OP_dladdr || i==OP_dl_iterate_phdr || (i>=OP_dlopen && i<=OP_dlsym)
                          ? "libdl.so":((i>=OP_powf && i<=OP_exp2f) || i==OP_scalbn || (i>=OP_log10 && i<=OP_fmod)||(i>=OP_modf && i<=OP_cos))?"libm.so":"libc.so";
            const char *api=i==OP_fseeko64 || i==OP_ftello64?"LIBC_N":"LIBC";
            if (strcmp(provider,want) || strcmp(version,api)) return 0;
        }
        return i==OP___sF ? BIONIC_STDIO : TOKEN_BASE + 16*i;
    }
    return 0;
}

static void *android_data(AndroidRuntime *,uint64_t,size_t,bool);
#define span bionic_address
void *span(const BionicBus *bus, uint64_t addr, uint64_t n, bool write)
{
    if (!addr || n > SIZE_MAX || n > UINT64_MAX - addr) return NULL;
    if (addr>=BIONIC_STDIO && addr<BIONIC_ERRNO) return android_data(bus->runtime,addr,n,write);
    if (addr>=BIONIC_ERRNO) return bionic_heap_span(bus->heap,addr,(size_t)n);
    if (n>BIONIC_ERRNO-addr) return NULL;
    return bus->memory(bus->context,addr,(size_t)n,write);
}

static bool unit(const BionicBus *bus, uint64_t start, size_t i,
                 size_t width, uint32_t *value)
{
    if (i > (UINT64_MAX-start)/width) return false;
    const unsigned char *p=span(bus,start+i*width,width,false);
    if (!p) return false;
    *value = p[0];
    if (width==4) *value |= (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
    return true;
}

static unsigned digit(uint32_t c)
{
    if (c>='0' && c<='9') return c-'0';
    if (c>='A' && c<='Z') return c-'A'+10;
    if (c>='a' && c<='z') return c-'a'+10;
    return 36;
}

/* Android LP64. The two _l operations are aliases in Bionic. The parse
 * uses guest addresses only, including the returned end pointer. */
static bool parse_integer(const BionicBus *bus,enum op fn,uint64_t src,
                          uint64_t end_address,uint32_t base,uint64_t *result)
{
    if (!bus->heap || !src) return false;
    unsigned char *end=end_address ? span(bus,end_address,8,true) : NULL;
    if (end_address && !end) return false;
    if (base==1 || base>36) {
        if (end) memcpy(end,&src,8);
        bus->heap->guest_errno=22;
        return true;
    }
    const unsigned width=fn>=W_TO_L ? 4 : 1;
    const bool uns=fn==TO_UL || fn==TO_ULL || fn==TO_ULL_L ||
                   fn==W_TO_UL || fn==W_TO_ULL;
    size_t i=0;
    uint32_t c;
    for (;;) {
        if (i>=STRING_LIMIT || !unit(bus,src,i,width,&c)) return false;
        if (c!=' ' && (c<9 || c>13)) break;
        ++i;
    }
    bool neg=c=='-';
    if (neg || c=='+') {
        ++i;
        if (i>=STRING_LIMIT || !unit(bus,src,i,width,&c)) return false;
    }
    if (c=='0' && (base==0 || base==2 || base==16)) {
        uint32_t marker;
        if (i+1>=STRING_LIMIT || !unit(bus,src,i+1,width,&marker)) return false;
        unsigned prefix=(marker=='x'||marker=='X') ? 16 :
                        (marker=='b'||marker=='B') ? 2 : 0;
        if (prefix && (!base || base==prefix)) {
            uint32_t first;
            if (i+2>=STRING_LIMIT || !unit(bus,src,i+2,width,&first)) return false;
            if (digit(first)<(prefix==16 ? 16u : 10u)) {
                base=prefix;
                i+=2;
                c=first;
            }
        }
    }
    if (!base) base=c=='0' ? 8 : 10;
    const uint64_t limit=uns ? UINT64_MAX : (uint64_t)INT64_MAX+neg;
    const uint64_t cutoff=limit/base;
    const unsigned last=(unsigned)(limit%base);
    uint64_t value=0;
    bool overflow=false;
    size_t first_digit=i;
    while (digit(c)<base) {
        unsigned d=digit(c);
        if (value>cutoff || (value==cutoff && d>last)) overflow=true;
        if (!overflow) value=value*base+d;
        ++i;
        if (i>=STRING_LIMIT || !unit(bus,src,i,width,&c)) return false;
    }
    uint64_t next=src+(first_digit==i ? 0 : width*i);
    if (end) memcpy(end,&next,8);
    if (overflow) {
        bus->heap->guest_errno=34;
        *result=neg && !uns ? (UINT64_C(1)<<63) : limit;
    } else {
        *result=neg ? UINT64_C(0)-value : value;
    }
    return true;
}

static uint64_t order(uint32_t x, uint32_t y)
{
    /* int results use W0. Android arm64 wchar_t is unsigned, 32 bits. */
    return (uint32_t)((x>y)-(x<y));
}

#include "bionic_extra.inc"
#include "android_runtime.inc"

bool bionic_dispatch(const BionicBus *bus, uint64_t id,
                     const uint64_t args[3], uint64_t *result)
{
    return bionic_dispatch_args(bus,id,args,3,result);
}

bool bionic_dispatch_args(const BionicBus *bus,uint64_t id,const uint64_t *args,
                          size_t argc,uint64_t *result)
{
    if (argc<3) return false;
    if (!bus || !bus->memory || !args || !result ||
        id<TOKEN_BASE || (id-TOKEN_BASE)%16 || (id-TOKEN_BASE)/16>=COUNT) return false;
    enum op fn = (enum op)((id-TOKEN_BASE)/16);
    const uint64_t x=args[0], y=args[1], n=args[2];
    *result=0;
    if (fn>=OP___sF) return android_dispatch(bus,fn,args,argc,result);
    if (fn>=ATEXIT_GUEST) return extra_dispatch(bus,fn,args,argc,result);
    if (fn>=TO_L) return parse_integer(bus,fn,x,y,(uint32_t)n,result);
    if (fn==ALLOCATE) return bionic_resize(bus->heap,0,x,result);
    if (fn==RESIZE) return bionic_resize(bus->heap,x,y,result);
    if (fn==RELEASE) return bionic_release(bus->heap,x);
    if (fn==ERRNO_CELL) {
        if (!bus->heap) return false;
        *result=BIONIC_ERRNO;
        return true;
    }
    if (fn==ALIGNED) {
        if (!bus->heap) return false;
        if (y<8 || (y&(y-1))) { *result=22; return true; } /* EINVAL */
        if (y>BIONIC_SLOT_BYTES) { *result=12; return true; }
        void *out=span(bus,x,8,true);
        if (!out) return false;
        uint32_t old=bus->heap->guest_errno;
        uint64_t addr;
        if (!bionic_resize(bus->heap,0,n,&addr)) return false;
        bus->heap->guest_errno=old;
        if (addr) memcpy(out,&addr,8);
        else *result=12;
        return true;
    }
    if (fn==LENGTH || fn==WLENGTH || fn==STRCMP || fn==STRNCMP) {
        size_t width = fn==WLENGTH ? 4 : 1;
        for (size_t i=0; i<STRING_LIMIT; ++i) {
            uint32_t a,b;
            if (fn==STRNCMP && i==n) return true;
            if (!unit(bus,x,i,width,&a)) return false;
            if (fn==STRCMP || fn==STRNCMP) {
                if (!unit(bus,y,i,1,&b)) return false;
                if (a!=b || !a) { *result=order(a,b); return true; }
            } else if (!a) { *result=i; return true; }
        }
        return fn==STRNCMP && n==STRING_LIMIT;
    }
    const bool wide = fn==WFIND || fn==WCOMPARE;
    const bool write = fn==COPY || fn==MOVE || fn==SET;
    if (!n) { *result=write ? x : 0; return true; }
    if (n>SIZE_MAX/(wide?4u:1u)) return false;
    size_t bytes=(size_t)n*(wide?4u:1u);
    unsigned char *a=span(bus,x,bytes,write);
    if (!a) return false;
    if (fn==SET) { memset(a,(unsigned char)y,bytes); *result=x; return true; }
    if (fn==FIND) {
        unsigned char *p=memchr(a,(unsigned char)y,bytes);
        *result=p ? x+(uint64_t)(p-a) : 0;
        return true;
    }
    const unsigned char *b=fn==WFIND ? NULL : span(bus,y,bytes,false);
    if (!b && fn!=WFIND) return false;
    if (wide) {
        for (size_t i=0; i<n; ++i) {
            uint32_t lhs,rhs;
            memcpy(&lhs,a+i*4,4);
            if (fn==WFIND) {
                if (lhs==(uint32_t)y) { *result=x+i*4; return true; }
            } else {
                memcpy(&rhs,b+i*4,4);
                if (lhs!=rhs) { *result=order(lhs,rhs); return true; }
            }
        }
        return true;
    }
    if (fn==COMPARE) {
        int c=memcmp(a,b,bytes);
        *result=(uint32_t)((c>0)-(c<0));
        return true;
    }
    if (fn==COPY || fn==MOVE) {
        memmove(a,b,bytes);
        *result=x;
        return true;
    }
    return false;
}

/* Small end-to-end test, also run on the console. */
static void *scratch(void *ctx,uint64_t p,size_t n,bool write)
{
    if (p<0x100 || p>=0x140 || n>0x140-p || (write && p<0x110)) return NULL;
    return (unsigned char *)ctx+(p-0x100);
}

bool bionic_selftest(void)
{
    unsigned char data[64]="NX2";
    BionicBus bus={.context=data,.memory=scratch};
    uint64_t a[3]={0x110,0x100,4},r;
    uint64_t copy=bionic_lookup("libc.so","LIBC","memcpy");
    uint64_t length=bionic_lookup("libc.so","LIBC","strlen");
    if (!bionic_dispatch(&bus,copy,a,&r) || r!=0x110 ||
        !bionic_dispatch(&bus,length,a,&r) || r!=3) return false;
    a[0]=0x100;
    return !bionic_dispatch(&bus,copy,a,&r);
}
const char *bionic_name(uint64_t p)
{
    uint64_t off=p-TOKEN_BASE;
    return off<COUNT*16 && !(off%16) && off/16!=OP___sF ? names[off/16] : NULL;
}
