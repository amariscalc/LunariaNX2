#include "manifest.h"
#include "window.h"
#include "dvm/dvm_internal.h"
#include "android_elf.h"
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <unistd.h>
#endif
#include <time.h>
#include <stdio.h>
#include <string.h>

#include "probe_root.h"
#include "ndk_image.h"
#define MASK UINT64_C(0x1122334455667788)

#include "jni_dalvik.inc"

static bool lookup_native_static(void *ctx,const char *name,const char *sig)
{
    struct jni_scope *scope=ctx;
    return lookup_static(ctx,name,sig) && (scope->method->access & 0x100);
}

static bool invoke_static_long(void *ctx,uint64_t *out)
{
    struct jni_scope *scope=ctx;
    union dvm_value value={0};
    if (!scope->method || !dvm_call(scope->vm,scope->method,0,NULL,0,&value)) return false;
    ++scope->calls;
    *out=(uint64_t)value.j;
    return true;
}

static bool call_native(void *user, struct dvm *vm, const char *cls,
                        const char *method, const char *sig, bool is_static,
                        dvm_ref self, const union dvm_value *args, int nargs,
                        union dvm_value *out)
{
    (void)vm;
    (void)self;
    GuestRegistration **slot=user;
    uint64_t value=0;
    if (!is_static || nargs!=1 || !args || !slot ||
        !ndk_invoke_long(*slot,cls,method,sig,(uint64_t)args[0].j,&value)) return false;
    out->j=(int64_t)value;
    return true;
}

bool probe_native(uint64_t *actual)
{
    GuestRegistration *registry=NULL;
    struct dvm_hooks hooks = {.user=&registry,.call_native = call_native};
    struct dvm *vm = dvm_create(&hooks);
    if (!vm) return false;
    dvm_set_step_limit(vm, 10000);
    union dvm_value result = {0};
    bool ok = false;
    if (dvm_add_dex(vm, ROOT "execute.dex")) {
        struct dvm_class *cls = dvm_find_class(vm,"probe/Run");
        struct dvm_method *method = cls ? dvm_find_method(vm,cls,"callNative","()J") : NULL;
        struct jni_scope scope={.vm=vm};
        JniIntBridge bridge={.context=&scope,.find=lookup_class,.resolve=lookup_native_static};
        registry=ndk_register_fixture(&bridge);
        ok = registry && method && dvm_call(vm,method,0,NULL,0,&result);
        uint64_t nested=0;
        bridge.resolve=lookup_static;
        bridge.invoke_long=invoke_static_long;
        ok = ok && ndk_roundtrip(registry,&bridge,&nested) && scope.calls==1 &&
             nested==(uint64_t)result.j;
        ndk_unregister_fixture(registry);
        registry=NULL;
    }
    *actual = (uint64_t)result.j;
    dvm_destroy(vm);
    return ok && *actual == (UINT64_C(0x0123456789abcdef) ^ MASK);
}

bool probe_elf(const char *path, FILE *log);

#include <stdlib.h>
#include "app_jni.inc"
typedef struct {
    struct dvm_class *cls;
    dvm_ref ref,info,bundle;
    bool attached,returned,installed;
} ProviderState;
struct startup_trace {
    ProviderState providers[MAX_PROVIDERS];
    dvm_ref service_info[MAX_SERVICES],service_bundle[MAX_SERVICES];
    dvm_ref callbacks[2][32];unsigned callback_count[2];
    const char *provider_mode;
    AppFile *arsc;dvm_ref res,user_manager;
    BootControl *control;
    GuestWindow *window;
    bool activity_initialized,activity_super;
    AppJNI *jni;
    dvm_ref streams[2],application,base,activity;
    dvm_ref booleans[2],runtime,units[7],locale_root;
    const LaunchInfo *launch;dvm_ref manager,app_info,package_info,resolver,profile_id,charsets[6];
    struct {dvm_ref name,ref;} prefs[32];
    bool oncreate,created,activity_called,activity_created,native_stop;
    bool initialized,attached,super_created; const char *package;
    FILE *log;
    unsigned external_calls,jni_completed;
    bool has_code;int32_t last_code;char last_method[64];
    char first_failure[192];
    unsigned library_failures;
    bool fixture_loaded;
    NdkImage *cxx,*xml;
    unsigned successful_requests;
    unsigned inspected_libraries,dependencies;
    bool loaded[SUPPORT_MAX+1],loading[SUPPORT_MAX+1];
    unsigned missing_libraries;
    unsigned set_properties;
    struct { char key[96], value[192]; } properties[16];
};

