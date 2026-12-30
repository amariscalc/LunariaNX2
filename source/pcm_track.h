/* A single streaming PCM16 track. Public AudioOut calls only. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PCM_STOPPED=1, PCM_PAUSED=2, PCM_PLAYING=3, PCM_RATE=48000,
       PCM_BLOCK=1024, PCM_SLOTS=4 };
typedef struct PcmTrack PcmTrack;
PcmTrack *pcm_open(unsigned rate, unsigned channels, unsigned buffer_bytes, uint32_t *error);
unsigned pcm_min_buffer(unsigned rate, unsigned channels);
int pcm_state(const PcmTrack *track);
uint32_t pcm_error(const PcmTrack *track);
bool pcm_play(PcmTrack *track);
bool pcm_pause(PcmTrack *track);
bool pcm_flush(PcmTrack *track);
bool pcm_stop(PcmTrack *track);
void pcm_close(PcmTrack *track);
/* Both count and return value are input frames, not samples or bytes. */
int pcm_write(PcmTrack *track,const void *little_endian_pcm,size_t frames);
bool pcm_tick(PcmTrack *track);
bool pcm_finish(PcmTrack *track);
bool pcm_drained(const PcmTrack *track);
uint64_t pcm_head(const PcmTrack *track);
uint64_t pcm_output(const PcmTrack *track);
