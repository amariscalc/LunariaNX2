#include "surface.h"
#include "window.h"
#include <stdlib.h>
#include <switch.h>
#include "probe_root.h"
#include "audio_probe.h"
#include "bionic.h"
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MANIFEST ROOT "apple/native-manifest.json"

bool probe_read_dex(void);
bool probe_execute_dex(int *actual);
bool probe_native(uint64_t *actual);
void probe_java_loader(FILE *log);
void probe_android_inventory(FILE *log);

static void worker(void *arg)
{
    *(uint32_t *)arg = UINT32_C(0xcafe1234);
}

static void check_package(void)
{
    puts("Checking application files...");
    consoleUpdate(NULL);
    printf("Package: %s\n",apk_mode());
    if (strcmp(apk_mode(),"loose")) return;
    FILE *file = fopen(MANIFEST, "rb");
    printf("Prepared package manifest: %s\n",file ? "present" : "missing");
    if (file) fclose(file);
}

// The text console and our linear buffer share one VI window.
static void show_resource(void)
{
    Icon icon;
    if (!icon_load(&icon)) {
        puts("Launcher image unavailable");
        return;
    }
    consoleExit(NULL);
    Framebuffer fb={0};
    bool shown=false;
    if (R_SUCCEEDED(framebufferCreate(&fb,nwindowGetDefault(),1280,720,PIXEL_FORMAT_RGBA_8888,2))) {
        if (R_SUCCEEDED(framebufferMakeLinear(&fb))) {
            u32 stride=0;
            uint8_t *frame=framebufferBegin(&fb,&stride);
            if (frame) {
                shown=icon_render(&icon,frame,1280,720,stride);
                framebufferEnd(&fb);
                if (shown) svcSleepThread(1500000000);
            }
        }
        framebufferClose(&fb);
    }
    free(icon.pixels);
    consoleInit(NULL);
    FILE *log=fopen(ROOT "probe.log","a");
    if (log) {
        fprintf(log,"icon_frame=%s side=%u\n",shown?"pass":"fail",icon.side);
        fclose(log);
    }
    printf("Launcher resource %u px: %s | Diagnostic only\n",icon.side,shown?"submitted":"failed");
    puts("R: resource   X: audio   Y: pause/resume   B: cancel   +: exit");
}

/* Only a frame from the launched Activity enters this path. The diagnostic
 * icon and host-only rendering cannot set the window presentation flag. */
typedef struct { Framebuffer fb; bool active; } ActivityDisplay;
static void close_activity(ActivityDisplay *display)
{
    framebufferClose(&display->fb);
    display->active=false;
    consoleInit(NULL);
}
static bool display_activity(const uint8_t *rgba,unsigned width,unsigned height,void *context)
{
    ActivityDisplay *display=context;
    Framebuffer *fb=&display->fb;
    consoleExit(NULL);
    if (!R_SUCCEEDED(framebufferCreate(fb,nwindowGetDefault(),width,height,PIXEL_FORMAT_RGBA_8888,2))) {
        consoleInit(NULL);return false;
    }
    if (R_SUCCEEDED(framebufferMakeLinear(fb))) {
        u32 stride=0;
        uint8_t *frame=framebufferBegin(fb,&stride);
        if (frame) {
            if (stride>=width*4) {
                for (unsigned y=0;y<height;y++)
                    memcpy(frame+(size_t)y*stride,rgba+(size_t)y*width*4,width*4);
#ifndef LUNARIA_MOCK_DISPLAY
                display->active=true;
#endif
            }
            framebufferEnd(fb);
        }
    }
    if (!display->active) close_activity(display);
    return display->active;
}

