#include <assert.h>
#include <string.h>
#include <switch.h>
#include "window.h"
typedef struct {bool active;} ActivityDisplay;
static bool mock_summary;
static pthread_t owner;
static uint8_t sample[4]={1,2,3,4};
static bool display_activity(const uint8_t *frame,unsigned w,unsigned h,void *arg)
{
    assert(pthread_equal(pthread_self(),owner));
    assert(w==1 && h==1 && frame==sample);
    ((ActivityDisplay*)arg)->active=true;
    return true;
}
void probe_startup_display(FILE *log,PresentFrame show,void *context,BootControl *ctl)
{
    (void)log;
    assert(!pthread_equal(pthread_self(),owner));
    if (mock_boot_quit) {
        while (!boot_cancelled(ctl)) usleep(1000);
        assert(!show(sample,1,1,context));
    } else if (mock_summary) {
        atomic_store(&ctl->loaded,7);
        atomic_store(&ctl->completed,5);
        ctl->jni_steps=1234;
    } else assert(show(sample,1,1,context));
}
#include "boot_worker.inc"
int main(void)
{
    owner=pthread_self();
    for (int quit=0;quit<2;quit++) {
        mock_boot_quit=quit;
        ActivityDisplay display={0};
        PadState pad={0};
        FILE *log=tmpfile();assert(log);
        assert(run_boot(log,&display,&pad)==!quit);
        assert(display.active==!quit);
        fclose(log);
    }
    mock_boot_quit=false;mock_summary=true;
    ActivityDisplay display={0};
    PadState pad={0};
    FILE *log=tmpfile();assert(log);
    assert(run_boot(log,&display,&pad) && !display.active);
    rewind(log);
    char data[256]={0};
    assert(fread(data,1,sizeof data-1,log)>0);
    assert(strstr(data,"boot_final_loads=7\nboot_final_jni=5\nboot_jni_steps=1234\n"));
    fclose(log);
    puts("PASS VM worker handoff, main thread presentation and cancellation");
}
