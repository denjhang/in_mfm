/* Generated instrument curves. See make_bank.py for units and ranges. */
static int amp(int i) { return levels[i]; }
static int side(int i) { return stereo_pan[i]; }
static int drum(int p) {
    if (p>=128 && p<=174) return p-128;
    if (p>=207 && p<=221) return p-207+48;
    return -1;
}
static int position(int p,int pan) {
    int d=drum(p);
    return clamp(pan+(d>=0?drums[d]-64:0),0,127);
}
static int step(MFM *m,const Byte *r,int key,int bend,int update,int *mapped) {
    const Byte *w=wave_at(m,r[1]);
    int rate=(int)(le16(w+8)+((U32)le16(w+10)<<16));
    int mode=r[28]>>6,offset=(int8_t)r[4],fine=(int8_t)r[3]+bend;
    if (mode==2) key=64;
    if (mode==1) {
        int d=key-(update?r[4]:offset)-64;
        /* Split the magnitude before applying the sign. This also avoids
           incorrect optimized signed remainder on MSVC 19.51 for -232. */
        int sign=d<0?-1:1;
        unsigned magnitude=(unsigned)(d*sign);
        key=64+(update?r[4]:0)+sign*(int)(magnitude>>2);
        fine+=sign*(int)(magnitude&3)*16;
    }
    if (mapped) *mapped=key;
    int pitch=(key+offset)*64+fine;
    int t=129-(pitch>>6),oct=(t>0?t+11:t)/12;
    int i=pitch+(12*oct-129)*64;
    if (oct < -18 || oct>45) return 0;
    return (int)(((I64)pitch_ratio[i]*rate)>>(oct+18));
}

static I16 *request(MFM *m,Queue *q,int kind,int slot) {
    if (q->n==q->cap) {
        int n=q->cap?2*q->cap:64;
        Request *list=n<=65536?realloc(q->list,n*sizeof(Request)):NULL;
        if (!list) { fail(m,"voice queue limit"); return NULL; }
        q->list=list; q->cap=n;
    }
    I16 *p=q->list[q->n++].p;
    p[0]=(I16)kind; p[1]=(I16)slot;
    return p;
}
static int note_gain(const Channel *c,const Byte *r,int velocity) {
    int gain=amp(c->level)*amp(r[30])>>15;
    return gain*amp(velocity)>>15;
}
static void params(MFM *m,I16 *p,Channel *c,int patch,int key,int velocity,const Byte *r) {
    const Byte *w=wave_at(m,r[1]);
    int pitch,delta=step(m,r,key,c->bend,0,&pitch);
    int pan=position(patch,c->pan);
    int index=r[31]>>4,scale=(r[31]>>2)&3,adj=pitch-r[2];
    int k=r[17]+(!scale?adj:-(adj>>(scale-1)));
    k=clamp(k,16,112)-16+97*index;
    int gain=note_gain(c,r,velocity);
    p[2]=(I16)le16(w); p[3]=(I16)le16(w+2); p[4]=(I16)le16(w+4); p[5]=0;
    p[6]=(I16)delta; p[7]=(I16)(delta>>16);
    p[8]=(I16)amp(2*(r[28]&63));
    p[9]=(I16)env_rate[r[25]]; p[10]=(I16)env_rate[r[26]];
    p[11]=(I16)attack_time[r[25]]; p[12]=(I16)amp(r[29]); p[13]=(I16)gain;
    p[14]=(I16)side(128-pan); p[15]=(I16)side(pan);
    for (int j=0;j<2;j++) {
        const Byte *a=r+18-8*j;
        I16 *u=p+16+j*6;
        u[0]=(I16)env_scale[a[3]]; u[1]=(I16)env_rate[a[0]];
        u[2]=(I16)env_rate[a[1]]; u[3]=(I16)attack_time[a[0]];
        u[4]=(I16)env_scale[a[6]]; u[5]=(I16)env_scale[a[4]];
    }
    p[28]=(I16)cutoff[k]; p[29]=(I16)cutoff[97*index];
    p[30]=(I16)cutoff[97*index+96]; p[31]=(I16)damping[k];
    p[32]=(I16)lfo_rate[r[5]]; p[33]=(I16)attack_time[r[9]];
    for (int j=0;j<3;j++) {
        int i=j?r[9-j]:clamp(r[6]+c->modulation,0,127);
        p[34+j*2]=(I16)(j?depth[i]:vibrato_up[i]); p[35+j*2]=(I16)(j?depth[i]:vibrato_down[i]);
    }
    p[40]=r[31]&3; p[41]=0;
}

/* Keep insertion order for ties in voice stealing. Controller updates
   instead visit live note indices in ascending order. */
