#include "mfm.h"
#include <stdlib.h>
#include <string.h>
#include <generated_bank.inc>
#include "kernel.inc"

typedef uint8_t Byte;
typedef struct { int block, type, ch, x, y; } Event;
enum { NONE, NOTE, BEND, PROGRAM, LEVEL, PAN, SPAN, GLOBAL, WAVE, WLEVEL, WPAN, MODULATION, ROOM };
typedef struct { int *data, count, channels, bandwidth; const Byte *encoded; int length; } Wave;
typedef struct { double phase; int history[2][8]; } Resampler;
typedef struct { Wave *wave; int cursor, ch, trigger; } Playing;
typedef struct Custom Custom;
typedef struct Reverb Reverb;
typedef struct { int bank, program, patch, volume, level, pan, bend, span, wave, modulation, wpan; } Channel;
typedef struct { int ch, key, velocity, patch, group, priority, n, slot[2], region[2]; } Note;
typedef struct { I16 p[42]; } Request;
typedef struct { Request *list; int n, cap; uint64_t cuts; } Queue;
typedef struct { I16 w[48]; Voice v; } Slot;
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
};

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

MFM *mfm_open(const void *bytes, size_t size, const char **error) {
    MFM *m=calloc(1,sizeof *m);
    if (error) *error=NULL;
    if (!m || !read_file(m,bytes,size)) {
        if (error) *error=m?m->error:"allocation failed";
        mfm_close(m);
        return NULL;
    }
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
                wave[j]+=(s*v->trigger)>>7;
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
    ++m->block;
    return 128;
}
