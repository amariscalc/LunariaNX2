#include "ndk_image.h"
#include "linker64.h"
#include "expected_elf.h"

#include <elf.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IMAGE_SIZE 0x20000

static void *image_address(uint32_t offset, size_t length, void *image)
{
    if (offset > IMAGE_SIZE || length > IMAGE_SIZE - offset) return NULL;
    return (unsigned char *)image + offset;
}

bool probe_elf(const char *path, FILE *log)
{
    unsigned char input[sizeof expected_elf];
    const char *stage = "read";
    unsigned char *image = NULL;
    struct ln64_module *module = NULL;
    uint32_t result = 0;
    size_t steps = 0;
    bool ok = false;
    FILE *file = fopen(path, "rb");
    if (!file) goto done;
    size_t count = fread(input, 1, sizeof input, file);
    bool exact = count == sizeof input && fgetc(file) == EOF && !ferror(file);
    fclose(file);

    stage = "fixture_identity";
    if (!exact || memcmp(input, expected_elf, sizeof input)) goto done;
    stage = "elf_headers";
    Elf64_Ehdr header;
    memcpy(&header, input, sizeof header);
    if (memcmp(header.e_ident, ELFMAG, SELFMAG) || header.e_ident[EI_CLASS] != ELFCLASS64 ||
        header.e_ident[EI_DATA] != ELFDATA2LSB || header.e_machine != EM_AARCH64 ||
        header.e_type != ET_DYN || header.e_phentsize != sizeof(Elf64_Phdr) ||
        header.e_phoff > sizeof input ||
        header.e_phnum > (sizeof input - header.e_phoff) / sizeof(Elf64_Phdr)) goto done;

    stage = "map_segments";
    image = calloc(1, IMAGE_SIZE);
    if (!image) goto done;
    uint32_t dynamic_offset = 0;
    uint32_t code_start = 0, code_end = 0;
    for (unsigned i = 0; i < header.e_phnum; ++i) {
        Elf64_Phdr ph;
        memcpy(&ph, input + header.e_phoff + i * sizeof ph, sizeof ph);
        if (ph.p_vaddr >= IMAGE_SIZE || ph.p_memsz > IMAGE_SIZE - ph.p_vaddr ||
            ph.p_offset > sizeof input || ph.p_filesz > sizeof input - ph.p_offset ||
            ph.p_filesz > ph.p_memsz) goto done;
        if (ph.p_type == PT_LOAD) {
            memcpy(image + ph.p_vaddr, input + ph.p_offset, ph.p_filesz);
            if (ph.p_flags & PF_X) {
                code_start = (uint32_t)ph.p_vaddr;
                code_end = code_start + (uint32_t)ph.p_filesz;
            }
        } else if (ph.p_type == PT_DYNAMIC) {
            dynamic_offset = (uint32_t)ph.p_vaddr;
        }
    }
    stage = "dynamic_symbols";
    ln64_init(image_address, image);
    module = ln64_add(path, 0, dynamic_offset, false, false);
    struct ln64_sym symbol;
    if (!module || !ln64_lookup_in(module, "JNI_OnLoad", &symbol) ||
        symbol.owner != module || ELF64_ST_TYPE(symbol.info) != STT_FUNC ||
        symbol.value < code_start || symbol.value >= code_end ||
        symbol.size != 12 || symbol.size > code_end - symbol.value) goto done;
    if (log) fprintf(log, "elf_symbol=pass\nelf_symbol_offset=0x%x\n", symbol.value);

    stage = "arm64_decode";
    if (!ndk_fixture_onload(image + symbol.value, symbol.size, &result, &steps)) goto done;
    stage = "jni_onload";
    ok = result == 0x00010006u;
done:
    if (module) ln64_remove(module);
    free(image);
    printf("ELF probe: %s (%s)\n", ok ? "PASS" : "BLOCKED", stage);
    if (log) {
        fprintf(log, "elf_probe=%s\nelf_stage=%s\nelf_backend=arm64_interpreter\nelf_steps=%zu\njni_onload=0x%08x\n",
                ok ? "pass" : "blocked", stage, steps, result);
        fflush(log);
    }
    return ok;
}