#include "boot_worker.inc"
int main(void)
{
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    puts("Lunaria NX2 0.28.0 - Android compatibility");
    puts("Apple Music startup test | @amariscalc\n");
    puts("NRO entry and console: PASS");
#ifndef LUNARIA_ZLIB
    puts("Missing zlib. XML initialization unavailable.");
#endif
    uint32_t marker = 0;
    Thread thread;
    Result rc = threadCreate(&thread, worker, &marker, NULL, 0x4000, 0x2c, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&thread);
        if (R_SUCCEEDED(rc)) rc = threadWaitForExit(&thread);
        threadClose(&thread);
    }
    const bool thread_ok = R_SUCCEEDED(rc) && marker == UINT32_C(0xcafe1234);
    printf("Worker thread: %s (0x%08x)\n", thread_ok ? "PASS" : "FAIL", (unsigned)rc);
    check_package();
    const bool bridge_ok=bionic_selftest();
    printf("Bionic memory test: %s\n",bridge_ok ? "PASS" : "FAIL");
    consoleUpdate(NULL);
    const bool dex_ok = probe_read_dex();
    printf("Lunaria DEX parser: %s\n", dex_ok ? "PASS" : "FAIL");
    int actual = 0;
    const bool execute_ok = dex_ok && probe_execute_dex(&actual);
    printf("Lunaria DEX execution: %s (%d, expected 55)\n", execute_ok ? "PASS" : "FAIL", actual);

    FILE *log = fopen(ROOT "probe.log", "w");
    bool log_ok = false;
    ActivityDisplay display={0};
    if (log) {
        int written = fprintf(log, "nro_entry=pass\nthread=%s\ndex_parser=%s\ndex_execute=%s\ndex_result=%d\n",
                              thread_ok ? "pass" : "fail", dex_ok ? "pass" : "fail", execute_ok ? "pass" : "fail", actual);
        fprintf(log,"runtime_version=0.28.0\nbionic_selftest=%s\n",bridge_ok?"pass":"fail");
        uint64_t native = 0;
        bool native_ok = probe_native(&native);
        printf("Dalvik to registered ARM64: %s\n",native_ok ? "PASS" : "FAIL");
        fprintf(log,"jni_registered_roundtrip=%s\n",native_ok?"pass":"fail");
        fprintf(log,"dex_native=%s\ndex_native_result=0x%016llx\n",native_ok ? "pass" : "fail",(unsigned long long)native);
        fflush(log);
        consoleUpdate(NULL);
        probe_java_loader(log);
        probe_android_inventory(log);
        bool resume_boot=run_boot(log,&display,&pad);
        int io_error = ferror(log);
        int closed = fclose(log);
        log_ok = written >= 0 && !io_error && closed == 0;
        if (!resume_boot) {
            if (display.active) close_activity(&display);
            consoleExit(NULL);return 0;
        }
    }
    if (display.active) {
        bool resume=false;
        while (appletMainLoop()) {
            padUpdate(&pad);
            u64 buttons=padGetButtonsDown(&pad);
            if (buttons&HidNpadButton_Plus) break;
            if (buttons&HidNpadButton_B) {resume=true;break;}
            svcSleepThread(16666667);
        }
        close_activity(&display);
        if (!resume) {consoleExit(NULL);return 0;}
    }
    printf("SD log write: %s\n", log_ok ? "PASS" : "FAIL");
    puts("Report: /switch/lunaria-probe/probe.log");
    puts("This build stops before sign-in and playback.");
    puts("X: test audio L/R   Y: pause/resume   B: cancel");
    puts("A: verify controller   R: launcher image   +: exit");
    AudioProbe *audio=NULL;
    FILE *audio_log=NULL;
    consoleUpdate(NULL);

    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 buttons = padGetButtonsDown(&pad);
        if (buttons & HidNpadButton_Plus) break;
        if ((buttons & HidNpadButton_R) && !audio) show_resource();
        if ((buttons & HidNpadButton_X) && !audio) {
            audio_log=fopen(ROOT "probe.log","a");
            audio=audio_test_begin(audio_log);
            puts(audio ? "PCM test: left, silence, right" : "Cannot start. Check audio.dex and AudioOut.");
            if (!audio && audio_log) { fclose(audio_log); audio_log=NULL; }
        }
        if (audio) {
            bool cancel=(buttons & HidNpadButton_B)!=0;
            bool failed=(buttons & HidNpadButton_Y) && !audio_test_pause(audio);
            int state=cancel || failed ? -1 : audio_test_tick(audio);
            if (state) {
                audio_test_end(audio,cancel?"cancelled":state>0?"drained":"failed");
                audio=NULL;
                if (audio_log) { fclose(audio_log); audio_log=NULL; }
                puts(cancel?"PCM test cancelled":state>0?"PCM buffers released":"PCM test failed");
            }
        }
        if (buttons & HidNpadButton_A) {
            puts("Controller A: PASS");
            if (audio_log) {
                fputs("controller_a=pass\n",audio_log);
                fflush(audio_log);
            } else if (log_ok && (log = fopen(ROOT "probe.log", "a"))) {
                fputs("controller_a=pass\n", log);
                fclose(log);
            }
        }
        consoleUpdate(NULL);
        svcSleepThread(audio ? 2000000 : 8000000);
    }
    if (audio) audio_test_end(audio,"exit");
    if (audio_log) fclose(audio_log);
    consoleExit(NULL);
    return 0;
}
