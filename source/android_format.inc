/* Integer/string formats. Never pass a guest format or va_list to libc. */
typedef struct {
    const U *args;size_t left;
    U stack,top;int32_t offset;
} ArgReader;
static bool next_arg(const BionicBus *b,ArgReader *it,U *v)
{
    if (it->args) {
        if (!it->left) return false;
        *v=*it->args++;it->left--;return true;
    }
    U ptr;
    if (it->offset<0) {
        if (it->offset<-64 || it->offset%8 || it->top<(U)-it->offset) return false;
        ptr=it->top+it->offset;it->offset+=8;
    } else {
        ptr=it->stack;
        if (ptr>UINT64_MAX-8) return false;
        it->stack+=8;
    }
    return load_bytes(b,ptr,v,8);
}
static bool scan_text(const BionicBus *b,U src,const char *fmt,ArgReader *it,U *r)
{
    char input[2048];
    if (!getstr(b,src,input,sizeof input)) return false;
    char *p=input;
    unsigned matched=0;
    while (*fmt) {
        if (isspace((unsigned char)*fmt)) {
            while (isspace((unsigned char)*p)) ++p;
            ++fmt;continue;
        }
        if (*fmt!='%' || fmt[1]=='%') {
            if (*fmt=='%') fmt++;
            if (*p!=*fmt) break;
            p++;fmt++;continue;
        }
        fmt++;
        unsigned width=0;
        while (isdigit((unsigned char)*fmt)) {
            width=width*10+(*fmt++-'0');
            if (width>=sizeof input) return false;
        }
        unsigned bytes=4;
        if (*fmt=='l' || *fmt=='z') { bytes=8;fmt++;if (*fmt=='l') fmt++; }
        char code=*fmt++;
        if (!code || !strchr("diuxosc",code)) return false;
        if (code!='c') while (isspace((unsigned char)*p)) ++p;
        if (!*p) { if (!matched) RET(UINT32_MAX);break; }
        U dest;
        if (!next_arg(b,it,&dest)) return false;
        if (code=='s' || code=='c') {
            if (!width && code=='s') return false;
            if (!width) width=1;
            size_t n=code=='s'?strcspn(p," \t\r\n\v\f"):strlen(p);
            if (n>width) n=width;
            if (!span(b,dest,n+(code=='s'),true) || !store_bytes(b,dest,p,n)) return false;
            if (code=='s' && !store_bytes(b,dest+n,"",1)) return false;
            p+=n;
        } else {
            unsigned base=code=='i'?0:code=='x'?16:code=='o'?8:10;
            if (!width || width>strlen(p)) width=strlen(p);
            char save=p[width];p[width]=0;
            char *end;
            U val=(code=='d'||code=='i')?(U)strtoll(p,&end,base):strtoull(p,&end,base);
            p[width]=save;
            if (p==end) break;
            if (!store_bytes(b,dest,&val,bytes)) return false;
            p=end;
        }
        matched++;
    }
    RET(matched);
}
static bool ascii_fmt(const BionicBus *b,U p,char *buf,unsigned cap,bool wide)
{
    if (!wide) return getstr(b,p,buf,cap);
    for (unsigned i=0;i<cap;i++) {
        uint32_t v;
        if (!unit(b,p,i,4,&v) || v>127) return false;
        buf[i]=(char)v;
        if (!v) return true;
    }
    return false;
}
static bool formats(PARAMS)
{
    START;
    bool wide=op==OP_swprintf;
    bool list=op==OP_vsnprintf || op==OP_vfprintf || op==OP_vasprintf || op==OP_vsscanf || op==OP_vsyslog;
    unsigned first=op==OP_vsnprintf || op==OP_snprintf || wide ? 3 : 2;
    NEED(first+list);
    ArgReader it={.args=a+first,.left=argc-first};
    if (list) {
        U v[4];
        if (!load_bytes(b,a[first],v,32)) return false;
        it=(ArgReader){.stack=v[0],.top=v[1],.offset=(int32_t)v[3]};
    }
    char fmt[512];
    if (!ascii_fmt(b,a[first-1],fmt,sizeof fmt,wide)) return false;
    if (op==OP_sscanf || op==OP_vsscanf) return scan_text(b,x,fmt,&it,r);
    char out[2048],part[1024];
    unsigned n=0;
    for (char *p=fmt;*p;p++) {
        if (n>=sizeof out-1) ERR(75);
        if (*p!='%') { out[n++]=*p;continue; }
        ++p;
        if (*p=='%') {out[n++]='%';continue;}
        bool pad=*p=='0';
        unsigned width=0;
        while (isdigit((unsigned char)*p)) {
            width=width*10+(*p++-'0');
            if (width>=sizeof part) ERR(75);
        }
        bool big=*p=='l' || *p=='z' || *p=='j' || *p=='t';
        if (big) {++p;if (*p=='l') ++p;}
        U v;
        if (!*p || !next_arg(b,&it,&v)) return false;
        int k=0;
        if (*p=='s') {
            if (!ascii_fmt(b,v,part,sizeof part,big)) return false;
            k=(int)strlen(part);
        } else if (*p=='c') {part[0]=(char)v;k=1;}
        else {
            U u=big?v:(uint32_t)v;
            int64_t d=big?(int64_t)v:(int32_t)v;
            switch(*p) {
            case 'i':case 'd':k=snprintf(part,sizeof part,"%" PRId64,d);break;
            case 'u':k=snprintf(part,sizeof part,"%" PRIu64,u);break;
            case 'x':k=snprintf(part,sizeof part,"%" PRIx64,u);break;
            case 'X':k=snprintf(part,sizeof part,"%" PRIX64,u);break;
            case 'o':k=snprintf(part,sizeof part,"%" PRIo64,u);break;
            case 'p':k=snprintf(part,sizeof part,"0x%" PRIx64,v);break;
            default:ERR(22);
            }
        }
        if (k<0 || (unsigned)k>=sizeof part) ERR(75);
        unsigned fill=width>(unsigned)k?width-k:0;
        if (n+fill+k>=sizeof out) ERR(75);
        unsigned sign=pad && fill && k && part[0]=='-';
        if (sign) out[n++]='-';
        memset(out+n,pad?'0':' ',fill);n+=fill;
        memcpy(out+n,part+sign,k-sign);n+=k-sign;
    }
    out[n]=0;
    if (op==OP_fprintf || op==OP_vfprintf) {
        int fd=stream_fd(x);
        if (fd<0 || !write_file(&s->fd[fd],out,n)) ERR(9);
    } else if (op==OP_syslog || op==OP_vsyslog) {
        s->priority=x;
        memcpy(s->log,out,n<sizeof s->log?n+1:sizeof s->log-1);
        s->log[sizeof s->log-1]=0;RET(0);
    } else if (op==OP_vasprintf || op==OP_asprintf) {
        U ptr;
        if (!span(b,x,8,true) || !bionic_resize(b->heap,0,n+1,&ptr)) return false;
        if (!ptr) ERR(12);
        if (!store_bytes(b,ptr,out,n+1) || !store_bytes(b,x,&ptr,8)) return false;
    } else if (wide) {
        if (n>=y) ERR(75);
        if (!span(b,x,(n+1)*4,true)) return false;
        for (unsigned i=0;i<=n;i++) {
            if ((Byte)out[i]>=128) ERR(84);
            if (!store_bytes(b,x+i*4,(uint32_t[]){(Byte)out[i]},4)) return false;
        }
    } else if (y) {
        U len=n<y?n:y-1;
        if (!store_bytes(b,x,out,len) || !store_bytes(b,x+len,"",1)) return false;
    }
    RET(n);
}
