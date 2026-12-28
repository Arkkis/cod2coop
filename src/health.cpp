// Down and up again: a player who would die lies down until the other one helps; both down: the mission fails as in the
// game. Also what each player sees and hears when hurt.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include <algorithm>

bool g_down[2];
bool g_over; // both were down: player 2 lies there until the mission starts over
int g_upAt;
static int g_help[2], g_lain[2]; // ms: helped, and down
static int g_quit[2];            // ms: how long the one who is down has held USE to give up; -1: not let go since the hit
static bool g_wants[2];          // holds USE while down
static int g_reviveTime;         // ms until a downed player dies without help; 0: never
int g_maxHealth[2];
typedef void(__cdecl* Die)(u32, u32, u32, int, int, int, float*, int);
static Die oDie;

void Tell(const char* s) {
    u32 f = 0x44a3b0;
    __asm__ volatile("pushl %1\n pushl %2\n xorl %%ecx,%%ecx\n call *%0\n addl $8,%%esp"
                     : "+a"(f)
                     : "S"(s), "D"("%s")
                     : "ecx", "edx", "memory", "cc");
}

// On both screens: the guest's game gets the host's messages with the stream.
void Say(const char* s) {
    char b[300];
    snprintf(b, sizeof b, "gm \"\x15%s\"", s);
    Tell(b);
    Log("say: %s", s);
}

// On one player's screen only: each game leaves out what is for the other one.
void SayTo(int n, const char* s) {
    char b[300];
    snprintf(b, sizeof b, "gm%d \"\x15%s\"", n + 1, s);
    Tell(b);
    Log("say to player %d: %s", n + 1, s);
}

// Something about player n: to them, and to the other one.
void Each(int n, const char* own, const char* other) {
    SayTo(n, own);
    SayTo(!n, other);
}

void Up(int n, int health) {
    u32 e = Ent(n);
    g_down[n] = false;
    if (!n) g_upAt = g_time;
    if (n) g_over = false;
    g_help[n] = g_lain[n] = 0;
    Flags(e) &= ~0x25u;
    Health(e) = health;
}

// The mission is lost: the game's own death of player 1 starts it over.
static void Lose(const char* host, const char* guest) {
    Up(0, 0);
    Up(1, 1);
    Flags(E1) |= 5;
    g_over = true;
    ShowBig(host);
    SendValue("big", guest);
    Log("lost: %s", host);
    oDie(E0, E0, E0, 100000, 12, 0, 0, 0);
}

void __cdecl hDie(u32 e, u32 by, u32 who, int dmg, int mod, int weap, float* dir, int loc) {
    int n = e == E0 ? 0 : 1;
    // nobody is playing them
    if (n && (!g_joined || !NetUp())) {
        Health(e) = 100;
        return;
    }
    if (!g_joined || !NetUp()) {
        oDie(e, by, who, dmg, mod, weap, dir, loc);
        return;
    }
    if (g_down[!n] || g_tank) {
        Log("both down");
        const char* why = g_tank ? "Your tank is destroyed. Loading the last checkpoint."
                                 : "Both of you are down. Loading the last checkpoint.";
        Lose(why, why);
        return;
    }
    LeaveCannon(e);
    g_down[n] = true;
    g_help[n] = g_lain[n] = 0;
    g_quit[n] = -1;
    g_wants[n] = true;
    Health(e) = 1;
    Flags(e) = (Flags(e) & ~0x20u) | 5; // no more damage, no target for the enemy
    SayTo(!n, "Your friend is down. Help them up."); // their own screen tells the one who is down
}

#ifdef COOP_TEST
// For cmd.txt.
void CoopKill(int n) {
    // the guest's tank takes hits
    if (n == 2) {
        if (g_tank) Health(g_tank) -= 2500;
        return;
    }
    u32 e = Ent(n);
    Health(e) = 0;
    hDie(e, e, e, 100, 0, 0, 0, 0);
}

void CoopHurt(int n, int health) {
    Health(Ent(n)) = health;
}

