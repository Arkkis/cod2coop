// Where the guest stands: beside the host's player, on the same truck or boat when the mission has put the host on one,
// or in a tank of their own.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include <algorithm>
#include <set>
#include <tuple>
#include <vector>

void CopyModel(u32 to, u32 from) {
    Model(to) = Model(from);
    ModelSkin(to) = ModelSkin(from);
    memcpy(Parts(to), Parts(from), 0x16);
    for (int i = 0; i < 7; i++)
        if (u32 s = PartTags(to)[i]) KeepStr(s);
    ModelChanged(to);
}

static const u32 SOLID = 0x810011, VAULT = 0x1000000; // VAULT: marks a wall or ledge one can climb over

// The answer of a trace. in: it starts inside something.
struct Tr {
    float frac;
    u8 rest[0x7c];

    bool in() const { return rest[0x1e] || rest[0x1f]; }
    float up() const { return *(float*)(rest + 8); } // how level the ground it hit is
    bool ladder() const { return rest[12] & 8; }
};

static void Trace(Tr& r, const float* from, const float* to, float tall = 60, u32 what = SOLID) {
    float lo[3] = {-15, -15, 0}, hi[3] = {15, 15, tall};
    memset(&r, 0, sizeof r);
    int was = Contents(E1);
    Contents(E1) = 0; // the guest is not in the way
    ((void(__cdecl*)(Tr*, const float*, float*, float*, const float*, int, int))G(u32, 0x5a9190 + 12))(&r, from, lo, hi,
                                                                                                       to, 0, what);
    Contents(E1) = was;
}

// Distance to the nearest soldier, at most 60.
static float NearestActor(const float* o) {
    float best = 60;
    for (int i = 2; i < g_entities; i++) {
        u32 e = Ent(i);
        if (!InUse(e) || Type(e) != SOLDIER || fabsf(Origin(e)[2] - o[2]) > 70) continue;
        float d = hypotf(Origin(e)[0] - o[0], Origin(e)[1] - o[1]);
        if (d < best) best = d;
    }
    return best;
}

