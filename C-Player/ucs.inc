/* Private sample memory and program descriptors. Never write to the ROM bank. */
struct Custom {
    int8_t pcm[sizeof samples];
    Byte wave[8][12], region[8][32];
    unsigned waves, regions;
    Byte alias[256];
};

static int custom_bank(MFM *m,const Byte *p,const Byte *end) {
    if (m->custom || end-p<2) return fail(m,"invalid ucs");
    Custom *b=calloc(1,sizeof *b);
    if (!b) return fail(m,"ucs allocation failed");
    m->custom=b;
    memcpy(b->pcm,samples,sizeof samples);
    int count=be16(p); p+=2;
    for (int i=0;i<count;i++) {
        if (end-p<4) return fail(m,"short ucs record");
        U32 len=be32(p); p+=4;
        if (len<4 || len>(U32)(end-p) || p[0]!=128) return fail(m,"invalid ucs record");
        int id=p[2];
        if (!p[1]) {
            int off=be16(p+2);
            if (off+len-4>8192) return fail(m,"ucs sample bounds");
            memcpy(b->pcm+131072+off,p+4,len-4);
        } else if (p[1]==1 && len==13 && id%10==0 && id<80) {
            id/=10;
            Byte *w=b->wave[id];
            for (int j=0;j<5;j++) {
                int k=2*j+(j>=3?2:0);
                w[k]=p[4+j*2]; w[k+1]=p[3+j*2];
            }
            if (le16(w)<32768 || 4*le16(w)+le16(w+4)>=sizeof samples ||
                le16(w+2)>le16(w+4) || le16(w+10)>32767)
                return fail(m,"ucs descriptor bounds");
            b->waves|=1u<<id;
        } else if (p[1]==2 && len==35 && id%32==0) {
            id/=32;
            const Byte *r=p+3;
            if (r[0]!=255 || r[1]<192 || r[1]>=200 || r[5]>127 || r[29]>127 || r[30]>127)
                return fail(m,"unsupported ucs region");
            memcpy(b->region[id],r,32);
            b->regions|=1u<<id;
        } else if (p[1]==3 && len==4 && p[3]>=228 && p[3]<236) {
            b->alias[id]=p[3];
        } else return fail(m,"unsupported ucs record");
        p+=len;
    }
    for (int j=0;j<8;j++) if ((b->regions>>j)&1)
        if (!(b->waves & (1u<<(b->region[j][1]-192)))) return fail(m,"missing ucs wave");
    return p==end || fail(m,"trailing ucs data");
}
static const Byte *region_at(MFM *m,int i) {
    if (m->custom && i>=576 && i<584 && (m->custom->regions&(1u<<(i-576))))
        return m->custom->region[i-576];
    return regions+32*i;
}
static const Byte *wave_at(MFM *m,int i) {
    if (m->custom && i>=192 && i<200 && (m->custom->waves&(1u<<(i-192))))
        return m->custom->wave[i-192];
    return wave_info+12*i;
}
