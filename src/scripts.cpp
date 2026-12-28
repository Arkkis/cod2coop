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

// The script reads the player's guns, takes them away and gives the same ones back later: player 2 gets their own back.
static struct {
    u8 kept[0x52c - 0x118]; // ammunition, weapons and slots
    int gun;
    char name[2][64];   // the host's two guns
    bool on;            // taken away
    int asked, returned; // when
} g_own;

static bool Named(const char* a, const char* b) {
    return *a && !_stricmp(a, b);
}

void ForgetGuns() {
    g_own.on = false;
    g_own.asked = g_own.returned = -1;
}

// A gun cannot be taken in hand while riding: once more when player 2 has got off.
void GunAgain() {
    if (g_own.gun && g_own.returned >= 0 && g_time - g_own.returned < 1000) SelectHook(g_own.gun, 0);
}

// Whether this call is about the host's guns only.
static bool OwnGuns(const char* call) {
    u32 p = Ps(E1);
    bool give = !strcmp(call, "giveweapon");
    const char* n = give ? Str(G(u32, g_argTop)) : "";
    bool theirs = Named(n, g_own.name[0]) || Named(n, g_own.name[1]);
    // some missions take them twice: the second time there is nothing left to keep
    bool empty = g_own.on && !PsSlots(p)[1] && !PsSlots(p)[2];
    if (!strcmp(call, "takeallweapons") && g_own.asked == g_time && !empty) {
        memcpy(g_own.kept, (void*)(p + 0x118), sizeof g_own.kept);
        g_own.gun = PsWeapon(p);
        for (int i = 0; i < 2; i++) {
            int w = PsSlots(Ps(E0))[i + 1];
            snprintf(g_own.name[i], sizeof g_own.name[i], "%s", w ? G(const char*, WeaponDef(w)) : "");
        }
        g_own.on = true;
        Log("player 2's guns kept: %d %d, in hand %d", PsSlots(p)[1], PsSlots(p)[2], g_own.gun);
    } else if (theirs && g_own.on) {
        memcpy((void*)(p + 0x118), g_own.kept, sizeof g_own.kept);
        if (!g_own.gun) g_own.gun = PsSlots(p)[1] ? PsSlots(p)[1] : PsSlots(p)[2]; // was riding
        if (g_own.gun) SelectHook(g_own.gun, 0);
        g_own.on = false;
        g_own.returned = g_time;
        Log("player 2's guns back: %d %d, in hand %d", PsSlots(p)[1], PsSlots(p)[2], g_own.gun);
    }
    if (g_own.returned != g_time) return false;
    if (give) return theirs;
    return !strcmp(call, "switchtoweapon") || !strcmp(call, "setweaponslotammo") ||
           !strcmp(call, "setweaponslotclipammo");
}

