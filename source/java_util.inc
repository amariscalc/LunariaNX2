#include "java_references.inc"
#include "java_lists.inc"
#include "java_atomic.inc"
/* Single guest thread. Keys and values are VM handles owned by this VM. */
typedef struct { dvm_ref key,value; } MapItem;
typedef struct { unsigned count,cap;struct dvm_class *enum_key;MapItem items[]; } MiniMap;
#include "java_views.inc"
static bool collection_call(struct dvm *vm,dvm_ref self,const char *name,const char *sig,union dvm_value *out)
{
    struct dvm_object *o=dvm__obj(vm,self);
    if (!o || !o->cls) return false;
    struct dvm_method *m=dvm_find_method(vm,o->cls,name,sig);
    if (m && m->has_code) return dvm_call(vm,m,self,NULL,0,out) && !dvm_exception(vm);
    return java_view(vm,o,name,out) || java_lists(vm,o->cls->name,name,sig,self,NULL,0,out);
}
static bool canonical_name(struct dvm *vm,struct dvm_class *c,char *name,size_t size,unsigned depth)
{
    if (!c || depth>255) return false;
    const char *inner=NULL;
    if (c->is_array) {
        if (!canonical_name(vm,dvm__class_by_desc(vm,c->desc+1),name,size,depth+1)) return false;
        if (!*name) return true;
        if (strlen(name)+3>size) return false;
        strcat(name,"[]");return true;
    }
    if (c->dex && dex_class_inner_name(c->dex,c->class_def_idx,&inner)) {
        if (!inner || dex_class_enclosing_method(c->dex,c->class_def_idx,NULL)) {*name=0;return true;}
        const char *desc=dex_class_enclosing_type(c->dex,c->class_def_idx);
        if (!desc || !canonical_name(vm,dvm__class_by_desc(vm,desc),name,size,depth+1)) return false;
        if (!*name) return true;
        if (strlen(name)+strlen(inner)+2>size) return false;
        strcat(name,".");strcat(name,inner);return true;
    }
    if (strlen(c->name)>=size) return false;
    strcpy(name,c->name);
    for (char *p=name;*p;p++) if (*p=='/') *p='.';
    return true;
}
static bool java_util(struct dvm *vm,const char *cls,const char *method,const char *sig,
                      dvm_ref self,const union dvm_value *args,int nargs,union dvm_value *out)
{
    if (self && nargs==1 && !strcmp(sig,"(Ljava/util/Collection;)V") && !strcmp(method,"<init>") && list_type(cls)) {
        if (!list_init(vm,self,0,0,false,false)) return false;
        method="addAll";
    }
    if (self && nargs==1 && !strcmp(method,"addAll") && guest_list(vm,self)) {
        GuestList *dest=guest_list(vm,self);
        union dvm_value it={0},more={0},item={0},changed={0};
        if (!collection_call(vm,args[0].l,"iterator","()Ljava/util/Iterator;",&it)) return false;
        out->i=0;
        for (unsigned i=0;i<=65536;i++) {
            if (!collection_call(vm,it.l,"hasNext","()Z",&more)) return false;
            if (!more.i) return true;
            if (!collection_call(vm,it.l,"next","()Ljava/lang/Object;",&item) ||
                !list_add(vm,dest,item.l,&changed) || dvm_exception(vm)) return false;
            out->i|=changed.i;
        }
        return false;
    }
    if (java_lists(vm,cls,method,sig,self,args,nargs,out)) return true;
    struct dvm_object *o=dvm__obj(vm,self);
    if (o && o->cls && !nargs && java_view(vm,o,method,out)) return true;
    if (!strcmp(cls,"java/util/concurrent/atomic/AtomicReferenceFieldUpdater") ||
        !strcmp(cls,"java/util/concurrent/atomic/AtomicLongFieldUpdater") ||
        !strcmp(cls,"java/util/concurrent/atomic/AtomicIntegerFieldUpdater"))
        return java_updater(vm,cls,method,self,args,nargs,out);
    if (o && o->kind==DVM_OBJ_ARRAY && !strcmp(method,"clone") && !nargs) {
        size_t bytes=(size_t)o->length*dvm__elem_width(o->elem_kind);
        void *src=o->data;
        out->l=dvm_new_array(vm,o->elem_kind,o->cls->desc+1,o->length);
        if (out->l) memcpy(dvm__obj(vm,out->l)->data,src,bytes);
        return true;
    }
    if (o && o->cls && !strcmp(o->cls->name,"java/util/concurrent/atomic/AtomicReferenceArray")) {
        if (!strcmp(method,"<init>") && !strcmp(sig,"(I)V") && !o->data) {
            if ((unsigned)args[0].i>1048576) return false;
            o->data=calloc(1+(unsigned)args[0].i,sizeof(uint32_t));
            if (!o->data) return false;
            *(uint32_t*)o->data=args[0].i;return true;
        }
        uint32_t *p=o->data;
        if (!p) return false;
        if (!strcmp(method,"length")) {out->i=p[0];return true;}
        if (!nargs || (uint32_t)args[0].i>=p[0]) {
            dvm__throw(vm,"java/lang/IndexOutOfBoundsException","atomic array");return true;
        }
        p+=1+args[0].i;
        if (!strcmp(method,"get") && nargs==1) {out->l=*p;return true;}
        if ((!strcmp(method,"set") || !strcmp(method,"lazySet") || !strcmp(method,"getAndSet")) && nargs==2) {
            out->l=*p;*p=args[1].l;return true;
        }
        if ((!strcmp(method,"compareAndSet") || !strcmp(method,"weakCompareAndSet")) && nargs==3) {
            out->i=*p==args[1].l;
            if (out->i) *p=args[2].l;
            return true;
        }
    }
    if (o && o->cls && (!strcmp(o->cls->name,"java/util/concurrent/atomic/AtomicReference") ||
        !strcmp(o->cls->name,"java/util/concurrent/atomic/AtomicBoolean") ||
        !strcmp(o->cls->name,"java/util/concurrent/atomic/AtomicInteger"))) {
        if (!strcmp(method,"<init>") && nargs<=1 && !o->data) {
            if (!(o->data=calloc(1,sizeof(uint32_t)))) return false;
            if (nargs) *(uint32_t *)o->data=args[0].l;
            return true;
        }
        uint32_t *p=o->data;
        if (!p) return false;
        uint32_t old=*p;
        if (!strcmp(method,"get") && !nargs) {out->l=old;return true;}
        if ((!strcmp(method,"set") || !strcmp(method,"lazySet") || !strcmp(method,"getAndSet")) && nargs==1) {
            *p=args[0].l;out->l=old;return true;
        }
        if ((!strcmp(method,"compareAndSet") || !strcmp(method,"weakCompareAndSet")) && nargs==2) {
            out->i=old==args[0].l;
            if (out->i) *p=args[1].l;
            return true;
        }
        if (!strcmp(o->cls->name,"java/util/concurrent/atomic/AtomicInteger")) {
            if (!strcmp(method,"incrementAndGet") || !strcmp(method,"getAndIncrement")) *p=old+1;
            else if (!strcmp(method,"decrementAndGet") || !strcmp(method,"getAndDecrement")) *p=old-1;
            else if (nargs==1 && (!strcmp(method,"getAndAdd") || !strcmp(method,"addAndGet"))) *p=old+args[0].l;
            else return false;
            out->l=method[0]=='g'?old:*p;return true;
        }
    }
    if (self && reference_method(vm,cls,method,self,args,nargs,out)) return true;
    if (o && !strcmp(cls,"java/lang/Enum")) {
        typedef struct { dvm_ref name; int ordinal; } EnumData;
        EnumData *e=o->data;
        if (!strcmp(method,"<init>") && nargs==2 && !e && dvm_string_utf8(vm,args[0].l)) {
            e=malloc(sizeof *e);
            if (!e) return false;
            o->data=e;
            *e=(EnumData){args[0].l,args[1].i};return true;
        }
        if (!e) return false;
        if (!strcmp(method,"name") || !strcmp(method,"toString")) {out->l=e->name;return true;}
        if (!strcmp(method,"compareTo") && nargs==1) {
            struct dvm_object *v=dvm__obj(vm,args[0].l);
            if (!v || !v->data || v->cls!=o->cls) return false;
            EnumData *other=v->data;
            out->i=(int32_t)((uint32_t)e->ordinal-(uint32_t)other->ordinal);return true;
        }
        if (!strcmp(method,"ordinal")) {out->i=e->ordinal;return true;}
        if (!strcmp(method,"equals") && nargs==1) {out->i=self==args[0].l;return true;}
        if (!strcmp(method,"hashCode")) {out->i=self;return true;}
    }
    if (!strcmp(cls,"java/lang/ThreadLocal") && o) {
        if (!strcmp(method,"<init>")) {
            if (!o->data) o->data=calloc(128,sizeof(dvm_ref)*2);
            return o->data!=NULL;
        }
        dvm_ref *p=o->data;
        if (!p) return false;
        unsigned index=0;
        if (!dvm__logical_main_thread(vm)) {
            dvm_ref worker=dvm__current_thread(vm);
            index=1;
            while (index<128 && p[2*index] && p[2*index]!=worker) index++;
            if (index==128) return false;
        }
        p+=2*index;
        dvm_ref key=index?dvm__current_thread(vm):1;
        if (!strcmp(method,"get")) {
            if (!p[0]) {
                struct dvm_method *init=dvm_find_method(vm,o->cls,"initialValue","()Ljava/lang/Object;");
                union dvm_value val={0};
                if (init && !dvm_call(vm,init,self,NULL,0,&val)) return false;
                p[1]=val.l;p[0]=key;
            }
            out->l=p[1];return true;
        }
        if (!strcmp(method,"set") && nargs==1) { p[0]=key;p[1]=args[0].l;return true; }
        if (!strcmp(method,"remove")) {p[0]=p[1]=0;return true;}
    }
    union dvm_value immutable={0};
    if (!self && !strcmp(cls,"java/util/Collections") &&
        ((!strcmp(method,"singletonMap") && nargs==2) || (!strcmp(method,"emptyMap") && !nargs))) {
        immutable.l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/HashMap"));
        struct dvm_object *backing=dvm__obj(vm,immutable.l);
        if (!backing || !(backing->data=calloc(1,sizeof(MiniMap)+sizeof(MapItem)))) return false;
        MiniMap *map=backing->data;
        map->cap=1;
        if (nargs) {
            map->items[0]=(MapItem){args[0].l,args[1].l};
            map->count=1;
        }
        args=&immutable;nargs=1;method="unmodifiableMap";
    }
    if (!self && !strcmp(cls,"java/util/Collections") && !strcmp(method,"unmodifiableMap") && nargs==1) {
        if (!args[0].l) {dvm__throw(vm,"java/lang/NullPointerException","map");return true;}
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/Collections$UnmodifiableMap"));
        struct dvm_object *wrapper=dvm__obj(vm,out->l);
        if (!wrapper || !(wrapper->data=malloc(sizeof(dvm_ref)))) return false;
        *(dvm_ref *)wrapper->data=args[0].l;return true;
    }
    if (o && o->cls && !strcmp(o->cls->name,"java/util/Collections$UnmodifiableMap")) {
        if (!o->data) return false;
        if (!strcmp(method,"put") || !strcmp(method,"clear") || !strcmp(method,"remove") || !strcmp(method,"putAll")) {
            dvm__throw(vm,"java/lang/UnsupportedOperationException","unmodifiable map");return true;
        }
        self=*(dvm_ref*)o->data;o=dvm__obj(vm,self);
        if (!o || !o->cls) return false;
        struct dvm_method *delegate=dvm_find_method(vm,o->cls,method,sig);
        if (delegate && delegate->has_code) return dvm_call(vm,delegate,self,args,nargs,out);
        cls="java/util/Map";
    }
    bool properties=!strcmp(cls,"java/util/Properties");
    if (o && (properties || !strcmp(cls,"java/util/Hashtable") || !strcmp(cls,"java/util/EnumMap") || !strcmp(cls,"java/util/concurrent/ConcurrentHashMap") || !strcmp(cls,"java/util/concurrent/ConcurrentMap") || !strcmp(cls,"java/util/LinkedHashMap") || !strcmp(cls,"java/util/HashMap") || !strcmp(cls,"java/util/WeakHashMap") ||
              !strcmp(cls,"java/util/Map"))) {
        if (!strcmp(method,"<init>") && (!nargs || (!strcmp(sig,"(I)V") && args[0].i>=0)) && !o->data) {
            o->data=calloc(1,sizeof(MiniMap));return o->data!=NULL;
        }
        if (!strcmp(cls,"java/util/EnumMap") && !strcmp(method,"<init>") && !strcmp(sig,"(Ljava/lang/Class;)V") && !o->data) {
            struct dvm_object *key=dvm__obj(vm,args[0].l);
            if (!key || !key->klass || !(key->klass->access&0x4000)) return false;
            MiniMap *m=calloc(1,sizeof *m);
            if (!m) return false;
            o->data=m;m->enum_key=key->klass;return true;
        }
        MiniMap *map=o->data;
        if (!map || !o->cls || strncmp(o->cls->name,"java/util/",10)) return false;
        if (!strcmp(method,"size")) {out->i=map->count;return true;}
        if (!strcmp(method,"isEmpty")) {out->i=map->count==0;return true;}
        if (!nargs && (!strcmp(method,"entrySet") || !strcmp(method,"keySet") || !strcmp(method,"values"))) {
            unsigned kind=method[0]=='k'?1:method[0]=='v'?2:0;
            return map_view_new(vm,kind==2?"java/util/HashMap$Values":"java/util/HashMap$EntrySet",(MapView){self,0,0,kind},out);
        }
        if ((nargs==1 || nargs==2)) {
            dvm_ref key=args[0].l;
            const char *text=dvm_string_utf8(vm,key);
            unsigned i=0;
            for (;i<map->count;i++) {
                dvm_ref candidate=map->items[i].key;
                if (candidate==key) break;
                const char *other=dvm_string_utf8(vm,candidate);
                if (text && other && !strcmp(text,other)) break;
            }
            out->l=i<map->count?map->items[i].value:0;
            if (properties && !strcmp(method,"getProperty")) {
                if (!dvm_string_utf8(vm,out->l)) out->l=nargs==2?args[1].l:0;
                return true;
            }
            if (properties && !strcmp(method,"setProperty") && nargs==2) {
                if (!key || !args[1].l) {
                    dvm__throw(vm,"java/lang/NullPointerException","setProperty");return true;
                }
                method="put";
            }
            if (!strcmp(method,"get")) return true;
            if (!strcmp(method,"remove") && !strcmp(sig,"(Ljava/lang/Object;)Ljava/lang/Object;")) {
                if (i<map->count) {
                    map->count--;
                    memmove(map->items+i,map->items+i+1,(map->count-i)*sizeof(MapItem));
                }
                return true;
            }
            if (!strcmp(method,"containsKey")) {out->i=i<map->count;return true;}
            if ((!strcmp(method,"put") || !strcmp(method,"putIfAbsent")) && nargs==2) {
                if (map->enum_key && (!key || !dvm__class_assignable(vm,dvm_object_class(vm,key),map->enum_key))) {
                    dvm__throw(vm,key?"java/lang/ClassCastException":"java/lang/NullPointerException","EnumMap");return true;
                }
                if (out->l && !strcmp(method,"putIfAbsent")) return true;
                if (i==map->cap) {
                    unsigned cap=map->cap?2*map->cap:8;
                    if (cap>16384) return false;
                    MiniMap *grown=realloc(map,sizeof *map+cap*sizeof(MapItem));
                    if (!grown) return false;
                    o->data=map=grown;map->cap=cap;
                }
                if (i==map->count) map->count++;
                map->items[i]=(MapItem){key,args[1].l};return true;
            }
        }
    }
    if (o && !o->data && !strcmp(method,"<init>") &&
        ((!strcmp(cls,"java/lang/Integer") && !strcmp(sig,"(I)V")) ||
         (!strcmp(cls,"java/lang/Long") && !strcmp(sig,"(J)V")))) {
        size_t bytes=sig[1]=='I'?4:8;
        if (!(o->data=malloc(bytes))) return false;
        memcpy(o->data,&args[0],bytes);return true;
    }
    if (!strcmp(cls,"java/lang/Integer") && !strcmp(method,"valueOf") && !strcmp(sig,"(I)Ljava/lang/Integer;")) {
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
        o=dvm__obj(vm,out->l);
        if (!o || !(o->data=malloc(4))) return false;
        memcpy(o->data,&args[0].i,4);return true;
    }
    if (o && o->cls && !strcmp(o->cls->name,"java/lang/Integer") && !strcmp(method,"intValue") && o->data) {
        memcpy(&out->i,o->data,4);return true;
    }
    if (!strcmp(cls,"java/lang/Class") && o && o->klass) {
        if (!strcmp(method,"newInstance") && !nargs) {
            struct dvm_class *target=o->klass;
            if (target->access&(0x400|0x200) || target->is_array || target->is_primitive) {
                dvm__throw(vm,"java/lang/InstantiationException","%s",target->name);return true;
            }
            struct dvm_method *init=dvm_find_method(vm,target,"<init>","()V");
            if (!init) {dvm__throw(vm,"java/lang/InstantiationException","%s",target->name);return true;}
            if (!dvm_init_class(vm,target)) return false;
            dvm_ref instance=dvm_new_object(vm,target);
            union dvm_value discard={0};
            if (!instance || !dvm_call(vm,init,instance,NULL,0,&discard)) return false;
            out->l=instance;return true;
        }
        struct dvm_class *c=o->klass;
        if (!strcmp(method,"getEnclosingMethod") || !strcmp(method,"getEnclosingConstructor")) {
            if (dex_class_enclosing_method(c->dex,c->class_def_idx,NULL)) return false;
            out->l=0;return true;
        }
        if (!strcmp(method,"getDeclaringClass") || !strcmp(method,"getEnclosingClass")) {
            const char *desc=c->dex?dex_class_enclosing_type(c->dex,c->class_def_idx):NULL;
            if (!desc || (!strcmp(method,"getDeclaringClass") && !dex_class_is_member(c->dex,c->class_def_idx))) {
                out->l=0;return true;
            }
            struct dvm_class *outer=dvm__class_by_desc(vm,desc);
            if (!outer) return false;
            out->l=dvm_class_object(vm,outer);return out->l!=0;
        }
        if (!strcmp(method,"getModifiers")) {
            uint32_t flags=c->access;
            dex_class_inner_flags(c->dex,c->class_def_idx,&flags);
            out->i=flags&0xffff;return true;
        }
        if (!strcmp(method,"isInterface")) {out->i=(c->access&0x200)!=0;return true;}
        if (!strcmp(method,"isEnum")) {out->i=(c->access&0x4000)!=0;return true;}
        if (!strcmp(method,"isAnonymousClass") || !strcmp(method,"isLocalClass") ||
            !strcmp(method,"isMemberClass") || !strcmp(method,"getSimpleName")) {
            const char *name=NULL;
            bool inner=dex_class_inner_name(c->dex,c->class_def_idx,&name);
            bool local=inner && dex_class_enclosing_method(c->dex,c->class_def_idx,NULL);
            if (!strcmp(method,"isAnonymousClass")) {out->i=inner && !name;return true;}
            if (!strcmp(method,"isLocalClass")) {out->i=local && name;return true;}
            if (!strcmp(method,"isMemberClass")) {out->i=inner && name && !local;return true;}
            if (inner) {out->l=dvm_new_string(vm,name?name:"");return out->l!=0;}
            const char *leaf=strrchr(o->klass->name,'/');
            leaf=leaf?leaf+1:o->klass->name;

            out->l=dvm_new_string(vm,leaf);return out->l!=0;
        }
        if (!strcmp(method,"isArray")) {out->i=o->klass->is_array;return true;}
        if (!strcmp(method,"isPrimitive")) {out->i=o->klass->is_primitive;return true;}
        if (!strcmp(method,"asSubclass") && nargs==1) {
            struct dvm_object *base=dvm__obj(vm,args[0].l);
            if (!base || !base->klass) return false;
            if (!dvm__class_assignable(vm,o->klass,base->klass)) {
                dvm__throw(vm,"java/lang/ClassCastException","%s",o->klass->name);return true;
            }
            out->l=self;return true;
        }
        if (!strcmp(method,"getClassLoader")) {
            if (!vm->application_class_loader)
                vm->application_class_loader=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/ClassLoader"));
            out->l=vm->application_class_loader;return out->l!=0;
        }
        if (!strcmp(method,"getCanonicalName")) {
            char name[512];
            if (!canonical_name(vm,c,name,sizeof name,0)) return false;
            out->l=*name?dvm_new_string(vm,name):0;return true;
        }
        if (!strcmp(method,"getName")) {
            char name[512];snprintf(name,sizeof name,"%s",o->klass->name);
            for (char *p=name;*p;p++) if (*p=='/') *p='.';
            out->l=dvm_new_string(vm,name);return out->l!=0;
        }
    }
    if ((!strcmp(cls,"java/lang/Class") && !strcmp(method,"forName")) ||
        (!strcmp(cls,"java/lang/ClassLoader") && !strcmp(method,"loadClass"))) {
        const char *text=nargs?dvm_string_utf8(vm,args[0].l):NULL;
        if (!text || strlen(text)>508) return false;
        char name[512];strcpy(name,text);
        for (char *p=name;*p;p++) if (*p=='.') *p='/';
        struct dvm_class *target=dvm_find_class(vm,name);
        if (!target && !strncmp(name,"java/",5)) target=dvm_find_class_or_external(vm,name);
        if (!target) {dvm__throw(vm,"java/lang/ClassNotFoundException","%s",name);return true;}
        if (!strcmp(method,"forName") && (nargs==1 || (nargs==3 && args[1].i)) &&
            !dvm_init_class(vm,target)) return false;
        out->l=dvm_class_object(vm,target);return out->l!=0;
    }
    return false;
}
