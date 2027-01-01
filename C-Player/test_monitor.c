/* Monitor invariants on synthetic core events. Feed stdout to a pipe to
   compare the PCM and the pre-quantized mix with monitoring on and off. */
#include "mfm.c"
#include <stdio.h>
#include <stdint.h>
#include <io.h>
#include <fcntl.h>
#define CHECK(x) do { if (!(x)) {fprintf(stderr,"failure at %d (%s)\n",__LINE__,#x); exit(2);} } while(0)
static unsigned digest=2166136261u;
static void record(const void *p,size_t n) {
    CHECK(fwrite(p,1,n,stdout)==n);
    const unsigned char *bytes=(const unsigned char*)p;
    for(size_t i=0;i<n;i++) digest=(digest ^ bytes[i])*16777619u;
}
static MFM *empty(void) {
    const Byte b[]={'m','f','m','p',0,0,0,26,1,0,0,1,0,8,'n','o','t','e',0,2,0,1,
                    't','r','a','c',0,0,0,4,0,255,177,0};
    MFM *m=mfm_open(b,sizeof b,NULL);
    CHECK(m);
#ifdef MFM_MONITOR
    MFMFrame f;
    mfm_snapshot(m,&f);
    CHECK(!mfm_monitor_sources(m));
    CHECK(!mfm_monitor_rows(m));
    CHECK(!f.voice[0].flags && f.voice[67].patch==65535 && f.voice[19].ch==255);
    CHECK(f.channel[9].ch==9 && f.channel[9].bank==120 && f.channel[9].flags==4);
    CHECK(f.channel[15].ch==15 && f.channel[15].bank==121 && !f.channel[15].flags);
#endif
    return m;
}
static int mix[256];
#ifdef MFM_MONITOR
static MFMFrame snap;
static int voices(int type) {
    int n=0;
    for (int i=type?64:0;i<(type?68:64);i++) n+=snap.voice[i].flags&1;
    return n;
}
static unsigned single_level(int ch) {
    unsigned peak=0;
    for (int i=ch;i<256;i+=2) {
        unsigned value=(unsigned)abs(mix[i]>>6);
        if (value>peak) peak=value;
    }
    return peak;
}
#endif
static void tick(MFM *m) {
    int16_t pcm[256];
    CHECK(mfm_render(m,pcm,mix)==128);
    record(pcm,sizeof pcm);record(mix,sizeof mix);
#ifdef MFM_MONITOR
    mfm_snapshot(m,&snap);
    for(int i=0;i<68;i++) {
        MFMVoice v=snap.voice[i];
        CHECK(!(v.flags & 0xc0));
        if(!(v.flags&1)) CHECK(!v.level_l && !v.level_r && v.ch==255);
    }
#endif
}
static int program(MFM *m) {
    for(int i=0;i<128;i++) {
        if ((le16(patches+6*i+4)&4095)!=4095) continue;
        int r=le16(patches+6*i+2)&4095;
        if (r<570 && region_at(m,r)[30]>50) return i;
    }
    exit(3);
}
static void note_test(void) {
    MFM *m=empty();
    int prog=program(m);
    Event events[]={{0,PROGRAM,3,121,prog},{0,NOTE,3,69,112},
                    {2,BEND,3,12288,0},{2,PAN,3,22,0},{2,LEVEL,3,94,0},
                    {2,PROGRAM,3,121,(prog+1)%128},{5,NOTE,3,69,0}};
    for(unsigned i=0;i<sizeof(events)/sizeof(*events);i++) CHECK(append(m,events[i]));
#ifdef MFM_MONITOR
    CHECK(mfm_monitor_sources(m)==MFM_SOURCE_WT);
    CHECK(mfm_monitor_rows(m)==(1u<<3));
    int attack=0,released=0;
#endif
    for(int i=0;i<180;i++) {
        tick(m);
#ifdef MFM_MONITOR
        MFMVoice c=snap.channel[3];
        CHECK(snap.wt_started==(i<2?0u:8u));
        CHECK(c.ch==3 && c.program==(i<2?prog:(prog+1)%128) && c.patch==c.program);
        CHECK(c.pan==(i<2?64:22) && c.volume==(i<2?100:94) && c.bend==(i<2?0:64));
        if(i<2) CHECK(!voices(0));
        if(i>=2 && i<=6) CHECK(voices(0)==1);
        for(int j=0;j<64;j++) {
            MFMVoice v=snap.voice[j];
            if (!v.flags) continue;
            CHECK(v.ch==3 && v.key==69 && v.bank==121 && v.patch==prog && v.program==prog);
            CHECK(v.wave==region_at(m,v.region)[1] && v.velocity==112);
            CHECK(v.pan==(i<4?64:22) && v.volume==(i<4?100:94) && v.bend==(i<4?0:64));
            CHECK(v.level_l==single_level(0) && v.level_r==single_level(1));
            CHECK((v.flags&2)==(i>=7?2:0));
            if(v.flags&2) released++; else attack++;
        }
#endif
    }
#ifdef MFM_MONITOR
    CHECK(attack==5 && released>0);
#endif
    mfm_close(m);
}
static void custom_test(void) {
    MFM *m=empty();
    int prog=program(m);
    int r=le16(patches+6*prog+2)&4095;
    while (r<575 && (regions[32*r]&127)<69) r++;
    const Byte *base=regions+32*r;
    Custom *b=calloc(1,sizeof *b);
    CHECK(b);
    m->custom=b;
    b->waves=b->regions=1;
    memcpy(b->pcm,samples,sizeof samples);
    memcpy(b->region[0],base,32);
    memcpy(b->wave[0],wave_info+12*base[1],12);
    b->region[0][0]=255;b->region[0][1]=192;
    Event pc={0,PROGRAM,1,17,0},note={0,NOTE,1,69,112};
    CHECK(append(m,pc) && append(m,note));
    tick(m);tick(m);tick(m);
#ifdef MFM_MONITOR
    CHECK(voices(0)>0);
    CHECK(snap.channel[1].flags==8 && snap.channel[1].patch==228);
    for(int j=0;j<64;j++) if(snap.voice[j].flags) {
        MFMVoice v=snap.voice[j];
        CHECK(v.key==69 && v.flags==9 && v.patch==228 && v.region==576 && v.wave==192);
    }
#endif
    mfm_close(m);
}
static void drums_test(void) {
    MFM *m=empty();
    Event hit={0,NOTE,9,38,105};
    CHECK(append(m,hit));
    tick(m);tick(m);tick(m);
#ifdef MFM_MONITOR
    CHECK(voices(0)>0);
    for(int j=0;j<64;j++) if(snap.voice[j].flags) {
        MFMVoice v=snap.voice[j];
        CHECK(v.ch==9 && v.key==38 && v.patch==131 && v.flags==5);
    }
#endif
    mfm_close(m);
}
static void steal_test(void) {
    MFM *m=empty();
    int p=program(m);
    Event program_change={0,PROGRAM,0,121,p};
    CHECK(append(m,program_change));
    for (int i=0;i<64;i++) {
        Event e={0,NOTE,0,60,96};
        CHECK(append(m,e));
    }
    Event last={4,NOTE,0,72,126};
    CHECK(append(m,last));
    for (int i=0;i<8;i++) {
        tick(m);
#ifdef MFM_MONITOR
        if (i<2) {CHECK(voices(0)==0);continue;}
        CHECK(voices(0)==64);
        int newer=0,cut=0;
        for(int j=0;j<64;j++) {
            MFMVoice v=snap.voice[j];
            if (v.flags&2) { CHECK(v.key==60); cut++; }
            if (v.key==72) { CHECK(v.velocity==126); newer++; }
        }
        CHECK(newer==(i>=6));
        CHECK(cut==(i==5));
#endif
    }
    mfm_close(m);
}
static void clip_test(int type,int rate) {
    MFM *m=empty();
    Byte b[405];
    b[0]=(Byte)type;b[1]=(Byte)rate;b[2]=type==3?2:0;
    for(int i=3;i<405;i++) b[i]=(Byte)((i*37)&255);
    Resampler res={1.0,{{0}}};
    m->nwaves=1;
    Wave *w=&m->waves[0];
    w->encoded=b;w->length=sizeof b;
    CHECK(decode_wave(m,w,&res));
    Event e={0,WAVE,1,0,100};
    CHECK(append(m,e));
#ifdef MFM_MONITOR
    CHECK(mfm_monitor_sources(m)==MFM_SOURCE_CLIP);
    CHECK(mfm_monitor_rows(m)==(w->bandwidth>32000 ? 0u : 1u<<17));
#endif
    for(int i=0;i<(w->count+127)/128+1;i++) {
        tick(m);
#ifdef MFM_MONITOR
        if (w->bandwidth>32000) { CHECK(voices(1)==0);continue; }
        if (i*128>=w->count) {CHECK(!voices(1));break;}
        CHECK(voices(1)==1);
        int pos=0;
        while (pos<4 && !m->play[pos].wave) pos++;
        CHECK(pos<4);
        MFMVoice v=snap.voice[64+pos];
        CHECK(v.ch==1 && v.wave==0 && v.velocity==100 && v.key==255);
        CHECK(v.length==(unsigned)w->count && v.cursor==(unsigned)m->play[pos].cursor);
        CHECK(v.level_l==single_level(0) && v.level_r==single_level(1));
        CHECK(v.rate==(type? (rate==21?32000u:rate>=12?16000u:8000u) : (4000u<<(rate-4))));
        CHECK(v.flags==(1|(type==3?16:0)|((type && (rate==4||rate==12))?32:0)));
#endif
    }
#ifdef MFM_MONITOR
    Event start={m->block+5,NOTE,3,60,100};
    CHECK(append(m,start));
    CHECK(mfm_monitor_sources(m)==(MFM_SOURCE_CLIP|MFM_SOURCE_WT));
#endif
    mfm_close(m);
}
#ifdef MFM_MONITOR
static void rows_test(void) {
    MFM *m=empty();
    Wave *w=&m->waves[0];
    m->nwaves=1;
    w->count=256;
    w->channels=1;
    w->data=calloc(w->count,sizeof(int));
    CHECK(w->data && !mfm_monitor_rows(NULL));
    const Event events[]={
        {0,NOTE,0,69,100},{1,NOTE,15,69,90},
        {2,NOTE,8,60,0},     /* An unmatched off cannot reserve a WT row. */
        {3,WAVE,4,0,100},    /* Parsed but never dispatched to a clip player. */
        {5,WAVE,3,0,100},{9,WAVE,0,0,100},{13,WAVE,3,0,100}
    };
    for (unsigned i=0;i<sizeof events/sizeof *events;++i) CHECK(append(m,events[i]));
    const unsigned layout=1u|(1u<<15)|(1u<<16)|(1u<<19);
    CHECK(mfm_monitor_rows(m)==layout);
    for (int i=0;i<17;i++) {
        int16_t pcm[256];
        CHECK(mfm_render(m,pcm,NULL)==128);
        mfm_snapshot(m,&snap);
        CHECK(mfm_monitor_rows(m)==layout);
        int ch=i==5 || i==6 || i==13 || i==14 ? 3 : i==9 || i==10 ? 0 : -1;
        CHECK(voices(1)==(ch>=0));
        if (ch>=0) CHECK(snap.voice[67].ch==ch);
    }
    mfm_close(m);
}

