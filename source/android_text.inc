/* C / C.UTF-8 subset. Locale objects are per runtime. */
static bool convert_string(PARAMS)
{
    START;
    bool wide=op==OP_wcsnrtombs,limited=op!=OP_mbsrtowcs;
    NEED(limited?5:4);
    U ptr;
    if (!load_bytes(b,y,&ptr,8) || !ptr || (x&&!span(b,y,8,true))) return false;
    U limit=limited?z:STRING_LIMIT,cap=x?a[limited?3:2]:STRING_LIMIT;
    U ps=a[limited?4:3];
    Byte tmpstate[4]={0};
    Byte *state=ps?span(b,ps,4,true):s->data+7000;
    if (!state) return false;
    if (!x) { memcpy(tmpstate,state,4);state=tmpstate; }
    U done=0,used=0;
    while (used<limit && done<cap && used<STRING_LIMIT) {
        if (wide) {
            uint32_t cp;Byte encoded[4];
            if (!unit(b,ptr,0,4,&cp)) return false;
            int k=guest_encode_utf8(cp,encoded);
            if (k<0) { if (x) store_bytes(b,y,&ptr,8); ERR(84); }
            if ((unsigned)k>cap-done) break;
            if (x && !store_bytes(b,x+done,encoded,k)) return false;
            if (!cp) { ptr=0;break; }
            ptr+=4;used++;done+=k;
        } else {
            U k;
            if (!decode_one(b,x?x+done*4:0,ptr,limit-used,state,false,&k)) return false;
            if (k==UINT64_MAX) { if (x) store_bytes(b,y,&ptr,8); ERR(84); }
            if (k==UINT64_MAX-1) {ptr+=limit-used;break;}
            if (!k) {ptr=0;break;}
            ptr+=k;used+=k;done++;
        }
    }
    if (x && !store_bytes(b,y,&ptr,8)) return false;
    RET(done);
}
static bool number_fp(PARAMS)
{
    START;
    bool wide=op==OP_wcstof || op==OP_wcstod || op==OP_wcstold;
    bool single=op==OP_strtof || op==OP_wcstof;
    bool quad=op==OP_strtold || op==OP_strtold_l || op==OP_wcstold;
    char str[1024],*end=NULL;
    for (unsigned i=0;;i++) {
        uint32_t c;
        if (i>=sizeof str || !unit(b,x,i,wide?4:1,&c)) return false;
        str[i]=c>127?0:(char)c;
        if (!str[i]) break;
    }
    if (y && !span(b,y,8,true)) return false;
    errno=0;
    b->runtime->fp[0]=b->runtime->fp[1]=0;
    if (single) {
        float v=strtof(str,&end);
        memcpy(r,&v,4);
    } else if (quad) {
        long double v=strtold(str,&end);
        /* Return a binary128 value in the guest vector register. Source
         * precision is limited to the native long double parser. */
        U hi=signbit(v)?UINT64_C(1)<<63:0,lo=0;
        if (!isfinite(v)) hi|=isnan(v)?UINT64_C(0x7fff800000000000):UINT64_C(0x7fff000000000000);
        else if (v!=0) {
            int e=0;
            long double f=frexpl(fabsl(v),&e);
            if (e>=-16381) { hi|=(U)(e+16382)<<48;f=f*2-1; }
            else f=ldexpl(f,e+16382);
            f=ldexpl(f,48);
            U top=(U)f;
            hi|=top;
            lo=(U)ldexpl(f-top,64);
        }
        *r=lo;s->fp[1]=hi;
    } else {
        double v=strtod(str,&end);
        memcpy(r,&v,8);
    }
    s->fp[0]=*r;
    if (errno==ERANGE) b->heap->guest_errno=34;
    U next=x+(end-str)*(wide?4:1);
    return !y || store_bytes(b,y,&next,8);
}
static bool text_ops(PARAMS)
{
    START;
    wint_t c=(wint_t)x;
    char name[64];
    switch(op) {
    case OP_iswalpha_l:RET(!!iswalpha(c));
    case OP_iswblank_l:RET(!!iswblank(c));
    case OP_iswcntrl_l:RET(!!iswcntrl(c));
    case OP_iswdigit_l:RET(!!iswdigit(c));
    case OP_iswlower_l:RET(!!iswlower(c));
    case OP_iswprint_l:RET(!!iswprint(c));
    case OP_iswpunct_l:RET(!!iswpunct(c));
    case OP_iswspace_l:RET(!!iswspace(c));
    case OP_iswupper_l:RET(!!iswupper(c));
    case OP_iswxdigit_l:RET(!!iswxdigit(c));
    case OP_towlower_l:RET(towlower(c));
    case OP_towupper_l:RET(towupper(c));
    case OP_strtod:case OP_strtof:case OP_strtold:case OP_strtold_l:
    case OP_wcstod:case OP_wcstof:case OP_wcstold:return number_fp(b,op,a,argc,r);
    case OP_mbsrtowcs:case OP_mbsnrtowcs:case OP_wcsnrtombs:return convert_string(b,op,a,argc,r);
    case OP_newlocale:case OP_setlocale:
        if (y) {
            if (!getstr(b,y,name,sizeof name)) return false;
            if (*name && strcmp(name,"C") && strcmp(name,"C.UTF-8") && strcmp(name,"POSIX") && strcmp(name,"en_US.UTF-8"))
                return fault(b,r,2,0);
        }
        if (op==OP_setlocale) {
            if (y) s->utf_locale=strcmp(name,"C") && strcmp(name,"POSIX");
            RET(put_static(s,5600,s->utf_locale?"C.UTF-8":"C"));
        }
        if (!y) return fault(b,r,22,0);
        for (unsigned i=0;i<16;i++) if (!s->locales[i]) {
            s->locales[i]=true; RET(BIONIC_STDIO+5700+8*i);
        }
        return fault(b,r,12,0);
    case OP_freelocale:case OP_uselocale: {
        U index=x-(BIONIC_STDIO+5700);
        if (x && x!=UINT64_MAX && (index>=128 || index%8 || !s->locales[index/8]))
            return fault(b,r,22,0);
        if (op==OP_freelocale) {
            if (index<128) s->locales[index/8]=false;
            RET(0);
        }
        U old=s->t[s->current].locale;
        if (x) s->t[s->current].locale=x;
        RET(old);
    }
    case OP_localeconv: {
        U ptrs[10];
        ptrs[0]=put_static(s,5900,".");
        for (int i=1;i<10;i++) ptrs[i]=ptrs[0]+1;
        memcpy(s->data+6000,ptrs,sizeof ptrs);
        memset(s->data+6080,127,14);
        RET(BIONIC_STDIO+6000);
    }
    case OP_wcscoll_l:case OP_strcoll_l: {
        unsigned w=op==OP_wcscoll_l?4:1;
        for (size_t i=0;i<STRING_LIMIT;i++) {
            uint32_t left,right;
            if (!unit(b,x,i,w,&left) || !unit(b,y,i,w,&right)) return false;
            if (left!=right || !left) RET(order(left,right));
        }
        return false;
    }
    case OP_strxfrm_l:case OP_wcsxfrm_l: {
        unsigned w=op==OP_wcsxfrm_l?4:1;
        for (size_t i=0;i<STRING_LIMIT;i++) {
            uint32_t v;
            if (!unit(b,y,i,w,&v)) return false;
            if (i<z && !store_bytes(b,x+i*w,&v,w)) return false;
            if (!v) RET(i);
        }
        return false;
    }
    case OP_strerror_r: {
        const char *msg=strerror((int)x);
        if (!msg) RET(22);
        size_t n=strlen(msg);
        if (z && (!store_bytes(b,y,msg,n<z?n:z-1) || !store_bytes(b,y+(n<z?n:z-1),"",1))) return false;
        RET(n>=z?34:0);
    }
    case OP_strftime: case OP_strftime_l: {
        NEED(4);
        char format[256],out[1024];int32_t d[9];
        if (!getstr(b,z,format,sizeof format) || !load_bytes(b,a[3],d,sizeof d)) return false;
        struct tm dt={.tm_sec=d[0],.tm_min=d[1],.tm_hour=d[2],.tm_mday=d[3],.tm_mon=d[4],
            .tm_year=d[5],.tm_wday=d[6],.tm_yday=d[7],.tm_isdst=d[8]};
        size_t n=strftime(out,sizeof out,format,&dt);
        if (!n || n>=y) RET(0);
        *r=n;return store_bytes(b,x,out,n+1);
    }
    default:return false;
    }
}
void android_fp_result(const AndroidRuntime *s,U out[2]) { memcpy(out,s->fp,16); }
