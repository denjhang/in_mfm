/* 02 is mono, 03 stores separate left and right planes. Each predictor
   feeds an independent zero-stuffing interpolator at 32 kHz.

   Sixth-order Butterworth low-pass, cutoff = 0.85 * input Nyquist.
   Bilinear transform with prewarping. To reproduce each row (b, c, d)
   for L = 2 or 4 and section j = 0..2 in increasing Q order:
     w = tan(pi * 0.425 / L)
     t = 2*w*cos((2*j+1)*pi/12)
     D = 1 + t + w*w
     b = w*w/D, c = 2*(1-w*w)/D, d = -(1-t+w*w)/D
   H(z) = b*(1+z^-1)^2 / (1-c*z^-1-d*z^-2). */
static double interpolate(double h[9],int factor) {
    static const double sos[2][3][3]={
        {{0.19764333850064572,0.24075998706141075,-0.03133334106399358},
         {0.22711796393486464,0.27666461451820357,-0.18513647025766203},
         {0.30621327915413740,0.37301487460424276,-0.59786799122079210}},
        {{0.06717247362116116,0.98287547388350170,-0.25156536836814636},
         {0.07465858120718810,1.09241307380361490,-0.39104739863236720},
         {0.09251719815019238,1.35372244123518200,-0.72379123383595150}}
    };
    if (factor==1) return h[0];
    double v=h[0],y[3];
    /* h[1..2] are the caller's delayed inputs. Each pair h[3..4],
       h[5..6], h[7..8] holds one section's previous two outputs and
       doubles as the next section's input history. Commit them last. */
    for (int j=0;j<3;j++) {
        int k=2*j;
        const double *a=sos[factor==4][j];
        v=a[0]*(v+2*h[k+1]+h[k+2])+a[1]*h[k+3]+a[2]*h[k+4];
        y[j]=v;
    }
    for (int j=0;j<3;j++) {
        h[2*j+4]=h[2*j+3]; h[2*j+3]=y[j];
    }
    /* The unity-DC cascade sees only one nonzero input per L samples. */
    return factor*v;
}
static int decode_wave(MFM *m,Wave *w,Resampler *res) {
    const Byte *p=w->encoded;
    int n=w->length;
    static const int mult[]={230,230,230,230,307,409,512,614};
    if (n<4) return fail(m,"short wave");
    int type=p[0],rate=p[1],channels=type==3?2:1;
    /* Only the 02/03 codec interprets low code 4 as two bits.
       In a 00 record the same byte means 4 kHz, four bits. */
    int bits=(type && (rate==4 || rate==12))?2:4,factor=1,hz=32000;
    if (!type && !p[2] && rate>=4 && rate<=6) hz=4000<<(rate-4);
    else if (((type==2 && !p[2]) || (type==3 && p[2]==2)) &&
             ((rate==4 && type==2) || rate==5 || rate==12 || rate==13 || rate==21))
        factor=rate<=5?4:rate==21?1:2;
    else return fail(m,"unsupported wave");
    p+=3; n-=3;
    if (n%channels) return fail(m,"unequal wave planes");
    int bytes=n/channels, length=bytes*(8/bits)*factor;
    int capacity=(int)(((I64)length*44100)/hz)+2;
    w->channels=channels;
    w->bandwidth=type?channels*(32000/factor):0;
#ifdef MFM_MONITOR
    w->source_rate=hz/factor;
    w->source_bits=bits;
#endif
    w->data=malloc((size_t)capacity*channels*sizeof(int));
    if (!w->data) return fail(m,"wave allocation failed");
    /* Carry the 32 kHz resampler state across 02/03 loads only. */
    double start=type?res->phase:1.0;
    for (int ch=0;ch<channels;ch++,p+=bytes) {
        int hist[8]={0},step=127,s=0,count=0;
        if (type) memcpy(hist,res->history[ch],sizeof hist);
        double phase=start,h[9]={0};
        Predictor predictor;
        reset_predictor(&predictor);
        for (int i=0;i<length;i++) {
            if (!type) {
                int c=(p[i/2]>>(i&1?0:4))&15;
                int d=(step>>3)+(c&1?step>>2:0)+(c&2?step>>1:0)+(c&4?step:0);
                s=clamp(s+(c&8?-d:d),-32768,32767);
                step=clamp(step*mult[c&7]>>8,127,24576);
            } else {
#ifdef MFM_LISTENING
                /* A reconstructed peak between two ADPCM samples may
                   exceed int16. Keep it until the stereo gain stage. */
                s=clamp((int)interpolate(h,factor),-262144,262143);
#else
                s=clamp((int)interpolate(h,factor),-32768,32767);
#endif
                s=((s*4095)/4096*4095)/4096;
                h[2]=h[1]; h[1]=h[0]; h[0]=0;
                if (!(i%factor)) {
                    int bit=(i/factor)*bits;
                    int code=(p[bit>>3]>>(bit&7))&((1<<bits)-1);
                    h[0]=linear(&predictor,code,bits);
                }
            }
            memmove(hist,hist+1,7*sizeof(int));
            hist[7]=s>>6;
            phase-=1.0;
            while (phase<1.0) {
                int k=(int)(phase*512),sum=0;
                for (int j=0;j<4;j++)
                    sum+=hist[j]*ad_filter[k+(3-j)*512]+hist[j+4]*ad_filter[512-k+j*512];
                if (count>=capacity) return fail(m,"wave output bounds");
                w->data[count++*channels+ch]=sum>>8;
                phase+=hz/44100.0;
            }
        }
        w->count=count;
        if (type) {
            memcpy(res->history[ch],hist,sizeof hist);
            res->phase=phase;
        }
    }
    w->encoded=NULL;
    return 1;
}
