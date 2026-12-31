/* Volatile, per-instance VFS. Paths and file numbers are never host resources. */
static unsigned kind(Node *n) { return n->mode&0170000; }
static Entry *entry(AndroidRuntime *s,const char *path)
{
    for (unsigned i=0;i<NODES;i++)
        if (s->entries[i].node && !strcmp(path,s->entries[i].path)) return s->entries+i;
    return NULL;
}
static void release_node(Node *n)
{
    if (!n->links && !n->opens) { free(n->data); *n=(Node){0}; }
}
static Node *add_entry(AndroidRuntime *s,const char *path,unsigned mode,Node *existing)
{
    if (!*path || strlen(path)>=PATHCAP || entry(s,path)) return NULL;
    Entry *e=NULL; Node *n=existing;
    for (unsigned i=0;i<NODES;i++) {
        if (!e && !s->entries[i].node) e=&s->entries[i];
        if (!n && !s->nodes[i].mode) n=&s->nodes[i];
    }
    if (!e || !n) return NULL;
    if (!existing) n->mode=mode;
    ++n->links;e->node=n;strcpy(e->path,path);
    return n;
}
static void detach_entry(Entry *e)
{
    Node *node=e->node;
    e->node=NULL;
    --node->links;
    release_node(node);
}
/* All checks precede replacement. Open readers retain the old inode. */
static int move_file(AndroidRuntime *s,Entry *src,const char *to)
{
    Entry *dst=entry(s,to);
    if (!src) return 2;
    if (kind(src->node)==DIRMODE) return 1;
    if (dst && dst->node==src->node) return 0;
    if (dst && kind(dst->node)==DIRMODE) return 21;
    if (dst) detach_entry(dst);
    strcpy(src->path,to);
    return 0;
}
static int remove_entry(AndroidRuntime *s,Entry *e)
{
    if (!e) return 2;
    if (!strcmp(e->path,"/") || !strcmp(s->cwd,e->path)) return 16;
    if (kind(e->node)==DIRMODE) {
        size_t len=strlen(e->path);
        for (unsigned i=0;i<NODES;i++) if (s->entries[i].node &&
            !strncmp(s->entries[i].path,e->path,len) && s->entries[i].path[len]=='/') return 39;
    }
    detach_entry(e);
    return 0;
}
static bool resize_node(Node *n,U len)
{
    if (len>MAXFILE) return false;
    Byte *data=realloc(n->data,len+1);
    if (!data) return false;
    if (len>n->len) memset(data+n->len,0,len-n->len);
    data[len]=0;n->len=len;n->data=data;
    return true;
}
static const char *node_path(AndroidRuntime *s,Node *n)
{
    for (unsigned i=0;i<NODES;i++) if (s->entries[i].node==n) return s->entries[i].path;
    return NULL;
}
static bool normalize(const char *base,const char *path,char out[PATHCAP])
{
    if (!*path) return false;
    strcpy(out,path[0]=='/'?"/":base);
    while (*path) {
        while (*path=='/') ++path;
        size_t k=strcspn(path,"/");
        if (!k) break;
        if (k==2 && !memcmp(path,"..",2)) {
            char *p=strrchr(out,'/');
            if (!p) return false;
            p[p==out]=0;
        } else if (k!=1 || *path!='.') {
            size_t len=strlen(out);
            if (len+1+k>=PATHCAP) return false;
            if (len>1) out[len++]='/';
            memcpy(out+len,path,k);out[len+k]=0;
            /* Android user 0 exposes both names for the private tree. */
            if (!strcmp(out,"/data/data")) strcpy(out,"/data/user/0");
        }
        path+=k;
    }
    return true;
}
static const char *child_name(const char *dir,const Entry *child)
{
    size_t n=strlen(dir);
    if (!child->node || strncmp(child->path,dir,n)) return NULL;
    const char *leaf=child->path+n;
    if (n>1 && *leaf++!='/') return NULL;
    return *leaf && !strchr(leaf,'/')?leaf:NULL;
}
static bool guest_path(const BionicBus *b,int fd,U addr,char out[PATHCAP])
{
    AndroidRuntime *s=b->runtime;
    char path[PATHCAP];
    if (!getstr(b,addr,path,sizeof path)) return false;
    const char *base=s->cwd;
    if (*path!='/' && fd!=-100) {
        if ((unsigned)fd>=FDS || !s->fd[fd].node || kind(s->fd[fd].node)!=DIRMODE) return false;
        base=node_path(s,s->fd[fd].node);
    }
    return base && normalize(base,path,out);
}
static bool parent_dir(AndroidRuntime *s,const char *path)
{
    char p[PATHCAP];strcpy(p,path);
    char *cut=strrchr(p,'/');
    if (!cut) return false;
    cut[cut==p]=0;
    Entry *e=entry(s,p);
    return e && kind(e->node)==DIRMODE;
}
static int resolve(AndroidRuntime *s,char path[PATHCAP])
{
    for (int i=0;i<16;i++) {
        Entry *e=entry(s,path);
        if (!e) return 2;
        if (kind(e->node)!=LINKMODE) return 0;
        char base[PATHCAP];strcpy(base,path);
        char *cut=strrchr(base,'/');cut[cut==base]=0;
        if (!normalize(base,(char *)e->node->data,path)) return 22;
    }
    return 40;
}
static U stream(unsigned fd) { return BIONIC_STDIO+FILE_STRIDE*fd; }
static int stream_fd(U p)
{
    U delta=p-BIONIC_STDIO;
    return delta%FILE_STRIDE || delta>=FILE_STRIDE*FDS ? -1 : (int)(delta/FILE_STRIDE);
}
static int alloc_fd(AndroidRuntime *s,Node *n,unsigned flags,bool directory)
{
    for (int i=0;i<FDS;i++) if (!s->fd[i].node) {
        s->ioerr[i]=false;
        s->fd[i]=(File){.node=n,.flags=flags,.directory=directory};
        ++n->opens;
        memcpy(s->data+FILE_STRIDE*i+20,&i,4);
        return i;
    }
    return -1;
}
AndroidRuntime *android_create(void)
{
    AndroidRuntime *s=calloc(1,sizeof *s);
    if (!s) return NULL;
    s->rand_state=1;
    U std_out=BIONIC_STDIO+FILE_STRIDE;memcpy(s->data+21120,&std_out,8);
    strcpy(s->cwd,"/");android_attach(s,1);
    U zone=put_static(s,7240,"UTC");memcpy(s->data+7200,&zone,8);memcpy(s->data+7208,&zone,8);
    add_entry(s,"/",DIRMODE|0755,NULL);
    add_entry(s,"/tmp",DIRMODE|0777,NULL);
    add_entry(s,"/dev",DIRMODE|0755,NULL);
    const char *stdnames[]={"/dev/stdin","/dev/stdout","/dev/stderr"};
    for (unsigned i=0;i<3;i++) alloc_fd(s,add_entry(s,stdnames[i],REGMODE|0600,NULL),i?1:0,false);
    return s;
}
void android_destroy(AndroidRuntime *s)
{
    if (!s) return;
#ifdef LUNARIA_ZLIB
    for (unsigned j=0;j<12;j++) if (s->codecs[j].key) {
        if (s->codecs[j].compress) deflateEnd(&s->codecs[j].z);
        else inflateEnd(&s->codecs[j].z);
    }
#endif
    for (unsigned i=0;i<NODES;i++) free(s->nodes[i].data);
    free(s);
}
static bool write_file(File *f,const void *src,size_t n)
{
    if (!f->node || !(f->flags&3) || kind(f->node)!=REGMODE || n>MAXFILE) return false;
    U pos=(f->flags&1024)?f->node->len:f->pos;
    if (pos+n>f->node->len && !resize_node(f->node,pos+n)) return false;
    if (n) memcpy(f->node->data+pos,src,n);
    f->pos=pos+n;
    return true;
}
static int read_byte(File *f)
{
    if ((f->flags&3)==1 || kind(f->node)!=REGMODE) return -1;
    if (f->npush) return f->pushed[--f->npush];
    if (f->pos>=f->node->len) return -1;
    return f->node->data[f->pos++];
}
static bool stat_guest(const BionicBus *b,Node *n,U dest)
{
    Byte d[128]={0};
    U ino=(U)(n-b->runtime->nodes)+1,blocks=(n->len+511)/512;
    uint32_t block=4096;
    memcpy(d+8,&ino,8);memcpy(d+16,&n->mode,4);memcpy(d+20,&n->links,4);
    U len=n->len;
    memcpy(d+48,&len,8);memcpy(d+56,&block,4);memcpy(d+64,&blocks,8);
    memcpy(d+72,n->times,32);
    return store_bytes(b,dest,d,sizeof d);
}
static bool files(PARAMS)
{
    START;
    char path[PATHCAP],other[PATHCAP];
    Entry *e=NULL;
    Node *n=NULL;
    bool at=op==OP_openat || op==OP_fchmodat || op==OP_unlinkat || op==OP_utimensat;
    switch(op) {
    case OP_getcwd: {
        size_t len=strlen(s->cwd)+1;
        if (!x) {
            if (!bionic_resize(b->heap,0,y?y:len,&x) || !x) RET(0);
            if (!y) y=len;
        }
        if (y<len) return fault(b,r,34,0);
        *r=x;return store_bytes(b,x,s->cwd,len);
    }
    case OP_open:case OP_openat:case OP_fopen:case OP_opendir:case OP_fchmodat:
    case OP_chdir:case OP_link:case OP_lstat:case OP_mkdir:case OP_pathconf:
    case OP_readlink:case OP_realpath:case OP_remove:case OP_rename:case OP_stat:
    case OP_statvfs:case OP_symlink:case OP_truncate:case OP_unlinkat:case OP_utimensat: {
        bool ptr=op==OP_fopen || op==OP_opendir || op==OP_realpath;
        if (!guest_path(b,at?(int)x:-100,at||op==OP_symlink?y:x,path))
            return fault(b,r,22,ptr?0:UINT64_MAX);
        if (op==OP_symlink || op==OP_mkdir) {
            if (entry(s,path)) ERR(17);
            if (!parent_dir(s,path)) ERR(2);
            if (op==OP_symlink && (!getstr(b,x,other,sizeof other)||!*other)) ERR(22);
            n=add_entry(s,path,op==OP_symlink?LINKMODE|0777:DIRMODE|(y&0777&~s->creation_mask),NULL);
            if (!n) ERR(28);
            if (op==OP_symlink) {
                if (!resize_node(n,strlen(other))) {
                    entry(s,path)->node=NULL;n->links=0;release_node(n);ERR(12);
                }
                strcpy((char *)n->data,other);
            }
            RET(0);
        }
        bool opening=op==OP_open || op==OP_openat || op==OP_fopen || op==OP_opendir;
        unsigned flags=at?z:y;
        if (op==OP_fopen) {
            char mode[12];
            if (!getstr(b,y,mode,sizeof mode) || !*mode || !strchr("rwa",mode[0])) return fault(b,r,22,0);
            flags=mode[0]=='r'?0:64|(mode[0]=='w'?512:1024);
            flags|=strchr(mode,'+')?2:mode[0]!='r';
            if (strchr(mode,'x')) flags|=128;
        }
        if (op==OP_opendir) flags=65536;
        if (opening && (flags&192)==192 && entry(s,path)) return fault(b,r,17,ptr?0:UINT64_MAX);
        if (op!=OP_readlink && op!=OP_lstat && op!=OP_unlinkat && op!=OP_link &&
            op!=OP_remove && op!=OP_rename) {
            int rc=resolve(s,path);
            if (rc && !(rc==2 && opening && (flags&64))) return fault(b,r,rc,ptr?0:UINT64_MAX);
        }
        e=entry(s,path);
        if (opening) {
            if (!e && (flags&64) && parent_dir(s,path)) {
                if (at) NEED(4);
                unsigned mode=op==OP_fopen?0666:(unsigned)(at?a[3]:z);
                if (!add_entry(s,path,REGMODE|(mode&0777&~s->creation_mask),NULL)) return fault(b,r,28,ptr?0:UINT64_MAX);
                e=entry(s,path);
            }
            if (!e) return fault(b,r,2,ptr?0:UINT64_MAX);
            n=e->node;
            if ((flags&65536) && kind(n)!=DIRMODE) return fault(b,r,20,ptr?0:UINT64_MAX);
            if ((flags&3) && kind(n)==DIRMODE) return fault(b,r,21,ptr?0:UINT64_MAX);
            if ((flags&512) && (flags&3) && !resize_node(n,0)) return fault(b,r,12,ptr?0:UINT64_MAX);
            int fd=alloc_fd(s,n,flags,op==OP_opendir);
            if (fd<0) return fault(b,r,24,ptr?0:UINT64_MAX);
            RET(ptr?stream(fd):(U)fd);
        }
        if (!e) ERR(2);
        n=e->node;
        if (op==OP_stat || op==OP_lstat) return stat_guest(b,n,y);
        if (op==OP_chdir) {
            if (kind(n)!=DIRMODE) ERR(20);
            strcpy(s->cwd,path);RET(0);
        }
        if (op==OP_fchmodat) { n->mode=kind(n)|(z&0777);RET(0); }
        if (op==OP_utimensat) {
            if (z) return load_bytes(b,z,n->times,32);
            struct timespec ts;if (clock_gettime(CLOCK_REALTIME,&ts)) ERR(5);
            n->times[0]=n->times[2]=ts.tv_sec;n->times[1]=n->times[3]=ts.tv_nsec;RET(0);
        }
        if (op==OP_truncate) {
            if (kind(n)!=REGMODE || !resize_node(n,y)) ERR(22);
            RET(0);
        }
        if (op==OP_link || op==OP_rename) {
            if (!guest_path(b,-100,y,other) || !parent_dir(s,other)) ERR(2);
            if (kind(n)==DIRMODE) ERR(1);
            if (op==OP_rename) {
                int rc=move_file(s,e,other);
                if (rc) ERR(rc);
            } else {
                if (entry(s,other)) ERR(17);
                if (!add_entry(s,other,0,n)) ERR(28);
            }
            RET(0);
        }
        if (op==OP_readlink) {
            if (kind(n)!=LINKMODE) ERR(22);
            *r=n->len<z?n->len:z;return store_bytes(b,y,n->data,*r);
        }
        if (op==OP_realpath) {
            if (!y && (!bionic_resize(b->heap,0,strlen(path)+1,&y)||!y)) RET(0);
            *r=y;return store_bytes(b,y,path,strlen(path)+1);
        }
        if (op==OP_statvfs) {
            U free_nodes=0;
            for (unsigned i=0;i<NODES;i++) if (!s->nodes[i].mode) ++free_nodes;
            U stats[14]={4096,4096,NODES*256,free_nodes*256,free_nodes*256,NODES,free_nodes,free_nodes,1,0,PATHCAP-1};
            return store_bytes(b,y,stats,sizeof stats);
        }
        if (op==OP_pathconf) {
            if (y==4) RET(PATHCAP);
            if (y==3) RET(PATHCAP-2);
            ERR(22);
        }
        if (kind(n)==DIRMODE && op==OP_unlinkat && !(z&512)) ERR(21);
        if (kind(n)!=DIRMODE && op==OP_unlinkat && (z&512)) ERR(20);
        int rc=remove_entry(s,e);
        if (rc) ERR(rc);
        RET(0);
    }
    default:break;
    }
    if (op==OP_close && x>=48 && x<64 && s->events[x-48].kind) {
        s->events[x-48]=(GuestEvent){0};
        for (int j=0;j<16;j++) s->events[j].watch[x-48][0]=0;
        RET(0);
    }
    if (op==OP_close && x>=FDS && x<FDS+16 && s->sockets[x-FDS].live) {
        Endpoint *e=s->sockets+x-FDS;
        if (e->peer>=0) s->sockets[e->peer].peer=-1;
        *e=(Endpoint){0};RET(0);
    }
    if (op==OP_fflush && !x) RET(0);
    bool raw=op==OP_flock || op==OP_close || op==OP_fstat || op==OP_fchmod || op==OP_ftruncate ||
             op==OP_fdopendir || op==OP_isatty || op==OP_ioctl || op==OP_read || op==OP_sendfile;
    U handle=x;
    if (op==OP_fread || op==OP_fwrite) { NEED(4);handle=a[3]; }
    if (op==OP_fputc || op==OP_fputwc || op==OP_ungetc || op==OP_ungetwc) handle=y;
    int fd=raw?(int)x:stream_fd(handle);
    if ((unsigned)fd>=FDS || !s->fd[fd].node)
        return fault(b,r,9,op==OP_isatty || op==OP_fdopendir || op==OP_readdir ||
                          op==OP_fread || op==OP_fwrite?0:UINT64_MAX);
    File *f=s->fd+fd;n=f->node;
    switch(op) {
    case OP_flock: {
        unsigned request=(unsigned)y&~4u;
        if (request==8) { f->lock=0;RET(0); }
        if (request!=1 && request!=2) ERR(22);
        if (request==f->lock) RET(0);
        f->lock=0;
        for (unsigned i=0;i<FDS;i++) {
            File *other=&s->fd[i];
            if (other->node==n && other->lock && (request==2 || other->lock==2)) {
                if (y&4) ERR(11);
                return park(&s->t[s->current]);
            }
        }
        f->lock=request;RET(0);
    }
    case OP_close:case OP_closedir:case OP_fclose:
        f->node=NULL;--n->opens;release_node(n);RET(0);
    case OP_fdopendir:
        if (kind(n)!=DIRMODE) return fault(b,r,20,0);
        f->directory=true;RET(stream(fd));
    case OP_readdir: {
        if (!f->directory) return fault(b,r,20,0);
        const char *dir=node_path(s,n);
        if (!dir) RET(0);
        while (f->pos<NODES) {
            Entry *child=s->entries+f->pos++;
            const char *leaf=child_name(dir,child);
            if (!leaf) continue;
            Byte d[280]={0};U ino=child->node-s->nodes+1;
            uint16_t reclen=sizeof d;
            memcpy(d,&ino,8);memcpy(d+8,&f->pos,4);memcpy(d+16,&reclen,2);
            d[18]=kind(child->node)>>12;strcpy((char *)d+19,leaf);
            *r=BIONIC_STDIO+8192+fd*288;return store_bytes(b,*r,d,sizeof d);
        }
        RET(0);
    }
    case OP_fstat:return stat_guest(b,n,y);
    case OP_fchmod:n->mode=kind(n)|(y&0777);RET(0);
    case OP_ftruncate:if (!(f->flags&3) || !resize_node(n,y)) ERR(22); RET(0);
    case OP_fflush:RET(0); /* unbuffered */
    case OP_fileno:RET(fd);
    case OP_ftello:RET(f->pos>=f->npush?f->pos-f->npush:0);
    case OP_fseek:case OP_fseeko: {
        U base=z==2?n->len:z==1?f->pos:0;
        if (z>2 || (int64_t)y<-(int64_t)base || base+y>MAXFILE) ERR(22);
        f->pos=base+y;f->npush=0;RET(0);
    }
    case OP_isatty:if (fd<3 && n==s->nodes+fd+3) RET(1);return fault(b,r,25,0);
    case OP_ioctl:
        if (y!=0x541b) ERR(25);
        return store_bytes(b,z,(uint32_t[]){f->npush+(f->pos<n->len?n->len-f->pos:0)},4);
    case OP_sendfile: {
        NEED(4);
        if (y>=FDS || !s->fd[y].node || n==s->fd[y].node) ERR(9);
        File *from=s->fd+y;
        U pos=from->pos;
        if (z && (!span(b,z,8,true)||!load_bytes(b,z,&pos,8))) return false;
        if (pos>=from->node->len) RET(0);
        U k=from->node->len-pos;
        if (k>a[3]) k=a[3];
        if (!write_file(f,from->node->data+pos,k)) ERR(5);
        pos+=k;
        if (z) store_bytes(b,z,&pos,8); else from->pos=pos;
        RET(k);
    }
    case OP_getc:RET((uint32_t)read_byte(f));
    case OP_getwc: {
        int first=read_byte(f);
        if (first<0) RET(UINT32_MAX);
        unsigned len=first<128?1:first<224?2:first<240?3:4;
        uint32_t c=first&(len==1?127:127>>len);
        for (unsigned i=1;i<len;i++) {
            int v=read_byte(f);
            if (v<128 || v>=192) return fault(b,r,84,UINT32_MAX);
            c=(c<<6)|(v&63);
        }
        Byte tmp[4];
        if (guest_encode_utf8(c,tmp)!=(int)len || tmp[0]!=first) return fault(b,r,84,UINT32_MAX);
        RET(c);
    }
    case OP_ungetc:case OP_ungetwc:case OP_fputc:case OP_fputwc: {
        Byte bytes[4]={(Byte)x};
        int k=(op==OP_fputwc || op==OP_ungetwc)?guest_encode_utf8(x,bytes):1;
        if (k<0) return fault(b,r,84,UINT32_MAX);
        if (op==OP_ungetc || op==OP_ungetwc) {
            if ((uint32_t)x==UINT32_MAX || f->npush+k>4) RET(UINT32_MAX);
            while (k) f->pushed[f->npush++]=bytes[--k];
        } else if (!write_file(f,bytes,k)) return fault(b,r,9,UINT32_MAX);
        RET(op==OP_fputwc || op==OP_ungetwc?(uint32_t)x:(Byte)x);
    }
    case OP_fwrite:case OP_fread:case OP_read: {
        U size=op==OP_read?1:y,ptr=op==OP_read?y:x;
        if (!size || !z) RET(0);
        if (z>MAXFILE/size) return fault(b,r,22,op==OP_read?UINT64_MAX:0);
        U count=size*z;
        Byte *buf=span(b,ptr,count,op!=OP_fwrite);
        if (!buf) return false;
        if (op==OP_fwrite) {
            if (!write_file(f,buf,count)) { s->ioerr[fd]=true;return fault(b,r,9,0); }
            RET(z);
        }
        if ((f->flags&3)==1) return fault(b,r,9,op==OP_read?UINT64_MAX:0);
        U i=0;
        while (i<count) { int v=read_byte(f);if (v<0) break;buf[i++]=(Byte)v; }
        RET(i/size);
    }
    default:return false;
    }
}

