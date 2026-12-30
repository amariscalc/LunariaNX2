#pragma once
#include <string.h>
#include "dvm/dvm_internal.h"
typedef struct {
    dvm_ref name,loader,target;bool loader_set;
    enum dvm_thread_state state;
    bool daemon,interrupted,permit;
    int priority;
} GuestJavaThread;
static inline GuestJavaThread *guest_java_thread(struct dvm *vm,dvm_ref self)
{
    struct dvm_object *o=dvm__obj(vm,self);
    if (!o || !o->data) return NULL;
    for (struct dvm_class *c=o->cls;c;c=c->super)
        if (!strcmp(c->name,"java/lang/Thread")) return o->data;
    return NULL;
}
