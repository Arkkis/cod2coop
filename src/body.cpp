// The players' bodies move like the soldiers: the soldiers' animations, picked from what the player does.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>

static const char* AnimName(u32 set, int i) {
    return G(u16, set + 0xc + i * 8) ? ""
           : G(u32, set + 8)         ? G(char*, G(u32, set + 8) + i * 4)
                                     : G(char*, G(u32, set + 0x10 + i * 8) + 0x24);
}

static void GiveTree(u32 e, u32 set) {
    u32 a = (u32)&set, c = 0x4f7540;
    __asm__ volatile("pushl %2\n call *%%ecx\n addl $4,%%esp" : "+a"(a), "+c"(c) : "r"(e) : "edx", "memory", "cc");
}

// This animation and no other under root.
static void Knob(u32 tree, int anim, int root, float time, float rate, int restart) {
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

// This animation as well, by weight.
static void Blend(u32 tree, int anim, float weight, float time) {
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

// The game does not do this for every player; without it the guest sees each pose start over with every frame.
static void Advance(u32 tree, float time) {
    u32 v;
    memcpy(&v, &time, 4);
    __asm__ volatile("pushl %1\n movl $0x4781c0,%%eax\n call *%%eax\n addl $4,%%esp"
                     :
                     : "D"(&tree), "r"(v)
                     : "eax", "ecx", "edx", "memory", "cc");
}

// U...: with empty hands, G...: with a pistol, MG...: at a machine gun, OVER...: only the upper body, over the legs of
// another pose, HIT...: a flinch on top of any pose, by the side the hit came from.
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
    RUNSHOOTB,
    RUNSHOOTL,
    RUNSHOOTR,
    CRUNSHOOT,
    CRUNSHOOTB,
    CRUNSHOOTL,
    CRUNSHOOTR,
    CMELEE,
    BOLT,
    CBOLT,
    PBOLT,
    CLIMB,
    DESCEND,
    AIR,
    MGAIM,
    MGSHOOT,
    PMGAIM,
    PMGSHOOT,
    AIMER,
    GUNNER,
    OVERRELOAD,
    OVERGRELOAD,
    OVERGCRELOAD,
    OVERBOLT,
    // from here to OVERTHROW: multiplayer's, which has more kinds
    OVERCRELOAD,
    OVERPRELOAD,
    OVERAUTO,
    OVERPAUTO,
    OVERMP40,
    OVERSTEN,
    OVERGPRELOAD,
    OVERPMELEE,
    OVERGPMELEE,
    OVERPIN,
    OVERTHROW,
    HITFRONT,
    HITLEFT,
    HITBACK,
    HITRIGHT,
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
                                         "crouch_death_fetal",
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
                                         "pistol_crouchrun_loop_forward_1",
                                         "stand_shoot_run_back",
                                         "stand_shoot_run_left",
                                         "stand_shoot_run_right",
                                         "crouch_shoot_run_forward",
                                         "crouch_shoot_run_back",
                                         "crouch_shoot_run_left",
                                         "crouch_shoot_run_right",
                                         "meleecrouch_right2right",
                                         "stand_rechamber",
                                         "crouch_rechamber",
                                         "prone_rechamber",
                                         "ladder_climbup",
                                         "ladder_climbdown",
                                         "jump_down_56",
                                         "standMG42gunner_aim_forward_level",
                                         "standMG42gunner_fire_forward_level",
                                         "proneMG42gunner_aim_forward_level",
                                         "proneMG42gunner_fire_forward_level",
                                         "flak88_antitank_aimer_turnleft",
                                         "flakpanzer_gunner_idle",
                                         "reload_stand_rifle_upperbody",
                                         "pistol_stand_reload_upperbody",
                                         "pistol_crouch_reload_upperbody",
                                         "upperbody_rechamber",
                                         "pt_reload_crouch_rifle",
                                         "pt_reload_prone_rifle",
                                         "pt_reload_stand_auto",
                                         "pt_reload_prone_auto",
                                         "pt_reload_stand_auto_mp40",
                                         "pt_reload_stand_auto_sten",
                                         "pt_reload_prone_pistol",
                                         "pt_melee_prone",
                                         "pt_melee_prone_pistol",
                                         "pb_prone_aim_grenade",
                                         "pt_prone_grenade_throw",
                                         "minorpain_chest_front",
                                         "minorpain_chest_left",
                                         "minorpain_chest_back",
                                         "minorpain_chest_right"};

static float g_turn[2]; // the body runs where it goes when a pose only runs forward
static u32 g_set;
// Numbers in the set: the poses, the same poses aiming up and down, and the node above all of them.
static int g_pose[NPOSE], g_up[NPOSE], g_low[NPOSE], g_body;
static int g_flinch[2]; // the pose for a hit that was not shown yet

static int Find(const char* s) {
    for (int i = G(int, g_set + 4) - 1; i >= 0; i--) { // the players' own ones are the last
        const char* a = AnimName(g_set, i);
        if (a && !_stricmp(a, s)) return i;
    }
    return -1;
}

static int Parent(int anim) {
    return anim > 0 ? G(u16, g_set + 0xe + anim * 8) : 0;
}

// The branch right under the body that this animation is in.
static int Branch(int anim) {
    while (anim > 0 && Parent(anim) != g_body) anim = Parent(anim);
    return anim;
}

// The speed at which the animation takes this long.
static float Fit(int anim, int ms) {
    if (anim < 0 || ms < 100 || G(u16, g_set + 0xc + anim * 8)) return 1;
    float perSecond = G(float, G(u32, g_set + 0x10 + anim * 8) + 8), rate = perSecond > 0 ? 1000 / (perSecond * ms) : 1;
    return rate < 0.6f ? 0.6f : rate > 1.6f ? 1.6f : rate;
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
    for (int k = g_pose[STAND]; k; k = Parent(k)) g_body = k;
    return true;
}

// ---- the players' own set: the soldiers' animations, and at the end those that the map or the campaign leaves out.
// It stands behind the game's own sets in their table, on both computers alike: the stream names a set by its number.
// The soldiers keep theirs.
static const int SETS = 0x82d4dc; // from 1 on
#define g_sets G(int, 0x82d6e0)
static u32 g_own[2 * 8192];

static u32 Node(int i) {
    return (u32)g_own + 0xc + i * 8;
}

// A bone's movement in a loaded animation: its places, and then its turns.
static u32 Bone(u32 parts, const char* name) {
    for (int i = 0; i < G(u16, parts + 0xe); i++)
        if (!_stricmp(Str(G(u16, G(u32, parts + 0x10) + i * 2)), name)) return G(u32, parts + 0x18) + i * 8;
    return 0;
}

// The turns of a bone, four numbers each.
static short* Turns(u32 bone, int& n) {
    u32 r = bone ? G(u32, bone + 4) : 0;
    n = r ? G(u16, r) + 1 : 0;
    return n > 1 ? G(short*, r + 4) : (short*)(r + 4);
}

// Multiplayer turns the spine from the ground up, the campaign from the hips up: takes the hips of the pose below out.
static void FromHips(u32 parts, int below) {
    u32 spine = Bone(parts, "j_spine1"), hips = Bone(parts, "j_mainroot");
    if (!hips && below >= 0) hips = Bone(G(u32, g_set + 0x10 + below * 8), "j_mainroot");
    if (!spine || !hips || !G(u32, spine)) return; // without places it was done before
    G(u32, spine) = 0;
    int n, m;
    short *q = Turns(spine, n), *h = Turns(hips, m);
    if (!m) return;
    const float ONE = 0x7fff;
    float x = -h[0] / ONE, y = -h[1] / ONE, z = -h[2] / ONE, w = h[3] / ONE;
    for (; n > 0; n--, q += 4) {
        float a = q[0], b = q[1], c = q[2], d = q[3];
        q[0] = (short)lroundf(w * a + x * d + y * c - z * b);
        q[1] = (short)lroundf(w * b - x * c + y * d + z * a);
        q[2] = (short)lroundf(w * c + x * b - y * a + z * d);
        q[3] = (short)lroundf(w * d - x * a - y * b - z * c);
    }
}

u32 BodySet() {
    static int slot;
    if (slot && g_sets == slot && G(u32, SETS + slot * 4) == (u32)g_own) return (u32)g_own;
    slot = 0;
    u32 from = 0;
    for (int i = 1; i <= g_sets; i++) {
        u32 k = G(u32, SETS + i * 4);
        if (k && (!from || G(int, k + 4) > G(int, from + 4))) from = k;
    }
    if (!from || g_sets >= 127 || !FindPoses(from)) return 0;
    int n = G(int, from + 4), body = g_body, kids = G(u16, from + 0xc + body * 8);
    int first = G(u16, from + 0x12 + body * 8);
    int whole[NPOSE], arms[NPOSE], w = 0, a = 0;
    for (int i = 0; i < NPOSE; i++) {
        if (Find(kPose[i]) >= 0 || i >= HITFRONT) continue;
        if (i >= OVERRELOAD)
            arms[a++] = i;
        else
            whole[w++] = i;
    }
    if (n + kids + 2 + w + a > 8000) return 0;
    memcpy(g_own, (void*)from, 0xc + n * 8);
    g_own[2] = 0; // the names are in the animations
    // a group's members stand in a row: the body's move to the end, to have room for two more
    int to = n;
    G(u16, Node(body) + 6) = to;
    for (int i = 0; i < kids; i++, to++) {
        memcpy((void*)Node(to), (void*)Node(first + i), 8);
        int k = G(u16, Node(to)), c = G(u16, Node(to) + 6);
        for (int j = 0; j < k; j++) G(u16, Node(c + j) + 2) = to;
    }
    int next = to + (w > 0) + (a > 0);
    for (int g = 0; g < 2; g++) {
        int k = g ? a : w;
        if (!k) continue;
        kids++;
        G(u16, Node(to)) = k;
        G(u16, Node(to) + 2) = body;
        G(u16, Node(to) + 4) = 0;
        G(u16, Node(to) + 6) = next;
        for (int i = 0; i < k; i++, next++) {
            G(u16, Node(next)) = 0;
            G(u16, Node(next) + 2) = to;
            int pose = (g ? arms : whole)[i];
            u32 parts = ((u32(__cdecl*)(const char*, u32))0x474f10)(kPose[pose], 0x452f40);
            G(u32, Node(next) + 4) = parts;
            if (!parts || pose < OVERCRELOAD) continue;
            bool lying = pose == OVERPRELOAD || pose == OVERPAUTO || pose >= OVERGPRELOAD;
            FromHips(parts, g_pose[lying ? PRONE : pose == OVERCRELOAD ? CROUCH : AIM]);
        }
        to++;
    }
    G(u16, Node(body)) = kids;
    g_own[1] = next;
    slot = ++g_sets;
    G(u32, SETS + slot * 4) = (u32)g_own;
    g_set = 0;
    Log("players' animations: set %d, %d and %d more", slot, n, next - n);
    return (u32)g_own;
}

static int WithPistol(int q, bool back) {
    switch (q) {
    case STAND:
    case AIM:
        return GAIM;
    case SHOOT:
    case AUTO:
        return GSHOOT;
    case RELOAD:
        return GRELOAD;
    case MELEE:
        return GMELEE;
    case CROUCH:
        return GCROUCH;
    case CSHOOT:
    case CAUTO:
        return GCSHOOT;
    case CRELOAD:
        return GCRELOAD;
    case RUN:
    case RUNL:
    case RUNR:
        return back ? q : GRUN;
    case CRUN:
    case CRUNL:
    case CRUNR:
        return GCRUN;
    }
    return q;
}

static int BareHanded(int q, float speed) {
    if (q == STAND || q == AIM) return UIDLE;
    if (q >= WALK && q <= RUNSHOOT) return speed < 100 ? UWALK : URUN;
    return q == CROUCH ? UCROUCH : q;
}

// How multiplayer reloads this weapon, or 0: as a rifle.
static int ReloadKind(u32 def) {
    const char* s = G(const char*, def);
    if (!_strnicmp(s, "mp40", 4)) return OVERMP40;
    if (!_strnicmp(s, "sten", 4)) return OVERSTEN;
    for (const char* k : {"bar", "bren", "m1carbine", "mp44", "thompson", "ppsh", "pps42"})
        if (!_strnicmp(s, k, strlen(k))) return OVERAUTO;
    return 0;
}

// A save holds the players as the game knows them, without animations.
void HideTrees(bool on) {
    static u32 kept[2];
    for (int n = 0; n < 2; n++) {
        if (on) kept[n] = Tree(Ent(n));
        Tree(Ent(n)) = on ? 0 : kept[n];
    }
}

// A player was hit from this direction.
void Flinch(int n, const float* dir) {
    float from = dir ? atan2f(-dir[1], -dir[0]) * 57.29578f - PsAngles(Ps(Ent(n)))[1] : 0;
    g_flinch[n] = HITFRONT + ((int)floorf(from / 90 + 0.5f) & 3);
}

// Where a bone of this entity is: three axes, then the place.
static bool BoneAt(u32 ent, const char* name, float* m) {
    int no = G(short, 0x74a980 + EntNo(ent) * 2), at = -1, before = 0;
    if (!no) return false;
    u32 obj = 0x74c200 + no * 100;
    for (int i = 0; i < G(u8, obj + 0x18) && at < 0; i++) {
        u32 parts = G(u32, G(u32, obj + 0x1c + i * 4));
        int n = G(short, parts);
        for (int j = 0; j < n && at < 0; j++)
            if (!_stricmp(Str(G(u16, G(u32, G(u32, parts + 4)) + j * 2)), name)) at = before + j;
        before += n;
    }
    if (at < 0) return false;
    __asm__ volatile("pushl %1\n pushl %2\n movl $0x4d74b0,%%ecx\n call *%%ecx\n addl $8,%%esp"
                     : "+a"(at)
                     : "S"(m), "D"(ent)
                     : "ecx", "edx", "memory", "cc");
    return true;
}

// Where the game's own crew sits at this cannon, and how: the pose, or -1.
static int CannonSeat(u32 cannon, float* at, float& yaw) {
    float m[12];
    if (BoneAt(cannon, "driver_flak", m)) { // the one with four barrels
        memcpy(at, m + 9, 12);
        yaw = atan2f(m[1], m[0]) * 57.29578f;
        return GUNNER;
    }
    if (!BoneAt(cannon, "tag_turret", m)) return -1;
    static const float seat[3] = {-3.96f, -47.26f, -30.3f}; // where that animation starts, and turned by 90
    for (int j = 0; j < 3; j++) at[j] = m[9 + j] + m[j] * seat[0] + m[3 + j] * seat[1] + m[6 + j] * seat[2];
    yaw = atan2f(m[1], m[0]) * 57.29578f + 90;
    return AIMER;
}

// Each server frame.
void Animate() {

    static struct {
        u32 tree;
        int pose, state, shot, begin, last, held;
        float rate, pitch, v, at;
        int over, ms, air, flinch; // the upper body's pose, how long the weapon's action takes, since when in the air
    } s[2];

    int now = g_time;
    for (int n = 0; n < 2; n++) {
        u32 e = Ent(n), p = Ps(e), t = Tree(e);
        if (!p || !Model(e)) continue;
        auto& a = s[n];
        BodyPitch(e) = 0; // the body only turns; the pose looks up and down
        u32 set = BodySet();
        if (!set) continue;
        if (!t || G(u32, t) != set) {
            GiveTree(e, set);
            if (!(t = Tree(e))) continue;
            a.tree = 0;
        }
        if (!FindPoses(set)) continue;
        if (t != a.tree || now < a.last) {
            a.tree = t;
            a.pose = -1;
            a.shot = -10000;
            a.over = -1;
            a.air = a.flinch = 0;
        }
        a.last = now;
        int st = PsWeaponState(p), fl = PsFlags(p);
        float yaw = PsAngles(p)[1] * 0.0174533f, pitch = PsAngles(p)[0], vx = PsVelocity(p)[0], vy = PsVelocity(p)[1];
        float f = vx * cosf(yaw) + vy * sinf(yaw), l = vy * cosf(yaw) - vx * sinf(yaw), v = hypotf(vx, vy);
        if (pitch > 180) pitch -= 360;
        bool prone = fl & 1, crouch = fl & 2, move = v > 12, side = fabsf(l) > fabsf(f) * 1.5f;
        bool fired = st == 3 && a.state != 3;
        if (st == 3) a.shot = now;
        if (fired) a.begin = now;
        bool shoot = now - a.shot < 300, autof = st == 3 && now - a.begin > 250;
        bool reload = st >= 5 && st <= 9, melee = st == 10 || st == 11, grenade = st >= 12 && st <= 16;
        bool bolt = st == 4;
        // rounds that go in one by one (7: the start of that) have no fixed time
        if (st != a.state && !(reload && a.state >= 5 && a.state <= 9)) a.ms = st == 7 ? 0 : PsWeaponTime(p);
        a.state = st;
        int w = PsWeapon(p);
        u32 def = w ? WeaponDef(w) : 0;
        bool pistol = def && G(int, def + 0x7c) == 4;
        bool gun = PsSeat(p) & 0x300, ladder = fl & 0x20;
        float seat[3], turn;
        int crew = Cannon(e) ? CannonSeat(Cannon(e), seat, turn) : -1;
        if (crew >= 0 && g_pose[crew] < 0) crew = -1;
        a.air = PsGround(p) != (int)NOBODY || ladder || gun || prone || Link(e) ? 0 : a.air ? a.air : now;
        bool air = a.air && now - a.air >= 100 && g_pose[AIR] >= 0;
        int way = side ? l > 0 ? 2 : 3 : f < 0 ? 1 : 0; // forward, back, left, right, as the poses are listed
        bool down = g_down[n] || (n && g_over);
        int q, over = -1;
        float rate = 1;
        if (down)
            q = DOWN;
        else if (crew >= 0)
            q = crew;
        else if (gun) {
            bool fire = PsButtons(p) & 1;
            q = prone ? fire ? PMGSHOOT : PMGAIM : fire ? MGSHOOT : MGAIM;
        } else if (ladder) {
            float up = PsVelocity(p)[2];
            q = up < -5 && g_pose[DESCEND] >= 0 ? DESCEND : g_pose[CLIMB] >= 0 ? CLIMB : WALK;
            rate = fabsf(up) / 60;
        } else if (prone) {
            q = reload ? PRELOAD : autof ? PAUTO : bolt ? PBOLT : shoot ? PSHOOT : move ? CRAWL : PRONE;
            if (q == CRAWL) rate = v / 25;
        } else if (melee)
            q = crouch ? CMELEE : MELEE;
        else if (grenade)
            q = crouch ? CTHROW : THROW;
        else if (air)
            q = AIR;
        else if (crouch) {
            q = move     ? (shoot ? CRUNSHOOT : CRUN) + way
                : reload ? CRELOAD
                : autof  ? CAUTO
                : bolt   ? CBOLT
                : shoot  ? CSHOOT
                         : CROUCH;
            if (move) rate = v / 120;
        } else if (move) {
            q = shoot ? way ? RUNSHOOTB + way - 1 : RUNSHOOT : way ? RUN + way : v < 100 ? WALK : RUN;
            rate = v / (q == WALK ? 60 : 180);
        } else
            q = reload                                   ? RELOAD
                : autof                                  ? AUTO
                : bolt                                   ? BOLT
                : shoot                                  ? SHOOT
                : PsAim(p) > 0.3f || now - a.shot < 3000 ? AIM
                                                         : STAND;
        bool able = !down && crew < 0 && !gun && !ladder && w, free = able && !prone && !melee && !grenade;
        if (able && prone && (melee || grenade))
            over = melee ? pistol ? OVERGPMELEE : OVERPMELEE : st < 15 ? OVERPIN : OVERTHROW;
        else if (able && reload && (prone || free)) {
            int kind = pistol ? 0 : ReloadKind(def);
            if (prone)
                over = pistol ? OVERGPRELOAD : kind ? OVERPAUTO : move ? OVERPRELOAD : -1;
            else if (kind)
                over = kind;
            else if (move || air)
                over = pistol ? crouch ? OVERGCRELOAD : OVERGRELOAD : crouch ? OVERCRELOAD : OVERRELOAD;
            if (free && !pistol && (move || air) && g_pose[over] < 0) over = OVERRELOAD;
        } else if (free && !pistol && ((bolt && (move || air)) || st == 1))
            over = OVERBOLT; // also the hand on a weapon just taken out
        if (over >= 0 && g_pose[over] < 0) over = -1;
        bool loads = over >= 0 && reload;
        if (over >= 0 && prone) {
            q = move ? CRAWL : PRONE;
            rate = move ? v / 25 : 1;
        } else if (loads) {
            if (q == RELOAD) q = AIM;
            if (q == CRELOAD) q = CROUCH;
            // the legs run on without the shooting pose's arms
            if (q >= CRUNSHOOT && q <= CRUNSHOOTR) q += CRUN - CRUNSHOOT;
            if (q == RUNSHOOT) q = RUN;
            if (q >= RUNSHOOTB && q <= RUNSHOOTR) q += RUNB - RUNSHOOTB;
        }
        float to = 0;
        // a pistol
        if (pistol && crew < 0) {
            int u = WithPistol(q, f < 0 && !side);
            if (g_pose[u] >= 0) {
                q = u;
                if (q == GRUN) rate = v / 200;
                if (q == GRUN || q == GCRUN) to = atan2f(l, f) * 57.29578f;
            }
        }
        if (!w && crew < 0) {
            int u = BareHanded(q, v);
            if (g_pose[u] >= 0) {
                q = u;
                if (u == UWALK || u == URUN) {
                    rate = v / (u == UWALK ? 60 : 180);
                    to = atan2f(l, f) * 57.29578f;
                }
            }
        }
        if (ladder && !down) // to the rungs
            to = atan2f(-PsLadder(p)[1], -PsLadder(p)[0]) * 57.29578f - PsAngles(p)[1];
        g_turn[n] = remainderf(g_turn[n] + remainderf(to - g_turn[n], 360) * 0.35f, 360);
        if (g_pose[q] < 0 && q >= RUNSHOOTB && q <= RUNSHOOTR) q += RUNB - RUNSHOOTB;
        if (g_pose[q] < 0 && q >= CRUNSHOOT && q <= CRUNSHOOTR) q += CRUN - CRUNSHOOT;
        if (g_pose[q] < 0) q = prone ? PRONE : crouch && g_pose[CROUCH] >= 0 ? CROUCH : STAND;
        // nothing else has moved this body's animation on
        bool still = a.pose < 0 || TimeOf(t, g_pose[a.pose]) == a.at;
        // someone who starts or stops running is at walking speed for a moment: no walking pose for that
        if ((q == WALK || q == UWALK) && a.pose >= 0 && a.pose != q && fabsf(v - a.v) > 8 && a.held < 5) {
            a.held++;
            q = a.pose;
            rate = a.rate;
        } else
            a.held = 0;
        a.v = v;
        bool act = q == RELOAD || q == CRELOAD || q == PRELOAD || q == GRELOAD || q == GCRELOAD;
        if (act || q == BOLT || q == CBOLT || q == PBOLT) rate = Fit(g_pose[q], a.ms);
        float least = ladder ? 0 : 0.5f;
        rate = rate < least ? least : rate > 1.6f ? 1.6f : rate;
        // round after round
        bool again = (act || q == AIMER) && q == a.pose && TimeOf(t, g_pose[q]) > 0.97f;
        bool fresh = q != a.pose || again ||
                     (fired && (q == SHOOT || q == CSHOOT || q == PSHOOT || q == GSHOOT || q == GCSHOOT));
        bool restart = fresh && (fired || again || melee || grenade || act || q == AIR || q == DOWN);
        bool legs = fresh || fabsf(rate - a.rate) > 0.15f || (rate == 0) != (a.rate == 0);
        if (legs) {
            Knob(t, g_pose[q], g_body, fired ? 0.05f : 0.2f, rate, restart);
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
        // the game's own way to reload on the run: the legs' pose counts little where the upper body has one
        bool changed = over != a.over, more = loads && TimeOf(t, g_pose[over]) > 0.97f;
        if (over >= 0 && (changed || legs || more)) {
            int arms = Parent(g_pose[over]);
            if (changed || more) Knob(t, g_pose[over], arms, 0.1f, loads || over == OVERBOLT ? Fit(g_pose[over], a.ms) : 1, 1);
            if (changed && a.over >= 0 && Parent(g_pose[a.over]) != arms) Blend(t, Parent(g_pose[a.over]), 0, 0.1f);
            Blend(t, arms, 1, 0.1f);
        } else if (changed)
            Blend(t, Parent(g_pose[a.over]), 0, 0.2f);
        if ((changed || (legs && over >= 0)) && Branch(g_pose[q]) != g_pose[q])
            Blend(t, Branch(g_pose[q]), over >= 0 ? 0.1f : 1, 0.1f);
        a.over = over;
        if (int hit = g_flinch[n]) {
            g_flinch[n] = 0;
            if (g_pose[hit] >= 0 && !down) {
                Knob(t, g_pose[hit], Parent(g_pose[hit]), 0.05f, 1, 1);
                a.flinch = now + 150;
            }
        }
        if (a.flinch) {
            int pain = Parent(g_pose[HITFRONT]);
            bool on = now < a.flinch;
            Blend(t, pain, on ? 0.3f : 0, on ? 0.08f : 0.3f);
            if (!on) a.flinch = 0;
        }
        if (still) Advance(t, 0.05f);
        a.at = TimeOf(t, g_pose[q]);
    }
}

// The body holds the weapon the player holds; whoever is down or on a cannon has none in hand.
void Hands(int n) {
    u32 e = Ent(n), p = Ps(e);
    if (!p || !Model(e)) return;
    int w = g_down[n] || (n && g_over) || Cannon(e) ? 0 : PsWeapon(p), want = 0, slot = -1;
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
    if (slot >= 0 && Parts(e)[slot] != want) {
        Parts(e)[slot] = want;
        changed = true;
    }
    if (changed) {
        ModelChanged(e);
        Log("player %d holds weapon %d, model %d", n + 1, w, want);
    }
}

static void GiveWeapon(u32 ps, int w) {
    u32 a = w, c = ps, f = 0x531e30;
    __asm__ volatile("call *%2" : "+a"(a), "+c"(c), "+r"(f) : : "edx", "memory", "cc");
}

static void GiveAmmo(u32 e, int w, int n) {
    u32 a = e, f = 0x520e40;
    __asm__ volatile("pushl $1\n pushl %2\n pushl %3\n call *%1\n addl $12,%%esp"
                     : "+a"(a)
                     : "b"(f), "S"(n), "D"(w)
                     : "ecx", "edx", "memory", "cc");
}

// The host takes this weapon in hand.
static void HostSelect(int w) {
    u32 a = w, f = 0x532060;
    __asm__ volatile("xorl %%esi,%%esi\n call *%1" : "+a"(a), "+b"(f) : : "ecx", "edx", "esi", "memory", "cc");
}

// A weapon one player picks up goes to the other one too, while they have a hand free for it.
void Share() {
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
            if (!(got[n][w >> 5] >> (w & 31) & 1) || (PsWeapons(o)[(w >> 5)] >> (w & 31) & 1) || !(d = WeaponDef(w)))
                continue;
            if (G(u32, d + 0x84) || G(int, d + 0x80) < 1 || G(int, d + 0x80) > 2 || (PsSlots(o)[1] && PsSlots(o)[2]))
                continue; // the two slots for guns only
            bool empty = !PsWeapon(o) || (!PsSlots(o)[1] && !PsSlots(o)[2]);
            GiveWeapon(o, w);
            int more = G(int, d + 0x1c0) - PsAmmo(o)[G(int, d + 0x1c8)];
            if (more > 0) GiveAmmo(Ent(!n), w, more);
            had[!n][w >> 5] |= 1u << (w & 31);
            Log("player %d has weapon %d from player %d", 2 - n, w, n + 1);
            if (empty) {
                if (n == 0)
                    SelectHook(w, 0);
                else
                    HostSelect(w);
            }
        }
}

// A player moves by their own commands, and a different number of them falls into each server frame. The body is shown
// on an even clock, as far behind the server's as their latest command of the last two seconds.
// (h: the latest places and yaws, behind: how old the latest one was at each server frame)
static struct {
    struct {
        int t;
        float v[4];
    } h[32];

    u32 n, m;
    int behind[40];
    float clock;
} g_track[2];

void Sample(int k) {
    auto& a = g_track[k];
    u32 p = Ps(Ent(k));
    int t = PsTime(p);
    float v[4] = {PsOrigin(p)[0], PsOrigin(p)[1], PsOrigin(p)[2], PsAngles(p)[1]};
    if (a.n) {
        auto& l = a.h[(a.n - 1) & 31];
        if (t == l.t) {
            memcpy(l.v, v, 16);
            return;
        }
        if (t < l.t || t - l.t > 500 || hypotf(v[0] - l.v[0], v[1] - l.v[1]) + fabsf(v[2] - l.v[2]) > 100) a.n = 0;
    }
    auto& s = a.h[a.n++ & 31];
    s.t = t;
    memcpy(s.v, v, 16);
}

// Place and yaw at a time, between the two samples around it.
static void TrackAt(int k, float t, float* v) {
    auto& a = g_track[k];
    u32 i = a.n - 1, first = a.n > 32 ? a.n - 32 : 0;
    while (i > first && a.h[i & 31].t > t) i--;
    auto& x = a.h[i & 31];
    auto& y = a.h[(i + 1 < a.n ? i + 1 : i) & 31];
    float w = y.t > x.t ? (t - x.t) / (y.t - x.t) : 0;
    w = w < 0 ? 0 : w > 1 ? 1 : w;
    for (int j = 0; j < 3; j++) v[j] = x.v[j] + (y.v[j] - x.v[j]) * w;
    v[3] = x.v[3] + remainderf(y.v[3] - x.v[3], 360) * w;
}

void Smooth(int k) {
    auto& a = g_track[k];
    u32 e = Ent(k);
    if (Link(e)) a.n = 0;
    MoveKind(e) = TurnKind(e) = 1; // drawn between two snapshots like a soldier, not ahead along a guessed path
    if (a.n < 2) {
        a.m = 0;
        float at[3], yaw;
        if (Cannon(e) && CannonSeat(Cannon(e), at, yaw) >= 0) {
            memcpy(BodyAt(e), at, 12);
            BodyYaw(e) = yaw;
        }
        return;
    }
    int now = g_time, low = a.behind[a.m++ % 40] = a.h[(a.n - 1) & 31].t - now;
    for (u32 i = 0; i < 40 && i < a.m; i++)
        if (a.behind[i] < low) low = a.behind[i];
    float want = (float)(now + low);
    a.clock += 50;
    if (a.m == 1 || fabsf(want - a.clock) > 200)
        a.clock = want;
    else
        a.clock += (want - a.clock) * (want < a.clock ? 0.4f : 0.08f);
    float v[4], z = 0;
    // the height is the mean of the last 100 ms: on stairs the body would hop from step to step
    for (int ago : {100, 75, 50, 25, 0}) {
        TrackAt(k, a.clock - ago, v);
        z += v[2] / 5;
    }
    v[2] = z;
    for (int j = 0; j < 3; j++) BodyAt(e)[j] = v[j];
    BodyYaw(e) = v[3] + g_turn[k];
}
