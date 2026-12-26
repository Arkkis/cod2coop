// A real second player on the host (COOP_ROLE=host, or d3d9.ini [coop] role=), the host's world shown live on the guest
// (guest). The host builds the guest's own snapshots in the demo format; the guest's demo playback reads them from the
// network (net.h).
#define WIN32_LEAN_AND_MEAN
#include <string>
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <vector>
#include "net.h"
#define G(T, a) (*(T*)(a))
void Log(const char* f, ...);
bool Poke(u32 a, const void* p, int n);
void* Hook(u32 a, void* to, int n, const char* expect);
bool HookCall(u32 site, void* to);
void Cmd(const char* s);

static const int ENT = 0x1b15f00, ENTSZ = 0x1fc, CLSZ = 0xaa08, GCLSZ = 0x86b8, PSSZ = 0x85c0;
#define g_recording G(u8, 0x617dbe)
#define g_demoFile G(int, 0x617e00)
#define g_connState G(int, 0x5d5680)
#define g_demoPlaying G(u8, 0x617dbc)
void CoopIniString(const char* section, const char* key, const char* def, char* out, int size); // core/
#define SVCL(i) (G(u32, 0x825508) + (i) * CLSZ)
bool g_host, g_guest;

// ---- register-argument calls into the game
static void CallA(u32 fn, u32 eax, u32 edx = 0) {
    u32 c = fn;
    __asm__ volatile("call *%%ecx" : "+a"(eax), "+d"(edx), "+c"(c) : : "memory", "cc");
}

static void CallDI(u32 fn, u32 edi) {
    u32 a, d, c = fn;
    __asm__ volatile("call *%%ecx" : "=a"(a), "=d"(d), "+c"(c) : "D"(edi) : "memory", "cc");
}

static void CallSI(u32 fn, void* esi, u32 edx) {
    u32 a, c = fn;
    __asm__ volatile("call *%%ecx" : "=a"(a), "+d"(edx), "+c"(c) : "S"(esi) : "memory", "cc");
}

// ---- host: file writes of the demo code end up here
static Bytes g_cap, g_snap;
static Frame g_frame;
static bool g_inSnap;

bool CoopWrite(const void* p, int n, int h) { // true: taken, nothing goes to disk
    if (!g_host || !h || h != g_demoFile) return false;
    if (g_inSnap)
        g_snap.insert(g_snap.end(), (u8*)p, (u8*)p + n);
    else if (g_recording)
        g_cap.insert(g_cap.end(), (u8*)p, (u8*)p + n);
    return true;
}

static bool g_streaming, g_joined;
static int g_first; // inputs left of the guest's first second

static void CopyModel(u32 to, u32 from) {
    G(u8, to + 0x114) = G(u8, from + 0x114);
    G(u8, to + 0x115) = G(u8, from + 0x115);
    memcpy((void*)(to + 0x1d4), (void*)(from + 0x1d4), 0x16);
    for (int i = 0; i < 7; i++)
        if (u32 s = G(u16, to + 0x1dc + i * 2)) G(u16, G(u32, 0x8aed00) + s * 8 + 2)++;
    CallA(0x4d6110, to);
}

// ---- where the guest stands: beside the host's player, on the same truck or boat when the mission has put the host on
// one
static const u32 E0 = ENT, E1 = ENT + ENTSZ, SOLID = 0x810011;

struct Tr {
    float frac;
    u8 rest[0x7c];

    bool in() const { return rest[0x1e] || rest[0x1f]; }
}; // starts inside something

static void Trace(Tr& r, const float* from, const float* to) {
    static float lo[3] = {-15, -15, 0}, hi[3] = {15, 15, 60};
    memset(&r, 0, sizeof r);
    int was = G(int, E1 + 0xc0);
    G(int, E1 + 0xc0) = 0; // the guest is not in the way
    ((void(__cdecl*)(Tr*, const float*, float*, float*, const float*, int, int))G(u32, 0x5a9190 + 12))(&r, from, lo, hi,
                                                                                                       to, 0, SOLID);
    G(int, E1 + 0xc0) = was;
}

static float NearestActor(const float* o) { // distance to the nearest soldier, at most 60
    float best = 60;
    for (int i = 2; i < G(int, 0x1c6050c); i++) {
        u32 e = ENT + i * ENTSZ;
        if (!G(u8, e + 0xa4) || G(u8, e) != 9 || fabsf(G(float, e + 0xe4) - o[2]) > 70) continue;
        float d = hypotf(G(float, e + 0xdc) - o[0], G(float, e + 0xe0) - o[1]);
        if (d < best) best = d;
    }
    return best;
}

static bool Spot(bool riding,
                 float* out) { // riding: the best place there is; on foot: only free ground the host could walk to
    static const float turn[8] = {0, 45, -45, 90, -90, 135, -135, 180};
    u32 p0 = G(u32, E0 + 0xfc);
    float* h = (float*)(p0 + 0x14);
    float score = -1e9f;
    for (float r = 45; r < (riding ? 50 : 140); r += 40) {
        for (int i = 0; i < 8; i++) {
            float a = (G(float, p0 + 0xc8) + turn[i]) * 0.0174533f;
            float up[3] = {h[0], h[1], h[2] + 18}, o[3] = {h[0] + r * cosf(a), h[1] + r * sinf(a), h[2] + 18};
            Tr t;
            Trace(t, up, o);
            bool clear = !t.in() && t.frac >= 1;
            float dn[3] = {o[0], o[1], o[2] - 78};
            Tr g;
            Trace(g, o, dn);
            bool floor = !g.in() && g.frac < 1;
            float z = floor ? o[2] - 78 * g.frac + 0.25f : h[2] + 4;
            if (riding && fabsf(z - h[2]) > 20) z = h[2] + 4;
            if (!riding && (!clear || !floor)) continue;
            float s = NearestActor(o) - i * 2 + (clear ? 30 : 0) - r * 0.2f;
            if (s > score) {
                score = s;
                out[0] = o[0];
                out[1] = o[1];
                out[2] = z;
            }
        }
    }
    return score > -1e9f;
}

static void Look() {
    u32 p0 = G(u32, E0 + 0xfc), p1 = G(u32, E1 + 0xfc); // the same way as the host
    for (int i = 0; i < 3; i++)
        G(int, p1 + 0x54 + i * 4) =
            ((int)(G(float, p0 + 0xc4 + i * 4) * 65536 / 360) - G(int, p1 + 0x85d0 + i * 4)) & 0xffff;
}

static bool g_place; // the guest still needs a place on foot

static void Place() {
    float o[3];
    g_place = !Spot(false, o);
    if (g_place) memcpy(o, (void*)(G(u32, E0 + 0xfc) + 0x14), 12);
    CallA(0x4e8890, E1, (u32)o);
    static int n;
    if (!g_place || n++ % 100 == 0)
        Log("guest %s at %.0f %.0f %.0f", g_place ? "waits for free ground" : "placed", o[0], o[1], o[2]);
}

static int LinkTo(u32 ent, u32 parent, u32 tag) {
    int r;
    __asm__ volatile("pushl %3\n pushl %2\n call *%4\n addl $8,%%esp"
                     : "=a"(r)
                     : "b"(ent), "S"(parent), "D"(tag), "a"(0x4d6540)
                     : "ecx", "edx", "memory", "cc");
    return r;
}

// Tanks: the guest drives one of their own, the same as the host's.
static u32 g_tank;
static int g_tankFull, g_tankOut;
static void Say(const char* s);

static u32 HostTank() {
    u32 v = G(u32, E0 + 0xf4);
    if (v >= 0x7ff) return 0;
    v = ENT + v * ENTSZ;
    u32 d = G(u32, v + 0x108);
    return d && !(G(u32, d + 0x174) & 2) && G(short, 0x1c7fac0 + G(short, d + 0x170) * 0x270) == 1 ? v : 0;
} // a tank the player steers, not one on a path

static bool TankSpot(u32 tank, float* out) {
    float *o = (float*)(tank + 0xdc), yaw = G(float, tank + 0xec);
    for (float d = 350; d < 1000; d += 150)
        for (float turn : {-90.f, 90.f, -135.f, 135.f, 180.f, -45.f, 45.f}) {
            float a = (yaw + turn) * 0.0174533f, up[3] = {o[0] + d * cosf(a), o[1] + d * sinf(a), o[2] + 200},
                  dn[3] = {up[0], up[1], o[2] - 300};
            Tr t;
            Trace(t, up, dn);
            if (t.in() || t.frac >= 1) continue;
            float z = up[2] - 500 * t.frac;
            if (fabsf(z - o[2]) > 120) continue;
            bool free = true;
            for (int i = 2; i < G(int, 0x1c6050c) && free; i++) {
                u32 e = ENT + i * ENTSZ;
                if (G(u8, e + 0xa4) && G(u32, e + 0x108) &&
                    hypotf(G(float, e + 0xdc) - up[0], G(float, e + 0xe0) - up[1]) < 300)
                    free = false;
            }
            if (free) {
                out[0] = up[0];
                out[1] = up[1];
                out[2] = z + 8;
                return true;
            }
        }
    return false;
}

static const char* Str(u32 id);

static u8 FullModel(u8 m) { // the player's tank has a model for looking out of it, without the gun; the other player
                            // should see the whole tank
    std::string n = Str(G(u16, 0x81545a + m * 2));
    size_t at = n.find("_viewmodel");
    if (at == n.npos) return m;
    n.erase(at, 10);
    for (int i = 1; i < 256; i++)
        if (G(u16, 0x81545a + i * 2) && n == Str(G(u16, 0x81545a + i * 2))) return i;
    return m;
}

static void UseVehicle(u32 v, u32 player) {
    ((void(__cdecl*)(u32, u32, u32))0x512f00)(v, player, player);
} // gets in, or out

static void LeaveTank() {
    if (!g_tank) return;
    if (G(u32, E1 + 0xf4) != 0x7ff) UseVehicle(g_tank, E1);
    ((void(__cdecl*)(u32))0x4ef570)((g_tank - ENT) / ENTSZ);
    g_tank = 0;
    Log("the guest's tank is gone");
}

static bool Tank() { // each server frame; true: the guest is in a tank of their own
    static int retry;
    int now = G(int, 0x1c60534);
    u32 t = HostTank();
    if (now < retry - 5000) retry = 0;
    if (!t) {
        if (g_tank) {
            LeaveTank();
            g_place = true;
        }
        return false;
    }
    if (!g_tank) {
        float o[3];
        if (now < retry) return false;
        retry = now + 1000;
        if (!TankSpot(t, o)) {
            Log("no room for a second tank");
            return false;
        }
        if (G(u32, E1 + 0x1c8)) CallA(0x4d6720, E1);
        u32 v = ((u32(__cdecl*)())0x4d7a30)();
        G(u8, v + 0x114) = FullModel(G(u8, t + 0x114));
        memcpy((void*)(v + 0xdc), o, 12);
        memcpy((void*)(v + 0xe8), (void*)(t + 0xe8), 12);
        ((void(__cdecl*)(u32, const char*, int))0x511af0)(
            v, (const char*)(0x1c7fa80 + G(short, G(u32, t + 0x108) + 0x170) * 0x270), 0);
        g_tankFull = G(int, t + 0x13c);
        if (g_tankFull < 3000) g_tankFull = 3000;
        G(int, v + 0x13c) = g_tankFull;
        g_tankOut = 0;
        g_tank = v;
        g_place = false;
        G(u32, G(u32, E1 + 0xfc) + 0x7c) &= ~0x60000;
        G(u32, E1 + 0xf4) = 0x7ff; /* copied from the host on joining */
        UseVehicle(v, E1);
        Look();
        Log("the guest's own %s, entity %d at %.0f %.0f %.0f, health %d",
            (char*)(0x1c7fa80 + G(short, G(u32, t + 0x108) + 0x170) * 0x270), (v - ENT) / ENTSZ, o[0], o[1], o[2],
            g_tankFull);
        return true;
    }
    int& h = G(int, g_tank + 0x13c);
    static int was, hurt;
    if (h < was) {
        hurt = now;
        Log("the guest's tank is hit, health %d", h - g_tankFull + 2000);
    }
    if (now < hurt) hurt = now;
    if (!g_tankOut && h < g_tankFull - 2000) {
        g_tankOut = now + 15000;
        Say("Player 2's tank is knocked out for 15 seconds.");
    }
    if (g_tankOut) {
        h = g_tankFull;
        if (now > g_tankOut || g_tankOut - now > 15000) {
            g_tankOut = 0;
            Say("Player 2's tank is running again.");
        }
    } else if (h < g_tankFull && now - hurt > 8000)
        h = g_tankFull;
    was = h;
    return true;
}

static float g_seat[3]; // the guest's place on the ride, along the axes of the point the host is attached to

static void RideAxis(u32 ent, float* m) {
    __asm__ volatile("pushl %1\n call *%2\n addl $4,%%esp"
                     : "+a"(ent)
                     : "S"(m), "D"(0x4d6ad0)
                     : "ecx", "edx", "memory", "cc");
} // three axes, then the place

