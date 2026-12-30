static bool package_string(struct dvm *vm,dvm_ref object,const char *name,const char *s)
{
    union dvm_value value={.l=dvm_new_string(vm,s)};
    return value.l && (dvm_set_field)(vm,object,name,"Ljava/lang/String;",value);
}
static bool package_init(struct startup_trace *trace,struct dvm *vm)
{
    const LaunchInfo *l=trace->launch;
    if (!l || !l->version_code) return false;
    if (trace->package_info) return true;
    char data[256],name[256],source[256];
    snprintf(data,sizeof data,"/data/user/0/%s",l->package);
    snprintf(source,sizeof source,"/data/app/%s/base.apk",l->package);
    strcpy(name,l->application);
    for (char *p=name;*p;p++) if (*p=='/') *p='.';
    dvm_ref app=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/pm/ApplicationInfo"));
    dvm_ref pkg=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/pm/PackageInfo"));
    if (!app || !pkg || !package_string(vm,app,"packageName",l->package) ||
        !package_string(vm,app,"className",name) || !package_string(vm,app,"dataDir",data) ||
        !package_string(vm,app,"sourceDir",source) || !package_string(vm,app,"processName",l->package) ||
        !(dvm_set_field)(vm,app,"targetSdkVersion","I",(union dvm_value){.i=l->target_sdk}) ||
        !(dvm_set_field)(vm,app,"minSdkVersion","I",(union dvm_value){.i=l->min_sdk}) ||
        !package_string(vm,pkg,"packageName",l->package) || !package_string(vm,pkg,"versionName",l->version) ||
        !(dvm_set_field)(vm,pkg,"versionCode","I",(union dvm_value){.i=l->version_code}) ||
        !(dvm_set_field)(vm,pkg,"applicationInfo","Landroid/content/pm/ApplicationInfo;",(union dvm_value){.l=app})) return false;
    trace->app_info=app;trace->package_info=pkg;
    if (trace->log) fprintf(trace->log,"package_version_code=%u\n",l->version_code);
    return true;
}
static bool android_package(struct startup_trace *trace,struct dvm *vm,const char *method,
    dvm_ref self,const union dvm_value *args,int nargs,union dvm_value *out)
{
    if (!self || !trace->attached || !trace->launch) return false;
    if (self==trace->package_info && !strcmp(method,"getLongVersionCode")) {
        out->j=trace->launch->version_code;return true;
    }
    if (trace->manager==self && nargs==2 &&
        (!strcmp(method,"getPackageInfo") || !strcmp(method,"getApplicationInfo"))) {
        const char *name=dvm_string_utf8(vm,args[0].l);
        if (!name) return false;
        if (strcmp(name,trace->package)) {
            dvm__throw(vm,"android/content/pm/PackageManager$NameNotFoundException","%s",name);return true;
        }
        if (args[1].i || !package_init(trace,vm)) return false;
        out->l=!strcmp(method,"getPackageInfo")?trace->package_info:trace->app_info;return true;
    }
    if (nargs || (self!=trace->base && self!=trace->application && self!=trace->activity)) return false;
    if (!strcmp(method,"getPackageManager")) {
        if (!trace->manager)
            trace->manager=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/pm/PackageManager"));
        out->l=trace->manager;return out->l!=0;
    }
    if (!strcmp(method,"getApplicationInfo") && package_init(trace,vm)) {
        out->l=trace->app_info;return true;
    }
    return false;
}
