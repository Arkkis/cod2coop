// Player 2 aims at what their own picture shows, and that is a moment old when the shot reaches the host. For their
// shots everything stands where it stood in that picture.
#include "coop.h"
#include <algorithm>

static const int FRAMES = 8, MOST = 1024, FURTHEST = 250; // server frames kept, entities, ms

struct Stand {
    bool in; // it was in the world, and got here from the frame before without a jump
    float at[3], turn[3];
};

static Stand g_was[FRAMES][MOST];
static int g_when[FRAMES], g_frames; // frame f is in place f % FRAMES
static int g_seen;                 // the time in player 2's picture at their newest command

void SeenAt(int time) {
    g_seen = time;
}

// Each server frame, before player 2's commands.
void Remember() {
    int newest = g_frames ? g_when[(g_frames - 1) % FRAMES] : 0;
    if (g_time < newest || g_time - newest > 1000) g_frames = 0;
    if (g_frames && g_time == newest) return;
    Stand *to = g_was[g_frames % FRAMES], *before = g_frames ? g_was[(g_frames - 1) % FRAMES] : 0;
    g_when[g_frames % FRAMES] = g_time;
    for (int i = 0; i < MOST; i++) {
        u32 e = Ent(i);
        Stand& s = to[i];
        s.in = i < g_entities && InUse(e) && InWorld(e);
        if (!s.in) continue;
        memcpy(s.at, Origin(e), 12);
        memcpy(s.turn, Angles(e), 12);
        if (!before || !before[i].in) continue;
        float d = 0;
        for (int k = 0; k < 3; k++) d += fabsf(s.at[k] - before[i].at[k]);
        if (d > 200) s.in = false;
    }
    g_frames++;
}

static void Relink(u32 e) {
    u32 f = 0x44b290;
    __asm__ volatile("call *%0" : "+a"(f) : "S"(e) : "ecx", "edx", "memory", "cc");
    ((void(__cdecl*)(u32))0x44b2d0)(e);
}

struct Moved {
    u32 e;
    float at[3], turn[3], back[3];
};

static Moved g_moved[MOST];
static int g_nMoved;

// Where an entity stood between frames f and f + 1.
static bool StoodAt(int i, int f, float part, float* at, float* turn) {
    for (int k = f; k < g_frames; k++)
        if (!g_was[k % FRAMES][i].in) return false;
    const Stand &a = g_was[f % FRAMES][i], &b = g_was[(f + 1) % FRAMES][i];
    for (int k = 0; k < 3; k++) {
        at[k] = a.at[k] + (b.at[k] - a.at[k]) * part;
        turn[k] = a.turn[k] + remainderf(b.turn[k] - a.turn[k], 360) * part;
    }
    return true;
}

// Everything back to player 2's picture. shift: how far the shooter's own ride has come since.
static void Rewind(u32 shooter, float* shift) {
    g_nMoved = 0;
    shift[0] = shift[1] = shift[2] = 0;
    int t = std::max(g_seen, g_time - FURTHEST), f = g_frames - 2;
    if (g_frames < 2 || t >= g_when[(g_frames - 1) % FRAMES]) return;
    int oldest = std::max(0, g_frames - FRAMES);
    while (f > oldest && g_when[f % FRAMES] > t) f--;
    int t0 = g_when[f % FRAMES], t1 = g_when[(f + 1) % FRAMES];
    float part = std::min(1.f, std::max(0.f, (float)(t - t0) / (t1 - t0)));
    float at[3], turn[3];
    if (Link(shooter) && StoodAt(EntNo(shooter), f, part, at, turn))
        for (int k = 0; k < 3; k++) shift[k] = at[k] - Origin(shooter)[k];
    for (int i = 0; i < g_entities && i < MOST; i++) {
        u32 e = Ent(i);
        if (e == E1 || e == shooter || !InUse(e) || !InWorld(e) || !StoodAt(i, f, part, at, turn)) continue;
        float d = 0;
        for (int k = 0; k < 3; k++)
            d += fabsf(at[k] - Origin(e)[k]) + fabsf(remainderf(turn[k] - Angles(e)[k], 360));
        if (d < 0.5f) continue;
        Moved& m = g_moved[g_nMoved++];
        m.e = e;
        memcpy(m.at, Origin(e), 12);
        memcpy(m.turn, Angles(e), 12);
        memcpy(m.back, at, 12);
        memcpy(Origin(e), at, 12);
        memcpy(Angles(e), turn, 12);
        Relink(e);
    }
}

// Whatever the shot itself has moved or removed stays as it is.
static void Restore() {
    for (int i = 0; i < g_nMoved; i++) {
        Moved& m = g_moved[i];
        if (!InUse(m.e) || memcmp(Origin(m.e), m.back, 12)) continue;
        memcpy(Origin(m.e), m.at, 12);
        memcpy(Angles(m.e), m.turn, 12);
        if (InWorld(m.e)) Relink(m.e);
    }
    static int n;
    if (g_nMoved && n++ % 50 == 0)
        Log("a shot of player 2 at the picture of %d ms ago, %d things moved back for it", g_time - g_seen, g_nMoved);
}

static bool g_inShot; // a shot goes on through thin walls by calling itself

static bool Theirs(u32 shooter) {
    return !g_inShot && g_joined && shooter &&
           (shooter == E1 || (Type(shooter) != SOLDIER && Rides(shooter) == 1 && Rides(E1) == Number(shooter)));
}

typedef void(__cdecl* Bullet)(u32, u32, float*, float*, float, int, void*, int);
static Bullet oBullet;

static void __cdecl hBullet(u32 pass, u32 shooter, float* from, float* to, float power, int depth, void* wp, int x) {
    if (!Theirs(shooter)) {
        oBullet(pass, shooter, from, to, power, depth, wp, x);
        return;
    }
    g_inShot = true;
    float shift[3], a[3], b[3];
    Rewind(shooter, shift);
    for (int k = 0; k < 3; k++) {
        a[k] = from[k] + shift[k];
        b[k] = to[k] + shift[k];
    }
    oBullet(pass, shooter, a, b, power, depth, wp, x);
    Restore();
    g_inShot = false;
}

typedef void(__cdecl* Melee)(u32, float*, u32, u32, u32);
static Melee oMelee;

// view: three axes, then the eye.
static void __cdecl hMelee(u32 who, float* view, u32 a, u32 b, u32 c) {
    if (!Theirs(who)) {
        oMelee(who, view, a, b, c);
        return;
    }
    g_inShot = true;
    float shift[3], eye[3];
    memcpy(eye, view + 9, 12);
    Rewind(who, shift);
    for (int k = 0; k < 3; k++) view[9 + k] += shift[k];
    oMelee(who, view, a, b, c);
    memcpy(view + 9, eye, 12);
    Restore();
    g_inShot = false;
}

void HookLag() {
    oBullet = (Bullet)Hook(0x531340, (void*)hBullet, 8, "\x83\xec\x5c\x83\x7c\x24\x74\x0c");
    oMelee = (Melee)Hook(0x530f80, (void*)hMelee, 5, "\x83\xec\x30\x53\x55");
}
