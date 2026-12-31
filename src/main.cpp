// The d3d9.dll beside the game: passes everything on to the real one, and brings the mod in. COOP_TEST: also what only
// tests need, video capture among it.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "game.h"
#include "../core/shared/coop_os.h"
#include "../core/shared/coop_rules.h"
#include "../core/shared/coop_update.h"

static FILE* g_log;
static char g_logName[MAX_PATH];

void Log(const char* f, ...) {
    char b[1024];
    int n = strncmp(f, "[COOP]", 6) ? snprintf(b, sizeof b, "%8lu ", GetTickCount()) : 0;
    va_list a;
    va_start(a, f);
    vsnprintf(b + n, sizeof b - n, f, a);
    va_end(a);
    ReportLine(b);
    if (!g_log) return;
    fprintf(g_log, "%s\n", b);
    fflush(g_log);
}

// Only the game opens the log: the process that waits for a crash runs this DLL too, and reads it. The log of the game
// before stays as coop.prev.log, for a crash that nobody was asked about.
static void OpenLog() {
    char exe[MAX_PATH], prev[MAX_PATH];
    GetModuleFileNameA(0, exe, MAX_PATH);
    if (!strstr(exe, "CoD2SP_s") || !GetFullPathNameA("coop.log", MAX_PATH, g_logName, 0)) return;
    CoopLogSibling(prev, sizeof prev, g_logName, "prev");
    MoveFileExA(g_logName, prev, MOVEFILE_REPLACE_EXISTING);
    g_log = fopen(g_logName, "w");
}

// ---- patching
bool Poke(u32 a, const void* p, int n) {
    DWORD o;
    if (!VirtualProtect((void*)a, n, PAGE_EXECUTE_READWRITE, &o)) return false;
    memcpy((void*)a, p, n);
    VirtualProtect((void*)a, n, o, &o);
    FlushInstructionCache(GetCurrentProcess(), (void*)a, n);
    return true;
}

