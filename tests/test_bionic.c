#include "bionic_heap.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *testmap(void *buf, uint64_t p, size_t n, bool write)
{
    if (p<0x100 || p>=0x200 || n>0x200-p || (write && p<0x110)) return NULL;
    return (unsigned char *)buf+p-0x100;
}

static uint64_t op(const char *name)
{
    uint64_t code=bionic_lookup("libc.so","LIBC",name);
    assert(code);
    return code;
}

static void check_numbers(void)
{
    const char *names[]={"strtol","strtoll","strtoll_l","strtoul","strtoull","strtoull_l",
                         "wcstol","wcstoll","wcstoul","wcstoull"};
    const char *strings[]={"", "  ", "xyz", "-", "+0x", "0128", "0x1af.", "Z9", " \t+65Hz",
        "\r\n-12.5", "9223372036854775807", "9223372036854775808", "-9223372036854775808",
        "-9223372036854775809", "18446744073709551615", "18446744073709551616!!",
        "-18446744073709551616000x", "-1", "1111111111111111111111111111111111111111111"};
    unsigned char mem[256];
    BionicHeap heap={0};
    BionicBus bus={.memory=testmap,.context=mem,.heap=&heap};
    unsigned trials=0;
    for (size_t f=0;f<sizeof names/sizeof names[0];f++) {
        unsigned width=names[f][0]=='w' ? 4 : 1;
        bool uns=strstr(names[f],"tou")!=NULL;
        uint64_t id=op(names[f]),r=0,end=0;
        for (size_t j=0;j<sizeof strings/sizeof strings[0];j++) {
            const char *s=strings[j];
            assert((strlen(s)+1)*width<=224);
            memset(mem,0,sizeof mem);
            for (size_t k=0;s[k];k++) mem[width*k]=(unsigned char)s[k];
            for (int base=0;base<=36;base++) {
                if (base==1) continue;
                char *next;
                errno=0;
                uint64_t want=uns ? strtoull(s,&next,base) : (uint64_t)strtoll(s,&next,base);
                uint32_t err=errno==ERANGE ? 34 : 37;
                heap.guest_errno=37;
                assert(bionic_dispatch(&bus,id,(uint64_t[]){0x100,0x1e0,base},&r));
                memcpy(&end,mem+224,8);
                assert(end==0x100+(uint64_t)(next-s)*width && r==want && heap.guest_errno==err);
                ++trials;
            }
        }
        memset(mem,0,sizeof mem);
        for (size_t i=0;i<6;i++) mem[i*width]="-0b101"[i];
        assert(bionic_dispatch(&bus,id,(uint64_t[]){0x100,0,0},&r) && r==(uint64_t)-5);
        assert(bionic_dispatch(&bus,id,(uint64_t[]){0x100,0x1e0,37},&r) && !r);
        memcpy(&end,mem+224,8);
        assert(end==0x100 && heap.guest_errno==22);
        assert(!bionic_dispatch(&bus,id,(uint64_t[]){0x100,0x100,10},&r));
        assert(!bionic_dispatch(&bus,id,(uint64_t[]){0x100,0x1f9,10},&r));
        mem[256-width]='3';
        assert(!bionic_dispatch(&bus,id,(uint64_t[]){0x200-width,0,10},&r));
    }
    printf("PASS %u LP64 number conversions, 10 imports, guest end pointers and errno\n",trials);
}

#include "extra.inc"
int main(void)
{
    check_numbers();
    test_extra();
    unsigned char mem[256]="abc";
    BionicHeap heap={0};
    BionicBus bus={.memory=testmap,.context=mem,.heap=&heap};
    uint64_t ret=0;
    #define CALL(s,a,b,c) bionic_dispatch(&bus,op(s),(uint64_t[]){a,b,c},&ret)
    assert(bionic_selftest());
    assert(!bionic_lookup("libdl.so","LIBC","memcpy"));
    assert(!bionic_lookup("libc.so","LIBC_NEW","memcpy"));
    assert(!bionic_lookup("libc.so","LIBC","unimplemented"));
    assert(!bionic_dispatch(&bus,op("strlen")+1,(uint64_t[]){0,0,0},&ret));
    assert(CALL("memcpy",0x110,0x100,4) && ret==0x110);
    assert(CALL("strlen",0x110,0,0) && ret==3);
    assert(CALL("memcmp",0x100,0x110,4) && ret==0);
    assert(CALL("memmove",0x111,0x110,3) && !memcmp(mem+16,"aabc",4));
    assert(CALL("memchr",0x110,'b',4) && ret==0x112);
    assert(CALL("memchr",0x110,'d',4) && ret==0);
    assert(CALL("strcmp",0x110,0x100,0) && (int32_t)ret<0);
    assert(CALL("strncmp",0x110,0x100,1) && !ret);
    assert(CALL("strncmp",0x100,0x110,2) && (int32_t)ret>0);
    assert(CALL("memset",0x1ff,'y',1) && mem[255]=='y');
    assert(!CALL("strlen",0x1ff,0,0));
    assert(!CALL("memset",0x1ff,1,2));
    assert(!CALL("memcpy",0x100,0x110,1));
    assert(!CALL("memcpy",0x110,UINT64_MAX,1));
    assert(!CALL("memcpy",0x110,0x1ff,2));
    assert(!CALL("wmemchr",0x110,1,UINT64_MAX));
    uint32_t wide[]={0x41,0x5432,0};
    memcpy(mem+32,wide,sizeof wide);
    memcpy(mem+48,wide,sizeof wide);
    assert(CALL("wcslen",0x120,0,0) && ret==2);
    assert(CALL("wmemchr",0x120,0x5432,2) && ret==0x124);
    assert(CALL("wmemchr",0x120,0,2) && !ret);
    assert(CALL("wmemcmp",0x120,0x130,3) && !ret);
    mem[48]='b';
    assert(CALL("wmemcmp",0x120,0x130,2) && (int32_t)ret<0);
    assert(CALL("malloc",8,0,0) && ret);
    uint64_t p=ret;
    assert(CALL("memcpy",p,0x100,4));
    assert(!CALL("memset",p+7,1,2));
    assert(CALL("realloc",p,256,0) && ret==p);
    assert(CALL("strcmp",p,0x100,0) && !ret);
    assert(CALL("realloc",p,UINT64_MAX,0) && !ret);
    assert(CALL("__errno",0,0,0) && ret==BIONIC_ERRNO && heap.guest_errno==12);
    assert(CALL("strlen",p,0,0) && ret==3);
    assert(!CALL("free",p+1,0,0));
    assert(CALL("free",p,0,0));
    assert(!CALL("free",p,0,0));
    assert(CALL("free",0,0,0));
    assert(!CALL("strlen",p,0,0));
    assert(CALL("posix_memalign",0x140,17,32) && ret==22);
    assert(CALL("posix_memalign",0x140,4096,1024) && !ret);
    uint64_t aligned;
    memcpy(&aligned,mem+64,8);
    assert(aligned && !(aligned%4096) && heap.used==1024);
    assert(CALL("memset",aligned,'a',1024));
    assert(CALL("realloc",aligned,0,0) && !ret && !heap.used);
    for (size_t i=0;i<BIONIC_SLOTS;++i) assert(CALL("malloc",1,0,0) && ret);
    assert(CALL("malloc",1,0,0) && !ret);
    bionic_heap_clear(&heap);
    assert(!heap.used);
    puts("PASS Android memory, string and allocation bridge (16 symbols)");
}
