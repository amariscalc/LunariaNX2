#ifndef LUNARIA_ANDROID_ELF_H
#define LUNARIA_ANDROID_ELF_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define ANDROID_ELF_MAX_NEEDED 64
#define ANDROID_ELF_NAME_MAX 128

struct android_elf_info {
    uint64_t file_size;
    char soname[ANDROID_ELF_NAME_MAX];
    unsigned needed_count;
    char needed[ANDROID_ELF_MAX_NEEDED][ANDROID_ELF_NAME_MAX];
    bool has_dynamic;
    bool has_jni_onload; /* This field remains false without symbol inspection. */
};
/* Validate ELF64 / little endian / AArch64 and inspect DT_NEEDED without loading
 * guest code. Reject malformed offsets, unsupported types and truncated files. */
bool android_elf_inspect(const char *path, struct android_elf_info *out,
                         char *reason, size_t reason_capacity);
#endif