// A player can still be marked as being on a machine gun that has no user any more, or that the friend took over. The
// game then puts "the gun's user" beside it, which is nobody, and crashes. Only a gun that this player really has goes
// on to the game.
extern "C" u32 __cdecl GunIsMine(u32 ent, u32 gun) {
    if (G(int, gun + 0xf4) == (int)G(u16, ent + 8)) return 1;
    u32 ps = G(u32, ent + 0xfc);
    G(u32, ps + 0x7c) &= ~0x300u;
    G(u32, ps + 0x564) = 0;
    G(u32, ps + 0x568) = 0x7ff;
    G(u8, ent + 0x112) = 0;
    Log("player %d let go of machine gun %d, its user is %d", G(u16, ent + 8) + 1, G(u16, gun + 8), G(int, gun + 0xf4));
    return 0;
}

extern "C" void hGun();
__asm__(".globl _hGun\n_hGun:\n pushl %eax\n pushl %eax\n pushl %esi\n call _GunIsMine\n addl $8,%esp\n testl "
        "%eax,%eax\n popl %eax\n je 1f\n movl $0x51b5c0,%ecx\n jmp *%ecx\n1: ret\n");

static void __cdecl hRide(u32 ent) { // the game puts an attached player exactly on the point
    ((void(__cdecl*)(u32))0x4d6ec0)(ent);
    if (ent != E1 || g_tank) return;
    float m[12];
    RideAxis(ent, m);
    for (int i = 0; i < 3; i++) {
        float d = m[i] * g_seat[0] + m[3 + i] * g_seat[1] + m[6 + i] * g_seat[2];
        G(float, ent + 0x20 + i * 4) += d;
        G(float, ent + 0xdc + i * 4) += d;
    }
}

static void Follow() { // each server frame
    if (Tank()) return;
    u32 p0 = G(u32, E0 + 0xfc), p1 = G(u32, E1 + 0xfc), l0 = G(u32, E0 + 0x1c8), l1 = G(u32, E1 + 0x1c8);
    static float last[3];
    float* h = (float*)(p0 + 0x14);
    bool jump = hypotf(h[0] - last[0], h[1] - last[1]) + fabsf(h[2] - last[2]) > 250;
    memcpy(last, h, 12);
    if (l0) {
        static u32 failed;
        if ((!l1 || G(u32, l1) != G(u32, l0) || G(u16, l1 + 8) != G(u16, l0 + 8)) && failed != G(u32, l0)) {
            float o[3];
            Spot(true, o);
            CallA(0x4e8890, E1, (u32)o);
            if (!l1) Look();
            g_place = false;
            G(float, p1 + 0x8694) = G(float, p0 + 0x8694);
            G(u8, p1 + 0x8698) = G(u8, p0 + 0x8698);
            G(u32, p1 + 0xc) = (G(u32, p1 + 0xc) & 0xefffffff) | (G(u32, p0 + 0xc) & 0x10000000);
            u32 par = G(u32, l0);
            if (LinkTo(E1, par, G(u16, l0 + 8))) {
                ((void(__cdecl*)(u32, int))0x4d6ca0)(E1, 0);
                failed = 0;
                float m[12];
                RideAxis(E1, m);
                for (int i = 0; i < 3; i++)
                    g_seat[i] = m[i * 3] * (o[0] - h[0]) + m[i * 3 + 1] * (o[1] - h[1]) + m[i * 3 + 2] * (o[2] - h[2]);
            } else
                failed = par;
            Log("guest %s entity %d, beside the host by %.0f %.0f %.0f", failed ? "cannot ride" : "rides",
                (par - ENT) / ENTSZ, o[0] - h[0], o[1] - h[1], o[2] - h[2]);
        }
        return;
    }
    if (l1) {
        CallA(0x4d6720, E1);
        G(u32, p1 + 0xc) &= 0xefffffff;
        Log("the host got off");
        Place();
        Look();
    } else if (jump) {
        Place();
        Look();
    } // the mission moved the host
    else if (g_place)
        Place();
}

// ---- down and up again: a player who would die lies down until the other one helps; both down: the mission fails as
// in the game
static bool g_down[2];
static int g_help[2], g_maxHealth[2];
static u32 g_restarts;
typedef void(__cdecl* Die)(u32, u32, u32, int, int, int, float*, int);
static Die oDie;

static void Tell(const char* s) {
    u32 f = 0x44a3b0;
    __asm__ volatile("pushl %1\n pushl %2\n xorl %%ecx,%%ecx\n call *%0\n addl $8,%%esp"
                     : "+a"(f)
                     : "S"(s), "D"("%s")
                     : "ecx", "edx", "memory", "cc");
}

static void Say(const char* s) { // on both screens: the guest's game gets the host's messages with the stream
    char b[300];
    snprintf(b, sizeof b, "gm \"\x15%s\"", s);
    Tell(b);
    Log("say: %s", s);
}

static void Up(int n, int health) {
    u32 e = ENT + n * ENTSZ;
    g_down[n] = false;
    g_help[n] = 0;
    G(u32, e + 0x128) &= ~0x25u;
    G(int, e + 0x13c) = health;
}

static void __cdecl hDie(u32 e, u32 by, u32 who, int dmg, int mod, int weap, float* dir, int loc) {
    int n = e == E0 ? 0 : 1;
    if (n && (!g_joined || !NetUp())) {
        G(int, e + 0x13c) = 100;
        return;
    } /* nobody is playing them */
    if (!g_joined || !NetUp()) {
        oDie(e, by, who, dmg, mod, weap, dir, loc);
        return;
    }
    if (g_down[!n] || g_tank) {
        Log("both down");
        g_down[0] = g_down[1] = true;
        Up(0, 0);
        Up(1, 1);
        G(u32, E1 + 0x128) |= 5;
        oDie(E0, E0, E0, 100000, 12, 0, 0, 0);
        return;
    }
    g_down[n] = true;
    g_help[n] = 0;
    G(int, e + 0x13c) = 1;
    G(u32, e + 0x128) = (G(u32, e + 0x128) & ~0x20u) | 5; // no more damage, no target for the enemy
    Say(n ? "Player 2 is down. Hold USE beside them to help." : "Player 1 is down. Hold USE beside them to help.");
}

void CoopKill(int n) {
    if (n == 2) {
        if (g_tank) G(int, g_tank + 0x13c) -= 2500;
        return;
    } /* the guest's tank takes hits */
    u32 e = ENT + n * ENTSZ;
    G(int, e + 0x13c) = 0;
    hDie(e, e, e, 100, 0, 0, 0, 0);
} // cmd.txt, for tests

void CoopHurt(int n, int health) {
    G(int, ENT + n * ENTSZ + 0x13c) = health;
} // cmd.txt, for tests

void CoopWin(const char* next) {
    snprintf((char*)0x1c57d88, 64, "%s", next);
    G(int, 0x1c60fe4) = 1;
    G(int, 0x1c60fe8) = 0;
    G(int, 0x1c60fec) = 0;
    G(int, 0x1c60fe0) = 1;
} // cmd.txt: as if the mission had been won

static int g_red, g_redEnd; // since when player 2 is badly hurt, and when that ended

static u32 Dvar(const char* n) {
    return ((u32(__cdecl*)(const char*))0x431260)(n);
}

static int DvarNum(const char* n, int none) {
    u32 v = Dvar(n);
    if (!v) return none;
    int i = G(int, v + 8);
    return i < 0x10000 ? i : atoi((char*)i);
} // the value itself, or a text when a script made it

static int Skill() {
    return DvarNum("g_gameskill", 1);
}

static void Blur(float v, int ms) {
    char b[48];
    snprintf(b, sizeof b, "scr_blu2 0 %f 0 1", v);
    Tell(b);
    snprintf(b, sizeof b, "scr_blu2 %d 0.0 0 1", ms);
    Tell(b);
}

static void __cdecl
BlurHook(const char*,
         const char* s) { // a hit on the host blurs only the host's screen; what the mission blurs is for both
    char b[64];
    snprintf(b, sizeof b, "%s", s);
    Tell(b);
    int ms = 0;
    float v = 0;
    if (sscanf(b, "scr_blur %d %f", &ms, &v) == 2 && !(ms == 0 && (v == 3 || v == 2.5f))) {
        b[7] = '2';
        Tell(b);
    }
}

static void Sound(const char* alias) {
    char b[16];
    snprintf(b, sizeof b, "l2 %d", (u16)((u32(__cdecl*)(const char*))0x4d5b70)(alias));
    Tell(b);
} // only the guest hears it

static int g_safe; // until when bullets miss player 2, as they miss player 1 after a hit
typedef void(__cdecl* Damage)(u32, u32, u32, float*, float*, int, int, int, int);
static Damage oDamaged;

static void __cdecl hDamaged(u32 e, u32 by, u32 who, float* dir, float* at, int dmg, int flags, int mod, int weap) {
    if (e == E1 && G(int, 0x1c60534) < g_safe && (mod == 1 || mod == 2 || mod == 8)) return;
    oDamaged(e, by, who, dir, at, dmg, flags, mod, weap);
}

static void Downed() { // each server frame
    static int last, hurt, was;
    int now = G(int, 0x1c60534), dt = now - last;
    if (dt < 0 || dt > 1000) dt = 0;
    last = now;
    for (int n = 0; n < 2; n++) {
        u32 e = ENT + n * ENTSZ, p = G(u32, e + 0xfc), q = G(u32, ENT + !n * ENTSZ + 0xfc);
        if (!g_down[n]) continue;
        G(int, e + 0x13c) = 1;
        float d = 0;
        for (int i = 0; i < 3; i++) {
            float x = G(float, p + 0x14 + i * 4) - G(float, q + 0x14 + i * 4);
            d += x * x;
        }
        g_help[n] = !g_down[!n] && d < 90 * 90 && (G(u32, q + 0x85c8) & 0x28) ? g_help[n] + dt
                    : !g_down[!n] && G(u32, E0 + 0x1c8) && G(u32, E1 + 0x1c8)
                        ? g_help[n] + dt / 3
                        : 0; // on a ride nobody can get to the other, so it passes by itself
        if (g_help[n] >= 3000) {
            Up(n, g_maxHealth[n] / 2);
            Say(n ? "Player 2 is back up." : "Player 1 is back up.");
        }
    }
    int h = G(int, E1 + 0x13c), top = g_maxHealth[1], skill = Skill();
    static int kept, breath;
    static bool fresh;
    if (now < hurt) {
        hurt = now;
        g_red = 0;
    }
    if (now < breath - 2000 || now < g_safe - 5000) breath = g_safe = 0;
    if (h > was) was = h;
    if (h >= top) {
        kept = top;
        fresh = false;
    }
    // the mission's scripts look after player 1 only: the same rules for player 2
    bool red = g_down[1] || (h > 0 && h <= top * (skill > 1 ? 0.35f : skill ? 0.28f : 0.01f));
    bool deep = g_red && !g_redEnd;
    static int step;
    if (h < was) {
        hurt = now;
        if (!red || deep) Blur(2.5f, 800);
    }
    if (red && !deep) {
        deep = true;
        g_red = now;
        g_redEnd = 0;
        fresh = true;
        Blur(3, 2000);
    }
    if (h < was && !g_down[1] && kept - h > (skill == 1 ? top * 0.18f : 0) && now >= g_safe) {
        static const int kFull[4] = {2600, 2200, 1300, 0}, kShort[4] = {2500, 1750, 400, 0};
        g_safe = now + (fresh ? kFull : kShort)[skill & 3];
        fresh = false;
        kept = h;
    }
    if (red && now >= breath) {
        Sound("breathing_hurt");
        breath = now + 300 + rand() % 800;
    }
    if (G(int, E0 + 0x13c) > 5000 && !g_down[1] && h < top)
        G(int, E1 + 0x13c) = h = top; // the mission lets nothing happen to player 1 for now
    if (!g_down[1] && h > 0 && h < top) {
        if (!deep) {
            if (now - hurt >= (skill > 1 ? 1200 : skill ? 2000 : 3000)) h = top;
        } else if (now - hurt > (skill ? 3000 : 4500) && now - step >= 50) {
            h = std::min(top, h + std::max(1, top / 10));
            step = now;
        }
        G(int, E1 + 0x13c) = h;
    }
    if (deep && !g_down[1] && h >= top) {
        g_redEnd = now;
        Sound("breathing_better");
    }
    was = h;
}

struct Hud {
    int type;
    float x, y, z, scale;
    int font, align, screen;
    u8 color[4], from[4];
    int fadeAt, fadeFor, label, w, h, material, rest[13], text, sort[2];
};

static_assert(sizeof(Hud) == 0x80, "Hud");

static int Named(int first, int most, const char* s) {
    for (int i = 1; i < most; i++) {
        u32 t = G(u16, 0x815420 + (first + i) * 2);
        if (!t) break;
        if (!_stricmp((char*)(G(u32, 0x8aed00) + t * 8 + 4), s)) return i;
    }
    return -1;
} // the number of a material or a text