/* Each probe compares a masked full render with a separate instance
   containing just the retained sources, including the room response.
   The full unmasked instance independently checks the meter timeline. */
enum { WT_A=1, WT_B=2, CLIP_C=4, ALL_THREE=7 };
static MFM *mask_fixture(int sources,int room_on) {
    MFM *m=empty();
    if (room_on) {
        if (!m->reverb) m->reverb=calloc(1,sizeof *m->reverb);
        CHECK(m->reverb);
        set_room(m->reverb,1);
    }
    for (int i=0;i<2;i++) {
        if (!(sources & (1<<i))) continue;
        int ch=i?1:15;
        Event pc={0,PROGRAM,ch,121,program(m)}, note={0,NOTE,ch,69,106-i*20};
        CHECK(append(m,pc) && append(m,note));
    }
    if (sources&CLIP_C) {
        Wave *w=&m->waves[0];
        m->nwaves=1;
        w->count=4096;
        w->channels=1;
        w->data=malloc(sizeof(int)*w->count);
        CHECK(w->data);
        for (int i=0;i<w->count;i++) w->data[i]=(i*73%2048)-1024;
        Event e={0,WAVE,1,0,100};
        CHECK(append(m,e));
    }
    return m;
}
typedef struct { int16_t pcm[256]; int32_t bus[256]; } Output;
static void expect_mask(MFMMask mask,int keep,int room_on) {
    MFM *full=mask_fixture(ALL_THREE,room_on), *test=mask_fixture(ALL_THREE,room_on);
    MFM *expected=mask_fixture(keep,room_on);
    Output a,b,c,silence={0};
    int changed=0, audible=0;
    mfm_set_mask(test,mask);
    MFM before;
    memcpy(&before,test,sizeof before);
    double estimate=mfm_score_peak(test);
    CHECK(!memcmp(&before,test,sizeof before));
    CHECK(estimate==mfm_score_peak(expected));
    CHECK((estimate>0.)==(keep!=0));
    for (int i=0;i<24;i++) {
        if (!room_on && i==16) {
            MFMMask clear={0};
            mfm_set_mask(test,clear);
        }
        CHECK(mfm_render(full,a.pcm,a.bus)==128);
        CHECK(mfm_render(test,b.pcm,b.bus)==128);
        CHECK(mfm_render(expected,c.pcm,c.bus)==128);
        MFMFrame ref,masked;
        mfm_snapshot(full,&ref);
        mfm_snapshot(test,&masked);
        CHECK(!memcmp(&ref,&masked,sizeof ref));
        if (i==4) {
            CHECK(ref.voice[63].ch==15 && ref.voice[62].ch==1 && ref.voice[67].ch==1);
            CHECK(ref.voice[67].cursor==640);
        }
        if (!room_on && i>=16) CHECK(!memcmp(&a,&b,sizeof a));
        else {
            CHECK(!memcmp(&b,&c,sizeof b));
            changed|=memcmp(&a,&b,sizeof a)!=0;
            audible|=memcmp(&b,&silence,sizeof b)!=0;
        }
    }
    CHECK(changed==(keep!=ALL_THREE) && audible==(keep!=0));
    mfm_close(expected);mfm_close(test);mfm_close(full);
}
/* The largest trigger can be minutes from the start. The scanner must
   see it without changing the playback position or advancing a voice. */
