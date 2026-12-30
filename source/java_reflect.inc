/* Reference-only method reflection. Boot calls require a registered implementation. */
typedef struct { struct dvm_method *dex;bool handler_async; } MethodInfo;
static bool java_reflect(struct dvm *vm,const char *cls,const char *method,dvm_ref self,
                         const union dvm_value *args,int nargs,union dvm_value *out)
{
    struct dvm_object *o=dvm__obj(vm,self);
    if (!o) return false;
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