template <int I>
static void __cdecl Both(u32 ref) {
    // entity 0 = player 1
    if (!ref && g_joined) {
        if (I == NBOTH - 1)
            g_place = true; // moved by the script: the guest is put beside the host
        else if (!OwnGuns(kBoth[I]))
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

u32 ObjectOf(u32 n) {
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
static Method oTouching, oUse, oBusy[3], oDamage, oGoal, oShock, oKick, oSee;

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

static Method oHas, oMelee, oAttack, oSights, oSlotGun, oSlotAmmo, oGun, oFraction;
static Function oTrace[2];

static void __cdecl hHas(u32 ref) {
    bool second = !ref && Second() && First(oHas, 1);
    oHas(ref);
    if (second) Yes();
}

static void __cdecl hMelee(u32 ref) {
    bool second = !ref && Second() && First(oMelee, 1);
    oMelee(ref);
    if (second) Yes();
}

// The script has just asked who is on the gun: that player's trigger.
static void __cdecl hAttack(u32 ref) {
    bool guest = !ref && Second() && g_meant && g_meantAt == g_time && Where() - g_meantIn < 100;
    oAttack(guest ? 1 : ref);
}

// How far the sights are up: the one who aims more.
static void __cdecl hSights(u32 ref) {
    float second = !ref && Second() ? PsAim(Ps(E1)) : 0;
    oSights(ref);
    if (G(u32, g_argTop + 4) == 5 && second > G(float, g_argTop)) G(float, g_argTop) = second;
}

static void __cdecl hSlotGun(u32 ref) {
    if (!ref) g_own.asked = g_time;
    oSlotGun(ref);
}

// Beltot fills up the rocket launcher once it is empty: player 2's too.
static void __cdecl hSlotAmmo(u32 ref) {
    oSlotAmmo(ref);
    if (ref || !Second() || strcmp(MapName(), "beltot")) return;
    u32 p = Ps(E1);
    for (int i = 1; i < 3; i++)
        if (int w = PsSlots(p)[i])
            if (Named("panzerschreck", G(const char*, WeaponDef(w))) && !PsAmmo(p)[G(int, WeaponDef(w) + 0x1c8)])
                G(int, g_argTop) = 0;
}

// The training in Moscow keeps the gun in the player's hand filled.
static void __cdecl hGun(u32 ref) {
    if (!ref && Second() && PsWeapon(Ps(E1)) && !strcmp(MapName(), "moscow")) {
        u32 top = g_argTop, count = G(u32, 0xa0189c), id = First(oGun, 1);
        g_argTop = top + 8;
        G(u32, top + 8) = id;
        G(u32, top + 12) = 2;
        G(u32, 0xa0189c) = 1;
        int f = First(oFraction, 1), max = 0;
        float part;
        memcpy(&part, &f, 4);
        while (strcmp(kBoth[max], "givemaxammo")) max++;
        if (part < .2f) First(g_method[max], 1);
        G(u32, 0xa0189c) = count;
        g_argTop = top;
        G(u16, g_strings + id * 8 + 2)--; // the answer was not given to a script
    }
    oGun(ref);
}

// What the player sees, or can be seen by: a line that begins or ends at player 1 is tried for player 2 as well. Not in
// Downtown Assault, where the tank then aims at player 1.
template <int I>
static void __cdecl hTrace() {
    bool second = false;
    if (Second() && strcmp(MapName(), "downtown_assault")) {
        const float *me = Origin(E0), *guest = Origin(E1);
        u32 end = 0;
        int n = 0;
        for (u32 at : {g_argTop, g_argTop - 8}) {
            if (G(u32, at + 4) != 4) continue;
            const float* v = G(float*, at);
            float x = v[0] - me[0], y = v[1] - me[1], z = v[2] - me[2];
            if (x * x + y * y > 400 || z < -1 || z > 140) continue;
            end = at;
            n++;
        }
        if (n == 1) {
            float *was = G(float*, end), v[3];
            for (int i = 0; i < 3; i++) v[i] = was[i] - me[i] + guest[i];
            G(float*, end) = v;
            second = First((Method)oTrace[I], 0);
            G(float*, end) = was;
        }
    }
    oTrace[I]();
    if (second) Yes();
}

// How far the player has come: these missions wait for one number of level.player.origin. The one who is ahead counts.
extern "C" {
u32 g_isAhead;
float g_ahead;
void PartEntry();

void __cdecl Ahead(u32* vec, u32* index) {
    static const struct {
        const char* map;
        u32 axis;
        float way;
    } kWays[] = {
        {"libya", 0, 1}, {"elalamein", 0, -1}, {"elalamein", 1, 1}, {"downtown_assault", 1, 1}, {"demolition", 0, 1}};
    g_isAhead = 0;
    if (vec[1] != 4 || index[1] != 6 || index[0] > 2 || !Second()) return;
    const float *me = Origin(E0), *guest = Origin(E1);
    if (memcmp((void*)vec[0], me, 12)) return;
    for (auto& w : kWays)
        if (w.axis == index[0] && !strcmp(w.map, MapName()) && (guest[w.axis] - me[w.axis]) * w.way > 0) {
            g_ahead = guest[w.axis];
            g_isAhead = 1;
        }
}
}
__asm__(".globl _PartEntry\n"
        "_PartEntry:\n"
        " pushal\n"
        " pushl %eax\n"
        " pushl %ebx\n"
        " call _Ahead\n"
        " addl $8,%esp\n"
        " popal\n"
        " pushl %eax\n"
        " pushl $1f\n"
        " pushl $0x4676a0\n"
        " ret\n"
        "1:\n"
        " popl %eax\n"
        " cmpl $0,_g_isAhead\n"
        " je 2f\n"
        " pushl _g_ahead\n"
        " popl (%eax)\n"
        "2:\n"
        " ret\n");

// Only checkpoints ask this: they wait until both players are ready. Each player's own place is saved with it, so they
// may be far apart.
template <int I>
static void __cdecl hBusy(u32 ref) {
    bool busy = !ref && g_joined && (g_down[0] || g_down[1] || Health(E1) * 2 < g_maxHealth[1] || First(oBusy[I], 1));
    oBusy[I](ref);
    if (busy) Yes();
}

// The saves at the start and end of a mission ask nothing first: the first one is made when nobody is down any more, the
// last one is left out.
static Method oSave;
bool g_saveLater;

static void __cdecl hSave(u32 ref) {
    if (!g_joined || !(g_down[0] || g_down[1])) return oSave(ref);
    const char* name = G(int, 0xa0189c) && G(u32, g_argTop + 4) == 2 ? Str(G(u32, g_argTop)) : "";
    g_saveLater = !_stricmp(name, "levelstart");
    Log("no save \"%s\" while a player is down", name);
}

// Some scripts hurt the player again and again until they are dead. Here they are only down, and would be down again as
// soon as they are up. Du Hoc's scripts ask isalive: whoever is down is dead to them, and they stop. Decoytown's looks at
// the health and never stops: it hits again only when player 1 has had time to walk back, and goes over the edge anew.
static int g_edgeAt; // when player 1 last touched the edge
static Method oAlive;

static void __cdecl hAlive(u32 ref) {
    u32 arg = g_argTop;
    bool down = G(int, 0xa0189c) && G(u32, arg + 4) == 1 && !PlayerOf(G(u32, arg)) && g_down[0] &&
                !strcmp(MapName(), "duhoc_assault");
    oAlive(ref);
    if (down) G(int, g_argTop) = 0;
}

static bool Spared() {
    return g_joined && g_upAt && g_time >= g_upAt && (g_time - g_upAt < 8000 || abs(g_time - g_edgeAt) > 300) &&
           !strcmp(MapName(), "decoytown");
}

// The script hurts the player its last test was about.
static void __cdecl hDamage(u32 ref) {
    if (!ref && Spared()) return;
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

// A blast stuns both, and shakes the view of both, when they are close.
static bool Near() {
    return Second() && Apart(Origin(E0), Origin(E1)) < 600.f * 600.f;
}

static void __cdecl hShock(u32 ref) {
    if (!ref && Near()) First(oShock, 1);
    oShock(ref);
}

static void __cdecl hKick(u32 ref) {
    if (!ref && Near()) First(oKick, 1);
    oKick(ref);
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

static Method oSolid;

// Invisible walls that close behind the first player to pass, so that nobody goes back: the other one could not follow.
static void __cdecl hSolid(u32 ref) {
    static const char* const walls[][2] = {{"downtown_sniper", "snipezone_blocker"},
                                           {"silotown_assault", "nobacktrack"},
                                           {"moscow", "player_basement_move_blocker"}};
    if (g_joined && ref < 0x10000)
        for (auto& w : walls)
            if (!strcmp(w[0], MapName()) && !strcmp(w[1], Str(TargetName(Ent(ref))))) {
                Log("wall %s stays open", w[1]);
                return;
            }
    oSolid(ref);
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

void Script(u32 at, const char* name, void* to, void* old) {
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
    if (who == E0 && !strcmp(Str(TargetName(trig)), "perimeter")) g_edgeAt = g_time;
    if (who == E0 || who == E1) TouchPlace(trig, who == E1);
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
    Script(0x5a6130, "savegame", (void*)hSave, &oSave);
    Script(0x5a5d40, "isalive", (void*)hAlive, &oAlive);
    Script(0x570ce4, "cansee", (void*)hSee, &oSee);
    Script(0x570ed0, "setgoalentity", (void*)hGoal, &oGoal);
    Script(0x56f378, "shellshock", (void*)hShock, &oShock);
    Script(0x56f390, "viewkick", (void*)hKick, &oKick);
    Script(0x56f06c, "useby", (void*)hUseBy, &oUseBy);
    Script(0x5702f4, "solid", (void*)hSolid, &oSolid);
    Script(0x570944, "hasweapon", (void*)hHas, &oHas);
    Script(0x5709e0, "attackbuttonpressed", (void*)hAttack, &oAttack);
    Script(0x5709ec, "meleebuttonpressed", (void*)hMelee, &oMelee);
    Script(0x570a04, "playerads", (void*)hSights, &oSights);
    Script(0x570b0c, "getweaponslotweapon", (void*)hSlotGun, &oSlotGun);
    Script(0x570b24, "getweaponslotammo", (void*)hSlotAmmo, &oSlotAmmo);
    Script(0x57092c, "getcurrentweapon", (void*)hGun, &oGun);
    oFraction = G(Method, 0x570990);
    Script(0x5a5ef0, "bullettracepassed", (void*)hTrace<0>, &oTrace[0]);
    Script(0x5a5efc, "sighttracepassed", (void*)hTrace<1>, &oTrace[1]);
    HookCall(0x469b51, (void*)PartEntry);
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
