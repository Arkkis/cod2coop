// The guest: the game plays the host's stream as if it were a recording, live.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include <algorithm>

static Bytes g_cur;
static size_t g_at;
static u32 g_played;
static bool g_again; // the playback starts anew: the film, or the mission
static std::string g_film;
static DWORD g_filmOn;
static bool g_drop;         // the playback of the link before still has to end
static const int SPARE = 5; // milliseconds a frame should lie ready before it is needed
// the least time one did, this second and the one before
static int g_spare[2] = {9999, 9999};
static int g_owe; // how far the guest's clock has to go back

// A mission starts: the slow motion of the failed one before it is over, also on the guest.
static void FullSpeed() {
    g_speed = 1;
    G(int, 0xf7965c) = G(int, 0xf79660) = 0;
}

// The slow motion of a failed mission.
static float Slow() {
    float s = g_speed;
    return s < 0 ? 0 : s < 1 ? s : 1;
}

// The guest's clock.
static void Shift(int ms) {
    g_clockBase += ms;
    g_clock += ms;
    g_clockOld += ms;
}

// The same map again (a checkpoint, a restart): the guest does what the host's game does then, and keeps the loaded
// level.
static int g_quick; // 1: a new header of the same map waits, 2: it is being read
static std::string g_level;
// The level loads and already reads the stream: a stream that ends then may only be closed afterwards, or the game
// breaks.
static bool g_loading, g_late;

static bool SameMap(const Bytes& h) {
    return !h.empty() && h.size() > h[0] && !g_level.empty() && g_level == std::string((char*)&h[1], h[0]);
}

static void __cdecl hSpawnMap(const char* name, int cheats) {
    g_level = name;
    g_loading = true;
    if (g_quick != 2) {
        ((void(__cdecl*)(const char*, int))0x449340)(name, cheats);
        g_loading = false;
        return;
    }
    DWORD t0 = GetTickCount();
    static int none;
    none = 0;
    ((void(__cdecl*)(int))0x444730)(0);
    ((void (*)())0x4070f0)();
    __asm__ volatile("movl $1, %%edi\n movl $0x4489a0, %%eax\n call *%%eax"
                     :
                     :
                     : "eax", "ecx", "edx", "edi", "memory", "cc");
    ((void (*)())0x42de90)();
    G(int, 0x749084) = 0;
    __asm__ volatile("pushl $1\n pushl %0\n pushl $0\n pushl %1\n movl $1, %%edi\n movl $0x4488b0, %%eax\n call "
                     "*%%eax\n addl $16, %%esp"
                     :
                     : "r"(&none), "r"(t0)
                     : "eax", "ecx", "edx", "edi", "memory", "cc");
    G(int, G(u32, 0x59b724)) = 1;
    ((void (*)())0x401610)();
    ((void (*)())0x4084d0)();
    CallA(0x448aa0, 0);
    ((void (*)())0x42cfb0)();
    G(int, 0x815010) = G(int, 0x815014) = G(int, 0x81500c) = 0;
    ((void(__cdecl*)(u32))0x40f250)(0x815420);
    G(int, 0x815000) = 2;
    ((void (*)())0x402ac0)();
    g_clockBase = g_time;
    g_connState = 4;
    g_loading = false;
    Log("%s again without loading, %lu ms", name, GetTickCount() - t0);
}

static void Quick() {
    g_quick = 2;
    ((void (*)())0x408600)();
    g_quick = 0;
}

// The stream has ended: at once, after the loading, or not at all, when it goes on with a new header.
static void hDemoOver() {
    if (g_loading && g_quick != 1) g_late = true;
    if (g_quick == 1 || g_loading)
        g_snapTime = std::max(g_snapTime, g_clockOld) + 1;
    else
        EndDemo();
}

// Another mission's time, or far behind.
static void Clock() {
    int snap = g_snapTime, d = snap - g_clock;
    if (g_connState == 4 && g_demoPlaying && snap > 0 && (d > 400 || d < -200)) {
        Log("the clock was %d ms off", d);
        Shift(d - 50);
        g_owe = 0;
        if (g_drawnTime >= g_clock) g_drawnTime = g_clock - 1;
    }
}

// A film, the end of the mission or a new mission: the playback has to stop here.
static bool Ends(NetRec& r) {
    if (r.type == 'H') NewTexts();
    if (r.type == 'M') {
        g_film.assign((char*)r.d.data(), r.d.size());
        g_again = true;
        Log("film %s", g_film.c_str());
        return true;
    }
    if (r.type == 'E') {
        g_played = 0;
        g_cur.clear();
        g_at = 0;
        Log("the host is in the main menu");
        return true;
    }
    if (r.type == 'H' && g_played++) {
        g_cur.swap(r.d);
        g_at = 0;
        if (SameMap(g_cur) && (g_connState == 4 || g_loading) && !g_quick)
            g_quick = 1;
        else
            g_again = true;
        FullSpeed();
        Log("the host's mission starts again");
        return true;
    }
    return false;
}