static bool valid_library_name(const char *name)
{
    if (!name || !*name || strlen(name)>80) return false;
    for (const char *p=name; *p; ++p) {
        char c=*p;
        if (!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
              (c>='0' && c<='9') || c=='_' || c=='-' || c=='+')) return false;
    }
    return true;
}

/* Only follow names from the explicit packaged-library table. */
static bool load_support(struct startup_trace *trace,unsigned index,const char *path,
                         const struct android_elf_info *info,bool direct)
{
    if (!index || index>SUPPORT_MAX || trace->loading[index]) return false;
    trace->loading[index]=true;
    bool ok=true;
    for (unsigned i=0;i<info->needed_count && ok;i++) {
        const char *name=info->needed[i];
        unsigned dep=ndk_support_index(name);
        if (!dep || trace->loaded[dep]) continue;
        char child[256],reason[96];
        snprintf(child,sizeof child,ROOT "apple/lib/arm64-v8a/%.127s",name);
        struct android_elf_info *nested=calloc(1,sizeof *nested);
        ok=nested && android_elf_inspect(child,nested,reason,sizeof reason) && !strcmp(nested->soname,name)
           && load_support(trace,dep,child,nested,false);
        free(nested);
        if (trace->log) fprintf(trace->log,"elf_dependency=%s result=%s\n",name,ok?"initialized":"blocked");
        if (ok) trace->dependencies++;
    }
    if (ok) ok=ndk_link_support(trace->cxx,index,path,trace->log,direct?app_jni:NULL,trace->jni);
    trace->loading[index]=false;
    if (ok) trace->loaded[index]=true;
    return ok;
}