static void
HurtScreen(Hud* list) { // the red edges and the warning are the host's; the guest gets them for their own health
    static const int kFor[4] = {150, 160, 240, 250}, kFade[4] = {100, 160, 240, 1};
    static const u8 kTo[5] = {153, 255, 217, 153, 153}; // the beat of the game's own script
    int now = G(int, 0x1c60534), material = Named(0x6ed, 0x80, "overlay_low_health"),
        text = Named(0x4ed, 0x200, "GAME_GET_TO_COVER"), n = 0;
    bool show = text > 0 && g_red && !g_redEnd && !g_down[1] && DvarNum("takeCoverWarnings", 0) > 5 && Skill() < 3;
    for (int i = 0; i < 0x100 && list[i].type; i++)
        if (!(list[i].type == 1 && list[i].text == text)) {
            if (n != i) list[n] = list[i];
            n++;
        }
    for (int i = n; i < 0x100 && list[i].type; i++) memset(&list[i], 0, sizeof(Hud));
    u8 from = 0, to = 0;
    int at = 0, len = 0;
    if (g_red && !g_redEnd) {
        int t = (now - g_red) % 800, k = 0;
        at = now - t;
        while (t >= kFor[k]) {
            t -= kFor[k];
            at += kFor[k++];
        }
        from = now - g_red < 150 ? 0 : kTo[k];
        to = kTo[k + 1];
        len = kFade[k];
    } else if (g_redEnd && now - g_redEnd < 500) {
        from = 153;
        at = g_redEnd;
        len = 500;
    }
    for (int i = 0; i < n; i++)
        if (list[i].type == 3 && list[i].material == material) {
            list[i].from[3] = from;
            list[i].color[3] = to;
            list[i].fadeAt = at;
            list[i].fadeFor = len;
        }
    if (show && n < 0xff) {
        Hud& h = list[n];
        memset(&h, 0, sizeof h);
        h.type = 1;
        h.y = -40;
        h.scale = 2;
        h.align = 6;
        h.screen = 0x12;
        h.color[0] = h.from[0] = 255;
        h.color[1] = h.color[2] = h.from[1] = h.from[2] = 230;
        h.color[3] = to;
        h.from[3] = from;
        h.fadeAt = at;
        h.fadeFor = len;
        h.text = text;
    }
}

extern "C" void __cdecl CmdHook(u32 e) { // a player's command, just before the game uses it
    int n = (e - ENT) / ENTSZ;
    if (n > 1 || !(g_down[n] || (n && g_tank && g_tankOut))) return;
    u32 c = G(u32, e + 0xfc) + 0x85c4;
    G(u32, c + 4) = 0x100;
    G(u32, c + 0x18) = 0;
} // lying, no walking, no shooting

extern "C" void CmdEntry();
__asm__(".globl _CmdEntry\n_CmdEntry:\n pushal\n pushl %eax\n call _CmdHook\n addl $4,%esp\n popal\n pushl $0x4e7bc0\n "
        "ret\n");
// Weapons. The game tells only player 1 which weapon to take in hand ("sw", "offhand"); the guest listens to names of
// its own instead.
extern "C" {
u32 oSelect, oOffhand;
void SelectEntry();
void OffhandEntry();

void __cdecl SelectHook(int w, int offhand) {
    char b[32];
    snprintf(b, sizeof b, offhand ? "offhan2 %d" : "s2 %d", w);
    Tell(b);
}
}
__asm__(".globl _SelectEntry\n_SelectEntry:\n cmpl $1,%esi\n je 1f\n jmp *_oSelect\n1: pushal\n pushl $0\n pushl "
        "%eax\n call _SelectHook\n addl $8,%esp\n popal\n ret\n"
        ".globl _OffhandEntry\n_OffhandEntry:\n cmpl $1,%esi\n je 1f\n jmp *_oOffhand\n1: pushal\n pushl $1\n pushl "
        "%eax\n call _SelectHook\n addl $8,%esp\n popal\n ret\n");
// What a mission script does to "the player" (weapons, ammunition, stances) is done to both.
static const char* const kBoth[] = {
    "giveweapon",          "takeweapon",        "takeallweapons",        "switchtoweapon",
    "switchtooffhand",     "givestartammo",     "givemaxammo",           "setplayerangles",
    "setviewmodel",        "allowstand",        "allowcrouch",           "allowprone",
    "allowleanleft",       "allowleanright",    "freezecontrols",        "setautopickup",
    "setweaponslotweapon", "setweaponslotammo", "setweaponslotclipammo", "setweaponclipammo",
    "enablehealthshield",  "setorigin"};
static const int NBOTH = sizeof kBoth / sizeof *kBoth;
typedef void(__cdecl* Method)(u32);
static Method g_method[NBOTH];

static void KeepArgs(bool on) {
    static u8 was = G(u8, 0x468f60);
    u8 b = on ? 0xc3 : was;
    if (G(u8, 0x468f60) != b) Poke(0x468f60, &b, 1);
} // a method that returns something throws its arguments away: not before the second player has had them

template <int I>
static void __cdecl Both(u32 ref) {
    if (!ref && g_joined) { // entity 0 = player 1
        if (I == NBOTH - 1)
            g_place = true; // moved by the script: the guest is put beside the host
        else {
            u32 top = G(u32, 0xa01890), out = G(u32, 0xa01898);
            KeepArgs(true);
            g_method[I](1);
            KeepArgs(false);
            G(u32, 0xa01890) = top;
            G(u32, 0xa01898) = out;
        }
    } // the guest first; its result is dropped
    g_method[I](ref);
}

template <int I>
static void HookBoth() {
    if constexpr (I < NBOTH) {
        int k = 0;
        while (k < 52 && strcmp(G(char*, 0x570908 + k * 12), kBoth[I])) k++;
        if (k == 52)
            Log("no script method %s", kBoth[I]);
        else {
            u32 to = (u32)Both<I>;
            g_method[I] = G(Method, 0x57090c + k * 12);
            Poke(0x57090c + k * 12, &to, 4);
        }
        HookBoth<I + 1>();
    }
}

// The scripts know one player, level.player. In their comparisons the guest is that player too, and a field the guest
// does not have is read from player 1.
static int PlayerOf(u32 id) {
    u32 o = 0x8bee80 + id * 16, k = G(u32, o + 8);
    return (k & 0x1f) == 0x15 && !(k >> 8) && G(u16, o + 6) < 2 ? G(u16, o + 6) : -1;
} // a script object: which player, or -1

static int EntOf(u32 id) {
    u32 o = 0x8bee80 + id * 16, k = G(u32, o + 8);
    return (k & 0x1f) == 0x15 && !(k >> 8) ? G(u16, o + 6) : -1;
}

static int TankNo() {
    return g_tank ? (g_tank - ENT) / ENTSZ : -2;
} // to the scripts the guest's tank is level.playervehicle too

static u32 Where() {
    return *G(u32*, 0xa0188c);
} // the place in the script that called the engine

static int g_meant, g_meantAt;
static u32 g_meantIn;

static void Meant(int n, u32 in = Where()) {
    g_meant = n;
    g_meantAt = G(int, 0x1c60534);
    g_meantIn = in;
} // whom the script's last test of "the player" was true for

extern "C" {
u32 g_same;

void __cdecl SamePlayer(u32* l, u32* r, u32 frame, u32 from) {
    g_same = 0;
    if (l[1] != 1 || r[1] != 1) return;
    if (g_tank) {
        int a = EntOf(l[0]), b = EntOf(r[0]), h = G(int, E0 + 0xf4), t = TankNo();
        if ((a == t && b == h) || (a == h && b == t)) {
            g_same = 1;
            return;
        }
    }
    int a = PlayerOf(l[0]), b = PlayerOf(r[0]);
    if (a < 0 || b < 0) return;
    g_same = a + b == 1;
    if (from == 0x46add5 || from == 0x46adec) Meant(a + b > 0, G(u32, frame + 0x6c));
}

static u32 ObjectOf(u32 n) {
    u32 a = 0, f = 0x467450;
    __asm__ volatile("pushl %2\n call *%1\n addl $4,%%esp"
                     : "+a"(a), "+r"(f), "+r"(n)
                     :
                     : "ecx", "edx", "memory", "cc");
    return a;
}

u32 __cdecl OtherPlayer(u32 id) {
    return PlayerOf(id) == 1                                              ? ObjectOf(0)
           : g_tank && EntOf(id) == TankNo() && G(u32, E0 + 0xf4) < 0x7ff ? ObjectOf(G(u32, E0 + 0xf4))
                                                                          : 0;
}

void EqualEntry();
void FieldEntry();
}
__asm__(".globl _EqualEntry\n_EqualEntry:\n pushl %ecx\n pushal\n pushl 36(%esp)\n pushl %ebp\n pushl %eax\n pushl "
        "%ecx\n call _SamePlayer\n addl $16,%esp\n popal\n pushl _g_same\n movl $0x466710,%edx\n call *%edx\n popl "
        "%edx\n popl %ecx\n testl %edx,%edx\n je 1f\n movl $1,(%ecx)\n1: ret\n"
        ".globl _FieldEntry\n_FieldEntry:\n pushl %ebx\n pushl %eax\n movl $0x4652d0,%ecx\n call *%ecx\n testl "
        "%edx,%edx\n jne 1f\n pushl %eax\n pushl %ebx\n call _OtherPlayer\n addl $4,%esp\n popl %ecx\n xorl "
        "%edx,%edx\n testl %eax,%eax\n movl %eax,%ebx\n movl %ecx,%eax\n je 1f\n"
        " movl (%esp),%eax\n movl $0x4652d0,%ecx\n call *%ecx\n1: leal 4(%esp),%esp\n popl %ebx\n ret\n");

// Tests of "the player" in the scripts: either player will do.
static bool Second() {
    return g_joined && !g_down[1];
}

static float Apart(const float* a, const float* b) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

static int First(Method m, u32 ref) {
    u32 top = G(u32, 0xa01890), out = G(u32, 0xa01898);
    KeepArgs(true);
    m(ref);
    KeepArgs(false);
    int v = G(int, G(u32, 0xa01890));
    G(u32, 0xa01890) = top;
    G(u32, 0xa01898) = out;
    return v;
} // the answer for the guest, with the arguments kept

static void Yes() {
    G(int, G(u32, 0xa01890)) = 1;
}

typedef void(__cdecl* Function)();
static Function oDistance[2];
static Method oTouching, oUse, oBusy[3], oDamage, oGoal, oShock, oSee;

template <int I>
static void __cdecl hDistance() { // to the nearer player
    u32 top = G(u32, 0xa01890);
    float near2 = -1;
    const float *a, *b, *me = (float*)(ENT + 0xdc), *guest = (float*)(E1 + 0xdc);
    if (Second() && G(u32, top + 4) == 4 && G(u32, top - 4) == 4) {
        a = G(float*, top);
        b = G(float*, top - 8);
        bool x = !memcmp(a, me, 12), y = !memcmp(b, me, 12);
        if (x != y) {
            const float* o = x ? b : a;
            float d = Apart(o, guest);
            Meant(d < Apart(o, me));
            if (g_meant) near2 = d;
        }
    }
    oDistance[I]();
    if (near2 >= 0) G(float, G(u32, 0xa01890)) = I ? near2 : sqrtf(near2);
}

static bool Swapped(Method m, u32 ref) {
    u32 arg = G(u32, 0xa01890), was = G(u32, arg);
    if (!Second() || G(u32, arg + 4) != 1 || PlayerOf(was)) return false;
    G(u32, arg) = ObjectOf(1);
    bool yes = First(m, ref);
    G(u32, arg) = was;
    return yes;
} // asked about the player: the answer for the guest

static const char* MapName();

static void __cdecl hTouching(u32 ref) {
    u32 arg = G(u32, 0xa01890);
    bool mine = !ref || (G(u32, arg + 4) == 1 && !PlayerOf(G(u32, arg))),
         second = ref ? Swapped(oTouching, ref) : Second() && First(oTouching, 1);
    bool bunker = false;
    if (!ref && G(u32, arg + 4) == 1 && !strcmp(MapName(), "decoytrenches")) {
        int t = EntOf(G(u32, arg));
        u32 id = t >= 0 && t < 2046 ? G(u16, ENT + t * ENTSZ + 0x120) : 0;
        const char* s = id ? (const char*)(G(u32, 0x8aed00) + 4 + id * 8) : "";
        bunker = !strncmp(s, "trigger_bunker0", 15) && strstr(s, "kill");
    }
    oTouching(ref);
    if (bunker) { // whoever is in the bunker when it blows up goes down; the script would kill player 1 and never count
                  // the bunker
        bool in[2] = {G(int, G(u32, 0xa01890)) != 0, second};
        G(int, G(u32, 0xa01890)) = 0;
        for (int n = 0; n < 2; n++)
            if (in[n] && !g_down[n] && !(G(u32, ENT + n * ENTSZ + 0x128) & 1))
                hDie(ENT + n * ENTSZ, ENT, ENT, 100000, 12, 0, 0, 0);
        return;
    }
    if (!mine) return;
    bool first = G(int, G(u32, 0xa01890));
    if (first || second) Meant(!first);
    if (second) Yes();
}

static void __cdecl hSee(u32 ref) {
    bool second = Swapped(oSee, ref);
    oSee(ref);
    if (second) Yes();
}

static void __cdecl hUse(u32 ref) {
    bool second = !ref && Second() && First(oUse, 1);
    oUse(ref);
    if (second) Yes();
}

template <int I>
static void __cdecl hBusy(u32 ref) { // only checkpoints ask this: they wait until both players are ready and together
    bool busy = !ref && g_joined &&
                (g_down[0] || g_down[1] || Apart((float*)(ENT + 0xdc), (float*)(E1 + 0xdc)) > 2000.f * 2000.f ||
                 First(oBusy[I], 1));
    oBusy[I](ref);
    if (busy) Yes();
}

static void __cdecl hDamage(u32 ref) { // the script hurts the player its last test was about
    if (ref || !Second() || !g_meant || g_meantAt != G(int, 0x1c60534) || Where() - g_meantIn > 400) {
        oDamage(ref);
        return;
    }
    int &h = G(int, E1 + 0x13c), h0 = G(int, ENT + 0x13c);
    u32 top = G(u32, 0xa01890);
    float n = G(u32, top + 4) == 6 ? (float)G(int, top) : G(float, top);
    if (h0 > 0 && n >= h0) h = 1; // meant to kill: the scripts count from player 1's health
    oDamage(1);
}

