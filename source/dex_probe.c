#include "probe_root.h"
#include "dvm/dvm.h"
#include <string.h>

bool probe_read_dex(void)
{
    struct dex_file dex = {0};
    if (!dex_open(&dex, ROOT "fixture.dex")) return false;
    int index = dex_find_class(&dex, "Lprobe/local/ProbeActivity;");
    struct dex_class_def cls;
    struct dex_class_data data = {0};
    bool found = false;
    if (index >= 0 && dex_class_def(&dex, (uint32_t)index, &cls) &&
        dex_class_data(&dex, cls.class_data_off, &data)) {
        for (uint32_t i = 0; i < data.virtual_methods_size; ++i) {
            const struct dex_encoded_method *entry = &data.virtual_methods[i];
            struct dex_method_id method;
            struct dex_code code;
            if (!dex_method_id(&dex, entry->method_idx, &method)) continue;
            const char *name = dex_string(&dex, method.name_idx);
            if (name && strcmp(name, "onCreate") == 0 &&
                dex_code(&dex, entry->code_off, &code) && code.insns_size > 0) {
                found = true;
                break;
            }
        }
    }
    dex_class_data_release(&data);
    dex_close(&dex);
    return found;
}
