#include "probe_root.h"
#include "dvm/dvm.h"
#include <stdio.h>
bool probe_execute_dex(int *actual) {
    struct dvm *vm = dvm_create(NULL);
    if (!vm) return false;
    if (!dvm_add_dex(vm, ROOT "execute.dex")) { dvm_destroy(vm); return false; }
    dvm_set_step_limit(vm, 10000);
    struct dvm_class *cls = dvm_find_class(vm, "probe/Run");
    struct dvm_method *method = cls ? dvm_find_method(vm, cls, "evaluate", "(I)I") : NULL;
    union dvm_value input = {.i = 5}, result = {0};
    bool ok = method && dvm_call(vm, method, 0, &input, 1, &result);
    *actual = result.i;
    dvm_destroy(vm);
    return ok && result.i == 55;
}
