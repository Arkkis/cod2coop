// Settings that the mission's scripts change and the picture depends on. The game keeps them to itself, so the guest is
// told of each change.
#define WIN32_LEAN_AND_MEAN
#include "coop.h"
#include <windows.h>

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

// Guest: in its place among the world frames, so it shows when the host saw it.
void TakeValue(const Bytes& b) {
    if (b.empty() || b.back()) return;
    const char* n = (char*)&b[0];
    size_t l = strlen(n) + 1;
    if (l >= b.size() || TakeTag(n, n + l)) return;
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
}

// Guest, once the link is gone: their own settings again.
static void RestoreValues() {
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
