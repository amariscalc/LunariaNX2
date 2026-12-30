static bool java_streams(AndroidRuntime *runtime,FILE *log,struct dvm *vm,dvm_ref self,
    const char *method,const char *sig,const union dvm_value *args,int nargs,union dvm_value *out)
{
    struct dvm_object *o=dvm__obj(vm,self);
    if (!o || !o->cls) return false;
    bool output=!strcmp(o->cls->name,"java/io/FileOutputStream");
    if (!output && strcmp(o->cls->name,"java/io/FileInputStream")) return false;
    if (!strcmp(method,"<init>")) {
        bool flag=output && nargs==2;
        if (o->data || (!flag && nargs!=1)) return false;
        bool file=!strcmp(sig,flag?"(Ljava/io/File;Z)V":"(Ljava/io/File;)V");
        if (!file && strcmp(sig,flag?"(Ljava/lang/String;Z)V":"(Ljava/lang/String;)V")) return false;
        if (!args[0].l) goto null_arg;
        const char *path=file?file_path(vm,args[0].l):dvm_string_utf8(vm,args[0].l);
        if (!path) return false;
        o->data=android_stream_open(runtime,path,output,flag && args[1].i);
        if (!o->data) {
            int mode=android_file_mode(runtime,path,false);
            if (log) fprintf(log,"guest_open=%s thread=%s\n",mode==0040000?"directory":mode?"invalid":"missing",
                             dvm__logical_main_thread(vm)?"main":"worker");
            dvm__throw(vm,"java/io/FileNotFoundException","%s",path);
        } else o->data_destroy=android_stream_close;
        return true;
    }
    AndroidStream *st=o->data;
    if (!strcmp(method,"close") && !strcmp(sig,"()V")) {
        android_stream_close(st);o->data=NULL;o->data_destroy=NULL;return true;
    }
    if (!strcmp(method,"flush") && output && !strcmp(sig,"()V")) return true;
    if (!output && !strcmp(method,"available") && !strcmp(sig,"()I")) {
        if (!st) goto io_error;
        out->i=android_stream_available(st);return true;
    }
    if (!output && !strcmp(method,"skip") && nargs==1 && !strcmp(sig,"(J)J")) {
        if (!st) goto io_error;
        size_t left=android_stream_available(st);
        size_t n=args[0].j<=0?0:(uint64_t)args[0].j>left?left:(size_t)args[0].j;
        android_stream_read(st,NULL,n);out->j=n;return true;
    }
    if (strcmp(method,output?"write":"read")) return false;
    unsigned char byte=0,*data=&byte;
    int count=1;
    bool single=!strcmp(sig,output?"(I)V":"()I");
    if (single) {
        if (nargs!=(int)output) return false;
        if (output) byte=(unsigned char)args[0].i;
    } else {
        bool slice=nargs==3 && !strcmp(sig,output?"([BII)V":"([BII)I");
        if (!slice && (nargs!=1 || strcmp(sig,output?"([B)V":"([B)I"))) return false;
        if (!args[0].l) goto null_arg;
        struct dvm_object *array=dvm__obj(vm,args[0].l);
        if (!array || array->elem_kind!='B') return false;
        int offset=slice?args[1].i:0,len=array->length;
        count=slice?args[2].i:len;
        if (offset<0 || count<0 || offset>len || count>len-offset) {
            dvm__throw(vm,"java/lang/IndexOutOfBoundsException","invalid byte range");return true;
        }
        if (!count) {out->i=0;return true;}
        data=(unsigned char *)dvm_array_data(vm,args[0].l)+offset;
    }
    if (!st) goto io_error;
    if (output) {
        if (!android_stream_write(st,data,count)) goto io_error;
    } else {
        int n=android_stream_read(st,data,count);
        out->i=single && n==1?byte:n;
    }
    return true;
null_arg:
    dvm__throw(vm,"java/lang/NullPointerException","null stream argument");return true;
io_error:
    dvm__throw(vm,"java/io/IOException","stream closed or virtual write failed");return true;
}
