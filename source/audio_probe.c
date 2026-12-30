/* Synthetic, non-musical 1 kHz channel test. Independent of any account or APK. */
#include "audio_probe.h"
#include "android_audio.h"
#include "probe_root.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TRACK "Landroid/media/AudioTrack;"
#define SOURCE_HZ 44100
#define DURATION 3
#define SOURCE_FRAMES (SOURCE_HZ*DURATION)
#define PACKET 882
#define MAX_PACKETS 6

struct AudioProbe {
    struct dvm *vm;
    struct dvm_class *driver;
    AndroidAudio binding;
    dvm_ref track,block;
    unsigned submitted,stalls,last_head;
    unsigned packets;
    bool paused,finished;
    FILE *log;
};

static bool invoke(AudioProbe *p,const char *name,const char *sig,
                   const union dvm_value *args,int n,union dvm_value *out)
{
    struct dvm_method *m=dvm_find_method(p->vm,p->driver,name,sig);
    union dvm_value dummy={0};
    if (m && dvm_call(p->vm,m,0,args,n,out ? out : &dummy) && !dvm_exception(p->vm)) return true;
    if (p->log) fprintf(p->log,"pcm_dex_failed=%s\n",name);
    return false;
}

static bool control(AudioProbe *p,const char *name)
{
    union dvm_value a={.l=p->track};
    return invoke(p,name,"(" TRACK ")V",&a,1,NULL);
}

static bool query(AudioProbe *p,const char *name,unsigned *value)
{
    union dvm_value a={.l=p->track},r={0};
    if (!invoke(p,name,"(" TRACK ")I",&a,1,&r)) return false;
    *value=(uint32_t)r.i;
    return true;
}

AudioProbe *audio_test_begin(FILE *log)
{
    AudioProbe *p=calloc(1,sizeof *p);
    if (!p) return NULL;
    p->log=log;
    struct dvm_hooks hooks={.user=&p->binding,.call_external=audio_external};
    p->vm=dvm_create(&hooks);
    if (!p->vm) goto fail;
    dvm_set_step_limit(p->vm,100000);
    if (!dvm_add_dex(p->vm,ROOT "audio.dex")) goto fail;
    p->driver=dvm_find_class(p->vm,"probe/Audio");
    if (!p->driver) goto fail;
    union dvm_value args[6]={{.i=3},{.i=SOURCE_HZ},{.i=12},{.i=2},{.i=0},{.i=1}};
    union dvm_value r={0};
    if (!invoke(p,"minimum","(III)I",args+1,3,&r) || r.i<=0) goto fail;
    args[4].i=r.i;
    if (!invoke(p,"open","(IIIIII)" TRACK,args,6,&r) || !r.l) goto fail;
    p->track=r.l;
    dvm_pin(p->vm,p->track);
    unsigned state;
    if (!query(p,"ready",&state) || state!=1 || !p->binding.pcm) goto fail;
    p->block=dvm_new_array(p->vm,'S',"S",PACKET*2);
    if (!p->block) goto fail;
    dvm_pin(p->vm,p->block);
    if (!control(p,"begin") || !query(p,"status",&state) || state!=PCM_PLAYING) goto fail;
    if (log) { fputs("pcm_source=synthetic_stereo_44100\n",log); fflush(log); }
    return p;
fail:
    audio_test_end(p,"start_failed");
    return NULL;
}

/* The same fixed frequency on each side, separated by silence. Fade the
 * first and last 10 ms of each 1 s burst. Peak amplitude is below -26 dBFS. */
static void fill(int16_t *dst,unsigned first,unsigned frames)
{
    for (unsigned i=0;i<frames;i++) {
        unsigned n=first+i;
        unsigned channel=n>=2u*SOURCE_HZ;
        unsigned j=n-channel*2u*SOURCE_HZ;
        dst[2*i]=dst[2*i+1]=0;
        if (j>=SOURCE_HZ) continue;
        unsigned edge=j<SOURCE_HZ-1-j ? j : SOURCE_HZ-1-j;
        double gain=edge<441 ? edge/441.0 : 1.0;
        dst[2*i+channel]=(int16_t)(1500*gain*sin(6.283185307179586*1000*j/SOURCE_HZ));
    }
}

bool audio_test_pause(AudioProbe *p)
{
    if (!p || p->finished || !control(p,p->paused ? "begin":"pause")) return false;
    p->paused=!p->paused;
    unsigned state;
    if (!query(p,"status",&state) || state!=(p->paused ? PCM_PAUSED:PCM_PLAYING)) return false;
    if (p->log) fprintf(p->log,"pcm_transport=%s\n",p->paused ? "pause":"resume");
    return true;
}

int audio_test_tick(AudioProbe *p)
{
    if (!p || p->finished) return -1;
    if (p->paused) return 0;
    PcmTrack *t=p->binding.pcm;
    unsigned head;
    if (!query(p,"head",&head) || head<p->last_head || head>p->submitted) return -1;
    if (head!=p->last_head) p->stalls=0;
    else if (++p->stalls>360) return -1;
    p->last_head=head;
    for (int k=0;k<MAX_PACKETS && p->submitted<SOURCE_FRAMES;k++) {
        unsigned n=SOURCE_FRAMES-p->submitted;
        if (n>PACKET) n=PACKET;
        int16_t *buf=dvm_array_data(p->vm,p->block);
        if (!buf) return -1;
        fill(buf,p->submitted,n);
        union dvm_value args[5]={{.l=p->track},{.l=p->block},{.i=0},{.i=(int)(2*n)},{.i=1}};
        union dvm_value r={0};
        if (!invoke(p,"shorts","(" TRACK "[SIII)I",args,5,&r) ||
            r.i<0 || (unsigned)r.i>n*2 || r.i%2) return -1;
        if (!r.i) break;
        p->submitted+=(unsigned)r.i/2;
        ++p->packets;
        if (p->submitted==SOURCE_FRAMES && !pcm_finish(t)) return -1;
        if ((unsigned)r.i<n*2) break;
    }
    if (!pcm_drained(t)) return 0;
    if (!query(p,"head",&head) || head!=SOURCE_FRAMES ||
        pcm_output(t)!=PCM_RATE*DURATION || !p->packets) return -1;
    p->last_head=head;
    p->finished=true;
    return 1;
}

void audio_test_end(AudioProbe *p,const char *reason)
{
    if (!p) return;
    uint64_t out=pcm_output(p->binding.pcm);
    if (p->track && !dvm_exception(p->vm)) {
        if (p->finished) control(p,"stop");
        if (!dvm_exception(p->vm)) control(p,"close");
    }
    audio_dispose(&p->binding);
    if (p->log) {
        fprintf(p->log,"pcm_input_frames=%u\npcm_output_frames=%llu\npcm_head=%u\n"
                       "pcm_framework_calls=%u\npcm_error=%08x\npcm_result=%s\n",
                p->submitted,(unsigned long long)out,p->last_head,p->binding.calls,
                p->binding.device_error,reason);
        fflush(p->log);
    }
    if (p->vm) {
        if (p->block) dvm_unpin(p->vm,p->block);
        if (p->track) dvm_unpin(p->vm,p->track);
        dvm_destroy(p->vm);
    }
    free(p);
}