static void __cdecl hGoal(u32 ref) { // an enemy sent after the player goes for the nearer one
    oGoal(ref);
    if (ref >> 16 || !Second()) return;
    u32 e = ENT + ref * ENTSZ, act = G(u32, e + 0x100), s = G(u32, e + 0x104), s0 = G(u32, ENT + 0x104);
    if (act && s && s0 && G(u32, act + 0x77c) == ENT && G(int, s + 4) != G(int, s0 + 4) &&
        Apart((float*)(e + 0xdc), (float*)(E1 + 0xdc)) < Apart((float*)(e + 0xdc), (float*)(ENT + 0xdc)))
        G(u32, act + 0x77c) = E1;
}

// 32 dropped weapons at most: the game takes away the one furthest from player 1, which could be the very one a player
// is picking up (freed twice, player 1's script object goes with it)
static u32 g_taking;

static int __cdecl TakeWeapon(u32 item, u32 who, u32 event, u32 touch) {
    g_taking = item;
    int r = ((int(__cdecl*)(u32, u32, u32, u32))0x521170)(item, who, event, touch);
    g_taking = 0;
    return r;
}

static int __cdecl WeaponSlot() {
    int out = 0;
    float most = -1;
    u32* list = (u32*)0x1c60f60;
    for (int i = 0; i < 32; i++) {
        if (!list[i]) return i;
        if (list[i] == g_taking) continue;
        float* at = (float*)(list[i] + 0xdc);
        float d = Apart(at, (float*)(ENT + 0xdc));
        if (Second()) d = std::min(d, Apart(at, (float*)(E1 + 0xdc)));
        if (d > most) {
            most = d;
            out = i;
        }
    }
    ((void(__cdecl*)(u32))0x4d7c30)(list[out]);
    list[out] = 0;
    return out;
}

static void __cdecl hShock(u32 ref) {
    if (!ref && Second() && Apart((float*)(ENT + 0xdc), (float*)(E1 + 0xdc)) < 600.f * 600.f) First(oShock, 1);
    oShock(ref);
} // a blast stuns both when they are close

static Method oUseBy;

static void __cdecl hUseBy(u32 ref) { // the script takes the player off a gun, or puts them on its replacement: that is
                                      // the one of the two who used it
    static int rode = -1000;
    int now = G(int, 0x1c60534);
    u32 arg = G(u32, 0xa01890), was = G(u32, arg);
    if (ref < 0x10000 && g_joined && G(u32, arg + 4) == 1 && !PlayerOf(was)) {
        bool on = G(u32, E1 + 0xf4) == ref,
             swap = !on && rode == now && G(u32, E1 + 0xf4) == 0x7ff && G(u32, ENT + ref * ENTSZ + 0xf4) == 0x7ff;
        rode = on ? now : -1000;
        if (on || swap) {
            u32 id = ObjectOf(1);
            G(u16, 0x8bee84 + id * 16)++;
            G(u32, arg) = id;
            ((void(__cdecl*)(u32))0x464ea0)(was);
        }
    } // the engine lets go of the argument itself, so it must be counted
    oUseBy(ref);
}

extern "C" void SeatEntry();
__asm__(
    ".globl _SeatEntry\n_SeatEntry:\n cmpl $0x7ff, 0xf4(%edi)\n jne 1f\n pushl $0x511610\n1: ret\n"); // a gun or
                                                                                                      // vehicle that
                                                                                                      // the other
                                                                                                      // player is on:
                                                                                                      // nothing
                                                                                                      // happens, where
                                                                                                      // the game would
                                                                                                      // stop with an
                                                                                                      // error
extern "C" {
void ChainEntry();

void __cdecl ChainFor(u32 s) { // friends follow a player who has not crossed the start of their path yet (the other one
                               // did): the game would stop with an error
    u32 a = G(u32, ENT + 0x104), b = G(u32, E1 + 0x104), o = s == a ? b : a,
        best = o && Second() ? G(u32, o + 0x30) : 0, e = G(u32, s);
    float far_ = 1e12f;
    if (!best)
        for (int i = 0, n = G(int, 0x1c8da08); i < n; i++) {
            u32 node = G(u32, 0x1c8da04) + G(u16, G(u32, 0x1c8da0c) + i * 2) * 0x78;
            float d = Apart((float*)(e + 0xdc), (float*)(node + 0x14));
            if (d < far_) {
                far_ = d;
                best = node;
            }
        }
    G(u32, s + 0x30) = best;
}
}
__asm__(".globl _ChainEntry\n_ChainEntry:\n cmpl $0, 0x30(%eax)\n jne 1f\n pushl %eax\n pushl %eax\n call _ChainFor\n "
        "addl $4, %esp\n popl %eax\n cmpl $0, 0x30(%eax)\n jne 1f\n ret $8\n1: pushl $0x506250\n ret\n");

static void Script(u32 at, const char* name, void* to, void* old) {
    if (G(u32, at) < 0x560000 || G(u32, at) > 0x640000 || strcmp(G(char*, at), name)) {
        Log("script function %s is not at %x", name, at);
        return;
    }
    *(u32*)old = G(u32, at + 4);
    Poke(at + 4, &to, 4);
}

static const char* Str(u32 id) {
    return id ? (const char*)(G(u32, 0x8aed00) + 4 + id * 8) : "";
}

typedef void(__cdecl* Touch)(u32, u32, u32);
static Touch oTouch[3];

template <int N>
static void __cdecl
hTouch(u32 trig, u32 who,
       u32 extra) { // these four triggers kill player 1, whoever set them off: player 2 walks past them
    if (who == E1) {
        const char* n = Str(G(u16, trig + 0x120));
        for (const char* t : {"playerKillTrigger", "cliff_fall_killplayer", "perimeter"})
            if (!_stricmp(n, t)) return;
    }
    oTouch[N](trig, who, extra);
}

static void HookScripts() {
    static const Touch mine[3] = {hTouch<0>, hTouch<1>, hTouch<2>};
    int k = 0;
    for (int type : {4, 5, 7}) {
        u32 at = 0x5a573c + type * 0x2c;
        oTouch[k] = G(Touch, at);
        Poke(at, &mine[k++], 4);
    }
    Script(0x5a5fe0, "distance", (void*)hDistance<0>, &oDistance[0]);
    Script(0x5a5fec, "distancesquared", (void*)hDistance<1>, &oDistance[1]);
    Script(0x56f078, "istouching", (void*)hTouching, &oTouching);
    Script(0x5709d4, "usebuttonpressed", (void*)hUse, &oUse);
    Script(0x570ad0, "isthrowinggrenade", (void*)hBusy<0>, &oBusy[0]);
    Script(0x570adc, "isfiring", (void*)hBusy<1>, &oBusy[1]);
    Script(0x570ae8, "ismeleeing", (void*)hBusy<2>, &oBusy[2]);
    Script(0x56f120, "dodamage", (void*)hDamage, &oDamage);
    Script(0x570ce4, "cansee", (void*)hSee, &oSee);
    Script(0x570ed0, "setgoalentity", (void*)hGoal, &oGoal);
    Script(0x56f378, "shellshock", (void*)hShock, &oShock);
    Script(0x56f06c, "useby", (void*)hUseBy, &oUseBy);
}

extern "C" {
void StepEntry();

u32 __cdecl StepGuest() {
    return g_joined && G(u32, E1 + 0xfc) && G(u32, E1 + 0x104) ? E1 : 0;
}
}
__asm__(".globl _StepEntry\n_StepEntry:\n movl $0x4e8180,%edx\n call *%edx\n call _StepGuest\n testl %eax,%eax\n je "
        "1f\n movl $0x4e8180,%edx\n call *%edx\n1: ret\n"); // the step that sets off triggers and tells the enemies
                                                            // where a player is: the game does it for player 1 only

static void Sentients() {
    u32 a = G(u32, ENT + 0x104), b = G(u32, E1 + 0x104);
    if (a && b) {
        G(int, b + 8) = G(int, a + 8);
        G(u8, b + 0xc) = G(u8, a + 0xc);
    }
} // how much the enemies want to shoot the player, set by difficulty and scripts

// ---- checkpoints: the game's save holds player 1 only. Player 2 is kept beside it, found again by mission, time and
// place.
struct Kept {
    char map[64];
    int time, health;
    float host[3], at[3], look[3];
    u8 ps[PSSZ];
};

static std::vector<Kept> g_kept;
static bool g_loaded;
static const char* const KEPT = "main/coop-saves.dat";
static const u32 KEPTID = 0x31504f43;

static void ReadKept() {
    static bool once;
    if (once) return;
    once = true;
    FILE* f = fopen(KEPT, "rb");
    if (!f) return;
    u32 id = 0;
    static Kept k;
    if (fread(&id, 4, 1, f) == 1 && id == KEPTID)
        while (g_kept.size() < 40 && fread(&k, sizeof k, 1, f) == 1) {
            k.map[63] = 0;
            g_kept.push_back(k);
        }
    fclose(f);
}

static const char* MapName() {
    u32 v = Dvar("mapname");
    return v ? G(char*, v + 8) : "";
}

static u32 g_hidden, g_hideLink;

static void KeepIt() {
    if (!g_joined) return;
    ReadKept();
    static Kept k;
    memset(&k, 0, sizeof k);
    u32 p0 = G(u32, E0 + 0xfc), p1 = G(u32, E1 + 0xfc);
    if (!p0 || !p1) return;
    snprintf(k.map, sizeof k.map, "%s", MapName());
    k.time = G(int, 0x1c60534);
    k.health = g_down[1] ? g_maxHealth[1] / 2 : G(int, E1 + 0x13c);
    memcpy(k.host, (void*)(p0 + 0x14), 12);
    memcpy(k.at, (void*)(p1 + 0x14), 12);
    memcpy(k.look, (void*)(p1 + 0xc4), 12);
    memcpy(k.ps, (void*)p1, PSSZ);
    for (size_t i = 0; i < g_kept.size(); i++)
        if (!strcmp(g_kept[i].map, k.map) && g_kept[i].time == k.time) {
            g_kept.erase(g_kept.begin() + i);
            break;
        }
    if (g_kept.size() >= 40) g_kept.erase(g_kept.begin());
    g_kept.push_back(k);
    if (FILE* f = fopen(KEPT, "wb")) {
        fwrite(&KEPTID, 4, 1, f);
        fwrite(g_kept.data(), sizeof(Kept), g_kept.size(), f);
        fclose(f);
    }
    Log("checkpoint in %s at %d: player 2 kept with health %d", k.map, k.time, k.health);
}

extern "C" {
u32 keepRet;

void __cdecl Keep() {
    KeepIt();
    g_hidden = G(u32, E1 + 0xfc);
    G(u32, E1 + 0xfc) = 0;
    if (g_tank) {
        G(u8, g_tank + 0xa4) = 0;
        g_hideLink = G(u32, E1 + 0x1c8);
        G(u32, E1 + 0x1c8) = 0;
        G(u32, E1 + 0xf4) = 0x7ff;
    }
} // the game is about to write a save, and refuses one with a second player

void __cdecl KeepEnd() {
    G(u32, E1 + 0xfc) = g_hidden;
    if (g_tank) {
        G(u8, g_tank + 0xa4) = 1;
        G(u32, E1 + 0x1c8) = g_hideLink;
        G(u32, E1 + 0xf4) = TankNo();
    }
}
}

extern "C" void __cdecl Loaded() {
    g_loaded = true;
    g_tank = 0;
}

// The game's own fault: a cover point can stay taken after its owner is gone, and the next soldier who asks for it
// crashes the game. Such a point is free.
extern "C" void CoverEntry();
__asm__(".globl _CoverEntry\n_CoverEntry:\n testl %eax,%eax\n jz 1f\n pushl $0x5191a0\n1: ret\n");
extern "C" {
void KeepEntry();
void LoadEntry();
}
__asm__(".globl _KeepEntry\n_KeepEntry:\n pushal\n call _Keep\n popal\n popl _keepRet\n pushl $1f\n pushl $0x4e3ef0\n "
        "ret\n1: pushl _keepRet\n pushal\n call _KeepEnd\n popal\n ret\n.globl _LoadEntry\n_LoadEntry:\n pushal\n call "
        "_Loaded\n popal\n pushl $0x4e5460\n ret\n");
static const Kept* g_back; // what player 2 gets back when they come in

static void FindKept() {
    ReadKept();
    g_back = 0;
    u32 p0 = G(u32, E0 + 0xfc);
    for (auto& k : g_kept)
        if (!strcmp(k.map, MapName()) && abs(k.time - G(int, 0x1c60534)) <= 100 &&
            fabsf(k.host[0] - G(float, p0 + 0x14)) + fabsf(k.host[1] - G(float, p0 + 0x18)) < 64)
            g_back = &k;
    Log("save of %s at %d loaded, player 2 %s", MapName(), G(int, 0x1c60534), g_back ? "was kept" : "was not in it");
}