/* java.io.File and libc share the same per-instance tree. */
int android_file_mode(AndroidRuntime *s,const char *path,bool create)
{
    char full[PATHCAP];
    if (!s || !path || *path!='/' || !normalize("/",path,full)) return -1;
    Entry *e=entry(s,full);
    if (e) return (int)kind(e->node);
    if (!create) return 0;
    char *slash=strrchr(full,'/');
    if (!slash) return -1;
    if (slash!=full) {
        *slash=0;
        Entry *parent=entry(s,full);
        if (!parent || kind(parent->node)!=DIRMODE) return -1;
        *slash='/';
    }
    return add_entry(s,full,DIRMODE|0700,NULL)?DIRMODE:-1;
}
bool android_canonical_path(AndroidRuntime *s,const char *path,char *out,size_t bytes)
{
    char full[PATHCAP];
    if (!s || !path || *path!='/' || !out || !normalize("/",path,full) || strlen(full)>=bytes) return false;
    /* Do not claim to resolve symbolic links. */
    for (unsigned i=0;i<NODES;i++)
        if (s->entries[i].node && kind(s->entries[i].node)==LINKMODE) {
            const char *link=s->entries[i].path;
            size_t n=strlen(link);
            if (!strncmp(path,link,n) && (!path[n] || path[n]=='/')) return false;
            if (!strncmp(full,link,n) && (!full[n] || full[n]=='/')) return false;
        }
    strcpy(out,full);return true;
}

