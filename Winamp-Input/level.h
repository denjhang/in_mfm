/* Listening gain for the 44.1 kHz stereo plugin only. The core and
   its reference PCM are unchanged. All state belongs to the decode thread. */
#pragma once
#include <math.h>

enum { AHEAD=1024, HOP=MFM_RATE/10, MAX_WINDOWS=10100 };
typedef struct { double a,b,c,d; } KFilter;
typedef struct {
    int32_t mix[AHEAD][MFM_FRAMES*2];
    double peak[AHEAD], half[2][12];
    KFilter filter[2];
    double energy, slices[4], windows[MAX_WINDOWS], sum;
    unsigned partial, hops, count, ready, head;
    double desired, program, limiter;
} Level;

static double output_trim=1.0;

static double weight(KFilter *f,double x) {
    /* K weighting at 44100 Hz. Two transposed direct-form II sections. */
    double y=1.530841230050348*x+f->a;
    f->a=-2.650979995154730*x+1.663655113256020*y+f->b;
    f->b=1.169079079921587*x-0.712595428073225*y;
    double z=y+f->c;
    f->c=-2*y+1.989169673629796*z+f->d;
    f->d=y-0.989199035787039*z;
    return z;
}

static void meter_hop(Level *s) {
    s->slices[s->hops++%4]=s->energy/HOP;
    s->partial=0;
    s->energy=0;
    if (s->hops<4) return;
    double w=(s->slices[0]+s->slices[1]+s->slices[2]+s->slices[3])*0.25;
    /* Very quiet GD samples can be below the usual absolute LUFS gate.
       Exclude silence and retain the relative -10 dB gate. */
    if (w<1.e-13 || s->count>=MAX_WINDOWS) return;
    s->windows[s->count++]=w;
    s->sum+=w;
    double cutoff=0.1*s->sum/s->count, total=0;
    unsigned n=0;
    for (unsigned i=0;i<s->count;i++) {
        if (s->windows[i]>=cutoff) { total+=s->windows[i]; n++; }
    }
    /* 10^((-8 + 0.691) / 10), before the peak ceiling. */
    double gain=sqrt(0.185823227962933*n/total);
    s->desired=min(gain,15848.93);  /* +84 dB maximum */
}

static double interpolated_peak(double *h,double x) {
    /* Twelve-tap Kaiser-windowed sinc at the intervening half sample.
       This supplements the direct sample peaks, it is not the audio path. */
    memmove(h,h+1,11*sizeof(*h));
    h[11]=x;
    return fabs(-0.00086044*(h[0]+h[11])+0.00743870*(h[1]+h[10])
                -0.02646999*(h[2]+h[9])+0.07022918*(h[3]+h[8])
                -0.17244038*(h[4]+h[7])+0.62210293*(h[5]+h[6]));
}

static void measure_block(Level *s,unsigned slot) {
    const int32_t *mix=s->mix[slot];
    double peak=0, boundary=0;
    for (int i=0;i<MFM_FRAMES;++i) {
        for (int ch=0;ch<2;++ch) {
            /* Full scale on the mix bus is 2^24. */
            double sample=mix[2*i+ch]*(1./16777216.);
            double y=weight(&s->filter[ch],sample);
            s->energy+=y*y;
            double half=interpolated_peak(s->half[ch],sample);
            if (i<6 && half>boundary) boundary=half;
            if (half>peak) peak=half;
            if (fabs(sample)>peak) peak=fabs(sample);
        }
        if (++s->partial==HOP) meter_hop(s);
    }
    if (s->ready) {
        unsigned prev=(slot+AHEAD-1)%AHEAD;
        if (boundary>s->peak[prev]) s->peak[prev]=boundary;
    }
    /* Long silent tails should not spend time in denormal arithmetic. */
    if (!peak) {
        for (int ch=0;ch<2;++ch) {
            KFilter *f=&s->filter[ch];
            if (fabs(f->a)+fabs(f->b)<1.e-25) f->a=f->b=0;
            if (fabs(f->c)+fabs(f->d)<1.e-25) f->c=f->d=0;
        }
    }
    s->peak[slot]=peak;
    ++s->ready;
}

static void emit_block(Level *s,short *pcm) {
    /* The same time-varying gain on both channels preserves the stereo image.
       Peak gain reaches the ceiling before each transient and releases slowly. */
    double goal=s->desired>0?s->desired:1.;
    if (s->program==0) s->program=goal;
    s->program+=(goal-s->program)*(goal<s->program?0.008:0.002);
    double now=s->peak[s->head], next=0;
    for (unsigned i=1;i<s->ready && i<=3;i++) {
        double p=s->peak[(s->head+i)%AHEAD];
        if (p>next) next=p;
    }
    const double ceiling=0.80;  /* -1.94 dBFS */
    double g=s->limiter>0?s->limiter:s->program;
    if (now*g>ceiling) g=ceiling/now;
    double end=g+(s->program-g)*0.04;
    if (end>g*1.06) end=g*1.06;
    if (end>s->program) end=s->program;
    double high=max(now,next);
    if (high*end>ceiling) end=ceiling/high;
    double slope=(end-g)/MFM_FRAMES;
    const int32_t *mix=s->mix[s->head];
    for (int i=0;i<MFM_FRAMES;++i) {
        g+=slope;
        for (int ch=0;ch<2;++ch) {
            double v=mix[2*i+ch]*(g*output_trim/512.);
            pcm[2*i+ch]=(short)(v+(v<0?-0.5:0.5));
        }
    }
    s->limiter=end;
    s->head=(s->head+1)%AHEAD;
    --s->ready;
}
