#include "apk.h"
/* Staging and relocation of the selected Android support libraries.
 * Supports little-endian AArch64 ET_DYN with a SysV or GNU hash and explicit RELA.
 * A staged image is NOT a dlopen handle. A missing import stays unresolved. */
#include "ndk_image.h"
#include "bionic_heap.h"
#include <elf.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SPAN (16u*1024u*1024u)
#define MAX_SYMBOLS 65536u
#define MAX_RELAS 131072u
#define MAX_LOAD 16u
#define MAX_VERSIONS 64u
#define MAX_HEADERS 128u

struct NdkImage {
    uint64_t bias,xml_strlen,onload;
    bool xml,jni,unresolved,onload_done;
    unsigned support;
    struct NdkImage *dependencies[SUPPORT_MAX+2];
    uint64_t symtab,strtab,strsz,versym,verdef,verdef_count;
    uint32_t symbols,*index;
    uint64_t init_array,init_count,init;
    struct GuestCPU *cpu;
    unsigned char *data;
    size_t size;
    Elf64_Phdr load[MAX_LOAD];
    unsigned count;
    uint64_t memcpy_slot, strlen_slot, strtol_slot, reg_slot, finish_slot, decode_slot;
};

struct version { const char *provider,*name; };
struct context {
    NdkImage *im;
    NdkReport *stats;
    FILE *log;
    uint64_t symtab, strtab, strsz, versym;
    uint32_t symbols;
    struct version versions[MAX_VERSIONS];
    unsigned char *seen_imports;
    unsigned char *seen_targets;
};

static bool fits(uint64_t a, uint64_t n, uint64_t size)
{
    return a<=size && n<=size-a;
}

static const Elf64_Phdr *segment(const NdkImage *im,uint64_t va,uint64_t n)
{
    if (!im || !fits(va,n,im->size)) return NULL;
    for (unsigned i=0;i<im->count;i++) {
        const Elf64_Phdr *p=&im->load[i];
        if (va>=p->p_vaddr && fits(va-p->p_vaddr,n,p->p_memsz)) return p;
    }
    return NULL;
}

/* Tables must be file-backed and immutable during relocation. */
static const unsigned char *table(const NdkImage *im, uint64_t va,uint64_t bytes)
{
    const Elf64_Phdr *p=segment(im,va,bytes);
    if (!p || (p->p_flags & PF_W) ||
        !fits(va-p->p_vaddr,bytes,p->p_filesz)) return NULL;
    return im->data+va;
}

static bool read_table(const NdkImage *im,uint64_t va,void *out,size_t bytes)
{
    const unsigned char *t=table(im,va,bytes);
    if (!t) return false;
    memcpy(out,t,bytes);
    return true;
}

bool ndk_read64(const NdkImage *im,uint64_t offset,uint64_t *value)
{
    if (!value || !segment(im,offset,8)) return false;
    memcpy(value,im->data+offset,8);
    return true;
}

static const char *label(struct context *ctx,uint64_t off)
{
    if (off>=ctx->strsz) return NULL;
    const char *s=(const char *)ctx->im->data+ctx->strtab+off;
    size_t max=(size_t)(ctx->strsz-off);
    if (max>4096) max=4096;
    for (size_t i=0;i<max;i++) {
        unsigned char c=(unsigned char)s[i];
        if (!c) return i ? s : NULL;
        if (c<33 || c>126 || c=='/' || c=='\\') return NULL;
    }
    return NULL;
}

static bool versions(struct context *ctx,uint64_t pos,uint64_t count)
{
    if (count>MAX_VERSIONS || (count && (!pos || !ctx->versym))) return false;
    for (uint64_t i=0;i<count;i++) {
        Elf64_Verneed v;
        if (!read_table(ctx->im,pos,&v,sizeof v) || v.vn_version!=1 ||
            !v.vn_cnt || v.vn_cnt>MAX_VERSIONS || !v.vn_aux) return false;
        const char *lib=label(ctx,v.vn_file);
        if (!lib) return false;
        uint64_t at=pos+v.vn_aux;
        for (unsigned j=0;j<v.vn_cnt;j++) {
            Elf64_Vernaux a;
            if (!read_table(ctx->im,at,&a,sizeof a)) return false;
            unsigned key=a.vna_other&0x7fff;
            if (key<2 || key>=MAX_VERSIONS || ctx->versions[key].name) return false;
            const char *name=label(ctx,a.vna_name);
            if (!name) return false;
            ctx->versions[key]=(struct version){lib,name};
            if (j+1<v.vn_cnt && !a.vna_next) return false;
            at+=a.vna_next;
        }
        if (i+1<count && !v.vn_next) return false;
        pos+=v.vn_next;
    }
    return true;
}

/* Build a per-image index once. Preserve ELF symbol order on collisions. */
#define BUCKETS 2048u
static unsigned bucket(const char *s)
{
    unsigned v=0;
    while (*s) v=v*31+(unsigned char)*s++;
    return v%BUCKETS;
}
/* Resolve versioned references only against the requested provider's own
 * definitions. Version indexes are local to each ELF image. */
