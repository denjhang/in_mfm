
typedef struct { U32 due; const Byte *p,*end; } Track;
typedef struct { U32 due; int serial,ch,key; } Release;
static int earlier(Release a,Release b) {
    return a.due<b.due || (a.due==b.due && a.serial>b.serial);
}
static int append(MFM *m,Event ev) {
    if (m->count==m->capacity) {
        int cap=m->capacity?2*m->capacity:256;
        Event *list=realloc(m->events,cap*sizeof(Event));
        if (!list) return fail(m,"event allocation failed");
        m->events=list;
        m->capacity=cap;
    }
    m->events[m->count++]=ev;
    return 1;
}

static int schedule(MFM *m,Track t[],int num,int tb) {
    static const int shift[]={0,20,-45,-45};
    int bank[16][2]={{0}},nr=0,serial=0,last=0;
    Release r[128];
    Resampler res={1.0,{{0}}};
    U32 epoch=0,base=0,period=(U32)((60000ULL<<18)/(120*tb));
    bank[9][0]=1;
    for (;;) {
        int i=-1,h=-1;
        for (int j=0;j<num;j++) if (t[j].p && (i<0 || t[j].due<t[i].due)) i=j;
        if (i<0) break;
        for (int j=0;j<nr;j++) if (h<0 || earlier(r[j],r[h])) h=j;
        int off=h>=0 && r[h].due<=t[i].due;
        U32 now=off?r[h].due:t[i].due;
        U32 ticks=now-epoch;
        U32 time=base+ticks*(period>>10)+(((period&1023)*ticks)>>10);
        int b=(int)((((time>>8)+1)*44100ULL-1)/128000);
        if (b<last || b>345000) return fail(m,"timeline out of range");
        last=b;
        if (off) {
            Event e={b,NOTE,r[h].ch,r[h].key,0};
            if (!append(m,e)) return 0;
            r[h]=r[--nr];
            continue;
        }
        const Byte *p=t[i].p,*end=t[i].end;
        if (end-p<3) return fail(m,"short event");
        int a=p[0],x=p[1],y=p[2],low=y&63,ch=i*4+(y>>6),extra=0;
        p+=3;
        Event e={b,NONE,ch,0,0};
        if ((a&63)!=63) {
            if (!m->note_profile) return fail(m,"note without profile");
            e.type=NOTE; e.ch=i*4+(a>>6); e.x=45+(a&63)+shift[y&3]; e.y=(y>>2)*2;
            if (nr>=128) return fail(m,"too many pending releases");
            Release add={now+x,++serial,e.ch,e.x};
            r[nr++]=add;
        } else if (a==63) {
            e.type=BEND; e.ch=i*4+(x>>6); e.x=((x&63)<<8)|y;
        } else if (x<128) {
            if (p==end) return fail(m,"short extension");
            int z=*p++;
            if (a==127 && !x) {
                if (z>=m->nwaves) return fail(m,"invalid wave index");
                if (!m->waves[z].data && !decode_wave(m,&m->waves[z],&res)) return 0;
                e.type=WAVE; e.x=z; e.y=2*low;
            } else if (a==255 && x<4) {
                int k=-1;
                for (int j=0;j<nr;j++)
                    if (r[j].ch==i*4+x && r[j].key==45+low+shift[y>>6] &&
                        (k<0 || earlier(r[j],r[k]))) k=j;
                if (k>=0) { r[k].due=now+z; r[k].serial=++serial; }
            } else return fail(m,"unsupported extension");
        } else if (a==127 && (x==0xd0 || x==0xd1)) {
            e.type=x==0xd0?WLEVEL:WPAN; e.x=2*low;
        } else if (a==127 && x==0xf1) {
            if (end-p<1) return fail(m,"short auxiliary length");
            int len=y*256+*p++;
            if (len>end-p) return fail(m,"auxiliary overrun");
            if (len!=3 || p[0] || (p[1]!=0 && p[1]!=3 && p[1]!=8))
                return fail(m,"unsupported effect");
            if (!m->reverb) m->reverb=calloc(1,sizeof(Reverb));
            if (!m->reverb) return fail(m,"effect allocation failed");
            e.type=ROOM;
            e.x=!p[2]?0:p[1]==8?3:p[1]==3?2:1;
            p+=len;
        } else if (a==127 && (x==0xd8 || x==0xd9)) {
            /* Auxiliary commands do not emit a synth note. */
        } else if (a!=255) return fail(m,"unsupported command family");
        else switch (x) {
            case 0xb0: extra=y*256; break;
            case 0xb1:
                if (p!=end) return fail(m,"trailing track data");
                t[i].p=NULL;
                continue;
            case 0xbf:
                epoch=now; base=time; period=(U32)((60000ULL<<18)/((y+20)*tb));
                break;
            case 0xc0: if (!i) { e.type=GLOBAL; e.x=(y>>1)*127>>7; } break;
            case 0xd0: case 0xd1: bank[ch][x&1]=low; break;
            case 0xd2: {
                int first=bank[ch][0],second=bank[ch][1];
                e.type=PROGRAM;
                e.x=first?(first==1 && second==52?20:120):(second==52?125:second==54?17:121);
                e.y=low+64*(second&1);
                if (m->custom && e.x==121 && m->custom->alias[e.y]) {
                    e.x=17;
                    e.y=m->custom->alias[e.y]-228;
                }
                break;
            }
            case 0xd3: e.type=LEVEL; e.x=2*low; break;
            case 0xd4: e.type=PAN; e.x=2*low; break;
            case 0xd5: e.type=SPAN; e.x=low*128; break;
            case 0xd6: e.type=MODULATION; e.x=2*low; break;
            default: return fail(m,"unsupported track command");
        }
        if (e.type && !append(m,e)) return 0;
        if (p==end) return fail(m,"missing terminator");
        t[i].due=now+extra+*p;
        t[i].p=p+1;
    }
    m->blocks=last+1001;
    return 1;
}

