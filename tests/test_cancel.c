#include "ndk_image.c"
#include <assert.h>
#include <pthread.h>
static void *stop(void *p)
{
    BootControl *ctl=p;
    while (!atomic_load(&ctl->steps)) usleep(100);
    atomic_store(&ctl->cancel,true);
    return NULL;
}
int main(void)
{
    Cpu *c=calloc(1,sizeof *c);assert(c);
    NdkImage image;
    uint32_t loop=0x14000000;
    init_fixture(&image,c,(unsigned char*)&loop,sizeof loop);
    image.cpu=c;
    BootControl ctl={0};
    ndk_attach_control(&image,&ctl);
    c->step_limit=128000000;
    pthread_t t;
    assert(!pthread_create(&t,NULL,stop,&ctl));
    assert(!guest_call(c,image.bias,0));
    assert(!pthread_join(t,NULL));
    assert(c->steps<c->step_limit && c->steps==atomic_load(&ctl.steps));
    assert(!guest_call(c,image.bias,0));
    printf("PASS cancellation during ARM64 loop after %u steps\n",c->steps);
    free(c);
}
