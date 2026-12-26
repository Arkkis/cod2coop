// What the mission's scripts ask and do about "the player" holds for both.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>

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
__asm__(".globl _SelectEntry\n"
        "_SelectEntry:\n"
        " cmpl $1,%esi\n"
        " je 1f\n"
        " jmp *_oSelect\n"
        "1:\n"
        " pushal\n"
        " pushl $0\n"
        " pushl %eax\n"
        " call _SelectHook\n"
        " addl $8,%esp\n"
        " popal\n"
        " ret\n"
        ".globl _OffhandEntry\n"
        "_OffhandEntry:\n"
        " cmpl $1,%esi\n"
        " je 1f\n"
        " jmp *_oOffhand\n"
        "1:\n"
        " pushal\n"
        " pushl $1\n"
        " pushl %eax\n"
        " call _SelectHook\n"
        " addl $8,%esp\n"
        " popal\n"
        " ret\n");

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

// A method that returns something throws its arguments away: not before the second player has had them.
void KeepArgs(bool on) {
    static u8 was = G(u8, 0x468f60);
    u8 b = on ? 0xc3 : was;
    if (G(u8, 0x468f60) != b) Poke(0x468f60, &b, 1);
}

// A script's call for the guest too, before the one it was meant for: the arguments stay. Returns the answer.
static int First(Method m, u32 ref) {
    u32 top = g_argTop, out = g_argCount;
    KeepArgs(true);
    m(ref);
    KeepArgs(false);
    int v = G(int, g_argTop);
    g_argTop = top;
    g_argCount = out;
    return v;
}

