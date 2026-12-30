#include "pcm_track.h"
#include <switch.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

enum { PCM_PAGE=4096, SLOT_BYTES=PCM_BLOCK*4 };
_Static_assert(SLOT_BYTES%PCM_PAGE==0,"AudioOut buffer alignment");

typedef struct {
    AudioOutBuffer desc;
    unsigned frames;
    bool submitted;
} Slot;

struct PcmTrack {
    Slot slots[PCM_SLOTS];
    unsigned rate, channels, cursor, phase;
    int16_t prev[2];
    uint64_t accepted, released;
    uint32_t error;
    int state;
    bool service, started, finishing, stopping;
};

static bool record(PcmTrack *t,Result rc)
{
    if (R_SUCCEEDED(rc)) return true;
    if (!t->error) t->error=(uint32_t)rc;
    return false;
}

static bool device_open(PcmTrack *t)
{
    if (!record(t,audoutInitialize())) return false;
    t->service=true;
    if (audoutGetSampleRate()!=PCM_RATE || audoutGetChannelCount()!=2 ||
        audoutGetPcmFormat()!=PcmFormat_Int16) {
        t->error=0xf001;
        return false;
    }
    return true;
}

static void device_close(PcmTrack *t)
{
    if (!t->service) return;
    if (t->started) record(t,audoutStopAudioOut());
    bool flushed=false;
    record(t,audoutFlushAudioOutBuffers(&flushed));
    /* Close the service before freeing, recycling or clearing any pages. */
    audoutExit();
    t->service=t->started=false;
}

unsigned pcm_min_buffer(unsigned rate,unsigned channels)
{
    if ((rate!=44100 && rate!=48000) || (channels!=1 && channels!=2)) return 0;
    return (PCM_SLOTS*PCM_BLOCK*rate/PCM_RATE)*channels*2;
}

PcmTrack *pcm_open(unsigned rate,unsigned channels,unsigned bytes,uint32_t *error)
{
    if (!error) return NULL;
    *error=0;
    unsigned capacity=pcm_min_buffer(rate,channels);
    if (!capacity || !bytes || bytes>capacity || bytes%(channels*2)) {
        *error=0xf002;
        return NULL;
    }
    PcmTrack *t=calloc(1,sizeof *t);
    if (!t) { *error=0xf003; return NULL; }
    t->rate=rate; t->channels=channels; t->state=PCM_STOPPED;
    for (unsigned i=0;i<PCM_SLOTS;i++) {
        Slot *s=&t->slots[i];
        s->desc.buffer=memalign(PCM_PAGE,SLOT_BYTES);
        if (!s->desc.buffer) { *error=0xf003; pcm_close(t); return NULL; }
        s->desc.buffer_size=SLOT_BYTES;
        memset(s->desc.buffer,0,SLOT_BYTES);
    }
    if (!device_open(t)) { *error=t->error; pcm_close(t); return NULL; }
    return t;
}

void pcm_close(PcmTrack *t)
{
    if (!t) return;
    device_close(t);
    for (unsigned i=0;i<PCM_SLOTS;i++) free(t->slots[i].desc.buffer);
    free(t);
}

uint32_t pcm_error(const PcmTrack *t) { return t ? t->error : 0xf004; }
int pcm_state(const PcmTrack *t) { return t ? t->state : 0; }
uint64_t pcm_output(const PcmTrack *t) { return t ? t->released : 0; }

bool pcm_drained(const PcmTrack *t)
{
    if (!t || !t->finishing || t->error) return false;
    for (unsigned i=0;i<PCM_SLOTS;i++) if (t->slots[i].frames) return false;
    return true;
}

uint64_t pcm_head(const PcmTrack *t)
{
    if (!t) return 0;
    if (pcm_drained(t)) return t->accepted;
    return t->released * t->rate / PCM_RATE;
}

static bool submit(PcmTrack *t)
{
    Slot *s=&t->slots[t->cursor];
    if (!s->frames || s->submitted) return true;
    s->desc.data_size=s->frames*4;
    s->desc.data_offset=0;
    if (!record(t,audoutAppendAudioOutBuffer(&s->desc))) return false;
    s->submitted=true;
    t->cursor=(t->cursor+1)%PCM_SLOTS;
    return true;
}

