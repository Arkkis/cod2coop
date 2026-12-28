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
// the least time one did, in this second and in those before
static const int SECONDS = 30;
static int g_spare[SECONDS + 1]; // starts at 0: nothing to give back yet
static int g_look = 2; // how many seconds back count. An uneven line that stops again and again keeps its spare time
static DWORD g_stallAt;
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

// The level's server starts, before its scripts load any weapon.
static void hFirstGuns() {
    ((void (*)())0x531fb0)();
    if (g_loading) LoadGuns(true);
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

// The host's film name becomes part of a console command: only a plain name may, anything else counts as no film.
static void TakeFilm(const Bytes& d) {
    g_film.assign((const char*)d.data(), d.size());
    if (g_film.size() >= 64 ||
        g_film.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != g_film.npos) {
        g_film.clear();
        Log("the host's film name is not a plain name");
    }
    g_again = true;
}

// A film, the end of the mission or a new mission: the playback has to stop here.
static bool Ends(NetRec& r) {
    if (r.type == 'H') NewTexts();
    if (r.type == 'M') {
        TakeFilm(r.d);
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

// The host is on the screen between two missions, and the guest too: the game stands still in CoopRead, so the screen is
// drawn from here. Without it its fade from black would stop at the first picture.
bool g_between;
static void DrawBetween() {
    static DWORD last;
    DWORD now = GetTickCount();
    if (g_connState != 4 || !(g_catcher & 8) || G(int, 0x1cbad74) != 15 || now - last < 30) return;
    G(int, 0x617d98) += std::min<int>(now - last, 100); // the menu's clock
    last = now;
    int& mouse = G(int, 0x10fec40);
    int y = mouse;
    mouse = 9999; // no mouse pointer: there is nothing to click
    g_between = true;
    ((void(__cdecl*)())0x40fba0)(); // the game draws a picture
    mouse = y;
    g_between = false;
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
            DrawBetween();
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
            for (int& s : g_spare) s = SPARE;
            if (GetTickCount() - g_stallAt > 1000) g_look = std::min(g_look * 2, SECONDS);
            g_stallAt = GetTickCount();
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
        if (now - g_stallAt > SECONDS * 1000) g_look = 2;
        int spare = *std::min_element(g_spare, g_spare + g_look);
        ahead = spare < 9999 && spare > SPARE ? (spare - SPARE + 1) / 2 : 0;
        for (int& s : g_spare)
            if (s < 9999) s -= ahead;
        memmove(g_spare + 1, g_spare, SECONDS * sizeof *g_spare);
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
        if (c == 'M' && NetNextRec(r, none)) TakeFilm(r.d);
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

static u8* Command(u32 n) {
    return (u8*)0x621590 + (n & 63) * INPUTSZ;
}

// A fast PC makes a command every few milliseconds, but the game foresees the guest's own steps from its last 64 only,
// and few fit in a packet. Commands that differ in time and view alone become one of 16 ms; it is sent once it is
// whole.
static const int STEP = 16;
static bool g_openCmd;

static void hCommand() {
    static DWORD began;
    ((void (*)())0x409e50)();
    u32& n = G(u32, 0x622190);
    u8 *c = Command(n), *o = Command(n - 1);
    // 12: the view, 28: the gun's sway
    if (g_openCmd && !memcmp(c + 4, o + 4, 8) && !memcmp(c + 24, o + 24, 4) && !memcmp(c + 36, o + 36, INPUTSZ - 36)) {
        memcpy(o, c, INPUTSZ);
        n--;
    } else
        began = GetTickCount();
    int took = *(int*)Command(n) - *(int*)Command(n - 1);
    // at the start of a mission the game's time crawls
    g_openCmd = took >= 0 && took < STEP && GetTickCount() - began < (DWORD)STEP;
}

static void SendInputs() {
    static u32 sent;
    u32 now = G(u32, 0x622190) - g_openCmd;
    if (now - sent > 32) sent = now;
    while (sent != now) {
        sent++;
        u8 c[INPUTSZ];
        memcpy(c, Command(sent), INPUTSZ);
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

// While the game waits for the graphics card it runs its own mission on, except in a demo. Between the end of a
// playback and the closing of its level that would be the host's mission, whose scripts find no player here.
static bool g_demoLevel;

void GuestLevel() {
    if (g_demoPlaying)
        g_demoLevel = true;
    else if (g_connState != 4)
        g_demoLevel = false;
}

static void hWaitCard() {
    ((void (*)())(g_demoPlaying || g_demoLevel ? 0x40eed0 : 0x44ac80))();
}

// The same for a frame of the mission that was put off until the next command.
static void __cdecl hOwnFrame(int a, int b) {
    if (!g_demoLevel) ((void(__cdecl*)(int, int))0x4da970)(a, b);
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
        if (!g_again) LoadGuns(false);
        LateTexts();
        GuestSong();
    }
    if (NetUp()) SendInputs();
    static bool was;
    bool keys = CoopKey(KEY_SAVE) || CoopKey(KEY_LOAD);
    if (keys && !was && g_connState == 4) Notice("Only the host can save and load.", false, 4000);
    was = keys;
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
// The guest's own shots and hits come from the prediction, at once. Only without it are they taken from the stream too:
// otherwise each shot would sound and kick twice.
static u32 g_follows = 1;

// The guest's eye follows the ground gently: each step of a stair would jolt it, and the game's own easing, 100 ms from
// one step to the next, does not get past that. What the eye is still behind goes where the game keeps its own.
static void Stairs() {
    static float behind, was;
    static int last;
    const float SOFT = 90, MOST = 24; // milliseconds, units
    u32 p = 0xf708e8;
    int now = G(int, 0xf708dc), past = now - last;
    float left = 1 - (now - G(int, 0xf79088)) / 100.f; // of the correction, which fades out by itself
    float z = PsOrigin(p)[2] + (left > 0 && left < 1 ? G(float, 0xf79094) * left : 0), moved = z - was;
    last = now;
    was = z;
    if (past < 0 || past > 500 || fabsf(moved) > 64) behind = 0; // another place
    else {
        // jumps and falls stay as they are, and so does a ride
        if (!G(int, p + 4) && PsGround(p) != (int)NOBODY) behind += moved;
        behind *= expf(-past / SOFT);
        behind = behind > MOST ? MOST : behind < -MOST ? -MOST : behind;
    }
    G(float, 0xf79098) = behind;
    G(int, 0xf7909c) = now;
}

// The game's own movement prediction, which it leaves out while playing a recording.
static void __cdecl hPredict() {
    u32 snap = G(u32, 0xf5bd28);
    if (g_demoPlaying && snap)
        G(u32, 0xf5bd08) = g_follows = GuestDown() && G(int, snap + 8 + 0x108) <= 1; // then they only follow the host
    if (g_demoPlaying && snap) LogState(G(int, snap + 4), snap + 8);
    ((void(__cdecl*)())0x4b9cf0)();
    float* e = (float*)0xf7908c;
    // a small correction of the place fades out. A big one, as after a load, would put the eye outside the world
    // meanwhile
    if (!(fabsf(e[0]) + fabsf(e[1]) + fabsf(e[2]) < 64)) e[0] = e[1] = e[2] = 0;
    if (g_demoPlaying && snap) Stairs();
}

// The stream names the players' animations by number: they must be there before the first frame.
static void __cdecl hTrees() {
    BodySet();
    ((void(__cdecl*)())0x4079a0)();
}

// A sound the mission plays in player 2's ears, sent while their level still loads: they have no place to hear it from
// yet, and the game crashed.
extern "C" void EarlySound();
__asm__(".globl _EarlySound\n_EarlySound:\n pushl %ecx\n movl 0xf5bd28,%eax\n testl %eax,%eax\n jz 1f\n"
        " pushl $0x4a3446\n ret\n1: popl %ecx\n ret");

static void hHostOnly() {
    Log("only the host can load or restart");
    if (g_connState != 4 || !G(u32, 0xf5bd28)) return; // no picture yet, nowhere to write
    u32 r = 0;
    __asm__ volatile("pushl %1\n movl $0x4a2730,%%ecx\n call *%%ecx\n addl $4,%%esp"
                     : "+a"(r)
                     : "d"("Only the host can do this.")
                     : "ecx", "memory", "cc");
}

void HookPlayback() {
    static u32 zero = 0;
    HookCall(0x40872c, (void*)hSpawnMap);
    HookCall(0x408414, (void*)hDemoOver);
    HookCall(0x4d9994, (void*)hFirstGuns);
    Poke(0x4aaedf, "\xe9\x9b\x00\x00\x00", 5); // an item without a model is not drawn, instead of ending the game
    Imm(0x407da8, 0x4079a0 - 0x407dac, (u32)hTrees - 0x407dac);
    Imm(0x40c252, 0x617dbc, (u32)&zero); // in a demo any key would open the menu
    // restart, load, next mission: only the host does these
    for (u32 c : {0x446fa0, 0x446a90}) Poke(c, "\xc3", 1);
    for (u32 c : {0x446f20, 0x446f60, 0x446fb0, 0x447190}) {
        u8 j[5] = {0xe9};
        *(u32*)(j + 1) = (u32)hHostOnly - (c + 5);
        Poke(c, j, 5);
    }
    for (u32 a : {0x4afc7e, 0x4b0209}) HookCall(a, (void*)hWaitCard);
    for (u32 a : {0x44a8ae, 0x41b2e1}) HookCall(a, (void*)hOwnFrame);
    // With a menu open a playback that ends leaves its level open, and the host's next mission would never start here.
    Poke(0x408346, "\x90\x90", 2);
    HookCall(0x4b0232, (void*)hCommand);
    HookCall(0x4a6808, (void*)EarlySound);
    HookCall(0x4a6811, (void*)EarlySound);
    HookCall(0x40f94c, (void*)DrawEntry);
    HookCall(0x40fe9b, (void*)DrawEntry);
    HookCall(0x4ba213, (void*)hPredict);
    Imm(0x4bb6a5, 0xf5bd08, (u32)&g_isDemo);
    Imm(0x4a4b92, 0xf5bd08, (u32)&g_follows);
}