// replaces n (>=5) whole position-independent instruction bytes with a jump; returns a trampoline to the original
void* Hook(u32 a, void* to, int n, const char* expect) {
    if (memcmp((void*)a, expect, n)) {
        Log("hook %x: bytes differ, not patched", a);
        return 0;
    }
    u8* t = (u8*)VirtualAlloc(0, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    memcpy(t, (void*)a, n);
    t[n] = 0xE9;
    *(int*)(t + n + 1) = (int)(a + n) - (int)(t + n + 5);
    u8 j[16];
    memset(j, 0x90, sizeof j);
    j[0] = 0xE9;
    *(int*)(j + 1) = (int)to - (int)(a + 5);
    Poke(a, j, n);
    return t;
}

bool HookCall(u32 site, void* to) {
    if (*(u8*)site != 0xE8) {
        Log("call site %x: not a call", site);
        return false;
    }
    u8 j[5] = {0xE8};
    *(int*)(j + 1) = (int)to - (int)(site + 5);
    return Poke(site, j, 5);
}

void Imm(u32 a, u32 was, u32 to) {
    if (G(u32, a) != was) {
        Log("value at %x differs", a);
        return;
    }
    Poke(a, &to, 4);
}

#ifdef COOP_TEST
// ---- video: back buffer -> raw BGRA frames in a pipe-like file read by ffmpeg
static const int VFPS = 30;
static FILE* g_vid;
static IDirect3DSurface9 *g_sys, *g_rt;
static UINT g_vw, g_vh;
static DWORD g_vt0;
static u32 g_vn;

static void Capture(IDirect3DDevice9* d) {
    static bool off = !getenv("COOP_VIDEO");
    if (off) return;
    DWORD now = GetTickCount();
    if (!g_vt0) g_vt0 = now;
    u32 due = (u32)((unsigned long long)(now - g_vt0) * VFPS / 1000);
    if (g_vn > due) return;
    IDirect3DSurface9* bb = 0;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    D3DSURFACE_DESC s;
    bb->GetDesc(&s);
    if (!g_sys || s.Width != g_vw || s.Height != g_vh) {
        if (g_sys) g_sys->Release();
        if (g_rt) g_rt->Release();
        g_sys = g_rt = 0;
        d->CreateRenderTarget(s.Width, s.Height, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &g_rt, 0);
        d->CreateOffscreenPlainSurface(s.Width, s.Height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &g_sys, 0);
        if (!g_vid) {
            g_vw = s.Width;
            g_vh = s.Height;
            g_vid = fopen(getenv("COOP_VIDEO"), "wb");
            Log("video %ux%u fmt %d -> %p", s.Width, s.Height, s.Format, g_vid);
        }
    }
    D3DLOCKED_RECT r;
    if (g_vid && s.Width == g_vw && s.Height == g_vh && g_rt && g_sys &&
        SUCCEEDED(d->StretchRect(bb, 0, g_rt, 0, D3DTEXF_NONE)) && SUCCEEDED(d->GetRenderTargetData(g_rt, g_sys)) &&
        SUCCEEDED(g_sys->LockRect(&r, 0, D3DLOCK_READONLY))) {
        for (; g_vn <= due; g_vn++)
            for (UINT y = 0; y < s.Height; y++) fwrite((u8*)r.pBits + y * r.Pitch, 4, s.Width, g_vid);
        g_sys->UnlockRect();
    }
    bb->Release();
}
#endif

// ---- the window without a frame
bool g_windowed;
static HWND g_window;
static LONG g_style; // what it had before, or 0
static RECT g_rect;

void Borderless(bool on) {
    if (!g_window || !g_windowed || IsIconic(g_window)) return;
    if (on) {
        MONITORINFO m = {sizeof m};
        if (!GetMonitorInfoA(MonitorFromWindow(g_window, MONITOR_DEFAULTTONEAREST), &m)) return;
        if (!g_style) {
            g_style = GetWindowLongA(g_window, GWL_STYLE);
            GetWindowRect(g_window, &g_rect);
        }
        const RECT& r = m.rcMonitor;
        SetWindowLongA(g_window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g_window, HWND_NOTOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_FRAMECHANGED | SWP_NOACTIVATE);
        Log("window without a frame, %ldx%ld", r.right - r.left, r.bottom - r.top);
    } else if (g_style) {
        SetWindowLongA(g_window, GWL_STYLE, g_style);
        SetWindowPos(g_window, HWND_NOTOPMOST, g_rect.left, g_rect.top, g_rect.right - g_rect.left,
                     g_rect.bottom - g_rect.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);
        g_style = 0;
    }
}

// After each new device or mode.
static void Window(HWND h, const D3DPRESENT_PARAMETERS* p) {
    if (p->hDeviceWindow) h = p->hDeviceWindow;
    if (h != g_window) g_style = 0;
    g_window = h;
    g_windowed = p->Windowed;
    char on[8];
    CoopIniString("coop", "borderless", "0", on, sizeof on);
    if (atoi(on)) Borderless(true);
}

typedef HRESULT(WINAPI* ResetFn)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
typedef HRESULT(WINAPI* CreateDevFn)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                     IDirect3DDevice9**);
static ResetFn oReset;
static CreateDevFn oCreateDev;

#ifdef COOP_TEST
// Only for the video: the overlays of Steam and others sit on the same calls.
typedef HRESULT(WINAPI* PresentFn)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
static bool g_in;
static PresentFn oPresent;
static u32 g_presents;

static HRESULT WINAPI hPresent(IDirect3DDevice9* d, const RECT* a, const RECT* b, HWND h, const RGNDATA* r) {
    if (!g_presents++) Log("device present");
    Capture(d);
    g_in = true;
    HRESULT x = oPresent(d, a, b, h, r);
    g_in = false;
    return x;
}

typedef HRESULT(WINAPI* SwapFn)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
static SwapFn oSwap;