/* Streams hold the inode across rename/unlink, independently of native descriptors. */
struct AndroidStream { File file; };
AndroidStream *android_stream_open(AndroidRuntime *s,const char *path,bool output,bool append)
{
    char full[PATHCAP];
    if (!android_canonical_path(s,path,full,sizeof full) || !parent_dir(s,full)) return NULL;
    Entry *e=entry(s,full);
    if ((!e && !output) || (e && kind(e->node)!=REGMODE)) return NULL;
    AndroidStream *st=calloc(1,sizeof *st);
    if (!st) return NULL;
    Node *node=e?e->node:add_entry(s,full,REGMODE|(0666&~s->creation_mask),NULL);
    if (!node || (e && output && !append && node->len && !resize_node(node,0))) {
        free(st);return NULL;
    }
    node->opens++;
    st->file.node=node;
    st->file.flags=output?(append?1025:1):0;
    return st;
}
void android_stream_close(void *ptr)
{
    AndroidStream *st=ptr;
    if (!st) return;
    Node *node=st->file.node;
    --node->opens;release_node(node);free(st);
}
size_t android_stream_available(AndroidStream *st)
{
    File *f=&st->file;
    return f->pos<f->node->len?f->node->len-f->pos:0;
}
int android_stream_read(AndroidStream *st,void *dst,size_t count)
{
    if (!count) return 0;
    size_t left=android_stream_available(st);
    if (!left || st->file.flags) return -1;
    if (count>left) count=left;
    if (dst) memcpy(dst,st->file.node->data+st->file.pos,count);
    st->file.pos+=count;
    return (int)count;
}
bool android_stream_write(AndroidStream *st,const void *src,size_t count)
{
    return write_file(&st->file,src,count);
}

