#define LUNARIA_MOCK_DISPLAY 1
/* Linux smoke test of main() and the console log writer. Never used by the NRO. */
#pragma once
#include <pthread.h>
#include "audio_mock.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef uint64_t u64;
typedef unsigned Result;
typedef struct { int step; } PadState;
typedef struct { pthread_t t; void (*fn)(void *); void *arg; } Thread;
enum { HidNpadButton_R=32,HidNpadButton_A=1,HidNpadButton_Plus=2,HidNpadButton_X=4,HidNpadButton_Y=8,HidNpadButton_B=16,HidNpadStyleSet_NpadStandard=0 };
#define R_SUCCEEDED(rc) ((rc)==0)
#include <unistd.h>
static _Thread_local bool mock_booting;
static bool mock_boot_quit;
static inline void svcSleepThread(int64_t ns) { if (mock_booting) usleep(1000); (void)ns; }
static inline void consoleInit(void *x) { (void)x; }
static inline void consoleUpdate(void *x) { (void)x; if (!mock_booting) mock_advance(); }
static inline void consoleExit(void *x) { (void)x; }
static inline void padConfigureInput(int n,int style) { (void)n; (void)style; }
static inline void padInitializeDefault(PadState *p) { p->step=0; }
static inline void padUpdate(PadState *p) { if (!mock_booting) ++p->step; }
static inline u64 padGetButtonsDown(PadState *p) {
    if (mock_booting) return mock_boot_quit ? HidNpadButton_Plus : 0;
    if (p->step==179) return HidNpadButton_R;
    if (p->step==1) return HidNpadButton_A;
    if (p->step==2) return HidNpadButton_X;
    if (p->step==30 || p->step==38) return HidNpadButton_Y;
    if (p->step==170) return HidNpadButton_X;
    if (p->step==176) return HidNpadButton_B;
    return p->step==180 ? HidNpadButton_Plus : 0;
}
static inline bool appletMainLoop(void) { static int ticks; return mock_booting || ++ticks<185; }
static inline Result threadCreate(Thread *t,void (*fn)(void *),void *arg,void *stack,
                                  size_t n,int priority,int cpu) {
    (void)stack; (void)n; (void)priority; (void)cpu;
    t->fn=fn; t->arg=arg; return 0;
}
static inline void *mock_worker(void *arg) { Thread *t=arg; t->fn(t->arg); return NULL; }
static inline Result threadStart(Thread *t) { return (unsigned)pthread_create(&t->t,NULL,mock_worker,t); }
static inline Result threadWaitForExit(Thread *t) { return (unsigned)pthread_join(t->t,NULL); }
static inline void threadClose(Thread *t) { (void)t; }
#include <stdlib.h>
typedef uint32_t u32;
typedef struct { uint8_t *pixels; } Framebuffer;
#define PIXEL_FORMAT_RGBA_8888 1
static inline void *nwindowGetDefault(void) { return NULL; }
static inline Result framebufferCreate(Framebuffer *fb,void *win,unsigned w,unsigned h,unsigned fmt,unsigned buffers)
{
    (void)win;(void)fmt;(void)buffers;
    fb->pixels=malloc((w*4+32)*h);
    return !fb->pixels;
}
static inline Result framebufferMakeLinear(Framebuffer *fb) { return !fb->pixels; }
static inline void *framebufferBegin(Framebuffer *fb,u32 *stride) { *stride=1280*4+32; return fb->pixels; }
static inline void framebufferEnd(Framebuffer *fb) { (void)fb; }
static inline void framebufferClose(Framebuffer *fb) { free(fb->pixels); }
