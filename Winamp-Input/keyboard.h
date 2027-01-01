/* Adapted from the MA2357 Win32 keyboard window. The sound engine,
   display clock, meters and details are specific to MFMP. */
#include "keyfeed.h"
#include "instruments.h"
#include <stdarg.h>
#ifdef MDPLAYER_SKIN
#include <keyboard_skin.h>
#endif

/* The physical view pages 16 slots. The logical view reserves at most
   four extra lines below the keys, one per scheduled ADPCM source. */
enum { KW = 416, KROWS = 16, KCLIPS = 4, KLOG = KROWS+KCLIPS, KTOP = 16,
       KH = KTOP+KLOG*8+24+8,
       CAPTION_H = 32, BUTTON_W = 44, STOP_GRACE_MS = 600 };
#define KB_STYLE (WS_POPUP|WS_THICKFRAME|WS_VSCROLL|WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX)
static HANDLE kb_thread, kb_exit, kb_wake;
static volatile LONG kb_recall;
typedef struct {
    int pick, count;
    unsigned left, right;
    unsigned char keys[96];
    int low, high;
} ChannelView;
static PVOID volatile kb_window;
static const WCHAR kb_class[] = L"MFM-Keyboard";

static struct {
    unsigned pixels[KH][KW];
    int height, all, top, count, rows, pin, user_size, dirty, locate;
    int ids[KB_MAX], ms, total, paused, ready;
    unsigned serial, sources, assigned;
    double gain;
    int used_only, picking;
    unsigned colors[KROWS];
    MFMFrame data;
    ChannelView channel[KLOG];
    MFMMask mask;
    int physical, pressed, hover, pending;
    int selected, follow, dragging, grab, thumb;
} panel;

#ifdef MDPLAYER_SKIN
static void blit_k(int x, int y, const unsigned *src, int stride, int w, int h) {
    for (int j = 0; j < h; ++j)
        memcpy(&panel.pixels[y+j][x],src+stride*j,(size_t)w*sizeof(unsigned));
}
#else
/* Independent 3x5 glyphs for builds without external art. One octal digit
   per scanline. Fixed pitch stays legible at any Windows DPI or locale. */
static const unsigned short glyph_k[64]={
    /* space ! " # $ % & ' */ 000000,022202,055000,057575,037263,051245,025253,022000,
    /* ( ) * + , - . / */     012221,042224,005250,002720,000024,000700,000002,011244,
    /* 0 .. 7 */              075557,026227,071747,071317,055711,074717,074757,071122,
    /* 8 .. ? */              075757,075717,002020,002024,012421,007070,042124,071202,
    /* @ .. G */              075574,025755,065656,034443,065556,074647,074644,034553,
    /* H .. O */              055755,072227,011152,055655,044447,057555,057775,025552,
    /* P .. W */              065644,025573,065655,034217,072222,055557,055552,055575,
    /* X .. _ */              055255,055222,071247,032223,044211,062226,025000,000007
};
#endif

enum { BLUE, RED, NOTE };

#ifdef MDPLAYER_SKIN
/* Both 8px sheets use the same slanted A. Keep the original palettes
   and one-pixel drop shadow, with an upright, symmetric capital. */
static const unsigned char upright_a[] = {0x08,0x14,0x22,0x41,0x7f,0x41,0x41,0};
#endif

/* The title bar and its hit targets stay the same size when the keyboard
   is stretched, maximized or reduced to only a few rows. */
enum { CAP_MIN = 1, CAP_MAX, CAP_CLOSE };
static int caption_button(HWND hwnd, int x, int y) {
    RECT r;
    GetClientRect(hwnd,&r);
    if (y < 0 || y >= CAPTION_H || x < r.right-3*BUTTON_W || x >= r.right) return 0;
    return CAP_CLOSE-(r.right-1-x)/BUTTON_W;
}
static void paint_caption(HWND hwnd, HDC dc, int width) {
    enum { TW = 208, TH = CAPTION_H/2, BW = BUTTON_W/2 };
    unsigned title[TH][TW] = {0};
#ifdef MDPLAYER_SKIN
    static const char name[] = "MFM Keyboard";
#else
    static const char name[] = "MFM KEYBOARD";
#endif
    for (int y = 0; y < TH; y++) {
#ifdef MDPLAYER_SKIN
        memcpy(title[y]+2,kb_icon+y*16,16*sizeof(unsigned));
#endif
        for (int x = 0; x < TW; x++) {
            if (y == TH-1) title[y][x] = 0x3b2dee;
            else if (x >= TW-3*BW) {
                int b = CAP_CLOSE-(TW-1-x)/BW;
                if (b == panel.hover)
                    title[y][x] = panel.pressed == b ? 0x402581 : b == CAP_CLOSE ? 0x991b32 : 0x15156f;
                if ((TW-x)%BW == 0 && y >= 3 && y < 13) title[y][x] = 0x3b2dee;
            }
        }
    }
    BOOL zoomed = IsZoomed(hwnd);
    for (int y = 0; y < 8; y++) {
        for (int j = 0; name[j]; j++) {
#ifdef MDPLAYER_SKIN
            int k = name[j]-32;
            for (int i = 0; i < 8; ++i) {
                if (name[j] == 'A' ? !(upright_a[y] & (1u<<i)) :
                    title_font[(k/16*8+y)*128+k%16*8+i] == title_font[0]) continue;
                title[y+4][22+8*j+i] = 0xe0ffff;
                title[y+5][23+8*j+i] = 0x3b2dee;
            }
#else
            for (int i = 0; i < 8; ++i)
                if (y>=1 && y<=5 && i<6 &&
                    (glyph_k[name[j]-32] & (1u<<(14-(y-1)*3-i/2))))
                    title[y+4][22+8*j+i] = 0xe0ffff;
#endif
        }
        int x = TW-3*BW+7;
        for (int i = 0; i < 8; i++) {
            if (y == 6) title[y+4][x+i] = 0xe0ffff;
            if (zoomed) {
                if (i <= 5 && y >= 2 && (i == 0 || i == 5 || y == 2 || y == 7))
                    title[y+4][x+BW+i] = 0xe0ffff;
                if ((y == 0 && i >= 2) || (i == 7 && y < 6)) title[y+4][x+BW+i] = 0xe0ffff;
            } else if (!i || i == 7 || y < 2 || y == 7) title[y+4][x+BW+i] = 0xe0ffff;
            if (i == y || i == 7-y || i == y+1 || i == 6-y)
                title[y+4][x+2*BW+i] = panel.hover == CAP_CLOSE ? 0xffffff : 0xff6677;
        }
    }
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = TW;
    bi.bmiHeader.biHeight = -TH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    int left = 2*(TW-3*BW-1), right = 3*BUTTON_W;
    StretchDIBits(dc,0,0,left,CAPTION_H,0,0,left/2,TH,title,&bi,DIB_RGB_COLORS,SRCCOPY);
    StretchDIBits(dc,left,0,width-left-right,CAPTION_H,20,0,1,TH,title,&bi,DIB_RGB_COLORS,SRCCOPY);
    StretchDIBits(dc,width-right,0,right,CAPTION_H,TW-3*BW,0,3*BW,TH,title,&bi,DIB_RGB_COLORS,SRCCOPY);
}

