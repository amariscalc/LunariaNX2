static void test_providers(struct dvm *vm)
{
    LaunchInfo l={.package="test.pkg",.application="test/App",.version="1",.version_code=1,
        .provider_count=1,.metadata_count=1,
        .providers={{.name="test/Initializer",.authority="test.pkg.startup",.count=1,.enabled=true}},
        .metadata={{.key="test.Init",.value="androidx.startup",.type=3}}};
    struct startup_trace t={.launch=&l,.package=l.package,.provider_mode="all",.attached=true};
    assert(provider_info(&t,vm,0));
    Value out={0},args[2]={{.l=dvm_new_string(vm,"test.Init")},{.l=dvm_new_string(vm,"fallback")}};
    assert(provider_api(&t,vm,"android/os/BaseBundle","getString",
        "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",t.providers[0].bundle,args,2,&out));
    assert(!strcmp(dvm_string_utf8(vm,out.l),"androidx.startup"));
    args[0].l=dvm_new_string(vm,"absent");
    assert(provider_api(&t,vm,"android/os/BaseBundle","getString",
        "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",t.providers[0].bundle,args,2,&out));
    assert(out.l==args[1].l);
    assert(provider_api(&t,vm,"android/os/Bundle","keySet","()Ljava/util/Set;",t.providers[0].bundle,NULL,0,&out));
    assert(guest_list(vm,out.l)->count==1);
    dvm_ref keys=out.l;
    Value key={.l=keys};
    assert(java_lists(vm,"java/util/Collections","unmodifiableSet","(Ljava/util/Set;)Ljava/util/Set;",0,&key,1,&out));
    dvm_ref view=out.l;
    Value nested={.l=view};
    assert(java_lists(vm,"java/util/Collections","unmodifiableSet","(Ljava/util/Set;)Ljava/util/Set;",0,&nested,1,&out) && out.l==view);
    assert(list_add(vm,guest_list(vm,keys),args[0].l,&out));
    assert(java_lists(vm,"java/util/Set","size","()I",view,NULL,0,&out) && out.i==2);
    assert(java_lists(vm,"java/util/Set","iterator","()Ljava/util/Iterator;",keys,NULL,0,&out));
    dvm_ref it=out.l;
    assert(java_lists(vm,"java/util/Iterator","next","()Ljava/lang/Object;",it,NULL,0,&out));
    assert(java_lists(vm,"java/util/Iterator","remove","()V",it,NULL,0,&out));
    assert(guest_list(vm,keys)->count==1 && !dvm_exception(vm));
    assert(!install_providers(&t,vm) && !t.oncreate && !t.providers[0].installed);
    assert(android_looper(vm,"android/os/SystemClock","elapsedRealtime","()J",0,NULL,0,&out));
    assert(out.j>=0);
    args[0].l=dvm_new_string(vm,";");
    assert(java_core(&t,vm,"java/lang/String","split","(Ljava/lang/String;)[Ljava/lang/String;",
                     dvm_new_string(vm,"one;;two;"),args,1,&out));
    assert(dvm__obj(vm,out.l)->length==3);
    args[0].l=dvm_new_string(vm,"\\$\\{(.*?)\\}");
    assert(java_pattern(vm,"java/util/regex/Pattern","compile",0,args,1,&out));
    args[0].l=dvm_new_string(vm,"a${x}${y}");
    assert(java_pattern(vm,"java/util/regex/Pattern","matcher",out.l,args,1,&out));
    dvm_ref matcher=out.l;
    assert(java_pattern(vm,"java/util/regex/Matcher","find",matcher,NULL,0,&out) && out.i);
    args[0].i=1;
    assert(java_pattern(vm,"java/util/regex/Matcher","group",matcher,args,1,&out));
    assert(!strcmp(dvm_string_utf8(vm,out.l),"x"));
    unsigned id=0;
    uint8_t bytes[64]={2,0,12,0,64};
    AppFile f={.data=bytes,.length=sizeof bytes};
    const char *value=NULL;
    for (unsigned n=0;n<=sizeof bytes;n++) {
        f.length=n;assert(!res_lookup(&f,&id,"test",&value));
    }
    puts("PASS provider metadata, missing provider gate, elapsed time, literal split, pattern and invalid resource table");
}