static bool defines_version(struct context *ctx,unsigned index,const char *wanted)
{
    NdkImage *im=ctx->im;
    uint16_t key;
    uint64_t pos=im->verdef;
    if (!im->versym || !pos || im->verdef_count>MAX_VERSIONS ||
        !read_table(im,im->versym+2ull*index,&key,sizeof key)) return false;
    key&=0x7fff;
    if (key<2) return false;
    for (unsigned i=0;i<im->verdef_count;i++) {
        Elf64_Verdef def;
        if (!read_table(im,pos,&def,sizeof def) || def.vd_version!=1 || !def.vd_cnt) return false;
        if (def.vd_ndx==key) {
            Elf64_Verdaux aux;
            if (def.vd_aux<sizeof def || !read_table(im,pos+def.vd_aux,&aux,sizeof aux)) return false;
            const char *name=label(ctx,aux.vda_name);
            return name && !strcmp(name,wanted);
        }
        if (def.vd_next<sizeof def) break;
        pos+=def.vd_next;
    }
    return false;
}
static uint64_t find_export(NdkImage *im,const char *wanted,int64_t add,const char *version)
{
    if (!im || !im->symbols) return 0;
    struct context ctx={.im=im,.strtab=im->strtab,.strsz=im->strsz};
    if (!im->index) {
        uint32_t *idx=calloc(BUCKETS+im->symbols,sizeof *idx);
        if (!idx) return 0;
        for (unsigned i=im->symbols-1;i;i--) {
            Elf64_Sym symbol;
            if (!read_table(im,im->symtab+i*sizeof symbol,&symbol,sizeof symbol)) {free(idx);return 0;}
            if (!symbol.st_shndx || ELF64_ST_BIND(symbol.st_info)==0) continue;
            const char *name=label(&ctx,symbol.st_name);
            if (!name) continue;
            unsigned h=bucket(name);
            idx[BUCKETS+i]=idx[h];idx[h]=i;
        }
        im->index=idx;
    }
    for (unsigned i=im->index[bucket(wanted)];i;i=im->index[BUCKETS+i]) {
        Elf64_Sym symbol;
        if (!read_table(im,im->symtab+i*sizeof symbol,&symbol,sizeof symbol)) return 0;
        const char *name=label(&ctx,symbol.st_name);
        if (!name || strcmp(wanted,name)) continue;
        if (version && *version && !defines_version(&ctx,i,version)) continue;
        if (version && !*version) {
            /* dlsym without an explicit version selects the default export. */
            unsigned visibility=symbol.st_other&3,bind=ELF64_ST_BIND(symbol.st_info);
            if ((visibility!=0 && visibility!=3) || (bind!=STB_GLOBAL && bind!=STB_WEAK)) continue;
            uint16_t key=1;
            if (im->versym && !read_table(im,im->versym+2ull*i,&key,sizeof key)) return 0;
            if (!key || (key&0x8000)) continue;
        }
        if (!segment(im,symbol.st_value,1)) return 0;
        return im->bias+symbol.st_value+(uint64_t)add;
    }
    return 0;
}

static uint64_t guest_export(void *image,const char *name)
{
    return find_export(image,name,0,"");
}
static uint64_t exported(NdkImage *im,const char *wanted,int64_t add)
{
    return find_export(im,wanted,add,NULL);
}

