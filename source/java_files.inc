static dvm_ref file_object(struct dvm *vm,const char *path)
{
    dvm_ref ref=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/io/File"));
    struct dvm_object *o=dvm__obj(vm,ref);
    if (!o || !path || strlen(path)>=256 || !(o->data=strdup(path))) return 0;
    return ref;
}
static const char *file_path(struct dvm *vm,dvm_ref file)
{
    struct dvm_object *o=dvm__obj(vm,file);
    return o && o->cls && !strcmp(o->cls->name,"java/io/File")?o->data:NULL;
}
#include "java_streams.inc"
static bool java_files(struct startup_trace *trace,struct dvm *vm,const char *cls,
    const char *method,const char *sig,dvm_ref self,const union dvm_value *args,int nargs,
    union dvm_value *out)
{
    if (!self || !trace->cxx) return false;
    AndroidRuntime *runtime=ndk_runtime(trace->cxx);
    char path[256];
    if (trace->attached && (self==trace->application || self==trace->base || self==trace->activity) &&
        !nargs && !strcmp(sig,"()Ljava/io/File;")) {
        const char *dir=!strcmp(method,"getFilesDir")?"/files":!strcmp(method,"getCacheDir")?"/cache":
            !strcmp(method,"getDataDir")?"":!strcmp(method,"getNoBackupFilesDir")?"/no_backup":NULL;
        if (!dir || !trace->package || strlen(trace->package)>180 || strchr(trace->package,'/')) return false;
        const char *roots[]={"/data","/data/user","/data/user/0"};
        for (unsigned i=0;i<3;i++) if (android_file_mode(runtime,roots[i],true)!=0040000) return false;
        snprintf(path,sizeof path,"/data/user/0/%.180s",trace->package);
        if (android_file_mode(runtime,path,true)!=0040000) return false;
        strcat(path,dir);
        if (android_file_mode(runtime,path,true)!=0040000) return false;
        out->l=file_object(vm,path);return out->l!=0;
    }
    if (java_streams(runtime,trace->log,vm,self,method,sig,args,nargs,out)) return true;
    if (strcmp(cls,"java/io/File")) return false;
    if (!strcmp(method,"<init>") && (nargs==1 || nargs==2)) {
        const char *parent=nargs==2 && args[0].l?(strstr(sig,"(Ljava/io/File;")?
            file_path(vm,args[0].l):dvm_string_utf8(vm,args[0].l)):"";
        const char *child=dvm_string_utf8(vm,args[nargs-1].l);
        struct dvm_object *o=dvm__obj(vm,self);
        if (!o || o->data || !child || !parent) return false;
        if (*parent && *child=='/') child++;
        int len=snprintf(path,sizeof path,"%s%s%s",parent,*parent && parent[strlen(parent)-1]!='/'?"/":"",child);
        if (len<0 || len>=(int)sizeof path) return false;
        o->data=strdup(path);return o->data!=NULL;
    }
    const char *s=file_path(vm,self);
    if (!s || nargs) return false;
    if (!strcmp(method,"getPath") || !strcmp(method,"toString")) {
        out->l=dvm_new_string(vm,s);return out->l!=0;
    }
    if (!strcmp(method,"isAbsolute")) {out->i=*s=='/';return true;}
    if (*s!='/') return false;
    if (!strcmp(method,"getCanonicalFile") || !strcmp(method,"getCanonicalPath")) {
        if (!android_canonical_path(runtime,s,path,sizeof path)) return false;
        out->l=!strcmp(method,"getCanonicalFile")?file_object(vm,path):dvm_new_string(vm,path);
        return out->l!=0;
    }
    const char *slash=strrchr(s,'/');
    if (!strcmp(method,"getName")) {out->l=dvm_new_string(vm,slash+1);return out->l!=0;}
    if (!strcmp(method,"getAbsolutePath")) {out->l=dvm_new_string(vm,s);return out->l!=0;}
    if (!strcmp(method,"getAbsoluteFile")) {out->l=self;return true;}
    if (!strcmp(method,"getParent") || !strcmp(method,"getParentFile")) {
        if (!strcmp(s,"/")) {out->l=0;return true;}
        strcpy(path,s);path[slash==s?1:slash-s]=0;
        out->l=!strcmp(method,"getParent")?dvm_new_string(vm,path):file_object(vm,path);return out->l!=0;
    }
    int mode=android_file_mode(runtime,s,false);
    if (mode<0) return false;
    if (!strcmp(method,"exists")) {out->i=mode!=0;return true;}
    if (!strcmp(method,"isFile")) {out->i=mode==0100000;return true;}
    if (!strcmp(method,"isDirectory")) {out->i=mode==0040000;return true;}
    if (!strcmp(method,"mkdir") || !strcmp(method,"mkdirs")) {
        if (mode) {out->i=0;return true;}
        if (!strcmp(method,"mkdirs")) {
            strcpy(path,s);
            for (char *p=path+1;*p;p++) if (*p=='/') {
                *p=0;
                if (android_file_mode(runtime,path,true)!=0040000) {out->i=0;return true;}
                *p='/';
            }
        }
        out->i=android_file_mode(runtime,s,true)==0040000;return true;
    }
    return false;
}
