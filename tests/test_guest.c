/* Compile the same private adapters as the startup probe, with synthetic inputs. */
#include "startup_probe.c"
#include <assert.h>

typedef union dvm_value Value;
static void test_adapters(AppJNI *jni)
{
    static BionicHeap heap;
    BionicBus bus={.heap=&heap};
    struct dvm *vm=jni->vm;
    jni->level=1;
    for (unsigned i=0;i<8;i++) {
        uint64_t r[8]={0,3};
        assert(app_jni(jni,&bus,175+i,r));
        r[1]=r[0];
        dvm_ref ref=jni->refs[r[1]].ref;
        size_t bytes=3*dvm__elem_width("ZBCSIJFD"[i]);
        assert(app_jni(jni,&bus,222,r));
        r[2]=r[0];
        unsigned char *p=bionic_heap_span(&heap,r[2],bytes);
        assert(p);
        memset(p,1,bytes);
        assert(!app_jni(jni,&bus,191+i,r));
        r[3]=1;
        assert(app_jni(jni,&bus,223,r) && !memcmp(p,dvm_array_data(vm,ref),bytes));
        p[bytes-1]=0;
        r[3]=2;
        assert(app_jni(jni,&bus,223,r) && !heap.used);
        assert(((unsigned char*)dvm_array_data(vm,ref))[bytes-1]==1);
        assert(!app_jni(jni,&bus,223,r));
    }
    app_pop(jni);
    bionic_heap_clear(&heap);
    struct startup_trace t={.jni=jni,.attached=true};
    t.base=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/Context"));
    Value out={0},a[3]={{0}};
    assert(android_context(&t,vm,"android/content/Context","getContentResolver",
        "()Landroid/content/ContentResolver;",t.base,NULL,0,&out));
    a[0]=out;a[1].l=dvm_new_string(vm,"android_id");
    for (int i=0;i<2;i++) {
        assert(android_context(&t,vm,"android/provider/Settings$Secure","getString",
            "(Landroid/content/ContentResolver;Ljava/lang/String;)Ljava/lang/String;",0,a,2,&out));
        assert(out.l==t.profile_id && strlen(dvm_string_utf8(vm,out.l))==16);
    }
    a[1].l=dvm_new_string(vm,"absent");a[2].i=12;
    assert(android_context(&t,vm,"android/provider/Settings$System","getInt",
        "(Landroid/content/ContentResolver;Ljava/lang/String;I)I",0,a,3,&out) && out.i==12);
    dvm_ref text=dvm_new_string(vm,"Aé");
    const unsigned char expected[][6]={{65,195,169},{65,63},{65,233},{254,255,0,65,0,233},{0,65,0,233},{65,0,233,0}};
    const unsigned lengths[]={3,2,2,6,4,4};
    for (int i=0;i<6;i++) {
        a[0].l=dvm_new_string(vm,encoding_names[i]);
        assert(charset_method(&t,vm,"forName","(Ljava/lang/String;)Ljava/nio/charset/Charset;",0,a,1,&out));
        dvm_ref bytes=charset_bytes(&t,vm,text,out.l);
        assert(bytes && dvm_array_length(vm,bytes)==lengths[i]);
        assert(!memcmp(dvm_array_data(vm,bytes),expected[i],lengths[i]));
    }
    assert(parse_integer(vm,dvm_new_string(vm,"-9223372036854775808"),10,true,&out) && out.j==INT64_MIN);
    assert(parse_integer(vm,dvm_new_string(vm,"2147483648"),10,false,&out) && dvm_exception(vm));
    dvm_clear_exception(vm);
    size_t before=vm->managed_bytes;
    dvm_ref bytes=dvm_new_array(vm,'B',"B",500);
    assert(bytes && vm->managed_bytes>=before+500);
    dvm__discard_temporary(vm,bytes);
    assert(vm->managed_bytes==before && !dvm_new_array(vm,'B',"B",DVM_MANAGED_LIMIT));
    puts("PASS JNI primitive array copies, profile settings, six charsets, integer bounds and memory quota");
}
static void test_bytes(AppJNI *jni)
{
    static BionicHeap heap;
    BionicBus bus={.heap=&heap};
    struct dvm *vm=jni->vm;
    const char *path="/data/user/0/example.test/files";
    size_t n=strlen(path);
    char symbol[128]="Java_",tiny[4]="";
    const char *part="my/app_1/Audio$A";
    assert(jni_name_part(symbol,sizeof symbol,part,strlen(part)));
    assert(!strcmp(symbol,"Java_my_app_11_Audio_00024A"));
    assert(!jni_name_part(tiny,sizeof tiny,part,strlen(part)));
    jni->level=1;
    uint64_t str=app_ref(jni,dvm_new_string(vm,path),1);
    uint64_t r[8]={0,str,api_id("java/lang/String","getBytes","()[B",false)};
    assert(app_jni(jni,&bus,35,r));
    uint64_t array=r[0];r[1]=array;r[2]=0;
    assert(app_jni(jni,&bus,171,r) && r[0]==n);
    assert(app_jni(jni,&bus,184,r));
    uint64_t ptr=r[0];
    char *data=bionic_heap_span(&heap,ptr,n);
    assert(data && !memcmp(data,path,n));
    data[0]='x';r[2]=ptr;r[3]=2;
    assert(app_jni(jni,&bus,192,r) && !heap.used);
    assert(!app_jni(jni,&bus,192,r));
    uint64_t target;
    assert(bionic_resize(&heap,0,n,&target) && target);
    r[2]=0;r[3]=n;r[4]=target;
    assert(app_jni(jni,&bus,200,r));
    assert(!memcmp(bionic_heap_span(&heap,target,n),path,n));
    r[2]=1;
    assert(!app_jni(jni,&bus,200,r));
    r[1]=str;r[2]=0;
    assert(app_jni(jni,&bus,169,r));
    assert(!strcmp(bionic_heap_span(&heap,r[0],n+1),path));
    r[2]=r[0];assert(app_jni(jni,&bus,170,r));
    assert(bionic_release(&heap,target));
    app_pop(jni);
    assert(!jni->refs[str].ref && !jni->refs[array].ref && !heap.used);
    bionic_heap_clear(&heap);
    puts("PASS JNI name encoding, UTF-8 ASCII path, byte array length, bounds, abort and release");
}