static bool import_symbol(struct context *ctx,uint32_t index,const Elf64_Sym *s,
                          const Elf64_Rela *rel)
{
    NdkReport *r=ctx->stats;
    NdkImage *im=ctx->im;
    unsigned bind=ELF64_ST_BIND(s->st_info);
    if (bind!=STB_WEAK && bind!=STB_GLOBAL) return false;
    const char *name=label(ctx,s->st_name);
    if (!name) return false;
    uint16_t ver=0;
    if (ctx->versym && !read_table(im,ctx->versym+2ull*index,&ver,sizeof ver))
        return false;
    ver&=0x7fff;
    if (ver>=MAX_VERSIONS || (ver>1 && !ctx->versions[ver].name)) return false;
    const char *lib=ver>1 ? ctx->versions[ver].provider : "-";
    const char *version=ver>1 ? ctx->versions[ver].name : "-";
    if (im->xml && !strcmp(lib,"-") && !strcmp(version,"-")) lib="libz.so";
    const bool weak=bind==STB_WEAK;
    uint64_t code=0;
    if ((ELF64_ST_TYPE(s->st_info)==(!strcmp(name,"__sF")?STT_OBJECT:STT_FUNC)) &&
        (!rel->r_addend || ELF64_R_TYPE(rel->r_info)==R_AARCH64_ABS64)) {
        code=bionic_lookup(lib,version,name);
        if (code) code+=(uint64_t)rel->r_addend;
    }
    if (im->support>=6 && !strcmp(lib,"-") && (!strcmp(name,"__android_log_vprint") || !strcmp(name,"__android_log_print") || !strcmp(name,"__android_log_write")))
        code=bionic_lookup("liblog.so","LIBC",name);
    if (im->support>=6 && !strcmp(lib,"libxml2.so") && !strncmp(version,"LIBXML2_",8))
        code=exported(im->dependencies[6],name,rel->r_addend);
    if (im->support>=6 && !strcmp(lib,"-") && !code) code=bionic_lookup("libz.so","-",name);
    if (im->support && !code && ver>1) {
        unsigned provider=ndk_support_index(lib);
        for (unsigned i=0;provider && i<SUPPORT_MAX+2 && !code;i++) {
            NdkImage *dep=im->dependencies[i];
            if (dep && dep->support==provider)
                code=find_export(dep,name,rel->r_addend,version);
        }
    }
    if (im->support && !strcmp(lib,"-")) {
        for (unsigned i=0;i<SUPPORT_MAX+2 && !code;i++)
            code=exported(im->dependencies[i],name,rel->r_addend);
    }
    if (im->support && !strcmp(lib,"libc.so") && !strcmp(version,"LIBC") &&
        ELF64_ST_TYPE(s->st_info)==STT_OBJECT && !rel->r_addend) {
        if (!strcmp(name,"tzname")) code=BIONIC_STDIO+7200;
        if (!strcmp(name,"timezone")) code=BIONIC_STDIO+7216;
        if (!strcmp(name,"optarg")) code=BIONIC_STDIO+20700;
        if (!strcmp(name,"stdout")) code=BIONIC_STDIO+21120;
    }
    if (!ctx->seen_imports[index]) {
        ctx->seen_imports[index]=1;
        if (!weak) {
            ++r->required_symbols;
            if (code) ++r->bridged_symbols;
            else ++r->missing_symbols;
        }
        if (ctx->log) fprintf(ctx->log,"%s_import=%s provider=%s version=%s state=%s\n",im->support?"support":im->xml?"xml":"ndk",
                              name,lib,version,code?"bridge":weak?"weak_zero":"pending");
    }
    if (!code && !weak) {
        ++r->pending;
        memset(im->data+rel->r_offset,0,8);
        return true;
    }
    if (code) {
        ++r->bridge;
        if (!strcmp(name,"memcpy")) im->memcpy_slot=rel->r_offset;
        if (!strcmp(name,"__cxa_atexit")) im->reg_slot=rel->r_offset;
        if (!strcmp(name,"__cxa_finalize")) im->finish_slot=rel->r_offset;
        if (!strcmp(name,"mbrtowc")) im->decode_slot=rel->r_offset;
        if (!strcmp(name,"strlen")) im->strlen_slot=rel->r_offset;
        if (!strcmp(name,"strtol")) im->strtol_slot=rel->r_offset;
    } else {
        ++r->weak_zero;
        code=(uint64_t)rel->r_addend;
    }
    memcpy(im->data+rel->r_offset,&code,8);
    return true;
}

static bool relocate(struct context *ctx,uint64_t start,uint64_t bytes)
{
    if (!bytes) return true;
    if (!start || bytes%sizeof(Elf64_Rela) || bytes/sizeof(Elf64_Rela)>MAX_RELAS)
        return false;
    NdkImage *im=ctx->im;
    const unsigned char *src=table(im,start,bytes);
    if (!src) return false;
    for (uint64_t i=0;i<bytes;i+=sizeof(Elf64_Rela)) {
        Elf64_Rela rel;
        memcpy(&rel,src+i,sizeof rel);
        uint64_t off=rel.r_offset;
        uint32_t type=ELF64_R_TYPE(rel.r_info), idx=(uint32_t)ELF64_R_SYM(rel.r_info);
        if (!type) continue;
        const Elf64_Phdr *p=segment(im,off,8);
        if (!p || !(p->p_flags&PF_W) || (off%8) || ctx->seen_targets[off/8])
            return false;
        ctx->seen_targets[off/8]=1;
        uint64_t value;
        if (type==R_AARCH64_RELATIVE) {
            /* B + A is a value. Segment checks apply to the store and later dereferences. */
            if (idx)
                return false;
            value=im->bias+(uint64_t)rel.r_addend;
            ++ctx->stats->relative;
        } else {
            if (type!=R_AARCH64_ABS64 && type!=R_AARCH64_GLOB_DAT &&
                type!=R_AARCH64_JUMP_SLOT) return false;
            if (!idx || idx>=ctx->symbols) return false;
            Elf64_Sym s;
            if (!read_table(im,ctx->symtab+idx*sizeof s,&s,sizeof s)) return false;
            unsigned kind=ELF64_ST_TYPE(s.st_info);
            if (kind!=STT_FUNC && kind!=STT_OBJECT && kind!=STT_NOTYPE) return false;
            if (s.st_shndx==SHN_UNDEF) {
                if (!import_symbol(ctx,idx,&s,&rel)) return false;
                continue;
            }
            if (s.st_shndx==SHN_ABS) value=s.st_value;
            else {
                if (s.st_shndx>=SHN_LORESERVE || !segment(im,s.st_value,s.st_size))
                    return false;
                value=im->bias+s.st_value;
            }
            value+=(uint64_t)rel.r_addend;
            ++ctx->stats->local;
        }
        memcpy(im->data+off,&value,8);
    }
    return true;
}

