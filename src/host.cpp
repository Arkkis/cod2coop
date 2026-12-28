// The host: player 2 on the host's server, and the stream of the mission for the guest.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include <algorithm>

bool g_streaming, g_joined, g_headed;
int g_first;
u32 g_restarts;

// What the game's demo code writes: the mission's stream, or a part of the guest's snapshot.
static Bytes g_cap, g_snap;
static Frame g_frame;
static bool g_inSnap;

// True: taken, nothing goes to disk.
bool CoopWrite(const void* p, int n, int h) {
    if (!g_host || !h || h != g_demoFile) return false;
    if (g_inSnap)
        g_snap.insert(g_snap.end(), (u8*)p, (u8*)p + n);
    else if (g_recording)
        g_cap.insert(g_cap.end(), (u8*)p, (u8*)p + n);
    return true;
}

#ifdef COOP_TEST
// The frames for tests/frametest.cpp.
static void Dump(const Bytes& msg, const Bytes& ents, u32 count, const Bytes& anims) {
    static FILE* f = getenv("COOP_DUMP") ? fopen(getenv("COOP_DUMP"), "wb") : 0;
    if (!f) return;
    u32 h[4] = {0x504d5544, (u32)g_time, (u32)msg.size(), count};
    fwrite(h, 1, 16, f);
    fwrite(msg.data(), 1, msg.size(), f);
    for (const Bytes* b : {&ents, &anims}) {
        u32 n = b->size();
        fwrite(&n, 1, 4, f);
        fwrite(b->data(), 1, n, f);
    }
}
#endif

// The guest's snapshot, with the players' numbers swapped: the guest's game must see itself as player 0.
static bool Snapshot2() {
    u32 cl = SVCL(1);
    CallA(0x44b0c0, cl);
    int* list = (int*)0x8224a4;
    int n = G(int, 0x8224a0);
    bool hostIn = n > 0 && list[0] == 0;
    if (hostIn) list[0] = 1;
    static u8 buf[0x4000];

    struct {
        int over;
        u8* data;
        int max, cur, rd, bit;
    } m = {0, buf, 0x4000, 0, 0, 0};

    G(u32, cl + 0x2444 + 0xa8) = 0;
    HurtScreen(cl + 0x2444 + 0x5c0);
    CallSI(0x44af00, &m, cl);
    if (m.over || m.cur >= m.max) {
        Log("snapshot too long");
        return false;
    }
    buf[m.cur++] = 4;
    g_snap.clear();
    g_inSnap = true;
    for (int i = 0; i < n; i++) {
        u32 e = Ent(list[i]);
        if (i == 0 && hostIn) {
            e = E0;
            Number(e) = 1;
        }
        ((void(__cdecl*)(u32))0x407af0)(e);
        if (e == E0) Number(e) = 0;
    }
    Bytes ents;
    ents.swap(g_snap);
    u16 own = G(u16, 0x74a982);
    G(u16, 0x74a982) = G(u16, 0x74a980);
    // the guest looks out of the tank model that the host looks out of, and sees the host's from outside; a model goes
    // with its entity's animations
    u32 ht = g_tank ? HostTank() : 0, none = 0;
    u16 *a = (u16*)(0x74a980 + (ht ? EntNo(ht) * 2 : 0)), *b = (u16*)(0x74a980 + (ht ? EntNo(g_tank) * 2 : 0));
    u32 &ta = ht ? Tree(ht) : none, &tb = ht ? Tree(g_tank) : none;
    std::swap(*a, *b);
    std::swap(ta, tb);
    ((void(__cdecl*)())0x4078b0)();
    std::swap(*a, *b);
    std::swap(ta, tb);
    G(u16, 0x74a982) = own;
    g_inSnap = false;
    Bytes msg(buf, buf + m.cur);
#ifdef COOP_TEST
    Dump(msg, ents, n, g_snap);
#endif
    if (!FrameFromDemo(msg, ents, n, g_snap, g_frame)) {
        Log("a frame does not parse");
        return false;
    }
    static FrameTimes times;
    FrameClocks(g_frame, times);
    return true;
}