static void test_unicode(AppJNI *jni)
{
    static BionicHeap heap;
    BionicBus bus={.heap=&heap};
    struct dvm *vm=jni->vm;
    const uint16_t units[]={0x41,0,0xf1,0x20ac,0xd83c,0xdfa7};
    const uint8_t standard[]={65,0,0xc3,0xb1,0xe2,0x82,0xac,0xf0,0x9f,0x8e,0xa7};
    const uint8_t modified[]={65,0xc0,0x80,0xc3,0xb1,0xe2,0x82,0xac,0xed,0xa0,0xbc,0xed,0xbe,0xa7,0};
    uint64_t base,r[8]={0};
    assert(bionic_resize(&heap,0,128,&base) && base);
    unsigned char *buf=bionic_heap_span(&heap,base,128);
    memcpy(buf+1,units,sizeof units);
    jni->level=1;
    r[1]=base+1;r[2]=6;
    assert(app_jni(jni,&bus,163,r));
    uint64_t str=r[0];r[1]=str;r[2]=0;
    assert(app_jni(jni,&bus,164,r) && r[0]==6);
    assert(app_jni(jni,&bus,168,r) && r[0]==sizeof modified-1);
    r[2]=base;
    assert(app_jni(jni,&bus,165,r) && buf[0]==1);
    assert(!memcmp(bionic_heap_span(&heap,r[0],sizeof units),units,sizeof units));
    r[2]=r[0];
    assert(!app_jni(jni,&bus,170,r));
    assert(app_jni(jni,&bus,166,r));
    assert(!app_jni(jni,&bus,166,r));
    r[2]=0;
    assert(app_jni(jni,&bus,169,r));
    uint64_t ptr=r[0];
    assert(!memcmp(bionic_heap_span(&heap,ptr,sizeof modified),modified,sizeof modified));
    r[1]=ptr;
    assert(app_jni(jni,&bus,167,r));
    dvm_ref roundtrip=jni->refs[r[0]].ref;
    r[1]=str;r[2]=ptr;
    assert(app_jni(jni,&bus,170,r));
    r[2]=api_id("java/lang/String","getBytes","()[B",false);
    assert(app_jni(jni,&bus,36,r));
    struct dvm_object *bytes=dvm__obj(vm,jni->refs[r[0]].ref);
    assert(bytes && bytes->length==sizeof standard && !memcmp(bytes->data,standard,sizeof standard));
    r[2]=4;r[3]=2;r[4]=base+32;
    memset(buf+32,0xaa,8);
    assert(app_jni(jni,&bus,221,r) && !memcmp(buf+32,modified+8,6) && buf[38]==0xaa);
    assert(app_jni(jni,&bus,220,r) && !memcmp(buf+32,units+4,4));
    r[2]=5;
    assert(!app_jni(jni,&bus,220,r) && dvm_exception(vm));dvm_clear_exception(vm);
    r[1]=base+64;buf[64]=0xe2;buf[65]=0;
    assert(!app_jni(jni,&bus,167,r));
    struct startup_trace trace={0};
    Value out={0},args[2]={{.i=4},{.i=6}};
    assert(java_core(&trace,vm,"java/lang/String","length","()I",roundtrip,NULL,0,&out) && out.i==6);
    assert(java_core(&trace,vm,"java/lang/String","charAt","(I)C",roundtrip,args,1,&out) && out.i==0xd83c);
    assert(java_core(&trace,vm,"java/lang/String","substring","(II)Ljava/lang/String;",roundtrip,args,2,&out));
    bytes=dvm__obj(vm,java_utf8_array(vm,out.l));
    assert(bytes && bytes->length==4 && !memcmp(bytes->data,standard+7,4));
    assert(bionic_release(&heap,base) && !heap.used);
    app_pop(jni);bionic_heap_clear(&heap);
    puts("PASS JNI UTF-16, modified UTF-8, Android UTF-8, embedded NUL, surrogate pairs, regions and copy ownership");
}