static bool load_library(struct startup_trace *trace, struct dvm *vm, dvm_ref name_ref)
{
    const char *name = name_ref ? dvm_string_utf8(vm,name_ref) : NULL;
    const char *status = "missing_name";
    char path[256] = "";
    if (!name) {
        dvm__throw(vm, "java/lang/NullPointerException", "Library name is null");
        return true;
    }
    if (!valid_library_name(name)) {
        status="invalid_library_name";
    } else if (!strcmp(name,"nx2probe")) {
        if (!trace->fixture_loaded)
            trace->fixture_loaded = probe_elf(ROOT "libnx2probe.so",trace->log);
        status = trace->fixture_loaded ? "loaded_fixture" : "fixture_failed";
    } else if (trace->cxx && !strcmp(name,"c++_shared")) {
        status="initialized_cxx";
    } else {
        snprintf(path,sizeof path,ROOT "apple/lib/arm64-v8a/lib%s.so",name);
        struct android_elf_info info;
        char reason[96];
        if (!android_elf_inspect(path,&info,reason,sizeof reason)) {
            status=reason[0] && strcmp(reason,"not_found") ? "invalid_elf" : "not_installed";
            ++trace->missing_libraries;
            if (trace->log) fprintf(trace->log,"native_elf_error=%s reason=%s\n",name,reason);
        } else {
            ++trace->inspected_libraries;
            status="unsupported_loader";
            if (trace->log) {
                fprintf(trace->log,"native_elf=valid name=%s bytes=%llu dependencies=%u soname=%s\n",
                        name,(unsigned long long)info.file_size,info.needed_count,
                        info.soname[0] ? info.soname : "-");
                for (unsigned i=0;i<info.needed_count;++i)
                    fprintf(trace->log,"native_elf_needed=%s -> %s\n",name,info.needed[i]);
            }
            if (!strcmp(name,"c++_shared") && !strcmp(info.soname,"libc++_shared.so")) {
                NdkReport report;
                NdkImage *im=ndk_prepare_cxx(path,&report,trace->log);
                if (im) {
                    const bool test=ndk_import_selftest(im);
                    if (trace->log) fprintf(trace->log,"ndk_import_test=%s\n",test?"pass":"unavailable");
                    if (!trace->control) printf("C++: %u segments, %u of %u imports modeled\n",
                           report.segments,report.bridged_symbols,report.required_symbols);
                    bool initialized=test && !report.missing_symbols && !report.pending &&
                                     ndk_initialize(im,trace->log);
                    if (!trace->control) printf("NDK constructors (%u) under ARM64 interpreter: %s\n",
                           report.constructors,initialized?"RETURNED":"BLOCKED");
                    if (initialized && trace->launch) {
                        ndk_attach_control(im,trace->control);
                        android_profile(ndk_runtime(im),trace->launch->min_sdk);
                        initialized=android_app_dirs(ndk_runtime(im),trace->launch->package);
                        if (trace->log) fprintf(trace->log,"app_directories=%s\n",initialized?"ready":"failed");
                    }
                    if (initialized) {
                        trace->cxx=im;
                        status="initialized_cxx";
                    } else {
                        status=report.missing_symbols ? "pending_bionic" : "blocked_cxx_init";
                        ndk_discard(im);
                    }
                } else status="unsupported_cxx_image";
            } else if (trace->cxx && ndk_support_index(info.soname)) {
                unsigned k=ndk_support_index(info.soname);
                char expected[128];
                snprintf(expected,sizeof expected,"lib%.100s.so",name);
                if (strcmp(expected,info.soname)) k=0;
                if (trace->jni) trace->jni->level=1;
                status=load_support(trace,k,path,&info,true)?"initialized_support":"blocked_support";
                if (trace->jni) while (trace->jni->level) app_pop(trace->jni);
            } else if (!strcmp(name,"xml2") && !strcmp(info.soname,"libxml2.so") && trace->cxx) {
                NdkReport report={0};
                if (!trace->xml) trace->xml=ndk_link_xml(trace->cxx,path,&report,trace->log);
                status=trace->xml?"linked_xml":report.missing_symbols?"pending_xml_imports":"blocked_xml";
                if (!trace->control) printf("XML library: %s (%u pending)\n",status,report.missing_symbols);
            }
        }
    }
    if (trace->log) {
        if (!strcmp(status,"unsupported_loader")) fprintf(trace->log,"loader_missing=%.80s execution_attempted=no\n",name);
        fprintf(trace->log,"load_library_request=%.80s result=%s\n",name,status);
        fflush(trace->log);
    }
    const bool success=!strcmp(status,"initialized_cxx") || !strcmp(status,"linked_xml") ||
                       !strcmp(status,"initialized_support");
    if (success) {
        ++trace->successful_requests;
        if (trace->control) atomic_store(&trace->control->loaded,trace->successful_requests);
        if (!trace->control) printf("Loaded %u | %.60s\n",trace->successful_requests,name);
    } else if (strcmp(status,"loaded_fixture")) {
        ++trace->library_failures;
        if (!trace->first_failure[0])
            snprintf(trace->first_failure,sizeof trace->first_failure,"%.80s: %.80s",name,status);
        /* A data-only model is insufficient to satisfy System.loadLibrary. */
        dvm__throw(vm,"java/lang/UnsatisfiedLinkError","%.80s: %s",name,status);
    }
    return true;
}