static void late_score_test(void) {
    MFM *m=mask_fixture(CLIP_C,0);
    CHECK(m->count==1);
    m->events[0].y=6;
    double quiet=mfm_score_peak(m);
    m->blocks=300100;
    Event late={300000,WAVE,1,0,126};
    CHECK(append(m,late));
    double strong=mfm_score_peak(m);
    CHECK(quiet>0 && strong>18*quiet && strong<24*quiet);
    CHECK(!m->block && !m->next && !m->play[3].wave);
    m->events[1].block=300;
    CHECK(mfm_score_peak(m)==strong);
    mfm_close(m);
}
static void mask_test(void) {
    const MFMMask masks[]={
        {0},{UINT64_C(1)<<63,0,0,0},{0,8,0,0},{0,0,2,0},{0,0,1u<<15,0},
        {UINT64_C(1)<<62,8,0,0},{UINT64_C(1)<<63,0,2,0},{0,8,1u<<15,0},
        /* Channel 1 carries both WT_B and CLIP_C. Keep either in isolation. */
        {0,0,0,2},{0,0,0,1u<<17},{0,0,0,(1u<<15)|2},{0,0,0,(1u<<15)|(1u<<17)},
        {0,0,0,0xfffff},{0,0,0,1u<<19}
    };
    const int keep[]={ALL_THREE,WT_B|CLIP_C,WT_A|WT_B,WT_A,WT_B|CLIP_C,WT_A,0,WT_B,
                      WT_A|CLIP_C,WT_A|WT_B,CLIP_C,WT_B,0,ALL_THREE};
    CHECK(sizeof masks/sizeof *masks==sizeof keep/sizeof *keep);
    for (unsigned i=0;i<sizeof masks/sizeof *masks;++i) {
        expect_mask(masks[i],keep[i],0);
        expect_mask(masks[i],keep[i],1);
    }
}
#endif
int main(void) {
    _setmode(_fileno(stdout),_O_BINARY);
    note_test();drums_test();steal_test();custom_test();
    clip_test(0,4);clip_test(0,5);clip_test(0,6);
    clip_test(2,4);clip_test(2,12);clip_test(3,5);clip_test(3,13);clip_test(3,21);
    clip_test(3,12);clip_test(2,21);
#ifdef MFM_MONITOR
    rows_test();
    mask_test();
    late_score_test();
#endif
    printf("%08x\n",digest);
    return 0;
}
