/* G.726 linear output for the 2- and 4-bit MFMP variants. The predictor
   uses the codec's signed 11-bit floating history, including negative zero. */
typedef struct {
    int a[2], b[6], pk[2], sr[2], dq[6], yl, yu, dms, dml, ap, td;
} Predictor;

static int bits_used(int x) {
    int n=0;
    while (x) { x>>=1; ++n; }
    return n;
}
static int history(int mag,int sign) {
    int exp=bits_used(mag);
    return sign*1024+exp*64+(mag?((mag*64)>>exp):32);
}
static int product(int coefficient,int sample) {
    int a=coefficient>>2, mag=abs(a)&8191, exp=bits_used(mag);
    int mant=mag?((mag*64)>>exp):32;
    int scale=exp+((sample>>6)&15)-19;
    int value=(mant*(sample&63)+48)>>4;
    value=scale<0?value>>-scale:(value<<scale)&32767;
    return ((a<0)^(sample>>10))?-value:value;
}
static void reset_predictor(Predictor *s) {
    memset(s,0,sizeof *s);
    s->yl=34816; s->yu=544;
    for (int j=0;j<2;j++) s->sr[j]=32;
    for (int j=0;j<6;j++) s->dq[j]=32;
}
static int linear(Predictor *s,int code,int bits) {
    static const int logq[]={-2048,4,135,213,273,323,373,425,116,365};
    static const int scale[]={-12,18,41,64,112,198,355,1122,-22,439};
    static const int speed[]={0,0,0,1,1,1,3,7,0,7};
    int sign=code>>(bits-1);
    int idx=(sign?((1<<bits)-1-code):code)+(bits==2?8:0);
    int sum=0;
    for (int j=0;j<6;j++) sum+=product(s->b[j],s->dq[j]);
    int zero=(I16)sum>>1;
    for (int j=0;j<2;j++) sum+=product(s->a[j],s->sr[j]);
    int pred=(I16)sum>>1;
    int y=s->yl>>6;
    y+=((s->yu-y)*clamp(s->ap>>2,0,64))/64;
    int log=logq[idx]+(y>>2);
    int mag=log<0?0:((128+(log&127))*128)>>(14-(log>>7));
    int sr=(I16)(pred+(sign?-mag:mag)), err=(I16)(zero+(sign?-mag:mag));
    int pk=err<0, hi=s->yl>>15;
    int threshold=hi>9?31744:(32+((s->yl>>10)&31))<<hi;
    int reset=s->td && mag>((threshold+(threshold>>1))>>1);
    s->yu=clamp(y+(((scale[idx]*32)-y)>>5),544,5120);
    s->yl+=s->yu+((-s->yl)>>6);
    if (reset) {
        memset(s->a,0,sizeof s->a); memset(s->b,0,sizeof s->b);
    } else {
        int neg=pk^s->pk[0];
        int a2=s->a[1]-(s->a[1]>>7);
        if (err) {
            int f=neg?s->a[0]:-s->a[0];
            a2+=(f<-8191?-256:f>8191?255:f>>5)+((pk^s->pk[1])?-128:128);
        }
        s->a[1]=clamp(a2,-12288,12288);
        int limit=15360-s->a[1];
        int a1=s->a[0]-(s->a[0]>>8)+(err?(neg?-192:192):0);
        s->a[0]=clamp(a1,-limit,limit);
        for (int j=0;j<6;j++) {
            s->b[j]-=s->b[j]>>8;
            if (mag) s->b[j]=(I16)(s->b[j]+(sign==(s->dq[j]>>10)?128:-128));
        }
    }
    memmove(s->dq+1,s->dq,5*sizeof(int));
    s->dq[0]=history(mag,sign);
    s->sr[1]=s->sr[0]; s->sr[0]=history(abs(sr)&32767,sr<0);
    s->pk[1]=s->pk[0]; s->pk[0]=pk;
    s->td=!reset && s->a[1]<-11776;
    s->dms+=(speed[idx]*512-s->dms)>>5;
    s->dml+=(speed[idx]*2048-s->dml)>>7;
    int fast=y<1536 || s->td || abs(4*s->dms-s->dml)>=(s->dml>>3);
    s->ap=reset?256:s->ap+(((fast?512:0)-s->ap)>>4);
    return clamp(sr,-8192,8191)*4;
}