bool android_file_rename(AndroidRuntime *s,const char *src,const char *dst)
{
    char from[PATHCAP],to[PATHCAP];
    return android_canonical_path(s,src,from,sizeof from) &&
           android_canonical_path(s,dst,to,sizeof to) && parent_dir(s,to) &&
           !move_file(s,entry(s,from),to);
}
bool android_file_delete(AndroidRuntime *s,const char *path)
{
    char full[PATHCAP];
    return android_canonical_path(s,path,full,sizeof full) && !remove_entry(s,entry(s,full));
}
size_t android_file_length(AndroidRuntime *s,const char *path)
{
    char full[PATHCAP];
    if (!android_canonical_path(s,path,full,sizeof full)) return 0;
    Entry *e=entry(s,full);
    return e && kind(e->node)==REGMODE?e->node->len:0;
}
int android_file_create(AndroidRuntime *s,const char *path)
{
    char full[PATHCAP];
    if (!android_canonical_path(s,path,full,sizeof full) || !parent_dir(s,full)) return -1;
    if (entry(s,full)) return 0;
    return add_entry(s,full,REGMODE|(0666&~s->creation_mask),NULL)?1:-1;
}
/* One app profile per guest VM. Create its sandbox before class initialization
 * uses ApplicationInfo.dataDir, even without a Java getFilesDir call. */