// As if the mission had been won.
void CoopWin(const char* next) {
    snprintf(g_nextMap, 64, "%s", next);
    G(int, 0x1c60fe4) = 1;
    G(int, 0x1c60fe8) = 0;
    G(int, 0x1c60fec) = 0;
    G(int, 0x1c60fe0) = 1;
}
#endif

int g_red, g_redEnd; // since when player 2 is badly hurt, and when that ended

// The value itself, or a text when a script made it.
static int DvarNum(const char* n, int none) {
    u32 v = Dvar(n);
    if (!v) return none;
    int i = G(int, v + 8);
    return i < 0x10000 ? i : atoi((char*)i);
}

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

// A hit on the host blurs only the host's screen; what the mission blurs is for both.
static void __cdecl BlurHook(const char*, const char* s) {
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

void TellSound(const char* alias) {
    char b[16];
    snprintf(b, sizeof b, "l2 %d", (u16)((u32(__cdecl*)(const char*))0x4d5b70)(alias));
    Tell(b);
}

// The guest breathes: they hear it themselves, the host hears it from where they are.
static void Sound(const char* alias) {
    TellSound(alias);
    u32 a = (u32)alias, f = 0x4a3610, at = 0xf7ec40 + 0x184; // where the host's game draws them
    __asm__ volatile("pushl %2\n pushl $1\n call *%1\n addl $8,%%esp"
                     : "+a"(a), "+D"(f)
                     : "S"(at)
                     : "ecx", "edx", "memory", "cc");
}

static int g_safe; // until when bullets miss player 2, as they miss player 1 after a hit
typedef void(__cdecl* Damage)(u32, u32, u32, float*, float*, int, int, int, int);
static Damage oDamaged;

static void __cdecl hDamaged(u32 e, u32 by, u32 who, float* dir, float* at, int dmg, int flags, int mod, int weap) {
    if (e == E1 && g_time < g_safe && (mod == 1 || mod == 2 || mod == 8)) return;
    int had = Health(e);
    oDamaged(e, by, who, dir, at, dmg, flags, mod, weap);
    if ((e == E0 || e == E1) && Health(e) < had) Flinch(e == E1, dir);
}

// Whoever is down gets up when the other one has held USE beside them for three seconds; a short break costs little of
// what was done. On a ride nobody can get to the other, so it passes by itself. Whoever is not up
// after the time in g_reviveTime dies, and the mission is lost; it stands still while they are helped. Whoever lies where
// the other one cannot get to is brought out beside them. Whoever is down can give up by holding USE.
static void HelpUp(int dt) {
    for (int n = 0; n < 2; n++) {
        u32 e = Ent(n), p = Ps(e), q = Ps(Ent(!n));
        if (!g_down[n]) continue;
        Health(e) = 1;
        float d = 0;
        for (int i = 0; i < 3; i++) {
            float x = PsOrigin(p)[i] - PsOrigin(q)[i];
            d += x * x;
        }
        bool helps = !g_down[!n] && d < 130 * 130 && (PsButtons(q) & 0x28);
        bool ride = !g_down[!n] && Link(E0) && Link(E1);
        if (helps) {
            if (!g_help[n])
                Each(n, "Your friend is helping you up.", "Helping your friend up. Keep holding.");
            g_help[n] += dt;
        } else if (ride)
            g_help[n] += dt / 3;
        else
            g_help[n] = std::max(0, g_help[n] - dt / 2);
        if (!g_wants[n] || (g_quit[n] >= 0 && (helps || ride)))
            g_quit[n] = 0;
        else if (g_quit[n] >= 0)
            g_quit[n] += dt;
        if (g_help[n] >= 3000) {
            Up(n, g_maxHealth[n] / 2);
            Each(n, "You are back up.", "Your friend is back up.");
        } else if (!helps && !ride && g_reviveTime && (g_lain[n] += dt) >= g_reviveTime) {
            static const char *own = "Nobody helped you up in time. Loading the last checkpoint.",
                              *other = "Nobody helped your friend up in time. Loading the last checkpoint.";
            Lose(n ? other : own, n ? own : other);
            return;
        } else if (g_quit[n] >= 3000) {
            static const char *own = "You gave up. Loading the last checkpoint.",
                              *other = "Your friend gave up. Loading the last checkpoint.";
            Lose(n ? other : own, n ? own : other);
            return;
        } else if (!g_down[!n] && !Link(E0) && !Link(E1) && d >= 130 * 130 && ShutIn(n) && Bring(n))
            Each(n, "You were shut in. You lie beside your friend now.",
                 "Your friend was shut in. They lie beside you now.");
    }
}

// Seconds until the one who is down dies. 0: no limit, -1: they get up by themselves on this ride, -2: it is lost.
int ReviveLeft() {
    int n = g_down[1];
    if (g_over) return -2;
    if (g_down[n] && Link(E0) && Link(E1)) return -1;
    return g_down[n] && g_reviveTime ? std::max(1, (g_reviveTime - g_lain[n] + 999) / 1000) : 0;
}

int HelpedUp() {
    int n = g_down[1];
    return g_down[n] ? std::min(100, g_help[n] / 30) : 0;
}

int GivingUp() {
    int n = g_down[1];
    return g_down[n] ? std::min(100, std::max(0, g_quit[n]) / 30) : 0;
}

// The mission's scripts look after player 1 only: the same rules for player 2.
static void Heal() {
    static int hurt, was, kept, breath, step;
    static bool fresh;
    int now = g_time;
    int h = Health(E1), top = g_maxHealth[1], skill = Skill();
    if (now < hurt) {
        hurt = now;
        g_red = 0;
    }
    if (now < step) step = 0; // another mission or an older save: they would not heal until its time is reached again
    if (now < breath - 2000 || now < g_safe - 5000) breath = g_safe = 0;
    if (h > was) was = h;
    if (h >= top) {
        kept = top;
        fresh = false;
    }
    bool red = g_down[1] || (h > 0 && h <= top * (skill > 1 ? 0.35f : skill ? 0.28f : 0.01f));
    bool deep = g_red && !g_redEnd;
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
    if (Health(E0) > 5000 && !g_down[1] && h < top)
        Health(E1) = h = top; // the mission lets nothing happen to player 1 for now
    if (!g_down[1] && h > 0 && h < top) {
        if (!deep) {
            if (now - hurt >= (skill > 1 ? 1200 : skill ? 2000 : 3000)) h = top;
        } else if (now - hurt > (skill ? 3000 : 4500) && now - step >= 50) {
            h = std::min(top, h + std::max(1, top / 10));
            step = now;
        }
        Health(E1) = h;
    }
    if (deep && !g_down[1] && h >= top) {
        g_redEnd = now;
        Sound("breathing_better");
    }
    was = h;
}

// Each server frame.
void Downed() {
    static int last;
    int now = g_time, dt = now - last;
    last = now;
    HelpUp(dt < 0 || dt > 1000 ? 0 : dt);
    Heal();
}

struct Hud {
    int type;
    float x, y, z, scale;
    int font, align, screen;
    u8 color[4], from[4];
    int fadeAt, fadeFor, label, w, h, material, rest[13], text, sort[2];
};

// The number of a material or a text.
static int Named(int first, int most, const char* s) {
    for (int i = 1; i < most; i++) {
        u32 t = ConfigStr(first + i);
        if (!t) break;
        if (!_stricmp(Str(t), s)) return i;
    }
    return -1;
}

// The red edges and the warning are the host's; the guest gets them for their own health.
void HurtScreen(u32 huds) {
    Hud* list = (Hud*)huds;
    static const int kFor[4] = {150, 160, 240, 250}, kFade[4] = {100, 160, 240, 1};
    static const u8 kTo[5] = {153, 255, 217, 153, 153}; // the beat of the game's own script
    int now = g_time, material = Named(0x6ed, 0x80, "overlay_low_health"),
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

// Whoever is down lies, and neither walks nor shoots.
static void Lie(u32 cmd) {
    G(u32, cmd + 4) = 0x100;
    G(u32, cmd + 0x18) = 0;
}

// The same for the host's picture, which runs their commands ahead of the server: it would show and sound shots that
// the server leaves out.
static void __cdecl HostAhead(u32 move) {
    if (g_down[0]) Lie(move + 4);
    ((void(__cdecl*)(u32))0x50cc10)(move);
}

// A player's command, just before the game uses it.
extern "C" void __cdecl CmdHook(u32 e) {
    int n = EntNo(e);
    if (n > 1 || !(g_down[n] || (n && (g_over || (g_tank && g_tankOut))))) return;
    g_wants[n] = G(u32, Ps(e) + 0x85c4 + 4) & 0x28;
    Lie(Ps(e) + 0x85c4);
}

extern "C" void CmdEntry();
__asm__(".globl _CmdEntry\n"
        "_CmdEntry:\n"
        " pushal\n"
        " pushl %eax\n"
        " call _CmdHook\n"
        " addl $4,%esp\n"
        " popal\n"
        " pushl $0x4e7bc0\n"
        " ret\n");

// What a player picks up is told on their own screen only. The game writes nothing for any other player than the host, and
// the guest's game gets the host's texts with the stream: player 2's go out as "gm2", the host's own as "gm1", and each
// game leaves out the other's. The guest's also leaves out what the game itself tells the host.
extern "C" void __cdecl Picked(const char* s) {
    if (!g_joined || strncmp(s, "gm ", 3)) return;
    char b[300];
    snprintf(b, sizeof b, "gm2%s", s + 2);
    Tell(b);
}

extern "C" void PickedEntry(); // eax: the text, ecx: the player
extern "C" void HealedEntry(); // makes the text for a health pack, edi: the player's entity
__asm__(".globl _PickedEntry\n_PickedEntry:\n"
        " cmpl $1,%ecx\n je 1f\n pushl $0x447740\n ret\n"
        "1: pushl %eax\n call _Picked\n addl $4,%esp\n ret\n"
        ".globl _HealedEntry\n_HealedEntry:\n"
        " pushl 8(%esp)\n pushl 8(%esp)\n movl $0x43f990,%eax\n call *%eax\n addl $8,%esp\n"
        " cmpl $0x1b160fc,%edi\n jne 1f\n" // E1
        " pushl %eax\n pushl %eax\n call _Picked\n addl $4,%esp\n popl %eax\n1: ret\n");
static_assert(E1 == 0x1b160fc, "HealedEntry");

// A command of the host's game, in either player's.
static void __cdecl Command() {
    const char** word = (const char**)0x6bb680;
    auto run = (void(__cdecl*)())0x4a6ad0;
    if (G(u32, 0x6c0280) > 1) {
        if (g_guest && !strcmp(word[0], "gm") &&
            (!strncmp(word[1], "GAME_PICKUP_", 12) || !strcmp(word[1], "GAME_CANT_GET_PRIMARY_WEAP_MESSAGE")))
            return;
        if (!strcmp(word[0], g_guest ? "gm1" : "gm2")) return;
        if (!strcmp(word[0], g_guest ? "gm2" : "gm1")) {
            const char* was = word[0];
            word[0] = "gm";
            run();
            word[0] = was;
            return;
        }
    }
    run();
}

void HookPickups() {
    for (u32 c : {0x40f44f, 0x4a7215}) HookCall(c, (void*)Command);
    if (g_guest) return;
    for (u32 c : {0x5210ba, 0x5216d2, 0x521536, 0x521b9e, 0x521bf3}) HookCall(c, (void*)PickedEntry);
    HookCall(0x52197b, (void*)HealedEntry);
}

void SetReviveTime(int seconds) {
    g_reviveTime = std::max(0, seconds) * 1000;
}

void HookHealth() {
    HookCall(0x4e7f32, (void*)CmdEntry);
    HookCall(0x4ba12b, (void*)HostAhead);
    HookCall(0x4f33ef, (void*)BlurHook);
    HookCall(0x4e8ec8, (void*)BlurHook);
    oDamaged = (Damage)Hook(0x528050, (void*)hDamaged, 9, "\x83\xec\x20\x53\x55\x8b\x6c\x24\x2c");
    oDie = (Die)Hook(0x527d80, (void*)hDie, 6, "\x55\x8b\xec\x83\xe4\xf8");
}
