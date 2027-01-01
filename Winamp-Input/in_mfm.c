#include "winamp2.h"
#include "mfm.h"
#include "level.h"
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { CHUNK=576, FRAME_BYTES=4, TITLE_CAP=256 };
typedef struct {
    unsigned char *data;
    DWORD size;
    MFM *core;
    uint32_t total;
} Source;

static In_Module mod;
static Source song;
static HANDLE worker, wake;
static volatile LONG stopping, paused, seek_ms, sent_ms, length_ms=-1;
static SRWLOCK info_lock=SRWLOCK_INIT;
static wchar_t current[TITLE_CAP];
static HANDLE diagnostic;

/* The isolated test host can opt into counters on its inherited stderr pipe.
   No paths, samples, disk log, or process-wide configuration changes. */
static void report(const char *event, unsigned value) {
    if (diagnostic) {
        char line[80];
        int n=sprintf_s(line,sizeof line,"in_mfm %s %u\n",event,value);
        DWORD wrote;
        if (n>0) WriteFile(diagnostic,line,(DWORD)n,&wrote,NULL);
    }
}
/* Optional trim for hosts with boost EQ after the input plugin. Resolve
   beside this DLL, independently of the host's process working directory. */
static double headroom(void) {
    HMODULE module=NULL;
    wchar_t file[MAX_PATH];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)(const void *)&mod,&module)) return 1.0;
    DWORD n=GetModuleFileNameW(module,file,MAX_PATH);
    if (n<5 || n>=MAX_PATH || _wcsicmp(file+n-4,L".dll")) return 1.0;
    memcpy(file+n-4,L".ini",5*sizeof(wchar_t));
    UINT db=GetPrivateProfileIntW(L"Playback",L"HeadroomDB",0,file);
    report("headroom",db<=18?db:0);
    return db<=18?pow(10.0,-(double)db/20.):1.0;
}
static void init(void) {
    wchar_t flag[2];
    HANDLE h=GetStdHandle(STD_ERROR_HANDLE);
    if (GetEnvironmentVariableW(L"IN_MFM_TEST_PIPE",flag,2)==1 &&
        flag[0]==L'1' && GetFileType(h)==FILE_TYPE_PIPE) diagnostic=h;
    report("init",INPUT_VERSION);
    output_trim=headroom();
}

static int millis(uint32_t frames) {
    return (int)(((uint64_t)frames*1000+MFM_RATE/2)/MFM_RATE);
}
static void release(Source *s) {
    mfm_close(s->core);
    free(s->data);
    memset(s,0,sizeof *s);
}
static int extension(const wchar_t *path) {
    const wchar_t *dot=path?wcsrchr(path,L'.'):NULL;
    return dot && (!_wcsicmp(dot,L".mfm") || !_wcsicmp(dot,L".mfmp"));
}
/* Probe only the first four bytes for IsOurFile. Play and metadata always
   parse the same complete byte snapshot, including nested chunk lengths. */
static int load(const wchar_t *path, Source *s) {
    if (!extension(path)) return 0;
    HANDLE h=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                         NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER size={0};
    unsigned char header[4];
    DWORD got;
    int ok=GetFileType(h)==FILE_TYPE_DISK && GetFileSizeEx(h,&size) &&
           size.QuadPart>=14 && size.QuadPart<=1048576 &&
           ReadFile(h,header,4,&got,NULL) && got==4 && !memcmp(header,"mfmp",4);
    if (ok && s) {
        s->size=size.LowPart;
        s->data=malloc(s->size);
        ok=s->data && ReadFile(h,s->data+4,s->size-4,&got,NULL) && got==s->size-4;
        if (ok) memcpy(s->data,header,4);
    }
    CloseHandle(h);
    if (!s) return ok;
    if (ok) s->core=mfm_open(s->data,s->size,NULL);
    if (!s->core) { release(s); return 0; }
    s->total=mfm_total_frames(s->core);
    return 1;
}
static int probe(const wchar_t *path) { return load(path,NULL); }
static void title_of(const wchar_t *path,wchar_t *title) {
    const wchar_t *name=path;
    for (;*path;++path) if (*path==L'\\' || *path==L'/') name=path+1;
    const wchar_t *dot=wcsrchr(name,L'.');
    size_t n=dot && dot!=name?(size_t)(dot-name):wcslen(name);
    if (n>=TITLE_CAP) n=TITLE_CAP-1;
    wmemcpy(title,name,n);
    title[n]=0;
}
static void file_info(const wchar_t *path,wchar_t *title,int *length) {
    if (!path || !*path) {
        AcquireSRWLockShared(&info_lock);
        if (title) wcscpy_s(title,TITLE_CAP,current);
        if (length) *length=length_ms;
        ReleaseSRWLockShared(&info_lock);
        return;
    }
    Source s={0};
    int ok=load(path,&s);
    if (length) *length=ok?millis(s.total):-1;
    if (title) {
        *title=0;
        if (ok) title_of(path,title);
    }
    release(&s);
}
static void about(HWND parent) {
    MessageBoxW(parent,L"in_mfm 1.1.1 / C-Player\nMFMP (.mfm, .mfmp)\n44.1 kHz, 16-bit stereo\nProcedural instruments",
                L"MFM Input 1.1.1",MB_OK|MB_ICONINFORMATION);
}
static int info_box(const wchar_t *path,HWND parent) {
    wchar_t title[TITLE_CAP], text[384];
    int ms;
    file_info(path,title,&ms);
    if (ms<0) return 1;
    swprintf_s(text,384,L"%ls\nMFMP  |  %d:%02d.%03d\n44.1 kHz, 16-bit stereo",
               title,ms/60000,ms/1000%60,ms%1000);
    MessageBoxW(parent,text,L"MFM Input",MB_OK|MB_ICONINFORMATION);
    return 0;
}

