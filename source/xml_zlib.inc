/* z_stream on Android LP64. The host state and allocator stay private. */
static bool codecs(PARAMS)
{
    START;
    if (op==OP_crc32) {
        if (z>MAXFILE) return false;
        void *data=y?span(b,y,z,false):NULL;
        if (y && !data) return false;
        RET(crc32((uLong)x,data,(uInt)z));
    }
    bool gz=op>=OP_gzopen,create=op==OP_gzopen || op==OP_gzdopen ||
        op==OP_deflateInit2_ || op==OP_inflateInit2_;
    Compression *ctx=NULL;
    for (unsigned i=0;i<12;i++)
        if (create?!s->codecs[i].key:(s->codecs[i].key==x && x && s->codecs[i].gzip==gz)) {
            ctx=s->codecs+i;break;
        }
    if (!ctx) RET(gz?0:Z_STREAM_ERROR);
    z_stream *zs=&ctx->z;
    if (create) {
        *ctx=(Compression){0};
        ctx->gzip=gz;ctx->key=x;
        int rc;
        if (gz) {
            char mode[12];
            if (!getstr(b,y,mode,sizeof mode) || (*mode!='r' && *mode!='w')) RET(0);
            U fd=x;
            ctx->compress=*mode=='w';
            if (op==OP_gzopen) {
                if (!files(b,OP_fopen,a,argc,&fd) || !fd) RET(0);
                fd=stream_fd(fd);
            }
            if (fd>=FDS || !s->fd[fd].node) RET(0);
            File *f=s->fd+fd;
            ctx->fd=fd;
            ctx->direct=!ctx->compress && (f->node->len<2 || f->node->data[0]!=31 || f->node->data[1]!=139);
            ctx->key=BIONIC_STDIO+19000+16*(ctx-s->codecs);
            rc=ctx->compress?deflateInit2(zs,-1,Z_DEFLATED,31,8,Z_DEFAULT_STRATEGY):inflateInit2(zs,31);
        } else {
            if (!x || !span(b,x,112,true)) return false;
            ctx->compress=op==OP_deflateInit2_;
            NEED(ctx->compress?8:4);
            if (a[ctx->compress?7:3]!=112) RET(Z_VERSION_ERROR);
            rc=ctx->compress?deflateInit2(zs,(int)y,(int)z,(int)a[3],(int)a[4],(int)a[5]):inflateInit2(zs,(int)y);
        }
        if (rc!=Z_OK) {ctx->key=0;if (gz) RET(0);RET(rc);}
        if (gz) RET(ctx->key);
        RET(Z_OK);
    }
    if (!gz) {
        if ((op==OP_deflate || op==OP_deflateEnd)!=ctx->compress) RET(Z_STREAM_ERROR);
        if (op==OP_deflateEnd || op==OP_inflateEnd) {
            int rc=ctx->compress?deflateEnd(zs):inflateEnd(zs);ctx->key=0;RET(rc);
        }
        Byte *state=span(b,x,112,true);
        if (!state) return false;
        U ip,optr;uint32_t ni,no;
        memcpy(&ip,state,8);memcpy(&optr,state+24,8);
        memcpy(&ni,state+8,4);memcpy(&no,state+32,4);
        if (ni>MAXFILE || no>MAXFILE) return false;
        zs->next_in=ni?span(b,ip,ni,false):NULL;
        zs->next_out=span(b,optr,no,true);
        if ((ni && !zs->next_in) || !zs->next_out) return false;
        zs->avail_in=ni;zs->avail_out=no;
        int rc=ctx->compress?deflate(zs,(int)y):inflate(zs,(int)y);
        ip+=ni-zs->avail_in;optr+=no-zs->avail_out;
        memcpy(state,&ip,8);memcpy(state+24,&optr,8);
        memcpy(state+8,&zs->avail_in,4);memcpy(state+32,&zs->avail_out,4);
        U total=zs->total_in;memcpy(state+16,&total,8);
        total=zs->total_out;memcpy(state+40,&total,8);
        total=zs->adler;memcpy(state+96,&total,8);
        zs->next_in=zs->next_out=NULL;
        RET(rc);
    }
    File *f=s->fd+ctx->fd;
    if (!f->node) RET(-1);
    if (op==OP_gzdirect) RET(ctx->direct);
    if (op==OP_gzwrite || (op==OP_gzclose && ctx->compress)) {
        if (!ctx->compress) RET(0);
        bool final=op==OP_gzclose;
        if (!final && z>MAXFILE) return false;
        zs->avail_in=final?0:z;zs->next_in=final?NULL:span(b,y,z,false);
        if (!final && !zs->next_in) return false;
        Byte tmp[2048];
        do {
            zs->avail_out=sizeof tmp;zs->next_out=tmp;
            int rc=deflate(zs,final?Z_FINISH:Z_NO_FLUSH);
            if ((rc!=Z_OK && rc!=Z_STREAM_END) || !write_file(f,tmp,sizeof tmp-zs->avail_out)) RET(-1);
            if (rc==Z_STREAM_END) break;
        } while (zs->avail_in || final);
        zs->next_in=zs->next_out=NULL;
        if (!final) RET(z);
    }
    if (op==OP_gzread) {
        if (ctx->ended || !z) RET(0);
        if (ctx->compress || z>MAXFILE || f->pos>f->node->len) RET(-1);
        if (ctx->direct) return files(b,OP_read,(U[]){ctx->fd,y,z},3,r);
        zs->next_out=span(b,y,z,true);
        if (!zs->next_out) return false;
        zs->next_in=f->node->data+f->pos;zs->avail_in=f->node->len-f->pos;zs->avail_out=z;
        int rc=inflate(zs,Z_NO_FLUSH);
        ctx->ended=rc==Z_STREAM_END;
        f->pos=f->node->len-zs->avail_in;
        zs->next_in=zs->next_out=NULL;
        if (!ctx->ended && rc!=Z_OK) RET(-1);
        RET(z-zs->avail_out);
    }
    if (op==OP_gzclose) {
        if (ctx->compress) deflateEnd(zs);else inflateEnd(zs);
        ctx->key=0;
        return files(b,OP_close,(U[]){ctx->fd,0,0},3,r);
    }
    return false;
}