static const char *const support_names[SUPPORT_MAX+1]={
    NULL,"libicudata_sv_apple.so","libicuuc_sv_apple.so","libicui18n_sv_apple.so",
    "libBlocksRuntime.so","libdispatch.so","libCoreFoundation.so","libmediaplatform.so",
    "libCoreADI.so","libCoreFP.so","libCoreLSKD.so","libFPDIFor3P.so","libstoreapi.so",
    "libdaapkit.so","libmedialibrarycore.so","libandroidappmusic.so","libAMSKit.so"
};
unsigned ndk_support_index(const char *name)
{
    if (!name) return 0;
    for (unsigned i=1;i<=SUPPORT_MAX;i++) if (!strcmp(name,support_names[i])) return i;
    return 0;
}

/* GNU hash stores a chain for each hashed symbol, ending each bucket
 * with a low bit. Find the last occupied bucket's end, even without DT_HASH. */
static bool gnu_count(NdkImage *im,uint64_t address,uint32_t *count)
{
    uint32_t h[4];
    if (!address || !read_table(im,address,h,sizeof h) || !h[0] || !h[2] ||
        h[0]>MAX_SYMBOLS || h[1]>MAX_SYMBOLS || h[2]>MAX_SYMBOLS || (h[2]&(h[2]-1))) return false;
    uint64_t base=address+16+8ull*h[2],chains=base+4ull*h[0];
    if (!table(im,address,chains-address)) return false;
    uint32_t last=0;
    for (unsigned i=0;i<h[0];i++) {
        uint32_t first;
        if (!read_table(im,base+4ull*i,&first,4) || first>=MAX_SYMBOLS ||
            (first && first<h[1])) return false;
        if (first>last) last=first;
    }
    if (!last) { *count=h[1];return *count!=0; }
    for (unsigned i=last;i<MAX_SYMBOLS;i++) {
        uint32_t v;
        if (!read_table(im,chains+4ull*(i-h[1]),&v,4)) return false;
        if (v&1) { *count=i+1;return true; }
    }
    return false;
}

