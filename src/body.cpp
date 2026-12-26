// The players' bodies move like the soldiers: the soldiers' animations, picked from what the player does.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>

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

void Animate() { // each server frame

    static struct {
        u32 tree;
        int pose, state, shot, begin, last, held;
        float rate, pitch, v, at;
    } s[2];

    int now = g_time;
    for (int n = 0; n < 2; n++) {
        u32 e = Ent(n), p = Ps(e), t = Tree(e);
        if (!p || !Model(e)) continue;
        auto& a = s[n];
        BodyPitch(e) = 0; // the body only turns; the pose looks up and down
        if (!t) {
            for (int i = 2; i < g_entities && !t; i++) {
                u32 k = Ent(i);
                if (InUse(k) && G(u8, k) == 9 && (t = TreeOf(k))) {
                    u32 set = G(u32, t);
                    if (FindPoses(set)) GiveTree(e, set);
                }
            }
            if (!(t = Tree(e))) continue;
        }
        if (!FindPoses(G(u32, t))) continue;
        if (t != a.tree || now < a.last) {
            a.tree = t;
            a.pose = -1;
            a.shot = -10000;
        }
        a.last = now;
        int st = PsWeaponState(p), fl = PsFlags(p);
        float yaw = PsAngles(p)[1] * 0.0174533f, pitch = PsAngles(p)[0], vx = PsVelocity(p)[0],
              vy = PsVelocity(p)[1];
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
                : PsAim(p) > 0.3f || now - a.shot < 3000 ? AIM
                                                                   : STAND;
        int w = PsWeapon(p);
        u32 def = w ? WeaponDef(w) : 0;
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

void Hands(int n) { // the body holds the weapon the player holds
    u32 e = Ent(n), p = Ps(e);
    if (!p || !Model(e)) return;
    int w = PsWeapon(p), want = 0, slot = -1;
    bool changed = false;
    if (const char* m = w ? G(const char*, WeaponDef(w) + 0x1b4) : 0)
        if (*m)
            for (int i = 1; i < 256 && !want; i++)
                if (!_stricmp(Str(ModelName(i)), m)) want = i;
    for (int i = 0; i < 7; i++) {
        const char* tag = Str(PartTags(e)[i]);
        u8& m = Parts(e)[i];
        if (!_stricmp(tag, "tag_weapon_right") && slot < 0)
            slot = i;
        else if (m && !_strnicmp(tag, "tag_weapon", 10)) {
            m = 0;
            changed = true;
        }
    }
    if (slot < 0 && want)
        for (int i = 0; i < 7 && slot < 0; i++)
            if (!Parts(e)[i] && !PartTags(e)[i]) {
                slot = i;
                u32 s = G(u16, 0x1c7f154);
                PartTags(e)[i] = s;
                KeepStr(s);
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

void Share() { // a weapon one player picks up goes to the other one too, while they have a hand free for it
    static u32 had[2][4];
    static bool was;
    u32 p[2] = {Ps(E0), Ps(E1)};
    u32 got[2][4];
    for (int n = 0; n < 2; n++)
        for (int i = 0; i < 4; i++) {
            u32 b = PsWeapons(p[n])[i];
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
            if (!(got[n][w >> 5] >> (w & 31) & 1) || (PsWeapons(o)[(w >> 5)] >> (w & 31) & 1) ||
                !(d = WeaponDef(w)))
                continue;
            if (G(u32, d + 0x84) || G(int, d + 0x80) < 1 || G(int, d + 0x80) > 2 ||
                (PsSlots(o)[1] && PsSlots(o)[2]))
                continue; // the two slots for guns only
            bool empty = !PsWeapon(o) || (!PsSlots(o)[1] && !PsSlots(o)[2]);
            {
                u32 a = w, c = o, f = 0x531e30;
                __asm__ volatile("call *%2" : "+a"(a), "+c"(c), "+r"(f) : : "edx", "memory", "cc");
            }
            int more = G(int, d + 0x1c0) - PsAmmo(o)[G(int, d + 0x1c8)];
            if (more > 0) {
                u32 a = Ent(!n), f = 0x520e40;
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

void Sample(int k) {
    auto& a = g_track[k];
    u32 p = Ps(Ent(k));
    int t = G(int, p);
    float v[4] = {PsOrigin(p)[0], PsOrigin(p)[1], PsOrigin(p)[2], PsAngles(p)[1]};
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

void Smooth(int k) {
    auto& a = g_track[k];
    u32 e = Ent(k);
    if (Link(e)) a.n = 0;
    MoveKind(e) = TurnKind(e) =
        1; // drawn between two snapshots like a soldier, not ahead along a guessed path
    if (a.n < 2) {
        a.m = 0;
        return;
    }
    int now = g_time, low = a.behind[a.m++ % 40] = a.h[(a.n - 1) & 15].t - now;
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
    for (int j = 0; j < 3; j++) BodyAt(e)[j] = x.v[j] + (y.v[j] - x.v[j]) * w;
    BodyYaw(e) = x.v[3] + remainderf(y.v[3] - x.v[3], 360) * w + g_turn[k];
}