template <int I>
static void __cdecl Both(u32 ref) {
    // entity 0 = player 1
    if (!ref && g_joined) {
        if (I == NBOTH - 1)
            g_place = true; // moved by the script: the guest is put beside the host
        else
            First(g_method[I], 1);
    }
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
// Script objects: number of users at +4, entity number at +6, kind at +8.
static u32 Object(u32 id) {
    return 0x8bee80 + id * 16;
}

// Which entity a script object is, or -1.
static int EntOf(u32 id) {
    u32 o = Object(id), k = G(u32, o + 8);
    return (k & 0x1f) == 0x15 && !(k >> 8) ? G(u16, o + 6) : -1;
}

// Which player, or -1.
static int PlayerOf(u32 id) {
    int n = EntOf(id);
    return n < 2 ? n : -1;
}

// To the scripts the guest's tank is level.playervehicle too.
int TankNo() {
    return g_tank ? EntNo(g_tank) : -2;
}

// The place in the script that called the engine.
static u32 Where() {
    return *G(u32*, 0xa0188c);
}

static int g_meant, g_meantAt;
static u32 g_meantIn;

// Whom the script's last test of "the player" was true for.
static void Meant(int n, u32 in = Where()) {
    g_meant = n;
    g_meantAt = g_time;
    g_meantIn = in;
}

extern "C" {
u32 g_same;

void __cdecl SamePlayer(u32* l, u32* r, u32 frame, u32 from) {
    g_same = 0;
    if (l[1] != 1 || r[1] != 1) return;
    if (g_tank) {
        int a = EntOf(l[0]), b = EntOf(r[0]), h = Rides(E0), t = TankNo();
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

// Whose field to read when the guest, or the guest's tank, has none.
u32 __cdecl OtherPlayer(u32 id) {
    int e = EntOf(id);
    if (e == 1) return ObjectOf(0);
    return g_tank && e == TankNo() && Rides(E0) < NOBODY ? ObjectOf(Rides(E0)) : 0;
}

void EqualEntry();
void FieldEntry();
}
__asm__(".globl _EqualEntry\n"
        "_EqualEntry:\n"
        " pushl %ecx\n"
        " pushal\n"
        " pushl 36(%esp)\n"
        " pushl %ebp\n"
        " pushl %eax\n"
        " pushl %ecx\n"
        " call _SamePlayer\n"
        " addl $16,%esp\n"
        " popal\n"
        " pushl _g_same\n"
        " movl $0x466710,%edx\n"
        " call *%edx\n"
        " popl %edx\n"
        " popl %ecx\n"
        " testl %edx,%edx\n"
        " je 1f\n"
        " movl $1,(%ecx)\n"
        "1:\n"
        " ret\n"
        ".globl _FieldEntry\n"
        "_FieldEntry:\n"
        " pushl %ebx\n"
        " pushl %eax\n"
        " movl $0x4652d0,%ecx\n"
        " call *%ecx\n"
        " testl %edx,%edx\n"
        " jne 1f\n"
        " pushl %eax\n"
        " pushl %ebx\n"
        " call _OtherPlayer\n"
        " addl $4,%esp\n"
        " popl %ecx\n"
        " xorl %edx,%edx\n"
        " testl %eax,%eax\n"
        " movl %eax,%ebx\n"
        " movl %ecx,%eax\n"
        " je 1f\n"
        " movl (%esp),%eax\n"
        " movl $0x4652d0,%ecx\n"
        " call *%ecx\n"
        "1:\n"
        " leal 4(%esp),%esp\n"
        " popl %ebx\n"
        " ret\n");

// Tests of "the player" in the scripts: either player will do.
static bool Second() {
    return g_joined && !g_down[1];
}

static float Apart(const float* a, const float* b) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

static void Yes() {
    G(int, g_argTop) = 1;
}

typedef void(__cdecl* Function)();
static Function oDistance[2];
static Method oTouching, oUse, oBusy[3], oDamage, oGoal, oShock, oSee;

// To the nearer player.
template <int I>
static void __cdecl hDistance() {
    u32 top = g_argTop;
    float near2 = -1;
    const float *a, *b, *me = Origin(E0), *guest = Origin(E1);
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
    if (near2 >= 0) G(float, g_argTop) = I ? near2 : sqrtf(near2);
}

// Asked about the player: the answer for the guest.
static bool Swapped(Method m, u32 ref) {
    u32 arg = g_argTop, was = G(u32, arg);
    if (!Second() || G(u32, arg + 4) != 1 || PlayerOf(was)) return false;
    G(u32, arg) = ObjectOf(1);
    bool yes = First(m, ref);
    G(u32, arg) = was;
    return yes;
}

static void __cdecl hTouching(u32 ref) {
    u32 arg = g_argTop;
    bool mine = !ref || (G(u32, arg + 4) == 1 && !PlayerOf(G(u32, arg))),
         second = ref ? Swapped(oTouching, ref) : Second() && First(oTouching, 1);
    bool bunker = false;
    if (!ref && G(u32, arg + 4) == 1 && !strcmp(MapName(), "decoytrenches")) {
        int t = EntOf(G(u32, arg));
        u32 id = t >= 0 && t < 2046 ? TargetName(Ent(t)) : 0;
        const char* s = Str(id);
        bunker = !strncmp(s, "trigger_bunker0", 15) && strstr(s, "kill");
    }
    oTouching(ref);
    // whoever is in the bunker when it blows up goes down; the script would kill player 1 and never count the bunker
    if (bunker) {
        bool in[2] = {G(int, g_argTop) != 0, second};
        G(int, g_argTop) = 0;
        for (int n = 0; n < 2; n++)
            if (in[n] && !g_down[n] && !(Flags(Ent(n)) & 1)) hDie(Ent(n), ENT, ENT, 100000, 12, 0, 0, 0);
        return;
    }
    if (!mine) return;
    bool first = G(int, g_argTop);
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

static bool TooFar() {
    return Apart(Origin(E0), Origin(E1)) > 2000.f * 2000.f;
}

// A checkpoint has waited for player 2 for ten seconds: they are brought to the host.
static void Fetch() {
    static int since, asked;
    int now = g_time;
    if (now < asked || now - asked > 2000) since = now;
    asked = now;
    if (now - since < 10000) return;
    since = now;
    if (Bring()) Say("The checkpoint was waiting: player 2 is back beside player 1.");
}

// Only checkpoints ask this: they wait until both players are ready and together.
template <int I>
static void __cdecl hBusy(u32 ref) {
    bool down = g_down[0] || g_down[1], apart = !ref && g_joined && TooFar();
    if (apart && !down) Fetch();
    bool busy = apart || (!ref && g_joined && (down || First(oBusy[I], 1)));
    oBusy[I](ref);
    if (busy) Yes();
}

// The script hurts the player its last test was about.
static void __cdecl hDamage(u32 ref) {
    if (ref || !Second() || !g_meant || g_meantAt != g_time || Where() - g_meantIn > 400) {
        oDamage(ref);
        return;
    }
    int &h = Health(E1), h0 = Health(E0);
    u32 top = g_argTop;
    float n = G(u32, top + 4) == 6 ? (float)G(int, top) : G(float, top);
    if (h0 > 0 && n >= h0) h = 1; // meant to kill: the scripts count from player 1's health
    oDamage(1);
}

// An enemy sent after the player goes for the nearer one.
static void __cdecl hGoal(u32 ref) {
    oGoal(ref);
    if (ref >> 16 || !Second()) return;
    u32 e = Ent(ref), act = Actor(e), s = Sentient(e), s0 = Sentient(E0);
    if (act && s && s0 && G(u32, act + 0x77c) == ENT && G(int, s + 4) != G(int, s0 + 4) &&
        Apart(Origin(e), Origin(E1)) < Apart(Origin(e), Origin(E0)))
        G(u32, act + 0x77c) = E1;
}

// 32 dropped weapons at most: the game takes away the one furthest from player 1, which could be the very one a player
// is picking up (freed twice, player 1's script object goes with it).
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
        float* at = Origin(list[i]);
        float d = Apart(at, Origin(E0));
        if (Second()) d = std::min(d, Apart(at, Origin(E1)));
        if (d > most) {
            most = d;
            out = i;
        }
    }
    ((void(__cdecl*)(u32))0x4d7c30)(list[out]);
    list[out] = 0;
    return out;
}

// A blast stuns both when they are close.
static void __cdecl hShock(u32 ref) {
    if (!ref && Second() && Apart(Origin(E0), Origin(E1)) < 600.f * 600.f) First(oShock, 1);
    oShock(ref);
}

static Method oUseBy;

// The script takes the player off a gun, or puts them on its replacement: that is the one of the two who used it.
static void __cdecl hUseBy(u32 ref) {
    static int rode = -1000;
    int now = g_time;
    u32 arg = g_argTop, was = G(u32, arg);
    // the engine lets go of the argument itself, so it must be counted
    if (ref < 0x10000 && g_joined && G(u32, arg + 4) == 1 && !PlayerOf(was)) {
        bool on = Rides(E1) == ref, swap = !on && rode == now && Rides(E1) == NOBODY && Rides(Ent(ref)) == NOBODY;
        rode = on ? now : -1000;
        if (on || swap) {
            u32 id = ObjectOf(1);
            G(u16, Object(id) + 4)++;
            G(u32, arg) = id;
            ((void(__cdecl*)(u32))0x464ea0)(was);
        }
    }
    oUseBy(ref);
}

// A gun or vehicle that the other player is on: nothing happens, where the game would stop with an error.
extern "C" void SeatEntry();
__asm__(".globl _SeatEntry\n"
        "_SeatEntry:\n"
        " cmpl $0x7ff, 0xf4(%edi)\n"
        " jne 1f\n"
        " pushl $0x511610\n"
        "1:\n"
        " ret\n");
extern "C" {
void ChainEntry();

// Friends follow a player who has not crossed the start of their path yet (the other one did): the game would stop
// with an error.
void __cdecl ChainFor(u32 s) {
    u32 a = Sentient(E0), b = Sentient(E1), o = s == a ? b : a, best = o && Second() ? G(u32, o + 0x30) : 0,
        e = G(u32, s);
    float far_ = 1e12f;
    if (!best)
        for (int i = 0, n = G(int, 0x1c8da08); i < n; i++) {
            u32 node = G(u32, 0x1c8da04) + G(u16, G(u32, 0x1c8da0c) + i * 2) * 0x78;
            float d = Apart(Origin(e), (float*)(node + 0x14));
            if (d < far_) {
                far_ = d;
                best = node;
            }
        }
    G(u32, s + 0x30) = best;
}
}
__asm__(".globl _ChainEntry\n"
        "_ChainEntry:\n"
        " cmpl $0, 0x30(%eax)\n"
        " jne 1f\n"
        " pushl %eax\n"
        " pushl %eax\n"
        " call _ChainFor\n"
        " addl $4, %esp\n"
        " popl %eax\n"
        " cmpl $0, 0x30(%eax)\n"
        " jne 1f\n"
        " ret $8\n"
        "1:\n"
        " pushl $0x506250\n"
        " ret\n");

static void Script(u32 at, const char* name, void* to, void* old) {
    if (G(u32, at) < 0x560000 || G(u32, at) > 0x640000 || strcmp(G(char*, at), name)) {
        Log("script function %s is not at %x", name, at);
        return;
    }
    *(u32*)old = G(u32, at + 4);
    Poke(at + 4, &to, 4);
}

typedef void(__cdecl* Touch)(u32, u32, u32);
static Touch oTouch[3];

// These triggers kill player 1, whoever set them off: player 2 walks past them.
template <int N>
static void __cdecl hTouch(u32 trig, u32 who, u32 extra) {
    if (who == E1) {
        const char* n = Str(TargetName(trig));
        for (const char* t : {"playerKillTrigger", "cliff_fall_killplayer", "perimeter"})
            if (!_stricmp(n, t)) return;
    }
    oTouch[N](trig, who, extra);
}

// The step that sets off triggers and tells the enemies where a player is: the game does it for player 1 only.
extern "C" {
void StepEntry();

u32 __cdecl StepGuest() {
    return g_joined && Ps(E1) && Sentient(E1) ? E1 : 0;
}
}
__asm__(".globl _StepEntry\n"
        "_StepEntry:\n"
        " movl $0x4e8180,%edx\n"
        " call *%edx\n"
        " call _StepGuest\n"
        " testl %eax,%eax\n"
        " je 1f\n"
        " movl $0x4e8180,%edx\n"
        " call *%edx\n"
        "1:\n"
        " ret\n");

// How much the enemies want to shoot the player, set by difficulty and scripts.
void Sentients() {
    u32 a = Sentient(E0), b = Sentient(E1);
    if (a && b) {
        G(int, b + 8) = G(int, a + 8);
        G(u8, b + 0xc) = G(u8, a + 0xc);
    }
}

void HookScripts() {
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
    HookBoth<0>();
    oSelect = (u32)Hook(0x532060, (void*)SelectEntry, 6, "\x50\x68\x04\xf7\x58\x00");
    oOffhand = (u32)Hook(0x5320b0, (void*)OffhandEntry, 6, "\x50\x68\xf8\xf6\x58\x00");
    HookCall(0x521e34, (void*)WeaponSlot);
    HookCall(0x521c2a, (void*)TakeWeapon);
    for (u32 a : {0x466913, 0x46add0, 0x46ade7, 0x46cc99}) HookCall(a, (void*)EqualEntry);
    HookCall(0x469ce0, (void*)FieldEntry);
    HookCall(0x4da9af, (void*)StepEntry);
    HookCall(0x512f21, (void*)SeatEntry);
    HookCall(0x505f2b, (void*)ChainEntry);
}
