/* Dispatch primitives share the guest's scheduler. No host signals or fds. */
static U now_ns(int clockid)
{
    struct timespec ts={0};
    clock_gettime(clockid?CLOCK_MONOTONIC:CLOCK_REALTIME,&ts);
    return (U)ts.tv_sec*1000000000+ts.tv_nsec;
}
static bool event_ready(GuestEvent *e,GuestThread *t)
{
    if (e->kind==OP_signalfd) return !!(e->value&t->pending);
    if (e->kind==OP_timerfd_create) return e->value && now_ns(e->clockid)>=e->value;
    return e->kind==OP_eventfd && e->value;
}
static bool dispatch_ops(PARAMS)
{
    START;
    GuestThread *t=&s->t[s->current];
    t->waiting=false;
    switch(op) {
    case OP_calloc:
        if (x && y>UINT64_MAX/x) return fault(b,r,12,0);
        return bionic_resize(b->heap,0,x*y,r);
    case OP_getpid:RET(1);
    case OP_gettid:RET(s->current+1);
    case OP_getpagesize:RET(4096);
    case OP_getprogname:RET(put_static(s,7300,"lunaria"));
    case OP_strerror: {
        const char *v=strerror((int)x);
        if (!v || strlen(v)>=512) RET(0);
        RET(put_static(s,7400,v));
    }
    case OP_strdup: {
        U len;
        if (!bionic_dispatch(b,bionic_lookup("libc.so","LIBC","strlen"),a,&len)) return false;
        if (!bionic_resize(b->heap,0,len+1,r) || !*r) RET(0);
        void *src=span(b,x,len+1,false);
        return src && store_bytes(b,*r,src,len+1);
    }
    case OP_asprintf: case OP_vsyslog:return formats(b,op,a,argc,r);
    case OP_dprintf: {
        U input[16];
        if (argc>16 || x>=FDS) ERR(9);
        memcpy(input,a,8*argc);input[0]=stream(x);
        return formats(b,OP_fprintf,input,argc,r);
    }
    case OP_sleep:case OP_usleep: {
        if (op==OP_sleep && x) RET(x);
        if (x>100000) ERR(11);
        struct timespec delay={0,x*1000};
        if (nanosleep(&delay,NULL)) ERR(4);
        RET(0);
    }
    case OP_lseek:
        if (x>=FDS || !s->fd[x].node) ERR(9);
        if (!files(b,OP_fseeko,(U[]){stream(x),y,z},3,r)) return false;
        if (*r) return true;
        RET(s->fd[x].pos);
    case OP_pread:case OP_pwrite: {
        NEED(4);
        if (x>=FDS || !s->fd[x].node) ERR(9);
        if (a[3]>MAXFILE) ERR(22);
        File saved=s->fd[x];
        s->fd[x].pos=a[3];s->fd[x].npush=0;
        bool ok=op==OP_pread?files(b,OP_read,a,argc,r):xml_dispatch(b,OP_write,a,argc,r);
        s->fd[x]=saved;return ok;
    }
    case OP_posix_fadvise:NEED(4);RET(x>=FDS || !s->fd[x].node?9:a[3]>5?22:0);
    case OP_pthread_attr_init:case OP_pthread_attr_destroy: {
        Byte data[56]={0};
        if (op==OP_pthread_attr_init) {
            U size=131072;memcpy(data+16,&size,8);
        }
        return store_bytes(b,x,data,56);
    }
    case OP_pthread_attr_setdetachstate:
        if (y>1) RET(22);
        return store_bytes(b,x,&y,4);
    case OP_pthread_attr_setstacksize:
        if (y<16384 || !span(b,x,56,true)) RET(22);
        return store_bytes(b,x+16,&y,8);
    case OP_pthread_attr_getschedpolicy:case OP_pthread_attr_getschedparam:case OP_pthread_attr_setschedparam: {
        if (!span(b,x,56,false)) return false;
        uint32_t v;
        if (op==OP_pthread_attr_setschedparam)
            return load_bytes(b,y,&v,4) && store_bytes(b,x+36,&v,4);
        return load_bytes(b,x+(op==OP_pthread_attr_getschedpolicy?32:36),&v,4) && store_bytes(b,y,&v,4);
    }
    case OP_pthread_setschedparam:
        if (!x || x>THREADS || !s->t[x-1].active) RET(3);
        if (!load_bytes(b,z,&s->t[x-1].priority,4)) return false;
        s->t[x-1].policy=y;RET(0);
    case OP_pthread_create: {
        NEED(4);
        if (!s->callback || !span(b,x,8,true)) return false;
        uint32_t detach=0;
        if (y && !load_bytes(b,y,&detach,4)) return false;
        unsigned prev=s->current;
        for (U id=1;id<=THREADS;id++) if (android_attach(s,id)) {
            s->current=id-1;
            s->t[id-1].detached=detach&1;
            U result=0;
            bool ok=store_bytes(b,x,&id,8) && callback(s,z,a[3],0,0,1,&result);
            if (!s->t[id-1].done && ok) ok=android_finish_thread(s,result);
            s->current=prev;
            if (!ok) {s->t[id-1].active=false;return false;}
            RET(0);
        }
        RET(11);
    }
    case OP_pthread_exit: return android_finish_thread(s,x);
    case OP_sigemptyset:case OP_sigfillset: {
        U val=op==OP_sigfillset?UINT64_MAX:0;
        return store_bytes(b,x,&val,8);
    }
    case OP_sigdelset:case OP_sigaddset:case OP_sigismember: {
        U val;
        if (!y || y>64) ERR(22);
        if (!load_bytes(b,x,&val,8)) return false;
        U bit=UINT64_C(1)<<(y-1);
        if (op==OP_sigismember) RET(!!(val&bit));
        if (op==OP_sigaddset) val|=bit;else val&=~bit;
        return store_bytes(b,x,&val,8);
    }
    case OP_sigaction:
        if (!x || x>64 || x==9 || x==19) ERR(22);
        if (z && !store_bytes(b,z,s->actions[x-1],32)) return false;
        return !y || load_bytes(b,y,s->actions[x-1],32);
    case OP_pthread_sigmask: {
        U val=0;
        if (y && !load_bytes(b,y,&val,8)) return false;
        if (z && !store_bytes(b,z,&t->mask,8)) return false;
        if (!y) RET(0);
        if (x>2) RET(22);
        t->mask=x==0?t->mask|val:x==1?t->mask&~val:val;
        RET(0);
    }
    case OP_pthread_kill:
        if (!x || x>THREADS || !s->t[x-1].active) RET(3);
        if (y>64) RET(22);
        if (y) s->t[x-1].pending|=UINT64_C(1)<<(y-1);
        RET(0);
    case OP_sigsuspend: {
        U mask;
        if (!load_bytes(b,x,&mask,8)) return false;
        U pending=t->pending&~mask;
        if (!pending) return park(t);
        t->pending&=~(pending&((U)0-pending));ERR(4);
    }
    case OP_sem_init:case OP_sem_post:case OP_sem_destroy:case OP_sem_wait:case OP_sem_timedwait: {
        uint32_t v;
        if (!load_bytes(b,x,&v,4)) return false;
        if (op==OP_sem_init) { if (z>INT32_MAX || y) ERR(22);v=z; }
        else if (v>INT32_MAX) ERR(22);
        else if (op==OP_sem_destroy) v=UINT32_MAX;
        else if (op==OP_sem_post) {if (v==INT32_MAX) ERR(75);v++;}
        else if (v) v--;
        else {
            if (op==OP_sem_timedwait) {
                U ts[2];
                if (!load_bytes(b,y,ts,16)) return false;
                if (ts[1]>=1000000000) ERR(22);
                if (ts[0]*1000000000+ts[1]<=now_ns(0)) ERR(110);
            }
            return park(t);
        }
        return store_bytes(b,x,&v,4);
    }
    case OP_eventfd:case OP_epoll_create:case OP_timerfd_create:case OP_signalfd: {
        U val=0;
        if (op==OP_signalfd && !load_bytes(b,y,&val,8)) return false;
        if (op==OP_eventfd) val=(uint32_t)x;
        if (op==OP_timerfd_create && x>1) ERR(22);
        if (op==OP_epoll_create && !x) ERR(22);
        for (unsigned i=0;i<16;i++) if (!s->events[i].kind) {
            s->events[i]=(GuestEvent){.kind=op,.clockid=(int)x,.value=val,.semaphore=y&1};RET(48+i);
        }
        ERR(24);
    }
    default:break;
    }
    if (x<48 || x>=64 || !s->events[x-48].kind) ERR(9);
    GuestEvent *e=&s->events[x-48];
    if (op==OP_eventfd_write || op==OP_eventfd_read) {
        if (e->kind!=OP_eventfd) ERR(22);
        if (op==OP_eventfd_write) {
            if (y==UINT64_MAX) ERR(22);
            if (UINT64_MAX-e->value<=y) ERR(11);
            e->value+=y;RET(0);
        }
        if (!e->value) ERR(11);
        U v=e->semaphore?1:e->value;
        if (!store_bytes(b,y,&v,8)) return false;
        e->value-=v;RET(0);
    }
    if (op==OP_timerfd_settime) {
        NEED(4);
        U v[4];
        if (e->kind!=OP_timerfd_create || !load_bytes(b,z,v,32)) return false;
        if (v[1]>=1000000000 || v[3]>=1000000000) ERR(22);
        U now=now_ns(e->clockid);
        U left=e->value>now?e->value-now:0;
        U old[]={e->interval/1000000000,e->interval%1000000000,left/1000000000,left%1000000000};
        if (a[3] && !store_bytes(b,a[3],old,32)) return false;
        e->interval=v[0]*1000000000+v[1];e->value=v[2]*1000000000+v[3];
        if (e->value && !(y&1)) e->value+=now;
        RET(0);
    }
    if (e->kind!=OP_epoll_create) ERR(22);
    NEED(4);
    if (op==OP_epoll_ctl) {
        if (z<48 || z>=64 || !s->events[z-48].kind || z==x) ERR(9);
        U *w=e->watch[z-48];
        if (y==2) { w[0]=0;RET(0); }
        if (y==1 && w[0]) ERR(17);
        if (y!=1 && y!=3) ERR(22);
        return load_bytes(b,a[3],w,16);
    }
    if (op==OP_epoll_wait) {
        if (!z) ERR(22);
        unsigned count=0;
        for (unsigned i=0;i<16 && count<z;i++)
            if ((e->watch[i][0]&1) && event_ready(s->events+i,t)) {
                if (!store_bytes(b,y+16*count,e->watch[i],16)) return false;
                count++;
            }
        if (!count && a[3]) return park(t);
        RET(count);
    }
    return false;
}
