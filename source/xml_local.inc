/* Isolated IPv4 loopback pairs for the compatibility tests. There is no
 * network adapter, DNS forwarding, listening host port or external traffic. */
static bool local_net(PARAMS)
{
    START;
    if (op==OP___get_h_errno) RET(BIONIC_STDIO+6440);
    if (op==OP___FD_SET_chk) {
        if (x>=1024 || x/8>=z) return false;
        Byte *v=span(b,y+x/8,1,true);if (!v) return false;
        *v|=1u<<(x&7);RET(0);
    }
    if (op==OP_inet_ntop) {
        NEED(4);
        Byte v[4];char ip[16];
        if (x!=2) return fault(b,r,97,0);
        if (!load_bytes(b,y,v,4)) return false;
        int n=snprintf(ip,sizeof ip,"%u.%u.%u.%u",v[0],v[1],v[2],v[3]);
        if (n<0 || (U)n>=a[3]) return fault(b,r,28,0);
        *r=z;return store_bytes(b,z,ip,n+1);
    }
    if (op==OP_freeaddrinfo) {
        if (x!=BIONIC_STDIO+6500 || !s->resolver_busy) return false;
        s->resolver_busy=false;RET(0);
    }
    if (op==OP_getaddrinfo || op==OP_gethostbyname) {
        char host[128];
        if (!getstr(b,x,host,sizeof host)) return false;
        if (strcmp(host,"localhost") && strcmp(host,"127.0.0.1")) {
            s->data[6440]=1;RET(op==OP_getaddrinfo?8:0);
        }
        Byte addr[16]={2,0,0,0,127,0,0,1};
        if (op==OP_getaddrinfo) {
            NEED(4);
            if (s->resolver_busy) RET(2);
            if (y) {
                char port[8],*end;
                if (!getstr(b,y,port,sizeof port)) return false;
                unsigned long num=strtoul(port,&end,10);
                if (*end || num>65535) RET(9);
                addr[2]=num>>8;addr[3]=num;
            }
            U p=BIONIC_STDIO+6500;
            uint32_t h[6]={0,2,1,6,16,0};
            memcpy(s->data+6500,h,24);
            /* Android struct addrinfo places canonname before addr. */
            U refs[3]={0,BIONIC_STDIO+6560,0};
            memcpy(s->data+6524,refs,24);memcpy(s->data+6560,addr,16);
            s->resolver_busy=store_bytes(b,a[3],&p,8);
            return s->resolver_busy;
        }
        U h[7]={put_static(s,6750,"localhost"),BIONIC_STDIO+6648,UINT64_C(4)<<32|2,
                BIONIC_STDIO+6632,BIONIC_STDIO+6660,0,0};
        memcpy(s->data+6600,h,sizeof h);memcpy(s->data+6660,addr+4,4);
        RET(BIONIC_STDIO+6600);
    }
    if (op==OP_socket) {
        if (x!=2 || (y&15)!=1) ERR(97);
        for (int i=0;i<16;i++) if (!s->sockets[i].live) {
            s->sockets[i]=(Endpoint){.live=true,.peer=-1,.addr={2,0,0,0,127,0,0,1}};
            RET(FDS+i);
        }
        ERR(24);
    }
    if (op==OP_select || op==OP_poll) {
        unsigned ready=0;
        if (op==OP_poll) {
            if (y>64) ERR(22);
            for (unsigned i=0;i<y;i++) {
                int32_t fd;uint16_t events,re=0;
                if (!load_bytes(b,x+8*i,&fd,4) || !load_bytes(b,x+8*i+4,&events,2)) return false;
                if (fd>=FDS && fd<FDS+16 && s->sockets[fd-FDS].live) {
                    Endpoint *v=s->sockets+fd-FDS;
                    re=events&((v->used?1:0)|(v->peer>=0?4:0));
                } else if (fd>=0) re=32;
                if (!store_bytes(b,x+8*i+6,&re,2)) return false;
                if (re) ++ready;
            }
        } else {
            NEED(4);
            if (x>FDS+16) ERR(22);
            for (unsigned k=1;k<=3;k++) if (a[k]) {
                U mask,answer=0;
                if (!load_bytes(b,a[k],&mask,8)) return false;
                for (unsigned i=FDS;i<x;i++) if ((mask>>i)&1) {
                    Endpoint *v=s->sockets+i-FDS;
                    if (!v->live) ERR(9);
                    if ((k==1 && v->used) || (k==2 && v->peer>=0)) {answer|=UINT64_C(1)<<i;++ready;}
                }
                if (!store_bytes(b,a[k],&answer,8)) return false;
            }
        }
        RET(ready);
    }
    if (x<FDS || x>=FDS+16 || !s->sockets[x-FDS].live) ERR(9);
    Endpoint *e=s->sockets+x-FDS;
    if (op==OP_bind || op==OP_connect) {
        Byte addr[16];
        if (z<16 || !load_bytes(b,y,addr,16)) return false;
        if (addr[0]!=2 || addr[4]!=127) ERR(101);
        if (op==OP_bind) { memcpy(e->addr,addr,16); RET(0); }
        for (int i=0;i<16;i++) {
            Endpoint *peer=s->sockets+i;
            if (peer!=e && peer->live && peer->listening && !memcmp(peer->addr,addr,8)) {
                if (peer->peer>=0 || e->peer>=0) ERR(106);
                peer->peer=x-FDS;e->peer=i;RET(0);
            }
        }
        ERR(111);
    }
    if (op==OP_listen) {e->listening=true;RET(0);}
    if (op==OP_getsockname || op==OP_getsockopt) {
        bool opt=op==OP_getsockopt;
        if (opt) NEED(5);
        U ptr=opt?a[3]:y,size=opt?a[4]:z;
        uint32_t len,value=z==3?1:0;
        if (opt && (y!=1 || (z!=3 && z!=4))) ERR(92);
        if (!load_bytes(b,size,&len,4)) return false;
        uint32_t want=opt?4:16;
        return store_bytes(b,ptr,opt?(void*)&value:(void*)e->addr,len<want?len:want) && store_bytes(b,size,&want,4);
    }
    if (op==OP_send) {
        if (e->peer<0) ERR(107);
        Endpoint *peer=s->sockets+e->peer;
        size_t k=sizeof peer->queue-peer->used;if (k>z) k=z;
        if (!k && z) ERR(11);
        if (!load_bytes(b,y,peer->queue+peer->used,k)) return false;
        peer->used+=k;RET(k);
    }
    if (op==OP_recv) {
        if (!e->used && e->peer>=0 && z) ERR(11);
        size_t k=e->used<z?e->used:z;
        if (!store_bytes(b,y,e->queue,k)) return false;
        memmove(e->queue,e->queue+k,e->used-k);e->used-=k;RET(k);
    }
    return false;
}