bool android_app_dirs(AndroidRuntime *s,const char *pkg)
{
    if (!s || !pkg || !*pkg || strlen(pkg)>180 || strchr(pkg,'/') ||
        !strcmp(pkg,".") || !strcmp(pkg,"..")) return false;
    const char *roots[]={"/data","/data/user","/data/user/0"};
    for (unsigned i=0;i<3;i++) if (android_file_mode(s,roots[i],true)!=DIRMODE) return false;
    const char *dirs[]={"","/files","/cache","/code_cache","/no_backup"};
    for (unsigned i=0;i<sizeof dirs/sizeof dirs[0];i++) {
        char path[PATHCAP];
        snprintf(path,sizeof path,"/data/user/0/%.180s%s",pkg,dirs[i]);
        if (android_file_mode(s,path,true)!=DIRMODE) return false;
    }
    return true;
}

bool android_file_access(AndroidRuntime *s,const char *path,unsigned mode)
{
    char full[PATHCAP];
    if (mode>7 || !android_canonical_path(s,path,full,sizeof full)) return false;
    Entry *e=entry(s,full);
    return e && ((e->node->mode>>6)&mode)==mode;
}
/* List immediate children only. Native readdir uses the same predicate. */
int android_file_children(AndroidRuntime *s,const char *path,const char **items,unsigned capacity)
{
    char full[PATHCAP];
    if (!android_canonical_path(s,path,full,sizeof full)) return -1;
    Entry *e=entry(s,full);
    if (!e || kind(e->node)!=DIRMODE) return -1;
    unsigned count=0;
    for (unsigned i=0;i<NODES;i++) {
        const char *name=child_name(full,s->entries+i);
        if (!name) continue;
        if (items) {
            if (count>=capacity) return -1;
            items[count]=name;
        }
        ++count;
    }
    return (int)count;
}
