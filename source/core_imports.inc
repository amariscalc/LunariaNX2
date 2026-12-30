/* CoreFoundation depends on a few BSD and Android interfaces. All user,
 * path, networking and logging operations stay inside the guest model. */
static bool core_dispatch(PARAMS)
{
    START;
    switch(op) {
    case OP___stack_chk_fail: s->stopped=true;return false;
    case OP___android_log_print: {
        U v[16]={x};
        if (argc>16 || !getstr(b,y,s->ident,sizeof s->ident)) return false;
        memcpy(v+1,a+2,(argc-2)*8);
        if (!formats(b,OP_syslog,v,argc-1,r)) return false;
        RET(strlen(s->log));
    }
    case OP_vsprintf: {
        U v[]={x,2048,y,z};
        return formats(b,OP_vsnprintf,v,4,r);
    }
    case OP_rmdir: case OP_unlink:case OP_chmod: {
        char path[PATHCAP];
        if (!guest_path(b,-100,x,path)) ERR(22);
        Entry *item=entry(s,path);
        if (!item) ERR(2);
        if (op==OP_chmod) {item->node->mode=kind(item->node)|(y&0777);RET(0);}
        if ((op==OP_rmdir)!=(kind(item->node)==DIRMODE)) ERR(op==OP_rmdir?20:21);
        return files(b,OP_remove,a,argc,r);
    }
    case OP_fsync:if (x>=FDS || !s->fd[x].node) ERR(9); RET(0);
    case OP_readdir_r: {
        U ptr;
        if (!files(b,OP_readdir,a,argc,&ptr)) return false;
        if (ptr) {
            void *src=span(b,ptr,280,false);
            if (!src || !store_bytes(b,y,src,280)) return false;
            ptr=y;
        }
        return store_bytes(b,z,&ptr,8);
    }
    case OP_strlcpy:case OP_strlcat: {
        U len,off=0;
        if (!bionic_dispatch(b,bionic_lookup("libc.so","LIBC","strlen"),(U[]){y,0,0},&len)) return false;
        if (op==OP_strlcat && !core_dispatch(b,OP_strnlen,(U[]){x,z,0},3,&off)) return false;
        if (off<z) {
            U k=len<z-off?len:z-off-1;
            void *src=span(b,y,k,false);
            Byte *dst=span(b,x+off,k+1,true);
            if (!dst || (k && !src)) return false;
            if (k) memmove(dst,src,k);
            dst[k]=0;
        }
        RET(len+off);
    }
    case OP_strnlen:case OP_strncasecmp: {
        U limit=op==OP_strnlen?y:z;
        for (U i=0;i<limit;i++) {
            uint32_t v,w;
            if (i>=STRING_LIMIT || !unit(b,x,i,1,&v)) return false;
            if (op==OP_strnlen) { if (!v) RET(i);continue; }
            if (!unit(b,y,i,1,&w)) return false;
            if (!v || tolower(v)!=tolower(w)) RET(order(tolower(v),tolower(w)));
        }
        RET(op==OP_strnlen?limit:0);
    }
    case OP_strtok: {
        char split[256];if (!getstr(b,y,split,sizeof split)) return false;
        U *next=s->tokenizer+s->current;
        if (x) *next=x;
        if (!*next) RET(0);
        U start=0;
        for (size_t i=0;i<STRING_LIMIT;i++) {
            uint32_t v;
            if (!unit(b,*next,i,1,&v)) return false;
            if (!v) { *next=0;RET(start); }
            if (strchr(split,v)) {
                if (start) {
                    if (!store_bytes(b,*next+i,"",1)) return false;
                    *next+=i+1; RET(start);
                }
            } else if (!start) start=*next+i;
        }
        return false;
    }
    case OP_gethostname:
        if (y<8) ERR(36);
        return store_bytes(b,x,"lunaria",8);
    case OP_getuid:case OP_geteuid:case OP_getegid:RET(10000);
    case OP_getpwuid:case OP_getpwnam: {
        if (op==OP_getpwuid && x!=10000) RET(0);
        if (op==OP_getpwnam) {
            char name[32];
            if (!getstr(b,x,name,sizeof name)) return false;
            if (strcmp(name,"guest")) RET(0);
        }
        U v[]={put_static(s,20100,"guest"),put_static(s,20120,""),((U)10000<<32)|10000,
               BIONIC_STDIO+20120,put_static(s,20140,"/"),BIONIC_STDIO+20120};
        memcpy(s->data+20000,v,sizeof v);RET(BIONIC_STDIO+20000);
    }
    case OP_malloc_usable_size: {
        U off=x-BIONIC_HEAP_BASE,k=off/BIONIC_SLOT_BYTES;
        if (off%BIONIC_SLOT_BYTES || k>=BIONIC_SLOTS) RET(0);
        RET(b->heap->slots[k].length);
    }
    case OP_bsearch: {
        NEED(5);
        if (!a[3] || z>SIZE_MAX/a[3] || !span(b,y,z*a[3],false)) return false;
        U low=0,high=z;
        while (low<high) {
            U i=low+(high-low)/2,p=y+i*a[3],cmp;
            if (!callback(s,a[4],x,p,0,2,&cmp)) return false;
            if (!(int32_t)cmp) RET(p);
            if ((int32_t)cmp<0) high=i;else low=i+1;
        }
        RET(0);
    }
    case OP_scalbn: {
        double f;memcpy(&f,s->math_arg,8);
        f=scalbn(f,(int)x);memcpy(s->fp,&f,8);s->fp[1]=0;RET(s->fp[0]);
    }
    case OP_clock_getres: {
        if (x>1) ERR(22);
        struct timespec ts;
        if (clock_getres(x?CLOCK_MONOTONIC:CLOCK_REALTIME,&ts)) ERR(5);
        return !y || store_bytes(b,y,(U[]){ts.tv_sec,ts.tv_nsec},16);
    }
    case OP_dladdr: {
        const char *name=bionic_name(x);
        if (!name) RET(0);
        U v[]={put_static(s,20400,"libc.so"),TOKEN_BASE,put_static(s,20500,name),x};
        *r=1;return store_bytes(b,y,v,32);
    }
    case OP_pthread_equal:RET(x==y);
    case OP_pthread_attr_setscope:
        if (!span(b,x,56,true)) return false;
        RET(y?95:0);
    case OP_pthread_setname_np:
        if (!x || x>THREADS || !s->t[x-1].active) RET(3);
        if (!getstr(b,y,s->thread_names[x-1],16)) RET(34);
        RET(0);
    case OP___FD_ISSET_chk:case OP___FD_CLR_chk: {
        if (x>=1024 || x/8>=z) return false;
        Byte *ptr=span(b,y+x/8,1,op==OP___FD_CLR_chk);
        if (!ptr) return false;
        if (op==OP___FD_ISSET_chk) RET(!!(*ptr&(1u<<(x&7))));
        *ptr&=~(1u<<(x&7));RET(0);
    }
    case OP_ppoll:return local_net(b,OP_poll,a,argc,r);
    default:break;
    }
    if (x<FDS || x>=48 || !s->sockets[x-FDS].live) ERR(9);
    Endpoint *e=s->sockets+x-FDS;
    if (op==OP_setsockopt) {
        NEED(5);
        if (y!=1 || z>=16 || a[4]!=4) ERR(92);
        return load_bytes(b,a[3],&s->options[x-FDS][z],4);
    }
    if (e->peer<0) ERR(op==OP_accept?11:107);
    U peer=e->peer+FDS;
    if (op==OP_getpeername || (op==OP_accept && y)) {
        if (!local_net(b,OP_getsockname,(U[]){peer,y,z},3,r)) return false;
        if (op==OP_getpeername || *r) return true;
    }
    if (op==OP_accept) {
        if (!e->listening) ERR(22);
        for (int i=0;i<16;i++) if (!s->sockets[i].live) {
            s->sockets[i]=*e;s->sockets[i].listening=false;
            s->sockets[e->peer].peer=i;e->peer=-1;e->used=0;RET(FDS+i);
        }
        ERR(24);
    }
    if (op==OP_sendto) return local_net(b,OP_send,a,argc,r);
    if (op==OP_recvfrom) {
        NEED(6);
        if (a[4] && !local_net(b,OP_getsockname,(U[]){peer,a[4],a[5]},3,r)) return false;
        return local_net(b,OP_recv,a,argc,r);
    }
    return false;
}
