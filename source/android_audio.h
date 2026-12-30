/* Documented streaming subset of android.media.AudioTrack for a single VM. */
#pragma once
#include "pcm_track.h"
#include "dvm/dvm.h"

typedef struct {
    PcmTrack *pcm;
    dvm_ref owner;
    uint32_t device_error;
    unsigned channels, calls;
} AndroidAudio;

bool audio_external(void *user, struct dvm *vm, const char *cls,
                    const char *method, const char *sig, dvm_ref self,
                    const union dvm_value *args, int argc, union dvm_value *out);
void audio_dispose(AndroidAudio *audio);
