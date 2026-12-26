// What the co-op files share with each other. Each file installs its own hooks (Hook...).
#pragma once
#include "game.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

extern bool g_host, g_guest; // the role for this run of the game; neither: the game as it was

// ---- calls into the game that take their arguments in registers
inline void CallA(u32 fn, u32 eax, u32 edx = 0) {
    u32 c = fn;
    __asm__ volatile("call *%%ecx" : "+a"(eax), "+d"(edx), "+c"(c) : : "memory", "cc");
}

inline void CallDI(u32 fn, u32 edi) {
    u32 a, d, c = fn;
    __asm__ volatile("call *%%ecx" : "=a"(a), "=d"(d), "+c"(c) : "D"(edi) : "memory", "cc");
}

inline void CallSI(u32 fn, void* esi, u32 edx) {
    u32 a, c = fn;
    __asm__ volatile("call *%%ecx" : "=a"(a), "+d"(edx), "+c"(c) : "S"(esi) : "memory", "cc");
}

// ---- host.cpp: the host's frame, player 2 on the host's server, the stream for the guest
extern bool g_streaming; // the mission is being recorded for the guest
extern bool g_joined;    // the guest sees the mission and plays
extern int g_first;      // inputs left of the guest's first second
extern u32 g_restarts;   // counts the streams: a new one begins with every mission, load and link
void Alone();            // the guest is gone
void HostLink();
void HostFrame();
void HookHost();

// ---- playback.cpp: the guest's game plays the host's stream
void GuestLink();
void GuestFrame();
void EndLate();
void HookPlayback();

// ---- place.cpp: where the guest stands, rides and drives
extern bool g_place;  // the guest still needs a place on foot
extern u32 g_tank;    // the guest's own tank
extern int g_tankOut; // until when it is knocked out
void CopyModel(u32 to, u32 from);
void Look(); // the guest looks the same way as the host
u32 HostTank();
void Follow(); // each server frame
void HookPlace();

// ---- health.cpp: down and up again, the hurt screen, messages
extern bool g_down[2];
extern int g_maxHealth[2];
extern int g_red, g_redEnd;
void Tell(const char* s); // a server command for the guest
void Say(const char* s);  // a message on both screens
void Up(int n, int health);
void __cdecl hDie(u32 e, u32 by, u32 who, int dmg, int mod, int weapon, float* dir, int place); // instead of the game's death
void Downed(); // each server frame
void HurtScreen(u32 huds);
void HookHealth();

// ---- scripts.cpp: what the mission's scripts ask and do about "the player"
extern "C" void __cdecl SelectHook(int w, int offhand); // tells the guest which weapon to take in hand
void KeepArgs(bool on);
int TankNo(); // the entity number of the guest's tank, or -1
void Sentients();
void HookScripts();

// ---- checkpoint.cpp: player 2 beside the game's saves
extern bool g_loaded; // a save was loaded since the last server frame
const char* MapName();
void FindKept();
void Join(bool all);
void HookCheckpoints();

// ---- body.cpp: the players' bodies, seen from outside
void Animate();
void Hands(int n);
void Share();
void Sample(int k);
void Smooth(int k);

// ---- settings.cpp: settings and aim names that the guest is told of
u32 Dvar(const char* name); // the game's setting, or 0
void TakeValue(const Bytes& b);
void Values(bool link); // link: a new one has begun
void HookSettings();