static bool dynamic(struct context *ctx,const Elf64_Phdr *dyn)
{
    uint64_t tags[32]={0},vn=0,vn_count=0,gnu=0;
    NdkImage *im=ctx->im;
    const Elf64_Phdr *p=segment(im,dyn->p_vaddr,dyn->p_filesz);
    if (!p || p->p_offset+dyn->p_vaddr-p->p_vaddr!=dyn->p_offset ||
        !fits(dyn->p_vaddr-p->p_vaddr,dyn->p_filesz,p->p_filesz) ||
        !dyn->p_filesz || dyn->p_filesz%sizeof(Elf64_Dyn) ||
        dyn->p_filesz>8192*sizeof(Elf64_Dyn)) return false;
    bool end=false;
    for (size_t i=0;i<dyn->p_filesz;i+=sizeof(Elf64_Dyn)) {
        Elf64_Dyn d;
        memcpy(&d,im->data+dyn->p_vaddr+i,sizeof d);
        uint64_t x=d.d_un.d_val;
        if (d.d_tag==DT_NULL) { end=true; break; }
        /* REL, RELR, Android packed relocations and text relocations require
         * separate models. Never present those as a complete RELA result. */
        switch (d.d_tag) {
            case 0x6ffffef5: gnu=x;break;
            case DT_VERSYM: im->versym=ctx->versym=x; break;
            case DT_VERDEF: im->verdef=x; break;
            case DT_VERDEFNUM: im->verdef_count=x; break;
            case DT_VERNEED: vn=x; break;
            case DT_VERNEEDNUM: vn_count=x; break;
            case DT_REL: case DT_RELSZ: case DT_TEXTREL:
            case 35: case 36: case 37:
            case 0x6000000f: case 0x60000010: case 0x60000011: case 0x60000012:
            case 0x6fffe000: case 0x6fffe001: case 0x6fffe003: return false;
            default:
                if (d.d_tag>=0 && d.d_tag<32) tags[d.d_tag]=x;
                break;
        }
    }
    ctx->symtab=tags[DT_SYMTAB];
    ctx->strtab=tags[DT_STRTAB];
    ctx->strsz=tags[DT_STRSZ];
    uint32_t hash[2];
    if (!end || !ctx->strtab || !ctx->strsz || !table(im,ctx->strtab,ctx->strsz) ||
        !tags[DT_SONAME] || !ctx->symtab ||
        !(tags[DT_HASH]?read_table(im,tags[DT_HASH],hash,sizeof hash):gnu_count(im,gnu,&hash[1])) || !hash[1] ||
        hash[1]>MAX_SYMBOLS || tags[DT_SYMENT]!=sizeof(Elf64_Sym) ||
        !table(im,ctx->symtab,hash[1]*sizeof(Elf64_Sym)) ||
        (ctx->versym && !table(im,ctx->versym,hash[1]*2ull))) return false;
    const char *soname=label(ctx,tags[DT_SONAME]);

    if (!soname || strcmp(soname,im->support?support_names[im->support]:im->xml?"libxml2.so":"libc++_shared.so")) return false;
    im->symtab=ctx->symtab;im->strtab=ctx->strtab;im->strsz=ctx->strsz;im->symbols=hash[1];
    ctx->symbols=hash[1];
    for (unsigned i=1;i<ctx->symbols;i++) {
        Elf64_Sym symbol;
        if (!read_table(im,ctx->symtab+i*sizeof symbol,&symbol,sizeof symbol)) return false;
        if (symbol.st_shndx==SHN_UNDEF || ELF64_ST_TYPE(symbol.st_info)!=STT_FUNC) continue;
        const char *name=label(ctx,symbol.st_name);
        if (!name) continue;
        if (!strcmp(name,"JNI_OnLoad")) {
            const Elf64_Phdr *code=segment(im,symbol.st_value,4);
            if (!code || !(code->p_flags&PF_X) || (symbol.st_value&3) || im->jni) return false;
            im->jni=true;
            im->onload=im->bias+symbol.st_value;
        }
        if (im->xml && !strcmp(name,"xmlStrlen")) im->xml_strlen=im->bias+symbol.st_value;
    }
    if (im->support==1) {
        if (ctx->symbols!=2 || tags[DT_RELASZ] || tags[DT_PLTRELSZ] || tags[DT_INIT] || tags[DT_INIT_ARRAYSZ]) return false;
        for (unsigned i=0;i<im->count;i++) if (im->load[i].p_flags&PF_X) return false;
        uint64_t addr=exported(im,"icudt__sv_apple57_dat",0);
        const unsigned char *data=table(im,addr-im->bias,24);
        return data && data[2]==0xda && data[3]==0x27 && !memcmp(data+12,"CmnD",4);
    }
    if (!versions(ctx,vn,vn_count)) return false;
    ctx->seen_imports=calloc(ctx->symbols,1);
    ctx->seen_targets=calloc((im->size+7)/8,1);
    if (!ctx->seen_imports || !ctx->seen_targets ||
        (tags[DT_RELASZ] && tags[DT_RELAENT]!=sizeof(Elf64_Rela)) ||
        (tags[DT_PLTRELSZ] && tags[DT_PLTREL]!=DT_RELA) ||
        (tags[DT_RELA] && !tags[DT_RELASZ]) ||
        (tags[DT_JMPREL] && !tags[DT_PLTRELSZ]) ||
        !(tags[DT_RELASZ] || tags[DT_PLTRELSZ]) ||
        !relocate(ctx,tags[DT_RELA],tags[DT_RELASZ]) ||
        !relocate(ctx,tags[DT_JMPREL],tags[DT_PLTRELSZ])) return false;
    uint64_t n=tags[DT_INIT_ARRAYSZ];
    if (n && (!tags[DT_INIT_ARRAY] || n%8 || !segment(im,tags[DT_INIT_ARRAY],n)))
        return false;
    im->init_array=tags[DT_INIT_ARRAY];im->init_count=n/8;im->init=tags[DT_INIT];
    ctx->stats->constructors=(unsigned)(n/8)+(tags[DT_INIT]!=0);
    return true;
}

