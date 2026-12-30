#include "audio_probe.h"
#include "android_audio.h"
#include "probe_root.h"
#include "audio_mock.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PcmTrack *create_track(unsigned rate,unsigned ch)
{
    uint32_t err;
    PcmTrack *t=pcm_open(rate,ch,pcm_min_buffer(rate,ch),&err);
    assert(t && !err && pcm_state(t)==PCM_STOPPED);
    assert(pcm_play(t));
    return t;
}

static void drain(PcmTrack *t)
{
    assert(pcm_finish(t));
    for (unsigned i=0;!pcm_drained(t);i++) {
        assert(i<=PCM_SLOTS);
        mock_advance();
        assert(pcm_tick(t));
    }
}

static void test_lifecycle(void)
{
    mock_reset();
    assert(!pcm_min_buffer(96000,2) && !pcm_min_buffer(48000,6));
    uint32_t err;
    assert(!pcm_open(48000,2,7,&err) && err);
    PcmTrack *t=create_track(48000,2);
    int16_t pcm[10000];
    for (int i=0;i<10000;i++) pcm[i]=(int16_t)(i-5000);
    assert(pcm_write(t,pcm,5000)==4096);
    assert(!pcm_write(t,pcm,1));
    assert(pcm_pause(t));
    mock_advance();
    assert(pcm_tick(t) && pcm_head(t)==0);
    assert(pcm_play(t));
    mock_advance();
    assert(pcm_tick(t) && pcm_head(t)==1024);
    assert(pcm_write(t,pcm+8192,904)==904);
    drain(t);
    assert(pcm_head(t)==5000 && mock_frames==5000);
    assert(!memcmp(pcm,mock_audio,sizeof pcm));
    assert(pcm_stop(t) && pcm_state(t)==PCM_STOPPED && pcm_head(t)==0);
    assert(pcm_play(t) && pcm_write(t,pcm,2700)==2700);
    assert(pcm_pause(t) && pcm_flush(t) && pcm_play(t));
    mock_advance();
    assert(pcm_tick(t) && mock_frames==5000);
    assert(pcm_write(t,pcm,120)==120);
    assert(pcm_stop(t));
    mock_advance();
    assert(pcm_tick(t) && pcm_state(t)==PCM_STOPPED && mock_frames==5120);
    assert(pcm_play(t) && pcm_write(t,pcm,9)==9);
    assert(pcm_tick(t));
    mock_advance();
    assert(pcm_tick(t) && pcm_head(t)==9);
    pcm_close(t);
    assert(!mock_alive);
    puts("PASS 48 kHz bit-exact stereo, backpressure, pause, flush, drain and stop");
}

static void test_rate(void)
{
    int16_t src[44100];
    static int16_t expected[96000];
    for (unsigned i=0;i<44100;i++) src[i]=(int16_t)((int)(i%601)-300);
    for (unsigned pass=0;pass<2;pass++) {
        mock_reset();
        PcmTrack *t=create_track(44100,1);
        unsigned i=0;
        while (i<44100) {
            unsigned n=pass ? (i%131)+1 : 44100;
            if (n>44100-i) n=44100-i;
            int k=pcm_write(t,src+i,n);
            assert(k>=0);
            i+=(unsigned)k;
            if ((unsigned)k<n) { mock_advance(); assert(pcm_tick(t)); }
        }
        drain(t);
        assert(mock_frames==48000 && pcm_head(t)==44100);
        for (i=0;i<48000;i++) {
            assert(mock_audio[i*2]==mock_audio[i*2+1]);
            /* Independent source time in 1/160 samples. */
            unsigned time=(i+1)*147;
            unsigned hi=(time-1)/160,lo=hi ? hi-1 : 0;
            int b=(int)(time-hi*160);
            int v=(src[lo]*(160-b)+src[hi]*b)/160;
            assert(mock_audio[i*2]==v);
        }
        if (!pass) memcpy(expected,mock_audio,sizeof expected);
        else assert(!memcmp(expected,mock_audio,sizeof expected));
        pcm_close(t);
    }
    puts("PASS 44.1 kHz mono to 48 kHz stereo, every sample checked across chunk sizes");
}

