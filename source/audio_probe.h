#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>

typedef struct AudioProbe AudioProbe;
AudioProbe *audio_test_begin(FILE *log);
bool audio_test_pause(AudioProbe *p);
int audio_test_tick(AudioProbe *p); /* 0 running, 1 drained, -1 error */
void audio_test_end(AudioProbe *p, const char *reason);
