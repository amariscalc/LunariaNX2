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
#include "jni_fields.inc"
#include "jni_arrays.inc"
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
    if ((slot>=175 && slot<=214) || slot==222 || slot==223)
        return jni_arrays(s,bus,slot,x,ref,obj);
    if ((slot>=95 && slot<=112) || (slot>=145 && slot<=162))
        return jni_field_access(s,slot,x,ref,obj);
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
    /* Call{,Nonvirtual,Static}{Object,Boolean,Byte,Char,Short,Int,Long,Void}MethodA */
    case 36: case 39: case 42: case 45: case 48: case 51: case 54: case 63:
    case 66: case 69: case 72: case 75: case 78: case 81: case 84: case 93:
    case 116:case 119:case 122:case 125:case 128:case 131:case 134:case 143: {
        bool direct=slot>=66 && slot<=93,stat=slot>=116;
        unsigned index=direct?3:2;
        uint64_t id=x[index];
        if (!obj || id<0x10000 || id-0x10000>=s->nmethods || dvm_exception(s->vm)) return false;
        struct dvm_method *m=s->methods[id-0x10000];
        if (!m || !!(m->access&8)!=stat || m->arg_count<0 || m->arg_count>32) return false;
        if (direct) {
            if (x[2]>=MAX_REFS) return false;
            struct dvm_object *owner=dvm__obj(s->vm,s->refs[x[2]].ref);
            if (!owner || !owner->klass || !dvm__class_assignable(s->vm,obj->cls,owner->klass) ||
                !dvm__class_assignable(s->vm,owner->klass,m->cls)) return false;
        } else if (stat) {
            if (!cls || !dvm__class_assignable(s->vm,cls,m->cls)) return false;
        } else {
            if (!obj || !dvm__class_assignable(s->vm,obj->cls,m->cls)) return false;
            struct dvm_method *target=dvm_find_method(s->vm,obj->cls,m->name,m->sig);
            if (target && !(target->access&8)) m=target;
        }
        if (s->log) fprintf(s->log,"jni_call=%s.%s%s\n",m->cls->name,m->name,m->sig);
        union dvm_value args[32]={0},result={0};
        const char *sig=m->sig+1;
        for (int i=0;i<m->arg_count;i++) {
            uint64_t raw;
            void *src=bionic_address(bus,x[index+1]+i*8,8,false);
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
        char kind="LZBCSIJFDV"[(slot-(stat?116:direct?66:36))/3];
        if (*sig!=')' || (sig[1]=='['?'L':sig[1])!=kind) return false;
        if (!dvm_call(s->vm,m,stat?0:ref,args,m->arg_count,&result)) {
            x[0]=0;return dvm_exception(s->vm)!=0;
        }
        if (kind!='L') {
            x[0]=kind=='V'?0:kind=='J'?result.ju:result.u;
            return true;
        }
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
