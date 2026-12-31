/* Each stage advances only on a real Dalvik return, without a pending exception. */
static bool lifecycle_call(struct dvm *vm,struct startup_trace *trace,struct dvm_class *cls,
        dvm_ref receiver,const char *name,const char *signature,int count,dvm_ref arg)
{
    struct dvm_method *method=dvm_find_method(vm,cls,name,signature);
    union dvm_value input={.l=arg},output={0};
    bool ok=method && method->has_code && dvm_call(vm,method,receiver,count?&input:NULL,count,&output);
    ok=ok && !dvm_exception(vm) && !trace->external_calls;
    if (trace->log) fprintf(trace->log,"lifecycle=%s.%s%s result=%s\n",cls->name,name,signature,ok?"returned":"blocked");
    return ok;
}
static const char *run_activity(struct dvm *vm,struct startup_trace *trace,const LaunchInfo *launch)
{
    if (trace->native_stop || !trace->created || dvm_exception(vm) || trace->external_calls) return "blocked_application";
    struct dvm_class *target=dvm_find_class(vm,launch->activity);
    if (!target || !dvm_init_class(vm,target) || trace->external_calls) return "blocked_launcher_class";
    trace->activity=dvm_new_object(vm,target);
    if (!trace->activity || !lifecycle_call(vm,trace,target,trace->activity,"<init>","()V",0,0))
        return "blocked_launcher_constructor";
    trace->activity_called=true;
    if (!lifecycle_call(vm,trace,target,trace->activity,"onCreate","(Landroid/os/Bundle;)V",1,0))
        return "blocked_launcher_oncreate";
    if (!trace->activity_super) return "blocked_launcher_super";
    trace->activity_created=true;
    return "launcher_oncreate_returned";
}
static const char *run_application(struct dvm *vm,struct startup_trace *trace,
        struct dvm_class *cls,const LaunchInfo *launch)
{
    dvm_ref application=dvm_new_object(vm,cls);
    if (!application) return "application_allocation_failed";
    trace->application=application;
    trace->package=launch->package;
    trace->launch=launch;
    if (!lifecycle_call(vm,trace,cls,application,"<init>","()V",0,0)) return "blocked_application_constructor";
    struct dvm_class *context=dvm_find_class_or_external(vm,"android/app/ContextImpl");
    trace->base=dvm_new_object(vm,context);
    if (!trace->base) return "context_allocation_failed";
    if (!dvm_find_method(vm,cls,"attachBaseContext","(Landroid/content/Context;)V")) trace->attached=true;
    if (dvm_find_method(vm,cls,"attachBaseContext","(Landroid/content/Context;)V") &&
        !lifecycle_call(vm,trace,cls,application,"attachBaseContext","(Landroid/content/Context;)V",1,trace->base))
        return "blocked_attach_context";
    if (!trace->attached) return "blocked_attach_context";
    if (trace->provider_mode) {
        if (!install_providers(trace,vm)) return "blocked_provider";
        if (strcmp(trace->provider_mode,"all")) return "isolated_provider_returned";
    }
    trace->oncreate=true;
    if (!lifecycle_call(vm,trace,cls,application,"onCreate","()V",0,0)) return "blocked_application_oncreate";
    trace->created=true;
    return run_activity(vm,trace,launch);
}
