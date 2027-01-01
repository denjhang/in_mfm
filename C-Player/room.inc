/* Parallel feedback combs clocked on alternating stereo frames.
   The preset tuples are (first delay in ms, RT60 in seconds, dry, wet):
   (11, 0.35, .91, .29), (18, 0.90, .89, .23), (26, 1.65, .87, .16).
   With F=22050 Hz and j=0..7, choose the nearest prime sample count
   N[j] to F*(first + 1.8*j + 0.16*j*j)/1000. Each ring's exclusive
   end is the cumulative sum of these lengths. The Q15 feedback is
   round(32768*10^(-3*N[j]/(F*RT60))) for 60 dB of decay per RT60.
   Dry and wet weights are rounded to Q14. */
typedef struct {
    int dry, wet, end[8], feedback[8];
} Room;
enum { ROOM_SAMPLES=6180 };
static const Room room[]={
    {1<<14,0,{0},{0}},
    {14909,4751,{241,524,861,1258,1715,2238,2845,3536},
     {26410,25435,24235,22968,21767,20519,19032,17654}},
    {14582,3768,{397,836,1327,1874,2487,3170,3931,4784},
     {28539,28125,27620,27087,26472,25834,25142,24350}},
    {14254,2621,{571,1188,1849,2576,3363,4222,5159,ROOM_SAMPLES},
     {29401,29146,28903,28543,28220,27837,27428,26994}}
};
struct Reverb {
    int preset, pos[8], history[2][4];
#ifdef MFM_LISTENING
    I32 delay[ROOM_SAMPLES];
#else
    I16 delay[ROOM_SAMPLES];
#endif
};
static void set_room(Reverb *r,int preset) {
    if (r->preset==preset) return;
    memset(r,0,sizeof *r);
    r->preset=preset;
    for (int j=1;j<8;j++) r->pos[j]=room[preset].end[j-1];
}
static void process_room(Reverb *r,I32 *out) {
    const Room *a=&room[r->preset];
    for (int i=0;i<128;i++) {
        int ch=i&1,avg=0;
        I32 *src=out+i*2;
        for (int j=ch;j<8;j+=2) {
            int k=r->pos[j];
            r->pos[j]=k+1<a->end[j]?k+1:(j?a->end[j-1]:0);
            /* Read and overwrite the same slot for a full N-sample delay.
               Truncation toward zero lets quiet feedback die away. */
#ifdef MFM_LISTENING
            int v=r->delay[k];
            I64 fb=(I64)v*a->feedback[j]/32768;
            avg+=v;
            r->delay[k]=guard_bus(src[(j^(j>>1))&1]+fb);
#else
            int v=r->delay[k], fb=v*a->feedback[j]/32768;
            avg+=v;
            r->delay[k]=(I16)clamp(src[(j^(j>>1))&1]+fb,-32768,32767);
#endif
        }
        int *h=r->history[ch];
        h[0]=h[1]; h[1]=h[2]; h[2]=h[3]; h[3]=avg/4;
        int wet[2];
        wet[ch]=h[1];
        h=r->history[1-ch];
        /* Cubic Lagrange interpolation at x=1.5 for knots 0,1,2,3.
           Both channels then represent the wet signal four frames ago. */
        wet[1-ch]=(int)((9LL*(h[1]+h[2])-(h[0]+h[3]))/16);
        for (int j=0;j<2;j++)
#ifdef MFM_LISTENING
            src[j]=guard_bus(((I64)a->dry*src[j]+(I64)a->wet*wet[j])>>14);
#else
            src[j]=clamp((a->dry*src[j]+a->wet*wet[j])>>14,-32768,32767);
#endif
    }
}
