/* A dry peak estimate from the score, independent of playback position.
   Use the real dispatcher on private control/slot state, without invoking
   the audio kernel, advancing oscillator phases or processing the room. */
#include <math.h>

typedef struct {
    int wt[256];                  /* absolute 8-bit peak + 1, zero if unseen */
    struct { int lo[2],hi[2],seen; } clip[256];
} ScorePeaks;

/* Advance a monotone envelope segment in one jump. Ignore the per-block
   fixed-point truncation. Work is logarithmic in the gap between events. */
static int score_segment(int level,int target,int rate,int blocks) {
    double a=1.-rate/32768.,weight=1.;
    for (;blocks;blocks>>=1,a*=a) if (blocks&1) weight*=a;
    return (int)(target+(level-target)*weight+.5);
}
static int score_envelope(I16 *w,int blocks) {
    int peak=w[12];
    if (w[15]>=0) {
        int n=blocks<=w[15]?blocks:w[15]+1;
        w[12]=(I16)score_segment(w[12],w[16],w[13],n);
        if (w[12]>peak) peak=w[12];
        blocks-=n;
        w[15]=(I16)(w[15]-n);
        if (w[15]<0) {
            w[13]=w[14]; w[16]=w[17]; w[0]&=~2;
        }
    }
    if (blocks) w[12]=(I16)score_segment(w[12],w[16],w[13],blocks);
    return w[12]>peak?w[12]:peak;
}

static int score_timbre(MFM *state,ScorePeaks *cache,int id) {
    if (!cache->wt[id]) {
        const Byte *wave=wave_at(state,id);
        const signed char *data=state->custom?state->custom->pcm:samples;
        int base=4*le16(wave),length=le16(wave+4),peak=0;
        if (base+length<=(int)sizeof samples)
            for (int i=0;i<length;i++) {
                int x=abs(data[base+i]);
                if (x>peak) peak=x;
            }
        cache->wt[id]=peak+1;
    }
    return cache->wt[id]-1;
}

static void score_clip(MFM *s,ScorePeaks *cache,int i,int blocks,double energy[2]) {
    Playing *v=&s->play[i];
    const Wave *w=v->wave;
    if (!w || v->cursor>=w->count) return;
    v->cursor+=blocks*MFM_FRAMES;
    if (v->cursor>=w->count && !w->bandwidth && s->wave_count) --s->wave_count;
    if ((s->mask.pcm&(1u<<i)) ||
        ((s->mask.channels|(s->mask.rows>>16))&(1u<<v->ch))) return;
    /* A clip can be retriggered with a different gain or rebalanced while
       playing. Cache extrema once per decoded record, not per trigger. */
    int id=(int)(w-s->waves);
    if (!cache->clip[id].seen) {
        for (int k=0;k<w->count;k++) for (int j=0;j<w->channels;j++) {
            int x=w->data[k*w->channels+j];
            if (x<cache->clip[id].lo[j]) cache->clip[id].lo[j]=x;
            if (x>cache->clip[id].hi[j]) cache->clip[id].hi[j]=x;
        }
        cache->clip[id].seen=1;
    }
    const Channel *c=&s->ch[v->ch];
    for (int j=0;j<2;j++) {
        int k=w->channels==2?j:0;
        I64 lo=((I64)cache->clip[id].lo[k]*ad_gain[c->wave])>>15;
        I64 hi=((I64)cache->clip[id].hi[k]*ad_gain[c->wave])>>15;
        if (w->channels==1) {
            int pan=ad_pan[j?c->wpan:127-c->wpan];
            lo=lo*pan>>15; hi=hi*pan>>15;
        }
        lo=-(lo*v->trigger>>7); hi=hi*v->trigger>>7;
        double a=(double)(lo>hi?lo:hi)/262144.; /* wave * 64 / 2^24 */
        energy[j]+=a*a;
    }
}

/* Use the strongest envelope level between event boundaries. Combine
   concurrent voices by root-sum-square, independently on the two sides.
   Filter resonance, modulation and correlated phases can exceed this. */
static double score_interval(MFM *s,ScorePeaks *cache,int blocks) {
    double energy[2]={0};
    unsigned muted=s->mask.channels|s->mask.rows;
    for (int i=0;i<4;i++) score_clip(s,cache,i,blocks,energy);
    if (s->notes) {
        for (int i=0;i<64;i++) {
            Slot *slot=s->slot+i;
            I16 *w=slot->w;
            if (!(w[0]&1)) continue;
            int env=score_envelope(w,blocks);
            if (slot->monitor.ch>=16 || ((s->mask.wt>>i)&1) ||
                (muted&(1u<<slot->monitor.ch))) continue;
            /* raw=4*sample, gain=128*volume, pan=side/4.
               Wide bus shift 26 and full-scale shift 24 leave 43 bits.
               WT only: empirical 1.4 margin for phase and filter peaks. */
            double scale=1.4*score_timbre(s,cache,slot->monitor.wave)*volume(env,w[18])/8796093022208.;
            for (int j=0;j<2;j++) {
                double a=scale*w[46+j];
                energy[j]+=a*a;
            }
        }
        /* Attacks are already installed, so the render queue's one-block
           grace period before reclaiming a finished note isn't needed. */
        for (int i=0;i<s->notes;i++) s->note[s->order[i]].priority&=4095;
        recycle(s);
    }
    return energy[0]>energy[1]?energy[0]:energy[1];
}

double mfm_score_peak(const MFM *m) {
    if (!m || !m->count) return 0;
    MFM s={0};
    ScorePeaks cache={0};
    Queue q={0};
    double maximum=0;
    initial_controls(&s);
    s.mask=m->mask;
    s.custom=m->custom;
    memcpy(s.waves,m->waves,sizeof s.waves);
    for (int i=0;i<m->count;i++) {
        Event e=m->events[i];
        /* Only the dry signal matters here. The dispatcher reads the bank
           and clip buffers, but writes exclusively to private state. */
        if (e.type!=ROOM) {
            q.n=0; q.cuts=0;
            if (!dispatch(&s,&q,e)) { maximum=0; break; }
            if (q.cuts) for (int j=0;j<64;j++) if ((q.cuts>>j)&1) s.slot[j].w[0]=0;
            for (int j=0;j<q.n;j++) {
                const Request *r=&q.list[j];
                Slot *slot=&s.slot[r->p[1]];
                apply(slot,r->p);
                if (r->p[0]==3) slot->monitor=r->monitor;
            }
        }
        int end=i+1<m->count?m->events[i+1].block:m->blocks;
        if (end>e.block) {
            double energy=score_interval(&s,&cache,end-e.block);
            if (energy>maximum) maximum=energy;
        }
    }
    free(q.list);
    return sqrt(maximum);
}
