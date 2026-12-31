#include "guest_profile.h"
/* Per-process, cooperative Android model. Guest files never name host files. */
#ifdef __SWITCH__
#include <switch.h>
#else
#include <unistd.h>
#include <sched.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <time.h>
#include <errno.h>
#include <math.h>
#include <ctype.h>
#include <wctype.h>
#include <inttypes.h>
typedef uint64_t U;
typedef unsigned char Byte;
enum { THREADS=16, KEYS=32, LOCKS=96, FDS=32, NODES=64, PATHCAP=256,
       FILE_STRIDE=152, MAXFILE=1048576, DIRMODE=0040000, LINKMODE=0120000, REGMODE=0100000 };
typedef struct {
    bool active,done,detached,signaled,waiting;
    U values[KEYS],ret,cond,locale,mask,pending;int policy,priority;
} GuestThread;
typedef struct { U addr; unsigned owner,type,depth,readers[THREADS]; } GuestLock;
typedef struct { unsigned mode,links,opens; Byte *data; size_t len; int64_t times[4]; } Node;
typedef struct { char path[PATHCAP]; Node *node; } Entry;
typedef struct { Node *node; unsigned flags,pos; bool directory; Byte pushed[4]; unsigned npush,lock; } File;
#ifdef LUNARIA_ZLIB
#include <zlib.h>
typedef struct { z_stream z; U key; int fd; bool compress,gzip,direct,ended; } Compression;
#endif
typedef struct {bool live,listening;int peer;Byte addr[16],queue[4096];size_t used;} Endpoint;
typedef struct {enum op kind; U value,interval,watch[16][2];int clockid;bool semaphore;} GuestEvent;
struct AndroidRuntime {
    unsigned sdk;
#ifdef LUNARIA_ZLIB
    Compression codecs[12];
#endif
    GuestEvent events[16];U actions[64][4];
    Endpoint sockets[16];
    bool resolver_busy,ioerr[FDS];
    unsigned dlrefs[4]; U dlerr;
    struct { char soname[128]; void *image; GuestExport lookup; unsigned refs; } libraries[24];
    unsigned library_count;
    GuestLinkStats link_stats;
    U tokenizer[THREADS];char thread_names[THREADS][16];int options[16][16];
    U math_arg[2];
    Byte data[24576];
    GuestCallback callback;
    void *user;
    unsigned current;
    unsigned optindex,temp_counter;
    GuestThread t[THREADS];
    GuestLock locks[LOCKS];
    bool keys[KEYS],stopped;
    U dtors[KEYS];
    bool locales[16],utf_locale; U fp[2];
    Node nodes[NODES];
    Entry entries[NODES];
    File fd[FDS];
    char cwd[PATHCAP],message[512],ident[64],log[1024];
    unsigned creation_mask,priority; uint32_t rand_state;
    unsigned modules;
    U fork_hooks[32][4]; unsigned fork_count;
    U modinfo[16];
};
static void *android_data(AndroidRuntime *s,U p,size_t n,bool write)
{
    (void)write;
    U off=p-BIONIC_STDIO;
    return s && off<sizeof s->data && n<=sizeof s->data-off ? s->data+off : NULL;
}
static bool store_bytes(const BionicBus *b,U p,const void *src,size_t n)
{
    if (!n) return true;
    void *d=span(b,p,n,true);
    if (!d) return false;
    memmove(d,src,n);
    return true;
}
static bool load_bytes(const BionicBus *b,U p,void *dst,size_t n)
{
    void *d=span(b,p,n,false);
    if (!d) return false;
    memcpy(dst,d,n);
    return true;
}
static bool getstr(const BionicBus *b,U p,char *out,size_t cap)
{
    for (size_t i=0;i<cap;i++) {
        uint32_t v;
        if (!unit(b,p,i,1,&v)) return false;
        out[i]=(char)v;
        if (!v) return true;
    }
    return false;
}
static bool fault(const BionicBus *b,U *r,unsigned err,U value)
{
    b->heap->guest_errno=err;
    *r=value;
    return true;
}
#define ERR(e) return fault(b,r,(e),UINT64_MAX)
#define RET(v) do { *r=(U)(v); return true; } while(0)
#define NEED(k) do { if (argc<(k)) return false; } while(0)
#define PARAMS const BionicBus *b,enum op op,const U *a,size_t argc,U *r
#define START AndroidRuntime *s=b->runtime; U x=a[0],y=a[1],z=a[2]; (void)x;(void)y;(void)z;(void)s;(void)argc
static U put_static(AndroidRuntime *s,unsigned off,const char *str)
{
    memcpy(s->data+off,str,strlen(str)+1);
    return BIONIC_STDIO+off;
}
static bool callback(AndroidRuntime *s,U fn,U x,U y,U z,unsigned n,U *r)
{
    return s->callback && fn && s->callback(s->user,fn,(U[]){x,y,z},n,r);
}
void android_callback(AndroidRuntime *s,GuestCallback cb,void *p) { s->callback=cb;s->user=p; }
bool android_stopped(const AndroidRuntime *s) { return s->stopped; }
bool android_module(AndroidRuntime *s,U info)
{
    if (!s || !info || s->modules>=16) return false;
    s->modinfo[s->modules++]=info;
    return true;
}
#include "android_threads.inc"
#include "android_files.inc"
#include "android_text.inc"
#include "android_format.inc"
#include "guest_linker.inc"
#include "xml_imports.inc"
#include "icu_imports.inc"
#include "dispatch_imports.inc"
#include "core_imports.inc"
#include "platform_imports.inc"
void android_profile(AndroidRuntime *s,unsigned minimum)
{
    if (s) s->sdk=guest_sdk(minimum);
}
static bool android_dispatch(PARAMS)
{
    START;
    if (!s || !b->heap || s->stopped || !s->t[s->current].active || s->t[s->current].done) return false;
    if (op>=OP_access) return platform_ops(b,op,a,argc,r);
    if (op>=OP___android_log_print) return core_dispatch(b,op,a,argc,r);
    if (op>=OP_calloc) return dispatch_ops(b,op,a,argc,r);
    if (op>=OP_atoi) return icu_dispatch(b,op,a,argc,r);
    if (op>=OP_strchr) return xml_dispatch(b,op,a,argc,r);
    if (op>=OP_pthread_cond_broadcast && op<=OP_pthread_setspecific)
        return threads(b,op,a,argc,r);
    char str[256];
    switch(op) {
    case OP_umask: {
        unsigned old=s->creation_mask;
        s->creation_mask=x&0777;
        RET(old);
    }
    case OP_arc4random: {
        uint32_t word;
#ifdef __SWITCH__
        randomGet(&word,sizeof word);
#else
        if (getentropy(&word,sizeof word)) return false;
#endif
        RET(word);
    }
    case OP_abort: s->stopped=true;return false;
    case OP_android_set_abort_message: return getstr(b,x,s->message,sizeof s->message);
    case OP___system_property_get: {
        if (!getstr(b,x,str,sizeof str)) return false;
        const char *value=guest_property(s->sdk,str);
        size_t len=strlen(value);
        if (!store_bytes(b,y,value,len+1)) return false;
        RET(len);
    }
    case OP_getenv:
        if (!getstr(b,x,str,sizeof str)) return false;
        if (!strcmp(str,"TMPDIR")) RET(put_static(s,5500,"/tmp"));
        if (!strcmp(str,"HOME")) RET(put_static(s,5520,"/"));
        RET(0);
    case OP_clock_gettime: {
        if (x>1) ERR(22);
        struct timespec ts;
        if (clock_gettime(x?CLOCK_MONOTONIC:CLOCK_REALTIME,&ts)) ERR(5);
        return store_bytes(b,y,(int64_t[]){ts.tv_sec,ts.tv_nsec},16);
    }
    case OP_nanosleep: {
        int64_t v[2];
        if (!load_bytes(b,x,v,16)) return false;
        if (v[0]<0 || v[1]<0 || v[1]>=1000000000) ERR(22);
        if (v[0] || v[1]>100000000) ERR(11);
        struct timespec delay={v[0],v[1]},left={0};
        if (nanosleep(&delay,&left)) {
            if (y && !store_bytes(b,y,(int64_t[]){left.tv_sec,left.tv_nsec},16)) return false;
            ERR(4);
        }
        RET(0);
    }
    case OP_getauxval:
        if (x==6) RET(4096);
        if (x==16 || x==26) RET(0);
        return fault(b,r,2,0);
    case OP_sysconf:
        switch(x) {
        case 0x27: case 0x28: RET(4096);
        case 0x60: case 0x61: RET(1);
        case 0x0b: RET(FDS);
        default: ERR(22);
        }
    case OP_syscall: /* Guest-only Linux AArch64 subset. Never forward a syscall. */
        if (x==178) RET(s->current+1);
        if (x==172) RET(1);
        if (x==113 || x==101)
            return android_dispatch(b,x==113?OP_clock_gettime:OP_nanosleep,(U[]){y,z,0},3,r);
        ERR(38);
    case OP_dl_iterate_phdr:
        for (unsigned i=0;i<s->modules;i++) {
            if (!callback(s,x,s->modinfo[i],32,y,3,r)) return false;
            if ((int32_t)*r) return true;
        }
        RET(0);
    case OP_openlog:
        if (!x) s->ident[0]=0;
        else if (!getstr(b,x,s->ident,sizeof s->ident)) return false;
        RET(0);
    case OP_closelog: s->ident[0]=0; RET(0);
    case OP_snprintf: case OP_vsnprintf: case OP_fprintf: case OP_vfprintf:
    case OP_vasprintf: case OP_swprintf: case OP_sscanf: case OP_vsscanf: case OP_syslog:
        return formats(b,op,a,argc,r);
    case OP_setlocale: case OP_freelocale: case OP_newlocale: case OP_uselocale:
    case OP_localeconv: case OP_strcoll_l: case OP_wcscoll_l: case OP_strxfrm_l: case OP_wcsxfrm_l:
    case OP_strerror_r: case OP_strftime: case OP_strftime_l: case OP_towlower_l: case OP_towupper_l:
    case OP_mbsrtowcs: case OP_mbsnrtowcs: case OP_wcsnrtombs:
    case OP_strtod: case OP_strtof: case OP_strtold: case OP_strtold_l:
    case OP_wcstod: case OP_wcstof: case OP_wcstold:
        return text_ops(b,op,a,argc,r);
    default:
        if (op>=OP_iswalpha_l && op<=OP_iswxdigit_l) return text_ops(b,op,a,argc,r);
        return files(b,op,a,argc,r);
    }
}
#undef PARAMS
#undef START
#undef ERR
#undef RET
#undef NEED
unsigned android_current(const AndroidRuntime *s) { return s->current; }
