/* x86 Winamp host with deterministic backpressure and a synthetic tone. */
#include "winamp2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); ExitProcess(1); } } while (0)
enum { FRAMES=132224 };
static short original[FRAMES*2];
static volatile LONG quota, writes, flush_ms, drained, blocked;
static int opened, closed, muted, volume, pan, fail_open, compare, audible;
static int cursor;
static const wchar_t good[]=L"测试.mfm";
static const unsigned char tone[]={
    'm','f','m','p',0,0,0,42,1,0,0,1,0,8,'n','o','t','e',0,2,0,1,
    't','r','a','c',0,0,0,20,0,255,209,1,0,255,210,19,
    0,39,8,240,1,63,32,0,8,255,177,0
};
static void fixture(const wchar_t *path,const void *data,DWORD size) {
    HANDLE f=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    DWORD n;
    CHECK(f!=INVALID_HANDLE_VALUE && WriteFile(f,data,size,&n,NULL) && n==size);
    CloseHandle(f);
}
static int open_pcm(int rate,int channels,int bits,int buffer,int pre) {
    CHECK(rate==44100 && channels==2 && bits==16 && buffer==-1 && pre==-1);
    if (fail_open) return -1;
    ++opened;
    cursor=0;
    writes=drained=0;
    flush_ms=-1;
    return 40;
}
static void close_pcm(void) { ++closed; }
static int receive(char *bytes,int n) {
    CHECK(n>0 && n<=576*4 && !(n%4) && cursor+n/4<=FRAMES);
    if (compare) CHECK(!memcmp(original+2*cursor,bytes,n));
    else memcpy(original+2*cursor,bytes,n);
    for (int i=0;i<n;i++) if (bytes[i]) audible=1;
    cursor+=n/4;
    InterlockedDecrement(&quota);
    InterlockedIncrement(&writes);
    return 0;
}
static int capacity(void) { return quota>0?8192:0; }
static int busy(void) { InterlockedExchange(&drained,1); return blocked; }
static int pause_pcm(int p) { int old=muted; muted=p; return old; }
static void set_volume(int n) { volume=n; }
static void set_pan(int n) { pan=n; }
static void flush(int ms) {
    cursor=(int)((long long)ms*44100/1000);
    InterlockedExchange(&flush_ms,ms);
}
static int clock_pcm(void) { return 0; }
static Out_Module out={
    .Open=open_pcm,.Close=close_pcm,.Write=receive,.CanWrite=capacity,
    .IsPlaying=busy,.Pause=pause_pcm,.SetVolume=set_volume,.SetPan=set_pan,
    .Flush=flush,.GetOutputTime=clock_pcm,.GetWrittenTime=clock_pcm
};
static void wait_value(volatile LONG *value,int expected) {
    DWORD start=GetTickCount();
    while (*value!=expected) { CHECK(GetTickCount()-start<3000); Sleep(1); }
}
static int eof(HWND window) {
    MSG msg;
    return PeekMessageW(&msg,window,WA_EOF,WA_EOF,PM_REMOVE)!=0;
}
typedef In_Module *(__cdecl *Entry)(void);