static bool system_property(struct startup_trace *trace,struct dvm *vm,
                            const union dvm_value *args,int nargs,
                            union dvm_value *out)
{
    if (nargs!=2) return false;
    const char *k=dvm_string_utf8(vm,args[0].l);
    const char *v=dvm_string_utf8(vm,args[1].l);
    if (!k || !v) {
        dvm__throw(vm,"java/lang/NullPointerException","System.setProperty null key/value");
        return true;
    }
    size_t kl=strlen(k), vl=strlen(v);
    if (!kl || kl>=sizeof trace->properties[0].key ||
        vl>=sizeof trace->properties[0].value) return false;
    for (unsigned i=0;i<trace->set_properties;++i) {
        if (!strcmp(trace->properties[i].key,k)) {
            out->l=dvm_new_string(vm,trace->properties[i].value);
            memcpy(trace->properties[i].value,v,vl+1);
            return true;
        }
    }
    if (trace->set_properties>=16) return false;
    unsigned index=trace->set_properties++;
    memcpy(trace->properties[index].key,k,kl+1);
    memcpy(trace->properties[index].value,v,vl+1);
    return true;
}

#include <ctype.h>
#include "java_native.inc"
#include "java_files.inc"
#include "java_throwable.inc"
#include "java_core.inc"
#include "java_pool.inc"
#include "android_context.inc"
#include "android_views.inc"
#include "java_util.inc"
#include "android_prefs.inc"
#include "android_looper.inc"
#include "android_package.inc"
static bool lifecycle_call(struct dvm *,struct startup_trace *,struct dvm_class *,
    dvm_ref,const char *,const char *,int,dvm_ref);
#include "android_providers.inc"
#include "android_resources.inc"
#include "java_reflect.inc"
#include "java_pattern.inc"
static bool report_external(void *user, struct dvm *vm, const char *cls,
                            const char *method, const char *sig, dvm_ref self,
                            const union dvm_value *args, int nargs,
                            union dvm_value *out)
{
    struct startup_trace *trace = user;
    if (!strcmp(cls,"java/lang/System") && !strcmp(method,"loadLibrary") &&
        !strcmp(sig,"(Ljava/lang/String;)V")) {
        if (nargs==1) return load_library(trace,vm,args[0].l);
        if (trace->log) fprintf(trace->log,"invalid_loadLibrary_call=self:%u nargs:%d\n",
                                (unsigned)self,nargs);
    }
    if (!self && !strcmp(cls,"java/lang/System") &&
        !strcmp(method,"setProperty") &&
        !strcmp(sig,"(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;") &&
        system_property(trace,vm,args,nargs,out)) return true;
    if (self && !nargs && !strcmp(cls,"java/lang/Object") &&
        !strcmp(method,"<init>") && !strcmp(sig,"()V")) return true;
    if (!self && nargs==1 && !strcmp(cls,"android/util/Log") &&
        !strcmp(method,"getStackTraceString") &&
        !strcmp(sig,"(Ljava/lang/Throwable;)Ljava/lang/String;")) {
        /* No Android stack frames in this build. Preserve the actual cause. */
        char description[512]={0};
        if (args[0].l) dvm_describe_exception(vm,args[0].l,description,sizeof description);
        out->l=dvm_new_string(vm,description);
        return out->l!=0;
    }
    if (java_throwable(vm,cls,method,sig,self,args,nargs,out)) return true;
    if (android_looper(vm,cls,method,sig,self,args,nargs,out)) return true;
    if (java_reflect(vm,cls,method,self,args,nargs,out)) return true;
    if (java_pool(vm,cls,method,self,args,nargs,out)) return true;
    if (resource_api(trace,vm,method,sig,self,args,out)) return true;
    if (provider_api(trace,vm,cls,method,sig,self,args,nargs,out)) return true;
    if (android_package(trace,vm,method,self,args,nargs,out)) return true;
    if (prefs(trace,vm,cls,method,self,args,nargs,out)) return true;
    if (java_files(trace,vm,cls,method,sig,self,args,nargs,out)) return true;
    if (android_views(trace,vm,cls,method,sig,self,args,nargs,out)) return true;
    if (android_context(trace,vm,cls,method,sig,self,args,nargs,out)) return true;
    if (java_pattern(vm,cls,method,self,args,nargs,out)) return true;
    if (java_util(vm,cls,method,sig,self,args,nargs,out)) return true;
    if (java_core(trace,vm,cls,method,sig,self,args,nargs,out)) return true;
    ++trace->external_calls;
    if (trace->jni && !trace->first_failure[0])
        snprintf(trace->first_failure,sizeof trace->first_failure,"%.70s.%.60s%.55s",cls,method,sig);
    if (trace->log) {
        fprintf(trace->log,"unimplemented_external=%s.%s%s nargs=%d self=%u\n",
                cls,method,sig,nargs,(unsigned)self);
        fflush(trace->log);
    }
    if (trace->jni) {
        dvm__throw(vm,"java/lang/NoSuchMethodError","%.80s.%.60s%.80s",cls,method,sig);
        return true;
    }
    return false;
}