// Player 2 while nobody plays them: not in the world, and no target.
static void Park() {
    if (!Ps(E1)) return;
    Flags(E1) |= 5;
    if (InWorld(E1)) {
        u32 f = 0x44b290, e = E1;
        __asm__ volatile("call *%0" : "+a"(f), "+S"(e) : : "ecx", "edx", "memory", "cc");
    }
}

// The guest is gone, the mission goes on.
void Alone() {
    if (g_connState != 4 || !g_joined) return;
    if (g_down[0]) Up(0, g_maxHealth[0] / 2);
    Up(1, g_maxHealth[1]);
    // their own tank stays where it is until they are back
    if (!g_tank) {
        g_joined = false;
        if (Link(E1)) Detach(E1);
    }
}

#ifdef COOP_TEST
// The guest stays above the host and neither can die.
static void Stick() {
    static bool stick = getenv("COOP_STICK");
    if (!stick) return;
    float o[3];
    memcpy(o, PsOrigin(g_clients), 12);
    o[2] += 80;
    SetOrigin(E1, o);
    Flags(E0) |= 1;
    Flags(E1) |= 1;
}
#endif

// ---- the start: a mission or a checkpoint that both begin crawls until the guest has loaded it too, for at most
// WAIT. It does not stand still: the guest's game needs some pictures of it to begin.
static const int WAIT = 20000;
static const float CRAWL = 0.1f;
bool g_waiting;
static bool g_together; // the guest was there when it began
static int g_waitFrom;  // game time
static DWORD g_waitEnd;

static void StartWait() {
    if (!g_together) return;
    g_together = false;
    g_waiting = true;
    g_waitFrom = g_time;
    g_waitEnd = GetTickCount() + WAIT;
}

int WaitLeft() {
    return std::max(0, (int)(g_waitEnd - GetTickCount()) + 999) / 1000;
}

static void StopWait(const char* why) {
    if (!g_waiting) return;
    g_waiting = false;
    g_speed = 1;
    Log("the start waited %d ms: %s", (int)(WAIT - (g_waitEnd - GetTickCount())), why);
}

// A command of the guest, by its time in the game: one from before the restart has another time.
static void GuestIsHere(int time) {
    if (g_waiting && time >= g_waitFrom && time <= g_time + 300) StopWait("player 2 is here");
}

static void Wait() {
    if (!g_waiting) return;
    if (!NetUp() || g_connState != 4)
        StopWait("no player 2");
    else if ((int)(g_waitEnd - GetTickCount()) < 0)
        StopWait("long enough");
    else
        g_speed = CRAWL;
}

// The weapons a command names, which come over the network: only ones that this mission has.
static void KnownWeapons(u8* c) {
    for (int i = 8; i < 10; i++)
        if (c[i] && (c[i] >= 128 || !WeaponDef(c[i]))) c[i] = i == 8 ? PsWeapon(Ps(E1)) : 0;
}

// Each server frame, before the snapshots.
static void GuestInputs() {
    if (!g_joined) {
        Park();
        return;
    }
    Remember();
    Follow();
    DressAgain();
    Downed();
    Places();
    Tags();
    Sentients();
    static u32 n, old;
    u8 c[INPUTSZ];
    while (NetNextInput(c)) {
        GuestIsHere(*(int*)c);
        // it would make the game ignore all newer ones
        if (*(int*)c - g_time > 300) {
            if (old++ % 100 == 0) Log("a command from before the restart left out");
            continue;
        }
        KeyIs(1, *(u32*)(c + 4) & KEYBIT, *(int*)c);
        *(u32*)(c + 4) &= ~KEYBIT;
        KnownWeapons(c);
        SeenAt(*(int*)c);
        // the mouse has turned while their game started, and on a ride the game sets it back: keep the view they were
        // given
        if (g_first) {
            u32 p = Ps(E1);
            for (int i = 0; i < 3; i++) {
                int d = (short)(PsMouse(p)[i] - ((int*)c)[3 + i]);
                if (g_first == 60 || abs(d) > 2730) PsTurn(p)[i] = (PsTurn(p)[i] + d) & 0xffff;
            }
            g_first--;
        }
        memcpy((void*)(SVCL(1) + 0x2410), c, INPUTSZ);
        CallA(0x4e7ee0, 1);
        Sample(1);
        n++;
    }
    Sample(0);
    Share();
    Hands(0);
    Hands(1);
    Animate();
    Smooth(0);
    Smooth(1); // last: a command writes the player's own angles and place into the body
#ifdef COOP_TEST
    Stick();
#endif
    static u32 k;
    if (++k % 40 == 0) {
        u32 p0 = g_clients, p1 = p0 + GCLSZ;
        Log("players: 1 at %.0f %.0f %.0f  2 at %.0f %.0f %.0f, %u guest inputs", PsOrigin(p0)[0], PsOrigin(p0)[1],
            PsOrigin(p0)[2], PsOrigin(p1)[0], PsOrigin(p1)[1], PsOrigin(p1)[2], n);
    }
}