static void Return() {
    u32 p0 = G(u32, E0 + 0xfc), p1 = G(u32, E1 + 0xfc);
    const Kept& k = *g_back;
    memcpy((void*)p1, k.ps, PSSZ);
    G(int, p1) = G(int, p0);
    G(u32, p1 + 0xc) &= 0xefffffff;
    G(u32, p1 + 0xa8) = 1;
    for (int i = 0; i < 3; i++)
        G(int, p1 + 0x54 + i * 4) = ((int)(k.look[i] * 65536 / 360) - G(int, p1 + 0x85d0 + i * 4)) & 0xffff;
    float o[3];
    memcpy(o, k.at, 12);
    CallA(0x4e8890, E1, (u32)o);
    g_place = false;
    G(int, E1 + 0x13c) = k.health;
    Log("player 2 back at %.0f %.0f %.0f with health %d", o[0], o[1], o[2], k.health);
    g_back = 0;
}

static void Join(bool all) {
    u32 e0 = E0, e1 = E1, p0 = G(u32, e0 + 0xfc), p1 = G(u32, e1 + 0xfc);
    float* o = (float*)(p0 + 0x14);
    if (all) {
        G(u32, e1 + 0x128) &= ~5u;
        memcpy((void*)p1, (void*)p0, PSSZ);
        G(u32, p1 + 0xa8) = 1;
        Look();
        g_place = true;
        if (g_restarts) {
            Tell("time_slow 0 1 1");
            Tell("snd_fade 1 0");
            Tell("clear_blur");
            Tell("closedeadscreen");
        } /* the guest's game still shows the failed mission */
        g_red = g_redEnd = 0;
        for (int i = 0; i < 2; i++) {
            g_down[i] = false;
            g_maxHealth[i] = G(int, ENT + i * ENTSZ + 0x13c);
        }
        Log("health %d %d", g_maxHealth[0], g_maxHealth[1]);
        if (g_back) Return();
    } // same weapons and stance as the host's player
    float best = 1e18f;
    u32 from = 0;
    for (int i = 2; i < G(int, 0x1c6050c); i++) {
        u32 e = ENT + i * ENTSZ;
        if (!G(u8, e + 0xa4) || G(u8, e) != 9 || !G(u8, e + 0x114)) continue;
        float dx = G(float, e + 0xdc) - o[0], dy = G(float, e + 0xe0) - o[1], d = dx * dx + dy * dy;
        if (d < best) {
            best = d;
            from = e;
        }
    }
    if (from) {
        CopyModel(e0, from);
        CopyModel(e1, from);
    }
    u32 q = all ? p1 : p0;
    if (int w = G(int, q + 0xb0) ? G(int, q + 0xb0) : G(u8, p0 + 0x85cc))
        if (all || !G(u8, p1 + 0x85cc)) SelectHook(w, 0);
    if (all && G(int, q + 0xac)) SelectHook(G(int, q + 0xac), 1);
    Log("yaw %.0f", G(float, p0 + 0xc8));
    Log("player 2 in: at %.0f %.0f %.0f, model %u from entity %d, linked %d flags %x, entities %d", o[0], o[1], o[2],
        G(u8, e1 + 0x114), from ? (from - ENT) / ENTSZ : -1, G(u8, e1 + 0xa0), G(u8, e1 + 0xa2), G(int, 0x1c6050c));
    g_joined = true;
    g_first = 60;
}

static u32 HostTank();

static bool
Snapshot2() { // the guest's snapshot, with the players' numbers swapped: the guest's game must see itself as player 0
    u32 cl = SVCL(1);
    CallA(0x44b0c0, cl);
    int* list = (int*)0x8224a4;
    int n = G(int, 0x8224a0);
    u32 e0 = ENT;
    bool hostIn = n > 0 && list[0] == 0;
    if (hostIn) list[0] = 1;
    static u8 buf[0x4000];

    struct {
        int over;
        u8* data;
        int max, cur, rd, bit;
    } m = {0, buf, 0x4000, 0, 0, 0};

    G(u32, cl + 0x2444 + 0xa8) = 0;
    HurtScreen((Hud*)(cl + 0x2444 + 0x5c0));
    CallSI(0x44af00, &m, cl);
    if (m.over || m.cur >= m.max) {
        Log("snapshot too long");
        return false;
    }
    buf[m.cur++] = 4;
    g_snap.clear();
    g_inSnap = true;
    for (int i = 0; i < n; i++) {
        u32 e = ENT + list[i] * ENTSZ;
        if (i == 0 && hostIn) {
            e = e0;
            G(u16, e + 8) = 1;
        }
        ((void(__cdecl*)(u32))0x407af0)(e);
        if (e == e0) G(u16, e + 8) = 0;
    }
    Bytes ents;
    ents.swap(g_snap);
    u16 own = G(u16, 0x74a982);
    G(u16, 0x74a982) = G(u16, 0x74a980);
    u32 ht = g_tank ? HostTank() : 0;
    u16 *a = (u16*)(0x74a980 + (ht ? (ht - ENT) / ENTSZ * 2 : 0)),
        *b = (u16*)(0x74a980 +
                    (ht ? (g_tank - ENT) / ENTSZ * 2 : 0)); // the guest looks out of the tank model that the host looks
                                                            // out of, and sees the host's from outside
    u32 none = 0, &ta = ht ? G(u32, ht + 0x1f4) : none,
        &tb = ht ? G(u32, g_tank + 0x1f4) : none; // a model goes with its entity's animations
    std::swap(*a, *b);
    std::swap(ta, tb);
    ((void(__cdecl*)())0x4078b0)();
    std::swap(*a, *b);
    std::swap(ta, tb);
    G(u16, 0x74a982) = own;
    g_inSnap = false;
    Bytes msg(buf, buf + m.cur);
    static FILE* df = getenv("COOP_DUMP") ? fopen(getenv("COOP_DUMP"), "wb")
                                          : 0; // measuring only: the frames for tests/frametest.cpp
    if (df) {
        u32 h[4] = {0x504d5544, G(u32, 0x1c60534), (u32)m.cur, (u32)n}, k = ents.size(), l = g_snap.size();
        fwrite(h, 1, 16, df);
        fwrite(buf, 1, m.cur, df);
        fwrite(&k, 1, 4, df);
        fwrite(ents.data(), 1, k, df);
        fwrite(&l, 1, 4, df);
        fwrite(g_snap.data(), 1, l, df);
    }
    if (!FrameFromDemo(msg, ents, n, g_snap, g_frame)) {
        Log("a frame does not parse");
        return false;
    }
    static FrameTimes times;
    FrameClocks(g_frame, times);
    return true;
}

// ---- the players' bodies move like the soldiers: the soldiers' animations, picked from what the player does
static const char* AnimName(u32 set, int i) {
    return G(u16, set + 0xc + i * 8) ? ""
           : G(u32, set + 8)         ? G(char*, G(u32, set + 8) + i * 4)
                                     : G(char*, G(u32, set + 0x10 + i * 8) + 0x24);
}

static u32 TreeOf(u32 e) {
    u32 a = e, c = 0x4d6090;
    __asm__ volatile("call *%%ecx" : "+a"(a), "+c"(c) : : "edx", "memory", "cc");
    return a;
}

static void GiveTree(u32 e, u32 set) {
    u32 a = (u32)&set, c = 0x4f7540;
    __asm__ volatile("pushl %2\n call *%%ecx\n addl $4,%%esp" : "+a"(a), "+c"(c) : "r"(e) : "edx", "memory", "cc");
}

static void Knob(u32 tree, int anim, int root, float time, float rate,
                 int restart) { // this animation and no other under root
    u32 v[6] = {(u32)root, 0x3f800000, 0, 0, 0, (u32)restart};
    memcpy(&v[2], &time, 4);
    memcpy(&v[3], &rate, 4);
    u32 a = anim, c = tree;
    __asm__ volatile("pushl 20(%2)\n pushl 16(%2)\n pushl 12(%2)\n pushl 8(%2)\n pushl 4(%2)\n pushl (%2)\n movl "
                     "$0x478c40,%%edx\n call *%%edx\n addl $24,%%esp"
                     : "+a"(a), "+c"(c)
                     : "S"(v)
                     : "edx", "memory", "cc");
}

static void Blend(u32 tree, int anim, float weight, float time) { // this animation as well, by weight
    u32 v[6] = {(u32)anim, 0, 0, 0x3f800000, 0, 0};
    memcpy(&v[1], &weight, 4);
    memcpy(&v[2], &time, 4);
    u32 c = 0, a;
    __asm__ volatile("pushl 20(%2)\n pushl 16(%2)\n pushl 12(%2)\n pushl 8(%2)\n pushl 4(%2)\n pushl (%2)\n movl "
                     "$0x4795e0,%%eax\n call *%%eax\n addl $24,%%esp"
                     : "=a"(a), "+c"(c)
                     : "D"(v), "S"(tree)
                     : "edx", "memory", "cc");
}

static float TimeOf(u32 tree, int anim) {
    u32 n = G(u16, tree + 8 + anim * 2);
    return n ? G(float, 0xa0a20c + n * 0x28) : -1;
}

static void Advance(u32 tree, float time) { // the game does not do this for every player; without it the guest sees
                                            // each pose start over with every frame
    u32 v;
    memcpy(&v, &time, 4);
    __asm__ volatile("pushl %1\n movl $0x4781c0,%%eax\n call *%%eax\n addl $4,%%esp"
                     :
                     : "D"(&tree), "r"(v)
                     : "eax", "ecx", "edx", "memory", "cc");
}

enum {
    STAND,
    AIM,
    WALK,
    RUN,
    RUNB,
    RUNL,
    RUNR,
    RUNSHOOT,
    SHOOT,
    AUTO,
    RELOAD,
    THROW,
    MELEE,
    CROUCH,
    CRUN,
    CRUNB,
    CRUNL,
    CRUNR,
    CSHOOT,
    CAUTO,
    CRELOAD,
    CTHROW,
    PRONE,
    CRAWL,
    PSHOOT,
    PAUTO,
    PRELOAD,
    DOWN,
    UIDLE,
    UWALK,
    URUN,
    UCROUCH,
    GAIM,
    GSHOOT,
    GRELOAD,
    GRUN,
    GMELEE,
    GCROUCH,
    GCSHOOT,
    GCRELOAD,
    GCRUN,
    NPOSE
};

static const char* const kPose[NPOSE] = {"stand_alert_1",
                                         "stand_aim_straight",
                                         "stand_walk_combat_loop_01",
                                         "combatrun_forward_1",
                                         "combatrun_back",
                                         "combatrun_left",
                                         "combatrun_right",
                                         "stand_shoot_run_forward",
                                         "stand_shoot_straight",
                                         "stand_shoot_auto_straight",
                                         "reload_stand_rifle",
                                         "stand_grenade_throw",
                                         "melee_right2right_1",
                                         "crouch_aim_straight",
                                         "crouchrun_loop_forward_2",
                                         "crouchrun_loop_back",
                                         "crouchrun_loop_left",
                                         "crouchrun_loop_right",
                                         "crouch_shoot_straight",
                                         "crouch_shoot_auto_straight",
                                         "reload_crouch_rifle",
                                         "crouch_grenade_throw",
                                         "prone_aim_idle",
                                         "prone_crawl",
                                         "prone_shoot_straight",
                                         "prone_shoot_auto_straight",
                                         "reload_prone_rifle",
                                         "wounded_crawlidle",
                                         "standunarmed_idle_loop",
                                         "unarmed_walk_russian",
                                         "unarmed_run_russian",
                                         "unarmed_crouch_idle1",
                                         "pistol_standaim_idle",
                                         "pistol_standshoot_straight",
                                         "pistol_stand_reload",
                                         "combat_run_fast_pistol",
                                         "melee_pistol",
                                         "pistol_crouchaim_idle",
                                         "pistol_crouchshoot_straight",
                                         "pistol_crouch_reload",
                                         "pistol_crouchrun_loop_forward_1"}; // U: with empty hands, G: with a pistol
static float g_turn[2]; // the body runs where it goes when a pose only runs forward
static u32 g_set;
static int g_pose[NPOSE], g_up[NPOSE], g_low[NPOSE],
    g_body; // numbers in the set; the same pose aiming up and down; the node above all of them

static int Find(const char* s) {
    int n = G(int, g_set + 4);
    for (int i = 0; i < n; i++) {
        const char* a = AnimName(g_set, i);
        if (a && !_stricmp(a, s)) return i;
    }
    return -1;
}

static bool FindPoses(u32 set) {
    if (set == g_set) return g_body > 0;
    g_set = set;
    g_body = 0;
    for (int i = 0; i < NPOSE; i++) {
        g_pose[i] = Find(kPose[i]);
        g_up[i] = g_low[i] = -1;
        char b[64];
        snprintf(b, sizeof b, "%s", kPose[i]);
        char* s = strstr(b, "_straight");
        if (g_pose[i] < 0) Log("no animation %s", kPose[i]);
        if (s && i != PSHOOT && i != PAUTO) {
            strcpy(s, "_up");
            g_up[i] = Find(b);
            strcpy(s, "_down");
            g_low[i] = Find(b);
        }
    }
    if (g_pose[UIDLE] < 0) g_pose[UIDLE] = Find("moscow_guy1_coldidle");
    if (g_pose[STAND] < 0 || g_pose[PRONE] < 0) return false;
    if (g_pose[DOWN] < 0) g_pose[DOWN] = g_pose[PRONE];
    for (int k = g_pose[STAND]; k; k = G(u16, set + 0xe + k * 8)) g_body = k;
    return true;
}

