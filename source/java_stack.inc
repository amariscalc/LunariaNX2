/* Capture Java frames only. Host frames and other threads remain private. */
static bool java_stack(struct dvm *vm,const char *cls,const char *method,const char *sig,
                       dvm_ref self,int nargs,union dvm_value *out)
{
    if (!self || nargs) return false;
    bool classes=!strcmp(cls,"java/lang/SecurityManager");
    if (classes && !strcmp(method,"<init>") && !strcmp(sig,"()V")) return true;
    if (!strcmp(cls,"java/lang/StackTraceElement")) {
        struct dvm_object *obj=dvm__obj(vm,self);
        if (!obj || !obj->data) return false;
        const struct dvm_method *m=*(struct dvm_method**)obj->data;
        if (!strcmp(method,"getClassName")) {
            char *name=strdup(m->cls->name);
            if (!name) return false;
            for (char *p=name;*p;p++) if (*p=='/') *p='.';
            out->l=dvm_new_string(vm,name);free(name);return out->l!=0;
        }
        if (!strcmp(method,"getMethodName")) {out->l=dvm_new_string(vm,m->name);return out->l!=0;}
        if (!strcmp(method,"getLineNumber")) {out->i=m->access&0x100?-2:-1;return true;}
        if (!strcmp(method,"isNativeMethod")) {out->i=!!(m->access&0x100);return true;}
        if (!strcmp(method,"getFileName")) {out->l=0;return true;}
        return false;
    }
    if (classes) {
        if (strcmp(method,"getClassContext") || strcmp(sig,"()[Ljava/lang/Class;")) return false;
    } else if (strcmp(cls,"java/lang/Thread") || strcmp(method,"getStackTrace") ||
               strcmp(sig,"()[Ljava/lang/StackTraceElement;") || self!=dvm__current_thread(vm)) return false;
    struct dvm_call_frame *top=vm->invoke_frame;
    if (classes && top && top->method && !strcmp(top->method->name,"getClassContext")) top=top->previous;
    size_t count=0;
    for (struct dvm_call_frame *f=top;f;f=f->previous) if (f->method && f->method->cls) count++;
    out->l=dvm_new_array(vm,'L',classes?"Ljava/lang/Class;":"Ljava/lang/StackTraceElement;",count);
    if (!out->l) return false;
    dvm_ref *items=dvm_array_data(vm,out->l);
    size_t i=0;
    for (struct dvm_call_frame *f=top;f;f=f->previous) {
        if (!f->method || !f->method->cls) continue;
        if (classes) items[i]=dvm_class_object(vm,f->method->cls);
        else {
            items[i]=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/StackTraceElement"));
            struct dvm_object *obj=dvm__obj(vm,items[i]);
            if (!obj || !(obj->data=malloc(sizeof f->method))) return false;
            memcpy(obj->data,&f->method,sizeof f->method);
        }
        if (!items[i++]) return false;
    }
    return true;
}
