#include "bionic_heap.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

typedef uint64_t U;
static unsigned char mem[65536];
static void *map(void *ctx,U p,size_t n,bool write)
{
    (void)ctx;(void)write;
    if (p<256 || p>=sizeof mem || n>sizeof mem-p) return NULL;
    return mem+p;
}
static BionicHeap heap;
static BionicBus b={.memory=map,.heap=&heap};
static unsigned callbacks;
static bool cb(void *ctx,U fn,const U *a,size_t n,U *r)
{
    (void)ctx;
    assert((fn==1 && !n) || (fn==2 && n==1 && a[0]==42) ||
           (fn==3 && n==3 && a[0]==3000 && a[1]==32 && a[2]==17));
    ++callbacks;*r=fn==3?77:0;return true;
}
static U seen[160];
static U call(const char *name,U *args,size_t count,bool ok)
{
    U id=bionic_lookup(!strcmp(name,"dl_iterate_phdr")?"libdl.so":"libc.so","LIBC",name);
    assert(id);
    size_t i=0;
    while (i<160 && seen[i] && seen[i]!=id) ++i;
    assert(i<160);seen[i]=id;
    if (id==BIONIC_STDIO) return id;
    U r=0;
    bool got=bionic_dispatch_args(&b,id,args,count,&r);
    if (got!=ok) { fprintf(stderr,"unexpected status %s\n",name);abort(); }
    return r;
}
#define C(k,...) call(#k,(U[12]){__VA_ARGS__},12,true)
#define WAIT(k,...) do {call(#k,(U[12]){__VA_ARGS__},12,false);assert(android_waiting(b.runtime));}while(0)
#define S(p,str) (strcpy((char*)mem+(p),str),(U)(p))
#define EQ(p,str) (!strcmp((char*)mem+(p),str))
static U read64(unsigned p) { U v;memcpy(&v,mem+p,8);return v; }
static void put(unsigned p,U v) { memcpy(mem+p,&v,8); }
static void wide(unsigned p,const char *s)
{
    do { uint32_t c=*s;memcpy(mem+p,&c,4);p+=4; } while (*s++);
}
static void sync_test(void)
{
    AndroidRuntime *s=b.runtime;
    assert(C(pthread_self,0)==1 && android_attach(s,2));
    assert(!C(pthread_key_create,256,2));
    U key=read64(256);
    assert(!C(pthread_setspecific,key,15));
    assert(!C(pthread_once,300,1) && !C(pthread_once,300,1) && callbacks==1);
    assert(!C(pthread_mutexattr_init,400) && !C(pthread_mutexattr_settype,400,1));
    assert(!C(pthread_mutex_init,500,400) && !C(pthread_mutexattr_destroy,400));
    assert(!C(pthread_mutex_lock,500) && !C(pthread_mutex_trylock,500));
    assert(!C(pthread_mutex_unlock,500));
    assert(android_select(s,2) && !C(pthread_getspecific,key));
    assert(C(pthread_mutex_trylock,500)==16);
    WAIT(pthread_mutex_lock,500);
    assert(android_select(s,1));
    assert(!C(pthread_cond_init,600,0));
    WAIT(pthread_cond_wait,600,500);
    assert(C(pthread_cond_init,600,0)==16);
    assert(android_select(s,2) && !C(pthread_mutex_lock,500));
    assert(!C(pthread_cond_signal,600) && !C(pthread_mutex_unlock,500));
    assert(android_select(s,1) && !C(pthread_cond_wait,600,500));
    assert(C(pthread_cond_timedwait,600,500,700)==110 && !C(pthread_mutex_unlock,500));
    assert(!C(pthread_cond_broadcast,600) && !C(pthread_cond_destroy,600));
    assert(!C(pthread_mutex_destroy,500));
    assert(!C(pthread_rwlock_rdlock,800));
    assert(android_select(s,2));
    WAIT(pthread_rwlock_wrlock,800);
    assert(android_select(s,1) && !C(pthread_rwlock_unlock,800));
    WAIT(pthread_join,2,900);
    assert(android_select(s,2) && !C(pthread_rwlock_wrlock,800) && !C(pthread_rwlock_unlock,800));
    assert(!C(pthread_setspecific,key,42) && android_finish_thread(s,23));
    assert(callbacks==2 && android_select(s,1) && C(pthread_getspecific,key)==15);
    assert(!C(pthread_join,2,900) && read64(900)==23 && !C(pthread_key_delete,key));
    assert(android_attach(s,3) && !C(pthread_detach,3));
    assert(android_select(s,3) && android_finish_thread(s,0) && android_select(s,1));
}
static void files_test(void)
{
    assert(C(__sF,0)==BIONIC_STDIO);
    assert(!C(mkdir,S(512,"/tmp/check"),0755) && !C(chdir,512));
    assert(C(getcwd,1024,256)==1024 && EQ(1024,"/tmp/check"));
    U file=C(fopen,S(1100,"abc"),S(1120,"w+"));
    assert(file && C(fileno,file)==3);
    assert(C(fputc,'a',file)=='a' && C(fputwc,0xF1,file)==0xF1);
    assert(C(fwrite,S(1200,"data"),2,2,file)==2 && !C(fflush,file) && C(ftello,file)==7);
    assert(!C(fseek,file,0,0) && C(getc,file)=='a');
    assert(C(ungetc,'x',file)=='x' && C(getc,file)=='x' && C(getwc,file)==0xF1);
    assert(C(ungetwc,0xF1,file)==0xF1 && C(getwc,file)==0xF1);
    assert(C(fread,1300,1,4,file)==4 && EQ(1300,"data"));
    assert(!C(fseeko,file,0,0) && !C(ioctl,3,0x541b,1400) && read64(1400)==7);
    assert(!C(fchmod,3,0640) && !C(fstat,3,1500) && read64(1548)==7);
    assert(!C(ftruncate,3,5) && !C(fclose,file));
    U dir=C(open,S(1150,"."),65536);
    U src=C(openat,dir,1100,0);
    assert(src==4 && C(read,src,1350,1)==1 && mem[1350]=='a');
    U dst=C(openat,dir,S(1160,"dest"),66,0644);
    assert(C(sendfile,dst,src,0,100)==4 && !C(close,dst) && !C(close,src));
    assert(!C(fchmodat,dir,1160,0600,0));
    assert(!C(utimensat,dir,1160,0,0) && !C(stat,1160,1500) && read64(1548)==4);
    assert(!C(link,1160,S(1800,"copy")) && !C(rename,1800,S(1820,"new")));
    assert(!C(rename,1820,1160) && !C(stat,1820,1500));
    U old=C(open,S(1860,"old"),66,0644);
    assert(old!=UINT64_MAX && !C(rename,1820,1860));
    assert(!C(fstat,old,1500) && !read64(1548) && !C(close,old));
    assert(!C(rename,1860,1820));
    assert(!C(truncate,1820,2) && !C(stat,1160,1500) && read64(1548)==2);
    assert(!C(symlink,1160,S(1850,"link")) && !C(lstat,1850,1500));
    assert(C(readlink,1850,1900,16)==4 && EQ(1900,"dest"));
    assert(C(realpath,1850,2000)==2000 && EQ(2000,"/tmp/check/dest"));
    assert(!C(statvfs,512,2400) && read64(2400)==4096 && C(pathconf,512,4)==256);
    U dp=C(fdopendir,dir);assert(dp && C(readdir,dp));
    assert(!C(unlinkat,dir,1850,0) && !C(closedir,dp));
    dp=C(opendir,512);
    assert(dp && C(readdir,dp) && !C(closedir,dp));
    assert(!C(remove,1160) && C(stat,1160,1500)==UINT64_MAX && heap.guest_errno==2);
    assert(C(isatty,1)==1 && !C(isatty,17));
}
static void text_test(void)
{
    U loc=C(newlocale,1,S(3000,"C"),0);
    assert(loc && C(uselocale,loc)==UINT64_MAX && C(uselocale,UINT64_MAX)==loc);
    assert(C(setlocale,0,3000) && C(localeconv,0) && !C(freelocale,loc));
    assert(C(iswalpha_l,'f') && C(iswblank_l,9) && C(iswcntrl_l,1) && C(iswdigit_l,'3'));
    assert(C(iswlower_l,'a') && C(iswprint_l,'Z') && C(iswpunct_l,'!'));
    assert(C(iswspace_l,' ') && C(iswupper_l,'Z') && C(iswxdigit_l,'F') && !C(iswxdigit_l,'G'));
    assert(C(towlower_l,'B')=='b' && C(towupper_l,'b')=='B');
    assert((int32_t)C(strcoll_l,S(3100,"a"),S(3200,"b"))<0);
    assert(C(strxfrm_l,3300,3100,6)==1 && EQ(3300,"a"));
    wide(3400,"abc");wide(3500,"abd");
    assert((int32_t)C(wcscoll_l,3400,3500)<0 && C(wcsxfrm_l,3600,3400,10)==3);
    assert(!memcmp(mem+3400,mem+3600,16));
    assert(!C(strerror_r,2,3700,100) && mem[3700]);
    put(4000+20,126);
    assert(C(strftime_l,3900,32,S(3950,"%Y"),4000,0)==4 && EQ(3900,"2026"));
    assert(C(strftime,3900,32,S(3950,"%Y"),4000)==4 && EQ(3900,"2026"));
    assert(!C(strftime,3900,4,3950,4000));
    put(4100,S(4200,"a\xc3\xb1"));
    assert(C(mbsnrtowcs,4300,4100,2,10,0)==1 && read64(4100)==4202);
    assert(C(mbsrtowcs,4304,4100,10,0)==1 && !read64(4100));
    put(4100,4300);
    assert(C(wcsnrtombs,4400,4100,3,10,0)==3 && !memcmp(mem+4200,mem+4400,4));
    wide(4500,"1.5x");
    assert(C(strtof,S(4600,"1.5x"),4700)==0x3fc00000 && read64(4700)==4603);
    assert(C(wcstof,4500,4700)==0x3fc00000 && read64(4700)==4512);
    assert(C(strtod,4600,0)==UINT64_C(0x3ff8000000000000) && C(wcstod,4500,0)==C(strtod,4600,0));
    U fp[2];
    assert(!C(strtold,4600,0) && !C(strtold_l,4600,0,0) && !C(wcstold,4500,0));
    android_fp_result(b.runtime,fp);
    assert(!fp[0] && fp[1]==UINT64_C(0x3fff800000000000));
}
static void system_test(void)
{
    assert(!C(clock_gettime,1,5100) && !C(nanosleep,5200,0));
    assert(C(getauxval,6)==4096 && C(sysconf,0x27)==4096 && C(syscall,178)==1);
    assert(C(syscall,99999)==UINT64_MAX && heap.guest_errno==38);
    assert(C(getenv,S(5300,"HOME")) && !C(getenv,S(5300,"NONE")));
    mem[5400]=123;
    assert(!C(__system_property_get,5300,5400) && !mem[5400]);
    android_profile(b.runtime,32);
    assert(C(__system_property_get,S(5300,"ro.product.cpu.abilist64"),5400)==9 && EQ(5400,"arm64-v8a"));
    assert(C(__system_property_get,S(5300,"ro.build.version.sdk"),5400)==2 && EQ(5400,"32"));
    android_profile(b.runtime,30);
    assert(C(__system_property_get,5300,5400)==2 && EQ(5400,"30"));
    assert(C(__system_property_get,S(5300,"ro.arch"),5400)==7 && EQ(5400,"aarch64"));
    assert(!C(__system_property_get,S(5300,"ro.serialno"),5400) && !mem[5400]);
    assert(android_module(b.runtime,3000) && C(dl_iterate_phdr,3,17)==77);
    assert(!C(openlog,S(5500,"test"),0,0) && !C(syslog,6,S(5550,"item %u"),1) && !C(closelog,0));
    assert(!C(android_set_abort_message,S(5600,"guest only")));
}
static void format_test(void)
{
    assert(C(snprintf,6000,30,S(6100,"%s %04d"),S(6200,"test"),7)==9 && EQ(6000,"test 0007"));
    assert(C(sscanf,6000,S(6300,"%4s %d"),6400,6500)==2 && EQ(6400,"test") && read64(6500)==7);
    wide(6600,"[%d]");
    assert(C(swprintf,6700,20,6600,7)==3 && mem[6704]=='7');
    U file=BIONIC_STDIO+152;
    assert(C(fprintf,file,S(6800,"%d"),12)==2);
    put(6900,7000);put(7000,1234);
    assert(C(vsnprintf,7100,50,6800,6900)==4 && EQ(7100,"1234"));
    assert(C(vfprintf,file,6800,6900)==4 && C(vasprintf,7200,6800,6900)==4);
    assert(!strcmp(bionic_address(&b,read64(7200),5,false),"1234"));
    put(7000,7400);
    assert(C(vsscanf,7100,6800,6900)==1 && read64(7400)==1234);
    put(6908,7008);put(6924,(uint32_t)-8);
    assert(C(vsnprintf,7500,3,6800,6900)==4 && EQ(7500,"74"));
}
#include "modules.inc"
static U example_export(void *image,const char *name)
{
    return !strcmp(name,"answer")?*(U*)image:0;
}
static void link_test(void)
{
    static U value=42,other=55;
    assert(android_publish_library(b.runtime,"libcase.so",&value,example_export));
    assert(android_publish_library(b.runtime,"libcase.so",&value,example_export));
    assert(!android_publish_library(b.runtime,"libcase.so",&other,example_export));
    assert(!android_publish_library(b.runtime,"../libcase.so",&value,example_export));
    assert(!DL(dlopen,S(15000,"/tmp/libcase.so"),2));
    assert(DL(dlerror,0) && !DL(dlerror,0));
    U h=DL(dlopen,S(15000,"libcase.so"),2);
    assert(h && DL(dlopen,S(15000,"lib/libcase.so"),2)==h);
    assert(!DL(dlsym,h,S(15200,"missing")) && DL(dlerror,0));
    assert(!DL(dlclose,h) && DL(dlsym,h,S(15200,"answer"))==value);
    assert(!DL(dlclose,h) && !DL(dlsym,h,15200));
    assert(DL(dlclose,h)==UINT32_MAX && DL(dlerror,0));
    assert(DL(dlopen,15000,2)==h);
    GuestLinkStats stats=android_link_stats(b.runtime);
    assert(stats.opens==3 && stats.missing==1 && stats.symbols==1 &&
           stats.unresolved==1 && stats.closes==2);
    AndroidRuntime *old=b.runtime;
    b.runtime=android_create();assert(b.runtime);
    assert(!DL(dlopen,15000,2) && !DL(dlsym,h,15200));
    android_destroy(b.runtime);b.runtime=old;
    assert(!DL(dlclose,h));
    puts("PASS VM-local library handles, repeated opens, errors, close and isolation");
}
int main(void)
{
    b.runtime=android_create();assert(b.runtime);
    android_callback(b.runtime,cb,NULL);
    sync_test();files_test();text_test();system_test();format_test();modules();link_test();
    U mask=C(umask,0027);
    assert(C(umask,mask)==0027);
    assert(!C(pthread_rwlock_init,12000,0));
    assert(!C(pthread_rwlock_rdlock,12000));
    assert(C(pthread_rwlock_destroy,12000)==16);
    assert(!C(pthread_rwlock_unlock,12000));
    assert(!C(pthread_rwlock_destroy,12000));
    assert(!C(sched_yield,0));
    put(13000,951782400);
    U broken=C(gmtime,13000);
    int32_t *tm=bionic_address(&b,broken,36,false);
    assert(tm && tm[3]==29 && tm[4]==1 && tm[5]==100);
    assert(C(mktime,broken)==951782400);
    assert(C(timegm,broken)==951782400 && C(gmtime_r,13000,13100)==13100);
    assert(C(__gnu_strerror_r,2,13200,256)==13200 && mem[13200]);
    assert(C(puts,S(13500,"runtime"))==8);
    assert(!C(utime,S(13600,"/tmp"),0));
    assert(bionic_lookup("libc.so","LIBC_N","ftello64") && !bionic_lookup("libc.so","LIBC","ftello64"));
    assert(bionic_lookup("libc.so","LIBC_N","fseeko64") && bionic_lookup("libm.so","LIBC","exp2f"));
    char canonical[256];
    assert(android_file_mode(b.runtime,"/tmp/music",true)==0040000);
    assert(android_file_mode(b.runtime,"/tmp/music/./",false)==0040000);
    assert(android_file_mode(b.runtime,"/missing/child",true)<0);
    assert(android_canonical_path(b.runtime,"/tmp/music/../demo",canonical,sizeof canonical));
    assert(!strcmp(canonical,"/tmp/demo"));
    call("abort",(U[3]){0},3,false);
    assert(android_stopped(b.runtime));
    assert(seen[137] && !seen[138]);
    android_destroy(b.runtime);
    bionic_heap_clear(&heap);
    puts("PASS 138 distinct guest bindings, including __sF data and libdl callback");
}
