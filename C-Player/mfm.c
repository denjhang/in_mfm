#include "mfm.h"
#ifdef MFM_MONITOR
#include "monitor.h"
#endif
#include <stdlib.h>
#include <string.h>
#include <generated_bank.inc>
#include "kernel.inc"

typedef uint8_t Byte;
typedef struct { int block, type, ch, x, y; } Event;
enum { NONE, NOTE, BEND, PROGRAM, LEVEL, PAN, SPAN, GLOBAL, WAVE, WLEVEL, WPAN, MODULATION, ROOM };
typedef struct {
    int *data, count, channels, bandwidth;
    const Byte *encoded;
    int length;
#ifdef MFM_MONITOR
    int source_rate,source_bits;
#endif
} Wave;
typedef struct { double phase; int history[2][8]; } Resampler;
typedef struct { Wave *wave; int cursor, ch, trigger; } Playing;
typedef struct Custom Custom;
typedef struct Reverb Reverb;
typedef struct { int bank, program, patch, volume, level, pan, bend, span, wave, modulation, wpan; } Channel;
typedef struct { int ch, key, velocity, patch, group, priority, n, slot[2], region[2]; } Note;
typedef struct {
    I16 p[42];
#ifdef MFM_MONITOR
    MFMVoice monitor;
#endif
} Request;
typedef struct { Request *list; int n, cap; uint64_t cuts; } Queue;
typedef struct {
    I16 w[48];
    Voice v;
#ifdef MFM_MONITOR
    MFMVoice monitor;
#endif
} Slot;
struct MFM {
    const char *error;
    Event *events;
    int capacity, count, next, block, blocks;
    Channel ch[16];
    int master, nwaves, note_profile;
    Wave waves[256];
    Playing play[4];
    int wave_count, first_wave;
    Custom *custom;
    Reverb *reverb;
    Queue queue[2];
    Slot slot[64];
    Note note[64];
    int order[64], notes, indices[64], available[64], free_count;
#ifdef MFM_MONITOR
    uint8_t input_key;
    MFMMask mask;
    uint32_t wt_started;
    MFMFrame snapshot;
#endif
};

#ifdef MFM_MONITOR
static const MFMVoice idle_voice={255,255,255,255,255,255,255,0,
    65535,65535,65535,0,0,-1,0,0,0};
static void clear_frame(MFMFrame *frame,const MFM *m) {
    frame->wt_started=m?m->wt_started:0;
    for (int i=0;i<68;i++) frame->voice[i]=idle_voice;
    for (int i=0;i<16;i++) {
        MFMVoice *d=&frame->channel[i];
        *d=idle_voice;
        if (!m) continue;
        const Channel *c=&m->ch[i];
        d->ch=(Byte)i;
        d->bank=(Byte)c->bank;
        d->program=(Byte)c->program;
        d->volume=(Byte)c->volume;
        d->pan=(Byte)c->pan;
        d->bend=(I16)c->bend;
        d->patch=(uint16_t)c->patch;
        d->flags=(Byte)(c->patch==128?4:c->patch>=228 && c->patch<=235?8:0);
    }
}
void mfm_snapshot(const MFM *m,MFMFrame *frame) {
    if (!frame) return;
    if (m) *frame=m->snapshot;
    else clear_frame(frame,NULL);
}
void mfm_set_mask(MFM *m,MFMMask mask) {
    if (m) m->mask=mask;
}
unsigned mfm_monitor_sources(const MFM *m) {
    unsigned mask=0;
    if (m) for (int i=0;i<m->count;++i) {
        const Event *e=m->events+i;
        if (e->type==NOTE && e->y) mask|=MFM_SOURCE_WT;
        if (e->type==WAVE) mask|=MFM_SOURCE_CLIP;
    }
    return mask;
}
unsigned mfm_monitor_rows(const MFM *m) {
    unsigned rows=0;
    if (!m) return 0;
    for (int i=0;i<m->count;i++) {
        const Event *e=&m->events[i];
        if (e->type==NOTE && e->y) rows|=1u<<e->ch;
        if (e->type==WAVE && e->ch<4) {
            /* A clip exceeding the bandwidth cap cannot play even
               alone. Temporary contention must not change the layout. */
            const Wave *w=&m->waves[e->x];
            if (w->count>0 && w->bandwidth<=32000) rows|=1u<<(16+e->ch);
        }
    }
    return rows;
}
/* Wave triggers are immediate, unlike the synth command queue. Capture
   the identity before the last sample can retire a clip within the block. */
static void monitor_players(MFM *m) {
    for (int i=0;i<4;i++) {
        const Playing *v=&m->play[i];
        const Wave *w=v->wave;
        if (!w || v->cursor>=w->count) continue;
        const Channel *c=&m->ch[v->ch];
        MFMVoice *d=&m->snapshot.voice[64+i];
        d->ch=(Byte)v->ch;
        d->wave=(uint16_t)(w-m->waves);
        d->velocity=(Byte)v->trigger;
        d->volume=(Byte)c->wave;
        d->pan=(Byte)c->wpan;
        d->flags=(Byte)(1|(w->channels==2?16:0)|(w->source_bits==2?32:0));
        d->length=(uint32_t)w->count;
        d->rate=(uint32_t)w->source_rate;
    }
}
#endif