extern "C" void __cdecl SnapHook(u32 cl) {
    GuestInputs();
    u8 rec = g_recording;
    g_recording = 0;
    CallDI(0x44b180, cl);
    g_recording = rec; // the host's own snapshot is not recorded
    if (!rec || !g_streaming || !NetUp()) return;
    static int f;
    if (!g_joined) {
        f = 0;
        Join(true);
        StartWait();
    } else if (++f == 60)
        Join(false); // again once the mission script has put the host's player at the start
    if (!g_cap.empty()) {
        static u32 h = ~0u;
        bool c = h == g_restarts;
        NetSendReliable(c ? 'C' : 'H', g_cap);
        if (!c) Log("header sent, %u bytes", g_cap.size());
        g_headed = true;
        h = g_restarts;
        g_cap.clear();
    }
    if (Snapshot2()) NetSendFrame(g_frame);
    LogState(g_time, SVCL(1) + 0x2444);
    if (f % 100 == 0) LogTables();
}

extern "C" void SnapEntry(); // edi = client_t
__asm__(".globl _SnapEntry\n"
        "_SnapEntry:\n"
        " pushal\n"
        " pushl %edi\n"
        " call _SnapHook\n"
        " addl $4,%esp\n"
        " popal\n"
        " ret\n");

// The game's own set-up of a player (4e8f40) first resets the AI's paths, which after a load are the ones from the
// save: player 2 is set up without that.
extern "C" u32 __cdecl Connect2(int n);
__asm__(".globl _Connect2\n"
        "_Connect2:\n"
        " pushl %ebx\n"
        " pushl %ebp\n"
        " movl 0xc(%esp),%ebp\n"
        " pushl %esi\n"
        " pushl %edi\n"
        " pushl $0x4e8f4d\n"
        " ret\n");

static void ConnectGuest() {
    Connect2(1);
    ClassName(E1) = 0; // scripts expect one entity of class "player"
    G(u32, SVCL(1) + 0x2440) = E1;
}

static void SpawnGuest() {
    PsConnected(g_clients + GCLSZ) = 2;
    SpawnPlayer(E1);
    ClassName(E1) = 0;
}

static bool g_foreign; // a save made without co-op is running, until the mission starts over

static void __cdecl hConnect(int n) {
    g_tank = 0;
    g_foreign = false;
    ((u32(__cdecl*)(int))0x4e8f40)(n);
    ConnectGuest();
    g_joined = false;
    g_down[0] = g_down[1] = false;
    ClearTags();
    if (g_streaming) HostLink();
    g_together = NetUp();
    Log("both players connected, storage %x", g_clients);
}

static void __cdecl hSpawn(u32 ent) {
    SpawnPlayer(ent);
    SpawnGuest();
    Log("both players spawned");
}

static DWORD g_note;

// A loaded save brings back only player 1's data: player 2 is made again before the first frame.
static void __cdecl hFrame(int a, int b) {
    KeepArgs(false);
    u32 e = E1;
    bool load = g_loaded;
    g_loaded = false;
    if (g_foreign) return;
    // their place is taken by something else, and the world stands still until the mission starts over
    if (load && g_host && InUse(e) && ClassName(e)) {
        Log("a save without player 2");
        g_note = GetTickCount();
        g_foreign = true;
        Cmd((std::string("map ") + MapName()).c_str());
        return;
    }
    if (load) FindKept();
    if (g_host && (load || !Ps(e))) {
        u32 s = Sentient(e);
        Log("save loaded: player 2 in use %d, sentient %x, linked %d", InUse(e), s, InWorld(e));
        if (s) G(u8, s + 0x3e) = 0;
        ConnectGuest();
        SpawnGuest();
        g_joined = false;
        g_together = NetUp();
    }
    ((void(__cdecl*)(int, int))0x4da970)(a, b);
}

