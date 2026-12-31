#include <stdlib.h>
#include "guest_thread.h"
#include "dvm/dvm_internal.h"
#include "luna_boot.h"
#include "arm_exec.h"
#include "arm.h"
#include "lunaria_os.h"
#include <time.h>
#include <pthread.h>
#include <errno.h>

/* Standalone arithmetic probe. No Android services or guest native engine. */
__thread dvm_ref g_current_looper;
#define VM_VOID(name) void name(struct dvm *vm) { (void)vm; }
VM_VOID(dvm__network_tick)
VM_VOID(dvm__ui_tick)
VM_VOID(dvm_alarm_finish)
VM_VOID(dvm_alarm_poll)
VM_VOID(dvm_binder_activity_dispose)
VM_VOID(dvm_glsurface_finish)
VM_VOID(dvm_graphics_finish)
VM_VOID(dvm_nsd_finish)
VM_VOID(dvm_nsd_poll)
VM_VOID(dvm_prefs_finish)
VM_VOID(dvm_runtime_install)
VM_VOID(dvm_threads_finish)
int arm_exec_alooper_dispatch_main(void) { return 0; }
void arm_exec_alooper_unwatch_current(void) {}
void arm_exec_alooper_watch_current(uintptr_t channel) { (void)channel; }
int arm_exec_boot_present(void) { return 0; }
void arm_exec_pause_poll(void) {}
void arm_lock_relock(unsigned depth) { (void)depth; }
unsigned arm_lock_unlock_all(void) { return 0; }
void arm_lock_yield(void) {}
dvm_ref dvm__current_thread(struct dvm *vm) {return vm->cur_thread?vm->cur_thread:vm->main_thread;}
uint64_t dvm__current_thread_id(struct dvm *vm) {
    return dvm__logical_main_thread(vm)?1:(uint64_t)vm->cur_thread+1;
}
bool dvm__logical_main_thread(struct dvm *vm) {return !vm->cur_thread || vm->cur_thread==vm->main_thread;}
void dvm__main_queue_idle(struct dvm *vm, bool dispatched) { (void)vm; (void)dispatched; }
bool dvm__queue_runnable_at(struct dvm *vm, dvm_ref r, bool thread, int64_t delay)
{
    if (!r || !dvm__obj(vm,r)) return false;
    if (!vm->pending_cap) {
        const int cap=128;
#define QUEUE_ALLOC(field) do { if (!vm->field) vm->field=calloc(cap,sizeof *vm->field); if (!vm->field) return false; } while (0)
        QUEUE_ALLOC(pending_threads);QUEUE_ALLOC(pending_is_thread);QUEUE_ALLOC(pending_due_ms);
        QUEUE_ALLOC(pending_looper);QUEUE_ALLOC(pending_owner);QUEUE_ALLOC(pending_token);
#undef QUEUE_ALLOC
        vm->pending_cap=cap;
    }
    if (vm->npending>=vm->pending_cap) return false;
    int i=vm->npending++;
    dvm_pin(vm,r);
    vm->pending_threads[i]=r;vm->pending_is_thread[i]=thread;
    vm->pending_due_ms[i]=delay>0?dvm__now_ms()+(uint64_t)delay:0;
    vm->pending_looper[i]=vm->pending_owner[i]=vm->pending_token[i]=0;
    return true;
}
void dvm__thread_set_state(struct dvm *vm, dvm_ref t, enum dvm_thread_state state)
{
    GuestJavaThread *thread=guest_java_thread(vm,t);
    if (thread) thread->state=state;
}
void dvm__throwable_capture(struct dvm *vm, dvm_ref t) { (void)vm; (void)t; }
bool dvm_proxy_try_invoke(struct dvm *vm, dvm_ref self, struct dvm_class *cls,
    const char *name, const char *sig, const union dvm_value *args, int nargs, union dvm_value *out)
{ (void)vm; (void)self; (void)cls; (void)name; (void)sig; (void)args; (void)nargs; (void)out; return false; }
struct dvm_class *dvm_runtime_define(struct dvm *vm, const char *desc)
{
    typedef struct {const char *name,*type;} Field;
    static const Field buffer[]={{"mark","I"},{"position","I"},{"limit","I"},{"capacity","I"},{"address","J"}};
    static const Field package[]={{"packageName","Ljava/lang/String;"},{"versionName","Ljava/lang/String;"},
        {"versionCode","I"},{"applicationInfo","Landroid/content/pm/ApplicationInfo;"}};
    static const Field app[]={{"packageName","Ljava/lang/String;"},{"className","Ljava/lang/String;"},
        {"targetSdkVersion","I"},{"minSdkVersion","I"},{"dataDir","Ljava/lang/String;"},
        {"sourceDir","Ljava/lang/String;"},{"processName","Ljava/lang/String;"}};
    static const Field service[]={{"name","Ljava/lang/String;"},{"packageName","Ljava/lang/String;"},
        {"metaData","Landroid/os/Bundle;"},{"applicationInfo","Landroid/content/pm/ApplicationInfo;"}};
    static const Field provider[]={
        {"name","Ljava/lang/String;"},{"packageName","Ljava/lang/String;"},
        {"authority","Ljava/lang/String;"},{"enabled","Z"},{"exported","Z"},
        {"grantUriPermissions","Z"},{"initOrder","I"},{"metaData","Landroid/os/Bundle;"},
        {"applicationInfo","Landroid/content/pm/ApplicationInfo;"}};
    const Field *fields=NULL;
    unsigned count=0;
    if (!strcmp(desc,"Ljava/nio/Buffer;")) {fields=buffer;count=sizeof buffer/sizeof *buffer;}
    if (!strcmp(desc,"Landroid/content/pm/PackageInfo;")) {fields=package;count=sizeof package/sizeof *package;}
    if (!strcmp(desc,"Landroid/content/pm/ApplicationInfo;")) {fields=app;count=sizeof app/sizeof *app;}
    if (!strcmp(desc,"Landroid/content/pm/ProviderInfo;")) {fields=provider;count=sizeof provider/sizeof *provider;}
    if (!strcmp(desc,"Landroid/content/pm/ServiceInfo;")) {fields=service;count=sizeof service/sizeof *service;}
    if (!fields) return NULL;
    struct dvm_class *cls=dvm__register_builtin(vm,desc);
    if (!cls) return NULL;
    cls->super=dvm_find_class_or_external(vm,"java/lang/Object");
    cls->init_state=2;
    cls->ifields=calloc(count,sizeof *cls->ifields);
    if (cls->ifields) {
        cls->nifields=count;
        for (unsigned i=0;i<count;i++) {
            char kind=fields[i].type[0];
            unsigned width=kind=='J'?2:1;
            cls->ifields[i]=(struct dvm_field){.name=fields[i].name,.type=fields[i].type,
                .cls=cls,.slot=cls->islots,.width=width,.kind=kind};
            cls->islots+=width;
        }
    }
    return cls;
}
struct dvm_class *dvm_runtime_shared_define(struct dvm *vm, const char *desc)
{ (void)vm; (void)desc; return NULL; }
bool dvm_runtime_http_core_class(const char *desc) { (void)desc; return false; }
bool dvm_runtime_http_optional_enabled(void) { return false; }
void dvm_runtime_looper_log(struct dvm *vm, dvm_ref l, bool b, dvm_ref r)
{ (void)vm; (void)l; (void)b; (void)r; }
void luna_boot_dex_loaded(const char *path, uint32_t classes, uint32_t methods, uint64_t bytes)
{ (void)path; (void)classes; (void)methods; (void)bytes; }
bool luna_guest_paused(void) { return false; }
uint64_t luna_os_uptime_ns(void) {
    struct timespec now = {0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}
uint64_t luna_os_boottime_ns(void) { return luna_os_uptime_ns(); }
size_t luna_os_stack_remaining(void) { return SIZE_MAX; }
uintptr_t luna_os_thread_token(void) { return (uintptr_t)pthread_self(); }
ssize_t luna_socket_send(int fd, const void *buf, size_t n, int flags)
{ (void)fd; (void)buf; (void)n; (void)flags; errno = ENOSYS; return -1; }

/* Probe-only standalone stubs, never used by the full Lunaria runtime. */
bool dvm_runtime_shared_class_exists(struct dvm *vm, const char *desc) {(void)vm;(void)desc;return false;}
bool dvm__thread_take_interrupt(struct dvm *vm) {
    GuestJavaThread *thread=guest_java_thread(vm,dvm__current_thread(vm));
    bool interrupted=thread && thread->interrupted;
    if (thread) thread->interrupted=false;
    return interrupted;
}
void dvm__thread_set_wait(struct dvm *vm, uintptr_t channel) {(void)vm;(void)channel;}
unsigned char *arm_exec_zip_read(const char *archive, const char *name, size_t *size) {(void)archive;(void)name;if(size)*size=0;return NULL;}
void luna_boot_dex_total(int files, uint64_t bytes){(void)files;(void)bytes;}