static void *deny_host_memory(void *ctx,uint64_t p,size_t bytes,bool write)
{
    (void)ctx;(void)p;(void)bytes;(void)write;return NULL;
}
static uint64_t file_op(BionicBus *bus,const char *name,uint64_t a,uint64_t b,uint64_t c,uint64_t d)
{
    uint64_t op=bionic_lookup("libc.so","LIBC",name),value=0;
    assert(op && bionic_dispatch_args(bus,op,(uint64_t[]){a,b,c,d},4,&value));
    return value;
}
static void test_private_files(struct dvm *vm)
{
    AndroidRuntime *fs=android_create();
    dvm_ref ctx=dvm_new_object(vm,dvm_find_class_or_external(vm,"android/content/Context"));
    struct startup_trace t={.attached=true,.base=ctx,.package="example.test"};
    Value a[2]={{0},{0}},v={0};
    assert(ctx && fs);
#define CALL(obj,m,s,n) assert(java_files_runtime(fs,&t,vm,"java/io/File",m,s,obj,a,n,&v))
#define PATH(name) a[0].l=dvm_new_string(vm,name);CALL(ctx,"getFileStreamPath","(Ljava/lang/String;)Ljava/io/File;",1)
#define OUTPUT(name,mode) a[0].l=dvm_new_string(vm,name);a[1].i=mode;CALL(ctx,"openFileOutput","(Ljava/lang/String;I)Ljava/io/FileOutputStream;",2)
#define INPUT(name) a[0].l=dvm_new_string(vm,name);CALL(ctx,"openFileInput","(Ljava/lang/String;)Ljava/io/FileInputStream;",1)
    assert(android_app_dirs(fs,t.package));
    assert(!android_app_dirs(fs,"../escape"));
    assert(android_file_access(fs,"/data/data/example.test/files",7));
    PATH("state");dvm_ref target=v.l;
    assert(!strcmp(file_path(vm,target),"/data/user/0/example.test/files/state"));
    CALL(target,"createNewFile","()Z",0);assert(v.i);
    CALL(target,"createNewFile","()Z",0);assert(!v.i);
    OUTPUT("state",0);dvm_ref stream=v.l;
    a[0].i=12;CALL(stream,"write","(I)V",1);CALL(stream,"close","()V",0);
    INPUT("state");dvm_ref reader=v.l;
    PATH("tmp");dvm_ref temp=v.l;
    for (int i=0;i<2;i++) {
        OUTPUT("tmp",i?32768:0);stream=v.l;
        a[0].i=34+i;CALL(stream,"write","(I)V",1);CALL(stream,"close","()V",0);
    }
    CALL(ctx,"getFilesDir","()Ljava/io/File;",0);dvm_ref dir=v.l;
    CALL(dir,"delete","()Z",0);assert(!v.i);
    CALL(dir,"canWrite","()Z",0);assert(v.i);
    CALL(target,"canExecute","()Z",0);assert(!v.i);
    CALL(target,"list","()[Ljava/lang/String;",0);assert(!v.l);
    CALL(ctx,"fileList","()[Ljava/lang/String;",0);assert(dvm_array_length(vm,v.l)==2);
    CALL(dir,"listFiles","()[Ljava/io/File;",0);assert(dvm_array_length(vm,v.l)==2);
    dvm_ref *children=dvm_array_data(vm,v.l);
    assert(!strcmp(file_path(vm,children[0]),file_path(vm,target)));
    assert(!strcmp(file_path(vm,children[1]),file_path(vm,temp)));
    assert(android_file_length(fs,"/data/data/example.test/files/tmp")==2);
    assert(!android_file_access(fs,"/data/data/second.test/files",4));
    a[0].l=dvm_new_string(vm,"example.db");
    CALL(ctx,"getDatabasePath","(Ljava/lang/String;)Ljava/io/File;",1);
    assert(!strcmp(file_path(vm,v.l),"/data/user/0/example.test/databases/example.db"));
    a[0].l=dir;CALL(temp,"renameTo","(Ljava/io/File;)Z",1);assert(!v.i);
    a[0].l=target;CALL(temp,"renameTo","(Ljava/io/File;)Z",1);assert(v.i);
    CALL(temp,"exists","()Z",0);assert(!v.i);
    CALL(target,"length","()J",0);assert(v.j==2);
    CALL(reader,"read","()I",0);assert(v.i==12);CALL(reader,"close","()V",0);
    INPUT("state");reader=v.l;
    CALL(reader,"read","()I",0);assert(v.i==34);
    CALL(reader,"read","()I",0);assert(v.i==35);
    CALL(reader,"close","()V",0);
    t.package="second.test";
    PATH("state");dvm_ref second=v.l;
    CALL(second,"exists","()Z",0);assert(!v.i);
    t.package="example.test";
    a[0].l=dvm_new_string(vm,"state");CALL(ctx,"deleteFile","(Ljava/lang/String;)Z",1);assert(v.i);
    CALL(dir,"delete","()Z",0);assert(v.i && !dvm_exception(vm));
    OUTPUT("../state",0);assert(dvm_exception(vm));dvm_clear_exception(vm);
    a[0].l=dvm_new_string(vm,"media");a[1].i=0;
    CALL(ctx,"getDir","(Ljava/lang/String;I)Ljava/io/File;",2);
    assert(!strcmp(file_path(vm,v.l),"/data/user/0/example.test/app_media"));
#undef CALL
#undef PATH
#undef INPUT
#undef OUTPUT
    android_destroy(fs);
    puts("PASS private directory aliases, permissions, listings and database paths");
    puts("PASS private Context streams, package isolation, file replacement, retained readers and invalid names");
}

