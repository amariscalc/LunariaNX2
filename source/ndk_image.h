#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "bionic.h"
#include "boot_control.h"

/* In-memory model of Android support libraries, with a guest-only bias.
 * No host addresses, executable mappings, native calls or on-disk changes. */
#define NDK_GUEST_BASE UINT64_C(0x700010000000)
typedef struct NdkImage NdkImage;
typedef struct {
    unsigned segments, constructors;
    unsigned relative, local, weak_zero, bridge, pending;
    unsigned required_symbols, bridged_symbols, missing_symbols;
    char error[80];
} NdkReport;
NdkImage *ndk_prepare_cxx(const char *file, NdkReport *report, FILE *log);
void ndk_discard(NdkImage *image);
bool ndk_read64(const NdkImage *image, uint64_t offset, uint64_t *value);
bool ndk_import_selftest(const NdkImage *image);
void ndk_attach_control(NdkImage *,BootControl *);
bool ndk_initialize(NdkImage *,FILE *);

#define XML_BASE UINT64_C(0x700020000000)
NdkImage *ndk_link_xml(NdkImage *,const char *,NdkReport *,FILE *);

#define SUPPORT_MAX 16
#define ICU_BASE UINT64_C(0x700050000000)
#define ICU_STRIDE UINT64_C(0x02000000)
unsigned ndk_support_index(const char *soname);
typedef bool (*AndroidJNI)(void *,const BionicBus *,unsigned,uint64_t *);
bool ndk_link_support(NdkImage *,unsigned,const char *,FILE *,AndroidJNI,void *);

typedef struct {
    void *context;
    bool (*find)(void *,const char *);
    bool (*resolve)(void *,const char *,const char *);
    bool (*invoke)(void *,int32_t,int32_t *);
    bool (*invoke_long)(void *,uint64_t *);
} JniIntBridge;
bool ndk_jni_fixture(JniIntBridge *,uint32_t version,int32_t input,int32_t *output);

typedef struct GuestRegistration GuestRegistration;
GuestRegistration *ndk_register_fixture(JniIntBridge *);
bool ndk_invoke_long(GuestRegistration *,const char *,const char *,const char *,uint64_t,uint64_t *);
void ndk_unregister_fixture(GuestRegistration *);
bool ndk_fixture_onload(const unsigned char *,size_t,uint32_t *,size_t *);
bool ndk_roundtrip(GuestRegistration *,JniIntBridge *,uint64_t *);
AndroidRuntime *ndk_runtime(NdkImage *);
typedef enum { NDK_UNRESOLVED, NDK_RETURNED, NDK_BLOCKED } NdkCallStatus;
NdkCallStatus ndk_java_method(NdkImage *,const char *,const char *,const uint64_t *,unsigned,uint64_t *);
