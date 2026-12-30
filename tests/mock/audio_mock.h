#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef uint32_t u32;
typedef struct AudioOutBuffer {
    struct AudioOutBuffer *next;
    void *buffer;
    uint64_t buffer_size,data_size,data_offset;
} AudioOutBuffer;
enum { PcmFormat_Int16=2 };

unsigned audoutInitialize(void);
void audoutExit(void);
u32 audoutGetSampleRate(void);
u32 audoutGetChannelCount(void);
unsigned audoutGetPcmFormat(void);
unsigned audoutStartAudioOut(void);
unsigned audoutStopAudioOut(void);
unsigned audoutAppendAudioOutBuffer(AudioOutBuffer *s);
unsigned audoutGetReleasedAudioOutBuffer(AudioOutBuffer **s,u32 *count);
unsigned audoutFlushAudioOutBuffers(bool *flushed);
void mock_advance(void);
void mock_reset(void);
extern int mock_alive, mock_fault;
extern unsigned mock_frames;
extern int16_t mock_audio[160000*2];