static void drop(MFM *m,int at) {
    int idx=m->order[at];
    m->note[idx].n=0;
    m->indices[64-m->notes]=idx;
    --m->notes;
    memmove(m->order+at,m->order+at+1,(m->notes-at)*sizeof(int));
}
static void allocate(MFM *m,Queue *q,Note *n) {
    int used=0;
    while (m->free_count && used<n->n) n->slot[used++]=m->available[--m->free_count];
    while (used<n->n) {
        int at=0;
        for (int j=1;j<m->notes;j++)
            if (m->note[m->order[j]].priority<m->note[m->order[at]].priority) at=j;
        Note *old=m->note+m->order[at];
        for (int j=0;j<old->n;j++) {
            int s=old->slot[j];
            q->cuts|=UINT64_C(1)<<s;
            if (used<n->n) n->slot[used++]=s;
            else m->available[m->free_count++]=s;
        }
        drop(m,at);
    }
    int idx=m->indices[63-m->notes];
    m->note[idx]=*n;
    m->order[m->notes++]=idx;
}
static int attack(MFM *m,Queue *q,int ch,int key,int velocity) {
    Channel *c=m->ch+ch;
    int patch=c->patch;
    if (patch==128) { patch+=key; if (key>=94) key+=21; }
    if (patch<0 || patch>255) return fail(m,"unsupported patch");
    if (patch>=228 && patch<=235 && (!m->custom || !(m->custom->regions&(1u<<(patch-228))))) return 1;
    int d=drum(patch),group=d<0?0:le16(drums+64+2*d)&15;
    if (group) for (int j=m->notes-1;j>=0;j--) {
        Note *other=m->note+m->order[j];
        if (other->group!=group) continue;
        other->group|=8;
        for (int z=0;z<other->n;z++) if (!request(m,q,4,other->slot[z])) return 0;
    }
    Note n={ch,key,velocity,patch,group,8191,0,{0},{0}};
    const Byte *pr=patches+patch*6;
    int mapped=patch>=128 && patch<=221?pr[0]:key;
    if (mapped<pr[0]) return 1;
    for (int j=0;j<2;j++) {
        int region=le16(pr+2+2*j)&4095;
        if (region==4095) break;
        for (;;region++) {
            if (region>=640) return fail(m,"region limit");
            int high=region_at(m,region)[0];
            if (mapped<=(high&127)) { n.region[n.n++]=region; break; }
            if (high&128) break;
        }
    }
    if (!n.n) return 1;
    allocate(m,q,&n);
    for (int j=0;j<n.n;j++) {
        I16 *p=request(m,q,3,n.slot[j]);
        if (!p) return 0;
        params(m,p,c,patch,mapped,velocity,region_at(m,n.region[j]));
#ifdef MFM_MONITOR
        /* Keep attack metadata with its delayed command. The note list
           can already refer to a replacement owner when this slot sounds. */
        MFMVoice *v=&q->list[q->n-1].monitor;
        *v=idle_voice;
        v->ch=(Byte)ch;
        v->key=m->input_key;
        v->bank=(Byte)c->bank;
        v->program=(Byte)c->program;
        v->velocity=(Byte)velocity;
        v->volume=(Byte)c->volume;
        v->pan=(Byte)position(patch,c->pan);
        v->bend=(I16)c->bend;
        v->patch=(uint16_t)patch;
        v->region=(uint16_t)n.region[j];
        v->wave=region_at(m,n.region[j])[1];
        v->flags=(Byte)(1|(c->patch==128?4:0)|(patch>=228 && patch<=235?8:0));
#endif
    }
    return 1;
}