/* Only the decode thread changes the core and this cursor. Retain the
   unconsumed part of each 128-frame block across Winamp's 576-frame writes. */
typedef struct {
    uint32_t pos, end;
    short block[2*MFM_FRAMES];
} Cursor;
static Level level;

/* The meter reads ahead on the worker, never during metadata queries.
   The output cursor still counts only samples actually consumed. */
static int read_block(Cursor *c) {
    unsigned left=(song.total-c->end)/MFM_FRAMES;
    while (level.ready<AHEAD && level.ready<left) {
        if (stopping || seek_ms>=0) return 0;
        unsigned slot=(level.head+level.ready)%AHEAD;
        if (mfm_render(song.core,c->block,level.mix[slot])!=MFM_FRAMES) return -1;
        measure_block(&level,slot);
    }
    if (!level.ready) return -1;
    emit_block(&level,c->block);
    return 1;
}

static int advance(Cursor *c,uint32_t target,short *dest) {
    while (c->pos<target) {
        if (stopping || seek_ms>=0) return 0;
        if (c->pos==c->end) {
            int ok=read_block(c);
            if (ok!=1) return ok;
            c->end+=MFM_FRAMES;
        }
        uint32_t n=min(c->end,target)-c->pos;
        if (dest) {
            memcpy(dest,c->block+2*(c->pos%MFM_FRAMES),n*FRAME_BYTES);
            dest+=n*2;
        }
        c->pos+=n;
    }
    return 1;
}

static unsigned __stdcall decode(void *unused) {
    (void)unused;
    Cursor c={0};
    memset(&level,0,sizeof level);
    Out_Module *out=mod.outMod;
    short pcm[CHUNK*2*2];
    unsigned writes=0, audible=0;
    int failed=0;
    while (!stopping) {
        LONG ms=InterlockedExchange(&seek_ms,-1);
        if (ms>=0) {
            uint32_t target=ms>=length_ms?song.total:(uint32_t)((uint64_t)ms*MFM_RATE/1000);
            out->Flush(ms);
            report("flush",(unsigned)ms);
            InterlockedExchange(&sent_ms,ms);
            if (target<c.pos) {
                mfm_close(song.core);
                song.core=mfm_open(song.data,song.size,NULL);
                if (!song.core) { failed=1; break; }
                c.pos=c.end=0;
                memset(&level,0,sizeof level);
            }
            if (advance(&c,target,NULL)<0) { failed=1; break; }
            continue;
        }
        if (paused) { WaitForSingleObject(wake,50); continue; }
        if (c.pos==song.total) {
            out->CanWrite();
            if (!out->IsPlaying()) {
                if (seek_ms>=0 || paused) continue;
                break;
            }
            WaitForSingleObject(wake,5);
            continue;
        }
        int dsp=mod.dsp_isactive && mod.dsp_dosamples && mod.dsp_isactive();
        int count=(int)min(CHUNK,song.total-c.pos);
        if (out->CanWrite()<count*FRAME_BYTES*(dsp?2:1)) {
            WaitForSingleObject(wake,5);
            continue;
        }
        int stamp=millis(c.pos);
        int result=advance(&c,c.pos+count,pcm);
        if (result<0) { failed=1; break; }
        if (!result || stopping || seek_ms>=0) continue;
        if (count<CHUNK) memset(pcm+2*count,0,(CHUNK-count)*FRAME_BYTES);
        if (mod.SAAddPCMData) mod.SAAddPCMData(pcm,2,16,stamp);
        if (mod.VSAAddPCMData) mod.VSAAddPCMData(pcm,2,16,stamp);
        if (dsp) count=mod.dsp_dosamples(pcm,count,16,2,MFM_RATE);
        if (count<0 || count>CHUNK*2) { failed=1; break; }
        if (count) {
            if (diagnostic && !audible)
                for (int i=0;i<count*2;++i) if (pcm[i]) { audible=1; break; }
            if (out->Write((char *)pcm,count*FRAME_BYTES)) { failed=1; break; }
            writes++;
        }
        InterlockedExchange(&sent_ms,millis(c.pos));
    }
    report("writes",writes);
    report("nonzero",audible);
    report(stopping?"cancel":failed?"error":"eof",c.pos);
    if (!stopping && mod.hMainWindow) PostMessageW(mod.hMainWindow,WA_EOF,0,0);
    return 0;
}

