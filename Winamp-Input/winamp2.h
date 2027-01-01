#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>

/* Winamp 2 ABI, x86 cdecl. The Unicode flag applies to paths and titles,
   not to the description and extension list in this version. */
enum { INPUT_VERSION = 0x0F000100, WA_EOF = WM_USER + 2 };

typedef struct {
    int version;
    char *description;
    INT_PTR id;
    HWND window;
    HINSTANCE instance;
    void (*Config)(HWND), (*About)(HWND), (*Init)(void), (*Quit)(void);
    int (*Open)(int,int,int,int,int);
    void (*Close)(void);
    int (*Write)(char *,int), (*CanWrite)(void), (*IsPlaying)(void), (*Pause)(int);
    void (*SetVolume)(int), (*SetPan)(int), (*Flush)(int);
    int (*GetOutputTime)(void), (*GetWrittenTime)(void);
} Out_Module;

typedef struct {
    int version;
    char *description;
    HWND hMainWindow;
    HINSTANCE hDllInstance;
    char *FileExtensions;
    int is_seekable, UsesOutputPlug;
    void (*Config)(HWND), (*About)(HWND), (*Init)(void), (*Quit)(void);
    void (*GetFileInfo)(const wchar_t *,wchar_t *,int *);
    int (*InfoBox)(const wchar_t *,HWND), (*IsOurFile)(const wchar_t *), (*Play)(const wchar_t *);
    void (*Pause)(void), (*UnPause)(void);
    int (*IsPaused)(void);
    void (*Stop)(void);
    int (*GetLength)(void), (*GetOutputTime)(void);
    void (*SetOutputTime)(int), (*SetVolume)(int), (*SetPan)(int);
    void (*SAVSAInit)(int,int), (*SAVSADeInit)(void), (*SAAddPCMData)(void *,int,int,int);
    int (*SAGetMode)(void), (*SAAdd)(void *,int,int);
    void (*VSAAddPCMData)(void *,int,int,int);
    int (*VSAGetMode)(int *,int *), (*VSAAdd)(void *,int);
    void (*VSASetInfo)(int,int);
    int (*dsp_isactive)(void), (*dsp_dosamples)(short *,int,int,int,int);
    void (*EQSet)(int,char *,int), (*SetInfo)(int,int,int,int);
    Out_Module *outMod;
} In_Module;

_Static_assert(offsetof(In_Module,Play)==56 && offsetof(In_Module,outMod)==148, "x86 input layout");
_Static_assert(offsetof(Out_Module,Open)==36 && sizeof(Out_Module)==80, "x86 output layout");
