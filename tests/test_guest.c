/* Compile the same private adapters as the startup probe, with synthetic inputs. */
#include "startup_probe.c"
#include <assert.h>

typedef union dvm_value Value;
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
int main(void)
{
    struct dvm_hooks hooks={0};
    struct dvm *vm=dvm_create(&hooks);assert(vm);
    AppJNI *jni=calloc(1,sizeof *jni);assert(jni);jni->vm=vm;
    test_bytes(jni);test_unicode(jni);test_java_files(jni);
    test_prefs(vm);
    test_thread(vm);
    free(jni);dvm_destroy(vm);
}
