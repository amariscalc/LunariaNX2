struct jni_scope {
    struct dvm *vm;
    struct dvm_class *cls;
    struct dvm_method *method;
    unsigned calls;
};
static bool lookup_class(void *ctx,const char *name)
{
    struct jni_scope *s=ctx;
    s->method=NULL;
    s->cls=dvm_find_class(s->vm,name);
    return s->cls!=NULL;
}
static bool lookup_static(void *ctx,const char *name,const char *sig)
{
    struct jni_scope *s=ctx;
    s->method=s->cls ? dvm_find_method(s->vm,s->cls,name,sig) : NULL;
    return s->method && (s->method->access & 8);
}
static bool invoke_static_int(void *ctx,int32_t arg,int32_t *value)
{
    struct jni_scope *s=ctx;
    union dvm_value input={.i=arg},result={0};
    if (!s->method || !dvm_call(s->vm,s->method,0,&input,1,&result)) return false;
    s->calls++;
    *value=result.i;
    return true;
}
static bool probe_jni_tables(struct dvm *vm)
{
    struct jni_scope scope={.vm=vm};
    JniIntBridge bridge={.context=&scope,.find=lookup_class,.resolve=lookup_static,.invoke=invoke_static_int};
    int32_t value=-1;
    return !ndk_jni_fixture(&bridge,0xffffffff,5,&value) && !scope.cls && value==-1 &&
        ndk_jni_fixture(&bridge,0x10006,5,&value) && value==55 &&
        ndk_jni_fixture(&bridge,0x10006,3,&value) && value==14 && scope.calls==2;
}
