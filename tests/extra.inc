static bool remember(void *ctx,uint64_t fn,uint64_t arg)
{
    unsigned *order=ctx;
    if (fn!=99) return false;
    *order=10*(*order)+(unsigned)arg;
    return true;
}

static void test_extra(void)
{
    unsigned char mem[256]={0};
    unsigned order=0;
    BionicHeap h={0};
    BionicExits exits={.context=&order,.call=remember};
    BionicBus b={.memory=testmap,.context=mem,.heap=&h,.exits=&exits};
    uint64_t r;
#define DO(k,x,y,z) bionic_dispatch(&b,op(k),(uint64_t[]){x,y,z},&r)
    for (unsigned i=1;i<=3;i++) assert(DO("__cxa_atexit",99,i,i%2+1) && !r);
    assert(DO("__cxa_finalize",2,0,0) && order==31);
    assert(DO("__cxa_finalize",2,0,0) && order==31);
    assert(DO("__cxa_finalize",0,0,0) && order==312 && !exits.used);
    for (unsigned i=0;i<128;i++) assert(DO("__cxa_atexit",99,i,1) && !r);
    assert(DO("__cxa_atexit",99,0,1) && r==UINT32_MAX);
    assert(DO("__ctype_get_mb_cur_max",0,0,0) && r==4);
    assert(DO("btowc",127,0,0) && r==127);
    assert(DO("wctob",128,0,0) && r==UINT32_MAX);
    uint64_t id=op("mbrtowc");
    for (uint32_t c=0;c<=0x10ffff;c++) {
        assert(DO("wcrtomb",0x110,c,0));
        if (c>=0xd800 && c<0xe000) { assert(r==UINT64_MAX && h.guest_errno==84); continue; }
        unsigned n=c<128 ? 1 : c<2048 ? 2 : c<65536 ? 3 : 4;
        assert(r==n);
        for (unsigned i=0;i<n;++i) {
            uint64_t args[]={0x120,0x110+i,1,0x130};
            assert(bionic_dispatch_args(&b,id,args,4,&r));
            assert(r==(i+1<n ? UINT64_MAX-1 : c!=0));
        }
        uint32_t got;
        memcpy(&got,mem+32,4);
        assert(got==c);
    }
    memcpy(mem,"\xc3\xb1",2);
    assert(DO("mbrlen",0x100,1,0) && r==UINT64_MAX-1);
    assert(DO("mbrlen",0x101,1,0) && r==1);
    assert(DO("mbtowc",0x120,0x100,2) && r==2 && mem[32]==241);
    const unsigned char invalid[][4]={{0x80},{0xc0,0xaf},{0xed,0xa0,0x80},{0xf4,0x90,0x80,0x80}};
    for (unsigned i=0;i<4;i++) {
        memcpy(mem,invalid[i],4);
        assert(DO("mbrlen",0x100,4,0) && r==UINT64_MAX && h.guest_errno==84);
    }
    assert(!DO("wcrtomb",0x1ff,0x1234,0));
    assert(!DO("mbrtowc",0,0,1));
    puts("PASS all Unicode scalars, fragmented UTF-8, invalid sequences and C++ destructor order");
#undef DO
}
