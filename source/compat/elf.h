/* Minimal ELF declarations for the devkitA64/newlib build. Layout as in
 * ELF gABI and AAELF64. Linux tests also compile against system <elf.h>. */
#pragma once
#include <stdint.h>
typedef uint64_t Elf64_Relr;
#define ELFMAG "\177ELF"
#define SELFMAG 4
enum { EI_CLASS=4,EI_DATA=5,EI_VERSION=6,ELFCLASS32=1,ELFCLASS64=2,
       ELFDATA2LSB=1,EV_CURRENT=1,ET_DYN=3,EM_AARCH64=183,
       PT_LOAD=1,PT_DYNAMIC=2,PF_X=1,PF_W=2,PF_R=4,
       STB_LOCAL=0,STB_GLOBAL=1,STB_WEAK=2,STT_NOTYPE=0,STT_OBJECT=1,STT_FUNC=2,
       SHN_UNDEF=0,SHN_ABS=0xfff1,SHN_LORESERVE=0xff00,DF_SYMBOLIC=2 };
enum { DT_NULL=0, DT_NEEDED=1, DT_PLTRELSZ=2, DT_HASH=4, DT_STRTAB=5, DT_SYMTAB=6,
       DT_RELA=7, DT_RELASZ=8, DT_RELAENT=9, DT_STRSZ=10, DT_SYMENT=11, DT_INIT=12,
       DT_SONAME=14, DT_SYMBOLIC=16, DT_REL=17, DT_RELSZ=18, DT_PLTREL=20,
       DT_TEXTREL=22, DT_JMPREL=23, DT_INIT_ARRAY=25, DT_INIT_ARRAYSZ=27,
       DT_FLAGS=30, DT_VERSYM=0x6ffffff0, DT_VERDEF=0x6ffffffc,
       DT_VERDEFNUM=0x6ffffffd, DT_VERNEED=0x6ffffffe, DT_VERNEEDNUM=0x6fffffff };
#define DT_GNU_HASH 0x6ffffef5
#define ELF64_ST_TYPE(x) ((x)&15)
#define ELF64_ST_BIND(x) ((x)>>4)
#define ELF64_R_SYM(x) ((x)>>32)
#define ELF64_R_TYPE(x) ((uint32_t)(x))
enum { R_AARCH64_ABS64=257, R_AARCH64_GLOB_DAT=1025,
       R_AARCH64_JUMP_SLOT=1026, R_AARCH64_RELATIVE=1027 };
typedef struct {
    unsigned char e_ident[16];
    uint16_t e_type,e_machine;
    uint32_t e_version;
    uint64_t e_entry,e_phoff,e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize,e_phentsize,e_phnum,e_shentsize,e_shnum,e_shstrndx;
} Elf64_Ehdr;
typedef struct {
    uint32_t p_type,p_flags;
    uint64_t p_offset,p_vaddr,p_paddr,p_filesz,p_memsz,p_align;
} Elf64_Phdr;
typedef struct { int64_t d_tag; union { uint64_t d_val,d_ptr; } d_un; } Elf64_Dyn;
typedef struct { int32_t d_tag; union { uint32_t d_val,d_ptr; } d_un; } Elf32_Dyn;
typedef struct {
    uint32_t st_name;
    uint8_t st_info,st_other;
    uint16_t st_shndx;
    uint64_t st_value,st_size;
} Elf64_Sym;
typedef struct {
    uint32_t st_name,st_value,st_size;
    uint8_t st_info,st_other;
    uint16_t st_shndx;
} Elf32_Sym;
typedef struct { uint64_t r_offset,r_info; int64_t r_addend; } Elf64_Rela;
typedef struct { uint16_t vd_version,vd_flags,vd_ndx,vd_cnt;
                 uint32_t vd_hash,vd_aux,vd_next; } Elf64_Verdef;
typedef struct { uint32_t vda_name,vda_next; } Elf64_Verdaux;
typedef struct { uint16_t vn_version,vn_cnt; uint32_t vn_file,vn_aux,vn_next; } Elf64_Verneed;
typedef struct { uint32_t vna_hash; uint16_t vna_flags,vna_other;
                 uint32_t vna_name,vna_next; } Elf64_Vernaux;
_Static_assert(sizeof(Elf64_Ehdr)==64 && sizeof(Elf64_Phdr)==56 &&
               sizeof(Elf64_Dyn)==16 && sizeof(Elf64_Sym)==24 &&
               sizeof(Elf64_Rela)==24 && sizeof(Elf64_Verneed)==16 &&
               sizeof(Elf64_Vernaux)==16 && sizeof(Elf32_Sym)==16,"ELF layout");