// Two clients where the game counts one.
__asm__(".globl _Two1\n"
        "_Two1:\n"
        " movl $2,0x1c6052c\n"
        " ret\n"
        ".globl _Two2\n"
        "_Two2:\n"
        " movl $2,0x1c6050c\n"
        " ret\n"
        ".globl _Two3\n"
        "_Two3:\n"
        " movl $2,0x82242c\n"
        " ret\n");
extern "C" void Two1();
extern "C" void Two2();
extern "C" void Two3();

static void Two(u32 a, void* f) {
    if (G(u16, a) != 0x2d89) {
        Log("site %x differs", a);
        return;
    }
    u8 j[6] = {0xE8, 0, 0, 0, 0, 0x90};
    *(int*)(j + 1) = (int)f - (int)(a + 5);
    Poke(a, j, 6);
}

// The film between two missions, for the guest to play too. The game clears the name as it starts the film.
static void SendFilm() {
    static char film[64];
    static u32 at;
    const char* now = (char*)0x1c60ff4;
    if (*now) {
        snprintf(film, sizeof film, "%s", now);
        at = g_restarts;
    } else if (*film) {
        if (at == g_restarts) {
            NetSendReliable('M', Bytes(film, film + strlen(film)));
            Log("film %s", film);
        }
        *film = 0;
    }
}

// The mission was left, or stopped by an error: player 2 need not look at its last picture.
static void SendEnd() {
    static DWORD left;
    static bool played;
    if (g_connState) {
        left = 0;
        if (g_connState == 4 && g_streaming) played = true;
    } else if (played) {
        DWORD now = GetTickCount();
        if (!left)
            left = now | 1;
        else if ((int)(now - left) > 2000) {
            played = false;
            if (NetUp()) NetSendReliable('E', Bytes(1, 0));
            Log("in the main menu; the game's last error: %.300s", (char*)0x748080);
        }
    }
}

// Records the mission for the guest, after the old mission's stream has ended.
static void Stream() {
    static u32 stopped;
    if (g_recording && stopped != g_restarts) {
        stopped = g_restarts;
        Cmd("stoprecord");
    } else if (!g_recording) {
        g_cap.clear();
        g_streaming = true;
        g_headed = false;
        KeepTexts();
        Cmd("record coop");
        Log("streaming");
    }
}

// The stream ends; a new one begins with a new header.
void HostLink() {
    g_streaming = false;
    g_restarts++;
    g_cap.clear();
}

void HostFrame() {
    HostKey();
    SaveKeys();
    Wait();
    if (g_note && g_connState == 4 && GetTickCount() - g_note > 15000) {
        g_note = 0;
        Say("That checkpoint was made without co-op, so the mission starts from its beginning.");
    }
    if (NetUp()) SendFilm();
    SendEnd();
    if (NetUp() && !g_streaming && g_connState == 4) Stream();
}

void HookHost() {
    u32 st = (u32)VirtualAlloc(0, GCLSZ * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Imm(0x4d9b2c, 0x21ae, 0x435c);
    Imm(0x4d9b31, 0x1c57e00, st);
    Imm(0x4d9b4d, 0x1c57e00, st);
    Two(0x4d9b3f, (void*)Two1);
    Two(0x4d9bc7, (void*)Two2);
    Two(0x4d9be9, (void*)Two3);
    Imm(0x448ecb, CLSZ, CLSZ * 2);
    Imm(0x448ede, CLSZ, CLSZ * 2);
    HookCall(0x448944, (void*)hConnect);
    HookCall(0x447592, (void*)hConnect);
    HookCall(0x4da4ca, (void*)hSpawn);
    HookCall(0x44a8ae, (void*)hFrame);
    for (u32 a : {0x448aff, 0x44a951, 0x44b251}) HookCall(a, (void*)SnapEntry);
}