static bool map_segments(AppFile *f,NdkImage *im,Elf64_Phdr *dyn)
{
    Elf64_Ehdr h;
    if (app_seek(f,0,SEEK_END)) return false;
    long total=(long)f->pos;
    if (total<0 || (uint64_t)total>MAX_SPAN || app_seek(f,0,SEEK_SET) ||
        app_read(&h,1,sizeof h,f)!=sizeof h || memcmp(h.e_ident,ELFMAG,SELFMAG) ||
        h.e_ident[EI_CLASS]!=ELFCLASS64 || h.e_ident[EI_DATA]!=ELFDATA2LSB ||
        h.e_ident[EI_VERSION]!=EV_CURRENT || h.e_version!=EV_CURRENT ||
        h.e_machine!=EM_AARCH64 || h.e_type!=ET_DYN || h.e_ehsize!=sizeof h ||
        !h.e_phnum || h.e_phnum>MAX_HEADERS || h.e_phentsize!=sizeof(Elf64_Phdr) ||
        !fits(h.e_phoff,h.e_phnum*sizeof(Elf64_Phdr),(uint64_t)total) ||
        app_seek(f,(long)h.e_phoff,SEEK_SET)) return false;
    bool found=false;
    for (unsigned i=0;i<h.e_phnum;i++) {
        Elf64_Phdr p;
        if (app_read(&p,1,sizeof p,f)!=sizeof p) return false;
        if (p.p_type==PT_DYNAMIC) {
            if (found) return false;
            *dyn=p;
            found=true;
        }
        if (p.p_type!=PT_LOAD || !p.p_memsz) continue;
        if (im->count==MAX_LOAD || p.p_filesz>p.p_memsz ||
            !fits(p.p_offset,p.p_filesz,(uint64_t)total) ||
            !fits(p.p_vaddr,p.p_memsz,MAX_SPAN) ||
            ((p.p_flags&PF_W) && (p.p_flags&PF_X))) return false;
        uint64_t align=p.p_align;
        if (align>1 && ((align&(align-1)) || p.p_vaddr%align!=p.p_offset%align))
            return false;
        for (unsigned j=0;j<im->count;j++) {
            const Elf64_Phdr *q=&im->load[j];
            if (p.p_vaddr<q->p_vaddr+q->p_memsz && q->p_vaddr<p.p_vaddr+p.p_memsz)
                return false;
        }
        im->load[im->count++]=p;
        if (p.p_vaddr+p.p_memsz>im->size) im->size=(size_t)(p.p_vaddr+p.p_memsz);
    }
    if (!found || !im->size) return false;
    im->data=calloc(1,im->size);
    if (!im->data) return false;
    for (unsigned i=0;i<im->count;i++) {
        const Elf64_Phdr *p=&im->load[i];
        if (app_seek(f,(long)p->p_offset,SEEK_SET) ||
            app_read(im->data+p->p_vaddr,1,p->p_filesz,f)!=p->p_filesz) return false;
    }
    return true;
}

#include "ndk_cpu.inc"
void ndk_discard(NdkImage *im)
{
    if (im) { cpu_free(im->cpu); free(im->index); free(im->data); free(im); }
}

static NdkImage *prepare(const char *file,NdkReport *r,FILE *log,bool xml,unsigned icu,NdkImage **deps)
{
    if (!r) return NULL;
    *r=(NdkReport){0};
    struct context ctx={.stats=r,.log=log};
    Elf64_Phdr dyn={0};
    AppFile *f=file ? app_open(file) : NULL;
    const char *why="open_failed";
    if (!f) goto fail;
    ctx.im=calloc(1,sizeof *ctx.im);
    if (ctx.im) {
        ctx.im->xml=xml;ctx.im->support=icu;
        if (deps) memcpy(ctx.im->dependencies,deps,sizeof ctx.im->dependencies);
        ctx.im->bias=icu?ICU_BASE+icu*ICU_STRIDE:xml?XML_BASE:NDK_GUEST_BASE;
    }
    why="unsupported_segments";
    if (!ctx.im || !map_segments(f,ctx.im,&dyn)) goto fail;
    r->segments=ctx.im->count;
    why="unsupported_dynamic_or_relocations";
    if (!dynamic(&ctx,&dyn)) goto fail;
    ctx.im->unresolved=r->pending || r->missing_symbols;
    free(ctx.seen_imports); free(ctx.seen_targets);
    app_close(f);
    if (log && icu) {
        fprintf(log,"support_%u_required=%u\nsupport_%u_resolved=%u\nsupport_%u_missing=%u\nsupport_%u_constructors=%u\n",
            icu,r->required_symbols,icu,r->bridged_symbols,icu,r->missing_symbols,icu,r->constructors);
    } else if (log && xml) {
        fprintf(log,"xml_required=%u\nxml_resolved=%u\nxml_missing=%u\nxml_relocations=%u\n",
            r->required_symbols,r->bridged_symbols,r->missing_symbols,r->relative+r->local+r->weak_zero+r->bridge+r->pending);
    } else if (log) {
        fprintf(log,"ndk_stage=relocated\nndk_segments=%u\nndk_constructors_discovered=%u\n"
                    "ndk_relative=%u\nndk_local=%u\nndk_weak_zero=%u\n"
                    "ndk_bridge_slots=%u\nndk_pending_slots=%u\nndk_required_symbols=%u\n"
                    "ndk_bridged_symbols=%u\nndk_missing_symbols=%u\nndk_native_host_execution=no\n",
                r->segments,r->constructors,r->relative,r->local,r->weak_zero,
                r->bridge,r->pending,r->required_symbols,r->bridged_symbols,r->missing_symbols);
    }
    return ctx.im;
fail:
    if (f) app_close(f);
    free(ctx.seen_imports); free(ctx.seen_targets); ndk_discard(ctx.im);
    *r=(NdkReport){0};
    snprintf(r->error,sizeof r->error,"%s",why);
    if (log) fprintf(log,"%s_stage=unsupported reason=%s\n",xml?"xml":"ndk",why);
    return NULL;
}