static void Animate() { // each server frame

    static struct {
        u32 tree;
        int pose, state, shot, begin, last, held;
        float rate, pitch, v, at;
    } s[2];

    int now = G(int, 0x1c60534);
    for (int n = 0; n < 2; n++) {
        u32 e = ENT + n * ENTSZ, p = G(u32, e + 0xfc), t = G(u32, e + 0x1f4);
        if (!p || !G(u8, e + 0x114)) continue;
        auto& a = s[n];
        G(float, e + 0x44) = 0; // the body only turns; the pose looks up and down
        if (!t) {
            for (int i = 2; i < G(int, 0x1c6050c) && !t; i++) {
                u32 k = ENT + i * ENTSZ;
                if (G(u8, k + 0xa4) && G(u8, k) == 9 && (t = TreeOf(k))) {
                    u32 set = G(u32, t);
                    if (FindPoses(set)) GiveTree(e, set);
                }
            }
            if (!(t = G(u32, e + 0x1f4))) continue;
        }
        if (!FindPoses(G(u32, t))) continue;
        if (t != a.tree || now < a.last) {
            a.tree = t;
            a.pose = -1;
            a.shot = -10000;
        }
        a.last = now;
        int st = G(int, p + 0xb4), fl = G(int, p + 0xc);
        float yaw = G(float, p + 0xc8) * 0.0174533f, pitch = G(float, p + 0xc4), vx = G(float, p + 0x20),
              vy = G(float, p + 0x24);
        float f = vx * cosf(yaw) + vy * sinf(yaw), l = vy * cosf(yaw) - vx * sinf(yaw), v = hypotf(vx, vy);
        if (pitch > 180) pitch -= 360;
        bool prone = fl & 1, crouch = fl & 2, move = v > 12, side = fabsf(l) > fabsf(f) * 1.5f;
        bool fired = st == 3 && a.state != 3;
        if (st == 3) a.shot = now;
        if (fired) a.begin = now;
        bool shoot = now - a.shot < 300, autof = st == 3 && now - a.begin > 250;
        bool reload = st >= 5 && st <= 9, melee = st == 10 || st == 11, grenade = st >= 12;
        a.state = st;
        int q;
        float rate = 1;
        if (g_down[n])
            q = DOWN;
        else if (prone) {
            q = move ? CRAWL : reload ? PRELOAD : autof ? PAUTO : shoot ? PSHOOT : PRONE;
            if (move) rate = v / 25;
        } else if (crouch) {
            q = grenade  ? CTHROW
                : move   ? side    ? l > 0 ? CRUNL : CRUNR
                           : f < 0 ? CRUNB
                                   : CRUN
                : reload ? CRELOAD
                : autof  ? CAUTO
                : shoot  ? CSHOOT
                         : CROUCH;
            if (move && !grenade) rate = v / 120;
        } else if (melee)
            q = MELEE;
        else if (grenade)
            q = THROW;
        else if (move) {
            q = side ? l > 0 ? RUNL : RUNR : f < 0 ? RUNB : shoot ? RUNSHOOT : v < 100 ? WALK : RUN;
            rate = v / (q == WALK ? 60 : 180);
        } else
            q = reload                                             ? RELOAD
                : autof                                            ? AUTO
                : shoot                                            ? SHOOT
                : G(float, p + 0xb8) > 0.3f || now - a.shot < 3000 ? AIM
                                                                   : STAND;
        int w = G(int, p + 0xb0);
        u32 def = w ? G(u32, 0x1c64548 + w * 4) : 0;
        float to = 0;
        if (def && G(int, def + 0x7c) == 4) {
            int u = q;
            bool back = f < 0 && !side; // a pistol
            switch (q) {
            case STAND:
            case AIM:
                u = GAIM;
                break;
            case SHOOT:
            case AUTO:
                u = GSHOOT;
                break;
            case RELOAD:
                u = GRELOAD;
                break;
            case MELEE:
                u = GMELEE;
                break;
            case CROUCH:
                u = GCROUCH;
                break;
            case CSHOOT:
            case CAUTO:
                u = GCSHOOT;
                break;
            case CRELOAD:
                u = GCRELOAD;
                break;
            case RUN:
            case RUNL:
            case RUNR:
            case RUNSHOOT:
                if (!back) u = GRUN;
                break;
            case CRUN:
            case CRUNL:
            case CRUNR:
                u = GCRUN;
                break;
            }
            if (g_pose[u] >= 0) {
                q = u;
                if (q == GRUN) rate = v / 200;
                if (q == GRUN || q == GCRUN) to = atan2f(l, f) * 57.29578f;
            }
        }
        if (!w) {
            int u = q == STAND || q == AIM       ? UIDLE
                    : q >= WALK && q <= RUNSHOOT ? v < 100 ? UWALK : URUN
                    : q == CROUCH                ? UCROUCH
                                                 : q;
            if (g_pose[u] >= 0) {
                q = u;
                if (u == UWALK || u == URUN) {
                    rate = v / (u == UWALK ? 60 : 180);
                    to = atan2f(l, f) * 57.29578f;
                }
            }
        }
        g_turn[n] = remainderf(g_turn[n] + remainderf(to - g_turn[n], 360) * 0.35f, 360);
        if (g_pose[q] < 0) q = prone ? PRONE : crouch && g_pose[CROUCH] >= 0 ? CROUCH : STAND;
        bool still = a.pose < 0 || TimeOf(t, g_pose[a.pose]) == a.at; // nothing else has moved this body's animation on
        // someone who starts or stops running is at walking speed for a moment: no walking pose for that
        if ((q == WALK || q == UWALK) && a.pose >= 0 && a.pose != q && fabsf(v - a.v) > 8 && a.held < 5) {
            a.held++;
            q = a.pose;
            rate = a.rate;
        } else
            a.held = 0;
        a.v = v;
        rate = rate < 0.5f ? 0.5f : rate > 1.6f ? 1.6f : rate;
        bool fresh =
            q != a.pose || (fired && (q == SHOOT || q == CSHOOT || q == PSHOOT || q == GSHOOT || q == GCSHOOT));
        if (fresh || fabsf(rate - a.rate) > 0.15f) {
            Knob(t, g_pose[q], g_body, fired ? 0.05f : 0.2f, rate, fresh && fired);
            Blend(t, g_body, 1, 0);
            a.pose = q;
            a.rate = rate;
            a.pitch = 1000;
        }
        if (g_up[q] >= 0 && g_low[q] >= 0 && fabsf(pitch - a.pitch) > 2) {
            float w = pitch / 45;
            w = w < -1 ? -1 : w > 1 ? 1 : w;
            a.pitch = pitch; // looking down is positive
            Blend(t, g_up[q], w < 0 ? -w : 0, 0.1f);
            Blend(t, g_low[q], w > 0 ? w : 0, 0.1f);
            Blend(t, g_pose[q], 1 - fabsf(w) + 0.01f, 0.1f);
        }
        if (still) Advance(t, 0.05f);
        a.at = TimeOf(t, g_pose[q]);
    }
}

static void Hands(int n) { // the body holds the weapon the player holds
    u32 e = ENT + n * ENTSZ, p = G(u32, e + 0xfc);
    if (!p || !G(u8, e + 0x114)) return;
    int w = G(int, p + 0xb0), want = 0, slot = -1;
    bool changed = false;
    if (const char* m = w ? G(const char*, G(u32, 0x1c64548 + w * 4) + 0x1b4) : 0)
        if (*m)
            for (int i = 1; i < 256 && !want; i++)
                if (!_stricmp(Str(G(u16, 0x81545a + i * 2)), m)) want = i;
    for (int i = 0; i < 7; i++) {
        const char* tag = Str(G(u16, e + 0x1dc + i * 2));
        u8& m = G(u8, e + 0x1d4 + i);
        if (!_stricmp(tag, "tag_weapon_right") && slot < 0)
            slot = i;
        else if (m && !_strnicmp(tag, "tag_weapon", 10)) {
            m = 0;
            changed = true;
        }
    }
    if (slot < 0 && want)
        for (int i = 0; i < 7 && slot < 0; i++)
            if (!G(u8, e + 0x1d4 + i) && !G(u16, e + 0x1dc + i * 2)) {
                slot = i;
                u32 s = G(u16, 0x1c7f154);
                G(u16, e + 0x1dc + i * 2) = s;
                G(u16, G(u32, 0x8aed00) + s * 8 + 2)++;
            }
    if (slot >= 0 && G(u8, e + 0x1d4 + slot) != want) {
        G(u8, e + 0x1d4 + slot) = want;
        changed = true;
    }
    if (changed) {
        CallA(0x4d6110, e);
        Log("player %d holds weapon %d, model %d", n + 1, w, want);
    }
}

static void Share() { // a weapon one player picks up goes to the other one too, while they have a hand free for it
    static u32 had[2][4];
    static bool was;
    u32 p[2] = {G(u32, E0 + 0xfc), G(u32, E1 + 0xfc)};
    u32 got[2][4];
    for (int n = 0; n < 2; n++)
        for (int i = 0; i < 4; i++) {
            u32 b = G(u32, p[n] + 0x518 + i * 4);
            got[n][i] = b & ~had[n][i];
            had[n][i] = b;
        }
    if (!was) {
        was = true;
        return;
    }
    for (int n = 0; n < 2; n++)
        for (int w = 1; w < 128; w++) {
            u32 o = p[!n], d;
            if (!(got[n][w >> 5] >> (w & 31) & 1) || (G(u32, o + 0x518 + (w >> 5) * 4) >> (w & 31) & 1) ||
                !(d = G(u32, 0x1c64548 + w * 4)))
                continue;
            if (G(u32, d + 0x84) || G(int, d + 0x80) < 1 || G(int, d + 0x80) > 2 ||
                (G(u8, o + 0x529) && G(u8, o + 0x52a)))
                continue; // the two slots for guns only
            bool empty = !G(int, o + 0xb0) || (!G(u8, o + 0x529) && !G(u8, o + 0x52a));
            {
                u32 a = w, c = o, f = 0x531e30;
                __asm__ volatile("call *%2" : "+a"(a), "+c"(c), "+r"(f) : : "edx", "memory", "cc");
            }
            int more = G(int, d + 0x1c0) - G(int, o + 0x118 + G(int, d + 0x1c8) * 4);
            if (more > 0) {
                u32 a = ENT + !n * ENTSZ, f = 0x520e40;
                __asm__ volatile("pushl $1\n pushl %2\n pushl %3\n call *%1\n addl $12,%%esp"
                                 : "+a"(a)
                                 : "b"(f), "S"(more), "D"(w)
                                 : "ecx", "edx", "memory", "cc");
            }
            had[!n][w >> 5] |= 1u << (w & 31);
            Log("player %d has weapon %d from player %d", 2 - n, w, n + 1);
            if (empty) {
                if (n == 0)
                    SelectHook(w, 0);
                else {
                    u32 a = w, f = 0x532060;
                    __asm__ volatile("xorl %%esi,%%esi\n call *%1"
                                     : "+a"(a), "+b"(f)
                                     :
                                     : "ecx", "edx", "esi", "memory", "cc");
                }
            }
        }
}

// A player moves by their own commands, and a different number of them falls into each server frame. The body is shown
// on an even clock, as far behind the server's as their latest command of the last two seconds.
static struct {
    struct {
        int t;
        float v[4];
    } h[16];

    u32 n, m;
    int behind[40];
    float clock;
} g_track[2];

static void Sample(int k) {
    auto& a = g_track[k];
    u32 p = G(u32, ENT + k * ENTSZ + 0xfc);
    int t = G(int, p);
    float v[4] = {G(float, p + 0x14), G(float, p + 0x18), G(float, p + 0x1c), G(float, p + 0xc8)};
    if (a.n) {
        auto& l = a.h[(a.n - 1) & 15];
        if (t == l.t) {
            memcpy(l.v, v, 16);
            return;
        }
        if (t < l.t || t - l.t > 500 || hypotf(v[0] - l.v[0], v[1] - l.v[1]) + fabsf(v[2] - l.v[2]) > 100) a.n = 0;
    }
    auto& s = a.h[a.n++ & 15];
    s.t = t;
    memcpy(s.v, v, 16);
}

static void Smooth(int k) {
    auto& a = g_track[k];
    u32 e = ENT + k * ENTSZ;
    if (G(u32, e + 0x1c8)) a.n = 0;
    G(int, e + 0x14) = G(int, e + 0x38) =
        1; // drawn between two snapshots like a soldier, not ahead along a guessed path
    if (a.n < 2) {
        a.m = 0;
        return;
    }
    int now = G(int, 0x1c60534), low = a.behind[a.m++ % 40] = a.h[(a.n - 1) & 15].t - now;
    for (u32 i = 0; i < 40 && i < a.m; i++)
        if (a.behind[i] < low) low = a.behind[i];
    float want = (float)(now + low);
    a.clock += 50;
    if (a.m == 1 || fabsf(want - a.clock) > 200)
        a.clock = want;
    else
        a.clock += (want - a.clock) * (want < a.clock ? 0.4f : 0.08f);
    u32 i = a.n - 1, first = a.n > 16 ? a.n - 16 : 0;
    while (i > first && a.h[i & 15].t > a.clock) i--;
    auto& x = a.h[i & 15];
    auto& y = a.h[(i + 1 < a.n ? i + 1 : i) & 15];
    float w = y.t > x.t ? (a.clock - x.t) / (y.t - x.t) : 0;
    w = w < 0 ? 0 : w > 1 ? 1 : w;
    for (int j = 0; j < 3; j++) G(float, e + 0x20 + j * 4) = x.v[j] + (y.v[j] - x.v[j]) * w;
    G(float, e + 0x48) = x.v[3] + remainderf(y.v[3] - x.v[3], 360) * w + g_turn[k];
}

