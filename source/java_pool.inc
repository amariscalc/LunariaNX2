/* Lazily create guest factory threads. Each queued task runs with a stable
 * worker identity on the same interpreter as the caller. */
typedef struct { dvm_ref factory,workers[32];unsigned size,next;bool shutdown; } GuestPool;
static bool java_pool(struct dvm *vm,const char *cls,const char *method,dvm_ref self,
        const union dvm_value *args,int nargs,union dvm_value *out)
{
    if (!strcmp(cls,"java/util/concurrent/Executors") && !nargs &&
        (!strcmp(method,"newSingleThreadScheduledExecutor") || !strcmp(method,"newSingleThreadExecutor"))) {
        const char *type=strstr(method,"Scheduled")?"java/util/concurrent/ScheduledThreadPoolExecutor":
            "java/util/concurrent/ThreadPoolExecutor";
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,type));
        struct dvm_object *obj=dvm__obj(vm,out->l);
        GuestPool *p=obj?calloc(1,sizeof *p):NULL;
        if (!p) return false;
        obj->data=p;p->size=1;return true;
    }
    if (!strcmp(cls,"java/util/concurrent/Executors") && !strcmp(method,"newFixedThreadPool") && nargs==2) {
        if (args[0].i<=0) {dvm__throw(vm,"java/lang/IllegalArgumentException","pool size");return true;}
        if (args[0].i>32 || !args[1].l) return false;
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/concurrent/ThreadPoolExecutor"));
        struct dvm_object *o=dvm__obj(vm,out->l);
        GuestPool *p=o?calloc(1,sizeof *p):NULL;
        if (!p) return false;
        o->data=p;p->size=args[0].i;p->factory=args[1].l;return true;
    }
    struct dvm_object *o=dvm__obj(vm,self);
    if (!o || !o->cls || (strcmp(o->cls->name,"java/util/concurrent/ThreadPoolExecutor") &&
        strcmp(o->cls->name,"java/util/concurrent/ScheduledThreadPoolExecutor")) || !o->data) return false;
    GuestPool *p=o->data;
    if (!strcmp(method,"shutdown")) {p->shutdown=true;return true;}
    if (!strcmp(method,"isShutdown")) {out->i=p->shutdown;return true;}
    if (!strcmp(method,"execute") && nargs==1) {
        if (p->shutdown) {dvm__throw(vm,"java/util/concurrent/RejectedExecutionException","executor shut down");return true;}
        struct dvm_class *type=dvm_object_class(vm,args[0].l);
        struct dvm_method *run=type?dvm_find_method(vm,type,"run","()V"):NULL;
        if (!run || !run->has_code) return false;
        unsigned slot=p->next%p->size;
        if (!p->workers[slot] && !p->factory) {
            dvm_ref worker=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/Thread"));
            if (!thread_init(vm,worker,false)) return false;
            GuestJavaThread *t=guest_java_thread(vm,worker);
            if (!t) return false;
            t->state=DVM_THREAD_RUNNABLE;p->workers[slot]=worker;dvm_pin(vm,worker);
        }
        if (!p->workers[slot]) {
            struct dvm_class *factory=dvm_object_class(vm,p->factory);
            struct dvm_method *create=factory?dvm_find_method(vm,factory,"newThread","(Ljava/lang/Runnable;)Ljava/lang/Thread;"):NULL;
            union dvm_value thread={0};
            if (!create || !create->has_code || !dvm_call(vm,create,p->factory,args,1,&thread)) return false;
            GuestJavaThread *t=guest_java_thread(vm,thread.l);
            if (!t || t->state!=DVM_THREAD_NEW || strcmp(dvm_object_class(vm,thread.l)->name,"java/lang/Thread")) return false;
            t->state=DVM_THREAD_RUNNABLE;p->workers[slot]=thread.l;
            dvm_pin(vm,thread.l);
        }
        if (!dvm__queue_runnable_at(vm,args[0].l,true,0)) return false;
        vm->pending_owner[vm->npending-1]=p->workers[slot];
        p->next++;return true;
    }
    return false;
}