static void *test_memory(void *ctx,uint64_t p,size_t n,bool write)
{
    if (p<0x1000 || p>=0x1040 || n>0x1040-p || (write && p<0x1020)) return NULL;
    return (unsigned char *)ctx+(p-0x1000);
}

static bool consume_test_exit(void *ctx,uint64_t fn,uint64_t arg)
{
    unsigned *count=ctx;
    if (fn!=19 || arg!=2-*count) return false;
    ++*count;
    return true;
}

static bool check_extra(const NdkImage *im,BionicBus *bus,unsigned char *mem)
{
    uint64_t reg,finish,decode,r;
    if (!ndk_read64(im,im->reg_slot,&reg) || !ndk_read64(im,im->finish_slot,&finish) ||
        !ndk_read64(im,im->decode_slot,&decode)) return false;
    unsigned calls=0;
    BionicExits exits={.context=&calls,.call=consume_test_exit};
    BionicBus local=*bus;
    local.exits=&exits;
    for (unsigned j=1;j<=2;j++)
        if (!bionic_dispatch(&local,reg,(uint64_t[]){19,j,7},&r) || r) return false;
    if (!bionic_dispatch(&local,finish,(uint64_t[]){7,0,0},&r) || calls!=2 || exits.used) return false;
    memcpy(mem,"\xf0\x9f\x8e\xa7",4);
    memset(mem+40,0,4);
    uint64_t a[]={0x1020,0x1000,2,0x1028};
    if (!bionic_dispatch_args(&local,decode,a,4,&r) || r!=UINT64_MAX-1) return false;
    a[1]+=2;
    if (!bionic_dispatch_args(&local,decode,a,4,&r) || r!=2) return false;
    uint32_t cp;
    memcpy(&cp,mem+32,4);
    return cp==0x1f3a7;
}

static bool check_imports(const NdkImage *im,BionicHeap *heap)
{
    /* Follow actual relocated slots, using only private test data. */
    unsigned char mem[64]="Lunaria";
    BionicBus bus={.context=mem,.memory=test_memory,.heap=heap};
    uint64_t copy,length,r,args[3]={0x1020,0x1000,8};
    bool ok=im && im->memcpy_slot && im->strlen_slot &&
        ndk_read64(im,im->memcpy_slot,&copy) && ndk_read64(im,im->strlen_slot,&length) &&
        bionic_dispatch(&bus,copy,args,&r) && r==0x1020 && !memcmp(mem,mem+32,8) &&
        bionic_dispatch(&bus,length,args,&r) && r==7;
    if (!ok || !im->strtol_slot) return ok;
    memcpy(mem,"48000 Hz",9);
    uint64_t parse,end;
    if (!ndk_read64(im,im->strtol_slot,&parse) ||
        !bionic_dispatch(&bus,parse,(uint64_t[]){0x1000,0x1020,10},&r)) return false;
    memcpy(&end,mem+32,8);
    if (r!=48000 || end!=0x1005 || heap->guest_errno) return false;
    if (!im->reg_slot && !im->finish_slot && !im->decode_slot) return true;
    return im->reg_slot && im->finish_slot && im->decode_slot && check_extra(im,&bus,mem);
}

bool ndk_import_selftest(const NdkImage *im)
{
    BionicHeap *heap=calloc(1,sizeof *heap);
    if (!heap) return false;
    bool ok=check_imports(im,heap);
    bionic_heap_clear(heap);
    free(heap);
    return ok;
}

NdkImage *ndk_prepare_cxx(const char *path,NdkReport *r,FILE *log)
{
    return prepare(path,r,log,false,0,NULL);
}
NdkImage *ndk_link_xml(NdkImage *cxx,const char *path,NdkReport *r,FILE *log)
{
    if (!cxx || !cxx->cpu || !cxx->cpu->ready || cxx->cpu->xml) return NULL;
    NdkImage *xml=prepare(path,r,log,true,0,NULL);
    if (!xml || xml->jni || !xml->xml_strlen || r->constructors || r->pending || r->missing_symbols) {
        ndk_discard(xml);return NULL;
    }
    Cpu *c=cxx->cpu;
    c->xml=xml;
    Reg p=STACK_START+32;
    const char *samples[]={"","Lunaria","a\xc3\xb1o"};
    for (unsigned i=0;i<3;i++) {
        size_t k=strlen(samples[i]);
        memcpy(c->stack+32,samples[i],k+1);
        if (!guest_call(c,xml->xml_strlen,p) || c->x[0]!=k) {
            c->xml=NULL;ndk_discard(xml);return NULL;
        }
    }
    if (!android_publish_library(c->bus.runtime,"libxml2.so",xml,guest_export)) {
        c->xml=NULL;ndk_discard(xml);return NULL;
    }
    if (log) fprintf(log,"xml_strlen=pass\nxml_cases=3\n");
    return xml;
}

