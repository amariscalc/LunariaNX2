#pragma once
#include "apk.h"
typedef struct {
    char package[128],application[256],activity[256],version[64];
    unsigned min_sdk,target_sdk,version_code;
} LaunchInfo;
bool manifest_parse(const uint8_t *data,size_t length,LaunchInfo *out);
