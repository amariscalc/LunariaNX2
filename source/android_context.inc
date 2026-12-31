static bool android_context(struct startup_trace *trace,struct dvm *vm,const char *cls,
    const char *method,const char *sig,dvm_ref self,const union dvm_value *args,int nargs,
    union dvm_value *out)
{
    if (!self && trace->resolver && nargs>=2 && args[0].l==trace->resolver &&
        (!strcmp(cls,"android/provider/Settings$Secure") ||
         !strcmp(cls,"android/provider/Settings$Global") ||
         !strcmp(cls,"android/provider/Settings$System"))) {
        const char *key=dvm_string_utf8(vm,args[1].l);
        if (!key) return false;
        /* One volatile user profile per single-app VM. Do not copy any host identifiers. */
        if (nargs==2 && !strcmp(method,"getString") &&
            !strcmp(sig,"(Landroid/content/ContentResolver;Ljava/lang/String;)Ljava/lang/String;")) {
            if (!strcmp(cls,"android/provider/Settings$Secure") && !strcmp(key,"android_id")) {
                if (!trace->profile_id) {
                    uint64_t id;
#ifdef __SWITCH__
                    randomGet(&id,sizeof id);
#else
                    if (getentropy(&id,sizeof id)) return false;
#endif
                    char text[17];
                    snprintf(text,sizeof text,"%016" PRIx64,id);
                    trace->profile_id=dvm_new_string(vm,text);
                    if (!trace->profile_id) return false;
                    dvm_pin(vm,trace->profile_id);
                }
                out->l=trace->profile_id;
            } else out->l=0;
            return true;
        }
        if (nargs==3 && !strcmp(method,"getInt") &&
            !strcmp(sig,"(Landroid/content/ContentResolver;Ljava/lang/String;I)I")) {
            out->i=args[2].i;return true;
        }
    }
    if (!self || !trace->jni || strncmp(cls,"android/",8)) return false;
    if (trace->provider_mode && trace->attached && trace->launch && trace->cxx) {
        if ((self==trace->application || self==trace->base) && !strcmp(method,"getSystemService") &&
            !strcmp(sig,"(Ljava/lang/Class;)Ljava/lang/Object;")) {
            struct dvm_object *type=dvm__obj(vm,args[0].l);
            if (!type || !type->klass || strcmp(type->klass->name,"android/os/UserManager")) return false;
            if (!trace->user_manager) {
                trace->user_manager=dvm_new_object(vm,type->klass);
                if (trace->user_manager) dvm_pin(vm,trace->user_manager);
            }
            out->l=trace->user_manager;return out->l!=0;
        }
        if (self==trace->user_manager && !strcmp(method,"isUserUnlocked") && !strcmp(sig,"()Z")) {
            /* The virtual user has no separate direct-boot phase. Check private storage availability. */
            char path[192];
            snprintf(path,sizeof path,"/data/user/0/%s/files",trace->launch->package);
            out->i=android_file_mode(ndk_runtime(trace->cxx),path,false)==0040000;
            return true;
        }
    }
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
    if (trace->attached && self==trace->application && nargs==1 && args[0].l) {
        const char *names[][2]={{"registerActivityLifecycleCallbacks","unregisterActivityLifecycleCallbacks"},
                                 {"registerComponentCallbacks","unregisterComponentCallbacks"}};
        const char *types[]={"(Landroid/app/Application$ActivityLifecycleCallbacks;)V",
                             "(Landroid/content/ComponentCallbacks;)V"};
        for (unsigned k=0;k<2;k++) {
            if (strcmp(sig,types[k])) continue;
            unsigned *count=&trace->callback_count[k];
            dvm_ref *refs=trace->callbacks[k];
            if (!strcmp(method,names[k][0])) {
                if (*count>=32) return false;
                dvm_pin(vm,args[0].l);refs[(*count)++]=args[0].l;return true;
            }
            if (!strcmp(method,names[k][1])) {
                for (unsigned j=0;j<*count;j++) if (refs[j]==args[0].l) {
                    dvm_unpin(vm,refs[j]);
                    --*count;memmove(refs+j,refs+j+1,(*count-j)*sizeof *refs);break;
                }
                return true;
            }
        }
    }
    if (!trace->attached || nargs) return false;
    if (!strcmp(method,"getContentResolver") && !strcmp(sig,"()Landroid/content/ContentResolver;")) {
        if (!trace->resolver) {
            trace->resolver=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/ContentResolver"));
            if (trace->resolver) dvm_pin(vm,trace->resolver);
        }
        out->l=trace->resolver;return out->l!=0;
    }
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