bool CoopRead(void* p, int n, int h, int* got) {
    if (!g_guest || !h || h != g_demoFile) return false;
    if ((g_again || g_drop || g_late || g_quick == 1) && g_demoPlaying) {
        *got = 0;
        return true;
    }
    Clock();
    size_t& at = g_at;
    Bytes& cur = g_cur;
    static u32 waits, skipped, shown;
    int k = 0;
    while (k < n) {
        if (at < cur.size()) {
            int c = (int)(cur.size() - at);
            if (c > n - k) c = n - k;
            memcpy((u8*)p + k, &cur[at], c);
            k += c;
            at += c;
            continue;
        }
        DWORD t0 = GetTickCount();
        bool waited = false;
        for (;;) {
            NetRec r;
            bool have = NetNextRec(r, skipped);
            if (have && r.type == 'V') {
                TakeValue(r.d);
                continue;
            }
            if (have && Ends(r)) {
                *got = k;
                return true;
            }
            if (have && !g_played) continue; // what was left of the mission before the film
            if (have) {
                if (r.type == 'S') {
                    shown++;
                    int early = waited ? -(int)(GetTickCount() - t0) : (int)(GetTickCount() - r.at);
                    if (early < g_spare[0]) g_spare[0] = early;
                }
                cur.swap(r.d);
                at = 0;
            }
            if (have) break;
            if (!NetUp()) {
                *got = k;
                return true;
            }
            waited = true;
            ReportBeat();
            if (GetTickCount() - t0 > 1000) {
                MSG m;
                PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE);
            }
            Sleep(1); // a film or a long load on the host: the window stays alive
        }
        waits += waited;
        // too close behind the host
        if (waited && g_connState == 4) {
            g_owe += (int)((GetTickCount() - t0) * Slow()) + SPARE;
            if (g_owe > 60) g_owe = 60;
            g_spare[0] = g_spare[1] = SPARE;
        }
        if (shown && shown % 100 == 0 && at == 0)
            Log("shown %u snapshots, %u skipped, waited for the host %u times", shown, skipped, waits);
    }
    *got = n;
    return true;
}

// Pays back the time that the guest waited for the host, within what a frame lasts: a picture earlier than the one
// before it breaks the game's view. Frames that always come earlier than needed: closer to the host, a millisecond at a
// time.
static void Pace() {
    static DWORD last, since;
    static int ahead;
    DWORD now = GetTickCount();
    int took = (int)((now - last) * Slow()) / 2;
    last = now;
    if (g_owe > 0 && took > 0) {
        int d = std::min(g_owe, took);
        Shift(-d);
        g_owe -= d;
    }
    if (now - since > 1000) {
        since = now;
        int spare = std::min(g_spare[0], g_spare[1]);
        ahead = spare < 9999 && spare > SPARE ? (spare - SPARE + 1) / 2 : 0;
        for (int& s : g_spare)
            if (s < 9999) s -= ahead;
        g_spare[1] = g_spare[0];
        g_spare[0] = 9999;
    }
    if (ahead > 0 && g_connState == 4) {
        ahead--;
        Shift(1);
    }
}

// Whatever is left of the old stream is not for us.
static void Forget() {
    g_film.clear();
    g_cur.clear();
    g_at = 0;
    g_played = 0;
}

// The film before a mission, or the mission again.
static void PlayAgain() {
    if (g_again && !g_demoPlaying) {
        g_again = false;
        if (g_film.empty())
            Cmd("demo coop");
        else {
            Cmd(("cinematic " + g_film + " 0").c_str());
            Forget();
            g_filmOn = GetTickCount();
        }
    }
    if (g_filmOn && GetTickCount() - g_filmOn > 2000 && g_connState != 1) {
        g_filmOn = 0;
        Log("film over");
        Cmd("demo coop");
    }
}

// Starts the playback when the host's mission, or the film before it, is here.
static void Begin() {
    static DWORD t0 = GetTickCount(), tried;
    if (NetUp() && !g_demoPlaying && !g_again && !g_filmOn && GetTickCount() - t0 > 2000 &&
        (!tried || GetTickCount() - tried > 3000)) {
        NetRec r;
        u32 none = 0;
        char c;
        while ((c = NetHead()) && c != 'H' && c != 'M')
            if (NetNextRec(r, none) && r.type == 'V') TakeValue(r.d);
        if (c == 'M' && NetNextRec(r, none)) {
            g_film.assign((char*)r.d.data(), r.d.size());
            g_again = true;
        }
        if (c == 'H') {
            tried = GetTickCount();
            FullSpeed();
            CreateDirectoryA("main/demos", 0);
            if (FILE* f = fopen("main/demos/coop.spd", "wb")) {
                fputc(0, f);
                fclose(f);
            }
            Cmd("demo coop");
        }
    }
}

