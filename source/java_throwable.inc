typedef struct {dvm_ref cause,message;bool initialized;} ExceptionInfo;
static bool java_throwable(struct dvm *vm,const char *cls,const char *method,const char *sig,
                           dvm_ref self,const union dvm_value *args,int nargs,union dvm_value *out)
{
    if (!self || strncmp(cls,"java/",5) || (!strstr(cls,"Exception") &&
        !strstr(cls,"Error") && strcmp(cls,"java/lang/Throwable"))) return false;
    struct dvm_object *obj=dvm__obj(vm,self);
    if (!obj || !dvm__class_assignable(vm,obj->cls,dvm__class_by_desc(vm,"Ljava/lang/Throwable;"))) return false;
    if (!obj->data) obj->data=calloc(1,sizeof(ExceptionInfo));
    ExceptionInfo *info=obj->data;
    if (!info) return false;
    if (!strcmp(method,"<init>")) {
        bool cause=strstr(sig,"Ljava/lang/Throwable;")!=NULL;
        bool msg=!strncmp(sig,"(Ljava/lang/String;",19);
        if (nargs!=(int)msg+(int)cause) return false;
        if (msg) {
            info->message=args[0].l;
            const char *text=dvm_string_utf8(vm,info->message);
            if (text) {free(obj->utf8);obj->utf8=strdup(text);}
        }
        if (cause) {info->cause=args[nargs-1].l;info->initialized=true;}
        return true;
    }
    if (!strcmp(method,"initCause") && nargs==1) {
        if (info->initialized) dvm__throw(vm,"java/lang/IllegalStateException","cause already set");
        else if (self==args[0].l) dvm__throw(vm,"java/lang/IllegalArgumentException","self cause");
        else {info->cause=args[0].l;info->initialized=true;out->l=self;}
        return true;
    }
    if (!strcmp(method,"getCause")) {out->l=info->cause;return true;}
    if (!strcmp(method,"getMessage") || !strcmp(method,"getLocalizedMessage")) {
        out->l=info->message?info->message:obj->utf8?dvm_new_string(vm,obj->utf8):0;
        return true;
    }
    if (!strcmp(method,"toString")) {
        char buf[640];dvm_describe_exception(vm,self,buf,sizeof buf);
        for (char *p=buf;*p && *p!=':';p++) if (*p=='/') *p='.';
        out->l=dvm_new_string(vm,buf);return out->l!=0;
    }
    return false;
}