bool ndk_link_support(NdkImage *cxx,unsigned k,const char *path,FILE *log,AndroidJNI call,void *context)
{
    if (!cxx || !cxx->cpu || !cxx->cpu->ready || !k || k>SUPPORT_MAX) return false;
    Cpu *c=cxx->cpu;
    NdkImage *im=c->support[k-1];
    if (!im) {
        if (k>1 && k<=7 && !c->support[k-2]) return false;
        NdkImage *deps[SUPPORT_MAX+2]={cxx,c->support[0],c->support[1]};
        if (k>=6) { deps[3]=c->support[2];deps[4]=c->support[3];deps[5]=c->support[4];deps[6]=c->xml; }
        if (k>=7) for (unsigned j=5;j<SUPPORT_MAX;j++) deps[j+2]=c->support[j];
        if (k==5) { deps[0]=c->support[3];deps[1]=deps[2]=NULL; }
        NdkReport report={0};
        im=prepare(path,&report,log,false,k,deps);
        if (!im || report.pending || im->init || im->init_count>256) {
            ndk_discard(im);return false;
        }
        c->support[k-1]=im;
        unsigned done=0;
        while (done<im->init_count) {
            Reg p;
            if (!ndk_read64(im,im->init_array+8*done,&p) || !guest_call(c,p,0)) break;
            done++;
        }
        if (done!=im->init_count && log) fprintf(log,"support_stop=%" PRIx64 " steps=%u\n",c->pc-im->bias,c->steps);
        if (log) fprintf(log,"support_%u_completed=%u\n",k,done);
        if (done==im->init_count && log) fprintf(log,"support_%u_total_steps=%u\n",k,c->steps);
        if (done!=im->init_count) {c->ready=false;return false;}
    }
    if (!android_publish_library(c->bus.runtime,support_names[k],im,guest_export)) return false;
    /* A transitive DT_NEEDED edge runs ELF constructors. Java loads alone
     * request the module's JNI_OnLoad callback. */
    if (call && im->jni && !im->onload_done) {
        Reg *vm=c->vm_tables;
        vm[0]=APP_VM+128; vm[1]=APP_VM+256;
        for (unsigned i=3;i<8;i++) vm[16+i]=JNI_TABLE_BASE+8*(234+i);
        for (unsigned i=4;i<234;i++) vm[32+i]=JNI_TABLE_BASE+8*i;
        c->app_call=call;c->app_context=context;
        c->in_onload=true;
        Reg args[]={APP_VM,0};
        unsigned before=c->steps;
        bool returned=guest_args(c,im->onload,args,2);
        c->in_onload=false;
        unsigned version=returned?(uint32_t)c->x[0]:0;
        bool accepted=returned && (version==0x10002 || version==0x10004 || version==0x10006);
        if (log) fprintf(log,"support_%u_jni_onload=%s version=0x%x steps=%u\n",k,
                         accepted?"returned":returned?"bad_version":"blocked",version,c->steps-before);
        if (!accepted) { c->ready=false;return false; }
        im->onload_done=true;
    }
    return true;
}
AndroidRuntime *ndk_runtime(NdkImage *im) {return im && im->cpu?im->cpu->bus.runtime:NULL;}

/* JNI short name first, then the parameter-qualified name. Restrict resolution
 * to loaded support libraries and a guest executable segment. */
NdkCallStatus ndk_java_method(NdkImage *im,const char *short_name,const char *long_name,
                     const uint64_t *args,unsigned n,uint64_t *result)
{
    Cpu *c=im?im->cpu:NULL;
    if (!c || !c->ready || !short_name || !long_name || !args || !result ||
        n<1 || n>7 || !c->app_call || c->in_onload) return NDK_BLOCKED;
    Reg fn=0;
    for (unsigned pass=0;pass<2 && !fn;pass++) {
        for (unsigned i=0;i<SUPPORT_MAX && !fn;i++) {
            NdkImage *lib=c->support[i];
            if (!lib || (lib->jni && !lib->onload_done)) continue;
            fn=exported(lib,pass?long_name:short_name,0);
            if (!fn) continue;
            const Elf64_Phdr *p=segment(lib,fn-lib->bias,4);
            if (!p || !(p->p_flags&PF_X) || (fn&3)) return NDK_BLOCKED;
        }
    }
    if (!fn) return NDK_UNRESOLVED;
    Reg registers[8]={APP_ENV};
    memcpy(registers+1,args,n*sizeof *args);
    c->in_onload=true;
    unsigned before=c->steps;
    c->step_limit=before<128000000u?before+128000000u:256000000u;
    bool ok=guest_args(c,fn,registers,n+1);
    if (c->control) {
        c->control->jni_steps+=c->steps-before;
        atomic_store(&c->control->steps,c->steps);
    }
    if (c->log) fprintf(c->log,"dex_jni_steps=%u\n",c->steps-before);
    c->in_onload=false;
    if (!ok) {c->ready=false;return NDK_BLOCKED;}
    *result=c->x[0];return NDK_RETURNED;
}