static void label_k(int x, int y, int style, const char *format, ...) {
    char buf[128];
    va_list args;
    va_start(args,format);
    vsprintf_s(buf,sizeof buf,format,args);
    va_end(args);
    int w = style == NOTE ? 8 : 4;
    for (const char *p = buf; *p && x+w <= KW; ++p, x+=w) {
        unsigned code = (unsigned char)*p;
        if (code < 32 || code > 95) continue;
#ifdef MDPLAYER_SKIN
        const unsigned *sheet = style == NOTE ? note_font : style == RED ? red : blue;
        int pos = ((int)code-32)*w;
        blit_k(x,y,sheet+(pos/128)*1024+pos%128,128,w,8);
        if (style == NOTE && code == 'A') {
            for (int j = 0; j < 8; j++)
                for (int i = 0; i < 8; i++)
                    panel.pixels[y+j][x+i] = (upright_a[j] & (1u<<i)) ? 0xffe0ff :
                        (i && j && (upright_a[j-1] & (1u<<(i-1)))) ? 0xf5293b : 0;
        }
#else
        unsigned bits=glyph_k[code-32];
        for (int j=0;j<5;j++)
            for (int i=0;i<w;i++)
                if (i*4/w<3 && (bits & (1u << (14-j*3-i*4/w))))
                    panel.pixels[y+j+2][x+i] = style ? 0xffaaaa : 0xc0daff;
#endif
    }
}

/* Same high-contrast swatches and ordering as the MA2357 keyboard.
   The selected colour belongs to the event channel, never a synth slot. */
static const unsigned palette_k[] = {
    0xf5293b,0x0078fa,0x00983a,0xd56200,0xb038ff,0x008fae,0xf30a98,0x6a8f00,
    0x534cff,0xb17800,0x009481,0xf53d1e,0x853cff,0x0088dc,0xdf00df,0x1f9800,
    0xd90056,0x006dcc,0x009668,0xdf5900,0x9a4ed5,0x008c99,0xd83188,0x808a00,
    0x3451d3,0xb57600,0x008c59,0xdf2210,0xb00ee7,0x2d81f2,0xef4061,0x489500
};
static void color_k(int ch,int choice) {
    wchar_t name[8], value[8];
    swprintf_s(name,ARRAYSIZE(name),L"CH%02d",ch+1);
    if (choice<0) {
        UINT saved=GetPrivateProfileIntW(L"ChannelColors",name,0,kb_ini);
        choice=saved && saved<=ARRAYSIZE(palette_k)?(int)saved-1:ch;
    } else {
        swprintf_s(value,ARRAYSIZE(value),L"%d",choice+1);
        WritePrivateProfileStringW(L"ChannelColors",name,choice==ch?NULL:value,kb_ini);
    }
    panel.colors[ch]=palette_k[choice];
}
static unsigned blend_k(unsigned bg,unsigned rgb,unsigned velocity) {
    /* MFMP encodes six velocity bits. The decoded maximum is 126. */
    unsigned a=96+min(velocity,126u)*160/126, result=0;
    for (int shift=0;shift<24;shift+=8) {
        unsigned base=(bg>>shift)&255, ink=(rgb>>shift)&255;
        result|=((base*(256-a)+ink*a+128)>>8)<<shift;
    }
    return result;
}
static void swatch_k(int x,int y,int w,unsigned rgb) {
    for (int j=1;j<=6;j++)
        for (int i=0;i<w;i++) panel.pixels[y+j][x+i]=rgb;
}

/* C0..B7 with the two edge octaves reused for outliers. Reduce coincident
   layers to one velocity before blending onto a freshly drawn keyboard. */
static int displayed_k(int key) {
    return key<12?key:key>=108?84+key%12:key-12;
}
static void piano_k(int y,const ChannelView *g,int note,unsigned rgb,unsigned velocity) {
    static const int dx[] = {0,2,4,6,8,12,14,16,18,20,22,24};
    static const int shape[] = {0,1,2,1,3,0,1,2,1,2,1,3};
    int low=g?g->low:note>=0 && note<12, high=g?g->high:note>=108;
    if (low || high) label_k(28,y,RED,low && high?"*":low?"<":">");
    for (int pass=0;pass<2;pass++) {
        for (int k=0;k<96;k++) {
            unsigned strength=g?g->keys[k]:(note>=0 && displayed_k(note)==k?velocity:0);
            if (pass && !strength) continue;
            int x=32+28*(k/12)+dx[k%12], kind=shape[k%12];
#ifdef MDPLAYER_SKIN
            if (!pass) blit_k(x,y,keys+4*kind,32,kind==1?3:4,8);
            else for (int j=0;j<8;j++)
                for (int i=0;i<(kind==1?3:4);i++) {
                    unsigned ink=keys[j*32+16+4*kind+i];
                    if (ink!=0xf5293b && ink!=0xf55a75) continue;
                    unsigned color=ink==0xf5293b?rgb:rgb+(((0xffffff-rgb)&0xfcfcfc)>>2);
                    unsigned *pixel=&panel.pixels[y+j][x+i];
                    *pixel=blend_k(*pixel,color,strength);
                }
#else
            for (int j=0;j<8;j++)
                for (int i=0;i<3;i++) {
                    int white=kind!=1 && (j>=4 || (i>=(kind!=0) && i<3-(kind!=3)));
                    if (white || (kind==1 && j<4)) {
                        unsigned *pixel=&panel.pixels[y+j][x+i];
                        *pixel=pass?blend_k(*pixel,rgb,strength):white?0xdfdfdf:0;
                    }
                }
#endif
        }
    }
}
static void level_k(int y, unsigned peak, BOOL mono) {
    int bars = 0;
    for (unsigned t = 1; t <= peak && bars < 20; t = (t*17+9)/10) ++bars;
    for (int i = 0; i < 20; ++i) {
        int tile = i >= bars ? 1 : i >= 18 ? 2 : 0;
#ifdef MDPLAYER_SKIN
        blit_k(256+i*2,y,meter+2*(tile+(mono ? 0 : 4)),32,2,mono ? 8 : 4);
#else
        for (int j = 0; j < (mono ? 7 : 3); ++j)
            panel.pixels[y+j][256+i*2] = tile == 1 ? 0x151537 : tile == 2 ? 0xff4040 : 0xd5ecff;
#endif
    }
}

