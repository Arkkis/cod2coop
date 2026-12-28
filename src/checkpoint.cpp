// Checkpoints: the game's save holds player 1 only. Player 2 is kept beside it, found again by mission, time and place.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include <algorithm>

struct Kept {
    char map[64];
    int time, health;
    float host[3], at[3], look[3];
    u8 ps[PSSZ];
};

static std::vector<Kept> g_kept;
bool g_loaded;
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

const char* MapName() {
    u32 v = Dvar("mapname");
    return v ? G(char*, v + 8) : "";
}

static u32 g_hidden, g_hideLink;

static void KeepIt() {
    if (!g_joined) return;
    ReadKept();
    static Kept k;
    memset(&k, 0, sizeof k);
    u32 p0 = Ps(E0), p1 = Ps(E1);
    if (!p0 || !p1) return;
    snprintf(k.map, sizeof k.map, "%s", MapName());
    k.time = g_time;
    k.health = g_down[1] ? g_maxHealth[1] / 2 : Health(E1);
    memcpy(k.host, PsOrigin(p0), 12);
    memcpy(k.at, PsOrigin(p1), 12);
    memcpy(k.look, PsAngles(p1), 12);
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

static u32 g_keptCannon;

static void SeatGuest(u32 v, bool on) {
    u32 &busy = G(u32, Vehicle(v) + 0x174), &flags = G(u32, v + 0x10);
    busy = on ? busy | 1 : busy & ~1u;
    flags = on ? flags | 0x20000 : flags & ~0x20000u;
    Rides(v) = on ? Number(E1) : NOBODY;
    Rides(E1) = on ? EntNo(v) : NOBODY;
}

extern "C" {
u32 keepRet;

// The game is about to write a save, and refuses one with a second player.
void __cdecl Keep() {
    KeepIt();
    HideTrees(true);
    g_hidden = Ps(E1);
    // in the save nobody is on the guest's cannon
    g_keptCannon = Cannon(E1);
    if (g_keptCannon) SeatGuest(g_keptCannon, false);
    Ps(E1) = 0;
    if (g_tank) {
        InUse(g_tank) = 0;
        g_hideLink = Link(E1);
        Link(E1) = 0;
        Rides(E1) = NOBODY;
    }
}

void __cdecl KeepEnd() {
    HideTrees(false);
    Ps(E1) = g_hidden;
    if (g_keptCannon) SeatGuest(g_keptCannon, true);
    if (g_tank) {
        InUse(g_tank) = 1;
        Link(E1) = g_hideLink;
        Rides(E1) = TankNo();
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
__asm__(".globl _CoverEntry\n"
        "_CoverEntry:\n"
        " testl %eax,%eax\n"
        " jz 1f\n"
        " pushl $0x5191a0\n"
        "1:\n"
        " ret\n");

extern "C" {
void KeepEntry();
void LoadEntry();
}
__asm__(".globl _KeepEntry\n"
        "_KeepEntry:\n"
        " pushal\n"
        " call _Keep\n"
        " popal\n"
        " popl _keepRet\n"
        " pushl $1f\n"
        " pushl $0x4e3ef0\n"
        " ret\n"
        "1:\n"
        " pushl _keepRet\n"
        " pushal\n"
        " call _KeepEnd\n"
        " popal\n"
        " ret\n"
        ".globl _LoadEntry\n"
        "_LoadEntry:\n"
        " pushal\n"
        " call _Loaded\n"
        " popal\n"
        " pushl $0x4e5460\n"
        " ret\n");

static const Kept* g_back; // what player 2 gets back when they come in

void FindKept() {
    ReadKept();
    g_back = 0;
    u32 p0 = Ps(E0);
    for (auto& k : g_kept)
        if (!strcmp(k.map, MapName()) && abs(k.time - g_time) <= 100 &&
            fabsf(k.host[0] - PsOrigin(p0)[0]) + fabsf(k.host[1] - PsOrigin(p0)[1]) < 64)
            g_back = &k;
    Log("save of %s at %d loaded, player 2 %s", MapName(), g_time, g_back ? "was kept" : "was not in it");
}

static void Return() {
    u32 p0 = Ps(E0), p1 = Ps(E1);
    const Kept& k = *g_back;
    memcpy((void*)p1, k.ps, PSSZ);
    // the hands are a model number, and those are dealt anew when a save is loaded
    G(int, p1 + 0xc0) = G(int, p0 + 0xc0);
    PsTime(p1) = PsTime(p0);
    PsFlags(p1) &= 0xefffffff;
    G(u32, p1 + 0xa8) = 1;
    Face(p1, k.look);
    float o[3];
    memcpy(o, k.at, 12);
    SetOrigin(E1, o);
    g_place = false;
    Health(E1) = k.health;
    Log("player 2 back at %.0f %.0f %.0f with health %d", o[0], o[1], o[2], k.health);
    g_back = 0;
}

static bool Friend(u32 e) {
    return Health(e) > 0 && Sentient(e) && Sentient(E0) && G(int, Sentient(e) + 4) == G(int, Sentient(E0) + 4);
}

// Both players look like the friendly soldier nearest to the host. With none alive anywhere they look like any soldier
// until there is one.
static bool g_undressed;

static u32 Dress() {
    float *o = PsOrigin(Ps(E0)), best[2] = {1e18f, 1e18f};
    u32 who[2] = {};
    for (int i = 2; i < g_entities; i++) {
        u32 e = Ent(i);
        if (!InUse(e) || Type(e) != SOLDIER || !Model(e)) continue;
        float d = hypotf(Origin(e)[0] - o[0], Origin(e)[1] - o[1]);
        bool f = Friend(e);
        if (d < best[f]) {
            best[f] = d;
            who[f] = e;
        }
    }
    u32 from = who[1] ? who[1] : who[0];
    g_undressed = !who[1];
    if (from) {
        CopyModel(E0, from);
        CopyModel(E1, from);
    }
    Log("both look like entity %d, %s", from ? EntNo(from) : -1, who[1] ? "a friend" : "no friend is there");
    return from;
}

// Each server frame.
void DressAgain() {
    static int next;
    if (!g_undressed || (g_time < next && next - g_time <= 1000)) return;
    next = g_time + 1000;
    for (int i = 2; i < g_entities; i++) {
        u32 e = Ent(i);
        if (InUse(e) && Type(e) == SOLDIER && Model(e) && Friend(e)) {
            Dress();
            return;
        }
    }
}

// The guest comes in with the host's weapons and stance, and both look like the soldier nearest to the host. Not all:
// the looks again, once the mission has put the host at the start.
void Join(bool all) {
    u32 p0 = Ps(E0), p1 = Ps(E1);
    float* o = PsOrigin(p0);
    if (all) {
        Flags(E1) &= ~5u;
        memcpy((void*)p1, (void*)p0, PSSZ);
        G(u32, p1 + 0xa8) = 1;
        Look();
        g_place = true;
        // the guest's game still shows the failed mission
        if (g_restarts) {
            Tell("time_slow 0 1 1");
            Tell("snd_fade 1 0");
            Tell("clear_blur");
            Tell("closedeadscreen");
        }
        g_red = g_redEnd = 0;
        g_over = false;
        for (int i = 0; i < 2; i++) {
            g_down[i] = false;
            g_maxHealth[i] = Health(Ent(i));
        }
        Log("health %d %d", g_maxHealth[0], g_maxHealth[1]);
        JoinSound();
        ForgetGuns();
        if (g_back) Return();
    }
    u32 from = Dress();
    u32 q = all ? p1 : p0;
    if (int w = PsWeapon(q) ? PsWeapon(q) : PsWanted(p0))
        if (all || !PsWanted(p1)) SelectHook(w, 0);
    if (all && PsOffhand(q)) SelectHook(PsOffhand(q), 1);
    Log("yaw %.0f", PsAngles(p0)[1]);
    Log("player 2 in: at %.0f %.0f %.0f, model %u from entity %d, linked %d flags %x, entities %d", o[0], o[1], o[2],
        Model(E1), from ? EntNo(from) : -1, InWorld(E1), G(u8, E1 + 0xa2), g_entities);
    g_joined = true;
    g_first = 60;
}

// The host's co-op saves have their own folder in the profile, and their own "last save": what the host has saved when
// playing alone stays as it is. The folder's name is as long as the game's own: the game has room for 64 letters.
static void OwnSaves() {
    static const char kName[] = "sv_lastCoopSave", kDir[] = "coop", kAny[] = "coop/%s", kSvg[] = "coop/%s.svg",
                      kJpg[] = "coop/%s.jpg", kWrite[] = "coop\\%s.svg", kShot[] = "screenshotJPEG savegame coop/%s";
    Imm(0x44706d, 0x579638, (u32)kAny);
    Imm(0x4c497a, 0x579638, (u32)kAny);
    Imm(0x4c49b5, 0x579640, (u32)kDir);
    Imm(0x4c43d8, 0x5812ec, (u32)kSvg);
    Imm(0x4c44ef, 0x5812ec, (u32)kSvg);
    Imm(0x4c4413, 0x5812c4, (u32)kJpg);
    Imm(0x4e035d, 0x5837c8, (u32)kWrite);
    Imm(0x4e051b, 0x5837a8, (u32)kShot);
    for (u32 a : {0x449d5e, 0x449d84, 0x4c8f27}) Imm(a, 0x5799d4, (u32)kName);
    if (!G(u32, 0x8254a4)) return; // the game has yet to make its settings, and makes this one then
    u32 v = Dvar(kName);
    if (v)
        ((u32(__cdecl*)(u32, const char*, int, int, const char*, int, int))0x431bf0)(v, kName, 7, 0x1001, "", 0, 0);
    else
        v = ((u32(__cdecl*)(const char*, int, int, const char*, int, int))0x431d00)(kName, 7, 0x1001, "", 0, 0);
    G(u32, 0x8254a4) = v;
    Log("last co-op save: %s", G(char*, v + 8));
}

void HookCheckpoints() {
    OwnSaves();
    HookCall(0x4e40a9, (void*)KeepEntry);
    HookCall(0x4da55a, (void*)LoadEntry);
    HookCall(0x518f68, (void*)CoverEntry);
}

// ---- the host's save and reload keys: the game itself has no way to save in the middle of a mission

// The game's own request for a save, one that counts at once.
static int Request(const char* name) {
    int r;
    __asm__ volatile("pushl $2\n pushl %3\n pushl %3\n movl $0x44a140,%%eax\n call *%%eax\n addl $12,%%esp"
                     : "=a"(r)
                     : "b"(name), "D"(1), "r"("")
                     : "ecx", "edx", "memory", "cc");
    return r;
}

static void Hint(const char* s) {
    Notice(s, false, 4000);
}

static void SaveNow() {
    static int turn;
    g_saveLater = false;
    if (g_down[0] || g_down[1]) return Hint("Cannot save while a player is down.");
    if (Health(E0) * 3 < g_maxHealth[0] || (g_joined && Health(E1) * 3 < g_maxHealth[1]))
        return Hint("Cannot save while a player is badly hurt.");
    char name[64];
    snprintf(name, sizeof name, "autosave\\%s-coop%d", MapName(), turn++ % 3 + 1);
    int r = Request(name);
    Log("save key: %s, %d", name, r);
    if (r < 0) Hint("The game cannot save now."); // else it says "Game Saved" itself
}

// A load takes both players back, so its key must be held.
static const int LOADHOLD = 1000;
static int g_loadHeld; // ms

int LoadHeld() {
    return g_loadHeld * 100 / LOADHOLD;
}

void SaveKeys() {
    static bool save, load;
    static DWORD last, since; // since: the reload key is held, 0 once it has done its work
    DWORD now = GetTickCount();
    bool s = CoopKey(KEY_SAVE), l = CoopKey(KEY_LOAD), saves = s && !save, loads = l && !load, up = !l && load;
    save = s;
    load = l;
    g_loadHeld = 0;
    // 1c60f54, 1c60f58: the mission has failed and the last checkpoint is about to load
    if (g_connState != 4 || g_waiting || *g_nextMap || G(int, 0x1c60f54) || G(int, 0x1c60f58)) {
        since = 0;
        return;
    }
    if ((saves || (g_saveLater && !g_down[0] && !g_down[1])) && now - last >= 2000) {
        last = now;
        SaveNow();
    }
    if (loads && now - last >= 2000) since = now | 1;
    if (!since) return;
    if (up) {
        since = 0;
        Hint(("Hold " + KeyName(KEY_LOAD) + " to load the last save.").c_str());
    } else if ((int)(now - since) < LOADHOLD)
        g_loadHeld = std::max(0, (int)(now - since));
    else {
        since = 0;
        last = now;
        Log("reload key");
        Cmd("loadgame_continue");
    }
}
