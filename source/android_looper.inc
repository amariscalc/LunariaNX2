/* One main queue. A handler post only succeeds for an executable guest Runnable. */
static bool android_looper(struct dvm *vm,const char *cls,const char *method,const char *sig,
    dvm_ref self,const union dvm_value *args,int nargs,union dvm_value *out)
{
    if (!self && !nargs && !strcmp(cls,"android/os/SystemClock") && !strcmp(sig,"()J") &&
        (!strcmp(method,"elapsedRealtime") || !strcmp(method,"uptimeMillis") ||
         !strcmp(method,"elapsedRealtimeNanos"))) {
        struct timespec ts;
        int clock_id=CLOCK_MONOTONIC;
#ifdef CLOCK_BOOTTIME
        if (strcmp(method,"uptimeMillis")) clock_id=CLOCK_BOOTTIME;
#endif
        if (clock_gettime(clock_id,&ts)) return false;
        int64_t ns=(int64_t)ts.tv_sec*1000000000+ts.tv_nsec;
        out->j=!strcmp(method,"elapsedRealtimeNanos")?ns:ns/1000000;
        return true;
    }
    bool handler=!strcmp(cls,"android/os/Handler");
    if (!handler && strcmp(cls,"android/os/Looper")) return false;
    if (!vm->main_looper) {
        vm->main_looper=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/os/Looper"));
        if (!vm->main_looper) return false;
        dvm_pin(vm,vm->main_looper);
    }
    if (!handler) {
        if (!strcmp(method,"getMainLooper")) {out->l=vm->main_looper;return true;}
        if (!strcmp(method,"myLooper")) {out->l=dvm__logical_main_thread(vm)?vm->main_looper:0;return true;}
        if (self!=vm->main_looper) return false;
        if (!strcmp(method,"getThread")) {out->l=vm->main_thread;return out->l!=0;}
        if (!strcmp(method,"isCurrentThread")) {out->i=dvm__logical_main_thread(vm);return true;}
        return false;
    }
    if (!strcmp(method,"createAsync") || !strcmp(method,"<init>")) {
        if (nargs && args[0].l!=vm->main_looper) return false;
        if (!nargs && !dvm__logical_main_thread(vm)) return false;
        if (nargs>1 && args[1].l) return false;
        if (!self) {
            if (strcmp(method,"createAsync")) return false;
            out->l=self=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
        }
        struct dvm_object *obj=dvm__obj(vm,self);
        if (!obj || obj->data || !(obj->data=malloc(sizeof(dvm_ref)))) return false;
        *(dvm_ref*)obj->data=vm->main_looper;
        return true;
    }
    struct dvm_object *obj=dvm__obj(vm,self);
    if (!obj || !obj->data || *(dvm_ref*)obj->data!=vm->main_looper) return false;
    if (!strcmp(method,"getLooper")) {out->l=vm->main_looper;return true;}
    if ((!strcmp(method,"post") && nargs==1) ||
        (!strcmp(method,"postDelayed") && !strcmp(sig,"(Ljava/lang/Runnable;J)Z"))) {
        struct dvm_class *type=dvm_object_class(vm,args[0].l);
        struct dvm_method *run=type?dvm_find_method(vm,type,"run","()V"):NULL;
        if (!run || !run->has_code) return false;
        out->i=dvm__queue_runnable_at(vm,args[0].l,false,nargs==2?args[1].j:0);
        if (out->i) vm->pending_owner[vm->npending-1]=self;
        return true;
    }
    return false;
}
