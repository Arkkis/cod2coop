// Settings that the mission's scripts change and the picture depends on. The game keeps them to itself, so the guest is
// told of each change.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>
#include <map>

static const char* const kShared[] = {"ui_deadquote",
                                      "ui_victoryquote",
                                      "cg_drawHUD",
                                      "cg_fov",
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
static std::map<std::string, std::string> g_told; // guest: the host's values

u32 Dvar(const char* n) {
    return ((u32(__cdecl*)(const char*))0x431260)(n);
}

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
static std::string g_aim[2], g_aimSent[2]; // the guest's pair, on both sides
extern "C" {
u32 g_aimOf; // the player whose aim the game is working out
void AimEntry();
}
__asm__(".globl _AimEntry\n"
        "_AimEntry:\n"
        " movl %eax, _g_aimOf\n"
        " movl $0x534aa0, %ecx\n"
        " jmp *%ecx\n");

static void __cdecl AimSet(int i, const char* s) {
    if (g_aimOf == E1)
        g_aim[i - 11] = s ? s : "";
    else
        ((void(__cdecl*)(int, const char*))0x448b80)(i, s);
}

// Guest: the host's pair came with the mission's config strings, ours goes in its place.
static void __cdecl AimDraw() {
    DrawTags();
    DrawBig();
    if (g_aim[0].empty()) return;
    char num[4];
    const char* v[2] = {num, 0};
    u32 kept[3] = {G(u32, 0x6c0280), G(u32, 0x6bb684), G(u32, 0x6bb688)};
    for (int i = 0; i < 2; i++) {
        u32 id = G(u16, 0x620506 + i * 2);
        if (g_aim[i] == Str(id)) continue;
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

// The mission's config strings (objectives, sounds, fog and more) come with the stream's header, and each later change
// as a command. The guest's game loses the commands that come before its own level is ready, so the host sends each
// change this way too. Not the background sound and the aimed friend, which are each player's own.
static const int TEXTS = 0x800;
static std::string g_text[TEXTS];         // host: what the guest was told
static std::map<int, std::string> g_late; // guest: the changes since the header
static bool g_starting;                   // guest: the level is not ready yet

static bool Own(int i) {
    return i == 3 || i == 5 || i == 11 || i == 12;
}

// Weapons and the items on the ground go by number, in the order in which a game loaded them. A host who comes from a
// save or brings guns from the mission before has others than the guest's level alone would load, so the guest loads the
// host's first, in the host's order. The list goes out ahead of the stream's header, later weapons as they come.
static std::vector<std::string> g_guns; // the host's, from number 1 on: what the guest was told, or has heard
static size_t g_gunsIn;                 // guest: how many of them this level has
static bool g_gunsNext;                 // guest: the list is for the mission that comes next

static void SendGuns(bool all) {
    if (all) {
        g_guns.clear();
        SendValue("guns", "");
    }
    for (int n = G(int, 0x1cbad9c); (int)g_guns.size() < n;) {
        u32 d = WeaponDef((int)g_guns.size() + 1);
        g_guns.push_back(d ? G(const char*, d) : "");
        SendValue("gun", g_guns.back());
    }
}

void LoadGuns(bool level) {
    if (level)
        g_gunsIn = 0;
    else if (g_gunsNext)
        return;
    while (g_gunsIn < g_guns.size()) {
        const char* name = g_guns[g_gunsIn].c_str();
        int want = (int)++g_gunsIn, had = G(int, 0x1cbad9c);
        // while a level starts its server also gets to know the weapon
        int is = ((int(__cdecl*)(const char*, u32))0x4dc5f0)(name, level ? 0x522ba0 : 0);
        if (is != want) Log("weapon %d of the host, %s, is %d here", want, name, is);
        if (level || G(int, 0x1cbad9c) == had) continue;
        Log("the host's mission has a new weapon %d, %s", want, name);
        // the game may have looked for its model already
        if (is > 0 && !G(u32, 0x1040c84 + is * 36)) G(u32, 0x1040c80 + is * 36) = 0;
    }
    if (level) Log("%u weapons as on the host", (u32)g_gunsIn);
}

void KeepTexts() {
    SendGuns(true);
    // the header is written from what the host's own game has heard, which can be behind its server
    for (int i = 0; i < TEXTS; i++) g_text[i] = Str(G(u16, 0x6204f0 + i * 2));
}

static void SendTexts() {
    SendGuns(false);
    if (!g_headed) return; // the guest forgets what comes before the header
    for (int i = 0; i < TEXTS; i++) {
        const char* s = Str(ConfigStr(i));
        if (Own(i) || g_text[i] == s) continue;
        g_text[i] = s;
        SendValue(("text" + std::to_string(i)).c_str(), g_text[i]);
    }
}

// Once a second, both games: what player 2 has at that time of the mission. tools/pair.sh compares the two logs.
void LogState(int time, u32 ps) {
    static int last;
    if (time == last || time % 1000 >= 50) return;
    last = time;
    u32 h = 2166136261u;
    for (int i = 0; i < TEXTS; i++)
        if (!Own(i) && i != 1) // 1: each game's own settings
            for (const char* s = Str(g_guest ? G(u16, 0x6204f0 + i * 2) : ConfigStr(i)); *s; s++)
                h = (h ^ (u8)*s ^ i) * 16777619u;
    const float* o = PsOrigin(ps);
    Log("state %d: at %.0f %.0f %.0f health %d weapon %d texts %08x", time, o[0], o[1], o[2], G(int, ps + 0x108),
        PsWeapon(ps), h);
}

// Host: how full the game's tables are. It ends the mission when one is.
void LogTables() {
    static int most[3];
    int now[3] = {g_entities, 0, 0};
    for (int i = 0; i < TEXTS; i++) now[1] += *Str(ConfigStr(i)) != 0;
    for (int i = 0; i < 32; i++) now[2] += G(u32, 0x1c60f60 + i * 4) != 0;
    bool more = false;
    for (int i = 0; i < 3; i++)
        if (now[i] > most[i] + (i < 2 ? 15 : 3)) more = true;
    if (!more) return;
    memcpy(most, now, sizeof most);
    Log("tables: %d of 2046 entities, %d of %d texts, %d of 32 dropped weapons", now[0], now[1], TEXTS, now[2]);
}

void NewTexts() {
    g_late.clear();
    g_starting = true;
    g_gunsNext = false;
}

void LateTexts() {
    if (!g_starting) return;
    g_starting = false;
    for (auto& v : g_told) SetValue(v.first.c_str(), v.second.c_str()); // the level's own scripts have run here too
    u32 kept[3] = {G(u32, 0x6c0280), G(u32, 0x6bb684), G(u32, 0x6bb688)};
    for (auto& t : g_late) {
        if (t.second == Str(G(u16, 0x6204f0 + t.first * 2))) continue;
        std::string num = std::to_string(t.first);
        G(u32, 0x6c0280) = 3;
        G(u32, 0x6bb684) = (u32)num.c_str();
        G(u32, 0x6bb688) = (u32)t.second.c_str();
        ((void(__cdecl*)())0x401520)(); // the text
        ((void(__cdecl*)())0x4a5bc0)(); // and what the game makes of it
        Log("late text %d: %.80s", t.first, t.second.c_str());
    }
    G(u32, 0x6c0280) = kept[0];
    G(u32, 0x6bb684) = kept[1];
    G(u32, 0x6bb688) = kept[2];
    g_late.clear();
    LateEcho();
}

// Guest: in its place among the world frames, so it shows when the host saw it.
void TakeValue(const Bytes& b) {
    if (b.empty() || b.size() > 2048 || b.back()) return; // the game's own texts end at 1024
    const char* n = (char*)&b[0];
    size_t l = strlen(n) + 1;
    if (l >= b.size() || TakeTag(n, n + l) || TakeSound(n, n + l)) return;
    if (!strcmp(n, "aim0") || !strcmp(n, "aim1")) {
        g_aim[n[3] - '0'] = n + l;
        return;
    }
    if (!strcmp(n, "guns")) {
        g_guns.clear();
        g_gunsIn = 0;
        g_gunsNext = true;
        return;
    }
    if (!strcmp(n, "gun")) {
        if (g_guns.size() < 127) g_guns.push_back(n + l);
        return;
    }
    if (int i; sscanf(n, "text%d", &i) == 1) {
        if (g_starting && i >= 0 && i < TEXTS) g_late[i] = n + l;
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
            g_told[n] = n + l;
        }
}

void SendValue(const char* name, const std::string& value) {
    Bytes b(name, name + strlen(name) + 1);
    b.insert(b.end(), value.c_str(), value.c_str() + value.size() + 1);
    NetSendReliable('V', b);
}

// Host: whatever has changed, or everything over a new link.
static void SendValues(bool all) {
    static DWORD at;
    static bool fresh;
    if (all) {
        for (bool& h : g_hasValue) h = false;
        fresh = true;
    }
    if (!NetUp() || (!all && GetTickCount() - at < 25)) return;
    at = GetTickCount();
    for (int i = 0; i < SHARED; i++)
        if (u32 v = Dvar(kShared[i])) {
            std::string now = Value(v);
            if (g_hasValue[i] && g_value[i] == now) continue;
            g_hasValue[i] = true;
            g_value[i] = now;
            SendValue(kShared[i], now);
        }
    for (int i = 0; i < 2; i++)
        if (fresh || g_aimSent[i] != g_aim[i]) {
            g_aimSent[i] = g_aim[i];
            SendValue(i ? "aim1" : "aim0", g_aim[i]);
        }
    fresh = false;
    if (g_streaming) SendTexts();
}

// Guest, once the link is gone: their own settings again.
static void RestoreValues() {
    g_told.clear();
    for (int i = 0; i < SHARED; i++)
        if (g_hasValue[i]) {
            g_hasValue[i] = false;
            SetValue(kShared[i], g_value[i].c_str());
        }
}

void Values(bool link) {
    if (g_host)
        SendValues(link);
    else if (!NetUp())
        RestoreValues();
}

void HookSettings() {
    if (g_guest) {
        HookCall(0x4bfabe, (void*)AimDraw);
        // the names under which the host's game tells the guest about weapons and blur
        Imm(0x4a6b12, 0x57f6ec, (u32) "s2");
        Imm(0x4a710f, 0x57f56c, (u32) "offhan2");
        Imm(0x4a6efb, 0x57f608, (u32) "scr_blu2");
        Imm(0x4a7074, 0x57f5a0, (u32) "l2");
        return;
    }
    HookCall(0x534d8f, (void*)AimEntry);
    for (u32 a : {0x534af8, 0x534b55, 0x534b9f, 0x534bd1, 0x534be4, 0x534bf7, 0x534c32, 0x534c53, 0x534c71})
        HookCall(a, (void*)AimSet);
}
