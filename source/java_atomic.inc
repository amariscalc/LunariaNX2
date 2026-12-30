/* One interpreter thread. No callback or scheduling point between read and write. */
typedef struct {struct dvm_field *field;struct dvm_class *value_type;} RefUpdater;
static bool java_updater(struct dvm *vm,const char *cls,const char *method,dvm_ref self,
        const union dvm_value *args,int nargs,union dvm_value *out)
{
    char kind=strstr(cls,"LongField")?'J':strstr(cls,"IntegerField")?'I':'L';
    if (!strcmp(method,"newUpdater") && nargs==(kind=='L'?3:2)) {
        struct dvm_object *owner=dvm__obj(vm,args[0].l), *type=kind=='L'?dvm__obj(vm,args[1].l):NULL;
        const char *name=dvm_string_utf8(vm,args[nargs-1].l);
        if (!owner || !owner->klass || (kind=='L' && (!type || !type->klass)) || !name) return false;
        struct dvm_class *target=owner->klass,*value=type?type->klass:NULL;
        for (int i=0;i<target->nifields;i++) {
            struct dvm_field *f=target->ifields+i;
            if (strcmp(f->name,name) || (value && strcmp(f->type,value->desc))) continue;
            if (!(f->access&0x40) || f->kind!=kind) return false;
            out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
            struct dvm_object *obj=dvm__obj(vm,out->l);
            if (!obj || !(obj->data=malloc(sizeof(RefUpdater)))) return false;
            *(RefUpdater *)obj->data=(RefUpdater){f,value};
            return true;
        }
        dvm__throw(vm,"java/lang/NoSuchFieldError","%s",name);
        return true;
    }
    struct dvm_object *obj=dvm__obj(vm,self);
    if (!obj || !obj->data || strcmp(obj->cls->name,cls) || nargs<1) return false;
    RefUpdater *u=obj->data;
    struct dvm_field *f=u->field;
    union dvm_value old={0};
    dvm_ref receiver=args[0].l;
    if (!receiver || !dvm__class_assignable(vm,dvm_object_class(vm,receiver),f->cls) ||
        !(dvm__get_field_from)(vm,receiver,f->cls,f->name,f->type,&old)) return false;
    if (nargs==1 && !strcmp(method,"get")) {*out=old;return true;}
    if (kind!='L') {
        uint64_t delta=0;
        bool arithmetic=true;
        if (nargs==1 && (!strcmp(method,"incrementAndGet") || !strcmp(method,"getAndIncrement"))) delta=1;
        else if (nargs==1 && (!strcmp(method,"decrementAndGet") || !strcmp(method,"getAndDecrement"))) delta=UINT64_MAX;
        else if (nargs==2 && (!strcmp(method,"addAndGet") || !strcmp(method,"getAndAdd")))
            delta=kind=='J'?(uint64_t)args[1].j:args[1].l;
        else arithmetic=false;
        if (arithmetic) {
            union dvm_value value={0};
            if (kind=='J') value.j=(int64_t)((uint64_t)old.j+delta);
            else value.l=old.l+(uint32_t)delta;
            *out=method[0]=='g'?old:value;
            return (dvm__set_field_from)(vm,receiver,f->cls,f->name,f->type,value);
        }
    }
    bool cas=nargs==3 && (!strcmp(method,"compareAndSet") || !strcmp(method,"weakCompareAndSet"));
    if (!cas && !(nargs==2 && (!strcmp(method,"set") || !strcmp(method,"lazySet") ||
        !strcmp(method,"getAndSet")))) return false;
    union dvm_value update=args[nargs-1];
    if (kind=='L' && update.l && !dvm__class_assignable(vm,dvm_object_class(vm,update.l),u->value_type)) {
        dvm__throw(vm,"java/lang/ClassCastException","%s",f->name);return true;
    }
    if (cas && (kind=='J'?old.j!=args[1].j:old.l!=args[1].l)) {out->i=0;return true;}
    if (!(dvm__set_field_from)(vm,receiver,f->cls,f->name,f->type,update)) return false;
    if (cas) out->i=1;
    else if (!strcmp(method,"getAndSet")) *out=old;
    return true;
}
