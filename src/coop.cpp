// A real second player on the host (COOP_ROLE=host, or d3d9.ini [coop] role=), the host's world shown live on the guest
// (guest). The host builds the guest's own snapshots in the demo format; the guest's demo playback reads them from the
// network (net.h). This file: the start, each frame, and the Co-op page of the menu.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include "../core/shared/coop_os.h"

bool g_host, g_guest;

// A menu that covers the screen stops the mission: not while linked, except on the host after a mission is won.
static u32 __cdecl hFullMenu() {
    return g_connState && NetUp() && (g_guest || !*g_nextMap) ? 0 : ((u32(__fastcall*)(u32))0x4cf6a0)(0x10fec30);
}

// A menu does not stop the other player's game: while linked, everything that asks "paused?" reads a copy that stays
// 0.
static void NoPause() {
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
    ReportEnd();
    ExitProcess(c);
}

// The game's own way out tells the other player.
static void HookExit() {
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
    HookTags();
    HookSound();
    if (host) {
        HookPlace();
        HookHealth();
        HookLag();
        HookScripts();
        HookCheckpoints();
        HookHost();
    } else
        HookPlayback();
    NetStart(g_host, join, menu);
    Log("role %s", host ? "host" : "guest");
}

void CoopInit() {
    HookExit();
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

// The settings on the Co-op page. d3d9.ini keeps them.
static std::string g_online, g_bleed, g_report, g_update;
static const char* const KEYNAMES[KEYS] = {"key", "savekey", "loadkey"};
static std::string g_keyName[KEYS] = {"T", "F5", "F9"};
static int g_borderless; // 2: the game filled the screen before

static std::string Kept(const char* key, const char* def, const char* section = "coop") {
    char v[64];
    CoopIniString(section, key, def, v, sizeof v);
    v[strcspn(v, " \t;")] = 0; // a remark on the same line
    return v;
}

static void ShowSettings() {
    SetDvar("coop_online", atoi(g_online.c_str()) ? "yes" : "no");
    SetDvar("coop_bleedout", atoi(g_bleed.c_str()) ? (g_bleed + " seconds").c_str() : "never");
    for (int k = 0; k < KEYS; k++) SetDvar((std::string("coop_") + KEYNAMES[k]).c_str(), g_keyName[k].c_str());
    SetDvar("coop_report", g_report == "off" ? "no" : "yes");
    SetDvar("coop_update", g_update == "off" ? "no" : "yes");
    SetDvar("coop_borderless", !g_borderless ? "no" : g_windowed ? "yes" : "at next start");
}

static void LoadSettings() {
    g_online = Kept("online", "1");
    g_bleed = Kept("bleedout", "45");
    g_report = Kept("report", "ask", "crash");
    g_update = Kept("check", "ask", "update");
    g_borderless = atoi(Kept("borderless", "0").c_str());
    if (!isdigit((u8)g_bleed[0])) g_bleed = "45";
    for (int k = 0; k < KEYS; k++) SetKey(k, ""); // so that the old ones are in nobody's way
    for (int k = 0; k < KEYS; k++) {
        std::string s = Kept(KEYNAMES[k], g_keyName[k].c_str());
        if (s.empty() || !SetKey(k, s.c_str())) {
            s = g_keyName[k];
            if (!SetKey(k, s.c_str())) s = "none";
        }
        g_keyName[k] = s;
    }
    SetBleedout(atoi(g_bleed.c_str()));
    ShowSettings();
}

// Only the main menu can start the picture anew at once; in a mission it waits for the next start.
static void ChangeWindow() {
    bool full = false;
    if (!g_borderless) {
        g_borderless = g_windowed ? 1 : 2;
        Borderless(true);
        if (!g_windowed) Cmd("seta r_fullscreen 0");
        full = !g_windowed;
    } else {
        full = g_borderless == 2;
        g_borderless = 0;
        Borderless(false);
        if (full) Cmd("seta r_fullscreen 1");
    }
    CoopIniWrite("coop", "borderless", std::to_string(g_borderless).c_str());
    if (full && !g_connState) Cmd("vid_restart");
}

// "Change" on the page. what: the setting, or "". The next key that is pressed becomes that key; without one in
// ten seconds the old one stays.
static void Change(const std::string& what) {
    static DWORD til;
    static int key;
    int k = 0;
    while (k < KEYS && what != KEYNAMES[k]) k++;
    if (what == "online") {
        g_online = atoi(g_online.c_str()) ? "0" : "1";
        CoopIniWrite("coop", "online", g_online.c_str());
    } else if (what == "bleedout") {
        int now = atoi(g_bleed.c_str()), next = 0;
        for (int s : {90, 60, 45, 30, 15})
            if (s > now) next = s;
        g_bleed = std::to_string(next);
        CoopIniWrite("coop", "bleedout", g_bleed.c_str());
        SetBleedout(next);
    } else if (what == "report") {
        g_report = g_report == "off" ? "ask" : "off";
        CoopIniWrite("crash", "report", g_report.c_str());
    } else if (what == "update") {
        g_update = g_update == "off" ? "ask" : "off";
        CoopIniWrite("update", "check", g_update.c_str());
        CoopIniWrite("update", "skip", ""); // turned on again it also offers a version that was skipped
    } else if (what == "borderless") {
        ChangeWindow();
    } else if (k < KEYS) {
        if (til) ShowSettings();
        til = GetTickCount() + 10000;
        key = k;
        SetDvar(("coop_" + what).c_str(), "press a key");
        return;
    } else {
        if (!til) return;
        std::string name = PressedKey();
        if (name.empty() && (int)(til - GetTickCount()) > 0) return;
        til = 0;
        if (!name.empty() && SetKey(key, name.c_str())) {
            g_keyName[key] = name;
            CoopIniWrite("coop", KEYNAMES[key], name.c_str());
        }
    }
    ShowSettings();
}

// The Co-op page (menu.cpp) sets coop_do and coop_join, and shows coop_role, coop_status, coop_invite and the settings.
static void CoopMenu() {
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
        SetDvar("coop_notice", "");
        LoadSettings();
        return;
    }
    std::string what = DvarText("coop_do");
    bool change = what == "online" || what == "bleedout" || what == "key" || what == "savekey" || what == "loadkey" ||
                  what == "borderless" || what == "report" || what == "update";
    if (change || what == "bug") SetDvar("coop_do", "");
    if (what == "bug") ReportBug();
    static bool window = g_windowed;
    if (window != g_windowed) {
        window = g_windowed;
        ShowSettings();
    }
    Change(change ? what : "");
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
    if (what != "host" && what != "join") return;
    static DWORD left;
    // a mission that already runs has no room for a second player
    if (g_connState) {
        if (!left || GetTickCount() - left > 5000) {
            left = GetTickCount();
            Cmd("disconnect");
        }
        return;
    }
    std::string to = DvarText("coop_join");
    if (to.find_first_not_of(' ') == std::string::npos) to.clear();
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
    BugFrame();
    GuestLevel();
    if (!g_host && !g_guest) return;
    EndLate();
    Links();
    NoPause();
    g_host ? HostFrame() : GuestFrame();
}
