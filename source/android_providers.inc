/* Single-process diagnostic. Never register a provider before its DEX code returns. */
#define ATTACH_SIG "(Landroid/content/Context;Landroid/content/pm/ProviderInfo;)V"
static bool provider_create(struct startup_trace *t,struct dvm *vm,unsigned i)
{
    ProviderState *p=&t->providers[i];
    if (p->attached) return true;
    p->attached=true;
    struct dvm_method *m=dvm_find_method(vm,p->cls,"onCreate","()Z");
    union dvm_value value={0};
    p->returned=m && m->has_code && dvm_call(vm,m,p->ref,NULL,0,&value) &&
        !dvm_exception(vm) && !t->external_calls;
    if (t->log) fprintf(t->log,"provider_oncreate=%s result=%s\n",p->cls->name,
        !p->returned?"blocked":value.i?"true":"false");
    return p->returned;
}
static bool provider_info(struct startup_trace *,struct dvm *,unsigned);
static bool provider_api(struct startup_trace *t,struct dvm *vm,const char *cls,
    const char *method,const char *sig,dvm_ref self,const union dvm_value *args,int nargs,
    union dvm_value *out)
{
    if (!t->launch || !t->provider_mode) return false;
    if (!self && !strcmp(cls,"android/text/TextUtils") && !strcmp(method,"isEmpty") &&
        !strcmp(sig,"(Ljava/lang/CharSequence;)Z")) {
        if (!args[0].l) {out->i=1;return true;}
        const char *text=dvm_string_utf8(vm,args[0].l);
        if (!text) return false;
        out->i=!*text;return true;
    }
    /* Tracing is disabled. */
    if (!self && !strcmp(cls,"android/os/Trace")) {
        if (!strcmp(method,"isEnabled") && !strcmp(sig,"()Z")) {out->i=0;return true;}
        return (!strcmp(method,"beginSection") && !strcmp(sig,"(Ljava/lang/String;)V")) ||
               (!strcmp(method,"endSection") && !strcmp(sig,"()V"));
    }
    if (!self) return false;
    if (!strcmp(cls,"android/content/ComponentName") && !strcmp(method,"<init>") &&
        !strcmp(sig,"(Landroid/content/Context;Ljava/lang/Class;)V") && args[0].l==t->application) {
        struct dvm_object *k=dvm__obj(vm,args[1].l),*obj=dvm__obj(vm,self);
        if (!k || !k->klass || !obj || obj->data) return false;
        obj->data=strdup(k->klass->name);return obj->data!=NULL;
    }
    if (!strcmp(cls,"android/content/ComponentName") && !strcmp(method,"<init>") &&
        !strcmp(sig,"(Ljava/lang/String;Ljava/lang/String;)V")) {
        const char *package=dvm_string_utf8(vm,args[0].l),*name=dvm_string_utf8(vm,args[1].l);
        struct dvm_object *obj=dvm__obj(vm,self);
        if (!name || !package || strcmp(package,t->package) || !obj || obj->data) return false;
        char *copy=strdup(name);
        if (!copy) return false;
        for (char *c=copy;*c;c++) if (*c=='.') *c='/';
        obj->data=copy;return true;
    }
    if (self==t->manager && !strcmp(method,"getServiceInfo") &&
        !strcmp(sig,"(Landroid/content/ComponentName;I)Landroid/content/pm/ServiceInfo;") && args[1].i==128) {
        struct dvm_object *component=dvm__obj(vm,args[0].l);
        if (!component || !component->cls || strcmp(component->cls->name,"android/content/ComponentName") ||
            !component->data || !package_init(t,vm)) return false;
        for (unsigned i=0;i<t->launch->service_count;i++) {
            if (strcmp(t->launch->services[i].name,component->data)) continue;
            if (!t->service_info[i]) {
                dvm_ref info=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/pm/ServiceInfo"));
                if (!info) return false;
                dvm_pin(vm,info);
                char name[256];strcpy(name,t->launch->services[i].name);
                for (char *s=name;*s;s++) if (*s=='/') *s='.';
                if (!package_string(vm,info,"name",name) || !package_string(vm,info,"packageName",t->package) ||
                    !(dvm_set_field)(vm,info,"applicationInfo","Landroid/content/pm/ApplicationInfo;",(union dvm_value){.l=t->app_info})) return false;
                if (t->launch->services[i].count) {
                    dvm_ref bundle=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/os/Bundle"));
                    if (!bundle || !(dvm_set_field)(vm,info,"metaData","Landroid/os/Bundle;",(union dvm_value){.l=bundle})) return false;
                    dvm_pin(vm,bundle);t->service_bundle[i]=bundle;
                }
                t->service_info[i]=info;
            }
            out->l=t->service_info[i];return true;
        }
        dvm__throw(vm,"android/content/pm/PackageManager$NameNotFoundException","service");return true;
    }
    if (self==t->manager && !strcmp(method,"getProviderInfo") &&
        !strcmp(sig,"(Landroid/content/ComponentName;I)Landroid/content/pm/ProviderInfo;") && args[1].i==128) {
        struct dvm_object *component=dvm__obj(vm,args[0].l);
        if (!component || !component->cls || strcmp(component->cls->name,"android/content/ComponentName") ||
            !component->data) return false;
        for (unsigned i=0;i<t->launch->provider_count;i++) {
            if (strcmp(t->launch->providers[i].name,component->data)) continue;
            if (!provider_info(t,vm,i)) return false;
            out->l=t->providers[i].info;return true;
        }
        dvm__throw(vm,"android/content/pm/PackageManager$NameNotFoundException","provider");return true;
    }
    if (!strcmp(cls,"android/content/UriMatcher")) {
        typedef struct {
            int root;
            unsigned n;
            struct { dvm_ref authority,path; int code; } rules[64];
        } Matcher;
        struct dvm_object *obj=dvm__obj(vm,self);
        if (!obj) return false;
        Matcher *m=obj->data;
        if (!m && !strcmp(method,"<init>") && !strcmp(sig,"(I)V")) {
            m=calloc(1,sizeof *m);
            if (!m) return false;
            obj->data=m;m->root=args[0].i;return true;
        }
        if (m && !strcmp(method,"addURI") && !strcmp(sig,"(Ljava/lang/String;Ljava/lang/String;I)V") &&
            m->n<64 && args[0].l && args[2].i>=0) {
            dvm_pin(vm,args[0].l);
            if (args[1].l) dvm_pin(vm,args[1].l);
            m->rules[m->n].authority=args[0].l;
            m->rules[m->n].path=args[1].l;
            m->rules[m->n++].code=args[2].i;
            return true;
        }
        return false;
    }
    for (unsigned i=0;i<t->launch->provider_count+t->launch->service_count;i++) {
        bool service=i>=t->launch->provider_count;
        unsigned index=service?i-t->launch->provider_count:i;
        ProviderState *p=service?NULL:&t->providers[index];
        if (self==(service?t->service_bundle[index]:p->bundle)) {
            unsigned first=service?t->launch->services[index].first:t->launch->providers[index].first;
            unsigned count=service?t->launch->services[index].count:t->launch->providers[index].count;
            if (!strcmp(method,"keySet") && !strcmp(sig,"()Ljava/util/Set;")) {
                dvm_ref set=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/LinkedHashSet"));
                if (!set || !list_init(vm,set,0,count,false,false)) return false;
                for (unsigned j=0;j<count;j++) {
                    dvm_ref key=dvm_new_string(vm,t->launch->metadata[first+j].key);
                    if (!key || !list_add(vm,guest_list(vm,set),key,out)) return false;
                }
                out->l=set;return true;
            }
            if ((!strcmp(method,"get") && !strcmp(sig,"(Ljava/lang/String;)Ljava/lang/Object;")) ||
                (!strcmp(method,"getString") && (!strcmp(sig,"(Ljava/lang/String;)Ljava/lang/String;") ||
                !strcmp(sig,"(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;")))) {
                const char *key=dvm_string_utf8(vm,args[0].l);
                out->l=nargs==2?args[1].l:0;
                for (unsigned j=0;key && j<count;j++) {
                    const ProviderMeta *meta=&t->launch->metadata[first+j];
                    if (meta->type==3 && !strcmp(meta->key,key)) {
                        out->l=dvm_new_string(vm,meta->value);return out->l!=0;
                    }
                }
                return true;
            }
        }
        if (service) continue;
        if (self!=p->ref || strcmp(cls,"android/content/ContentProvider")) continue;
        if (!strcmp(method,"<init>") && !strcmp(sig,"()V")) return true;
        if (!strcmp(method,"getContext") && !strcmp(sig,"()Landroid/content/Context;")) {
            out->l=p->attached?t->application:0;return true;
        }
        if (!strcmp(method,"attachInfo") && !strcmp(sig,ATTACH_SIG) && nargs==2 &&
            args[0].l==t->application && args[1].l==p->info) {
            provider_create(t,vm,i);
            return true;
        }
    }
    return false;
}
static bool provider_info(struct startup_trace *t,struct dvm *vm,unsigned i)
{
    ProviderState *p=&t->providers[i];
    const ProviderDecl *d=&t->launch->providers[i];
    if (p->info) return true;
    if (!package_init(t,vm)) return false;
    dvm_ref info=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/pm/ProviderInfo"));
    if (!info) return false;
    dvm_pin(vm,info);
    char name[256];strcpy(name,d->name);
    for (char *s=name;*s;s++) if (*s=='/') *s='.';
    if (!package_string(vm,info,"name",name) || !package_string(vm,info,"authority",d->authority) ||
        !package_string(vm,info,"packageName",t->package) ||
        !(dvm_set_field)(vm,info,"applicationInfo","Landroid/content/pm/ApplicationInfo;",(union dvm_value){.l=t->app_info}) ||
        !(dvm_set_field)(vm,info,"exported","Z",(union dvm_value){.i=d->exported}) ||
        !(dvm_set_field)(vm,info,"grantUriPermissions","Z",(union dvm_value){.i=d->grant}) ||
        !(dvm_set_field)(vm,info,"enabled","Z",(union dvm_value){.i=d->enabled}) ||
        !(dvm_set_field)(vm,info,"initOrder","I",(union dvm_value){.i=d->order})) return false;
    if (d->count) {
        p->bundle=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/os/Bundle"));
        if (!p->bundle || !(dvm_set_field)(vm,info,"metaData","Landroid/os/Bundle;",(union dvm_value){.l=p->bundle})) return false;
        dvm_pin(vm,p->bundle);
    }
    p->info=info;
    return true;
}
static bool install_providers(struct startup_trace *t,struct dvm *vm)
{
    unsigned installed=0;
    for (unsigned i=0;i<t->launch->provider_count;i++) {
        const ProviderDecl *d=&t->launch->providers[i];
        if (!d->enabled || (*d->process && strcmp(t->package,d->process))) continue;
        if (strcmp(t->provider_mode,"all") && strcmp(t->provider_mode,d->name)) continue;
        ProviderState *p=&t->providers[i];
        if (t->log) fprintf(t->log,"provider_start=%s\n",d->name);
        p->cls=dvm_find_class(vm,d->name);
        if (!p->cls || !dvm_init_class(vm,p->cls) || t->external_calls || !provider_info(t,vm,i)) return false;
        p->ref=dvm_new_object(vm,p->cls);
        if (!p->ref) return false;
        dvm_pin(vm,p->ref);
        if (!lifecycle_call(vm,t,p->cls,p->ref,"<init>","()V",0,0)) return false;
        struct dvm_method *attach=dvm_find_method(vm,p->cls,"attachInfo",ATTACH_SIG);
        if (attach && attach->has_code) {
            union dvm_value args[2]={{.l=t->application},{.l=p->info}},result={0};
            if (!dvm_call(vm,attach,p->ref,args,2,&result)) return false;
        } else if (!provider_create(t,vm,i)) return false;
        if (!p->returned || dvm_exception(vm) || t->external_calls) return false;
        p->installed=true;
        installed++;
        if (t->log) fprintf(t->log,"provider_installed=%s\n",d->name);
    }
    return installed || !strcmp(t->provider_mode,"all");
}
#undef ATTACH_SIG
