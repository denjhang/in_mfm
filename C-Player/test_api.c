/* Synthetic, independent single-note probes. */
#include "mfm.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check_programs(void) {
    uint8_t data[]={
        'm','f','m','p',0,0,0,42,1,0,0,1,0,8,'n','o','t','e',0,2,0,1,
        't','r','a','c',0,0,0,20,0,255,0xd0,0,0,255,0xd1,0,
        0,255,0xd2,0,0,24,8,252,8,255,0xb1,0
    };
    for (int i=0;i<128+47+32;i++) {
        int drum=i>=128;
        int alternate=i>=175;
        int key=alternate?35+i-175:drum?35+i-128:69;
        data[33]=(uint8_t)drum;
        data[37]=(uint8_t)(alternate?52:(!drum && i>=64));
        data[41]=(uint8_t)(drum?0:i%64);
        data[43]=(uint8_t)(key<45?key:key-45);
        data[45]=(uint8_t)(key<45?254:252);
        MFM *m=mfm_open(data,sizeof data,NULL);
        assert(m);
        int audible=0;
        int16_t pcm[256];
        for (int b=0;b<32;b++) {
            assert(mfm_render(m,pcm,NULL)==128);
            for (int k=0;k<256;k++) if (pcm[k]) audible=1;
        }
        assert(audible);
        mfm_close(m);
    }
    puts("Voices OK: 128 melodic, 47 percussion and 32 bank-20 mappings");
}

static void check_pan(void) {
    uint8_t data[]={
        'm','f','m','p',0,0,0,34,1,0,0,1,0,8,'n','o','t','e',0,2,0,1,
        't','r','a','c',0,0,0,12,0,24,12,128,4,255,0xd4,32,8,255,0xb1,0
    };
    MFM *a=mfm_open(data,sizeof data,NULL);
    data[36]=0xd1; data[37]=0; /* Inert bank select in place of center pan. */
    MFM *b=mfm_open(data,sizeof data,NULL);
    assert(a && b);
    int16_t pcm[256];
    int32_t x[256],y[256];
    for (int i=0;i<48;i++) {
        assert(mfm_render(a,pcm,x)==128);
        assert(mfm_render(b,pcm,y)==128);
        assert(!memcmp(x,y,sizeof x));
    }
    mfm_close(a); mfm_close(b);
    puts("Pan OK: no level jump on repeated center pan");
}

/* A self-contained 4.5 s clip exceeds the usual synthesis postroll. */
static void check_clip(void) {
    static const uint8_t header[]={
        'm','f','m','p',0,0,0,0,0,1,0,5,0,8,'n','o','t','e',0,2,0,1,
        'w','a','v','e',0,0,0x46,0x59,0,1,0,0,0x46,0x53,0,5,0
    };
    static const uint8_t tracks[]={
        't','r','a','c',0,0,0,8,6,127,0,63,0,255,191,106,
        't','r','a','c',0,0,0,8,96,255,222,0,96,255,223,0,
        't','r','a','c',0,0,0,4,255,255,177,0,
        't','r','a','c',0,0,0,4,255,255,177,0
    };
    uint8_t data[sizeof header+18000+sizeof tracks];
    memcpy(data,header,sizeof header);
    data[6]=(uint8_t)((sizeof data-8)>>8);
    data[7]=(uint8_t)((sizeof data-8)&255);
    for (int i=0;i<18000;i++) data[sizeof header+i]=(uint8_t)(i&1?0xbb:0x33);
    memcpy(data+sizeof header+18000,tracks,sizeof tracks);
    MFM *m=mfm_open(data,sizeof data,NULL);
    assert(m && mfm_total_frames(m)==198528);
    int16_t pcm[256];
    int frames=0,last=0;
    while (mfm_render(m,pcm,NULL)==128) {
        for (int i=0;i<256;i++) if (pcm[i]) last=frames+i/2;
        frames+=128;
    }
    assert(!mfm_error(m) && frames==198528 && last>=198322 && last<198450);
    mfm_close(m);
    data[sizeof header+18000+30]=222;
    assert(!mfm_open(data,sizeof data,NULL));
    puts("Single-clip duration, tail and invalid auxiliary record OK");
}

int main(void) {
    check_clip();
    check_programs();
    check_pan();
    uint8_t test[]={
        'm','f','m','p',0,0,0,42, 1,0,0,1,0,8,
        'n','o','t','e',0,2,0,1,
        't','r','a','c',0,0,0,20,
        0,255,0xd1,1, 0,255,0xd2,19,
        0,39,8,240, 1,63,32,0, 8,255,0xb1,0
    };
    const char *err=NULL;
    for (size_t n=0;n<sizeof test;n++)
        assert(!mfm_open(test,n,&err) && err);
    MFM *a=mfm_open(test,sizeof test,&err);
    assert(a && !err);
    test[7]=0; /* Entirely ignore the GD outer-size mismatch. */
    MFM *b=mfm_open(test,sizeof test,&err);
    assert(b && !err);
    test[41]=0; /* Velocity zero instead of an attack. */
    MFM *silent=mfm_open(test,sizeof test,&err);
    assert(silent && !err);
    memset(test,0,sizeof test);
    uint32_t total=0;
    int heard=0;
    int16_t pcm[256],other[256];
    int32_t mix[256];
    while (mfm_render(a,pcm,mix)==128) {
        assert(mfm_render(b,other,NULL)==128);
        assert(!memcmp(pcm,other,sizeof pcm));
        assert(mfm_render(silent,other,NULL)==128);
        for (int j=0;j<256;j++) {
            assert(other[j]==0);
            if (pcm[j]) heard=1;
            int64_t x=mix[j];
            x=x<0?(-((-x)>>9)):((x*32767)>>24);
            assert(pcm[j]==(x>32767?32767:x< -32768?-32768:x));
        }
        total+=128;
    }
    assert(heard && total==mfm_total_frames(a));
    assert(!mfm_error(a) && mfm_render(a,pcm,NULL)==0);
    assert(mfm_render(b,pcm,NULL)==0 && mfm_render(silent,pcm,NULL)==0);
    mfm_close(a); mfm_close(b); mfm_close(silent);
    puts("API OK: truncation, input lifetime, parallel instances, velocity, PCM, EOF");
    return 0;
}