static HRESULT WINAPI hSwap(IDirect3DSwapChain9* c, const RECT* a, const RECT* b, HWND h, const RGNDATA* r, DWORD f) {
    static bool once;
    if (!once) {
        once = true;
        Log("swap chain present");
    }
    IDirect3DDevice9* d = 0;
    if (!g_in && SUCCEEDED(c->GetDevice(&d))) {
        Capture(d);
        d->Release();
    }
    return oSwap(c, a, b, h, r, f);
}
#endif

static HRESULT WINAPI hReset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) {
#ifdef COOP_TEST
    if (g_sys) g_sys->Release();
    if (g_rt) g_rt->Release();
    g_sys = g_rt = 0;
#endif
    HRESULT r = oReset(d, p);
    if (SUCCEEDED(r)) Window(g_window, p);
    return r;
}

static void VPatch(void** vt, int i, void* to, void** old) {
    if (vt[i] == to) return;
    *old = vt[i];
    Poke((u32)&vt[i], &to, 4);
}

static HRESULT WINAPI hCreateDev(IDirect3D9* s, UINT ad, D3DDEVTYPE t, HWND h, DWORD f, D3DPRESENT_PARAMETERS* p,
                                 IDirect3DDevice9** o) {
    HRESULT r = oCreateDev(s, ad, t, h, f, p, o);
    if (SUCCEEDED(r) && o && *o) {
        void** vt = *(void***)*o;
        VPatch(vt, 16, (void*)hReset, (void**)&oReset);
#ifdef COOP_TEST
        VPatch(vt, 17, (void*)hPresent, (void**)&oPresent);
        IDirect3DSwapChain9* c = 0;
        if (SUCCEEDED((*o)->GetSwapChain(0, &c)) && c) {
            VPatch(*(void***)c, 3, (void*)hSwap, (void**)&oSwap);
            c->Release();
        }
#endif
        Window(h, p);
    }
    Log("CreateDevice %ux%u windowed %d = %lx", p->BackBufferWidth, p->BackBufferHeight, p->Windowed, r);
    ReportModules(); // the graphics driver and overlays come with the device
    return r;
}

// The addresses fit one build of one program, Steam's or the disc's: the same code, another header. Everything else
// that loads this DLL (multiplayer) runs as without it.
static bool RightGame() {
    u32 m = (u32)GetModuleHandleA(0), h = m + G(u32, m + 0x3c);
    if (G(u32, h + 8) == 0x442ca3f7) return true;
    if (m == 0x400000 && G(u32, h + 0x50) > 0x169000 &&
        CoopSha256Hex((void*)0x402000, 0x167000) == "3fae47e46dac9aaa515d68d58489338ebe43b65d2bff4ac047307e66c23fa680")
        return true;
    char p[MAX_PATH];
    GetModuleFileNameA(0, p, MAX_PATH);
    if (strstr(p, "CoD2SP_s")) {
        Log("another version of the game, %x", G(u32, h + 8));
        MessageBoxA(
            0, "This CoD2SP_s.exe is not the version 1.3 the co-op mod is made for. The game starts without co-op.",
            "Co-op mod", MB_ICONWARNING);
    }
    return false;
}

extern "C" IDirect3D9* WINAPI Direct3DCreate9(UINT v) {
    static IDirect3D9*(WINAPI * real)(UINT);
    static bool right;
    if (!real) {
        char p[MAX_PATH];
        UpdateWaitForOld();
        OpenLog();
        GetSystemDirectoryA(p, MAX_PATH);
        strcat(p, "\\d3d9.dll");
        real = (IDirect3D9 * (WINAPI*)(UINT)) GetProcAddress(LoadLibraryA(p), "Direct3DCreate9");
        Log("real d3d9 %p", real);
        if (real && (right = RightGame())) {
            UpdateCheck();
            EngineInit(g_logName);
        }
    }
    IDirect3D9* d = real ? real(v) : 0;
    if (d && right) VPatch(*(void***)d, 16, (void*)hCreateDev, (void**)&oCreateDev);
    return d;
}

BOOL WINAPI DllMain(HINSTANCE, DWORD, void*) {
    return TRUE;
}