/* Early single-clip exports use a four-byte trigger and fixed control
   records. Treat them as one-shots only when the entire layout matches.
   In particular, FF DE/DF are not accepted in ordinary score tracks. */
static int clip_layout(const MFM *m,const Track t[4],const Byte *header,size_t size) {
    static const Byte trigger[]={6,127,0,63,0,255,191,106};
    static const Byte empty[]={255,255,177,0};
    static const Byte setup[]={192,209,210,209,210,209,210,209,210,211,212};
    if (m->nwaves!=1 || !m->note_profile || be32(header+4)!=size-8 ||
        memcmp(m->waves[0].encoded,"\x00\x05\x00",3)) return 0;
    const Byte *p=t[0].p-1;
    size_t len=(size_t)(t[0].end-p);
    if (len<sizeof trigger || memcmp(p,trigger,sizeof trigger)) return 0;
    if (be16(header+8)==1) {
        if (len!=8 && !(len==12 && !memcmp(p+8,"\x30\xff\xde\x00",4))) return 0;
    } else if (be16(header+8)==256) {
        if (len!=56 || memcmp(p+52,empty,4)) return 0;
        for (size_t i=0;i<sizeof setup;i++) {
            const Byte *q=p+8+4*i;
            if (q[0] || q[1]!=255 || q[2]!=setup[i]) return 0;
        }
    } else return 0;
    for (int i=1;i<4;i++) {
        p=t[i].p-1;
        len=(size_t)(t[i].end-p);
        if (len==4 && !memcmp(p,empty,4)) continue;
        if (i!=1 || (len&3)) return 0;
        for (size_t j=0;j<len;j+=4)
            if (p[j]!=96 || p[j+1]!=255 || p[j+2]!=(j+4==len?223:222) || p[j+3])
                return 0;
    }
    return 1;
}

/* The outer size is advisory on GD. All nested lengths must fit exactly. */
static int read_file(MFM *m,const Byte *d,size_t size) {
    if (!d || size<14 || size>1048576 || memcmp(d,"mfmp",4) || d[8]>1)
        return fail(m,"invalid MFMP header");
    int count=be16(d+10),meta=14+be16(d+12),pos=14,tb=48,note=0,nt=0,seen=0;
    Track t[4];
    if (meta>(int)size || count>6) return fail(m,"bad header lengths");
    while (pos<meta) {
        const Byte *tag=d+pos;
        if (meta-pos<6) return fail(m,"short metadata");
        int n=be16(tag+4);
        pos+=6;
        if (n>meta-pos) return fail(m,"metadata overrun");
        if (!memcmp(tag,"note",4)) note=n==2 && be16(d+pos)==1;
        if (!memcmp(tag,"tmbs",4) && n==2 && be16(d+pos)) tb=be16(d+pos);
        if (!memcmp(tag,"ext",3) && tag[3]>='a' && tag[3]<='c') return fail(m,"extended layout");
        pos+=n;
    }
    m->note_profile=note;
    for (int i=0;i<count;i++) {
        if ((int)size-pos<8) return fail(m,"short chunk");
        const Byte *tag=d+pos;
        U32 n=be32(tag+4);
        pos+=8;
        if (n>size-pos) return fail(m,"chunk overrun");
        int end=pos+(int)n;
        if (!memcmp(tag,"trac",4) && nt<4 && n>=4) {
            t[nt].due=d[pos]; t[nt].p=d+pos+1; t[nt++].end=d+end;
        } else if (!memcmp(tag,"wave",4) && !seen && n>=2) {
            seen=1;
            int nw=be16(d+pos);
            if (nw>256) return fail(m,"wave count");
            m->nwaves=nw;
            pos+=2;
            for (int j=0;j<nw;j++) {
                if (end-pos<4) return fail(m,"short wave record");
                U32 len=be32(d+pos);
                pos+=4;
                if (len>(U32)(end-pos)) return fail(m,"wave overrun");
                if (len<4) return fail(m,"short wave");
                m->waves[j].encoded=d+pos;
                m->waves[j].length=(int)len;
                pos+=(int)len;
            }
            if (pos!=end) return fail(m,"trailing wave bytes");
        } else if (!memcmp(tag,"ucs ",4)) {
            if (!custom_bank(m,d+pos,d+end)) return 0;
        } else return fail(m,"unsupported chunk");
        pos=end;
    }
    if (pos!=(int)size || !nt || (!note && !seen)) return fail(m,"bad block layout");
    int ok;
    if (nt==4 && !m->custom && clip_layout(m,t,d,size)) {
        /* The clip determines playback length. The auxiliary marker
           count is not reliable for timings, even on the short exports. */
        Resampler res={1.0,{{0}}};
        ok=decode_wave(m,&m->waves[0],&res);
        if (ok) {
            Event e={0,WAVE,0,0,126};
            m->blocks=(m->waves[0].count+MFM_FRAMES-1)/MFM_FRAMES;
            ok=append(m,e);
        }
    } else {
        ok=schedule(m,t,nt,tb);
    }
    for (int j=0;j<m->nwaves;j++) m->waves[j].encoded=NULL;
    return ok;
}
