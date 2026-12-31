typedef struct {struct dvm_field field;bool accessible;} FieldInfo;
/* Offsets are opaque slot tokens in the cooperative VM, never host addresses.
 * No guest callback or scheduler transfer may occur between comparison and write. */
static bool guest_atomic(struct dvm *vm,const char *method,const union dvm_value *args,
                         int nargs,union dvm_value *out)
{
    if (!strcmp(method,"objectFieldOffset") && nargs==1) {
        struct dvm_object *obj=dvm__obj(vm,args[0].l);
        if (!obj || !obj->cls || strcmp(obj->cls->name,"java/lang/reflect/Field") || !obj->data) return false;
        struct dvm_field *f=&((FieldInfo *)obj->data)->field;
        if (f->access&8) {
            dvm__throw(vm,"java/lang/IllegalArgumentException","static field");return true;
        }
        out->j=8*(1+(int64_t)f->slot);return true;
    }
    if (nargs<2 || nargs>4) return false;
    struct dvm_object *obj=dvm__obj(vm,args[0].l);
    int64_t offset=args[1].j;
    if (!obj || !obj->slots || !obj->cls || offset<8 || offset%8 || offset/8>obj->cls->islots) return false;
    int slot=(int)(offset/8-1);
    struct dvm_field *field=NULL;
    for (struct dvm_class *c=obj->cls;c && !field;c=c->super)
        for (int i=0;i<c->nifields;i++) if (c->ifields[i].slot==slot) {field=c->ifields+i;break;}
    if (!field) return false;
    union dvm_value *v=&obj->slots[slot];
    char kind=field->kind;
    const char *suffix=kind=='L'?"Object":kind=='I'?"Int":kind=='J'?"Long":NULL;
    if (!suffix) return false;
    char get[32],put[32],ordered[32],swap[32];
    snprintf(get,sizeof get,"get%sVolatile",suffix);
    snprintf(put,sizeof put,"put%sVolatile",suffix);
    snprintf(ordered,sizeof ordered,"putOrdered%s",suffix);
    snprintf(swap,sizeof swap,"compareAndSwap%s",suffix);
    if (nargs==2 && !strcmp(method,get)) {*out=*v;return true;}
    bool cas=nargs==4 && !strcmp(method,swap);
    if (!cas && !(nargs==3 && (!strcmp(method,ordered) || !strcmp(method,put)))) return false;
    union dvm_value next=args[nargs-1];
    if (kind=='L' && next.l && !dvm__obj(vm,next.l)) return false;
    if (cas) {
        out->i=kind=='L'?v->l==args[2].l:kind=='J'?v->j==args[2].j:v->i==args[2].i;
        if (!out->i) return true;
    }
    *v=next;return true;
}
static dvm_ref reflect_field(struct dvm *vm,const struct dvm_field *field)
{
    if (!field || !field->name || !field->type) return 0;
    dvm_ref ref=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/reflect/Field"));
    struct dvm_object *obj=dvm__obj(vm,ref);
    if (!obj || !(obj->data=calloc(1,sizeof(FieldInfo)))) return 0;
    ((FieldInfo *)obj->data)->field=*field;
    return ref;
}
/* Reference-only method reflection. Boot calls require a registered implementation. */
typedef struct { struct dvm_method *dex;bool handler_async; } MethodInfo;
static bool java_reflect(struct dvm *vm,const char *cls,const char *method,dvm_ref self,
                         const union dvm_value *args,int nargs,union dvm_value *out)
{
    struct dvm_object *o=dvm__obj(vm,self);
    if (!self && nargs==1 && !strcmp(cls,"java/lang/reflect/Modifier")) {
        static const char *const names[]={"isPublic","isPrivate","isProtected","isStatic","isFinal",
            "isSynchronized","isVolatile","isTransient","isNative","isInterface","isAbstract","isStrict"};
        for (unsigned i=0;i<sizeof names/sizeof names[0];i++)
            if (!strcmp(method,names[i])) {out->i=(args[0].i>>i)&1;return true;}
    }
    if (!o) return false;
    if (o->cls && !strcmp(o->cls->name,"sun/misc/Unsafe")) return guest_atomic(vm,method,args,nargs,out);
    if (o->klass && nargs==1 && !strcmp(method,"isAssignableFrom")) {
        struct dvm_object *from=dvm__obj(vm,args[0].l);
        if (!from || !from->klass) {
            dvm__throw(vm,"java/lang/NullPointerException","null class");return true;
        }
        out->i=dvm__class_assignable(vm,from->klass,o->klass);return true;
    }
    if (o->klass && nargs==1 && !strcmp(method,"getDeclaredField")) {
        struct dvm_class *target=o->klass;
        const char *name=dvm_string_utf8(vm,args[0].l);
        if (!name) {
            dvm__throw(vm,"java/lang/NullPointerException","null field name");return true;
        }
        struct dvm_field *found=NULL;
        for (int i=0;i<target->nifields;i++)
            if (target->ifields[i].name && !strcmp(name,target->ifields[i].name)) found=target->ifields+i;
        for (int i=0;i<target->nsfields;i++)
            if (target->sfields[i].name && !strcmp(name,target->sfields[i].name)) found=target->sfields+i;
        if (!found) {
            dvm__throw(vm,"java/lang/NoSuchFieldException","%s.%s",target->name,name);return true;
        }
        out->l=reflect_field(vm,found);
        return out->l!=0;
    }
    if (o->klass && !nargs && !strcmp(method,"getDeclaredFields")) {
        struct dvm_class *target=o->klass;
        int count=target->nifields+target->nsfields;
        out->l=dvm_new_array(vm,'L',"Ljava/lang/reflect/Field;",count);
        if (!out->l) return false;
        dvm_ref *refs=dvm_array_data(vm,out->l);
        for (int i=0;i<count;i++) {
            struct dvm_field *f=i<target->nifields?target->ifields+i:target->sfields+(i-target->nifields);
            if (!(refs[i]=reflect_field(vm,f))) return false;
        }
        return true;
    }
    if (o->cls && !strcmp(o->cls->name,"java/lang/reflect/Field") && o->data) {
        FieldInfo *info=o->data;
        struct dvm_field *f=&info->field;
        if (nargs==1 && !strcmp(method,"setAccessible")) {info->accessible=args[0].i!=0;return true;}
        if (!nargs && !strcmp(method,"isAccessible")) {out->i=info->accessible;return true;}
        if (!nargs && !strcmp(method,"getType")) {
            struct dvm_class *type=f->type[1]?dvm__class_by_desc(vm,f->type):dvm__define_primitive(vm,f->type);
            out->l=type?dvm_class_object(vm,type):0;return out->l!=0;
        }
        if (!nargs && !strcmp(method,"getName")) {out->l=dvm_new_string(vm,f->name);return out->l!=0;}
        if (!nargs && !strcmp(method,"getModifiers")) {out->i=f->access;return true;}
        if (!nargs && !strcmp(method,"getDeclaringClass")) {out->l=dvm_class_object(vm,f->cls);return out->l!=0;}
        if (nargs==1 && !strcmp(method,"get") && f->kind=='L' && ((f->access&1) || info->accessible)) {
            if (f->access&8) {
                if (!dvm_init_class(vm,f->cls)) return dvm_exception(vm)!=0;
                return dvm_get_static(vm,f->cls,f->name,f->type,out);
            }
            if (!args[0].l || !dvm__class_assignable(vm,dvm_object_class(vm,args[0].l),f->cls)) {
                dvm__throw(vm,args[0].l?"java/lang/IllegalArgumentException":"java/lang/NullPointerException",
                           "invalid field receiver");return true;
            }
            return (dvm__get_field_from)(vm,args[0].l,f->cls,f->name,f->type,out);
        }
    }
    if (o->klass && nargs==1 && !strcmp(method,"getAnnotation")) {
        struct dvm_object *arg=dvm__obj(vm,args[0].l);
        struct dvm_class *target=o->klass,*ann=arg?arg->klass:NULL;
        uint32_t offset=0;
        if (!ann) return false;
        if (!target->dex || !dex_class_annotation(target->dex,target->class_def_idx,ann->desc,&offset)) {
            out->l=0;return true;
        }
        out->l=dvm_new_object(vm,ann);
        struct dvm_object *obj=dvm__obj(vm,out->l);
        if (!obj) return false;
        obj->annotation_dex=target->dex;obj->annotation_off=offset;
        return true;
    }
    if (o->klass && nargs==1 && !strcmp(method,"getDeclaredConstructor")) {
        struct dvm_object *types=dvm__obj(vm,args[0].l);
        if (types && (types->kind!=DVM_OBJ_ARRAY || types->elem_kind!='L' || types->length)) return false;
        struct dvm_method *m=dvm_find_method(vm,o->klass,"<init>","()V");
        if (!m || m->cls!=o->klass) {
            dvm__throw(vm,"java/lang/NoSuchMethodException","<init>");return true;
        }
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/reflect/Constructor"));
        struct dvm_object *ctor=dvm__obj(vm,out->l);
        if (!ctor || !(ctor->data=calloc(1,sizeof(MethodInfo)))) return false;
        ((MethodInfo*)ctor->data)->dex=m;return true;
    }
    if (o->cls && !strcmp(o->cls->name,"java/lang/reflect/Constructor") && o->data &&
        nargs==1 && !strcmp(method,"newInstance")) {
        struct dvm_method *m=((MethodInfo*)o->data)->dex;
        struct dvm_object *values=dvm__obj(vm,args[0].l);
        if (values && (values->kind!=DVM_OBJ_ARRAY || values->elem_kind!='L' || values->length)) return false;
        if (!m || !m->has_code || !(m->access&1) || !(m->cls->access&1) ||
            (m->cls->access&0x600) || !dvm_init_class(vm,m->cls)) return false;
        dvm_ref ref=dvm_new_object(vm,m->cls);
        union dvm_value discard={0};
        if (!ref || !dvm_call(vm,m,ref,NULL,0,&discard)) return false;
        out->l=ref;return true;
    }
    if (o->klass && nargs==2 && !strcmp(method,"getDeclaredMethod")) {
        struct dvm_class *c=o->klass;
        const char *name=dvm_string_utf8(vm,args[0].l);
        struct dvm_object *types=dvm__obj(vm,args[1].l);
        if (!name || (types && (types->kind!=DVM_OBJ_ARRAY || types->elem_kind!='L' || types->length>16))) return false;
        char sig[1024]="(";
        for (unsigned i=0;types && i<types->length;i++) {
            struct dvm_object *t=dvm__obj(vm,((dvm_ref*)types->data)[i]);
            if (!t || !t->klass || strlen(sig)+strlen(t->klass->desc)+2>sizeof sig) return false;
            strcat(sig,t->klass->desc);
        }
        strcat(sig,")");
        MethodInfo info={0};
        if (!strcmp(c->name,"android/os/Handler") && !strcmp(name,"createAsync") &&
            !strcmp(sig,"(Landroid/os/Looper;)")) info.handler_async=true;
        for (int i=0;i<c->nmethods;i++)
            if (!strcmp(c->methods[i].name,name) && !strncmp(c->methods[i].sig,sig,strlen(sig))) {
                info.dex=c->methods+i;break;
            }
        if (!info.dex && !info.handler_async) {
            if (!c->dex) return false;
            dvm__throw(vm,"java/lang/NoSuchMethodException","%s",name);return true;
        }
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/reflect/Method"));
        struct dvm_object *obj=dvm__obj(vm,out->l);
        if (!obj || !(obj->data=malloc(sizeof info))) return false;
        *(MethodInfo*)obj->data=info;return true;
    }
    if (strcmp(cls,"java/lang/reflect/Method") || !o->cls || strcmp(o->cls->name,cls) || !o->data) return false;
    MethodInfo info=*(MethodInfo*)o->data;
    if (!strcmp(method,"invoke") && nargs==2) {
        struct dvm_object *arr=dvm__obj(vm,args[1].l);
        if (arr && (arr->kind!=DVM_OBJ_ARRAY || arr->elem_kind!='L' || arr->length>16)) return false;
        unsigned n=arr?arr->length:0;
        union dvm_value values[16]={0};
        for (unsigned i=0;i<n;i++) values[i].l=((dvm_ref*)arr->data)[i];
        if (info.handler_async && n==1) return android_looper(vm,"android/os/Handler","createAsync",
            "(Landroid/os/Looper;)Landroid/os/Handler;",0,values,1,out);
        struct dvm_method *m=info.dex;
        if (!m || !m->has_code || !(m->access&1) || m->arg_count!=(int)n || m->ret_kind!='L') return false;
        for (unsigned i=0;i<n;i++) if (m->shorty[i+1]!='L') return false;
        dvm_ref receiver=(m->access&8)?0:args[0].l;
        if (!(m->access&8) && (!receiver || !dvm__class_assignable(vm,dvm_object_class(vm,receiver),m->cls))) return false;
        return dvm_call(vm,m,receiver,values,n,out);
    }
    return false;
}
