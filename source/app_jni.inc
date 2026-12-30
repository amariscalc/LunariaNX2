#include "bionic_heap.h"
#include "java_api.inc"
/* Host-side JNI reference arena. Guest registers only contain opaque indices. */
enum { MAX_REFS=4096, MAX_FRAMES=64, MAX_MEMBERS=8192, MAX_NATIVES=2048 };
typedef struct {
    struct dvm *vm;
    FILE *log;
    unsigned level,nmethods,nnatives;
    struct {uint64_t ptr;dvm_ref ref;unsigned release;} copies[64];
    unsigned nfields; struct dvm_field *fields[MAX_MEMBERS];
    struct { dvm_ref ref; unsigned level; } refs[MAX_REFS];
    struct dvm_method *methods[MAX_MEMBERS];
    struct { struct dvm_method *method; uint64_t address; } natives[MAX_NATIVES];
} AppJNI;
static uint64_t app_ref(AppJNI *s,dvm_ref ref,unsigned level)
{
    if (!ref) return 0;
    for (unsigned i=1;i<MAX_REFS;i++) if (!s->refs[i].ref) {
        s->refs[i].ref=ref;dvm_pin(s->vm,ref);s->refs[i].level=level;return i;
    }
    return 0;
}
static void app_pop(AppJNI *s)
{
    if (!s->level) return;
    for (unsigned i=1;i<MAX_REFS;i++)
        if (s->refs[i].ref && s->refs[i].level==s->level) { dvm_unpin(s->vm,s->refs[i].ref);s->refs[i].ref=0; }
    --s->level;
}
static const char *app_text(const BionicBus *bus,uint64_t p)
{
    for (unsigned i=1;i<=2048;i++) {
        const char *t=bionic_address(bus,p,i,false);
        if (!t) return NULL;
        if (!t[i-1]) return t;
    }
    return NULL;
}
#include "java_unicode.inc"
#include "jni_strings.inc"
static bool app_jni(void *user,const BionicBus *bus,unsigned slot,uint64_t *x)
{
    AppJNI *s=user;
    dvm_ref ref=x[1]<MAX_REFS?s->refs[x[1]].ref:0;
    struct dvm_object *obj=ref?dvm__obj(s->vm,ref):NULL;
    struct dvm_class *cls=obj?obj->klass:NULL;
    if (slot>=34 && slot<=36 && x[2]==api_id("java/lang/String","getBytes","()[B",false)) {
        dvm_ref bytes=java_utf8_array(s->vm,ref);
        struct dvm_object *array=dvm__obj(s->vm,bytes);
        if (s->log && bus->runtime && array && array->length>0 && array->length<256 &&
            ((const char*)array->data)[0]=='/' && !memchr(array->data,0,array->length)) {
            char path[256];
            memcpy(path,array->data,array->length);path[array->length]=0;
            int mode=android_file_mode(bus->runtime,path,false);
            fprintf(s->log,"dex_jni_path=%s\n",mode==0040000?"directory":mode==0100000?"file":
                    mode==0?"missing":"other");
        }
        x[0]=app_ref(s,bytes,s->level);return x[0]!=0;
    }
    if ((slot>=163 && slot<=170) || slot==220 || slot==221)
        return jni_strings(s,bus,slot,x,ref,obj);
    switch(slot) {
    case 94: case 144: {
        const char *name=app_text(bus,x[2]),*sig=app_text(bus,x[3]);
        if (!cls || !name || !sig) return false;
        for (struct dvm_class *owner=cls;owner;owner=owner->super) {
            struct dvm_field *fields=slot==94?owner->ifields:owner->sfields;
            int n=slot==94?owner->nifields:owner->nsfields;
            for (int i=0;i<n;i++) if (fields[i].name && fields[i].type &&
                !strcmp(name,fields[i].name) && !strcmp(sig,fields[i].type)) {
                unsigned k=0;
                while (k<s->nfields && s->fields[k]!=fields+i) k++;
                if (k>=MAX_MEMBERS) return false;
                if (k==s->nfields) s->fields[s->nfields++]=fields+i;
                x[0]=0x20000+k;return true;
            }
        }
        if (s->log) fprintf(s->log,"jni_field_missing=%s.%.128s %.128s\n",cls->name,name,sig);
        return false;
    }
    case 116: case 36: {
        if (!ref || x[2]<0x10000 || x[2]-0x10000>=s->nmethods) return false;
        struct dvm_method *m=s->methods[x[2]-0x10000];
        if (!m || !!(m->access&8)!=(slot==116) || m->arg_count<0 || m->arg_count>32) return false;
        if (s->log) fprintf(s->log,"jni_call=%s.%s%s\n",m->cls->name,m->name,m->sig);
        union dvm_value args[32]={0},result={0};
        const char *sig=m->sig+1;
        for (int i=0;i<m->arg_count;i++) {
            uint64_t raw;
            void *src=bionic_address(bus,x[3]+i*8,8,false);
            if (!src || !*sig) return false;
            memcpy(&raw,src,8);
            if (*sig=='L' || *sig=='[') {
                unsigned id=(uint32_t)raw;
                if (id>=MAX_REFS || (id && !s->refs[id].ref)) return false;
                args[i].l=s->refs[id].ref;
                while (*sig=='[') sig++;
                if (*sig=='L') { sig=strchr(sig,';');if (!sig) return false; }
            } else memcpy(&args[i],&raw,8);
            sig++;
        }
        if (*sig!=')' || (sig[1]!='L' && sig[1]!='[')) return false;
        if (!dvm_call(s->vm,m,slot==116?0:ref,args,m->arg_count,&result)) return false;
        x[0]=app_ref(s,result.l,s->level);return !result.l || x[0];
    }
    case 19: // PushLocalFrame
        if ((int32_t)x[1]<0 || x[1]>=MAX_REFS || s->level>=MAX_FRAMES) return false;
        s->level++;x[0]=0;return true;
    case 20:
        if (s->level<=1 || (x[1] && !ref)) return false;
        app_pop(s);x[0]=app_ref(s,ref,s->level);return !ref || x[0];
    case 21: case 25:
        if (x[1] && !ref) return false;
        x[0]=app_ref(s,ref,slot==21?0:s->level);return !ref || x[0];
    case 22: case 23:
        if (!x[1]) return true;
        if (!ref || (slot==22)!=(s->refs[x[1]].level==0)) return false;
        dvm_unpin(s->vm,ref);s->refs[x[1]].ref=0;return true;
    case 24:
        if (x[2]>=MAX_REFS || (x[1] && !ref) || (x[2] && !s->refs[x[2]].ref)) return false;
        x[0]=ref==s->refs[x[2]].ref;return true;
    case 171:
        if (!obj || obj->kind!=DVM_OBJ_ARRAY) return false;
        x[0]=obj->length;return true;
    case 176:
        if ((uint32_t)x[1]>1048576) return false;
        x[0]=app_ref(s,dvm_new_array(s->vm,'B',"B",(uint32_t)x[1]),s->level);return x[0]!=0;
    case 200: case 208: {
        uint32_t pos=(uint32_t)x[2],len=(uint32_t)x[3];
        if (!obj || obj->kind!=DVM_OBJ_ARRAY || obj->elem_kind!='B' ||
            pos>obj->length || len>obj->length-pos) return false;
        if (!len) return true;
        void *buffer=bionic_address(bus,x[4],len,slot==200);
        if (!buffer) return false;
        uint8_t *bytes=(uint8_t*)obj->data+pos;
        if (slot==200) memcpy(buffer,bytes,len);
        else memcpy(bytes,buffer,len);
        return true;
    }
    case 184: {
        if (!obj || obj->kind!=DVM_OBJ_ARRAY || obj->elem_kind!='B') return false;
        unsigned i=0;while (i<64 && s->copies[i].ptr) ++i;
        if (i==64) return false;
        uint8_t *copy=x[2]?bionic_address(bus,x[2],1,true):NULL;
        if (x[2] && !copy) return false;
        uint64_t ptr;
        size_t len=obj->length?obj->length:1;
        if (!bionic_resize(bus->heap,0,len,&ptr) || !ptr) return false;
        void *bytes=bionic_heap_span(bus->heap,ptr,len);
        if (!bytes) {bionic_release(bus->heap,ptr);return false;}
        memcpy(bytes,obj->data,obj->length);
        if (copy) *copy=1;
        s->copies[i].ptr=ptr;s->copies[i].ref=ref;s->copies[i].release=192;x[0]=ptr;return true;
    }
    case 192:
        if (!obj || obj->kind!=DVM_OBJ_ARRAY || obj->elem_kind!='B' || (uint32_t)x[3]>2) return false;
        for (unsigned i=0;i<64;i++)
            if (s->copies[i].ptr==x[2] && s->copies[i].ref==ref && s->copies[i].release==192) {
                void *bytes=bionic_heap_span(bus->heap,x[2],obj->length);
                if (!bytes) return false;
                if ((uint32_t)x[3]!=2) memcpy(obj->data,bytes,obj->length);
                if ((uint32_t)x[3]==1) return true;
                if (!bionic_release(bus->heap,x[2])) return false;
                s->copies[i].ptr=0;s->copies[i].ref=0;return true;
            }
        return false;
    case 31:
        if (!ref) return false;
        x[0]=app_ref(s,dvm_class_object(s->vm,dvm_object_class(s->vm,ref)),s->level);
        return x[0]!=0;
    case 228:x[0]=dvm_exception(s->vm)!=0;return true;
    case 17:dvm_clear_exception(s->vm);return true;
    case 6: {
        const char *name=app_text(bus,x[1]);
        if (!name) return false;
        cls=dvm_find_class(s->vm,name);
        if (!cls && !strncmp(name,"java/",5)) cls=dvm_find_class_or_external(s->vm,name);
        if (!cls) {
            if (s->log) fprintf(s->log,"jni_class_missing=%.200s\n",name);
            return false;
        }
        x[0]=app_ref(s,dvm_class_object(s->vm,cls),s->level);
        return x[0]!=0;
    }
    case 33: case 113: {
        const char *name=app_text(bus,x[2]),*sig=app_text(bus,x[3]);
        if (!cls || !name || !sig) return false;
        struct dvm_method *m=dvm_find_method(s->vm,cls,name,sig);
        if (!m || !!(m->access&8)!=(slot==113)) {
            if (!m && (x[0]=api_id(cls->name,name,sig,slot==113))) return true;
            if (s->log) fprintf(s->log,"jni_method_missing=%s.%.128s%.128s\n",cls->name,name,sig);
            return false;
        }
        unsigned i=0;
        while (i<s->nmethods && s->methods[i]!=m) i++;
        if (i>=MAX_MEMBERS) return false;
        if (i==s->nmethods) s->methods[s->nmethods++]=m;
        x[0]=0x10000+i;return true;
    }
    default:return false;
    }
}