// A place beside the host, or beside another player. Riding: the best there is; on foot: only free ground they could walk
// to.
static bool Spot(bool riding, float* out, u32 by = E0) {
    // close enough together that one of them runs along a pipe
    static const float turn[16] = {0,  22.5,  -22.5, 45,    -45, 67.5,  -67.5,  90,
                                   -90, 112.5, -112.5, 135, -135, 157.5, -157.5, 180};
    u32 p0 = Ps(by);
    float* h = PsOrigin(p0);
    float score = -1e9f;
    for (float r = 45; r < (riding ? 50 : 140); r += 40) {
        for (int i = 0; i < 16; i++) {
            float a = (PsAngles(p0)[1] + turn[i]) * 0.0174533f;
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
            float s = NearestActor(o) - i + (clear ? 30 : 0) - r * 0.2f;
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

// Where the host has walked, newest last. In a pipe or a crawlway nobody can stand beside them, but they fitted there.
struct Step {
    float at[3];
    u32 low; // 1: prone, 2: crouched
};
static std::vector<Step> g_trail;

static void Trail(const float* h, u32 flags) {
    if (PsGround(Ps(E0)) == (int)NOBODY || (flags & 0x20)) return;
    if (!g_trail.empty()) {
        float* l = g_trail.back().at;
        if (hypotf(h[0] - l[0], h[1] - l[1]) + fabsf(h[2] - l[2]) < 16) return;
    }
    if (g_trail.size() >= 64) g_trail.erase(g_trail.begin());
    g_trail.push_back({{h[0], h[1], h[2]}, flags & 3});
}

// The nearest place on the host's way that is free, in the stance they had there.
static bool TrailSpot(float* out, u32* low) {
    float* h = PsOrigin(Ps(E0));
    for (size_t i = g_trail.size(); i--;) {
        Step& s = g_trail[i];
        if (hypotf(s.at[0] - h[0], s.at[1] - h[1]) < 45 || NearestActor(s.at) < 32) continue;
        float o[3] = {s.at[0], s.at[1], s.at[2] + 1};
        Tr t;
        Trace(t, o, o, s.low & 1 ? 28 : s.low ? 48 : 60);
        if (t.in()) continue;
        memcpy(out, o, 12);
        *low = s.low;
        return true;
    }
    return false;
}

void Face(u32 ps, const float* angles) {
    for (int i = 0; i < 3; i++) PsTurn(ps)[i] = ((int)(angles[i] * 65536 / 360) - PsMouse(ps)[i]) & 0xffff;
}

void Look() {
    Face(Ps(E1), PsAngles(Ps(E0)));
}

bool g_place; // the guest still needs a place on foot

// wait: with no room anywhere the guest stays on the host's place until there is some; else they stay where they are.
static bool Place(bool wait = true) {
    float o[3];
    u32 low = 0;
    bool way = false, found = Spot(false, o) || (way = TrailSpot(o, &low));
    if (!found) {
        if (!wait) return false;
        memcpy(o, PsOrigin(Ps(E0)), 12);
    }
    g_place = !found;
    if (low) PsFlags(Ps(E1)) = (PsFlags(Ps(E1)) & ~3u) | low; // the game lets them stand up once there is room
    SetOrigin(E1, o);
    static int n;
    if (found || n++ % 100 == 0)
        Log("guest %s at %.0f %.0f %.0f, stance %u", !found ? "waits for free ground" : way ? "placed on the host's way" : "placed",
            o[0], o[1], o[2], low);
    return found;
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
u32 g_tank;
static int g_tankFull;
int g_tankOut;

// A tank the player steers, not one on a path.
u32 HostTank() {
    u32 v = Rides(E0);
    if (v >= NOBODY) return 0;
    v = Ent(v);
    u32 d = Vehicle(v);
    return d && !(G(u32, d + 0x174) & 2) && G(short, VehicleInfo(v) + 0x40) == 1 ? v : 0;
}

static bool TankSpot(u32 tank, float* out) {
    float *o = Origin(tank), yaw = Angles(tank)[1];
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
            for (int i = 2; i < g_entities && free; i++) {
                u32 e = Ent(i);
                if (InUse(e) && Vehicle(e) && hypotf(Origin(e)[0] - up[0], Origin(e)[1] - up[1]) < 300) free = false;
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

// The player's tank has a model for looking out of it, without the gun; the other player should see the whole tank.
static u8 FullModel(u8 m) {
    std::string n = Str(ModelName(m));
    size_t at = n.find("_viewmodel");
    if (at == n.npos) return m;
    n.erase(at, 10);
    for (int i = 1; i < 256; i++)
        if (ModelName(i) && n == Str(ModelName(i))) return i;
    return m;
}

// Gets in, or out.
static void UseVehicle(u32 v, u32 player) {
    ((void(__cdecl*)(u32, u32, u32))0x512f00)(v, player, player);
}

// The cannon this player is on. It holds them as a ride does, but only them.
u32 Cannon(u32 player) {
    u32 v = Rides(player);
    if (v >= NOBODY) return 0;
    v = Ent(v);
    return Vehicle(v) && Rides(v) == Number(player) && G(short, VehicleInfo(v) + 0x40) == 4 ? v : 0;
}

void LeaveCannon(u32 player) {
    u32 v = Cannon(player);
    if (!v) return;
    // as when they press the key: the mission's script waits for this to clear up after them
    __asm__ volatile("pushl %0\n xorl %%eax,%%eax\n movl $0x467450,%%ecx\n call *%%ecx\n movl $0x46f000,%%ecx\n"
                     "call *%%ecx\n pushl %2\n pushl $0\n pushl %1\n movl $1,%%eax\n movl $0x46d0f0,%%ecx\n"
                     "call *%%ecx\n addl $16,%%esp"
                     :
                     : "b"((u32)EntNo(player)), "S"((u32)EntNo(v)), "D"((u32)G(u16, 0x1c7f0e4))
                     : "eax", "ecx", "edx", "memory", "cc");
    UseVehicle(v, player);
    Log("player %d is off cannon %d", Number(player) + 1, EntNo(v));
}

// Whether the mission has put this player on a truck, a boat or the like.
bool Riding(u32 player) {
    return Link(player) && !Cannon(player);
}

static void LeaveTank() {
    if (!g_tank) return;
    if (Rides(E1) != NOBODY) UseVehicle(g_tank, E1);
    ((void(__cdecl*)(u32))0x4ef570)(TankNo());
    g_tank = 0;
    Log("the guest's tank is gone");
}

// A tank like the host's, beside it, with the guest inside.
static bool GiveTank(u32 t) {
    float o[3];
    if (!TankSpot(t, o)) {
        Log("no room for a second tank");
        return false;
    }
    if (Link(E1)) Detach(E1);
    const char* name = (const char*)VehicleInfo(t);
    u32 v = ((u32(__cdecl*)())0x4d7a30)();
    Model(v) = FullModel(Model(t));
    memcpy(Origin(v), o, 12);
    memcpy(Angles(v), Angles(t), 12);
    ((void(__cdecl*)(u32, const char*, int))0x511af0)(v, name, 0);
    g_tankFull = std::max(Health(t), 3000);
    Health(v) = g_tankFull;
    g_tankOut = 0;
    g_tank = v;
    g_place = false;
    // copied from the host on joining
    PsSeat(Ps(E1)) &= ~0x60000;
    Rides(E1) = NOBODY;
    UseVehicle(v, E1);
    Look();
    Log("the guest's own %s, entity %d at %.0f %.0f %.0f, health %d", name, EntNo(v), o[0], o[1], o[2], g_tankFull);
    return true;
}

// The guest's tank is never destroyed: it is knocked out for a while, and mends when nothing hits it.
static void TankHealth() {
    static int was, hurt;
    int now = g_time;
    int& h = Health(g_tank);
    if (h < was) {
        hurt = now;
        Log("the guest's tank is hit, health %d", h - g_tankFull + 2000);
    }
    if (now < hurt) hurt = now;
    if (!g_tankOut && h < g_tankFull - 2000) {
        g_tankOut = now + 15000;
        Each(1, "Your tank is knocked out for 15 seconds.", "Your friend's tank is knocked out for 15 seconds.");
    }
    if (g_tankOut) {
        h = g_tankFull;
        if (now > g_tankOut || g_tankOut - now > 15000) {
            g_tankOut = 0;
            Each(1, "Your tank is running again.", "Your friend's tank is running again.");
        }
    } else if (h < g_tankFull && now - hurt > 8000)
        h = g_tankFull;
    was = h;
}

// Each server frame; true: the guest is in a tank of their own.
static bool Tank() {
    static int retry;
    int now = g_time;
    u32 t = HostTank();
    if (now < retry - 5000) retry = 0;
    if (!t) {
        if (g_tank) {
            LeaveTank();
            g_place = true;
        }
        return false;
    }
    if (g_tank) {
        TankHealth();
        return true;
    }
    if (now < retry) return false;
    retry = now + 1000;
    return GiveTank(t);
}

static float g_seat[3]; // the guest's place on the ride, along the axes of the point the host is attached to

// The point an entity is attached to: three axes, then the place.
static void RideAxis(u32 ent, float* m) {
    __asm__ volatile("pushl %1\n call *%2\n addl $4,%%esp"
                     : "+a"(ent)
                     : "S"(m), "D"(0x4d6ad0)
                     : "ecx", "edx", "memory", "cc");
}

// A player can still be marked as being on a machine gun that has no user any more, or that the friend took over. The
// game then puts "the gun's user" beside it, which is nobody, and crashes. Only a gun that this player really has goes
// on to the game.
extern "C" u32 __cdecl GunIsMine(u32 ent, u32 gun) {
    if (Rides(gun) == Number(ent)) return 1;
    u32 ps = Ps(ent);
    PsSeat(ps) &= ~0x300u;
    PsGun(ps) = 0;
    PsGunEnt(ps) = NOBODY;
    OnGun(ent) = 0;
    Log("player %d let go of machine gun %d, its user is %d", Number(ent) + 1, Number(gun), Rides(gun));
    return 0;
}

extern "C" void hGun();
__asm__(".globl _hGun\n"
        "_hGun:\n"
        " pushl %eax\n"
        " pushl %eax\n"
        " pushl %esi\n"
        " call _GunIsMine\n"
        " addl $8,%esp\n"
        " testl %eax,%eax\n"
        " popl %eax\n"
        " je 1f\n"
        " movl $0x51b5c0,%ecx\n"
        " jmp *%ecx\n"
        "1:\n"
        " ret\n");

// The game puts an attached player exactly on the point.
static void __cdecl hRide(u32 ent) {
    ((void(__cdecl*)(u32))0x4d6ec0)(ent);
    if (ent != E1 || g_tank || Cannon(E1)) return;
    float m[12];
    RideAxis(ent, m);
    for (int i = 0; i < 3; i++) {
        float d = m[i] * g_seat[0] + m[3 + i] * g_seat[1] + m[6 + i] * g_seat[2];
        BodyAt(ent)[i] += d;
        Origin(ent)[i] += d;
    }
}

// ---- a player who is down where the other one cannot get in, as when a bunker is blown up and rubble closes it

// All ground from where one can walk to player n, some of it each server frame. True once that has come to an
// end and the other player is not there.
bool ShutIn(int n) {
    struct Cell {
        int x, y;
        float z;
        bool flat;
    };
    static const int GRID = 16, MOST = 3000, EACH = 30, CLIMB = 50; // a door is wider than the player by more than GRID
    static std::vector<Cell> cells;
    static std::set<std::tuple<int, int, int>> seen;
    static size_t next;
    static float from[3];
    static int who, last, rest;
    int now = g_time;
    bool fresh = who != n || now < last || now - last > 500;
    who = n;
    last = now;
    if (fresh) rest = 0;
    if (!fresh && now < rest) return false;
    if (fresh || cells.empty()) {
        cells.clear();
        seen.clear();
        next = 0;
        memcpy(from, PsOrigin(Ps(Ent(n))), 12);
        float up[3] = {from[0], from[1], from[2] + 18}, dn[3] = {from[0], from[1], from[2] - 2000};
        Tr t;
        Trace(t, up, dn, 12);
        if (!t.in() && t.frac < 1) from[2] = up[2] - 2018 * t.frac + 0.25f; // may have been hit in a jump
        cells.push_back({0, 0, from[2], true});
        seen.insert({0, 0, 0});
    }
    bool open = false;
    for (int k = 0; k < EACH && next < cells.size() && !open; k++) {
        Cell c = cells[next++];
        float x = from[0] + c.x * GRID, y = from[1] + c.y * GRID;
        for (int i = 0; i < 4 && !open; i++) {
            Cell to = {c.x + (i == 0) - (i == 1), c.y + (i == 2) - (i == 3), 0, true};
            // Crawling over a step, jumping, or dropping down from higher ground. Rubble can be a shell that only stops
            // those who come from outside, so this looks from there to here.
            for (float up : {2.f, 18.f, 30.f, 40.f, 60.f, 120.f}) {
                float a[3] = {x, y, c.z + up}, b[3] = {from[0] + to.x * GRID, from[1] + to.y * GRID, a[2]};
                float dn[3] = {b[0], b[1], b[2] - 2000}, tall = up > 18 ? 48 : 30 - up; // 30: lying down
                Tr t;
                Trace(t, b, dn, tall);
                if (t.in()) continue;
                bool ground = t.frac < 1;
                to.z = b[2] - 2000 * t.frac + 0.25f;
                to.flat = t.up() >= 0.7f;
                Trace(t, b, a, tall);
                if (t.frac < 1 && t.ladder()) open = true;
                if (t.in() || t.frac < 1) continue;
                float feet[3] = {x, y, c.z + 12};
                Trace(t, a, feet, tall); // from outside one stands on the rubble, and does not get under it
                if (t.in() || t.frac < 1) continue;
                if (!ground) open = true;
                if (open) break;
                // too high or too steep to climb: a jump gets the feet over what is 39 higher, and what stands in the
                // way counts too, as the tailgate of a truck. Beside where they lie a hand from below is enough.
                float rise = c.z + up - to.z;
                if (rise > CLIMB && ((c.x || c.y) || to.z < c.z - 100)) {
                    if (rise > 62) continue;
                    float low[3] = {b[0], b[1], to.z + 18}, on[3] = {x, y, to.z + 18};
                    Trace(t, low, on, 40, VAULT);
                    if (!t.in() && t.frac == 1) continue;
                }
                if (to.z < c.z - 1 && !c.flat) continue;
                if (seen.insert({to.x, to.y, (int)lroundf((to.z - from[2]) / 32)}).second) cells.push_back(to);
                break;
            }
        }
    }
    if (cells.size() > MOST) open = true;
    if (!open && next < cells.size()) return false;
    float o[3];
    memcpy(o, PsOrigin(Ps(Ent(!n))), 12);
    {
        float up[3] = {o[0], o[1], o[2] + 18}, dn[3] = {o[0], o[1], o[2] - 100}; // not where a jump gets them
        Tr t;
        Trace(t, up, dn, 12);
        if (!t.in() && t.frac < 1) o[2] = up[2] - 118 * t.frac;
    }
    for (size_t i = 0; i < cells.size() && !open; i++) {
        float a[3] = {o[0], o[1], o[2] + 40};
        float b[3] = {from[0] + cells[i].x * GRID, from[1] + cells[i].y * GRID, cells[i].z + 40};
        if (hypotf(a[0] - b[0], a[1] - b[1]) >= 100 || b[2] - a[2] >= 40 || a[2] - b[2] >= 80) continue;
        Tr t;
        Trace(t, a, b, 12);
        open = t.frac == 1;
    }
    if (!open) Log("player %d is shut in at %.0f %.0f %.0f, %u places", n + 1, from[0], from[1], from[2], cells.size());
    cells.clear();
    rest = now + 1000;
    return !open;
}

static float g_hostAt[3]; // in the last frame

bool Bring(int n) {
    if (u32 t = g_tank ? HostTank() : 0) {
        float o[3];
        if (!TankSpot(t, o)) return false;
        LeaveTank();
        return GiveTank(t);
    }
    if (Riding(E0) || Riding(E1)) return false;
    LeaveCannon(Ent(n));
    // off a machine gun
    u32 e = Ent(n), p = Ps(e), gun = PsGunEnt(p);
    float o[3];
    if (!n && !Spot(false, o, E1)) return false;
    if ((PsSeat(p) & 0x300) && gun < NOBODY && Rides(Ent(gun)) == Number(e)) CallDI(0x51b3d0, Ent(gun));
    if (n) {
        if (!Place(false)) return false;
        Look();
    } else {
        SetOrigin(E0, o);
        memcpy(g_hostAt, o, 12); // the guest need not follow
        g_trail.clear();
        Log("host placed beside the guest at %.0f %.0f %.0f", o[0], o[1], o[2]);
    }
    memset(PsVelocity(p), 0, 12);
    return true;
}

// Each server frame.
void Follow() {
    if (Tank()) return;
    u32 p0 = Ps(E0), p1 = Ps(E1), l0 = Riding(E0) ? Link(E0) : 0;
    float *last = g_hostAt, *h = PsOrigin(p0);
    bool jump = hypotf(h[0] - last[0], h[1] - last[1]) + fabsf(h[2] - last[2]) > 250;
    memcpy(last, h, 12);
    static u32 on[2];
    for (int n = 0; n < 2; n++) {
        u32 c = Cannon(Ent(n));
        if (c && c != on[n]) Log("player %d is on cannon %d", n + 1, EntNo(c));
        on[n] = c;
    }
    if (on[1]) {
        if (!l0 && !jump) return;
        LeaveCannon(E1); // the mission takes the host elsewhere
    }
    u32 l1 = Link(E1);
    if (!l0 && !l1 && (PsSeat(p1) & 0x60000)) {
        // copied from a host on a cannon on joining, or kept with a save
        PsSeat(p1) &= ~0x60000;
        G(u32, p1 + 0x568) = NOBODY;
        g_place = true;
    }
    if (jump || l0)
        g_trail.clear();
    else if (!on[0])
        Trail(h, PsFlags(p0));
    if (l0) {
        static u32 failed;
        if ((!l1 || LinkParent(l1) != LinkParent(l0) || LinkTag(l1) != LinkTag(l0)) && failed != LinkParent(l0)) {
            float o[3];
            Spot(true, o);
            SetOrigin(E1, o);
            if (!l1) Look();
            g_place = false;
            G(float, p1 + 0x8694) = G(float, p0 + 0x8694);
            G(u8, p1 + 0x8698) = G(u8, p0 + 0x8698);
            PsFlags(p1) = (PsFlags(p1) & 0xefffffff) | (PsFlags(p0) & 0x10000000);
            u32 par = LinkParent(l0);
            if (LinkTo(E1, par, LinkTag(l0))) {
                ((void(__cdecl*)(u32, int))0x4d6ca0)(E1, 0);
                failed = 0;
                float m[12];
                RideAxis(E1, m);
                for (int i = 0; i < 3; i++)
                    g_seat[i] = m[i * 3] * (o[0] - h[0]) + m[i * 3 + 1] * (o[1] - h[1]) + m[i * 3 + 2] * (o[2] - h[2]);
            } else
                failed = par;
            Log("guest %s entity %d, beside the host by %.0f %.0f %.0f", failed ? "cannot ride" : "rides", EntNo(par),
                o[0] - h[0], o[1] - h[1], o[2] - h[2]);
        }
        return;
    }
    if (l1) {
        Detach(E1);
        PsFlags(p1) &= 0xefffffff;
        // what puts the weapons away during a ride; the second is copied from a riding host on joining
        G(u8, p1 + 0x8698) = G(u8, p0 + 0x8698);
        PsSeat(p1) &= ~0x60000;
        G(u32, p1 + 0x568) = NOBODY;
        Log("the host got off");
        Place();
        Look();
        GunAgain();
    } else if (jump) {
        // the mission moved the host
        Place();
        Look();
    } else if (g_place)
        Place();
}

void HookPlace() {
    HookCall(0x4e7ff6, (void*)hRide);
    HookCall(0x4e7fb7, (void*)hGun);
}
