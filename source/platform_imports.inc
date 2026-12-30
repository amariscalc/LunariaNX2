/* Additional bounded libc calls for the Android platform runtime. */
static bool platform_ops(PARAMS)
{
    START;
    switch(op) {
    case OP_gmtime_r:return icu_dispatch(b,OP_localtime_r,a,argc,r);
    case OP_fseeko64:return files(b,OP_fseeko,a,argc,r);
    case OP_ftello64:return files(b,OP_ftello,a,argc,r);
    case OP_fgetc:return files(b,OP_getc,a,argc,r);
    case OP___gnu_strerror_r: {
        const char *msg=strerror((int)x);
        if (!msg || strlen(msg)>=512) return false;
        size_t len=strlen(msg)+1;
        if (len>z) RET(put_static(s,21200,msg));
        if (!store_bytes(b,y,msg,len)) return false;
        RET(y);
    }
    case OP_puts: {
        char line[2048];
        if (!getstr(b,x,line,sizeof line)) return false;
        File *f=s->fd+1;
        if (!f->node || !write_file(f,line,strlen(line)) || !write_file(f,"\n",1)) ERR(5);
        RET(strlen(line)+1);
    }
    case OP___register_atfork:
        NEED(4);
        if (s->fork_count>=32) RET(12);
        memcpy(s->fork_hooks[s->fork_count++],a,32);
        RET(0);
    case OP___android_log_vprint:
        NEED(4);
        if (!getstr(b,y,s->ident,sizeof s->ident)) return false;
        if (!formats(b,OP_vsyslog,(U[]){x,z,a[3]},3,r)) return false;
        RET(strlen(s->log));
    case OP___memchr_chk:
        NEED(4);
        if (z>a[3]) { s->stopped=true;return false; }
        return bionic_dispatch(b,bionic_lookup("libc.so","LIBC","memchr"),a,r);
    case OP_atoll: return parse_integer(b,TO_LL,x,0,10,r);
    case OP_memmem: {
        NEED(4);
        U len=a[3];
        if (!len) RET(x);
        if (len>y) RET(0);
        const Byte *dst=span(b,x,y,false),*needle=span(b,z,len,false);
        if (!dst || !needle) return false;
        for (size_t i=0;i<=y-len;i++) if (dst[i]==*needle && !memcmp(dst+i,needle,len)) RET(x+i);
        RET(0);
    }
    case OP_sysinfo: {
        /* LP64 Linux layout, reporting the cooperative guest heap only. */
        struct timespec ts;
        if (clock_gettime(CLOCK_MONOTONIC,&ts)) ERR(5);
        U info[14]={[0]=(U)ts.tv_sec,[4]=BIONIC_MAX_BYTES,[5]=BIONIC_MAX_BYTES-b->heap->used,
                    [10]=1,[13]=1};
        return store_bytes(b,x,info,sizeof info);
    }
    case OP_strcoll: return text_ops(b,OP_strcoll_l,a,argc,r);
    case OP_strxfrm: return text_ops(b,OP_strxfrm_l,a,argc,r);
    case OP_strspn:case OP_strcspn:case OP_strpbrk: {
        bool set[256]={0};
        uint32_t v;
        for (size_t i=0;;i++) {
            if (i>=STRING_LIMIT || !unit(b,y,i,1,&v)) return false;
            if (!v) break;
            set[v]=true;
        }
        for (size_t i=0;i<STRING_LIMIT;i++) {
            if (!unit(b,x,i,1,&v)) return false;
            if (!v || set[v]!=(op==OP_strspn)) RET(op==OP_strpbrk?(v?x+i:0):i);
        }
        return false;
    }
    case OP_memalign:
        if (!x || (x&(x-1)) || x>BIONIC_SLOT_BYTES) return fault(b,r,22,0);
        return bionic_resize(b->heap,0,y,r);
    case OP_powf:case OP_logf:case OP_log10f:case OP_atan2f:case OP_exp2f:case OP_exp: {
        s->fp[0]=s->fp[1]=0;
        if (op==OP_exp) {
            double num;
            memcpy(&num,s->math_arg,8);
            num=exp(num);memcpy(s->fp,&num,8);
        } else {
            float l,h,val;
            memcpy(&l,s->math_arg,4);memcpy(&h,s->math_arg+1,4);
            val=op==OP_exp2f?exp2f(l):op==OP_powf?powf(l,h):op==OP_logf?logf(l):op==OP_log10f?log10f(l):atan2f(l,h);
            memcpy(s->fp,&val,4);
        }
        RET(s->fp[0]);
    }
    case OP_rand:
        s->rand_state=s->rand_state*1103515245u+12345u;
        RET(s->rand_state&INT32_MAX);
    case OP_sched_yield:
#ifdef __SWITCH__
        svcSleepThread(0);
#else
        if (sched_yield()) ERR(5);
#endif
        RET(0);
    case OP___vsprintf_chk:
    case OP___vsnprintf_chk: {
        bool bounded=op==OP___vsnprintf_chk;
        NEED(bounded?6:5);
        U limit=bounded?y:z,capacity=bounded?a[3]:z;
        if (limit>capacity) { s->stopped=true;return false; }
        U args[]={x,limit,a[bounded?4:3],a[bounded?5:4]};
        if (!formats(b,OP_vsnprintf,args,4,r)) return false;
        if (!bounded && *r!=UINT64_MAX && *r>=limit) { s->stopped=true;return false; }
        return true;
    }
    case OP___memcpy_chk:case OP___memset_chk:case OP___strlcpy_chk:
        NEED(4);
        if (z>a[3]) {s->stopped=true;return false;}
        if (op==OP___strlcpy_chk) return core_dispatch(b,OP_strlcpy,a,argc,r);
        return bionic_dispatch(b,bionic_lookup("libc.so","LIBC",op==OP___memcpy_chk?"memcpy":"memset"),a,r);
    case OP___strlen_chk:
        if (!core_dispatch(b,OP_strnlen,a,argc,r)) return false;
        if (*r==y) {s->stopped=true;return false;}
        return true;
    case OP___android_log_write:
        if (!getstr(b,y,s->ident,sizeof s->ident) || !getstr(b,z,s->log,sizeof s->log)) return false;
        s->priority=x;RET(1);
    case OP_gmtime:
    case OP_localtime:return icu_dispatch(b,OP_localtime_r,(U[]){x,BIONIC_STDIO+20800,0},3,r);
    case OP_timegm:case OP_mktime: {
        /* Guest local time is UTC. Normalize the month before counting days. */
        int32_t t[9];
        if (!load_bytes(b,x,t,sizeof t)) return false;
        int64_t mo=t[4],year=(int64_t)t[5]+1900+mo/12;
        mo%=12;
        if (mo<0) { year--;mo+=12; }
        if (year<1 || year>9999) ERR(75);
        static const int before[]={0,31,59,90,120,151,181,212,243,273,304,334};
        int64_t prev=year-1;
        int leap=(year%4==0 && (year%100!=0 || year%400==0));
        int64_t days=prev*365+prev/4-prev/100+prev/400-719162+
                     before[mo]+(mo>1 && leap)+t[3]-1;
        int64_t secs=((days*24+t[2])*60+t[1])*60+t[0];
        U scratch=BIONIC_STDIO+21000,ptr;
        if (!store_bytes(b,scratch,&secs,8) ||
            !icu_dispatch(b,OP_localtime_r,(U[]){scratch,x,0},3,&ptr)) return false;
        if (!ptr) ERR(75);
        RET((U)secs);
    }
    case OP_lseek64:return dispatch_ops(b,OP_lseek,a,argc,r);
    case OP_strcasecmp:return core_dispatch(b,OP_strncasecmp,(U[]){x,y,STRING_LIMIT},3,r);
    case OP_fchown:
        if (x>=FDS || !s->fd[x].node) ERR(9);
        if ((y!=10000 && (uint32_t)y!=UINT32_MAX) || (z!=10000 && (uint32_t)z!=UINT32_MAX)) ERR(1);
        RET(0);
    case OP_mremap:
        NEED(4);
        if (a[3]>1 || !x || !y || !z || !bionic_heap_span(b->heap,x,y)) ERR(22);
        if (!bionic_resize(b->heap,x,z,r) || !*r) ERR(12);
        return true;
    case OP_access:case OP_utime:case OP_utimes: {
        char path[PATHCAP];
        if (!guest_path(b,-100,x,path) || resolve(s,path)) ERR(2);
        Entry *e=entry(s,path);
        if (!e) ERR(2);
        if (op==OP_access) {
            if (y>7) ERR(22);
            if (((e->node->mode>>6)&y)!=y) ERR(13);
            RET(0);
        }
        if (!y) return files(b,OP_utimensat,(U[]){(U)-100,x,0},3,r);
        if (op==OP_utime) {
            int64_t seconds[2];
            if (!load_bytes(b,y,seconds,sizeof seconds)) return false;
            memcpy(e->node->times,(int64_t[]){seconds[0],0,seconds[1],0},32);RET(0);
        }
        int64_t v[4];
        if (!load_bytes(b,y,v,32)) return false;
        for (int i=1;i<4;i+=2) {
            if (v[i]<0 || v[i]>999999) ERR(22);
            v[i]*=1000;
        }
        memcpy(e->node->times,v,32);RET(0);
    }
    case OP_mktemp:case OP_mkdtemp: {
        char temp[PATHCAP],path[PATHCAP];
        if (!getstr(b,x,temp,sizeof temp)) return false;
        size_t n=strlen(temp);
        if (n<6 || strcmp(temp+n-6,"XXXXXX")) return fault(b,r,22,0);
        for (unsigned i=0;i<NODES;i++) {
            snprintf(temp+n-6,7,"%06u",++s->temp_counter%1000000);
            if (!normalize(s->cwd,temp,path) || !parent_dir(s,path)) return fault(b,r,2,0);
            if (entry(s,path)) continue;
            if (!store_bytes(b,x,temp,n+1)) return false;
            if (op==OP_mkdtemp && !add_entry(s,path,DIRMODE|0700,NULL)) return fault(b,r,28,0);
            RET(x);
        }
        return fault(b,r,17,0);
    }
    case OP_getopt_long: {
        NEED(5);
        if (!s->optindex) s->optindex=1;
        memset(s->data+20700,0,8);
        if (s->optindex>=x) RET(UINT32_MAX);
        U ptr,arg=0;
        char word[256],opts[128];
        if (!load_bytes(b,y+8*s->optindex,&ptr,8) || !getstr(b,ptr,word,sizeof word)) return false;
        if (word[0]!='-' || !word[1]) RET(UINT32_MAX);
        ++s->optindex;
        uint32_t val=0,required=0;U flag=0;
        if (word[1]=='-') {
            if (!word[2]) RET(UINT32_MAX);
            char *eq=strchr(word,'=');
            if (eq) { *eq=0;arg=ptr+(eq-word)+1; }
            bool found=false;
            for (uint32_t i=0;i<128 && a[3];i++) {
                U item[4];
                if (!load_bytes(b,a[3]+32*i,item,32)) return false;
                if (!item[0]) break;
                if (!getstr(b,item[0],opts,sizeof opts)) return false;
                if (strcmp(word+2,opts)) continue;
                val=item[3];flag=item[2];required=(uint32_t)item[1];found=true;
                if (a[4] && !store_bytes(b,a[4],&i,4)) return false;
                break;
            }
            if (!found || (arg&&!required)) RET('?');
        } else {
            if (!getstr(b,z,opts,sizeof opts)) return false;
            char *opt=strchr(opts,word[1]);if (!opt) RET('?');
            val=(Byte)word[1];required=opt[1]==':';
            if (required && word[2]) arg=ptr+2;
        }
        if (required==1 && !arg) {
            if (s->optindex>=x) RET('?');
            if (!load_bytes(b,y+8*s->optindex++,&arg,8)) return false;
        }
        memcpy(s->data+20700,&arg,8);
        if (flag) return store_bytes(b,flag,&val,4);
        RET(val);
    }
    default:return false;
    }
}