static void test_java_files(AppJNI *jni)
{
    static BionicHeap heap;
    BionicBus bus={.heap=&heap,.memory=deny_host_memory,.runtime=android_create()};
    assert(bus.runtime);
    struct dvm *vm=jni->vm;
    const char *path="/tmp/m\xc3\xbasica-\xf0\x9f\x8e\xa7";
    jni->level=1;
    assert(android_file_mode(bus.runtime,path,true)==0040000);
    uint64_t r[8]={0,app_ref(jni,dvm_new_string(vm,path),1),
        api_id("java/lang/String","getBytes","()[B",false)};
    assert(app_jni(jni,&bus,35,r));
    r[1]=r[0];r[2]=0;
    assert(app_jni(jni,&bus,171,r) && r[0]==strlen(path));
    uint64_t base;
    assert(bionic_resize(&heap,0,512,&base) && base);
    char *buf=bionic_heap_span(&heap,base,512);
    r[3]=r[0];r[4]=base;
    assert(app_jni(jni,&bus,200,r));
    buf[strlen(path)]=0;
    assert(!strcmp(path,buf));
    assert(!file_op(&bus,"stat",base,base+256,0,0));
    strcat(buf,"/probe");
    strcpy(buf+100,"w+");strcpy(buf+112,"guest-check");
    uint64_t file=file_op(&bus,"fopen",base,base+100,0,0);
    assert(file && file_op(&bus,"fwrite",base+112,1,11,file)==11);
    assert(!file_op(&bus,"fseek",file,0,0,0));
    assert(file_op(&bus,"fread",base+128,1,11,file)==11 && !memcmp(buf+112,buf+128,11));
    assert(!file_op(&bus,"fclose",file,0,0,0));
    dvm_ref in=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/io/FileInputStream"));
    dvm_ref out=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/io/FileOutputStream"));
    dvm_ref bytes=dvm_new_array(vm,'B',"B",16);
    Value a[3]={{.l=file_object(vm,buf)},{.i=1},{.i=0}},v={0};
#define STREAM(obj,method,sig,n) assert(java_streams(bus.runtime,NULL,vm,obj,method,sig,a,n,&v))
    STREAM(in,"<init>","(Ljava/io/File;)V",1);
    a[0].l=dvm_new_string(vm,buf);
    STREAM(out,"<init>","(Ljava/lang/String;Z)V",2);
    assert(!dvm_exception(vm));
    a[0].i=255;
    STREAM(out,"write","(I)V",1);
    STREAM(in,"available","()I",0);assert(v.i==12);
    a[0].l=bytes;a[1].i=2;a[2].i=11;
    STREAM(in,"read","([BII)I",3);
    assert(v.i==11 && !memcmp((char *)dvm_array_data(vm,bytes)+2,"guest-check",11));
    STREAM(out,"write","([BII)V",3);
    a[2].i=INT32_MAX;
    STREAM(out,"write","([BII)V",3);
    assert(dvm_exception(vm));dvm_clear_exception(vm);
    STREAM(out,"close","()V",0);
    STREAM(in,"read","()I",0);assert(v.i==255);
    a[0].j=6;
    STREAM(in,"skip","(J)J",1);assert(v.j==6);
    assert(!file_op(&bus,"remove",base,0,0,0));
    a[0].l=bytes;
    STREAM(in,"read","([B)I",1);
    assert(v.i==5 && !memcmp(dvm_array_data(vm,bytes),"check",5));
    STREAM(in,"read","()I",0);assert(v.i==-1);
    a[1].i=16;a[2].i=0;
    STREAM(in,"read","([BII)I",3);assert(!v.i);
    STREAM(in,"close","()V",0);STREAM(in,"close","()V",0);
    assert(!dvm_exception(vm));
    STREAM(in,"read","()I",0);assert(dvm_exception(vm));dvm_clear_exception(vm);
    a[0].l=dvm_new_string(vm,buf);
    STREAM(in,"<init>","(Ljava/lang/String;)V",1);
    assert(dvm_exception(vm));dvm_clear_exception(vm);
    STREAM(out,"<init>","(Ljava/lang/String;)V",1);
    a[0].i=42;STREAM(out,"write","(I)V",1);STREAM(out,"close","()V",0);
    strcpy(buf+100,"r");
    file=file_op(&bus,"fopen",base,base+100,0,0);
    assert(file && file_op(&bus,"fread",base+128,1,2,file)==1 && buf[128]==42);
    assert(!file_op(&bus,"fclose",file,0,0,0));
    a[0].l=dvm_new_string(vm,buf);
    STREAM(out,"<init>","(Ljava/lang/String;)V",1);STREAM(out,"close","()V",0);
    STREAM(in,"<init>","(Ljava/lang/String;)V",1);
    STREAM(in,"read","()I",0);assert(v.i==-1 && !dvm_exception(vm));
    STREAM(in,"close","()V",0);
#undef STREAM
    puts("PASS shared Java/Bionic streams, append, slices, bounds, skip, unlink, EOF, close and truncation");
    assert(!file_op(&bus,"remove",base,0,0,0));
    assert(!android_file_mode(bus.runtime,buf,false));
    assert(bionic_release(&heap,base) && !heap.used);
    app_pop(jni);android_destroy(bus.runtime);
    puts("PASS synthetic Unicode path from Java to JNI and Bionic stat, write, read and removal");
}

