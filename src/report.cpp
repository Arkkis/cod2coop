// A crash or a freeze leaves a text file beside the game: where it happened and the last lines of the log. Nothing is
// sent anywhere, and names of users and network addresses are left out.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include <algorithm>
#include <ctype.h>
#include <stdarg.h>

static const int LINES = 40, LINESZ = 240, STACK = 4000;
static const int FROZEN = 30; // seconds

static char g_lines[LINES][LINESZ];
static volatile LONG g_line;
static char g_text[32768];
static int g_len;
static volatile LONG g_beat, g_busy;
static HANDLE g_main;
static DWORD g_mainId;
static LPTOP_LEVEL_EXCEPTION_FILTER g_before;

void ReportLine(const char* s) {
    snprintf(g_lines[(u32)(InterlockedIncrement(&g_line) - 1) % LINES], LINESZ, "%s", s);
}

void ReportBeat() {
    InterlockedIncrement(&g_beat);
}

static void Add(const char* f, ...) {
    va_list a;
    va_start(a, f);
    int n = vsnprintf(g_text + g_len, sizeof g_text - g_len, f, a);
    va_end(a);
    if (n > 0) g_len = std::min<int>(g_len + n, sizeof g_text - 1);
}

// a.b.c.d and the folder after "Users" or "home" become stars, in place.
static void Scrub(char* s) {
    for (char* p = s; *p; p++) {
        int a, b, c, d, n = 0;
        if (isdigit((u8)*p) && (p == s || !isdigit((u8)p[-1])) &&
            sscanf(p, "%3d.%3d.%3d.%3d%n", &a, &b, &c, &d, &n) == 4 && n) {
            memset(p, '*', n);
            p += n - 1;
            continue;
        }
        int skip = 0;
        for (const char* k : {"\\Users\\", "/Users/", "\\home\\", "/home/"})
            if (!_strnicmp(p, k, strlen(k))) skip = strlen(k);
        if (!skip) continue;
        p += skip;
        while (*p && !strchr("\\/\r\n\"", *p)) *p++ = '*';
        p--;
    }
}

// The program or library an address is in, without its folder.
static void Where(u32 at, char* out, int size) {
    HMODULE m = 0;
    char p[MAX_PATH] = "";
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (char*)at,
                       &m);
    if (m) GetModuleFileNameA(m, p, sizeof p - 1);
    const char* name = strrchr(p, '\\');
    if (m)
        snprintf(out, size, "%s+%x", name ? name + 1 : p, at - (u32)m);
    else
        snprintf(out, size, "%x", at);
}

static int CopyStack(u32 sp, u32* to) {
    MEMORY_BASIC_INFORMATION i;
    if (!VirtualQuery((void*)sp, &i, sizeof i) || i.State != MEM_COMMIT || (i.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return 0;
    int n = std::min<int>(STACK, ((u32)i.BaseAddress + i.RegionSize - sp) / 4);
    memcpy(to, (void*)sp, n * 4);
    return n;
}

static void Begin(const char* what) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    g_len = 0;
    Add("%s\r\n%04d-%02d-%02d %02d:%02d:%02d, mod of " __DATE__ ", %s, state %d, mission %s\r\n", what, t.wYear,
        t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
        g_host    ? "host"
        : g_guest ? "guest"
                  : "alone",
        g_connState, MapName());
}

static void Place(const CONTEXT& x, const u32* stack, int n) {
    char w[MAX_PATH + 16];
    Where(x.Eip, w, sizeof w);
    Add("at %s\r\neax %lx ebx %lx ecx %lx edx %lx esi %lx edi %lx ebp %lx esp %lx\r\ncalls that may lead there:\r\n", w,
        x.Eax, x.Ebx, x.Ecx, x.Edx, x.Esi, x.Edi, x.Ebp, x.Esp);
    int shown = 0;
    for (int i = 0; i < n && shown < 60; i++) {
        MEMORY_BASIC_INFORMATION m;
        u32 v = stack[i];
        if (v < 0x10000 || !VirtualQuery((void*)v, &m, sizeof m) || m.Type != MEM_IMAGE || m.State != MEM_COMMIT ||
            !(m.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            continue;
        Where(v, w, sizeof w);
        Add(" %s\r\n", w);
        shown++;
    }
}

static void Save(const char* name) {
    Add("the last lines of the log:\r\n");
    for (int i = LINES, at = g_line; i > 0; i--)
        if (at - i >= 0) Add("%.*s\r\n", LINESZ, g_lines[(at - i) % LINES]);
    Scrub(g_text);
    HANDLE f = CreateFileA(name, GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(f, g_text, strlen(g_text), &w, 0);
    CloseHandle(f);
}

static LONG WINAPI Crashed(EXCEPTION_POINTERS* e) {
    if (!InterlockedExchange(&g_busy, 1)) {
        static u32 stack[STACK];
        const EXCEPTION_RECORD& r = *e->ExceptionRecord;
        Begin("The game crashed.");
        Add("error %lx", r.ExceptionCode);
        if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters > 1)
            Add(" %s %lx", r.ExceptionInformation[0] ? "writing" : "reading", (DWORD)r.ExceptionInformation[1]);
        Add(", %s thread\r\n", GetCurrentThreadId() == g_mainId ? "main" : "another");
        Place(*e->ContextRecord, stack, CopyStack(e->ContextRecord->Esp, stack));
        Save("coop-crash.txt");
    }
    return g_before ? g_before(e) : EXCEPTION_CONTINUE_SEARCH;
}

// The game gives up by itself and says why.
void ReportFatal(const char* text) {
    if (InterlockedExchange(&g_busy, 1)) return;
    Begin("The game stopped with an error.");
    Add("%.2000s\r\n", text);
    Save("coop-crash.txt");
}

static BOOL CALLBACK Ours(HWND h, LPARAM hung) {
    DWORD p = 0;
    GetWindowThreadProcessId(h, &p);
    if (p != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
    DWORD_PTR r;
    if (SendMessageTimeoutA(h, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &r)) *(bool*)hung = false;
    return TRUE;
}

static void Frozen() {
    static u32 stack[STACK];
    CONTEXT x = {};
    x.ContextFlags = CONTEXT_FULL;
    if (SuspendThread(g_main) == (DWORD)-1) return;
    // nothing here may wait for something the stopped thread holds
    int n = GetThreadContext(g_main, &x) ? CopyStack(x.Esp, stack) : 0;
    ResumeThread(g_main);
    if (InterlockedExchange(&g_busy, 1)) return;
    Begin("The game stood still for 30 seconds. A very long load can look the same.");
    Place(x, stack, n);
    Save("coop-freeze.txt");
    InterlockedExchange(&g_busy, 0);
}

// Counts its own turns, not the clock: a PC that slept is no freeze.
static DWORD WINAPI Watch(void*) {
    LONG was = 0;
    for (int still = 0;; Sleep(1000)) {
        LONG now = g_beat;
        if (now != was) {
            if (still > FROZEN) Log("the game goes on after standing still");
            still = 0;
            was = now;
        } else if (was && ++still == FROZEN) {
            bool hung = true;
            EnumWindows(Ours, (LPARAM)&hung);
            if (hung) {
                Log("the game stands still");
                Frozen();
            } else
                still = 0;
        }
    }
}

void ReportInit() {
    g_mainId = GetCurrentThreadId();
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    g_before = SetUnhandledExceptionFilter(Crashed);
    if (HANDLE t = CreateThread(0, 65536, Watch, 0, 0, 0)) CloseHandle(t);
}