/* DrawBuff.drawFaderSlitP / drawFaderP, with the track extended to the
   visible row count. The scrollbar follows the same pixel scaling as rows. */
static void scrollbar_k(void) {
    int h = 8*panel.rows, range = panel.count-panel.rows;
    panel.thumb = KTOP + (range > 0 ? MulDiv(panel.top,h-13,range) : 0);
#ifdef MDPLAYER_SKIN
    if (range <= 0) return;
    for (int j = 0; j < h; j+=8) {
        int tile = !j ? 16 : j == h-8 ? 24 : 16+8*32;
        blit_k(404,KTOP+j,fader+tile,32,8,8);
    }
    blit_k(404,panel.thumb,fader+(panel.dragging ? 8 : 0),32,8,13);
#else
    if (range <= 0) return;
    for (int j = KTOP; j < KTOP+h; ++j)
        for (int i = 404; i < 412; ++i)
            panel.pixels[j][i] = j >= panel.thumb && j < panel.thumb+13 ? 0xa0a0a0 : 0x303030;
#endif
}

static BOOL sounding(const MFMVoice *v) { return v->level_l || v->level_r; }
static int slot_number(int id) { return id<KB_WT ? id+1 : id-KB_WT+1; }
static const char *kind_of(int id) { return id<KB_WT ? "WT " : "PCM"; }
static const char *state_of(const MFMVoice *v) {
    if (!(v->flags&1)) return "IDLE";
    if (v->flags&2) return "REL";
    return sounding(v)?"LIVE":"HOLD";
}

/* IDs 0..15 are always keyboards. IDs 16..19 are ADPCM bindings, even
   if a WT note and a sample share the same event channel. No UI history
   is needed to recover the layout after a seek or reopening the window. */
static void group_k(int i) {
    const MFMVoice *v=&panel.data.voice[i];
    BOOL clip=i>=KB_WT;
    if (!(v->flags&1) || v->ch>=(clip?KCLIPS:KROWS)) return;
    ChannelView *g=&panel.channel[(clip?KROWS:0)+v->ch];
    if (g->pick<0) g->pick=i;
    if (!sounding(v)) return;
    const MFMVoice *old=&panel.data.voice[g->pick];
    /* A fluctuating peak must not keep swapping overlapping clips.
       Prefer the most recently triggered one, with a stable slot tie. */
    if (!g->count || (clip ? v->cursor<old->cursor :
            (old->flags&2)>(v->flags&2) || ((old->flags&2)==(v->flags&2) &&
             v->level_l+v->level_r>old->level_l+old->level_r))) g->pick=i;
    g->left=max(g->left,v->level_l);
    g->right=max(g->right,v->level_r);
    if (!clip && v->key<128) {
        int key=displayed_k(v->key);
        if (v->velocity>g->keys[key]) g->keys[key]=v->velocity;
        if (v->key<12) g->low=1;
        if (v->key>=108) g->high=1;
    }
    ++g->count;
}

static unsigned logical_rows_k(BOOL used_only) {
    unsigned rows=panel.assigned;
    if (!rows) return 0xffffu;
    if (!used_only && (rows&0xffffu)) rows|=0xffffu;
    return rows;
}

static BOOL live_k(int id) {
    return panel.physical ? sounding(&panel.data.voice[id]) : panel.channel[id].count>0;
}
static BOOL masked_k(int id) {
    if (!panel.physical) return (panel.mask.rows>>id)&1;
    return id<KB_WT ? (int)((panel.mask.wt>>id)&1) : (panel.mask.pcm>>(id-KB_WT))&1;
}

static void detail_k(int y) {
    int row=panel.selected;
    int id=panel.physical?row:panel.channel[row].pick;
    if (!panel.physical && row>=KROWS) {
        int ch=row-KROWS;
        label_k(0,y,RED,"ADPCM %02d",ch+1);
        label_k(52,y,BLUE,"FROM CH%02d  ID %d",ch+1,ch);
        label_k(132,y,BLUE,"ACTIVE %02d",panel.channel[row].count);
        label_k(0,y+8,RED,"CLIP   ENCODING        SOURCE      MODE     CURSOR      FRAMES      TRIGGER   SLOT  PAN  VOL");
        if (id<0) label_k(0,y+16,BLUE,"---    ADPCM -- BIT    ----- HZ    ----     ---------   ---------   ---       --    ---  ---");
        else {
            const MFMVoice *v=&panel.data.voice[id];
            label_k(0,y+16,BLUE,"%03u    ADPCM %d BIT     %05u HZ    %s   %09u   %09u   %03u       %02d    %03u  %03u",
                    v->wave,(v->flags&32)?2:4,v->rate,(v->flags&16)?"STEREO":"MONO  ",
                    v->cursor,v->length,v->velocity,slot_number(id),v->pan,v->volume);
        }
        return;
    }
    if (id<0) {
        const MFMVoice *ch=&panel.data.channel[row];
        label_k(0,y,RED,"CH %02d   IDLE",row+1);
        if (!panel.ready || !(panel.data.wt_started&(1u<<row)))
            label_k(64,y,BLUE,"NO ACTIVE SOURCE");
        else {
            label_k(64,y,BLUE,"%s",instrument_k(ch));
            label_k(0,y+8,RED,"BANK   PROGRAM   PATCH   PAN   VOL   BEND /64");
            label_k(0,y+16,BLUE,"%03u    %03u       %03u     %03u   %03u   %+05d",
                    ch->bank,ch->program,ch->patch,ch->pan,ch->volume,ch->bend);
        }
        return;
    }
    const MFMVoice *v=panel.data.voice+id;
    label_k(0,y,RED,"%s%02d   %s",kind_of(id),slot_number(id),state_of(v));
    if (!(v->flags&1)) {
        label_k(64,y,BLUE,"NO VOICE AT THIS POSITION");
        return;
    }
    label_k(64,y,BLUE,"CH %02u    PAN %03u    VOL %03u    PEAK L %05u  R %05u",v->ch+1,v->pan,v->volume,v->level_l,v->level_r);
    label_k(296,y,BLUE,"%s",id<KB_WT?instrument_k(v):"ADPCM");
    if (!panel.physical) label_k(296,y+16,BLUE,"WT %02d",panel.channel[row].count);
    if (id<KB_WT) {
        label_k(0,y+8,RED,"BANK   PROGRAM   PATCH   REGION   WAVE   KEY   VEL   BEND /64   SOURCE");
        label_k(0,y+16,BLUE,"%03u    %03u       %03u     %03u      %03u    %03u   %03u   %+05d      %s",
                v->bank,v->program,v->patch,v->region,v->wave,v->key,v->velocity,v->bend,
                (v->flags&8)?"CUSTOM":(v->flags&4)?"DRUM":"WAVETABLE");
    } else {
        label_k(0,y+8,RED,"CLIP   ENCODING        SOURCE      MODE     CURSOR      FRAMES      TRIGGER");
        label_k(0,y+16,BLUE,"%03u    ADPCM %d BIT     %05u HZ    %s   %09u   %09u   %03u",
                v->wave,(v->flags&32)?2:4,v->rate,(v->flags&16)?"STEREO":"MONO  ",
                v->cursor,v->length,v->velocity);
    }
}

