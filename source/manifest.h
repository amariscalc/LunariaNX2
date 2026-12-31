#pragma once
#include "apk.h"
enum { MAX_PROVIDERS=12, MAX_PROVIDER_META=48, MAX_SERVICES=32 };
typedef struct {
    char name[256],authority[256],process[128];
    int32_t order;
    unsigned first,count;
    bool enabled,exported,grant;
} ProviderDecl;
typedef struct {
    char key[256],value[128];
    unsigned type,data;
} ProviderMeta;
typedef struct {
    ProviderDecl providers[MAX_PROVIDERS];
    struct { char name[256];unsigned first,count; } services[MAX_SERVICES];
    unsigned service_count;
    ProviderMeta metadata[MAX_PROVIDER_META];
    unsigned provider_count,metadata_count;
    char package[128],application[256],activity[256],version[64];
    unsigned min_sdk,target_sdk,version_code;
} LaunchInfo;
bool manifest_parse(const uint8_t *data,size_t length,LaunchInfo *out);