static void test_faults(void)
{
    int16_t buf[2048]={0};
    uint32_t err;
    for (int f=1;f<=6;f++) {
        mock_reset();
        mock_fault=f;
        PcmTrack *t=pcm_open(48000,2,16384,&err);
        if (f<=2) assert(!t && err);
        if (f==3) assert(t && !pcm_play(t));
        if (f==4) assert(t && pcm_play(t) && pcm_write(t,buf,1024)<0);
        if (f>4) {
            assert(t && pcm_play(t) && pcm_write(t,buf,1024)==1024);
            mock_advance();
            assert(!pcm_tick(t));
        }
        if (t) assert(pcm_error(t));
        pcm_close(t);
        assert(!mock_alive);
    }
    puts("PASS device unavailable, unsupported format, start, append and release failures");
}

static void test_dex(void)
{
    mock_reset();
    AudioProbe *p=audio_test_begin(NULL);
    assert(p);
    int state=0;
    for (int i=0;i<200 && state==0;i++) {
        if (i==32 || i==44) assert(audio_test_pause(p));
        state=audio_test_tick(p);
        mock_advance();
    }
    assert(state==1 && mock_frames==144000);
    unsigned peak[2]={0};
    for (unsigned i=0;i<144000;i++) {
        int l=abs(mock_audio[i*2]),r=abs(mock_audio[i*2+1]);
        if (i>=48000) assert(!l);
        if (i<96000) assert(!r);
        if ((unsigned)l>peak[0]) peak[0]=l;
        if ((unsigned)r>peak[1]) peak[1]=r;
    }
    assert(peak[0]>1400 && peak[0]<=1500 && peak[0]==peak[1]);
    audio_test_end(p,"drained");
    assert(!mock_alive);
    mock_reset();
    p=audio_test_begin(NULL);
    assert(p);
    state=0;
    for (int i=0;i<400 && !state;i++) state=audio_test_tick(p);
    assert(state==-1);
    audio_test_end(p,"timeout");
    assert(!mock_alive);
    puts("PASS DEX AudioTrack calls, left/silence/right samples, stalled device timeout");
}

#define TRACK "Landroid/media/AudioTrack;"
static void test_bytes(void)
{
    mock_reset();
    AndroidAudio binding={0};
    struct dvm_hooks hooks={.call_external=audio_external,.user=&binding};
    struct dvm *vm=dvm_create(&hooks);
    assert(vm && dvm_add_dex(vm,ROOT "audio.dex"));
    dvm_set_step_limit(vm,1000);
    struct dvm_class *c=dvm_find_class(vm,"probe/Audio");
    assert(c);
    union dvm_value args[6]={{.i=3},{.i=48000},{.i=12},{.i=2},{.i=16384},{.i=1}};
    union dvm_value r={0};
    #define CALL(m,sig,n) assert(dvm_call(vm,dvm_find_method(vm,c,m,sig),0,args,n,&r))
    CALL("open","(IIIIII)" TRACK,6);
    assert(r.l);
    args[0].l=r.l;
    CALL("begin","(" TRACK ")V",1);
    dvm_ref bytes=dvm_new_array(vm,'B',"B",13);
    unsigned char pcm[]={0,0x34,0x12,0xff,0xff,0,0,0,0x80,0xff,0x7f,0x02,0};
    memcpy(dvm_array_data(vm,bytes),pcm,sizeof pcm);
    args[1].l=bytes; args[2].i=1; args[3].i=13; args[4].i=1;
    CALL("bytes","(" TRACK "[BIII)I",5); assert(r.i==-2);
    args[3].i=12;
    CALL("shorts","(" TRACK "[SIII)I",5); assert(r.i==-2);
    args[4].i=0;
    CALL("bytes","(" TRACK "[BIII)I",5); assert(r.i==-3);
    args[4].i=1;
    CALL("bytes","(" TRACK "[BIII)I",5); assert(r.i==12);
    drain(binding.pcm);
    assert(mock_frames==3 && !memcmp(mock_audio,pcm+1,12));
    CALL("close","(" TRACK ")V",1);
    CALL("ready","(" TRACK ")I",1); assert(!r.i);
    assert(!mock_alive);
    dvm_destroy(vm);
    puts("PASS DEX byte offsets, array types, frame units and released track state");
}

int main(void)
{
    test_lifecycle(); test_rate(); test_faults(); test_dex(); test_bytes();
    return 0;
}
