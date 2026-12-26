// Hooks inside CoD2SP_s.exe. Addresses: our own decompile of the game.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
typedef unsigned char u8;
typedef unsigned int u32;
#define G(T, a) (*(T*)(a))
void Log(const char* f, ...);
bool Poke(u32 a, const void* p, int n);
void* Hook(u32 a, void* to, int n, const char* expect);
bool HookCall(u32 site, void* to);

#define g_demoPlaying G(u8, 0x617dbc)
#define g_recording G(u8, 0x617dbe)
#define g_demoFile G(int, 0x617e00)
#define g_connState G(int, 0x5d5680)

typedef int(__cdecl* FileIO)(void*, int, int);

void Cmd(const char* s) {
    char b[1024];
    snprintf(b, sizeof b, "%s\n", s);
    ((void(__cdecl*)(int, const char*))0x41b0a0)(2, b);
}

bool CoopWrite(const void* p, int n, int h);
bool CoopRead(void* p, int n, int h, int* got);
void CoopFrame();
void CoopInit();
void CoopWin(const char*);
void CoopKill(int n);
void CoopHurt(int n, int health);
int __cdecl MenuOpen(const char* name, int* h, int a, int b);
bool MenuRead(char* p, int n, int h, FileIO read);
// ---- demo writes: measure per frame
static FileIO oWrite, oRead;
static u32 g_bytes, g_frames, g_max, g_cur;
static DWORD g_t0;

static int __cdecl hWrite(void* p, int n, int h) {
    if (h && h == g_demoFile && g_recording) g_cur += n;
    if (CoopWrite(p, n, h)) return n;
    return oWrite(p, n, h);
}

static int __cdecl hRead(void* p, int n, int h) {
    int k;
    if (MenuRead((char*)p, n, h, oRead)) return n;
    if (CoopRead(p, n, h, &k)) return k;
    return oRead(p, n, h);
}

static void Stats() {
    if (!g_cur) return;
    g_frames++;
    g_bytes += g_cur;
    if (g_cur > g_max) g_max = g_cur;
    g_cur = 0;
    if (!g_t0) g_t0 = GetTickCount();
    if (g_frames % 100 == 0) {
        Log("demo: 100 frames in %lu ms, avg %u bytes, max %u", GetTickCount() - g_t0, g_bytes / 100, g_max);
        g_bytes = g_max = 0;
        g_t0 = GetTickCount();
    }
}

// ---- per frame, main thread: run lines from cmd.txt, "wait N" (ms) and "until level" pause
static void(__cdecl* oFrame)();
static char* g_script;
static char* g_pos;
static DWORD g_wait;
static bool g_untilLevel;

static void Script() {
    static bool once;
    if (!once) {
        once = true;
        if (FILE* f = fopen("cmd.txt", "rb")) {
            g_script = (char*)calloc(1, 65536);
            fread(g_script, 1, 65535, f);
            fclose(f);
            g_pos = g_script;
        }
    }
    static int last = -1;
    if (g_connState != last) {
        Log("connection state %d -> %d", last, g_connState);
        last = g_connState;
    }
    static bool demo;
    if (demo != (g_demoPlaying != 0)) {
        demo = !demo;
        Log("demo playing %d", demo);
    }
    if (!g_pos) return;
    if (g_untilLevel) {
        if (g_connState != 4) return;
        g_untilLevel = false;
    }
    if (g_wait && (int)(GetTickCount() - g_wait) < 0) return;
    g_wait = 0;
    while (*g_pos) {
        char l[512];
        int n = strcspn(g_pos, "\r\n");
        snprintf(l, sizeof l, "%.*s", n, g_pos);
        g_pos += n;
        g_pos += strspn(g_pos, "\r\n");
        if (!*l) continue;
        Log("script: %s", l);
        if (!strncmp(l, "wait ", 5)) {
            g_wait = GetTickCount() + atoi(l + 5);
            return;
        }
        if (!strcmp(l, "until level")) {
            g_untilLevel = true;
            return;
        }
        if (!strncmp(l, "coopkill ", 9)) {
            CoopKill(atoi(l + 9));
            continue;
        }
        if (int n, h; sscanf(l, "coophurt %d %d", &n, &h) == 2) {
            CoopHurt(n, h);
            continue;
        }
        if (!strncmp(l, "coopwin ", 8)) {
            CoopWin(l + 8);
            continue;
        }
        if (!strcmp(l, "quitnow")) {
            Cmd("quit");
            return;
        }
        Cmd(l);
    }
}

static void __cdecl hFrame() {
    Script();
    CoopFrame();
    Stats();
    oFrame();
}

static LONG CALLBACK Veh(EXCEPTION_POINTERS* e) {
    static int n;
    DWORD c = e->ExceptionRecord->ExceptionCode;
    if ((c == 0xC0000005 || c == 0xC0000094 || c == 0xC000001D) && n < 5) {
        n++;
        CONTEXT* x = e->ContextRecord;
        Log("EXCEPTION %lx at %lx access %lx | eax %lx ebx %lx ecx %lx edx %lx esi %lx edi %lx ebp %lx esp %lx", c,
            x->Eip, e->ExceptionRecord->ExceptionInformation[1], x->Eax, x->Ebx, x->Ecx, x->Edx, x->Esi, x->Edi, x->Ebp,
            x->Esp);
        u32* s = (u32*)x->Esp;
        char b[600];
        int k = 0;
        for (int i = 0; i < 200 && k < 540; i++)
            if (s[i] > 0x401000 && s[i] < 0x56a000) k += snprintf(b + k, sizeof b - k, " %x", s[i]);
        Log("  stack code words:%s", b);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// start-up questions ("computer changed", "optimal settings") would block a hidden game: answer No
static int WINAPI hMessageBox(HWND, const char* t, const char* c, UINT f) {
    Log("message box [%s] %s", c ? c : "", t ? t : "");
    if (c && strstr(c, "Fatal")) ExitProcess(1);
    return (f & 0xF) == MB_OK ? IDOK : IDNO;
}

void EngineInit() {
    if (u32 mb = (u32)GetProcAddress(GetModuleHandleA("user32.dll"), "MessageBoxA")) {
        u8 j[5] = {0xE9};
        *(int*)(j + 1) = (int)hMessageBox - (int)(mb + 5);
        Poke(mb, j, 5);
    }
    AddVectoredExceptionHandler(1, Veh);
    oWrite = (FileIO)Hook(0x41d550, (void*)hWrite, 5, "\x53\x8b\x5c\x24\x10");
    oRead = (FileIO)Hook(0x41d480, (void*)hRead, 5, "\x51\x8b\x44\x24\x10");
    oFrame = (void(__cdecl*)())0x42ed20;
    HookCall(0x42f002, (void*)hFrame);
    HookCall(0x43b224, (void*)MenuOpen);
    CoopInit();
    Log("engine hooks in, write %p read %p", oWrite, oRead);
}
