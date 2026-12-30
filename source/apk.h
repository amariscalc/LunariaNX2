#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
typedef struct { uint8_t *data; size_t length, pos; } AppFile;
const char *apk_mode(void);
bool apk_active(void);
const char *apk_library(unsigned index);
bool app_exists(const char *path);
AppFile *app_open(const char *path);
void app_close(AppFile *f);
int app_seek(AppFile *f,long offset,int origin);
size_t app_read(void *dst,size_t unit,size_t count,AppFile *f);
AppFile *apk_icon(void);