static void voice_k(int row,int id) {
    static const char *const notes[]={"C ","C#","D ","D#","E ","F ","F#","G ","G#","A ","A#","B "};
    int y=KTOP+row*8;
    ChannelView *g=panel.physical?NULL:&panel.channel[id];
    int source=g?g->pick:id;
    BOOL piano=g?id<KROWS:id<KB_WT;
    const MFMVoice *v=source>=0 ? &panel.data.voice[source] :
                       piano ? &panel.data.channel[id] : NULL;
    BOOL live=live_k(id);
    BOOL show=v && (live || (v->flags&1));
#ifdef MDPLAYER_SKIN
    /* The keyboard sheet has exactly 16 key beds. ADPCM rows never
       access it, including when their trigger is currently idle. */
    if (piano) blit_k(0,y,plane+320*(row+1)*8,320,320,8);
#endif
    int number=g ? (piano?id:id-KROWS)+1 : slot_number(id);
    unsigned ch=g?(unsigned)(number-1):v->ch;
    unsigned color=ch<KROWS?panel.colors[ch]:palette_k[0];
    int muted=masked_k(id);
    if (g) {
        label_k(0,y,muted?RED:BLUE,muted?"M%s%02d":"%s%02d",piano?"CH":muted?"PC":"PCM",number);
        swatch_k(20,y,4,color);
    } else {
        label_k(0,y,muted?RED:BLUE,muted?"M%s%02d":"%s %02d",kind_of(id),number);
    }
    label_k(24,y,id==panel.selected?RED:BLUE,id==panel.selected?"-":"+");
    if (piano) {
        int key=live && v->key<128?v->key:-1;
        piano_k(y,g,key,color,v->velocity);
        if (key>=12) label_k(296,y,NOTE,"%s%d",notes[key%12],key/12-1);
        else if (key>=0) label_k(296,y,RED,"%s-1",notes[key]);
        else label_k(296,y,BLUE,"      ");
    } else {
        unsigned done=0;
        if (show) {
            label_k(32,y,BLUE,"ADPCM %dB %s %05u HZ",(v->flags&32)?2:4,(v->flags&16)?"ST":"MO",v->rate);
            label_k(116,y,RED,"CLIP %03u",v->wave);
            if (v->length) {
                done=(unsigned)(((uint64_t)v->cursor*40)/v->length);
                label_k(296,y,BLUE,"%3u%%",(unsigned)(((uint64_t)v->cursor*100)/v->length));
            }
        } else if (g) {
            label_k(32,y,BLUE,"ADPCM -- -- ----- HZ");
            label_k(116,y,RED,"CLIP ---");
            label_k(296,y,BLUE," --%%");
        } else label_k(32,y,BLUE,"ADPCM");
        unsigned progress=show?blend_k(0x21216e,color,v->velocity):0;
        if (show || g)
            for (int n=0;n<40;++n)
                for (int j=2;j<6;j++) panel.pixels[y+j][160+n*2]=n<(int)done?progress:0x21216e;
    }
    level_k(y,g?g->left:v->level_l,FALSE);
    level_k(y+4,g?g->right:v->level_r,FALSE);
    if (g) {
        if (!piano) label_k(324,y,BLUE,"FROM CH%02d  ID %d",number,number-1);
        else if (show || (panel.data.wt_started&(1u<<id)))
            label_k(324,y,BLUE,"%s",instrument_k(v));
        else label_k(324,y,BLUE,"---");
        if (live || !piano) label_k(392,y,BLUE,"%02d",g->count);
    } else if (show) {
        label_k(324,y,BLUE,"%02u",v->ch+1);
        if (id<KB_WT) label_k(336,y,BLUE,"%03u %03u",v->bank,v->program);
        else label_k(336,y,BLUE,"--- ---");
        label_k(368,y,v->flags&2 ? RED : BLUE,"%03u %03u",v->velocity,v->pan);
    } else label_k(324,y,BLUE,"-- --- --- --- ---");
}