static void Park() { // player 2 while nobody plays them: not in the world, and no target
    if (!G(u32, E1 + 0xfc)) return;
    G(u32, E1 + 0x128) |= 5;
    if (G(u8, E1 + 0xa0)) {
        u32 f = 0x44b290, e = E1;
        __asm__ volatile("call *%0" : "+a"(f), "+S"(e) : : "ecx", "edx", "memory", "cc");
    }
}

static void Alone() { // the guest is gone, the mission goes on
    if (g_connState != 4 || !g_joined) return;
    if (g_down[0]) Up(0, g_maxHealth[0] / 2);
    Up(1, g_maxHealth[1]);
    if (!g_tank) {
        g_joined = false;
        if (G(u32, E1 + 0x1c8)) CallA(0x4d6720, E1);
    } // their own tank stays where it is until they are back
    Say("The other player is gone. They can join again.");
}

static void GuestInputs() { // each server frame, before the snapshots
    if (!g_joined) {
        Park();
        return;
    }
    Follow();
    Downed();
    Sentients();
    static u32 n, old;
    u8 c[48];
    while (NetNextInput(c)) {
        if (*(int*)c - G(int, 0x1c60534) > 300) {
            if (old++ % 100 == 0) Log("a command from before the restart left out");
            continue;
        } // it would make the game ignore all newer ones
        if (g_first) {
            u32 p = G(u32, E1 + 0xfc);
            for (int i = 0; i < 3; i++) {
                int d = (short)(G(int, p + 0x85d0 + i * 4) - ((int*)c)[3 + i]);
                if (g_first == 60 || abs(d) > 2730) G(int, p + 0x54 + i * 4) = (G(int, p + 0x54 + i * 4) + d) & 0xffff;
            }
            g_first--;
        } // the mouse has turned while their game started, and on a ride the game sets it back: keep the view they were
          // given
        memcpy((void*)(SVCL(1) + 0x2410), c, 48);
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
    Smooth(1);                                // last: a command writes the player's own angles and place into the body
    static bool stick = getenv("COOP_STICK"); // measuring only: the guest stays above the host and neither can die
    if (stick) {
        float o[3];
        memcpy(o, (void*)(G(u32, 0x1c60500) + 0x14), 12);
        o[2] += 80;
        CallA(0x4e8890, ENT + ENTSZ, (u32)o);
        G(u32, ENT + 0x128) |= 1;
        G(u32, ENT + ENTSZ + 0x128) |= 1;
    }
    static u32 k;
    if (++k % 40 == 0) {
        u32 p0 = G(u32, 0x1c60500), p1 = p0 + GCLSZ;
        Log("players: 1 at %.0f %.0f %.0f  2 at %.0f %.0f %.0f, %u guest inputs", G(float, p0 + 0x14),
            G(float, p0 + 0x18), G(float, p0 + 0x1c), G(float, p1 + 0x14), G(float, p1 + 0x18), G(float, p1 + 0x1c), n);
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
    } else if (++f == 60)
        Join(false); // again once the mission script has put the host's player at the start
    if (!g_cap.empty()) {
        static u32 h = ~0u;
        bool c = h == g_restarts;
        NetSendReliable(c ? 'C' : 'H', g_cap);
        if (!c) Log("header sent, %u bytes", g_cap.size());
        h = g_restarts;
        g_cap.clear();
    }
    if (Snapshot2()) NetSendFrame(g_frame);
}

extern "C" void SnapEntry(); // edi = client_t
__asm__(".globl _SnapEntry\n_SnapEntry:\n pushal\n pushl %edi\n call _SnapHook\n addl $4,%esp\n popal\n ret\n");

static bool g_foreign; // a save made without co-op is running, until the mission starts over
// The game's own set-up of a player (4e8f40) first resets the AI's paths, which after a load are the ones from the
// save: player 2 is set up without that.
extern "C" u32 __cdecl Connect2(int n);
__asm__(".globl _Connect2\n_Connect2:\n pushl %ebx\n pushl %ebp\n movl 0xc(%esp),%ebp\n pushl %esi\n pushl %edi\n "
        "pushl $0x4e8f4d\n ret\n");

static void __cdecl hConnect(int n) {
    g_tank = 0;
    g_foreign = false;
    auto f = (u32(__cdecl*)(int))0x4e8f40;
    f(n);
    Connect2(1);
    G(u16, ENT + ENTSZ + 0x118) = 0; /* scripts expect one entity of class "player" */
    G(u32, SVCL(1) + 0x2440) = ENT + ENTSZ;
    g_joined = false;
    g_down[0] = g_down[1] = false;
    if (g_streaming) {
        g_streaming = false;
        g_restarts++;
        g_cap.clear();
    }
    Log("both players connected, storage %x", G(u32, 0x1c60500));
}

static void __cdecl hSpawn(u32 ent) {
    auto f = (void(__cdecl*)(u32))0x4e9010;
    f(ent);
    G(u32, G(u32, 0x1c60500) + GCLSZ + 0x85c0) = 2;
    f(ENT + ENTSZ);
    G(u16, ENT + ENTSZ + 0x118) = 0;
    Log("both players spawned");
}

static DWORD g_note;

static void __cdecl
hFrame(int a, int b) { // a loaded save brings back only player 1's data: player 2 is made again before the first frame
    KeepArgs(false);
    u32 e = ENT + ENTSZ;
    bool load = g_loaded;
    g_loaded = false;
    if (g_foreign) return;
    if (load && g_host && G(u8, e + 0xa4) && G(u16, e + 0x118)) {
        Log("a save without player 2");
        g_note = GetTickCount();
        g_foreign = true;
        Cmd((std::string("map ") + MapName()).c_str());
        return;
    } // their place is taken by something else, and the world stands still until the mission starts over
    if (load) FindKept();
    if (g_host && (load || !G(u32, e + 0xfc))) {
        u32 s = G(u32, e + 0x104);
        Log("save loaded: player 2 in use %d, sentient %x, linked %d", G(u8, e + 0xa4), s, G(u8, e + 0xa0));
        if (s) G(u8, s + 0x3e) = 0;
        Connect2(1);
        G(u16, e + 0x118) = 0;
        G(u32, SVCL(1) + 0x2440) = e;
        G(u32, G(u32, 0x1c60500) + GCLSZ + 0x85c0) = 2;
        ((void(__cdecl*)(u32))0x4e9010)(e);
        G(u16, e + 0x118) = 0;
        g_joined = false;
    }
    ((void(__cdecl*)(int, int))0x4da970)(a, b);
}

__asm__(".globl _Two1\n_Two1:\n movl $2,0x1c6052c\n ret\n.globl _Two2\n_Two2:\n movl $2,0x1c6050c\n ret\n.globl "
        "_Two3\n_Two3:\n movl $2,0x82242c\n ret\n");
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

static void Imm(u32 a, u32 was, u32 to) {
    if (G(u32, a) != was) {
        Log("value at %x differs", a);
        return;
    }
    Poke(a, &to, 4);
}

// ---- guest: the playback's file reads
static Bytes g_cur;
static size_t g_at;
static u32 g_played;
static bool g_again;
static std::string g_film;
static DWORD g_filmOn;
static bool g_drop;
static const int SPARE = 5;
static int g_spare[2] = {9999,
                         9999}; // the least time a frame lay ready before it was needed, this second and the one before
static int g_owe;               // how far the guest's clock has to go back

static void FullSpeed() {
    G(float, 0x747edc) = 1;
    G(int, 0xf7965c) = G(int, 0xf79660) = 0;
} // a mission starts: the slow motion of the failed one before it is over, also on the guest

static float Slow() {
    float s = G(float, 0x747edc);
    return s < 0 ? 0 : s < 1 ? s : 1;
} // the slow motion of a failed mission

static void Shift(int ms) {
    G(int, 0x82243c) += ms;
    G(int, 0x825a04) += ms;
    G(int, 0x6204ec) += ms;
} // the guest's clock

// The same map again (a checkpoint, a restart): the guest does what the host's game does then, and keeps the loaded
// level
static int g_quick;
static std::string g_level;    // 1: a new header of the same map waits, 2: it is being read
static bool g_loading, g_late; // the level loads and already reads the stream: a stream that ends then may only be
                               // closed afterwards, or the game breaks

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
    G(int, 0x82243c) = G(int, 0x1c60534);
    g_connState = 4;
    g_loading = false;
    Log("%s again without loading, %lu ms", name, GetTickCount() - t0);
}

static void Quick() {
    g_quick = 2;
    ((void (*)())0x408600)();
    g_quick = 0;
}

static void hDemoOver() {
    if (g_loading && g_quick != 1) g_late = true;
    if (g_quick == 1 || g_loading) {
        int& snap = G(int, 0x617f14);
        snap = std::max(snap, G(int, 0x6204ec)) + 1;
        return;
    }
    ((void (*)())0x408270)();
} // the film of the mission goes on with the new header

static void Clock() {
    int snap = G(int, 0x617f14), d = snap - G(int, 0x825a04);
    if (g_connState == 4 && G(u8, 0x617dbc) && snap > 0 && (d > 400 || d < -200)) {
        Log("the clock was %d ms off", d);
        Shift(d - 50);
        g_owe = 0;
        if (G(int, 0xf708dc) >= G(int, 0x825a04)) G(int, 0xf708dc) = G(int, 0x825a04) - 1;
    }
} // another mission's time, or far behind

// ---- settings that the mission's scripts change and the picture depends on. The game keeps them to itself, so the
// guest is told of each change
static const char* const kShared[] = {"ui_deadquote",
                                      "ui_victoryquote",
                                      "cg_drawHUD",
                                      "cg_hudCompassMaxRange",
                                      "cg_viewVehicleInfluence",
                                      "g_friendlyNameDist",
                                      "r_specularColorScale",
                                      "r_cosinePowerMapShift",
                                      "r_lightTweakSunLight",
                                      "r_lightTweakDiffuseFraction",
                                      "r_outdoorFeather",
                                      "r_outdoorDownBias",
                                      "r_outdoorAwayBias",
                                      "r_glowRadius0",
                                      "r_glowRadius1",
                                      "r_glowSkyBleedIntensity0",
                                      "r_glowSkyBleedIntensity1",
                                      "r_glowBloomIntensity0",
                                      "r_glowBloomIntensity1",
                                      "r_glowBloomCutoff",
                                      "r_glowBloomDesaturation",
                                      "r_glowKernalSpread"};
static const int SHARED = sizeof kShared / sizeof *kShared;
static std::string g_value[SHARED];
static bool g_hasValue[SHARED]; // host: what the guest was told last. Guest: its own values from before

static std::string Value(u32 v) {
    char b[32];
    int t = G(u8, v + 6);
    if (t == 7) return G(char*, v + 8) ? G(char*, v + 8) : "";
    if (t == 1)
        snprintf(b, sizeof b, "%.9g", G(float, v + 8));
    else
        snprintf(b, sizeof b, "%d", t ? G(int, v + 8) : G(u8, v + 8));
    return b;
}

static void SetValue(const char* n, const char* to) {
    u32 v = Dvar(n);
    if (!v) {
        ((u32(__cdecl*)(const char*, int, int, const char*, int, int))0x431d00)(n, 7, 0x4000, to, 0, 0);
        return;
    }
    u32 f = 0x432c10;
    __asm__ volatile("pushl $2\n pushl %1\n call *%0\n addl $8,%%esp"
                     : "+a"(f)
                     : "d"(to), "S"(v)
                     : "ecx", "memory", "cc");
}

// The name and rank of the friend a player aims at. The game keeps one pair for everybody (config strings 11 and 12);
// here each player has their own.
static std::string g_aim[2], g_aimSent[2];
static bool g_aimFresh;
extern "C" {
u32 g_aimOf;
void AimEntry();
} // the guest's pair, on both sides
__asm__(".globl _AimEntry\n_AimEntry:\n movl %eax, _g_aimOf\n movl $0x534aa0, %ecx\n jmp *%ecx\n");

static void __cdecl AimSet(int i, const char* s) {
    if (g_aimOf == E1)
        g_aim[i - 11] = s ? s : "";
    else
        ((void(__cdecl*)(int, const char*))0x448b80)(i, s);
}

static void __cdecl AimDraw() { // guest: the host's pair came with the mission's config strings, ours goes in its place
    if (g_aim[0].empty()) return;
    char num[4];
    const char* v[2] = {num, 0};
    u32 kept[3] = {G(u32, 0x6c0280), G(u32, 0x6bb684), G(u32, 0x6bb688)};
    for (int i = 0; i < 2; i++) {
        u32 id = G(u16, 0x620506 + i * 2);
        if (g_aim[i] == (id ? (char*)(G(u32, 0x8aed00) + 4 + id * 8) : "")) continue;
        sprintf(num, "%d", 11 + i);
        v[1] = g_aim[i].c_str();
        G(u32, 0x6c0280) = 3;
        G(u32, 0x6bb684) = (u32)v[0];
        G(u32, 0x6bb688) = (u32)v[1];
        ((void(__cdecl*)())0x401520)();
    }
    G(u32, 0x6c0280) = kept[0];
    G(u32, 0x6bb684) = kept[1];
    G(u32, 0x6bb688) = kept[2];
    ((void(__cdecl*)())0x4bf8b0)();
}