bool pcm_tick(PcmTrack *t)
{
    if (!t || !t->service || t->error) return false;
    for (unsigned i=0;i<PCM_SLOTS;i++) {
        AudioOutBuffer *done=NULL;
        u32 count=0;
        if (!record(t,audoutGetReleasedAudioOutBuffer(&done,&count))) return false;
        if (!count) break;
        unsigned k=0;
        while (k<PCM_SLOTS && &t->slots[k].desc!=done) k++;
        if (count!=1 || k==PCM_SLOTS || !t->slots[k].submitted) {
            t->error=0xf005;
            return false;
        }
        Slot *s=&t->slots[k];
        t->released+=s->frames;
        s->frames=0;
        s->submitted=false;
    }
    /* A short write should still play when no full buffer is outstanding. */
    if (t->started && !t->finishing && t->slots[t->cursor].frames) {
        bool queued=false;
        for (unsigned i=0;i<PCM_SLOTS;i++) queued|=t->slots[i].submitted;
        if (!queued && !submit(t)) return false;
    }
    if (t->stopping && pcm_drained(t)) {
        if (t->started && !record(t,audoutStopAudioOut())) return false;
        t->started=false;
        t->stopping=t->finishing=false;
        t->accepted=t->released=t->phase=0;
    }
    return true;
}

bool pcm_play(PcmTrack *t)
{
    if (!t || t->error || t->stopping) return false;
    if (!t->started && !record(t,audoutStartAudioOut())) return false;
    t->started=true;
    t->state=PCM_PLAYING;
    return true;
}

bool pcm_pause(PcmTrack *t)
{
    if (!t || t->error || t->stopping) return false;
    if (t->started && !record(t,audoutStopAudioOut())) return false;
    t->started=false;
    t->state=PCM_PAUSED;
    return true;
}

bool pcm_flush(PcmTrack *t)
{
    if (!t || t->error) return false;
    if (t->state==PCM_PLAYING) return true; /* Android ignores it during play. */
    device_close(t);
    if (t->error) return false;
    for (unsigned i=0;i<PCM_SLOTS;i++) {
        t->slots[i].frames=0;
        t->slots[i].submitted=false;
    }
    t->accepted=t->released=t->cursor=t->phase=0;
    t->stopping=t->finishing=false;
    return device_open(t);
}

bool pcm_finish(PcmTrack *t)
{
    if (!t || t->error || !submit(t)) return false;
    t->finishing=true;
    return true;
}

bool pcm_stop(PcmTrack *t)
{
    if (!t || t->error) return false;
    if (t->stopping) return true;
    if (!t->started) {
        t->state=PCM_STOPPED;
        return pcm_flush(t);
    }
    if (!pcm_finish(t)) return false;
    t->stopping=true;
    t->state=PCM_STOPPED;
    return pcm_tick(t);
}

static int16_t sample(const unsigned char *p)
{
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1]<<8));
}

/* The rational accumulator and previous source frame survive all write calls.
 * Reserve space for every output frame before consuming the next input frame. */
int pcm_write(PcmTrack *t,const void *data,size_t frames)
{
    if (!t || (!data && frames) || t->error || t->finishing || t->stopping) return -1;
    const unsigned char *bytes=data;
    size_t i=0;
    for (;i<frames;i++) {
        Slot *s=&t->slots[t->cursor];
        unsigned phase=t->phase+PCM_RATE;
        if (s->submitted) break;
        if (PCM_BLOCK-s->frames<phase/t->rate &&
            t->slots[(t->cursor+1)%PCM_SLOTS].submitted) break;
        const unsigned char *p=bytes+i*2*t->channels;
        int16_t cur[2]={sample(p),sample(p+2*(t->channels-1))};
        if (!t->accepted) memcpy(t->prev,cur,sizeof cur);
        while (phase>=t->rate) {
            phase-=t->rate;
            s=&t->slots[t->cursor];
            int16_t *out=(int16_t *)s->desc.buffer+s->frames*2;
            for (unsigned ch=0;ch<2;ch++) {
                int64_t value=(int64_t)t->prev[ch]*phase+(int64_t)cur[ch]*(PCM_RATE-phase);
                out[ch]=(int16_t)(value/PCM_RATE);
            }
            if (++s->frames==PCM_BLOCK && !submit(t)) return -1;
        }
        memcpy(t->prev,cur,sizeof cur);
        t->phase=phase;
        t->accepted++;
    }
    return (int)i;
}
