/* A frame remains owned by the worker until the main thread acknowledges
 * submission. Neither console nor framebuffer APIs run on the VM thread. */
enum { BOOT_RUNNING, BOOT_FRAME, BOOT_DONE };
typedef struct {
    BootControl control;
    FILE *log;
    atomic_int state;
    const uint8_t *pixels;
    unsigned width,height;
    bool submitted;
} BootJob;

static bool offer_frame(const uint8_t *pixels,unsigned width,unsigned height,void *arg)
{
    BootJob *job=arg;
    if (boot_cancelled(&job->control)) return false;
    job->pixels=pixels;job->width=width;job->height=height;
    atomic_store(&job->state,BOOT_FRAME);
    while (atomic_load(&job->state)==BOOT_FRAME) svcSleepThread(1000000);
    return job->submitted;
}

static void boot_worker(void *arg)
{
    BootJob *job=arg;
    probe_startup_display(job->log,offer_frame,job,&job->control);
    atomic_store(&job->state,BOOT_DONE);
}

static bool run_boot(FILE *log,ActivityDisplay *display,PadState *pad)
{
    BootJob job={.log=log};
    Thread thread;
    Result rc=threadCreate(&thread,boot_worker,&job,NULL,8u*1024u*1024u,0x2c,-2);
    if (R_SUCCEEDED(rc)) {
        rc=threadStart(&thread);
        if (!R_SUCCEEDED(rc)) threadClose(&thread);
    }
    if (!R_SUCCEEDED(rc)) {
        printf("VM worker unavailable (0x%08x)\n",(unsigned)rc);
        fprintf(log,"apple_startup=fail_worker\nworker_error=%08x\n",(unsigned)rc);
        return true;
    }
#ifdef LUNARIA_MOCK_DISPLAY
    mock_booting=true;
#endif
    puts("Starting application. Press + to stop.");
    consoleUpdate(NULL);
    unsigned tick=0;
    while (atomic_load(&job.state)!=BOOT_DONE) {
        if (!boot_cancelled(&job.control)) {
            bool quit=!appletMainLoop();
            if (!quit) {
                padUpdate(pad);
                quit=(padGetButtonsDown(pad)&HidNpadButton_Plus)!=0;
            }
            if (quit) atomic_store(&job.control.cancel,true);
        }
        if (atomic_load(&job.state)==BOOT_FRAME) {
            job.submitted=!boot_cancelled(&job.control) &&
                display_activity(job.pixels,job.width,job.height,display);
            atomic_store(&job.state,BOOT_RUNNING);
        }
        if (!(tick++%10) && !display->active && !boot_cancelled(&job.control)) {
            printf("\rLibraries %u  JNI %u  ARM64 %u M steps    ",
                atomic_load(&job.control.loaded),atomic_load(&job.control.completed),
                atomic_load(&job.control.steps)/1000000);
            consoleUpdate(NULL);
        }
        svcSleepThread(16000000);
    }
#ifdef LUNARIA_MOCK_DISPLAY
    mock_booting=false;
#endif
    threadWaitForExit(&thread);
    threadClose(&thread);
    fprintf(log,"boot_worker=joined\nboot_cancelled=%s\n",boot_cancelled(&job.control)?"yes":"no");
    unsigned loads=atomic_load(&job.control.loaded),calls=atomic_load(&job.control.completed);
    fprintf(log,"boot_final_loads=%u\nboot_final_jni=%u\nboot_jni_steps=%u\n",
            loads,calls,job.control.jni_steps);
    if (!display->active && !boot_cancelled(&job.control)) {
        printf("\rLibraries %u  JNI %u  ARM64 steps in JNI %u        \n%s\n",
               loads,calls,job.control.jni_steps,job.control.summary[0]?job.control.summary:"See probe.log");
        consoleUpdate(NULL);
    }
    return !boot_cancelled(&job.control);
}