static int clamp(int x,int lo,int hi) { return x<lo?lo:x>hi?hi:x; }
static int le16(const Byte *p) { return p[0]+256*p[1]; }
static int be16(const Byte *p) { return 256*p[0]+p[1]; }
static U32 be32(const Byte *p) { return ((U32)be16(p)<<16)+be16(p+2); }
static int fail(MFM *m,const char *why) { m->error=why; return 0; }

#include "adpcm.inc"
#include "wave.inc"
#include "ucs.inc"
#include "room.inc"
#include "reader.inc"
#include "synth.inc"
#include "mixer.inc"

void mfm_close(MFM *m) {
    if (!m) return;
    for (int i=0;i<m->nwaves;i++) free(m->waves[i].data);
    free(m->custom);
    free(m->reverb);
    free(m->events);
    free(m->queue[0].list);
    free(m->queue[1].list);
    free(m);
}

static void initial_controls(MFM *m) {
    m->master=126;
    m->first_wave=1024;
    m->free_count=64;
    for (int i=0;i<64;i++) {
        m->indices[i]=63-i;
        m->available[i]=i;
    }
    for (int i=0;i<16;i++) {
        Channel c={i==9?120:121,0,i==9?128:0,100,((100*127>>7)*126)>>7,64,0,256,127,0,64};
        m->ch[i]=c;
    }
}
#ifdef MFM_MONITOR
#include "score.inc"
#endif

MFM *mfm_open(const void *bytes, size_t size, const char **error) {
    MFM *m=calloc(1,sizeof *m);
    if (error) *error=NULL;
    if (!m || !read_file(m,bytes,size)) {
        if (error) *error=m?m->error:"allocation failed";
        mfm_close(m);
        return NULL;
    }
    initial_controls(m);
#ifdef MFM_MONITOR
    clear_frame(&m->snapshot,m);
#endif
    return m;
}
uint32_t mfm_total_frames(const MFM *m) { return m?m->blocks*128u:0; }
const char *mfm_error(const MFM *m) { return m?m->error:"null player"; }

int mfm_render(MFM *m,int16_t pcm[256],int32_t *mix) {
    if (!m || m->error || !pcm) return -1;
    if (m->block==m->blocks) return 0;
    Queue *q=&m->queue[m->block&1];
    q->n=0;
    q->cuts=0;
    while (m->next<m->count && m->events[m->next].block==m->block) {
        if (!dispatch(m,q,m->events[m->next++])) return -1;
    }
    I32 out[256];
#ifdef MFM_MONITOR
    clear_frame(&m->snapshot,m);
    monitor_players(m);
    unsigned muted_clips=m->mask.pcm;
    unsigned muted_triggers=m->mask.channels | (m->mask.rows>>16);
    for (int i=0;i<4;i++)
        if (muted_triggers & (1u<<m->play[i].ch)) muted_clips|=1u<<i;
#endif
    if (!synthesize(m,&m->queue[1-(m->block&1)],out)) return -1;
    if (m->reverb && m->reverb->preset) process_room(m->reverb,out);
    for (int i=0;i<256;i+=2) {
        I64 wave[2]={0};
        for (int slot=0;slot<4;slot++) {
            Playing *v=&m->play[slot];
            Wave *w=v->wave;
            if (!w || v->cursor>=w->count) continue;
            Channel *c=&m->ch[v->ch];
            const int *src=w->data+v->cursor++*w->channels;
            if (!w->bandwidth && v->cursor==w->count && m->wave_count) m->wave_count--;
            for (int j=0;j<2;j++) {
                I64 s=((I64)src[w->channels==2?j:0]*ad_gain[c->wave])>>15;
                if (w->channels==1) s=s*ad_pan[j?c->wpan:127-c->wpan]>>15;
                I64 value=(s*v->trigger)>>7;
#ifdef MFM_MONITOR
                MFMVoice *d=&m->snapshot.voice[64+slot];
                monitor_peak(j?&d->level_r:&d->level_l,value);
                if (muted_clips & (1u<<slot)) continue;
#endif
                wave[j]+=value;
            }
        }
        for (int j=0;j<2;j++) {
            int k=i+j;
#ifdef MFM_LISTENING
            I32 s=guard_bus(out[k]+wave[j]*64);
#else
            I32 s=(I32)((out[k]+wave[j])*64);
#endif
            if (mix) mix[k]=s;
            int value=s<0?-(int)((-(I64)s)>>9):(int)(((I64)s*32767)>>24);
            pcm[k]=(I16)clamp(value,-32768,32767);
        }
    }
#ifdef MFM_MONITOR
    for (int i=0;i<4;i++) {
        MFMVoice *d=&m->snapshot.voice[64+i];
        if (d->flags) d->cursor=(uint32_t)m->play[i].cursor;
    }
#endif
    ++m->block;
    return 128;
}
