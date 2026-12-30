/* Deterministic simulated AudioOut. Only synthetic test vectors enter this file. */
#include "audio_mock.h"
#include <assert.h>
#include <string.h>

int mock_alive,mock_fault;
unsigned mock_frames;
int16_t mock_audio[160000*2];
static AudioOutBuffer *queue[4];
static unsigned pending,ready;
static bool running;

void mock_reset(void)
{
    assert(!mock_alive);
    pending=ready=mock_frames=mock_fault=0;
    memset(mock_audio,0,sizeof mock_audio);
    running=false;
}

unsigned audoutInitialize(void)
{
    assert(!mock_alive);
    if (mock_fault==1) return 0x1234;
    mock_alive=1;
    return 0;
}
void audoutExit(void)
{
    assert(mock_alive);
    mock_alive=0;
    running=false;
    pending=ready=0;
}

u32 audoutGetSampleRate(void) { return mock_fault==2 ? 44100 : 48000; }
u32 audoutGetChannelCount(void) { return 2; }
unsigned audoutGetPcmFormat(void) { return PcmFormat_Int16; }
unsigned audoutStartAudioOut(void)
{
    assert(mock_alive && !running);
    if (mock_fault==3) return 0x3456;
    running=true;
    return 0;
}
unsigned audoutStopAudioOut(void)
{
    assert(mock_alive && running);
    running=false;
    return 0;
}
unsigned audoutAppendAudioOutBuffer(AudioOutBuffer *s)
{
    assert(mock_alive && s && s->buffer);
    assert((uintptr_t)s->buffer%4096==0 && s->buffer_size%4096==0);
    assert(s->data_size && !(s->data_size%4) && !s->data_offset && s->data_size<=s->buffer_size);
    assert(pending<4);
    for (unsigned i=0;i<pending;i++) assert(queue[i]!=s && queue[i]->buffer!=s->buffer);
    if (mock_fault==4) return 0x4567;
    queue[pending++]=s;
    return 0;
}
void mock_advance(void)
{
    if (!running || ready>=pending) return;
    AudioOutBuffer *s=queue[ready++];
    assert(mock_frames+s->data_size/4<=160000);
    memcpy(mock_audio+mock_frames*2,s->buffer,s->data_size);
    mock_frames+=(unsigned)s->data_size/4;
}
unsigned audoutGetReleasedAudioOutBuffer(AudioOutBuffer **s,u32 *count)
{
    assert(mock_alive);
    *count=0;
    *s=NULL;
    if (mock_fault==5) return 0x5678;
    if (!ready) return 0;
    *s=mock_fault==6 ? NULL : queue[0];
    *count=1;
    --ready;
    --pending;
    memmove(queue,queue+1,sizeof(queue[0])*pending);
    return 0;
}
unsigned audoutFlushAudioOutBuffers(bool *flushed)
{
    assert(mock_alive);
    *flushed=pending!=0;
    pending=ready=0;
    return 0;
}