static int control(MFM *m,Queue *q,int ch,int type,int key) {
    Channel *c=m->ch+ch;
    if (type==NOTE && c->patch==128 && key>=94) key+=21;
    if (type==LEVEL) c->level=(c->volume*127>>7)*m->master>>7;
    for (int i=0;i<64;i++) {
        Note *n=m->note+i;
        if (!n->n || n->ch!=ch) continue;
        if (type==NOTE && (n->key!=key || (n->group&8) ||
            (n->patch>=128 && n->patch<=174 && n->patch!=164 && n->patch!=165))) continue;
        for (int j=0;j<n->n;j++) {
            const Byte *r=region_at(m,n->region[j]);
            I16 *p=request(m,q,type==NOTE?2:type==BEND?6:type==MODULATION?7:5,n->slot[j]);
            if (!p) return 0;
#ifdef MFM_MONITOR
            MFMVoice *vctrl=&q->list[q->n-1].monitor;
            vctrl->pan=(Byte)position(n->patch,c->pan);
            vctrl->volume=(Byte)c->volume;
            vctrl->bend=(I16)c->bend;
#endif
            if (type==NOTE) {
                p[2]=(I16)env_rate[r[27]];
                p[3]=(I16)env_rate[r[20]]; p[4]=(I16)env_scale[r[23]];
                p[5]=(I16)env_rate[r[12]]; p[6]=(I16)env_scale[r[15]];
            } else if (type==MODULATION) {
                int index=clamp(r[6]+c->modulation,0,127);
                p[2]=(I16)vibrato_up[index]; p[3]=(I16)vibrato_down[index];
            } else if (type==BEND) {
                int delta=step(m,r,n->key,c->bend,1,NULL);
                p[2]=(I16)delta; p[3]=(I16)(delta>>16);
            } else {
                int pan=position(n->patch,c->pan);
                p[2]=(I16)note_gain(c,r,n->velocity);
                p[3]=(I16)side(128-pan); p[4]=(I16)side(pan);
            }
        }
    }
    return 1;
}
static int dispatch(MFM *m,Queue *q,Event e) {
    Channel *c=m->ch+e.ch;
    int x=e.x;
    switch (e.type) {
    case ROOM: set_room(m->reverb,x); return 1;
    case WAVE: {
        /* Both measured audio providers expose only four playback channels.
           A preceding load can still have advanced the shared filter. */
        if (e.ch>=4) return 1;
        Wave *w=&m->waves[x];
        int used=0,oldest=0,empty=-1,same=-1;
        for (int i=0;i<4;i++) {
            Playing *v=&m->play[i];
            if (!v->wave || v->cursor>=v->wave->count) { empty=i; continue; }
            if (v->wave==w && v->ch==e.ch) {
                if (w->bandwidth) return 1;
                same=i;
            }
            /* audio_r scans channels and record IDs backwards, replacing
               the candidate on equal cursor distance. */
            Playing *old=&m->play[oldest];
            if (!used || v->cursor>old->cursor ||
                (v->cursor==old->cursor && (v->ch<old->ch ||
                 (v->ch==old->ch && v->wave<old->wave)))) oldest=i;
            used+=v->wave->bandwidth?v->wave->bandwidth:16000;
        }
        if (w->bandwidth && used+w->bandwidth>32000) return 1;
        /* audio_r charges every trigger, even a restart in the same
           channel/record slot. A natural end releases one charge. */
        if (!w->bandwidth) {
            if (m->wave_count>=2) {
                /* A stopped record keeps flag 1 with cursor zero. If
                   all cursors are zero it can win the tie even though
                   stopping it again releases no actual playing slot. */
                Playing *v=&m->play[oldest];
                if (used && (v->cursor || v->ch*256+(v->wave-m->waves)==m->first_wave)) {
                    v->wave=NULL;
                    empty=oldest;
                }
                m->wave_count--;
            }
            if (same>=0) empty=same;
            if (e.ch*256+x<m->first_wave) m->first_wave=e.ch*256+x;
        }
        if (empty<0) return 1;
        if (!w->bandwidth) m->wave_count++;
        Playing start={w,0,e.ch,e.y};
        m->play[empty]=start;
        return 1;
    }
    case WPAN: c->wpan=x; return 1;
    case WLEVEL: c->wave=x*127>>7; return 1;
    case GLOBAL:
        m->master=x;
        for (int j=0;j<16;j++) if (!control(m,q,j,LEVEL,0)) return 0;
        return 1;
    case PROGRAM:
        c->bank=x; c->program=e.y;
        c->patch=!(x&1)?128:x==121?e.y:x==125 && e.y<=5?222+e.y:x==17 && e.y<=7?228+e.y:255;
        return 1;
    case NOTE:
#ifdef MFM_MONITOR
        m->input_key=(Byte)e.x;
#endif
        if (!(c->bank&1)) {
            if (x<=6) x+=100;
            else if (x==7) return 1;
            else if (c->bank==20) { if (x<35 || x>66) return 1; x+=12; }
            else if (c->program==25 && x>=35 && x<=36) x+=44;
            else if (c->program==25 && x>=38 && x<=50) x+=43;
            else if ((c->program==25 && (!e.y || x<=81)) || (x>=35 && x<=81)) x-=35;
            else return 1;
              /* A ucs percussion alias addresses the drum patch after
                 conversion from MIDI key, on both attack and release. */
              if (m->custom && x>=0 && x<94 && m->custom->alias[128+x])
                  x=m->custom->alias[128+x]-128;
        }
        if (e.y) return attack(m,q,e.ch,x,e.y);
        break;
    case SPAN: c->span=x; return 1;
    case BEND: c->bend=(x-8192)*c->span>>14; break;
    case LEVEL: c->volume=x; break;
    case PAN: c->pan=x; break;
    case MODULATION: c->modulation=x; break;
    }
    return control(m,q,e.ch,e.type,x);
}
