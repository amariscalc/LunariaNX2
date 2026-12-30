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
static bool file_listing(AndroidRuntime *s,struct dvm *vm,const char *path,bool files,union dvm_value *out)
{
    int count=android_file_children(s,path,NULL,0);
    out->l=0;
    if (count<0) return true;
    const char **names=count?calloc(count,sizeof *names):NULL;
    if (count && !names) return false;
    bool ok=android_file_children(s,path,names,count)==count;
    if (ok) out->l=dvm_new_array(vm,'L',files?"Ljava/io/File;":"Ljava/lang/String;",count);
    ok=out->l!=0;
    dvm_ref *refs=ok?dvm_array_data(vm,out->l):NULL;
    for (int i=0;ok && i<count;i++) {
        if (files) {
            char full[256];
            int len=snprintf(full,sizeof full,"%s%s%s",path,path[strlen(path)-1]=='/'?"":"/",names[i]);
            if (len<0 || len>=(int)sizeof full) {ok=false;break;}
            refs[i]=file_object(vm,full);
        } else refs[i]=dvm_new_string(vm,names[i]);
        ok=refs[i]!=0;
    }
    free(names);return ok;
}
#include "java_streams.inc"
static bool java_files_runtime(AndroidRuntime *runtime,struct startup_trace *trace,struct dvm *vm,const char *cls,
    const char *method,const char *sig,dvm_ref self,const union dvm_value *args,int nargs,
    union dvm_value *out)
{
    if (!self || !runtime) return false;
    char path[256];
    if (trace->attached && (self==trace->application || self==trace->base || self==trace->activity)) {
        const char *dir=NULL,*name=NULL;
        bool input=nargs==1 && !strcmp(method,"openFileInput") && !strcmp(sig,"(Ljava/lang/String;)Ljava/io/FileInputStream;");
        bool output=nargs==2 && !strcmp(method,"openFileOutput") && !strcmp(sig,"(Ljava/lang/String;I)Ljava/io/FileOutputStream;");
        bool remove=nargs==1 && !strcmp(method,"deleteFile") && !strcmp(sig,"(Ljava/lang/String;)Z");
        bool named=nargs==2 && !strcmp(method,"getDir") && !strcmp(sig,"(Ljava/lang/String;I)Ljava/io/File;");
        bool stream_path=nargs==1 && !strcmp(method,"getFileStreamPath") && !strcmp(sig,"(Ljava/lang/String;)Ljava/io/File;");
        bool database=nargs==1 && !strcmp(method,"getDatabasePath") && !strcmp(sig,"(Ljava/lang/String;)Ljava/io/File;");
        bool list=!nargs && !strcmp(sig,"()[Ljava/lang/String;") && !strcmp(method,"fileList");
        if (list) dir="/files";
        else if (input || output || remove || stream_path || named || database) {
            if (!args[0].l) {
                dvm__throw(vm,"java/lang/NullPointerException","null file name");return true;
            }
            name=dvm_string_utf8(vm,args[0].l);
            if (!name) return false;
            if (!*name || strchr(name,'/') || !strcmp(name,".") || !strcmp(name,"..")) {
                dvm__throw(vm,"java/lang/IllegalArgumentException","invalid private file name");return true;
            }
            if ((output || named) && args[1].i && !(output && args[1].i==32768)) return false;
            dir=named?"/app_":database?"/databases":"/files";
        } else if (!nargs && !strcmp(sig,"()Ljava/io/File;")) {
            dir=!strcmp(method,"getFilesDir")?"/files":!strcmp(method,"getCacheDir")?"/cache":
                !strcmp(method,"getCodeCacheDir")?"/code_cache":!strcmp(method,"getDataDir")?"":
                !strcmp(method,"getNoBackupFilesDir")?"/no_backup":NULL;
        }
        const char *pkg=trace->package;
        if (!dir || !pkg || !*pkg || strlen(pkg)>180 || strchr(pkg,'/') ||
            !strcmp(pkg,".") || !strcmp(pkg,"..")) return false;
        const char *roots[]={"/data","/data/user","/data/user/0"};
        for (unsigned i=0;i<3;i++) if (android_file_mode(runtime,roots[i],true)!=0040000) return false;
        snprintf(path,sizeof path,"/data/user/0/%.180s",pkg);
        if (android_file_mode(runtime,path,true)!=0040000) return false;
        strcat(path,dir);
        if (!named && android_file_mode(runtime,path,true)!=0040000) return false;
        if (list) return file_listing(runtime,vm,path,false,out);
        if (name) {
            if (strlen(path)+strlen(name)+(named?0:1)>=sizeof path) {
                dvm__throw(vm,"java/lang/IllegalArgumentException","private path too long");return true;
            }
            if (!named) strcat(path,"/");
            strcat(path,name);
        }
        if (named && android_file_mode(runtime,path,true)!=0040000) return false;
        if (remove) {out->i=android_file_delete(runtime,path);return true;}
        if (input || output) {
            union dvm_value init[2]={{.l=file_object(vm,path)},{.i=output && args[1].i!=0}};
            if (!init[0].l) return false;
            const char *type=output?"java/io/FileOutputStream":"java/io/FileInputStream";
            dvm_ref stream=dvm_new_object(vm,dvm_find_class_or_external(vm,type));
            if (!stream || !java_streams(runtime,trace->log,vm,stream,"<init>",
                output?"(Ljava/io/File;Z)V":"(Ljava/io/File;)V",init,output?2:1,out)) return false;
            out->l=dvm_exception(vm)?0:stream;
            return true;
        }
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
    if (!s) return false;
    if (nargs==1 && !strcmp(method,"renameTo") && !strcmp(sig,"(Ljava/io/File;)Z")) {
        if (!args[0].l) dvm__throw(vm,"java/lang/NullPointerException","null destination");
        else out->i=android_file_rename(runtime,s,file_path(vm,args[0].l));
        return true;
    }
    if (nargs) return false;
    if (!strcmp(method,"length") && !strcmp(sig,"()J")) {out->j=android_file_length(runtime,s);return true;}
    if (!strcmp(method,"delete") && !strcmp(sig,"()Z")) {out->i=android_file_delete(runtime,s);return true;}
    if (!strcmp(method,"createNewFile") && !strcmp(sig,"()Z")) {
        out->i=android_file_create(runtime,s);
        if (out->i<0) dvm__throw(vm,"java/io/IOException","cannot create virtual file");
        return true;
    }
    if (!strcmp(method,"getPath") || !strcmp(method,"toString")) {
        out->l=dvm_new_string(vm,s);return out->l!=0;
    }
    if (!strcmp(method,"isAbsolute")) {out->i=*s=='/';return true;}
    if (*s!='/') return false;
    if (!strcmp(method,"list") && !strcmp(sig,"()[Ljava/lang/String;")) return file_listing(runtime,vm,s,false,out);
    if (!strcmp(method,"listFiles") && !strcmp(sig,"()[Ljava/io/File;")) return file_listing(runtime,vm,s,true,out);
    if (!strcmp(sig,"()Z")) {
        unsigned access_mode=!strcmp(method,"canRead")?4:!strcmp(method,"canWrite")?2:!strcmp(method,"canExecute")?1:0;
        if (access_mode) {out->i=android_file_access(runtime,s,access_mode);return true;}
    }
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

static bool java_files(struct startup_trace *trace,struct dvm *vm,const char *cls,
    const char *method,const char *sig,dvm_ref self,const union dvm_value *args,int nargs,
    union dvm_value *out)
{
    return self && trace->cxx && java_files_runtime(ndk_runtime(trace->cxx),trace,vm,cls,
        method,sig,self,args,nargs,out);
}
