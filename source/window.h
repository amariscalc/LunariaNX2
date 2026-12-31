#pragma once
#include "boot_control.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

enum { WINDOW_WIDTH=1280, WINDOW_HEIGHT=720, VIEW_LIMIT=128 };
typedef bool (*PresentFrame)(const uint8_t *rgba,unsigned width,unsigned height,void *context);
typedef enum { BASIC_VIEW, FRAME_LAYOUT, LINEAR_LAYOUT, TEXT_VIEW } ViewKind;
typedef struct {
    uint32_t ref,context,text_ref;
    ViewKind kind;
    int id,visibility,width,height,pad[4];
    unsigned parent,first,last,next;
    bool vertical;
    uint32_t background,foreground;
    char text[128];
} GuestView;
typedef struct {
    GuestView nodes[VIEW_LIMIT+1];
    unsigned root,count;
} GuestWindow;
bool window_draw(const GuestWindow *,uint8_t *,unsigned,unsigned,size_t);
void probe_startup_display(FILE *,PresentFrame,void *,BootControl *);
