/* Included by bionic.c so all guest accesses share the same span checks. */
static bool finalize_guest(const BionicBus *bus,uint64_t dso)
{
    BionicExits *ex=bus->exits;
    if (!ex || !ex->call || ex->depth>=16) return false;
    ++ex->depth;
    unsigned budget=1024;
    for (;;) {
        unsigned i=ex->used;
        while (i && dso && ex->entries[i-1].dso!=dso) --i;
        if (!i) { --ex->depth; return true; }
        if (!budget--) { --ex->depth; return false; }
        BionicExit item=ex->entries[i-1];
        memmove(&ex->entries[i-1],&ex->entries[i],(ex->used-i)*sizeof item);
        --ex->used;
        /* Remove before calling. The callback may register another destructor. */
        if (!ex->call(ex->context,item.fn,item.arg)) { --ex->depth; return false; }
    }
}

static int guest_encode_utf8(uint32_t c,unsigned char bytes[4])
{
    if (c>0x10ffff || (c>=0xd800 && c<0xe000)) return -1;
    if (c<128) { bytes[0]=(unsigned char)c; return 1; }
    int n=c<2048 ? 2 : c<65536 ? 3 : 4;
    for (int i=n-1;i>0;--i) { bytes[i]=128|(c&63); c>>=6; }
    bytes[0]=(n==2 ? 192 : n==3 ? 224 : 240)|c;
    return n;
}

/* Model a 4-byte conversion state with up to 3 pending UTF-8 bytes.
 * Only complete characters are committed to the destination. */
static bool decode_one(const BionicBus *bus,uint64_t dst,uint64_t src,uint64_t len,
                       unsigned char *state,bool legacy,uint64_t *result)
{
    unsigned char b[4]={0};
    unsigned pending=state[3],read=0;
    if (pending>3) goto invalid;
    if (!src) {
        if (pending) goto invalid;
        *result=0;
        return true;
    }
    memcpy(b,state,pending);
    unsigned total=1;
    for (unsigned i=0;i<total;i++) {
        if (i>=pending) {
            if (read==len) {
                if (legacy) goto invalid;
                memcpy(state,b,i);
                state[3]=(unsigned char)i;
                *result=UINT64_MAX-1;
                return true;
            }
            if (src>UINT64_MAX-read) return false;
            const unsigned char *p=span(bus,src+read,1,false);
            if (!p) return false;
            b[i]=*p;
            ++read;
        }
        if (!i) {
            total=b[0]<128 ? 1 : b[0]<194 ? 0 : b[0]<224 ? 2 :
                  b[0]<240 ? 3 : b[0]<=244 ? 4 : 0;
            if (!total || pending>=total) goto invalid;
        } else {
            if ((b[i]&192)!=128) goto invalid;
            if (i==1 && ((b[0]==224 && b[1]<160) || (b[0]==237 && b[1]>=160) ||
                         (b[0]==240 && b[1]<144) || (b[0]==244 && b[1]>=144))) goto invalid;
        }
    }
    uint32_t c=b[0] & (total==1 ? 127u : 127u>>total);
    for (unsigned i=1;i<total;i++) c=(c<<6)|(b[i]&63);
    if (dst) {
        void *out=span(bus,dst,4,true);
        if (!out) return false;
        memcpy(out,&c,4);
    }
    memset(state,0,4);
    *result=c ? read : 0;
    return true;
invalid:
    memset(state,0,4);
    bus->heap->guest_errno=84;
    *result=legacy ? UINT32_MAX : UINT64_MAX;
    return true;
}

static bool extra_dispatch(const BionicBus *bus,enum op fn,const uint64_t *a,
                           size_t argc,uint64_t *r)
{
    uint64_t x=a[0],y=a[1],z=a[2];
    if (fn==ATEXIT_GUEST) {
        BionicExits *e=bus->exits;
        if (!e || !e->call || !x) return false;
        if (e->used==128) { *r=UINT32_MAX; return true; }
        e->entries[e->used++]=(BionicExit){x,y,z};
        return true;
    }
    if (fn==FINALIZE_GUEST) return finalize_guest(bus,x);
    if (fn==MB_MAX) { *r=4; return true; }
    if (fn==BTOW || fn==WTOB) {
        *r=(uint32_t)x<=127 ? (uint32_t)x : UINT32_MAX;
        return true;
    }
    if (!bus->heap) return false;
    if (fn==WCRTOMB) {
        unsigned char bytes[4];
        int n=guest_encode_utf8(x ? (uint32_t)y : 0,bytes);
        unsigned char *ps=z ? span(bus,z,4,true) : NULL;
        if (z && !ps) return false;
        if (n<0) { *r=UINT64_MAX; bus->heap->guest_errno=84; return true; }
        if (x) {
            void *out=span(bus,x,(unsigned)n,true);
            if (!out) return false;
            memcpy(out,bytes,(unsigned)n);
        }
        if (ps) memset(ps,0,4);
        *r=(unsigned)n;
        return true;
    }
    unsigned char tmp[4]={0};
    if (fn==MBTOW) return decode_one(bus,x,y,z,tmp,true,r);
    if (fn==MBRTOW && argc<4) return false;
    bool length=fn==MBRLEN;
    uint64_t p=length ? z : a[3];
    unsigned char *state=p ? span(bus,p,4,true) : bus->heap->utf8[length];
    return state && decode_one(bus,length ? 0 : x,length ? x : y,length ? y : z,state,false,r);
}