static int length(void) { return length_ms; }
static int position(void) {
    if (!worker) return 0;
    LONG request=seek_ms;
    if (request>=0) return request;
    Out_Module *out=mod.outMod;
    int pos=sent_ms;
    if (out->GetOutputTime && out->GetWrittenTime)
        pos+=out->GetOutputTime()-out->GetWrittenTime();
    return max(0,min(pos,length_ms));
}
static void seek(int ms) {
    if (!worker) return;
    InterlockedExchange(&seek_ms,max(0,min(ms,length_ms)));
    SetEvent(wake);
}
static void pause_play(void) {
    if (worker) {
        InterlockedExchange(&paused,1);
        mod.outMod->Pause(1);
        report("pause",1);
    }
}
static void resume(void) {
    if (worker) {
        mod.outMod->Pause(0);
        InterlockedExchange(&paused,0);
        report("pause",0);
        SetEvent(wake);
    }
}
static int is_paused(void) { return paused; }
static void volume(int v) {
    if (mod.outMod && mod.outMod->SetVolume) mod.outMod->SetVolume(v);
}
static void pan(int v) {
    if (mod.outMod && mod.outMod->SetPan) mod.outMod->SetPan(v);
}
static void eq(int on,char *data,int gain) { (void)on; (void)data; (void)gain; }

static void close_output(void) {
    mod.outMod->Close();
    if (mod.SAVSADeInit) mod.SAVSADeInit();
    AcquireSRWLockExclusive(&info_lock);
    current[0]=0;
    length_ms=-1;
    ReleaseSRWLockExclusive(&info_lock);
    CloseHandle(wake);
    wake=NULL;
    release(&song);
}
static void stop(void) {
    if (!worker) return;
    InterlockedExchange(&stopping,1);
    SetEvent(wake);
    WaitForSingleObject(worker,INFINITE);
    CloseHandle(worker);
    worker=NULL;
    paused=0;
    close_output();
    report("stop",1);
}
static int play(const wchar_t *path) {
    Out_Module *out=mod.outMod;
    if (!out || !out->Open || !out->Close || !out->Write || !out->CanWrite ||
        !out->IsPlaying || !out->Flush || !out->Pause) return 1;
    stop();
    if (!load(path,&song)) return -1;
    wake=CreateEventW(NULL,FALSE,FALSE,NULL);
    int latency=wake?out->Open(MFM_RATE,2,16,-1,-1):-1;
    if (latency<0) {
        if (wake) CloseHandle(wake);
        release(&song);
        return 1;
    }
    stopping=paused=sent_ms=0;
    seek_ms=-1;
    AcquireSRWLockExclusive(&info_lock);
    title_of(path,current);
    length_ms=millis(song.total);
    ReleaseSRWLockExclusive(&info_lock);
    if (mod.SetInfo) mod.SetInfo(MulDiv((int)song.size,8,length_ms),44,2,1);
    if (mod.SAVSAInit) mod.SAVSAInit(latency,MFM_RATE);
    if (mod.VSASetInfo) mod.VSASetInfo(MFM_RATE,2);
    volume(-666); /* Winamp output initialization sentinel */
    report("play",song.total);
    worker=(HANDLE)_beginthreadex(NULL,0,decode,NULL,0,NULL);
    if (!worker) { close_output(); return 1; }
    return 0;
}

static In_Module mod={
    .version=INPUT_VERSION, .description="MFMP Input v1.1.1 (procedural)",
    .FileExtensions="mfm;mfmp\0MFMP audio (*.mfm;*.mfmp)\0",
    .is_seekable=1, .UsesOutputPlug=1,
    .Config=about, .About=about, .Init=init, .Quit=stop,
    .GetFileInfo=file_info, .InfoBox=info_box, .IsOurFile=probe, .Play=play,
    .Pause=pause_play, .UnPause=resume, .IsPaused=is_paused, .Stop=stop,
    .GetLength=length, .GetOutputTime=position, .SetOutputTime=seek,
    .SetVolume=volume, .SetPan=pan, .EQSet=eq
};
__declspec(dllexport) In_Module *__cdecl winampGetInModule2(void) { return &mod; }
