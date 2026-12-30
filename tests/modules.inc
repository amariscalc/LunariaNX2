static U module_call(const char *lib,const char *name,U *a)
{
    U id=bionic_lookup(lib,!strcmp(lib,"libz.so")?"-":"LIBC",name),v=0;
    assert(id && bionic_dispatch_args(&b,id,a,12,&v));
    return v;
}
#define LIB(k,...) module_call("libc.so",#k,(U[12]){__VA_ARGS__})
#define ZCALL(k,...) module_call("libz.so",#k,(U[12]){__VA_ARGS__})
#define DL(k,...) module_call("libdl.so",#k,(U[12]){__VA_ARGS__})
static void modules(void)
{
    assert(LIB(strcpy,10000,S(10100,"one"))==10000);
    assert(LIB(strcat,10000,S(10200,"two"))==10000);
    assert(LIB(strchr,10000,'t')==10003 && LIB(strrchr,10000,'o')==10005);
    assert(LIB(strstr,10000,10200)==10003);
    assert(LIB(strncpy,10300,10000,3)==10300 && EQ(10300,"one"));
    assert(LIB(strncat,10300,10200,2)==10300 && EQ(10300,"onetw"));
    assert(LIB(sprintf,10400,S(10500,"%d"),48)==2 && LIB(atoi,10400)==48 && LIB(atol,10400)==48);
    assert(!LIB(tzset,0) && LIB(localtime_r,10600,10700)==10700 && mem[10720]==70);
    assert(!LIB(gettimeofday,10800) && LIB(time,10900)==read64(10900));
    U tmp=LIB(mmap,0,4096,3,34,UINT64_MAX,0);
    assert(tmp!=UINT64_MAX && !LIB(munmap,tmp,4096));
    U dl=DL(dlopen,S(11000,"libc.so"),0);
    assert(dl && DL(dlsym,dl,S(11100,"memcpy"))==bionic_lookup("libc.so","LIBC","memcpy"));
    assert(!DL(dlclose,dl) && !DL(dlsym,dl,11100) && DL(dlerror,0));
    U addr=12000;
    put(addr,UINT64_C(0x0100007f12340002));
    U server=LIB(socket,2,1),client=LIB(socket,2,1);
    assert(!LIB(bind,server,addr,16) && !LIB(listen,server,1) && !LIB(connect,client,addr,16));
    assert(LIB(send,client,10000,6,0)==6);
    put(12100,server|(UINT64_C(1)<<32));
    assert(LIB(poll,12100,1,0)==1 && !LIB(__FD_SET_chk,server,12200,128));
    assert(LIB(select,server+1,12200,0,0,0)==1);
    assert(LIB(recv,server,12400,10,0)==6 && EQ(12400,"onetwo"));
    assert(!LIB(close,server) && !LIB(close,client));
    assert(LIB(inet_ntop,2,addr+4,12500,16)==12500 && EQ(12500,"127.0.0.1"));
    assert(!LIB(getaddrinfo,12500,0,0,12600) && !LIB(freeaddrinfo,read64(12600)));
    assert(LIB(gethostbyname,12500) && !LIB(gethostbyname,S(12700,"offline.invalid")));
    assert(ZCALL(crc32,0,S(13000,"123456789"),9)==0xcbf43926);
    U file=ZCALL(gzopen,S(13100,"/tmp/example.gz"),S(13200,"wb"));
    assert(file && ZCALL(gzwrite,file,13000,9)==9 && !ZCALL(gzclose,file));
    file=ZCALL(gzopen,13100,S(13200,"rb"));
    assert(file && !ZCALL(gzdirect,file) && ZCALL(gzread,file,13300,18)==9 && !ZCALL(gzclose,file));
    assert(EQ(13300,"123456789"));
    U zin=14000,zout=15000;
    assert(!ZCALL(deflateInit2_,zin,6,8,15,8,0,0,112));
    put(zin,13000);put(zin+8,9);put(zin+24,16000);put(zin+32,128);
    assert(ZCALL(deflate,zin,4)==1 && !ZCALL(deflateEnd,zin));
    assert(!ZCALL(inflateInit2_,zout,15,0,112));
    put(zout,16000);put(zout+8,read64(zin+40));put(zout+24,17000);put(zout+32,128);
    assert(ZCALL(inflate,zout,4)==1 && !ZCALL(inflateEnd,zout));
    assert(EQ(17000,"123456789"));
    U ed=LIB(eventfd,0,0),ep=LIB(epoll_create,1);
    put(18000,1);put(18008,77);
    assert(!LIB(epoll_ctl,ep,1,ed,18000) && !LIB(epoll_wait,ep,18100,1,0));
    assert(!LIB(eventfd_write,ed,7) && LIB(epoll_wait,ep,18100,1,0)==1 && read64(18108)==77);
    assert(!LIB(eventfd_read,ed,18200) && read64(18200)==7 && !LIB(close,ed) && !LIB(close,ep));
    assert(!LIB(sem_init,18300,0,0) && LIB(sem_timedwait,18300,18400)==UINT64_MAX);
    assert(!LIB(sem_post,18300) && !LIB(sem_wait,18300) && !LIB(sem_destroy,18300));
    assert(!LIB(sigemptyset,18500) && !LIB(sigaddset,18500,7) && LIB(sigismember,18500,7));
    assert(!LIB(sigdelset,18500,7) && !LIB(sigismember,18500,7));
    assert(!LIB(pthread_attr_init,18600) && !LIB(pthread_create,18700,18600,2,42));
    assert(!LIB(pthread_join,read64(18700),18800) && !LIB(pthread_attr_destroy,18600));
    assert(LIB(asprintf,18900,S(19000,"%d"),73)==2);
    puts("PASS guest events, semaphores, signal sets and cooperative thread callbacks");
    puts("PASS XML/ICU helpers, private loopback, virtual libraries, UTF-8 data and zlib round trips");
}