static void compose_k(void) {
    int wt=0,pcm=0,channels=0,first=-1;
    panel.count=0;
    ZeroMemory(panel.channel,sizeof panel.channel);
    for (int ch=0;ch<KLOG;ch++) panel.channel[ch].pick=-1;
    for (int i=0;i<KB_MAX;i++) {
        const MFMVoice *v=panel.data.voice+i;
        group_k(i);
        if (sounding(v)) {
            if (i<KB_WT) ++wt; else ++pcm;
        }
    }
    for (int ch=0;ch<KROWS;ch++)
        if (panel.channel[ch].count || (ch<KCLIPS && panel.channel[ch+KROWS].count)) ++channels;
    if (panel.physical) {
        panel.rows=panel.sources==MFM_SOURCE_CLIP ? KCLIPS : KROWS;
        for (int i=0;i<KB_MAX;i++) {
            if (!(panel.sources & (i<KB_WT ? MFM_SOURCE_WT : MFM_SOURCE_CLIP))) continue;
            BOOL live=live_k(i);
            if (first<0 && live) first=panel.count;
            if (panel.all || live) panel.ids[panel.count++]=i;
        }
        if (panel.locate && panel.all && first>=0) {
            panel.top=first;
            panel.locate=0;
        }
    } else {
        unsigned rows=logical_rows_k(panel.used_only);
        for (int id=0;id<KLOG;id++)
            if (rows&(1u<<id)) panel.ids[panel.count++]=id;
        panel.rows=panel.count;
        panel.top=0;
    }
    panel.top=max(0,min(panel.top,panel.count-panel.rows));
    if (panel.follow) {
        /* Follow a visible source. The plus sign fixes a channel or slot. */
        int choice=-1;
        for (int j=panel.top;j<min(panel.count,panel.top+panel.rows);j++) {
            int id=panel.ids[j];
            if (live_k(id) && (choice<0 || id==panel.selected))
                choice=id;
        }
        if (choice>=0) panel.selected=choice;
        else if (panel.selected<0 && panel.count) panel.selected=panel.ids[panel.top];
        /* In a fixed view the detail pane also stays on its chosen row. */
        if (!panel.physical) panel.follow=0;
    }
    int extra=panel.selected<0 ? 0 : 24;
    panel.height=KTOP+panel.rows*8+8+extra;
    ZeroMemory(panel.pixels,sizeof panel.pixels);
    label_k(0,0,RED,panel.physical?"[SLOT]":"[CHANNEL]");
    label_k(48,0,BLUE,"WT%02d/64",wt);
    label_k(88,0,BLUE,"PCM%02d/04",pcm);
    label_k(136,0,BLUE,"CH%02d/%02d",channels,panel.sources==MFM_SOURCE_CLIP?KCLIPS:KROWS);
    if (panel.pending || !panel.ready || !panel.gain) label_k(176,0,RED,"WAIT");
    else if (panel.mask.rows || panel.mask.channels) label_k(176,0,RED,"CH MASK");
    else if (panel.mask.wt || panel.mask.pcm) label_k(176,0,RED,"SLOT MASK");
    else label_k(176,0,BLUE,"GAIN %+.1fDB",20*log10(panel.gain));
    int t=panel.ms,end=panel.total;
    label_k(244,0,panel.paused?RED:BLUE,"%s %02d:%02d.%02d/%02d:%02d",panel.paused?"PAUSE":"PLAY ",
            t/60000,t/1000%60,t/10%100,end/60000,end/1000%60);
    label_k(332,0,RED,panel.physical?(panel.all?"[ALL]":"[LIVE]"):(panel.used_only?"[USED]":"[ALL]"));
    label_k(360,0,panel.pin?RED:BLUE,"[PIN]");
#ifdef MDPLAYER_SKIN
    blit_k(0,8,plane,320,320,8);
#else
    label_k(0,8,BLUE,"CH");
    label_k(256,8,BLUE,"VOL");
    label_k(296,8,BLUE,"NOTE");
#endif
    label_k(324,8,RED,panel.physical?"CH BNK PGM VEL PAN":
            (panel.assigned&0xf0000u)?"INST / SOURCE    N":"INSTRUMENT       N");
    if (panel.sources==MFM_SOURCE_CLIP) {
        label_k(32,8,BLUE,"FORMAT      SOURCE   CLIP       PROGRESS");
        label_k(296,8,BLUE,"DONE");
    }
    if (!panel.physical) {
        if (panel.picking) {
            ZeroMemory(panel.pixels[8],8*sizeof panel.pixels[0]);
            label_k(0,8,RED,"CH %02d",panel.picking);
            for (int i=0;i<(int)ARRAYSIZE(palette_k);i++)
                swatch_k(32+8*i,8,7,palette_k[i]);
            label_k(296,8,BLUE,"[DEFAULT]  [CANCEL]");
        } else label_k(172,8,BLUE,"CLICK COLOR TO EDIT");
    }
    for (int j=0;j<panel.rows && panel.top+j<panel.count;++j)
        voice_k(j,panel.ids[panel.top+j]);
    if (!panel.count) label_k(0,KTOP,RED,panel.ready?"NO ACTIVE VOICES":"WAITING FOR AUDIO");
    int y=panel.height-8;
    if (extra) detail_k(y-extra);
    label_k(0,y,BLUE,"44100 HZ   STEREO    LEFT MUTE   CH INVERT");
    label_k(188,y,RED,panel.selected<0?"[+ DETAIL]":"[- DETAIL]");
    if (extra) label_k(232,y,BLUE,panel.follow?"AUTO":"FIX");
    label_k(260,y,BLUE,"RIGHT RESET");
    label_k(344,y,BLUE,"ROWS %02d-%02d/%02d",panel.count?panel.top+1:0,min(panel.count,panel.top+panel.rows),panel.count);
    scrollbar_k();
}

static void present_k(HWND hwnd, int old_height) {
    BOOL showing = !IsWindowVisible(hwnd);
    if (showing || (!IsZoomed(hwnd) && !panel.user_size && old_height != panel.height)) {
        RECT old;
        GetWindowRect(hwnd,&old);
        MONITORINFO mi = {0};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi);
        int scale = mi.rcWork.right-mi.rcWork.left >= 2*KW+48 ? 2 : 1;
        int w = panel.user_size ? old.right-old.left : KW*scale;
        int h = panel.user_size ? max(panel.height+CAPTION_H,old.bottom-old.top) : panel.height*scale+CAPTION_H;
        SetWindowPos(hwnd,NULL,max(mi.rcWork.left,min(old.left,mi.rcWork.right-w)),
                     max(mi.rcWork.top,min(old.top,mi.rcWork.bottom-h)),w,h,
                     SWP_NOZORDER|SWP_NOACTIVATE|(showing ? SWP_SHOWWINDOW : 0));
    }
    InvalidateRect(hwnd,NULL,FALSE);
}

