#include "android_audio.h"
#include "dvm/dvm_internal.h"
#include <string.h>

enum { BAD_VALUE=-2, INVALID_OPERATION=-3, DEAD_OBJECT=-6, WRITE_NON_BLOCKING=1,
       STREAM_MUSIC=3, MODE_STREAM=1, PCM16=2, MONO=4, STEREO=12 };

void audio_dispose(AndroidAudio *a)
{
    if (a->pcm && pcm_error(a->pcm)) a->device_error=pcm_error(a->pcm);
    pcm_close(a->pcm);
    a->pcm=NULL;
    a->owner=0;
}

static unsigned channels(int mask) { return mask==MONO ? 1 : mask==STEREO ? 2 : 0; }

static int write_pcm(AndroidAudio *a,struct dvm *vm,const union dvm_value *args,char kind)
{
    if (!a->pcm) return INVALID_OPERATION;
    struct dvm_object *array=dvm__obj(vm,args[0].l);
    int off=args[1].i, n=args[2].i;
    if (!array || array->kind!=DVM_OBJ_ARRAY || array->elem_kind!=kind ||
        off<0 || n<0 || (uint32_t)off>array->length ||
        (uint32_t)n>array->length-(uint32_t)off) return BAD_VALUE;
    if (args[3].i!=WRITE_NON_BLOCKING) return INVALID_OPERATION;
    unsigned width=kind=='B' ? 1 : 2;
    unsigned per_frame=2*a->channels/width;
    if (!pcm_tick(a->pcm)) return DEAD_OBJECT;
    const unsigned char *p=(const unsigned char *)array->data+(size_t)off*width;
    int frames=pcm_write(a->pcm,p,(unsigned)n/per_frame);
    if (frames<0) return pcm_error(a->pcm) ? DEAD_OBJECT : INVALID_OPERATION;
    return frames*(int)per_frame;
}

bool audio_external(void *user,struct dvm *vm,const char *cls,const char *method,
                    const char *sig,dvm_ref self,const union dvm_value *args,int argc,
                    union dvm_value *out)
{
    AndroidAudio *a=user;
    if (!a || strcmp(cls,"android/media/AudioTrack")) return false;
#define IS(m,s,n) (argc==(n) && !strcmp(method,m) && !strcmp(sig,s))
    ++a->calls;
    out->j=0;
    if (!self && IS("getMinBufferSize","(III)I",3)) {
        unsigned n=args[2].i==PCM16 ? pcm_min_buffer(args[0].i,channels(args[1].i)) : 0;
        out->i=n ? (int)n : BAD_VALUE;
        return true;
    }
    if (self && IS("<init>","(IIIIII)V",6)) {
        unsigned ch=channels(args[2].i);
        if (a->owner || args[0].i!=STREAM_MUSIC || args[3].i!=PCM16 ||
            args[5].i!=MODE_STREAM || !pcm_min_buffer(args[1].i,ch) || args[4].i<=0 ||
            (unsigned)args[4].i>pcm_min_buffer(args[1].i,ch) ||
            (unsigned)args[4].i%(ch*2)) {
            dvm__throw(vm,"java/lang/IllegalArgumentException","Unsupported AudioTrack configuration");
            return true;
        }
        a->channels=ch;
        a->owner=self;
        a->pcm=pcm_open(args[1].i,ch,args[4].i,&a->device_error);
        return true;
    }
    if (IS("getState","()I",0)) { out->i=(self && self==a->owner && a->pcm) ? 1 : 0; return true; }
    if (IS("release","()V",0)) {
        if (self && self==a->owner) audio_dispose(a);
        return true;
    }
    if (IS("write","([SIII)I",4) || IS("write","([BIII)I",4)) {
        out->i=(self && self==a->owner) ? write_pcm(a,vm,args,sig[2]) : INVALID_OPERATION;
        return true;
    }
    if (!self || self!=a->owner || !a->pcm) {
        dvm__throw(vm,"java/lang/IllegalStateException","AudioTrack unavailable");
        return true;
    }
    bool ok=true;
    if (IS("getPlayState","()I",0)) out->i=pcm_state(a->pcm);
    else if (IS("getPlaybackHeadPosition","()I",0)) {
        ok=pcm_tick(a->pcm);
        out->i=(int32_t)(uint32_t)pcm_head(a->pcm);
    }
    else if (IS("play","()V",0)) ok=pcm_play(a->pcm);
    else if (IS("pause","()V",0)) ok=pcm_pause(a->pcm);
    else if (IS("stop","()V",0)) ok=pcm_stop(a->pcm);
    else if (IS("flush","()V",0)) ok=pcm_flush(a->pcm);
    else {
        dvm__throw(vm,"java/lang/UnsupportedOperationException","AudioTrack.%s%s",method,sig);
        return true;
    }
    if (!ok) {
        a->device_error=pcm_error(a->pcm);
        dvm__throw(vm,"java/lang/IllegalStateException","AudioOut operation failed");
    }
    return true;
#undef IS
}
