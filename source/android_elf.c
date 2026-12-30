#include "apk.h"
#include "android_elf.h"

#include <elf.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PROGRAM_HEADERS 256
#define MAX_DYN_ENTRIES 8192
#define MAX_STRTAB_BYTES (4u * 1024u * 1024u)

static bool invalid(char *reason, size_t capacity, const char *code)
{
    if (capacity) snprintf(reason, capacity, "%s", code);
    return false;
}

static bool within(uint64_t off, uint64_t count, uint64_t total)
{
    return off <= total && count <= total - off;
}

static bool at(AppFile *f, uint64_t off, void *dst, size_t count)
{
    if (off > (uint64_t)LONG_MAX || app_seek(f, (long)off, SEEK_SET)) return false;
    return app_read(dst, 1, count, f) == count;
}

static bool file_offset_for_va(const Elf64_Phdr *ph, unsigned n, uint64_t va,
                               uint64_t size, uint64_t *out)
{
    for (unsigned i=0; i<n; ++i) {
        if (ph[i].p_type != PT_LOAD || va < ph[i].p_vaddr) continue;
        uint64_t delta = va - ph[i].p_vaddr;
        if (within(delta, size, ph[i].p_filesz)) {
            if (UINT64_MAX - ph[i].p_offset < delta) return false;
            *out = ph[i].p_offset + delta;
            return true;
        }
    }
    return false;
}

static bool copy_dynamic_string(const char *table, size_t size, uint64_t offset,
                                char *dst, size_t dst_size)
{
    if (offset >= size) return false;
    const char *s = table + offset;
    const void *end = memchr(s, 0, size - (size_t)offset);
    if (!end) return false;
    size_t len = (const char *)end - s;
    if (len == 0 || len >= dst_size) return false;
    for (size_t i=0; i<len; ++i) {
        unsigned char c=(unsigned char)s[i];
        if (c < 0x20 || c > 0x7e || c == '/' || c == '\\') return false;
    }
    memcpy(dst, s, len+1);
    return true;
}

bool android_elf_inspect(const char *path, struct android_elf_info *out,
                         char *reason, size_t reason_capacity)
{
    if (!out || !path) return invalid(reason, reason_capacity, "invalid_arguments");
    memset(out, 0, sizeof(*out));
    if (reason_capacity) reason[0] = 0;
    AppFile *f = app_open(path);
    if (!f) return invalid(reason, reason_capacity, "not_found");
    bool ok = false;
    Elf64_Phdr *ph = NULL;
    uint64_t *needed_offsets = NULL;
    char *strtab = NULL;
    const char *error = "invalid_elf";
    Elf64_Ehdr eh;
    if (app_seek(f,0,SEEK_END)) { error="seek_failed"; goto done; }
    long length = (long)f->pos;
    if (length < (long)sizeof(eh)) { error="short_elf"; goto done; }
    out->file_size = (uint64_t)length;
    if (!at(f,0,&eh,sizeof(eh)) || memcmp(eh.e_ident,ELFMAG,SELFMAG) ||
        eh.e_ident[EI_CLASS] != ELFCLASS64 || eh.e_ident[EI_DATA] != ELFDATA2LSB ||
        eh.e_ident[EI_VERSION] != EV_CURRENT || eh.e_machine != EM_AARCH64 ||
        eh.e_type != ET_DYN) { error="not_aarch64_shared_elf"; goto done; }
    if (!eh.e_phnum || eh.e_phnum > MAX_PROGRAM_HEADERS ||
        eh.e_phentsize != sizeof(Elf64_Phdr) ||
        !within(eh.e_phoff,(uint64_t)eh.e_phnum*sizeof(Elf64_Phdr),out->file_size)) {
        error="bad_program_headers"; goto done;
    }
    ph = calloc(eh.e_phnum,sizeof(*ph));
    if (!ph || !at(f,eh.e_phoff,ph,eh.e_phnum*sizeof(*ph))) {
        error="program_headers_read_failed"; goto done;
    }
    uint64_t dynamic_off=0, dynamic_size=0;
    bool found_dynamic=false;
    for (unsigned i=0;i<eh.e_phnum;++i) {
        if (!within(ph[i].p_offset,ph[i].p_filesz,out->file_size) ||
            ph[i].p_filesz > ph[i].p_memsz) { error="invalid_segment"; goto done; }
        if (ph[i].p_type==PT_DYNAMIC) {
            if (found_dynamic || ph[i].p_filesz > MAX_DYN_ENTRIES*sizeof(Elf64_Dyn)) {
                error="bad_dynamic_segment"; goto done;
            }
            found_dynamic=true;
            dynamic_off=ph[i].p_offset;
            dynamic_size=ph[i].p_filesz;
        }
    }
    if (!found_dynamic || dynamic_size<sizeof(Elf64_Dyn) ||
        dynamic_size%sizeof(Elf64_Dyn)) { error="missing_dynamic_segment"; goto done; }
    out->has_dynamic=true;
    needed_offsets=calloc(ANDROID_ELF_MAX_NEEDED,sizeof(*needed_offsets));
    if (!needed_offsets) { error="out_of_memory"; goto done; }
    uint64_t strtab_va=0, strsz=0, soname_offset=UINT64_MAX;
    bool has_null=false;
    for (uint64_t off=0;off<dynamic_size;off+=sizeof(Elf64_Dyn)) {
        Elf64_Dyn d;
        if (!at(f,dynamic_off+off,&d,sizeof(d))) { error="dynamic_read_failed"; goto done; }
        if (d.d_tag==DT_NULL) {has_null=true;break;}
        switch (d.d_tag) {
            case DT_STRTAB: strtab_va=d.d_un.d_ptr;break;
            case DT_STRSZ: strsz=d.d_un.d_val;break;
            case DT_NEEDED:
                if (out->needed_count==ANDROID_ELF_MAX_NEEDED) {
                    error="too_many_dependencies"; goto done;
                }
                needed_offsets[out->needed_count++]=d.d_un.d_val;
                break;
            case DT_SONAME: soname_offset=d.d_un.d_val;break;
            default: break;
        }
    }
    if (!has_null) { error="unterminated_dynamic"; goto done; }
    if (!strtab_va || !strsz || strsz>MAX_STRTAB_BYTES) {
        error="missing_or_excessive_string_table"; goto done;
    }
    uint64_t strtab_off;
    if (!file_offset_for_va(ph,eh.e_phnum,strtab_va,strsz,&strtab_off) ||
        !within(strtab_off,strsz,out->file_size)) {
        error="string_table_unmapped"; goto done;
    }
    strtab=malloc((size_t)strsz);
    if (!strtab || !at(f,strtab_off,strtab,(size_t)strsz)) {
        error="string_table_read_failed"; goto done;
    }
    for (unsigned i=0;i<out->needed_count;++i) {
        if (!copy_dynamic_string(strtab,(size_t)strsz,needed_offsets[i],
                                 out->needed[i],sizeof(out->needed[i]))) {
            error="invalid_dependency_name"; goto done;
        }
    }
    if (soname_offset!=UINT64_MAX &&
        !copy_dynamic_string(strtab,(size_t)strsz,soname_offset,
                             out->soname,sizeof(out->soname))) {
        error="invalid_soname"; goto done;
    }
    ok=true;
done:
    if (!ok) invalid(reason,reason_capacity,error);
    free(strtab);
    free(needed_offsets);
    free(ph);
    app_close(f);
    return ok;
}
