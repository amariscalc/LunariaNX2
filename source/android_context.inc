static bool android_context(struct startup_trace *trace,struct dvm *vm,const char *cls,
    const char *method,const char *sig,dvm_ref self,const union dvm_value *args,int nargs,
    union dvm_value *out)
{
    if (!self || !trace->jni || strncmp(cls,"android/",8)) return false;
    if (!strcmp(cls,"android/database/sqlite/SQLiteOpenHelper")) {
        /* Opening a connection is deferred until getReadable/WritableDatabase. */
        typedef struct {dvm_ref context,name,factory;int version;bool wal;} Helper;
        struct dvm_object *o=dvm__obj(vm,self);
        if (!o) return false;
        if (!strcmp(method,"<init>") && nargs==4 && !o->data &&
            !strcmp(sig,"(Landroid/content/Context;Ljava/lang/String;Landroid/database/sqlite/SQLiteDatabase$CursorFactory;I)V")) {
            if (args[3].i<1) {dvm__throw(vm,"java/lang/IllegalArgumentException","database version");return true;}
            if (!args[0].l || (args[1].l && !dvm_string_utf8(vm,args[1].l))) return false;
            Helper *h=calloc(1,sizeof *h);
            if (!h) return false;
            o->data=h;*h=(Helper){args[0].l,args[1].l,args[2].l,args[3].i,false};return true;
        }
        Helper *h=o->data;
        if (!h) return false;
        if (!strcmp(method,"getDatabaseName")) {out->l=h->name;return true;}
        if (!strcmp(method,"setWriteAheadLoggingEnabled") && nargs==1) {h->wal=args[0].i!=0;return true;}
        if (!strcmp(method,"close") && !nargs) return true;
    }
    if (!strcmp(cls,"android/app/Application") && !strcmp(method,"<init>") && !nargs) {
        if (trace->initialized || trace->application!=self) return false;
        trace->initialized=true;
        trace->base=0;
        dvm_pin(vm,self);
        return true;
    }
    if (self!=trace->application && self!=trace->base && self!=trace->activity) return false;
    if (!strcmp(method,"attachBaseContext") && !strcmp(sig,"(Landroid/content/Context;)V")) {
        if (!trace->initialized || !args[0].l || trace->attached) return false;
        trace->base=args[0].l;trace->attached=true;
        return true;
    }
    if (!strcmp(cls,"android/app/Application") && !strcmp(method,"onCreate") && !nargs) {
        if (!trace->attached || !trace->initialized || trace->super_created) return false;
        trace->super_created=true;
        return true;
    }
    if (!trace->attached || nargs) return false;
    if (!strcmp(method,"getApplicationContext")) {out->l=trace->application;return true;}
    if (!strcmp(method,"getBaseContext")) {out->l=trace->base;return true;}
    if (!strcmp(method,"getPackageName")) {out->l=dvm_new_string(vm,trace->package);return out->l!=0;}
    if (!strcmp(method,"getClassLoader")) {
        if (!vm->application_class_loader)
            vm->application_class_loader=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/ClassLoader"));
        out->l=vm->application_class_loader;return out->l!=0;
    }
    return false;
}
