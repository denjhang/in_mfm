/* Listening gain for the 44.1 kHz stereo plugin only. The core and
   its reference PCM are unchanged. All state belongs to the decode thread. */
#pragma once
#include <math.h>
#include <string.h>

enum { HOP=MFM_RATE/10, MAX_WINDOWS=10100 };
typedef struct { double a,b,c,d; } KFilter;
typedef struct {
    KFilter filter[2];
    double samples[2][11+MFM_FRAMES];
    double energy, slices[4], windows[MAX_WINDOWS], sum, peak;
    unsigned partial, hops, count;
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
}

/* 4x peak estimate, including inter-sample maxima across block boundaries.
   12-tap sinc times a Kaiser window (beta 7, radius 6), each phase normalised
   to unity DC. The 3/4 phase is the 1/4 phase reversed. Metering only. */
static void track_peak(Level *s,const double *h) {
    static const double q[12]={
        -0.00170943575,0.00811923013,-0.02485236593,0.06244739758,
        -0.15623118321,0.89531152937,0.28525633293,-0.09709858486,
        0.03996561847,-0.01471901439,0.00403961757,-0.00052914192
    };
    double a=0,b=0;
    for (int k=0;k<12;k++) { a+=q[k]*h[k]; b+=q[k]*h[11-k]; }
    double mid=-0.00142434713*(h[0]+h[11])+0.00822614345*(h[1]+h[10])
               -0.02724660624*(h[2]+h[9])+0.07080787757*(h[3]+h[8])
               -0.17279579930*(h[4]+h[7])+0.62243273165*(h[5]+h[6]);
    double peak=max(fabs(a),fabs(b));
    peak=max(peak,fabs(mid));
    if (peak>s->peak) s->peak=peak;
}

static void measure_block(Level *s,const int32_t *mix) {
    for (int i=0;i<MFM_FRAMES;++i) {
        for (int ch=0;ch<2;ch++) {
            /* Scale the wide mix, never the core's clipped 16-bit preview. */
            double sample=mix[2*i+ch]*(1./16777216.);
            double *h=s->samples[ch]+i;
            h[11]=sample;
            if (fabs(sample)>s->peak) s->peak=fabs(sample);
            track_peak(s,h);
            double y=weight(&s->filter[ch],sample);
            s->energy+=y*y;
        }
        if (++s->partial==HOP) meter_hop(s);
    }
    for (int ch=0;ch<2;ch++) {
        memcpy(s->samples[ch],s->samples[ch]+MFM_FRAMES,11*sizeof(double));
        KFilter *f=&s->filter[ch];
        if (fabs(f->a)+fabs(f->b)<1.e-25) f->a=f->b=0;
        if (fabs(f->c)+fabs(f->d)<1.e-25) f->c=f->d=0;
    }
}

/* Include possible interpolation peaks just past the last sample. */
static void close_peak(Level *s) {
    for (int ch=0;ch<2;ch++) {
        double *h=s->samples[ch];
        memset(h+11,0,11*sizeof(double));
        for (int i=0;i<11;i++) track_peak(s,h+i);
    }
}

/* The score predicts the first gain. The true stereo signal can still sum
   coherently or include filter and reverb transients. Analyse a 46 ms ring
   in the normal playback pass. No separate rendering pass, file index or
   fingerprint lookup. A detected peak has >=14 blocks of lead, including
   the FIR history. The linked gain reaches the ceiling in <=10 blocks. */
enum { LEAD=16 };
typedef struct {
    int32_t mix[LEAD][MFM_FRAMES*2];
    unsigned head, count, ramp, drops, first_drop, guarded;
    double gain, target, bound;
} Preview;

static double score_gain(double peak) {
    return peak>0 ? min(15848.93,0.80/peak) : 1.;
}
static double loudness_gain(const Level *s) {
    if (s->count==0) return 15848.93;
    double cutoff=0.1*s->sum/s->count,total=0;
    unsigned n=0;
    for (unsigned i=0;i<s->count;i++) {
        if (s->windows[i]>=cutoff) { total+=s->windows[i]; n++; }
    }
    return sqrt(0.185823227962933*n/total); /* -8 LUFS */
}

static void preview_push(Level *s,Preview *p,const int32_t *mix,uint32_t frame,int last) {
    unsigned windows=s->count;
    measure_block(s,mix);
    if (last) close_peak(s);
    p->count++;
    double safe=score_gain(s->peak);
    if (s->peak && safe<p->bound) p->bound=safe;
    double goal=min(p->target,p->bound);
    if (windows!=s->count) {
        double k=loudness_gain(s);
        goal=min(k,p->bound);
    }
    if (goal!=p->target) {
        unsigned steps=goal<p->gain?10:250;
        if (goal<p->target) {
            if (!p->drops++) p->first_drop=frame>(LEAD-1)*MFM_FRAMES?frame-(LEAD-1)*MFM_FRAMES:0;
            if (p->ramp && goal<p->gain) steps=min(steps,p->ramp);
        }
        p->target=goal;
        p->ramp=steps;
    }
}
static void preview_emit(Preview *p,short *pcm) {
    double next=p->gain;
    if (p->ramp) {
        next+=(p->target-p->gain)/p->ramp;
        --p->ramp;
    }
    const int32_t *mix=p->mix[p->head];
    for (int i=0;i<MFM_FRAMES;i++) {
        double gain=p->gain+(next-p->gain)*(i+1)/MFM_FRAMES;
        for (int j=0;j<2;j++) {
            double v=mix[2*i+j]*(gain*output_trim/512.);
            if (v>26214.5 || v< -26214.5) {
                ++p->guarded;
                v=v>0?26214.:-26214.;
            }
            pcm[2*i+j]=(short)(v+(v<0?-0.5:0.5));
        }
    }
    p->gain=next;
    p->head=(p->head+1)%LEAD;
    --p->count;
}
