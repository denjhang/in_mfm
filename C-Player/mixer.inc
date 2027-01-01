static int volume(int a,int b) { return ((a*b>>15)*32512)>>15; }

/* Slot word offsets follow the measured envelope state. */
static void apply(Slot *s,const I16 *p) {
    I16 *w=s->w;
    switch (p[0]) {
    case 3: {
        const I16 init[48]={
            3,0,16384,0,p[32],p[33],p[34],p[35],p[38],p[39],p[36],p[37],
            p[8],p[9],p[10],p[11],32767,p[12],p[13],p[14],p[15],0,0,0,
            0,0,p[6],p[7],p[22],p[23],p[24],p[25],p[26],p[27],
            p[16],p[17],p[18],p[19],p[20],p[21],p[29],p[30],p[28],0,
            0,0,p[14],p[15]
        };
        memcpy(w,init,sizeof init);
        Voice v={p[2]&65535,0,p[4]*65536,p[3]*65536,0,
                 (volume(p[8],p[13])&65535)*128,0,0,0,0,p[31],p[40],0,0};
        s->v=v;
        break;
    }
    case 2: case 4:
#ifdef MFM_MONITOR
        s->monitor.flags|=2;
#endif
        w[0]&=~2; w[13]=p[0]==2?p[2]:32767; w[15]=-1; w[16]=0;
        if (p[0]==2) {
            w[37]=w[31]=-1;
            w[35]=p[3]; w[38]=p[4]; w[29]=p[5]; w[32]=p[6];
        }
        break;
    case 5:
        w[18]=p[2];
        for (int j=0;j<2;j++) {
            int dest=p[3+j],cur=w[19+j];
            w[46+j]=(I16)dest;
            w[44+j]=(I16)(1024*((dest>cur)-(dest<cur)));
        }
        break;
    case 6: w[26]=p[2]; w[27]=p[3]; break;
    case 7:
        w[6]=p[2]; w[7]=p[3];
        if (w[5]>0) w[5]=0;
        break;
    }
}

static Voice prepare(Slot *s) {
    I16 *w=s->w;
    Voice v=s->v;
    w[2]=(I16)(w[2]+w[3]);
    int lfo=(w[2]>=0?w[2]:~w[2])-16384;
    I16 mod[3];
    for (int j=0;j<3;j++) mod[j]=(I16)(8192+(w[6+2*j+(lfo<=0)]*lfo>>14));
    v.cutoff=clamp((int)(((I64)(w[42]*mod[1]>>13)*w[34])>>13),w[40],w[41]);
    int inc=w[27]*65536+(w[26]&65535);
    v.step=(int)((((I64)inc*mod[0]>>13)*w[28])>>13);
    const int stages[]={34,28,12};
    for (int j=0;j<3;j++) {
        int i=stages[j];
        int delta=(I16)(w[i+4]-w[i])*w[i+1]>>15;
        w[i]=(I16)(w[i]+delta);
        if (i==12) w[23]=(I16)delta;
    }
    v.gain&=~127;
    v.ramp=(I16)(volume(w[12],w[18])-(v.gain>>7));
    for (int i=0;i<2;i++) {
        int slope=w[44+i];
        if (slope) {
            I16 cur=(I16)(w[19+i]+slope);
            if ((I16)(w[46+i]-cur)*slope<0) { cur=w[46+i]; w[44+i]=0; }
            w[19+i]=cur;
        }
        w[21+i]=(I16)(w[19+i]*mod[2]>>15);
    }
    v.left=w[21]; v.right=w[22];
    if (w[5]>=0 && w[5]--==0) w[3]=w[4];
    for (int j=0;j<3;j++) {
        int i=stages[j];
        if (w[i+3]>=0 && w[i+3]--==0) {
            w[i+1]=w[i+2]; w[i+4]=w[i+5];
            if (i==12) w[0]&=~2;
        }
    }
    return v;
}
static void recycle(MFM *m) {
    int level[64]={0};
    for (int i=0;i<64;i++) {
        I16 *w=m->slot[i].w;
        if (!(w[0]&1)) continue;
        level[i]=((w[12]>>5)&65535)|(w[0]&2?2048:0);
        if (!level[i]) w[0]=0;
    }
    for (int j=m->notes-1;j>=0;j--) {
        Note *n=m->note+m->order[j];
        if (n->priority&4096) { n->priority=4095; continue; }
        n->priority=0;
        int kept=0;
        for (int i=0;i<n->n;i++) {
            int s=n->slot[i];
            if (!level[s]) m->available[m->free_count++]=s;
            else {
                n->slot[kept]=s;
                n->region[kept++]=n->region[i];
                if (level[s]>n->priority) n->priority=level[s];
            }
        }
        n->n=kept;
        if (!kept) drop(m,j);
    }
}
static int synthesize(MFM *m,Queue *prev,I32 out[256]) {
    Voice active[64];
    int map[64],n=0;
    const I16 cut[]={4,0,0};
    /* Previous block's steals precede DSP. Its other commands follow DSP. */
    for (int i=0;i<64;i++) {
        Slot *s=&m->slot[i];
        if ((prev->cuts>>i)&1) apply(s,cut);
        if (s->w[0]&1) {
            map[n]=i;
            active[n]=prepare(s);
#ifdef MFM_MONITOR
            /* The delayed owner still supplies this block before a steal. */
            active[n].muted=(uint8_t)(((m->mask.wt>>i)&1) ||
                (s->monitor.ch<16 && ((m->mask.channels|m->mask.rows) & (1u<<s->monitor.ch))));
#endif
            ++n;
        }
    }
    if (gd_block(active,n,m->custom?m->custom->pcm:samples,sizeof samples,-7,out))
        return fail(m,"waveform bounds");
    for (int i=0;i<n;i++) m->slot[map[i]].v=active[i];
#ifdef MFM_MONITOR
    /* The old owner contributes through this block even when its slot
       receives a new attack below. A cut has already reached apply(). */
    for (int i=0;i<n;i++) {
        MFMVoice *d=&m->snapshot.voice[map[i]];
        *d=m->slot[map[i]].monitor;
        d->level_l=active[i].peak_l;
        d->level_r=active[i].peak_r;
        if (d->ch<16) m->wt_started|=1u<<d->ch;
    }
    m->snapshot.wt_started=m->wt_started;
#endif
    for (int i=0;i<prev->n;i++) {
        I16 *p=prev->list[i].p;
        apply(&m->slot[p[1]],p);
#ifdef MFM_MONITOR
        MFMVoice *current=&m->slot[p[1]].monitor;
        const MFMVoice *command=&prev->list[i].monitor;
        if (p[0]==3) *current=*command;
        if (p[0]==5) {
            current->volume=command->volume;
            current->pan=command->pan;
        }
        if (p[0]==6) current->bend=command->bend;
#endif
    }
    recycle(m);
    return 1;
}
