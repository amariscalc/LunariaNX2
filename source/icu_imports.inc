/* ICU support. UTC clock and private, non-executable guest mappings. */
static bool icu_dispatch(PARAMS)
{
    START;
    if (op>=OP_modf) {
        double l,h,val=0,integer;
        memcpy(&l,s->math_arg,8);memcpy(&h,s->math_arg+1,8);
        switch(op) {
        case OP_modf:val=modf(l,&integer);if (!store_bytes(b,x,&integer,8)) return false;break;
        case OP_log:val=log(l);break;
        case OP_sincos:
            val=sin(l);integer=cos(l);
            return store_bytes(b,x,&val,8) && store_bytes(b,y,&integer,8);
        case OP_tan:val=tan(l);break;
        case OP_atan2:val=atan2(l,h);break;
        case OP_asin:val=asin(l);break;
        case OP_sin:val=sin(l);break;
        case OP_atan:val=atan(l);break;
        case OP_acos:val=acos(l);break;
        case OP_cos:val=cos(l);break;
        default:return false;
        }
        memcpy(s->fp,&val,8);s->fp[1]=0;RET(s->fp[0]);
    }
    switch(op) {
    case OP_atol:case OP_atoi:
        if (!parse_integer(b,TO_L,x,0,10,r)) return false;
        if (op==OP_atoi) *r=(uint32_t)*r;
        return true;
    case OP_tzset: {
        U zone=put_static(s,7240,"UTC");
        memset(s->data+7216,0,8);
        memcpy(s->data+7200,&zone,8);memcpy(s->data+7208,&zone,8);RET(0);
    }
    case OP_localtime_r: {
        int64_t v;
        if (!load_bytes(b,x,&v,8)) return false;
        time_t t=(time_t)v;
        struct tm dt;
        if (!gmtime_r(&t,&dt)) return fault(b,r,75,0);
        int32_t vals[14]={dt.tm_sec,dt.tm_min,dt.tm_hour,dt.tm_mday,dt.tm_mon,dt.tm_year,
                          dt.tm_wday,dt.tm_yday,0};
        U zone=BIONIC_STDIO+7240;
        memcpy(vals+12,&zone,8);*r=y;
        return store_bytes(b,y,vals,56);
    }
    case OP_gettimeofday: {
        struct timespec now;if (clock_gettime(CLOCK_REALTIME,&now)) ERR(5);
        if (y && !store_bytes(b,y,(U[]){0},8)) return false;
        return store_bytes(b,x,(int64_t[]){now.tv_sec,now.tv_nsec/1000},16);
    }
    case OP_rewind:return files(b,OP_fseek,(U[]){x,0,0},3,r);
    case OP_ftell:return files(b,OP_ftello,a,argc,r);
    case OP_sprintf: {
        U params[16]={x,2048};
        if (argc>15) return false;
        memcpy(params+2,a+1,(argc-1)*8);return formats(b,OP_snprintf,params,argc+1,r);
    }
    case OP_strncat: {
        U size;
        if (!bionic_dispatch(b,bionic_lookup("libc.so","LIBC","strlen"),a,&size)) return false;
        U k=0;
        for (;k<z;k++) {
            uint32_t v;
            if (k>=STRING_LIMIT || !unit(b,y,k,1,&v)) return false;
            if (!v) break;
        }
        Byte *dst=span(b,x+size,k+1,true);
        void *src=span(b,y,k,false);
        if (!dst || (k && !src)) return false;
        if (k) memmove(dst,src,k);
        dst[k]=0;RET(x);
    }
    case OP_strrchr:case OP_strstr: {
        U code=bionic_lookup("libc.so","LIBC","strlen"),len;
        if (!bionic_dispatch(b,code,a,&len)) return false;
        char *str=span(b,x,len+1,false),*out;
        if (!str) return false;
        if (op==OP_strrchr) out=strrchr(str,(Byte)y);
        else {
            if (!bionic_dispatch(b,code,(U[]){y,0,0},&len)) return false;
            char *needle=span(b,y,len+1,false);
            if (!needle) return false;
            out=strstr(str,needle);
        }
        RET(out?x+(out-str):0);
    }
    case OP_mmap: {
        NEED(6);
        if (!y || (z&4) || (a[3]&16)) ERR(22);
        Node *node=NULL;
        if (!(a[3]&32)) {
            if (a[4]>=FDS || !(node=s->fd[a[4]].node)) ERR(9);
            if (a[5]>node->len) ERR(22);
        }
        if (!bionic_resize(b->heap,0,y,r) || !*r) ERR(12);
        if (node && node->len>a[5]) {
            U n=node->len-a[5];
            return store_bytes(b,*r,node->data+a[5],n<y?n:y);
        }
        return true;
    }
    case OP_munmap:
        if (!y || !bionic_release(b->heap,x)) ERR(22);
        RET(0);
    case OP_qsort: {
        NEED(4);
        if (!z || y>512 || z>512 || !span(b,x,y*z,true)) return false;
        for (U i=1;i<y;i++) for (U j=i;j;j--) {
            U cmp,p=x+(j-1)*z;
            if (!callback(s,a[3],p,p+z,0,2,&cmp)) return false;
            if ((int32_t)cmp<=0) break;
            Byte *buf=span(b,p,2*z,true);
            if (!buf) return false;
            for (U k=0;k<z;k++) {Byte tmp=buf[k];buf[k]=buf[k+z];buf[k+z]=tmp;}
        }
        RET(0);
    }
    default:return false;
    }
}