void probe_java_loader(FILE *log)
{
    struct startup_trace trace = {.log = log};
    struct dvm_hooks hooks = {.user = &trace, .call_external = report_external};
    struct dvm *vm = dvm_create(&hooks);
    bool ok = false;
    if (vm) {
        dvm_set_step_limit(vm, 10000);
        if (dvm_add_dex(vm, ROOT "execute.dex")) {
            fprintf(log,"jni_arm64_dalvik=%s\n",probe_jni_tables(vm)?"pass":"fail");
            struct dvm_class *cls = dvm_find_class(vm, "probe/Run");
            struct dvm_method *method = cls ? dvm_find_method(vm, cls, "loadLibraryProbe", "()Z") : NULL;
            union dvm_value result = {0};
            ok = method && dvm_call(vm, method, 0, NULL, 0, &result) &&
                 result.i == 1 && trace.fixture_loaded && trace.library_failures == 1;
        }
        dvm_destroy(vm);
    }
    fprintf(log, "java_load_library=%s\n", ok ? "pass" : "fail");
    fflush(log);
}

void probe_android_inventory(FILE *log)
{
    const char *folder = ROOT "apple/lib/arm64-v8a/";
    bool packed=apk_active();
    DIR *dir = packed ? NULL : opendir(folder);
    if (!packed && !dir) {
        if (log) fprintf(log,"native_inventory=skip_missing_directory\n");
        return;
    }
    unsigned cursor=0;
    unsigned valid=0,invalid=0,seen=0,needs_platform=0;
    while (seen<128) {
        struct dirent *entry=dir?readdir(dir):NULL;
        const char *name=packed?apk_library(cursor++):(entry?entry->d_name:NULL);
        if (!name) break;
        size_t n=strlen(name);
        if (n<=6 || n>100 || strncmp(name,"lib",3) || strcmp(name+n-3,".so"))
            continue;
        ++seen;
        char path[256];
        size_t prefix=strlen(folder);
        if (prefix+n>=sizeof path) continue;
        memcpy(path,folder,prefix);
        memcpy(path+prefix,name,n+1);
        struct android_elf_info info;
        char reason[96];
        if (!android_elf_inspect(path,&info,reason,sizeof reason)) {
            ++invalid;
            if (log) fprintf(log,"native_inventory_invalid=%s reason=%s\n",name,reason);
            continue;
        }
        ++valid;
        if (log) fprintf(log,"native_inventory_library=%s bytes=%llu needed=%u\n",
                         name,(unsigned long long)info.file_size,info.needed_count);
        for (unsigned i=0;i<info.needed_count;++i) {
            char needed_path[256];
            size_t dn=strlen(info.needed[i]);
            if (prefix+dn>=sizeof needed_path) continue;
            memcpy(needed_path,folder,prefix);
            memcpy(needed_path+prefix,info.needed[i],dn+1);
            if (!app_exists(needed_path)) {
                ++needs_platform;
                if (log) fprintf(log,"native_inventory_unresolved=%s -> %s\n",
                                  name,info.needed[i]);
            }
        }
    }
    if (dir) closedir(dir);
    if (log) {
        fprintf(log,"native_inventory=%s\nnative_inventory_valid=%u\nnative_inventory_invalid=%u\nnative_inventory_requires_platform=%u\n",
                seen==128 ? "truncated" : "complete",valid,invalid,needs_platform);
        fflush(log);
    }
}