static void standby_k(HWND hwnd) {
    if (!panel.serial && IsWindowVisible(hwnd)) return;
    int old_height = panel.height;
    panel.height = 32;
    panel.serial = 0;
    panel.picking = 0;
    panel.selected = -1;
    panel.count = panel.rows = panel.ready = 0;
    ZeroMemory(&panel.data,sizeof panel.data);
    ZeroMemory(panel.pixels,sizeof panel.pixels);
    label_k(4,4,RED,"STOP");
    label_k(4,18,BLUE,"OPEN AN MFM TRACK IN THE PLAYER");
    present_k(hwnd,old_height);
}
static void refresh_k(HWND hwnd) {
    MFMFrame data = {0};
    AcquireSRWLockShared(&kb_lock);
    BOOL enabled = keyboard_enabled;
    if (!kb_playing || !enabled || IsIconic(hwnd)) {
        BOOL standby = enabled && !kb_playing && kb_standby;
        BOOL hide = !enabled || (!kb_playing && !standby && !kb_loading && GetTickCount64() >= kb_hide_after);
        BOOL reshow = enabled && kb_playing && IsIconic(hwnd) && !IsWindowVisible(hwnd);
        ReleaseSRWLockShared(&kb_lock);
        if (hide && IsWindowVisible(hwnd)) ShowWindow(hwnd,SW_HIDE);
        if (reshow) ShowWindow(hwnd,SW_SHOWMINNOACTIVE);
        if (standby && !IsIconic(hwnd)) standby_k(hwnd);
        return;
    }
    unsigned serial=kb_serial, sources=kb_sources, assigned=kb_rows;
    int ms=display_ms, total=kb_total, pause=paused!=0;
    unsigned index=(unsigned)min(ms,max(0,total-1))/KB_MS;
    const FrameBin *b=kb_bins?kb_bins+index%KB_BINS:NULL;
    int valid=b && b->serial==serial && b->index==index;
    if (valid) data=b->data;
    if (!valid && serial!=panel.serial && kb_bins && GetTickCount64()-kb_started<STOP_GRACE_MS) {
        ReleaseSRWLockShared(&kb_lock);
        return;
    }
    int pending=kb_applied!=kb_request;
    if (pending!=panel.pending || !same_mask_k(panel.mask,kb_mask)) panel.dirty=1;
    if (panel.gain!=kb_gain) panel.dirty=1;
    panel.gain=kb_gain;
    panel.pending=pending;
    panel.mask=kb_mask;
    ReleaseSRWLockShared(&kb_lock);
    if (serial!=panel.serial) {
        panel.serial=serial;
        panel.picking=0;
        panel.sources=sources;
        panel.assigned=assigned;
        panel.top=0;
        panel.selected=-1;
        panel.follow=sources==MFM_SOURCE_CLIP;
        panel.locate=1;
        panel.dirty=1;
    }
    if (!panel.dirty && IsWindowVisible(hwnd) && panel.ready==valid &&
        panel.ms==ms && panel.total==total && panel.paused==pause &&
        !memcmp(&panel.data,&data,sizeof data)) return;
    panel.dirty=0;
    panel.ready=valid;
    panel.ms=ms;
    panel.total=total;
    panel.paused=pause;
    panel.data=data;
    int old_height = panel.height;
    compose_k();
    SCROLLINFO si = {0};
    si.cbSize = sizeof si;
    si.fMask = SIF_RANGE|SIF_PAGE|SIF_POS|SIF_DISABLENOSCROLL;
    si.nMax = max(0,panel.count-1);
    si.nPage = valid ? (UINT)panel.rows : 0;
    si.nPos = panel.top;
    SetScrollInfo(hwnd,SB_VERT,&si,FALSE);
    present_k(hwnd,old_height);
}

static void scroll_k(HWND hwnd, int pos) {
    panel.locate = 0;
    panel.top = pos;
    panel.dirty = 1;
    refresh_k(hwnd);
}

/* Viewing another layout is silent. The next edit replaces a mask
   belonging to the other layout so no invisible restriction survives. */
static void mask_k(HWND hwnd,int id) {
    AcquireSRWLockExclusive(&kb_lock);
    if (kb_playing && panel.serial==kb_serial && keyboard_enabled) {
        MFMMask mask=kb_mask;
        if (id==-2) mask=(MFMMask){0};
        else if (!panel.physical) {
            mask.wt=mask.pcm=mask.channels=0;
            mask.rows ^= id==-1 ? logical_rows_k(FALSE) : 1u<<id;
        } else {
            mask.rows=mask.channels=0;
            if (id==-1) {
                if (panel.sources&MFM_SOURCE_WT) mask.wt=~mask.wt;
                if (panel.sources&MFM_SOURCE_CLIP) mask.pcm^=15;
            } else if (id<KB_WT) mask.wt^=(uint64_t)1<<id;
            else mask.pcm^=1u<<(id-KB_WT);
        }
        request_k(mask);
    }
    ReleaseSRWLockExclusive(&kb_lock);
    panel.dirty=1;
    refresh_k(hwnd);
}

