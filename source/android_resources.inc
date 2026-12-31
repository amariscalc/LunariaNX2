/* Read the default configuration of simple string entries in the pinned base APK.
 * No host paths or generated application strings. */
typedef const uint8_t *ResPtr;
static unsigned res16(ResPtr p) {return p[0]|((unsigned)p[1]<<8);}
static unsigned res32(ResPtr p) {return res16(p)|(res16(p+2)<<16);}
static bool res_chunk(ResPtr p,size_t left,unsigned min)
{
    return left>=min && res16(p+2)>=min && res32(p+4)>=res16(p+2) && res32(p+4)<=left;
}
static const char *res_utf8(ResPtr pool,unsigned index)
{
    if (!pool || !(res32(pool+16)&256) || index>=res32(pool+8)) return NULL;
    unsigned n=res32(pool+4),start=res32(pool+20),h=res16(pool+2);
    if (start>n || start<h || index>=(start-h)/4) return NULL;
    unsigned off=res32(pool+h+index*4);
    if (off>=n-start) return NULL;
    unsigned pos=start+off,len=0;
    for (unsigned i=0;i<2;i++) {
        if (pos>=n) return NULL;
        len=pool[pos++];
        if (len&128) {
            if (pos>=n) return NULL;
            len=((len&127)<<8)|pool[pos++];
        }
    }
    if (len>=n-pos || pool[pos+len] || memchr(pool+pos,0,len)) return NULL;
    return (const char*)pool+pos;
}
static bool res_lookup(AppFile *file,unsigned *id,const char *name,const char **value)
{
    if (!file || !res_chunk(file->data,file->length,12) || res16(file->data)!=2) return false;
    ResPtr root=file->data;
    unsigned n=res32(root+4),off=res16(root+2);
    ResPtr pool=root+off;
    if (!res_chunk(pool,n-off,28) || res16(pool)!=1) return false;
    off+=res32(pool+4);
    ResPtr pkg=root+off;
    if (!res_chunk(pkg,n-off,284) || res16(pkg)!=512) return false;
    unsigned code=res32(pkg+8),size=res32(pkg+4),k=res32(pkg+276);
    if (code>255 || (!name && (*id>>24)!=code) || k>=size ||
        !res_chunk(pkg+k,size-k,28) || res16(pkg+k)!=1) return false;
    for (unsigned j=res16(pkg+2);j<size;) {
        ResPtr type=pkg+j;
        if (!res_chunk(type,size-j,8)) return false;
        unsigned bytes=res32(type+4),h=res16(type+2);
        j+=bytes;
        if (res16(type)!=513 || h<24 || type[9] || (!name && type[8]!=((*id>>16)&255))) continue;
        unsigned config=res32(type+20);
        if (config<4 || config>h-20) return false;
        bool def=true;
        for (unsigned a=24;a<20+config;a++) if (type[a]) {def=false;break;}
        if (!def) continue;
        unsigned count=res32(type+12),base=res32(type+16);
        if (base>bytes || base<h || count>(base-h)/4 || count>65536) return false;
        for (unsigned i=name?0:(*id&65535);i<count;i++) {
            if (!name && i!=(*id&65535)) break;
            unsigned delta=res32(type+h+4*i);
            if (delta==UINT32_MAX) continue;
            if (delta>bytes-base || bytes-base-delta<8) return false;
            ResPtr entry=type+base+delta;
            if (res16(entry+2)&1) continue;
            bool compact=(res16(entry+2)&8)!=0;
            if (!compact && (res16(entry)!=8 || bytes-base-delta<16)) return false;
            unsigned kind=compact?entry[3]:entry[11];
            if (kind!=3) continue;
            if (name) {
                /* Type names in these APKs are UTF-16LE. */
                unsigned t=res32(pkg+268);
                if (t>=size || !res_chunk(pkg+t,size-t,28) || res16(pkg+t)!=1) return false;
                ResPtr types=pkg+t;
                unsigned start=res32(types+20),max=res32(types+4),header=res16(types+2);
                if (!type[8] || type[8]>res32(types+8) || start>max || start<header ||
                    (start-header)/4<type[8] || res32(types+16)&256) return false;
                unsigned pos=res32(types+header+4*(type[8]-1));
                if (pos>max-start || max-start-pos<16 ||
                    memcmp(types+start+pos,u"\x0006string",16)) break;
                const char *key=res_utf8(pkg+k,compact?res16(entry):res32(entry+4));
                if (!key || strcmp(key,name)) continue;
            }
            *value=res_utf8(pool,res32(entry+(compact?4:12)));
            *id=(code<<24)|((unsigned)type[8]<<16)|i;
            return *value!=NULL;
        }
    }
    return false;
}
static bool resource_api(struct startup_trace *t,struct dvm *vm,const char *method,const char *sig,
        dvm_ref self,const union dvm_value *args,union dvm_value *out)
{
    bool context=self==t->application || self==t->base;
    if (!self || !t->provider_mode || (!context && self!=t->res)) return false;
    if (context && !strcmp(method,"getResources") && !strcmp(sig,"()Landroid/content/res/Resources;")) {
        if (!t->res) {
            t->res=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/res/Resources"));
            if (t->res) dvm_pin(vm,t->res);
        }
        out->l=t->res;return out->l!=0;
    }
    bool by_name=self==t->res && !strcmp(method,"getIdentifier") &&
        !strcmp(sig,"(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I");
    bool package=self==t->res && !strcmp(method,"getResourcePackageName") && !strcmp(sig,"(I)Ljava/lang/String;");
    if (!by_name && !package && (strcmp(method,"getString") || strcmp(sig,"(I)Ljava/lang/String;"))) return false;
    const char *name=NULL,*value=NULL;
    if (by_name) {
        name=dvm_string_utf8(vm,args[0].l);
        const char *kind=dvm_string_utf8(vm,args[1].l),*pkg=dvm_string_utf8(vm,args[2].l);
        if (!name || !kind || strcmp(kind,"string") || !pkg || strcmp(pkg,t->package)) return false;
    }
    if (!t->arsc) t->arsc=app_open(ROOT "apple/resources.arsc");
    if (!t->arsc) return false;
    unsigned id=by_name?0:(unsigned)args[0].i;
    bool found=res_lookup(t->arsc,&id,name,&value);
    if (by_name) {out->i=found?(int32_t)id:0;return true;}
    if (!found) return false;
    out->l=dvm_new_string(vm,package?t->package:value);
    return out->l!=0;
}