int main(void) {
    SetEnvironmentVariableW(L"IN_MFM_NO_UI",L"1");
    HMODULE dll=LoadLibraryW(L".\\in_mfm.dll");
    CHECK(dll);
    union { FARPROC raw; Entry entry; } fn;
    fn.raw=GetProcAddress(dll,"winampGetInModule2");
    CHECK(fn.raw);
    In_Module *m=fn.entry();
    CHECK(m && m->version==INPUT_VERSION && m->is_seekable && m->UsesOutputPlug);
    CHECK(!strcmp(m->FileExtensions,"mfm;mfmp"));
    HWND win=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,NULL,NULL,NULL);
    CHECK(win);
    m->hMainWindow=win;
    m->outMod=&out;
    m->Init();
    wchar_t dir[64];
    swprintf_s(dir,64,L"test-%lu",GetCurrentProcessId());
    CHECK(CreateDirectoryW(dir,NULL) && SetCurrentDirectoryW(dir));
    fixture(good,tone,sizeof tone);
    CHECK(m->IsOurFile(good) && !m->IsOurFile(NULL));
    wchar_t title[256];
    int len;
    m->GetFileInfo(good,title,&len);
    CHECK(!wcscmp(title,L"测试") && len==2998);
    const wchar_t *bad[]={L"test.MID",L"test.mmf",L"test.mfm",L"short.mfm"};
    for (int i=0;i<4;++i) {
        unsigned char buf[sizeof tone];
        memcpy(buf,tone,sizeof buf);
        if (i==2) memcpy(buf,"MThd",4);
        fixture(bad[i],buf,sizeof buf-(i==3));
        if (i<3) CHECK(!m->IsOurFile(bad[i]));
        m->GetFileInfo(bad[i],title,&len);
        CHECK(len==-1 && !title[0] && m->Play(bad[i])!=0 && !opened);
        CHECK(DeleteFileW(bad[i]));
    }
    fail_open=1;
    CHECK(m->Play(good)!=0);
    fail_open=0;
    quota=1000;
    blocked=1;
    CHECK(m->Play(good)==0 && m->GetLength()==2998);
    m->GetFileInfo(NULL,title,&len);
    CHECK(len==2998 && !wcscmp(title,L"测试"));
    wait_value(&drained,1);
    CHECK(!eof(win) && writes==230 && cursor==FRAMES && audible);
    int peak=0;
    for (size_t i=0;i<sizeof original/sizeof original[0];i++) {
        int sample=abs((int)original[i]);
        if (sample>peak) peak=sample;
    }
    printf("Listening peak: %d / 32768\n",peak);
    CHECK(peak>8000 && peak<=26215);
    InterlockedExchange(&blocked,0);
    DWORD start=GetTickCount();
    while (!eof(win)) { CHECK(GetTickCount()-start<3000); Sleep(1); }
    m->Stop();
    m->Stop();
    CHECK(!eof(win) && opened==1 && closed==1);
    compare=1;
    quota=0;
    CHECK(m->Play(good)==0);
    m->SetVolume(83);
    m->SetPan(-31);
    CHECK(volume==83 && pan==-31);
    m->Pause();
    CHECK(muted && m->IsPaused());
    InterlockedExchange(&quota,1);
    m->SetOutputTime(67);
    wait_value(&flush_ms,67);
    Sleep(30);
    CHECK(!writes && m->GetOutputTime()==67);
    m->UnPause();
    wait_value(&writes,1);
    CHECK(!muted && !m->IsPaused());
    m->SetOutputTime(13);
    wait_value(&flush_ms,13);
    InterlockedExchange(&quota,1);
    wait_value(&writes,2);
    Sleep(10);
    CHECK(m->GetOutputTime()==26);
    m->SetOutputTime(-100);
    wait_value(&flush_ms,0);
    m->Pause();
    m->SetOutputTime(999999);
    wait_value(&flush_ms,2998);
    m->Stop();
    CHECK(!eof(win) && !m->IsPaused() && closed==2);
    fixture(L"probe.MFMP",tone,sizeof tone);
    CHECK(m->IsOurFile(L"probe.MFMP"));
    for (int i=0;i<20;++i) {
        CHECK(!m->Play(L"probe.MFMP"));
        m->SetOutputTime(2100);
        m->SetOutputTime(7);
        m->Stop();
    }
    CHECK(opened==closed && !eof(win));
    m->Quit();
    CHECK(DeleteFileW(good) && DeleteFileW(L"probe.MFMP"));
    CHECK(SetCurrentDirectoryW(L"..") && RemoveDirectoryW(dir));
    DestroyWindow(win);
    FreeLibrary(dll);
    puts("PASS: x86 ABI, Unicode, format rejection, output failure, 132224 frames, drain/EOF, pause, volume/pan, exact seeks, stop/reopen");
    return 0;
}
