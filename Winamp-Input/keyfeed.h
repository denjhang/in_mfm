/* The worker can decode ahead of the device. Tag each meter bin
   with its absolute output time, independently of the worker's cursor. */
#include "monitor.h"
enum { KB_MS=20, KB_MAX=68, KB_WT=64, KB_BINS=2048 };
typedef struct {
    unsigned serial, index;
    MFMFrame data;
} FrameBin;

static HMODULE kb_module;
static wchar_t kb_ini[MAX_PATH];
static volatile LONG keyboard_enabled, display_ms;
static SRWLOCK kb_lock=SRWLOCK_INIT;
static FrameBin *kb_bins;
static unsigned kb_serial, kb_sources, kb_rows;
static int kb_playing, kb_total;
static double kb_gain;
static BOOL kb_no_ui, kb_standby, kb_loading;
static ULONGLONG kb_hide_after, kb_started;
static volatile LONG kb_request, kb_applied;
static MFMMask kb_mask;

/* Only the worker reads this request to modify its own synth. The UI
   never touches the decode cursor, level buffers or host output. */
static BOOL same_mask_k(MFMMask a,MFMMask b) {
    return a.wt==b.wt && a.pcm==b.pcm && a.channels==b.channels && a.rows==b.rows;
}
static void request_k(MFMMask mask) {
    if (same_mask_k(mask,kb_mask)) return;
    kb_mask=mask;
    InterlockedIncrement(&kb_request);
    if (kb_playing && wake) SetEvent(wake);
}
static void keyboard_opening(BOOL loading) {
    AcquireSRWLockExclusive(&kb_lock);
    kb_loading=loading;
    ReleaseSRWLockExclusive(&kb_lock);
}

static BOOL keyboard_set(BOOL enabled) {
    AcquireSRWLockExclusive(&kb_lock);
    InterlockedExchange(&keyboard_enabled,enabled);
    if (!enabled) {
        kb_standby=FALSE;
        request_k((MFMMask){0});
    }
    ReleaseSRWLockExclusive(&kb_lock);
    return kb_ini[0] && WritePrivateProfileStringW(L"Playback",L"Keyboard",
                                                 enabled?L"1":L"0",kb_ini);
}

static void keyboard_init(HMODULE module,const wchar_t *ini) {
    kb_module=module;
    wcscpy_s(kb_ini,MAX_PATH,ini);
    kb_no_ui=GetEnvironmentVariableW(L"IN_MFM_NO_UI",NULL,0)!=0;
    InterlockedExchange(&keyboard_enabled,
        GetPrivateProfileIntW(L"Playback",L"Keyboard",1,ini)!=0);
}

static void keyboard_begin(int duration) {
    unsigned rows=mfm_monitor_rows(song.core);
    unsigned sources=(rows&0xffffu ? MFM_SOURCE_WT : 0) | (rows>>16 ? MFM_SOURCE_CLIP : 0);
    AcquireSRWLockExclusive(&kb_lock);
    if (!kb_bins && !kb_no_ui) kb_bins=calloc(KB_BINS,sizeof(*kb_bins));
    kb_gain=0;
    ++kb_serial;
    kb_sources=sources?sources:MFM_SOURCE_WT;
    kb_rows=rows;
    kb_playing=TRUE;
    kb_standby=kb_loading=FALSE;
    kb_started=GetTickCount64();
    kb_mask=(MFMMask){0};
    kb_applied=kb_request=0;
    kb_total=duration;
    InterlockedExchange(&display_ms,0);
    ReleaseSRWLockExclusive(&kb_lock);
}

/* Merge the peaks of the 128-frame blocks starting in this 20 ms bin.
   When stealing a slot, retain the most recent audible descriptor. */
static void keyboard_capture(const MFM *core,uint32_t frame) {
    if (!kb_bins) return;
    unsigned index=frame/(MFM_RATE/50);
    FrameBin *b=&kb_bins[index%KB_BINS];
    MFMFrame part;
    mfm_snapshot(core,&part);
    AcquireSRWLockExclusive(&kb_lock);
    if (b->serial!=kb_serial || b->index!=index || !frame ||
        frame/(MFM_RATE/50)!=(frame-MFM_FRAMES)/(MFM_RATE/50)) {
        b->serial=kb_serial;
        b->index=index;
        b->data=part;
    } else {
        b->data.wt_started=part.wt_started;
        memcpy(b->data.channel,part.channel,sizeof part.channel);
        for (int i=0;i<KB_MAX;i++) {
            MFMVoice *v=b->data.voice+i, *next=part.voice+i;
            uint16_t l=v->level_l, r=v->level_r;
            if (!next->level_l && !next->level_r && (l || r || !(next->flags&1))) continue;
            *v=*next;
            if (l>v->level_l) v->level_l=l;
            if (r>v->level_r) v->level_r=r;
        }
    }
    ReleaseSRWLockExclusive(&kb_lock);
}

static int keyboard_time(Out_Module *out) {
    int ms=sent_ms;
    if (out->GetOutputTime && out->GetWrittenTime)
        ms+=out->GetOutputTime()-out->GetWrittenTime();
    return max(0,min(ms,length_ms));
}

/* Called by the feed thread. Never enter the host output module from GDI. */
static void keyboard_clock(Out_Module *out,ULONGLONG *next) {
    ULONGLONG now=GetTickCount64();
    if (now<*next || paused || seek_ms>=0) return;
    *next=now+10;
    InterlockedExchange(&display_ms,keyboard_time(out));
}

static void keyboard_stop(void) {
    AcquireSRWLockExclusive(&kb_lock);
    kb_playing=FALSE;
    kb_hide_after=GetTickCount64()+600;
    ReleaseSRWLockExclusive(&kb_lock);
}