static void TakeValue(const Bytes& b) { // guest: in its place among the world frames, so it shows when the host saw it
    if (b.empty() || b.back()) return;
    const char* n = (char*)&b[0];
    size_t l = strlen(n) + 1;
    if (l >= b.size()) return;
    if (!strcmp(n, "aim0") || !strcmp(n, "aim1")) {
        g_aim[n[3] - '0'] = n + l;
        return;
    }
    for (int i = 0; i < SHARED; i++)
        if (!strcmp(n, kShared[i])) {
            if (u32 v = Dvar(n))
                if (!g_hasValue[i]) {
                    g_hasValue[i] = true;
                    g_value[i] = Value(v);
                }
            SetValue(n, n + l);
        }
}

static void Values(bool link) { // link: a new one has begun
    static DWORD at;
    if (g_host) {
        if (link) {
            for (bool& h : g_hasValue) h = false;
            g_aimFresh = true;
        }
        if (!NetUp() || (!link && GetTickCount() - at < 25)) return;
        at = GetTickCount();
        for (int i = 0; i < SHARED; i++)
            if (u32 v = Dvar(kShared[i])) {
                std::string now = Value(v);
                if (g_hasValue[i] && g_value[i] == now) continue;
                g_hasValue[i] = true;
                g_value[i] = now;
                Bytes b(kShared[i], kShared[i] + strlen(kShared[i]) + 1);
                b.insert(b.end(), now.c_str(), now.c_str() + now.size() + 1);
                NetSendReliable('V', b);
            }
        for (int i = 0; i < 2; i++)
            if (g_aimFresh || g_aimSent[i] != g_aim[i]) {
                g_aimSent[i] = g_aim[i];
                char n[] = "aim0";
                n[3] += i;
                Bytes b(n, n + 5);
                b.insert(b.end(), g_aim[i].c_str(), g_aim[i].c_str() + g_aim[i].size() + 1);
                NetSendReliable('V', b);
            }
        g_aimFresh = false;
        return;
    }
    if (!NetUp())
        for (int i = 0; i < SHARED; i++)
            if (g_hasValue[i]) {
                g_hasValue[i] = false;
                SetValue(kShared[i], g_value[i].c_str());
            }
}

bool CoopRead(void* p, int n, int h, int* got) {
    if (!g_guest || !h || h != g_demoFile) return false;
    if ((g_again || g_drop || g_late || g_quick == 1) && G(u8, 0x617dbc)) {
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
            if (have && r.type == 'M') {
                g_film.assign((char*)r.d.data(), r.d.size());
                g_again = true;
                Log("film %s", g_film.c_str());
                *got = k;
                return true;
            }
            if (have && r.type == 'E') {
                g_played = 0;
                cur.clear();
                at = 0;
                Log("the host is in the main menu");
                *got = k;
                return true;
            }
            if (have && !g_played && r.type != 'H') continue; // what was left of the mission before the film
            if (have && r.type == 'H' && g_played++) {
                cur.swap(r.d);
                at = 0;
                if (SameMap(cur) && (g_connState == 4 || g_loading) && !g_quick)
                    g_quick = 1;
                else
                    g_again = true;
                FullSpeed();
                Log("the host's mission starts again");
                *got = k;
                return true;
            }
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
            if (GetTickCount() - t0 > 1000) {
                MSG m;
                PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE);
            }
            Sleep(1); // a film or a long load on the host: the window stays alive
        }
        waits += waited;
        if (waited && g_connState == 4) {
            g_owe += (int)((GetTickCount() - t0) * Slow()) + SPARE;
            if (g_owe > 60) g_owe = 60;
            g_spare[0] = g_spare[1] = SPARE;
        } // too close behind the host
        if (shown && shown % 100 == 0 && at == 0)
            Log("shown %u snapshots, %u skipped, waited for the host %u times", shown, skipped, waits);
    }
    *got = n;
    return true;
}

static u32 __cdecl hFullMenu() { // a menu that covers the screen stops the mission: not while linked, except on the
                                 // host after a mission is won
    return g_connState && NetUp() && (g_guest || !*(char*)0x1c57d88) ? 0 : ((u32(__fastcall*)(u32))0x4cf6a0)(0x10fec30);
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

static void CoopMenu();

static void Links() { // each frame: a link that came or went
    static bool was;
    bool up = NetUp(), link = NetTake();
    if (was && !up && g_host) Alone();
    if (link) {
        up = true;
        if (g_host) {
            g_streaming = false;
            g_restarts++;
            g_cap.clear();
        } // the mission so far is sent again from a new header
        else {
            g_cur.clear();
            g_at = 0;
            g_played = 0;
            g_film.clear();
            g_again = false;
            g_quick = 0;
            g_filmOn = 0;
            g_drop = g_demoPlaying;
        }
    }
    Values(link);
    was = up;
    if (!g_demoPlaying) g_drop = false;
    if (g_note && g_connState == 4 && GetTickCount() - g_note > 15000) {
        g_note = 0;
        Say("That checkpoint was made without co-op, so the mission starts from its beginning.");
    }
}

void CoopFrame() {
    CoopMenu();
    if (!g_host && !g_guest) return;
    if (g_late) {
        g_late = false;
        ((void (*)())0x408270)();
    }
    Links();
    NoPause();
    if (g_quick == 1) Quick();
    if (g_guest) {
        Clock();
        static DWORD last;
        DWORD t = GetTickCount();
        int took = (int)((t - last) * Slow()) / 2;
        last = t;
        if (g_owe > 0 && took > 0) {
            int d = g_owe < took ? g_owe : took;
            Shift(-d);
            g_owe -= d;
        }
        static DWORD since; // paid back within what a frame lasts: a picture earlier than the one before it breaks the
                            // game's view
        DWORD now = GetTickCount();
        static int ahead; // frames that always come earlier than needed: closer to the host, a millisecond at a time
        if (now - since > 1000) {
            since = now;
            int spare = g_spare[0] < g_spare[1] ? g_spare[0] : g_spare[1];
            ahead = spare < 9999 && spare > SPARE ? spare - SPARE : 0;
            if (ahead) ahead = (ahead + 1) / 2;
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
    if (g_again && !G(u8, 0x617dbc)) {
        g_again = false;
        if (g_film.empty())
            Cmd("demo coop");
        else {
            Cmd(("cinematic " + g_film + " 0").c_str());
            g_film.clear();
            g_cur.clear();
            g_at = 0;
            g_played = 0;
            g_filmOn = GetTickCount();
        }
    }
    if (g_filmOn && GetTickCount() - g_filmOn > 2000 && g_connState != 1) {
        g_filmOn = 0;
        Log("film over");
        Cmd("demo coop");
    }
    if (g_host && NetUp()) {
        static char film[64];
        static u32 at;
        const char* now = (char*)0x1c60ff4; // the game clears the name as it starts the film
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
    if (g_host) {
        static DWORD left;
        static bool played;
        if (g_connState) {
            left = 0;
            if (g_connState == 4 && g_streaming) played = true;
        } else if (played) {
            DWORD now = GetTickCount();
            if (!left)
                left = now | 1;
            else if (now - left > 2000) {
                played = false;
                if (NetUp()) NetSendReliable('E', Bytes(1, 0));
                Log("in the main menu; the game's last error: %.300s", (char*)0x748080);
            }
        }
    } // the mission was left, or stopped by an error: player 2 need not look at its last picture
    if (g_host && NetUp() && !g_streaming && g_connState == 4) {
        static u32 stopped;
        if (g_recording && stopped != g_restarts) {
            stopped = g_restarts;
            Cmd("stoprecord");
        } // the old mission's stream
        else if (!g_recording) {
            g_cap.clear();
            g_streaming = true;
            Cmd("record coop");
            Log("streaming");
        }
    }
    static DWORD t0 = GetTickCount(), tried;
    if (g_guest && NetUp() && !g_demoPlaying && !g_again && !g_filmOn && GetTickCount() - t0 > 2000 &&
        (!tried || GetTickCount() - tried > 3000)) { // the host's mission, or the film before it, is here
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
    if (g_guest && NetUp()) {
        static u32 sent;
        u32 now = G(u32, 0x622190);
        if (now - sent > 32) sent = now;
        while (sent != now) {
            sent++;
            u8* c = (u8*)0x621590 + (sent & 0x3f) * 0x30;
            NetSendInput(c);
        }
    }
}

static u32 g_isDemo = 1;
extern "C" void DrawEntry(); // guest, eax = the picture's time: never a little earlier than the picture before, or the
                             // view's angles are no numbers any more. Much earlier is another mission
__asm__(".globl _DrawEntry\n_DrawEntry:\n movl 0xf708dc, %edx\n subl %eax, %edx\n jle 1f\n cmpl $250, %edx\n ja 1f\n "
        "addl %edx, %eax\n1: movl $0x4b0040, %edx\n jmp *%edx\n");

static void __cdecl
hPredict() { // guest: the game's own movement prediction, which it leaves out while playing a recording
    u32 snap = G(u32, 0xf5bd28);
    if (g_guest && G(u8, 0x617dbc) && snap)
        G(u32, 0xf5bd08) = G(int, snap + 8 + 0x108) <= 1; // a downed player only follows the host
    ((void(__cdecl*)())0x4b9cf0)();
    float* e = (float*)0xf7908c;
    if (g_guest && !(fabsf(e[0]) + fabsf(e[1]) + fabsf(e[2]) < 64))
        e[0] = e[1] = e[2] = 0; // a small correction of the place fades out. A big one, as after a load, would put the
                                // eye outside the world meanwhile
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

static void Start(bool host, const char* join, bool menu) { // for the rest of this run of the game
    g_host = host;
    g_guest = !host;
    u32 a = 0x4acfb0;
    Poke(0x4acfb4, (void*)a, 4); // a player entity is drawn like any model
    static u32 zero = 0;
    if (g_guest) {
        HookCall(0x40872c, (void*)hSpawnMap);
        HookCall(0x408414, (void*)hDemoOver);
    }
    if (g_guest) Imm(0x40c252, 0x617dbc, (u32)&zero); // in a demo any key would open the menu
    for (u32 c : {0x44ab8c, 0x40fa2f, 0x40f8fe}) HookCall(c, (void*)hFullMenu);
    if (g_guest)
        for (u32 c : {0x446f20, 0x446f60, 0x446fa0, 0x446fb0, 0x447190, 0x446a90})
            Poke(c, "\xc3", 1); // restart, load, next mission: only the host does these
    if (g_guest) {
        HookCall(0x40f94c, (void*)DrawEntry);
        HookCall(0x40fe9b, (void*)DrawEntry);
        HookCall(0x4bfabe, (void*)AimDraw);
        HookCall(0x4ba213, (void*)hPredict);
        Imm(0x4bb6a5, 0xf5bd08, (u32)&g_isDemo);
        Imm(0x4a6b12, 0x57f6ec, (u32) "s2");
        Imm(0x4a710f, 0x57f56c, (u32) "offhan2");
        Imm(0x4a6efb, 0x57f608, (u32) "scr_blu2");
        Imm(0x4a7074, 0x57f5a0, (u32) "l2");
    }
    if (g_host) {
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
        HookCall(0x4e7ff6, (void*)hRide);
        HookCall(0x4e7fb7, (void*)hGun);
        HookCall(0x4e7f32, (void*)CmdEntry);
        HookCall(0x44a8ae, (void*)hFrame);
        oDamaged = (Damage)Hook(0x528050, (void*)hDamaged, 9, "\x83\xec\x20\x53\x55\x8b\x6c\x24\x2c");
        oDie = (Die)Hook(0x527d80, (void*)hDie, 6, "\x55\x8b\xec\x83\xe4\xf8");
        HookCall(0x521e34, (void*)WeaponSlot);
        HookCall(0x521c2a, (void*)TakeWeapon);
        HookCall(0x4f33ef, (void*)BlurHook);
        HookCall(0x4e8ec8, (void*)BlurHook);
        HookCall(0x534d8f, (void*)AimEntry);
        for (u32 a : {0x534af8, 0x534b55, 0x534b9f, 0x534bd1, 0x534be4, 0x534bf7, 0x534c32, 0x534c53, 0x534c71})
            HookCall(a, (void*)AimSet);
        HookCall(0x448aff, (void*)SnapEntry);
        HookCall(0x44a951, (void*)SnapEntry);
        HookCall(0x44b251, (void*)SnapEntry);
        oSelect = (u32)Hook(0x532060, (void*)SelectEntry, 6, "\x50\x68\x04\xf7\x58\x00");
        oOffhand = (u32)Hook(0x5320b0, (void*)OffhandEntry, 6, "\x50\x68\xf8\xf6\x58\x00");
        HookBoth<0>();
        HookScripts();
        for (u32 a : {0x466913, 0x46add0, 0x46ade7, 0x46cc99}) HookCall(a, (void*)EqualEntry);
        HookCall(0x469ce0, (void*)FieldEntry);
        HookCall(0x4da9af, (void*)StepEntry);
        HookCall(0x4e40a9, (void*)KeepEntry);
        HookCall(0x4da55a, (void*)LoadEntry);
        HookCall(0x518f68, (void*)CoverEntry);
        HookCall(0x512f21, (void*)SeatEntry);
        HookCall(0x505f2b, (void*)ChainEntry);
    }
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
