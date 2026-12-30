#pragma once
#include "apk.h"
typedef struct { unsigned side; uint8_t *pixels; } Icon;
bool icon_load(Icon *icon);
bool icon_render(const Icon *icon,uint8_t *frame,unsigned w,unsigned h,size_t stride);
