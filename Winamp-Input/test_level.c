/* Synthetic wide-bus probes. No music assets or audio device. */
#include "winamp2.h"
#include "mfm.h"
#include "level.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr,"line %d: %s\n",__LINE__,#expr); return 1; } } while (0)

static Level meter;
static Preview p;
static short pcm[2*MFM_FRAMES];

static int exercise(int sign,int tail) {
    memset(&meter,0,sizeof meter);
    memset(&p,0,sizeof p);
    p.gain=p.bound=p.target=score_gain(1.);
    /* Two impulses in the right channel straddle a block edge or end the
       track. Their interpolated midpoint exceeds both sample peaks. */
    int blocks=tail?101:220, maximum=0;
    for (int b=0;b<blocks+LEAD-1;b++) {
        if (b<blocks) {
            int32_t *mix=p.mix[(p.head+p.count)%LEAD];
            memset(mix,0,sizeof p.mix[0]);
            if (b==100) {
                mix[2*MFM_FRAMES-1]=sign*(1<<25);
                if (tail) mix[2*MFM_FRAMES-3]=sign*(1<<25);
            }
            if (!tail && b==101) mix[1]=sign*(1<<25);
            preview_push(&meter,&p,mix,(uint32_t)b*MFM_FRAMES,b==blocks-1);
        }
        if (b<LEAD-1) continue;
        preview_emit(&p,pcm);
        for (int i=0;i<MFM_FRAMES;i++) {
            CHECK(!pcm[2*i]);
            if (abs(pcm[2*i+1])>maximum) maximum=abs(pcm[2*i+1]);
        }
    }
    CHECK(!p.count && !p.guarded);
    CHECK(meter.peak>2.45 && meter.peak<2.51);
    CHECK(p.drops>0 && p.first_drop<100*MFM_FRAMES);
    CHECK(fabs(p.gain*meter.peak-0.80)<1.e-9);
    CHECK(maximum>20000*output_trim && maximum<26215*output_trim);
    return 0;
}
int main(void) {
    CHECK(score_gain(0.)==1. && score_gain(1.e-12)==15848.93);
    CHECK(!exercise(1,0) && !exercise(-1,1));
    output_trim=0.5;
    CHECK(!exercise(-1,0) && !exercise(1,1));
    puts("PASS: late stereo peak, gain slew, trim, block and EOF interpolation");
    return 0;
}
