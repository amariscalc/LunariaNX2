#pragma once
#include <string.h>

/* This describes the single guest ABI, never the machine running Lunaria. */
#define GUEST_ABI "arm64-v8a"
#define GUEST_ARCH "aarch64"
static inline unsigned guest_sdk(unsigned minimum)
{
    return minimum==32?32:30;
}
static inline const char *guest_property(unsigned sdk,const char *name)
{
    if (!strcmp(name,"ro.product.cpu.abi") || !strcmp(name,"ro.product.cpu.abilist") ||
        !strcmp(name,"ro.product.cpu.abilist64")) return GUEST_ABI;
    if (!strcmp(name,"ro.arch")) return GUEST_ARCH;
    if (!strcmp(name,"ro.build.version.sdk")) return sdk==32?"32":"30";
    if (!strcmp(name,"ro.build.version.release")) return sdk==32?"12":"11";
    return "";
}
