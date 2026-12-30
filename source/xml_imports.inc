/* XML dependencies. Private guest library handles, no dlopen on the host. */
#include "xml_local.inc"
#ifdef LUNARIA_ZLIB
#include "xml_zlib.inc"
#endif
static bool xml_dispatch(PARAMS)
{
    START;
    if (op>=OP_crc32) {
#ifdef LUNARIA_ZLIB
        return codecs(b,op,a,argc,r);
#else
        return false;
#endif
    }
    if (op>=OP___FD_SET_chk) return local_net(b,op,a,argc,r);
    if (op>=OP_log10) {
        double left,right,val;
        memcpy(&left,s->math_arg,8);memcpy(&right,s->math_arg+1,8);
        val=op==OP_log10?log10(left):op==OP_pow?pow(left,right):fmod(left,right);
        memcpy(s->fp,&val,8);s->fp[1]=0;
        RET(s->fp[0]);
    }
    if (op>=OP_dlopen) {
        const char *libs[]={"libc.so","libdl.so","libm.so","libz.so"};
        char name[128];
        if (op==OP_dlerror) { *r=s->dlerr;s->dlerr=0;return true; }
        if (op==OP_dlopen) {
            if (!getstr(b,x,name,sizeof name)) return false;
            for (unsigned i=0;i<4;i++) if (!strcmp(name,libs[i])) {
#ifndef LUNARIA_ZLIB
                if (i==3) break;
#endif
                s->dlrefs[i]++;RET(0x10000+i);
            }
        } else if (x>=0x10000 && x<0x10004 && s->dlrefs[x-0x10000]) {
            unsigned k=x-0x10000;
            if (op==OP_dlclose) { --s->dlrefs[k];RET(0); }
            if (!getstr(b,y,name,sizeof name)) return false;
            U sym=bionic_lookup(libs[k],k==3?"-":"LIBC",name);
            if (sym) RET(sym);
        }
        s->dlerr=put_static(s,6300,"Unavailable guest library or symbol");
        RET(op==OP_dlclose?UINT32_MAX:0);
    }
    if (op==OP_exit) {s->stopped=true;return false;}
    if (op==OP_strchr) {
        for (size_t i=0;i<STRING_LIMIT;i++) {
            uint32_t v;if (!unit(b,x,i,1,&v)) return false;
            if (v==(Byte)y) RET(x+i);
            if (!v) RET(0);
        }
        return false;
    }
    if (op==OP_strcpy || op==OP_strncpy || op==OP_strcat) {
        U off=0,k=0;bool bounded=op==OP_strncpy;
        if (bounded && z>STRING_LIMIT) return false;
        if (op==OP_strcat && !bionic_dispatch(b,bionic_lookup("libc.so","LIBC","strlen"),a,&off)) return false;
        while (k<(bounded?z:STRING_LIMIT)) {
            uint32_t v;if (!unit(b,y,k,1,&v)) return false;
            k++;if (!v) break;
        }
        if (!bounded && k==STRING_LIMIT) return false;
        if (k) {
            void *src=span(b,y,k,false);
            Byte *dst=span(b,x+off,bounded?z:k,true);
            if (!src || !dst) return false;
            memmove(dst,src,k);
            if (bounded && z>k) memset(dst+k,0,z-k);
        }
        RET(x);
    }
    if (op==OP_time) {
        *r=(U)time(NULL);return !x || store_bytes(b,x,r,8);
    }
    if (op==OP_rand_r) {
        uint32_t seed;
        if (!load_bytes(b,x,&seed,4)) return false;
        seed=seed*1103515245u+12345u;
        *r=seed&INT32_MAX;return store_bytes(b,x,&seed,4);
    }
    if (op==OP_printf) {
        U input[16]={stream(1)};
        if (argc>15) return false;
        memcpy(input+1,a,argc*8);return formats(b,OP_fprintf,input,argc+1,r);
    }
    if (op==OP_ferror) {
        int fd=stream_fd(x);
        if (fd<0 || !s->fd[fd].node) return false;
        RET(s->ioerr[fd]);
    }
    if (x>=FDS || !s->fd[x].node) ERR(9);
    File *f=s->fd+x;
    if (op==OP_write) {
        void *buf=span(b,y,z,false);
        if (z && !buf) return false;
        if (!write_file(f,buf,z)) {s->ioerr[x]=true;ERR(9);}
        RET(z);
    }
    if (op==OP_dup || (op==OP_fcntl && y==0 && !z)) {
        int fd=alloc_fd(s,f->node,f->flags,f->directory);
        if (fd<0) ERR(24);
        s->fd[fd].pos=f->pos;RET(fd);
    }
    if (op==OP_fcntl) {
        if (y==3) RET(f->flags);
        if (y==4) {f->flags=(f->flags&3)|(z&(1024|2048));RET(0);}
        ERR(22);
    }
    return false;
}
void android_math_args(AndroidRuntime *s,U a,U b) { s->math_arg[0]=a;s->math_arg[1]=b; }