static void toggle_view_k(HWND hwnd) {
    panel.physical=!panel.physical;
    WritePrivateProfileStringW(L"Playback",L"View",panel.physical?L"1":L"0",kb_ini);
    panel.follow=panel.selected>=0 || panel.sources==MFM_SOURCE_CLIP;
    panel.selected=-1;
    panel.top=0;
    panel.locate=panel.dirty=1;
    refresh_k(hwnd);
}
static LRESULT CALLBACK keyboard_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_NCCALCSIZE: case WM_NCPAINT:
        return 0;
    case WM_NCACTIVATE:
        return TRUE;
    case WM_SYSKEYDOWN:
        if (wp == VK_F4 && (lp & (1L << 29))) {
            SendMessageW(hwnd,WM_CLOSE,0,0);
            return 0;
        }
        break;
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTCAPTION) {
            ShowWindow(hwnd,IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        POINT p = {(short)LOWORD(lp),(short)HIWORD(lp)};
        ScreenToClient(hwnd,&p);
        RECT r;
        GetClientRect(hwnd,&r);
        if (!r.right || r.bottom <= CAPTION_H) return HTCLIENT;
        if (caption_button(hwnd,p.x,p.y)) return HTCLIENT;
        BOOL left = p.x < 4, right = p.x >= r.right-4;
        if (!IsZoomed(hwnd)) {
            if (p.y < 3) return left ? HTTOPLEFT : HTTOP;
            if (p.y >= r.bottom-4) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            if (left || right) return left ? HTLEFT : HTRIGHT;
        }
        return p.y < CAPTION_H ? HTCAPTION : HTCLIENT;
    }
    case WM_TIMER:
        refresh_k(hwnd);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = KW;
        mm->ptMinTrackSize.y = CAPTION_H+max(32,panel.height);
        MONITORINFO mi = {0};
        mi.cbSize = sizeof mi;
        if (GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi)) {
            mm->ptMaxPosition.x = mi.rcWork.left-mi.rcMonitor.left;
            mm->ptMaxPosition.y = mi.rcWork.top-mi.rcMonitor.top;
            mm->ptMaxSize.x = mi.rcWork.right-mi.rcWork.left;
            mm->ptMaxSize.y = mi.rcWork.bottom-mi.rcWork.top;
        }
        return 0;
    }
    case WM_SIZING:
        panel.user_size = 1;
        return TRUE;
    case WM_SIZE:
        panel.dirty = 1;
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd,&ps);
        RECT r;
        GetClientRect(hwnd,&r);
        BITMAPINFO bmi = {0};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = KW;
        bmi.bmiHeader.biHeight = -panel.height;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        SetStretchBltMode(dc,COLORONCOLOR);
        if (r.right >= KW) paint_caption(hwnd,dc,r.right);
        if (panel.height && r.bottom > CAPTION_H)
            StretchDIBits(dc,0,CAPTION_H,r.right,r.bottom-CAPTION_H,0,0,KW,panel.height,
                      panel.pixels,&bmi,DIB_RGB_COLORS,SRCCOPY);
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_VSCROLL: {
        int pos = panel.top;
        switch (LOWORD(wp)) {
        case SB_LINEUP: --pos; break;
        case SB_LINEDOWN: ++pos; break;
        case SB_PAGEUP: pos -= panel.rows; break;
        case SB_PAGEDOWN: pos += panel.rows; break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = panel.count; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = HIWORD(wp); break;
        default: return 0;
        }
        scroll_k(hwnd,pos);
        return 0;
    }
    case WM_MOUSEWHEEL:
        scroll_k(hwnd,panel.top - 3*GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA);
        return 0;
    case WM_KEYDOWN:
        if (wp==VK_ESCAPE && panel.picking) {
            panel.picking=0;
            panel.dirty=1;
            refresh_k(hwnd);
            return 0;
        }
        switch (wp) {
        case VK_HOME: case VK_END: scroll_k(hwnd,wp == VK_HOME ? 0 : panel.count); return 0;
        case VK_DOWN: case VK_UP: scroll_k(hwnd,panel.top+(wp == VK_DOWN ? 1 : -1)); return 0;
        case VK_NEXT: case VK_PRIOR:
            scroll_k(hwnd,panel.top+(wp == VK_NEXT ? panel.rows : -panel.rows)); return 0;
        }
        break;
    case WM_MOUSELEAVE:
        panel.hover = 0;
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_MOUSEMOVE:
        if (panel.dragging) {
            RECT r;
            GetClientRect(hwnd,&r);
            if (r.bottom > CAPTION_H && panel.rows > 1) {
                int dy = ((short)HIWORD(lp)-CAPTION_H)*panel.height/(r.bottom-CAPTION_H)-KTOP-panel.grab;
                scroll_k(hwnd,MulDiv(dy,max(0,panel.count-panel.rows),panel.rows*8-13));
            }
            return 0;
        } else {
            int b = caption_button(hwnd,(short)LOWORD(lp),(short)HIWORD(lp));
            if (panel.hover != b) {
                panel.hover = b;
                TRACKMOUSEEVENT tme = {sizeof tme,TME_LEAVE,hwnd,0};
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd,NULL,FALSE);
            }
        }
        break;
    case WM_LBUTTONUP: case WM_CAPTURECHANGED: case WM_CANCELMODE:
        if (panel.pressed) {
            int b = panel.pressed;
            panel.pressed = panel.hover = 0;
            if (GetCapture() == hwnd) ReleaseCapture();
            InvalidateRect(hwnd,NULL,FALSE);
            if (msg == WM_LBUTTONUP && caption_button(hwnd,(short)LOWORD(lp),(short)HIWORD(lp)) == b) {
                if (b == CAP_CLOSE) SendMessageW(hwnd,WM_CLOSE,0,0);
                else ShowWindow(hwnd,b == CAP_MIN ? SW_MINIMIZE : IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                return 0;
            }
        }
        if (panel.dragging) {
            panel.dragging = 0;
            panel.dirty = 1;
            if (GetCapture() == hwnd) ReleaseCapture();
        }
        break;
    case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
        if (panel.picking) {
            panel.picking=0;
            panel.dirty=1;
            refresh_k(hwnd);
        } else mask_k(hwnd,-2);
        return 0;
    case WM_LBUTTONDBLCLK: case WM_LBUTTONDOWN: {
        RECT r;
        GetClientRect(hwnd,&r);
        if (!r.right || r.bottom <= CAPTION_H) break;
        int b = caption_button(hwnd,(short)LOWORD(lp),(short)HIWORD(lp));
        if (b) {
            panel.pressed = panel.hover = b;
            SetCapture(hwnd);
            InvalidateRect(hwnd,NULL,FALSE);
            return 0;
        }
        if (HIWORD(lp) < CAPTION_H || !panel.serial) break;
        int x = LOWORD(lp)*KW/r.right;
        int y = (HIWORD(lp)-CAPTION_H)*panel.height/(r.bottom-CAPTION_H);
        int end = KTOP+panel.rows*8;
        if (panel.picking) {
            int ch=panel.picking-1;
            panel.picking=0;
            if (y>=8 && y<KTOP) {
                if (x>=32 && x<288) color_k(ch,(x-32)/8);
                else if (x>=296 && x<332) color_k(ch,ch);
            }
            panel.dirty=1;
            refresh_k(hwnd);
            return 0;
        }
        if (y >= 8 && y < KTOP && x < 12) {
            mask_k(hwnd,-1);
            return 0;
        }
        if (y >= KTOP && y < end && x >= 400 && panel.count > panel.rows) {
            if (y < panel.thumb) panel.top -= panel.rows;
            else if (y >= panel.thumb+13) panel.top += panel.rows;
            else {
                panel.dragging = 1;
                panel.grab = y-panel.thumb;
                SetCapture(hwnd);
            }
        } else if (y >= KTOP && y < end && x < 400) {
            int i = panel.top+(y-KTOP)/8;
            if (i >= panel.count) break;
            if (!panel.physical && x>=20 && x<24) {
                panel.picking=panel.ids[i]%KROWS+1;
                panel.dirty=1;
                refresh_k(hwnd);
                return 0;
            }
            if (x<(panel.physical?22:24) || x>=30) {
                mask_k(hwnd,panel.ids[i]);
                return 0;
            }
            panel.selected=!panel.follow && panel.selected==panel.ids[i]?-1:panel.ids[i];
            panel.follow=0;
        } else if (y>=end && (y<panel.height-8 || (x>=188 && x<228))) {
            panel.follow=panel.selected<0;
            panel.selected=-1;
        } else if (y>=8 || x>=400) break;
        else if (x<44) {
            toggle_view_k(hwnd);
            return 0;
        }
        else if (x >= 358 && x < 382) {
            panel.pin = !panel.pin;
            SetWindowPos(hwnd,panel.pin ? HWND_TOPMOST : HWND_NOTOPMOST,0,0,0,0,
                         SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        } else if (x >= 330 && x < 358) {
            if (panel.physical) panel.all=!panel.all;
            else {
                panel.used_only=!panel.used_only;
                if (panel.selected>=0 && !(logical_rows_k(panel.used_only)&(1u<<panel.selected)))
                    panel.selected=-1;
            }
            panel.top = 0;
        } else if (panel.physical && x>=48 && x<124) {
            int start=x<88?0:KB_WT;
            if (!start && panel.all) {
                for (int i=0;i<KB_WT;i++)
                    if (sounding(panel.data.voice+i)) { start=i; break; }
            }
            for (int i=0;i<panel.count;++i)
                if (panel.ids[i]>=start) { panel.top=i; break; }
        }
        scroll_k(hwnd,panel.top);
        return 0;
    }
    case WM_CLOSE:
        keyboard_set(0);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd,1);
        InterlockedExchangePointer(&kb_window,NULL);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static unsigned __stdcall keyboard_main(void *param) {
    (void)param;
    WNDCLASSW cls = {0};
    cls.hInstance = kb_module;
    cls.lpszClassName = kb_class;
    cls.hCursor = LoadCursorW(NULL,IDC_ARROW);
    cls.lpfnWndProc = keyboard_proc;
    cls.style = CS_DBLCLKS;
#ifdef MDPLAYER_SKIN
    BYTE mask[32] = {0};
    cls.hIcon = CreateIcon(kb_module,16,16,1,32,mask,(const BYTE *)kb_icon);
#endif
    if (!RegisterClassW(&cls)) {
        if (cls.hIcon) DestroyIcon(cls.hIcon);
        return 1;
    }
    HANDLE events[] = {kb_exit,kb_wake};
    for (;;) {
        DWORD action = MsgWaitForMultipleObjects(2,events,FALSE,INFINITE,QS_ALLINPUT);
        if (action == WAIT_OBJECT_0+1) {
            BOOL recall = InterlockedExchange(&kb_recall,0) != 0;
            HWND hwnd = (HWND)InterlockedCompareExchangePointer(&kb_window,NULL,NULL);
            if (!keyboard_enabled) {
                if (hwnd) DestroyWindow(hwnd);
                continue;
            }
            if (!hwnd) {
                panel.user_size = panel.pin = panel.dragging = panel.hover = panel.pressed = 0;
                panel.all = 1;
                panel.used_only = panel.picking = 0;
                for (int i=0;i<KROWS;i++) color_k(i,-1);
                panel.physical = GetPrivateProfileIntW(L"Playback",L"View",0,kb_ini)==1;
                panel.height = KTOP+KROWS*8+8;
                panel.serial = 0;
                hwnd = CreateWindowExW(WS_EX_APPWINDOW,kb_class,L"MFM Keyboard",
                         KB_STYLE,80,100,1,1,NULL,NULL,kb_module,NULL);
                if (!hwnd) continue;
                InterlockedExchangePointer(&kb_window,hwnd);
                SetTimer(hwnd,1,KB_MS,NULL);
            }
            if (recall && IsIconic(hwnd)) ShowWindow(hwnd,SW_RESTORE);
            refresh_k(hwnd);
            if (recall && IsWindowVisible(hwnd)) {
                RECT rc;
                GetWindowRect(hwnd,&rc);
                rc.bottom = rc.top+CAPTION_H;
                if (!MonitorFromRect(&rc,MONITOR_DEFAULTTONULL)) {
                    RECT work;
                    if (SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0))
                        SetWindowPos(hwnd,NULL,work.left+32,work.top+32,0,0,SWP_NOSIZE|SWP_NOZORDER);
                }
                SetForegroundWindow(hwnd);
            }
        } else if (action == WAIT_OBJECT_0+2) {
            MSG m;
            while (PeekMessageW(&m,NULL,0,0,PM_REMOVE)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        } else break;
    }
    HWND hwnd = (HWND)InterlockedCompareExchangePointer(&kb_window,NULL,NULL);
    if (hwnd) DestroyWindow(hwnd);
    UnregisterClassW(kb_class,kb_module);
    if (cls.hIcon) DestroyIcon(cls.hIcon);
    return 0;
}

static void keyboard_start(BOOL recall) {
    if (!kb_module || kb_no_ui) return;
    AcquireSRWLockExclusive(&kb_lock);
    if (recall) {
        kb_standby = !kb_playing;
        InterlockedExchange(&kb_recall,1);
    }
    if ((kb_playing || recall) && keyboard_enabled) {
        if (!kb_thread) {
            kb_exit = CreateEventW(NULL,TRUE,FALSE,NULL);
            kb_wake = CreateEventW(NULL,FALSE,FALSE,NULL);
            if (kb_exit && kb_wake)
                kb_thread = (HANDLE)_beginthreadex(NULL,0,keyboard_main,NULL,0,NULL);
            if (!kb_thread) {
                if (kb_exit) CloseHandle(kb_exit);
                if (kb_wake) CloseHandle(kb_wake);
                kb_exit = kb_wake = NULL;
            }
        }
    }
    if (kb_thread) SetEvent(kb_wake);
    ReleaseSRWLockExclusive(&kb_lock);
}
static void keyboard_quit(void) {
    if (!kb_thread) { free(kb_bins); kb_bins=NULL; return; }
    HWND hwnd = (HWND)InterlockedCompareExchangePointer(&kb_window,NULL,NULL);
    if (hwnd) PostMessageW(hwnd,WM_CANCELMODE,0,0);
    SetEvent(kb_exit);
    WaitForSingleObject(kb_thread,INFINITE);
    CloseHandle(kb_thread);
    CloseHandle(kb_wake);
    CloseHandle(kb_exit);
    kb_thread = kb_exit = kb_wake = NULL;
    free(kb_bins); kb_bins=NULL;
}