#include "app_lifecycle.inc"
void probe_startup_display(FILE *log,PresentFrame show,void *context,BootControl *control)
{
    const char *paths[] = {ROOT "apple/classes.dex", ROOT "apple/classes2.dex",
                           ROOT "apple/classes3.dex", ROOT "apple/classes4.dex", ROOT "apple/classes5.dex"};
    if (log) fprintf(log,"package_mode=%s\n",apk_mode());
    if (!app_exists(paths[0])) {
        const char *status = errno == ENOENT ? "skip_missing_dex" : "fail_open";
        if (control) snprintf(control->summary,sizeof control->summary,"Apple Music: %s",status);
        else printf("Apple Music: %s\n", status);
        if (log) fprintf(log,"apple_startup=%s\n",status);
        return;
    }

    LaunchInfo launch={0};
    if (apk_active()) {
        AppFile *manifest=app_open(ROOT "apple/AndroidManifest.xml");
        bool parsed=manifest && manifest_parse(manifest->data,manifest->length,&launch);
        app_close(manifest);
        if (!parsed) {
            if (log) fputs("apple_startup=invalid_manifest\n",log);
            if (!control) puts("Invalid Android manifest");
            return;
        }
        if (log) fprintf(log,"manifest_package=%s\nmanifest_version=%s\nmin_sdk=%u\ntarget_sdk=%u\napplication_class=%s\nlauncher_class=%s\n",
            launch.package,launch.version,launch.min_sdk,launch.target_sdk,launch.application,launch.activity);
        if (!control) printf("APK %s | SDK %u - %u\n", launch.version, launch.min_sdk, launch.target_sdk);
    }
    struct startup_trace trace = {.control=control, .log = log, .launch = apk_active()?&launch:NULL};
#ifndef __SWITCH__
    trace.provider_mode=getenv("LUNARIA_PROVIDERS");
    if (trace.provider_mode && !*trace.provider_mode) trace.provider_mode=NULL;
#else
    if (app_exists(ROOT "providers.flag")) trace.provider_mode="all";
#endif
    if (log && trace.launch) {
        fprintf(log,"provider_mode=%s\n",!trace.provider_mode?"inventory":!strcmp(trace.provider_mode,"all")?"all":"isolated");
        for (unsigned i=0;i<launch.provider_count;i++) {
            const ProviderDecl *p=&launch.providers[i];
            fprintf(log,"provider_decl=%s order=%d metadata=%u enabled=%d\n",p->name,p->order,p->count,p->enabled);
        }
    }
    struct dvm_hooks hooks = {.user=&trace,.call_external=report_external,.call_native=java_native,.get_external_static=java_static};
    struct dvm *vm = dvm_create(&hooks);
    if (!vm) {
        if (!control) puts("Apple Music: VM allocation failed");
        if (log) fputs("apple_startup=fail_vm\n",log);
        return;
    }
    trace.jni=calloc(1,sizeof *trace.jni);
    if (!trace.jni) { dvm_destroy(vm);return; }
    trace.jni->vm=vm;trace.jni->log=log;
    const char *status = "blocked_dex";
    char detail[240] = "";
    bool loaded = true;
    const size_t dex_count=app_exists(paths[4])?5:4;
    if (log) fprintf(log,"apple_dex_count=%zu\n",dex_count);
    for (size_t i = 0; i < dex_count; ++i) {
        if (boot_cancelled(control) || !dvm_add_dex(vm,paths[i])) {
            loaded = false;
            snprintf(detail,sizeof detail,"%s",paths[i]);
            break;
        }
    }
    if (loaded) {
        const char *app = apk_active()?launch.application:"com/apple/android/music/AppleMusicApplication";
        if (apk_active()) {
            struct dvm_class *activity=dvm_find_class(vm,launch.activity);
            bool method=activity && dvm_find_method(vm,activity,"onCreate","(Landroid/os/Bundle;)V");
            if (!control) printf("Launcher: %s (%s)\n", launch.activity, method?"onCreate found":"unresolved");
            if (log) fprintf(log,"launcher_found=%s\nlauncher_oncreate_found=%s\n",
                             activity?"yes":"no",method?"yes":"no");
        }
        dvm_set_step_limit(vm, 2000000);
        struct dvm_class *cls = dvm_find_class(vm,app);
        struct dvm_method *on_create = cls ? dvm_find_method(vm,cls,"onCreate","()V") : NULL;
        status = "blocked_application_class";
        if (on_create) {
            if (log) { fputs("apple_application_found=pass\n",log); fflush(log); }
            const bool initialized = dvm_init_class(vm,cls);
            status = trace.library_failures ? "blocked_native_libraries" :
                     !initialized ? "blocked_class_init" :
                     trace.external_calls ? "blocked_android_runtime" : "class_init_returned";
            if (log) fprintf(log,"application_class_init=%s\n",initialized?"returned":"failed");
            if (initialized && !trace.library_failures && !trace.external_calls && apk_active())
                status=run_application(vm,&trace,cls,&launch);
            if (trace.native_stop) status="blocked_native_execution";
            if (dvm_exception(vm))
                dvm_describe_exception(vm,dvm_exception(vm),detail,sizeof detail);
        }
    }
    if (boot_cancelled(control)) {
        status="cancelled";
        detail[0]=0;
        trace.first_failure[0]=0;
    }
    if (trace.cxx && log) {
        GuestLinkStats link=android_link_stats(ndk_runtime(trace.cxx));
        fprintf(log,"guest_link=opens:%u missing:%u symbols:%u unresolved:%u closes:%u\n",
            link.opens,link.missing,link.symbols,link.unresolved,link.closes);
    }
    if (log) fprintf(log,"jni_completed=%u\n",trace.jni_completed);
    submit_activity(&trace,show,context);
    free(trace.window);
    if (trace.first_failure[0] && !detail[0])
        snprintf(detail,sizeof detail,"%s",trace.first_failure);
    if (trace.first_failure[0] && log) fprintf(log,"first_external_failure=%s\n",trace.first_failure);
    if (log && vm->nexc_trace && vm->exc_trace[0]) {
        struct dvm_method *origin=vm->exc_trace[0];
        fprintf(log,"guest_exception_at=%s.%s%s\n",origin->cls->name,origin->name,origin->sig);
    }
    if (control) snprintf(control->summary,sizeof control->summary,"Apple Music: %.55s\n%.80s",status,detail);
    else printf("Apple Music: %s\n%s\n",status,detail);
    if (control && trace.has_code && !boot_cancelled(control)) {
        size_t used=strlen(control->summary);
        snprintf(control->summary+used,sizeof control->summary-used,"\nJNI %.63s returned %" PRId32,trace.last_method,trace.last_code);
    }
    if (log) {
        fprintf(log,"apple_startup=%s\napple_detail=%s\n",status,detail);
        fprintf(log,"apple_transitive_loaded=%u\n",trace.dependencies);
        fprintf(log,"apple_loads_returned=%u\n",trace.successful_requests);
        fprintf(log,"apple_external_unhandled=%u\napple_oncreate_called=%s\napple_created=%s\nlauncher_oncreate_called=%s\nlauncher_created=%s\n",
            trace.external_calls,trace.oncreate?"yes":"no",trace.created?"yes":"no",
            trace.activity_called?"yes":"no",trace.activity_created?"yes":"no");
        fprintf(log,"apple_elf_inspected=%u\napple_elf_missing=%u\n",
                trace.inspected_libraries,trace.missing_libraries);
        fflush(log);
    }
    dvm_destroy(vm);
    app_close(trace.arsc);
    free(trace.jni);
    ndk_discard(trace.xml);
    ndk_discard(trace.cxx);
}

void probe_apple_startup(FILE *log)
{
    probe_startup_display(log,NULL,NULL,NULL);
}
