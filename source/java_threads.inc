#include "guest_thread.h"
static bool thread_init(struct dvm *vm,dvm_ref ref,bool main)
{
    struct dvm_object *o=dvm__obj(vm,ref);
    if (!o || o->data) return false;
    GuestJavaThread *t=calloc(1,sizeof *t);
    if (!t) return false;
    o->data=t;t->priority=5;
    t->state=main?DVM_THREAD_RUNNABLE:DVM_THREAD_NEW;
    char name[48];
    if (main) strcpy(name,"main");
    else snprintf(name,sizeof name,"Thread-%u",ref);
    t->name=dvm_new_string(vm,name);
    return t->name!=0;
}
static bool java_threads(struct startup_trace *trace,struct dvm *vm,const char *cls,
    const char *method,dvm_ref self,const union dvm_value *args,int nargs,union dvm_value *out)
{
    bool lock=!strcmp(cls,"java/util/concurrent/locks/LockSupport");
    if (!lock && strcmp(cls,"java/lang/Thread")) return false;
    if (!vm->main_thread) {
        vm->main_thread=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/Thread"));
        if (!thread_init(vm,vm->main_thread,true)) return false;
        dvm_pin(vm,vm->main_thread);
    }
    dvm_ref current=dvm__current_thread(vm);
    if (lock) {
        if (!strcmp(method,"unpark") && nargs==1) {
            if (!args[0].l) return true;
            GuestJavaThread *t=guest_java_thread(vm,args[0].l);
            if (!t) return false;
            t->permit=true;
            for (int i=0;i<vm->npending;i++)
                if (vm->pending_is_thread[i] && vm->pending_threads[i]==args[0].l)
                    vm->pending_due_ms[i]=0;
            return true;
        }
        if (!strcmp(method,"park") || !strcmp(method,"parkNanos")) {
            GuestJavaThread *t=guest_java_thread(vm,current);
            if (!t) return false;
            if (!strcmp(method,"parkNanos") && nargs && args[nargs-1].j<=0) return true;
            if (!t->permit && !t->interrupted) {
                t->state=DVM_THREAD_WAITING;
                dvm__drain_for_wait(vm);
                t->state=DVM_THREAD_RUNNABLE;
            }
            if (!t->permit && !t->interrupted) {
                if (dvm__logical_main_thread(vm)) return false;
                /* The cooperative fallback unwinds idle workers and retries
                 * their run method. It cannot resume an arbitrary stack. */
                t->state=DVM_THREAD_WAITING;
                dvm__throw(vm,"java/lang/InterruptedException","worker parked");
                vm->parked=true;
                return true;
            }
            t->permit=false;return true;
        }
        return false;
    }
    if (!strcmp(method,"currentThread")) {out->l=current;return true;}
    if (!strcmp(method,"interrupted")) {out->i=dvm__thread_take_interrupt(vm);return true;}
    if (!strcmp(method,"<init>") && nargs==1 && dvm_string_utf8(vm,args[0].l)) {
        if (!thread_init(vm,self,false)) return false;
        GuestJavaThread *created=guest_java_thread(vm,self);
        if (!created) return false;
        created->name=args[0].l;return true;
    }
    if (!strcmp(method,"<init>") && (!nargs || (nargs<=2 && args[0].l &&
        dvm_find_method(vm,dvm_object_class(vm,args[0].l),"run","()V")))) {
        if (!thread_init(vm,self,false)) return false;
        GuestJavaThread *created=guest_java_thread(vm,self);
        if (!created) return false;
        if (nargs) created->target=args[0].l;
        if (nargs==2 && dvm_string_utf8(vm,args[1].l)) created->name=args[1].l;
        return true;
    }
    GuestJavaThread *t=guest_java_thread(vm,self);
    if (!t) return false;
    if (!strcmp(method,"setContextClassLoader") && nargs==1) {
        t->loader=args[0].l;t->loader_set=true;return true;
    }
    if (!strcmp(method,"getContextClassLoader")) {
        if (!t->loader_set && !vm->application_class_loader)
            vm->application_class_loader=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/ClassLoader"));
        out->l=t->loader_set?t->loader:vm->application_class_loader;return true;
    }
    if (!strcmp(method,"getName")) {out->l=t->name;return true;}
    if (!strcmp(method,"setName") && nargs==1 && dvm_string_utf8(vm,args[0].l)) {
        t->name=args[0].l;return true;
    }
    if (!strcmp(method,"getId")) {out->j=self==vm->main_thread?1:(uint64_t)self+1;return true;}
    if (!strcmp(method,"isAlive")) {out->i=t->state!=DVM_THREAD_NEW && t->state!=DVM_THREAD_TERMINATED;return true;}
    if (!strcmp(method,"interrupt")) {t->interrupted=true;return true;}
    if (!strcmp(method,"isInterrupted")) {out->i=t->interrupted;return true;}
    if (!strcmp(method,"isDaemon")) {out->i=t->daemon;return true;}
    if (!strcmp(method,"setDaemon") && nargs==1 && t->state==DVM_THREAD_NEW) {
        t->daemon=args[0].i!=0;return true;
    }
    if (!strcmp(method,"getPriority")) {out->i=t->priority;return true;}
    if (!strcmp(method,"setPriority") && nargs==1 && args[0].i>=1 && args[0].i<=10) {
        t->priority=args[0].i;return true;
    }
    if (!strcmp(method,"run") && !nargs && t->target) {
        struct dvm_method *run=dvm_find_method(vm,dvm_object_class(vm,t->target),"run","()V");
        return run && run->has_code && dvm_call(vm,run,t->target,NULL,0,out);
    }
    if (!strcmp(method,"start") && !nargs) {
        struct dvm_class *type=dvm_object_class(vm,self);
        struct dvm_method *run=dvm_find_method(vm,type,"run","()V");
        if (t->state!=DVM_THREAD_NEW) {
            dvm__throw(vm,"java/lang/IllegalThreadStateException","start");return true;
        }
        dvm_ref task=self;
        if (!run && t->target) {
            task=t->target;run=dvm_find_method(vm,dvm_object_class(vm,task),"run","()V");
        }
        if (!run || !run->has_code || !dvm__queue_runnable_at(vm,task,true,0)) return false;
        if (task!=self) vm->pending_owner[vm->npending-1]=self;
        t->state=DVM_THREAD_RUNNABLE;
        if (trace->log) fprintf(trace->log,"worker_queued=%s\n",type->name);
        return true;
    }
    return false;
}
