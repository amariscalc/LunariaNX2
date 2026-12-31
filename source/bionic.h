/* Minimal Android C runtime for a data-only guest address space. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef void *(*GuestSpan)(void *context, uint64_t address, size_t bytes, bool write);
typedef struct BionicHeap BionicHeap;
typedef struct { uint64_t fn,arg,dso; } BionicExit;
typedef struct {
    BionicExit entries[128];
    unsigned used,depth;
    void *context;
    bool (*call)(void *,uint64_t,uint64_t);
} BionicExits;
typedef struct {
    struct AndroidRuntime *runtime;
    BionicExits *exits;
    void *context;
    GuestSpan memory;
    BionicHeap *heap;
} BionicBus;

/* Non-executable import identifiers, never native function pointers. */
uint64_t bionic_lookup(const char *provider, const char *version, const char *name);
bool bionic_dispatch(const BionicBus *bus, uint64_t id, const uint64_t args[3],
                     uint64_t *result);
bool bionic_selftest(void);
bool bionic_dispatch_args(const BionicBus *,uint64_t,const uint64_t *,size_t,uint64_t *);

#define BIONIC_STDIO UINT64_C(0x7000f1000000)
typedef struct AndroidRuntime AndroidRuntime;
typedef bool (*GuestCallback)(void *,uint64_t,const uint64_t *,size_t,uint64_t *);
AndroidRuntime *android_create(void);
void android_profile(AndroidRuntime *,unsigned);
void android_destroy(AndroidRuntime *);
void android_callback(AndroidRuntime *,GuestCallback,void *);
bool android_attach(AndroidRuntime *,unsigned);
bool android_finish_thread(AndroidRuntime *,uint64_t);
bool android_select(AndroidRuntime *,unsigned);
bool android_stopped(const AndroidRuntime *);
void *bionic_address(const BionicBus *,uint64_t,uint64_t,bool);
bool android_module(AndroidRuntime *,uint64_t);
bool android_waiting(const AndroidRuntime *);
void android_fp_result(const AndroidRuntime *,uint64_t [2]);
const char *bionic_name(uint64_t);
void android_math_args(AndroidRuntime *,uint64_t,uint64_t);
unsigned android_current(const AndroidRuntime *);
typedef struct AndroidStream AndroidStream;
AndroidStream *android_stream_open(AndroidRuntime *,const char *,bool,bool);
void android_stream_close(void *);
int android_stream_read(AndroidStream *,void *,size_t);
bool android_stream_write(AndroidStream *,const void *,size_t);
size_t android_stream_available(AndroidStream *);
int android_file_mode(AndroidRuntime *,const char *,bool);
bool android_file_rename(AndroidRuntime *,const char *,const char *);
bool android_file_delete(AndroidRuntime *,const char *);
size_t android_file_length(AndroidRuntime *,const char *);
int android_file_create(AndroidRuntime *,const char *);
bool android_canonical_path(AndroidRuntime *,const char *,char *,size_t);
bool android_app_dirs(AndroidRuntime *,const char *);
bool android_file_access(AndroidRuntime *,const char *,unsigned);
int android_file_children(AndroidRuntime *,const char *,const char **,unsigned);

/* Libraries owned and pinned by the current guest VM. Never dispatch to host libdl. */
typedef uint64_t (*GuestExport)(void *image,const char *name);
bool android_publish_library(AndroidRuntime *,const char *,void *,GuestExport);
typedef struct { unsigned opens,missing,symbols,unresolved,closes; } GuestLinkStats;
GuestLinkStats android_link_stats(const AndroidRuntime *);
