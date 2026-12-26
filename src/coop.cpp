// A real second player on the host (COOP_ROLE=host, or d3d9.ini [coop] role=), the host's world shown live on the guest
// (guest). The host builds the guest's own snapshots in the demo format; the guest's demo playback reads them from the
// network (net.h). This file: the start, each frame, and the Co-op page of the menu.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include "../core/shared/coop_os.h"

bool g_host, g_guest;

static u32 __cdecl hFullMenu() { // a menu that covers the screen stops the mission: not while linked, except on the
                                 // host after a mission is won
    return g_connState && NetUp() && (g_guest || !*g_nextMap) ? 0 : ((u32(__fastcall*)(u32))0x4cf6a0)(0x10fec30);
}

static void NoPause() { // a menu does not stop the other player's game: while linked, everything that asks "paused?"
                        // reads a copy that stays 0
    static u8 never[0x40];
    static u32 real;
    u32 own = (u32)never;
    for (u32 p : {0x747ef4u, 0x104309cu}) {
        u32 v = G(u32, p);
        if (v && v != own) {
            real = v;
            memcpy(never, (void*)v, 0x20);
        }
        if (v) G(u32, p) = NetUp() ? own : real;
    }
    G(int, own + 8) = 0;
}


static void WINAPI hExit(UINT c) {
    NetBye();
    ExitProcess(c);
}

static void HookExit() { // the game's own way out tells the other player
    u8* m = (u8*)GetModuleHandleA(0);
    auto nt = (IMAGE_NT_HEADERS*)(m + ((IMAGE_DOS_HEADER*)m)->e_lfanew);
    u32 real = (u32)GetProcAddress(GetModuleHandleA("kernel32.dll"), "ExitProcess"), to = (u32)hExit;
    for (auto d = (IMAGE_IMPORT_DESCRIPTOR*)(m + nt->OptionalHeader.DataDirectory[1].VirtualAddress); d->Name; d++)
        for (u32* t = (u32*)(m + d->FirstThunk); *t; t++)
            if (*t == real) {
                Poke((u32)t, &to, 4);
                return;
            }
    Log("no exit hook");
}

// For the rest of this run of the game.
static void Start(bool host, const char* join, bool menu) {
    g_host = host;
    g_guest = !host;
    u32 a = 0x4acfb0;
    Poke(0x4acfb4, (void*)a, 4); // a player entity is drawn like any model
    for (u32 c : {0x44ab8c, 0x40fa2f, 0x40f8fe}) HookCall(c, (void*)hFullMenu);
    HookSettings();
    if (host) {
        HookPlace();
        HookHealth();
        HookScripts();
        HookCheckpoints();
        HookHost();
    } else
        HookPlayback();
    HookExit();
    NetStart(g_host, join, menu);
    Log("role %s", host ? "host" : "guest");
}

void CoopInit() {
    char r[16];
    if (const char* e = getenv("COOP_ROLE"))
        snprintf(r, sizeof r, "%s", e);
    else
        CoopIniString("coop", "role", "", r, sizeof r);
    if (!strcmp(r, "host") || !strcmp(r, "guest")) Start(*r == 'h', "", false);
}

static void SetDvar(const char* n, const char* v) {
    std::string s = v;
    for (char& c : s)
        if (c == '"' || c == ';' || (u8)c < 32) c = ' ';
    Cmd((std::string("set ") + n + " \"" + s + "\"").c_str());
}

static const char* DvarText(const char* n) {
    u32 v = Dvar(n);
    return v && G(char*, v + 8) ? G(char*, v + 8) : "";
}

static void
CoopMenu() { // the Co-op page (menu.cpp) sets coop_do and coop_join, and shows coop_role, coop_status and coop_invite
    static bool made;
    static char status[256], invite[256], role[8];
    char s[256], i[256];
    if (!made) {
        made = true;
        char to[128];
        CoopIniString("coop", "join", "", to, sizeof to);
        SetDvar("coop_do", "");
        SetDvar("coop_join", to);
        SetDvar("coop_status", "");
        SetDvar("coop_invite", "");
        return;
    }
    const char* r = g_host ? "host" : g_guest ? "guest" : "none";
    if (strcmp(r, role)) {
        snprintf(role, sizeof role, "%s", r);
        SetDvar("coop_role", r);
    }
    if (g_host || g_guest) {
        NetStatus(s, i, sizeof s);
        if (strcmp(s, status)) {
            strcpy(status, s);
            SetDvar("coop_status", s);
        }
        if (strcmp(i, invite)) {
            strcpy(invite, i);
            SetDvar("coop_invite", i);
        }
        return;
    }
    std::string what = DvarText("coop_do");
    if (what != "host" && what != "join") return;
    static DWORD left;
    if (g_connState) {
        if (!left || GetTickCount() - left > 5000) {
            left = GetTickCount();
            Cmd("disconnect");
        }
        return;
    } // a mission that already runs has no room for a second player
    std::string to = DvarText("coop_join");
    if (what == "join" && to.find_first_not_of(' ') == std::string::npos) {
        SetDvar("coop_do", "");
        return;
    }
    SetDvar("coop_do", "");
    Start(what == "host", what == "join" ? to.c_str() : "", true);
}

// Each frame: a link that came or went.
static void Links() {
    static bool was;
    bool up = NetUp(), link = NetTake();
    if (was && !up && g_host) Alone();
    if (link) {
        up = true;
        g_host ? HostLink() : GuestLink();
    }
    Values(link);
    was = up;
}

void CoopFrame() {
    CoopMenu();
    if (!g_host && !g_guest) return;
    EndLate();
    Links();
    NoPause();
    g_host ? HostFrame() : GuestFrame();
}