static void SendInputs() {
    static u32 sent;
    u32 now = G(u32, 0x622190);
    if (now - sent > 32) sent = now;
    while (sent != now) {
        sent++;
        u8 c[INPUTSZ];
        memcpy(c, (u8*)0x621590 + (sent & 63) * INPUTSZ, INPUTSZ);
        if (CoopKey()) *(u32*)(c + 4) |= KEYBIT;
        NetSendInput(c);
    }
}

// A new link.
void GuestLink() {
    Forget();
    g_again = false;
    g_quick = 0;
    g_filmOn = 0;
    g_drop = g_demoPlaying;
}

// Notices such as new objectives are typed out one after the other. A stream's header turns "none is being typed" into
// the last line of the window: every later notice would wait for that empty line.
static void Notices() {
    u32 windows = G(u32, 0x5cc2b0);
    if (!windows) return;
    for (u32 at : {0, 0x6a0, 0xd40}) {
        u32 w = windows + at, lines = G(u32, w);
        int &typed = G(int, w + 0x24), n = G(int, w + 0x10);
        if (!lines || typed < 0) continue;
        u32 line = lines + typed * 0xac;
        if (typed >= n || G(int, line) == -1 || (G(u32, line + 0xa8) & 3) != 1) typed = -1;
    }
}

void GuestFrame() {
    if (!g_demoPlaying) g_drop = false;
    if (g_quick == 1) Quick();
    Clock();
    Pace();
    PlayAgain();
    Begin();
    Notices();
    if (g_connState == 4 && g_demoPlaying && !g_quick && G(u32, 0xf5bd28)) {
        LateTexts();
        GuestSong();
    }
    if (NetUp()) SendInputs();
}

// A stream that ended while the level was loading.
void EndLate() {
    if (!g_late) return;
    g_late = false;
    EndDemo();
}

// eax = the picture's time: never a little earlier than the picture before, or the view's angles are no numbers any
// more. Much earlier is another mission.
extern "C" void DrawEntry();
__asm__(".globl _DrawEntry\n"
        "_DrawEntry:\n"
        " movl 0xf708dc, %edx\n"
        " subl %eax, %edx\n"
        " jle 1f\n"
        " cmpl $250, %edx\n"
        " ja 1f\n"
        " addl %edx, %eax\n"
        "1:\n"
        " movl $0x4b0040, %edx\n"
        " jmp *%edx\n");

static u32 g_isDemo = 1;

// The game's own movement prediction, which it leaves out while playing a recording.
static void __cdecl hPredict() {
    u32 snap = G(u32, 0xf5bd28);
    if (g_demoPlaying && snap)
        G(u32, 0xf5bd08) = G(int, snap + 8 + 0x108) <= 1; // a downed player only follows the host
    ((void(__cdecl*)())0x4b9cf0)();
    float* e = (float*)0xf7908c;
    // a small correction of the place fades out. A big one, as after a load, would put the eye outside the world
    // meanwhile
    if (!(fabsf(e[0]) + fabsf(e[1]) + fabsf(e[2]) < 64)) e[0] = e[1] = e[2] = 0;
}

// The stream names the players' animations by number: they must be there before the first frame.
static void __cdecl hTrees() {
    BodySet();
    ((void(__cdecl*)())0x4079a0)();
}

void HookPlayback() {
    static u32 zero = 0;
    HookCall(0x40872c, (void*)hSpawnMap);
    HookCall(0x408414, (void*)hDemoOver);
    Imm(0x407da8, 0x4079a0 - 0x407dac, (u32)hTrees - 0x407dac);
    Imm(0x40c252, 0x617dbc, (u32)&zero); // in a demo any key would open the menu
    for (u32 c : {0x446f20, 0x446f60, 0x446fa0, 0x446fb0, 0x447190, 0x446a90})
        Poke(c, "\xc3", 1); // restart, load, next mission: only the host does these
    HookCall(0x40f94c, (void*)DrawEntry);
    HookCall(0x40fe9b, (void*)DrawEntry);
    HookCall(0x4ba213, (void*)hPredict);
    Imm(0x4bb6a5, 0xf5bd08, (u32)&g_isDemo);
}