static void test_prefs(struct dvm *vm)
{
    struct startup_trace t={.attached=true,.application=dvm_new_string(vm,"app")};
    const char *p="android/content/SharedPreferences",*e="android/content/SharedPreferences$Editor";
    Value a[2]={{.l=dvm_new_string(vm,"example")},{.i=0}},r={0};
    assert(prefs(&t,vm,"android/content/Context","getSharedPreferences",t.application,a,2,&r));
    dvm_ref store=r.l;
    assert(prefs(&t,vm,p,"edit",store,NULL,0,&r));
    dvm_ref edit=r.l;
    a[0].l=dvm_new_string(vm,"n");a[1].i=123;
    assert(prefs(&t,vm,e,"putInt",edit,a,2,&r));
    a[1].i=-1;
    assert(prefs(&t,vm,p,"getInt",store,a,2,&r) && r.i==-1);
    assert(prefs(&t,vm,e,"apply",edit,NULL,0,&r));
    assert(prefs(&t,vm,p,"getInt",store,a,2,&r) && r.i==123);
    assert(prefs(&t,vm,p,"getAll",store,NULL,0,&r));
    assert(((MiniMap*)dvm__obj(vm,r.l)->data)->count==1);
    assert(prefs(&t,vm,e,"remove",edit,a,1,&r));
    assert(prefs(&t,vm,e,"apply",edit,NULL,0,&r));
    assert(prefs(&t,vm,p,"contains",store,a,1,&r) && !r.i);
    puts("PASS preferences isolation, defaults, staged edits, snapshots and removal");
}
static void test_thread(struct dvm *vm)
{
    struct startup_trace t={0};
    Value out={0},arg={0};
    const char *cls="java/lang/ThreadLocal";
    dvm_ref slot=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
    assert(java_util(vm,cls,"<init>","()V",slot,NULL,0,&out));
    arg.l=dvm_new_string(vm,"main");
    assert(java_util(vm,cls,"set","(Ljava/lang/Object;)V",slot,&arg,1,&out));
    assert(java_threads(&t,vm,"java/lang/Thread","currentThread",0,NULL,0,&out));
    assert(out.l && out.l==vm->main_thread);
    dvm_ref worker=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/Thread"));
    assert(thread_init(vm,worker,false));
    vm->cur_thread=worker;
    assert(java_util(vm,cls,"get","()Ljava/lang/Object;",slot,NULL,0,&out) && out.l==0);
    vm->cur_thread=0;
    assert(java_util(vm,cls,"get","()Ljava/lang/Object;",slot,NULL,0,&out) && out.l==arg.l);
    puts("PASS thread identity and ThreadLocal isolation");
}
static void test_reflection(struct dvm *vm)
{
    struct dvm_class *owner=dvm_find_class_or_external(vm,"sun/misc/Unsafe");
    dvm_ref cls=dvm_class_object(vm,owner);
    Value a[4]={{0}},out={0};
#define REFLECT(receiver,method,n) assert(java_reflect(vm,"java/lang/Class",method,receiver,a,n,&out))
    a[0].l=dvm_new_string(vm,"absent");
    REFLECT(cls,"getDeclaredField",1);
    assert(dvm_exception(vm));dvm_clear_exception(vm);
    REFLECT(cls,"getDeclaredFields",0);
    assert(dvm_array_length(vm,out.l)==1);
    dvm_ref field=*(dvm_ref *)dvm_array_data(vm,out.l);
    REFLECT(field,"getType",0);assert(out.l==cls);
    a[0].i=1;
    REFLECT(field,"setAccessible",1);
    a[0].l=0;
    REFLECT(field,"get",1);
    assert(out.l && dvm_object_class(vm,out.l)==owner);
    dvm_ref instance=out.l;
    a[0].l=field;
    REFLECT(instance,"objectFieldOffset",1);
    assert(dvm_exception(vm));dvm_clear_exception(vm);
    struct dvm_class *mock=dvm_find_class_or_external(vm,"example/Counter");
    mock->ifields=calloc(1,sizeof *mock->ifields);assert(mock->ifields);
    *mock->ifields=(struct dvm_field){.cls=mock,.kind='I',.name="counter",.type="I",.width=1};
    mock->nifields=mock->islots=1;
    a[0].l=reflect_field(vm,mock->ifields);
    REFLECT(instance,"objectFieldOffset",1);
    a[1].j=out.j;a[0].l=dvm_new_object(vm,mock);a[2].i=0;a[3].i=11;
    REFLECT(instance,"compareAndSwapInt",4);assert(out.i);
    REFLECT(instance,"compareAndSwapInt",4);assert(!out.i);
    REFLECT(instance,"getIntVolatile",2);assert(out.i==11);
    assert(!guest_atomic(vm,"getLongVolatile",a,2,&out));
    ++a[1].j;
    assert(!guest_atomic(vm,"getIntVolatile",a,2,&out));
    assert(!dvm_exception(vm));
#undef REFLECT
    puts("PASS reflection, class fields, typed guest CAS, invalid offsets and type mismatch");
}
static bool verify_frame(const uint8_t *rgba,unsigned w,unsigned h,void *context)
{
    assert(w==1280 && h==720);
    assert(!memcmp(rgba,"\x20\xd0\x90\xff",4));
    assert(!memcmp(rgba+w*8*4,"\xff\xff\xff\xff",4));
    assert(!memcmp(rgba+w*48*4,"\x10\x20\x40\xff",4));
    ++*(int *)context;
    return *(int *)context==2;
}
static void test_activity(const char *dex,const char *app)
{
    struct startup_trace t={.log=stderr};
    struct dvm_hooks hooks={.user=&t,.call_external=report_external,.get_external_static=java_static};
    struct dvm *vm=dvm_create(&hooks);assert(vm);
    t.jni=calloc(1,sizeof *t.jni);assert(t.jni);t.jni->vm=vm;
    assert(dvm_add_dex(vm,app) && dvm_add_dex(vm,dex));
    LaunchInfo launch={.package="probe.test",.application="probe/Application",.activity="probe/Window"};
    assert(!strcmp(run_activity(vm,&t,&launch),"blocked_application"));
    assert(!t.activity && !t.window);
    struct dvm_class *application=dvm_find_class(vm,launch.application);
    assert(application && dvm_init_class(vm,application));
    const char *result=run_application(vm,&t,application,&launch);
    assert(t.initialized && t.attached && t.created && t.super_created);
    fprintf(stderr,"view_test=%s\n",result);
    assert(t.activity_created && t.activity_super && t.window && t.window->count==3 && !t.external_calls);
    t.log=NULL;
    int submitted=0;
    assert(!submit_activity(&t,NULL,NULL));
    assert(!submit_activity(&t,verify_frame,&submitted) && submitted==1);
    assert(submit_activity(&t,verify_frame,&submitted) && submitted==2);
    GuestWindow *w=t.window;
    uint8_t small[48][256];
    memset(small,0x55,sizeof small);
    assert(!window_draw(w,*small,60,48,239));
    assert(window_draw(w,*small,60,48,256));
    for (unsigned y=0;y<48;y++)
        for (unsigned x=240;x<256;x++) assert(small[y][x]==0x55);
    GuestView *root=&w->nodes[w->root],*bar=&w->nodes[root->first];
    bar->visibility=4;
    assert(window_draw(w,*small,60,48,256) && small[0][0]==16 && small[8][0]==255);
    bar->visibility=8;
    assert(window_draw(w,*small,60,48,256) && small[0][0]==255);
    bar->visibility=0;bar->background=0x80000000;
    assert(window_draw(w,*small,60,48,256) && small[0][0]==8);
    Value a={.l=bar->ref},out={0};
    assert(!android_views(&t,vm,"android/view/ViewGroup","addView","(Landroid/view/View;)V",root->ref,&a,1,&out));
    root->visibility=8;
    assert(!submit_activity(&t,verify_frame,&submitted) && submitted==2);
    free(w);dvm_destroy(vm);free(t.jni);
    puts("PASS synthetic DEX Application and Activity, setContentView, layout, text, clipping, alpha and frame submission gates");
}
#include "providers.inc"
int main(int argc,char **argv)
{
    struct dvm_hooks hooks={0};
    struct dvm *vm=dvm_create(&hooks);assert(vm);
    AppJNI *jni=calloc(1,sizeof *jni);assert(jni);jni->vm=vm;
    test_bytes(jni);test_unicode(jni);test_java_files(jni);test_private_files(jni->vm);
    test_prefs(vm);
    test_thread(vm);
    test_adapters(jni);
    test_reflection(vm);
    test_providers(vm);
    assert(argc==3);test_activity(argv[1],argv[2]);
    free(jni);dvm_destroy(vm);
}
