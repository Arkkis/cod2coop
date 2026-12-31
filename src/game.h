// What we know of CoD2SP_s.exe: its memory, the fields of its structures and how to call it. Addresses: our own
// decompile of the game.
#pragma once
#include "net.h"
#define G(T, a) (*(T*)(a))

// ---- main.cpp: log and patches
void Log(const char* f, ...); // a line that begins with [COOP] is for the crash reports and gets no time
bool Poke(u32 a, const void* p, int n);
void* Hook(u32 a, void* to, int n, const char* expect); // returns a trampoline to the original
bool HookCall(u32 site, void* to);
void Imm(u32 a, u32 was, u32 to); // replaces a number inside an instruction

extern bool g_windowed;            // the picture is in a window
void Borderless(bool on);         // the window covers the screen, without a frame

// ---- report.cpp: a text file after a crash or a freeze, and the lines that the crash report is made from
void ReportInit(const char* log);
void ReportModules(); // those that came since the last time
void ReportEnd(); // the game closes as it should
void ReportLine(const char* s); // of the log
void ReportBeat();              // the game is alive
void ReportFatal(const char* text);

// ---- update.cpp: a newer release of the mod, offered at the start
void UpdateWaitForOld();
void UpdateCheck();
void UpdateLook();                       // for a newer version, asked for on the Co-op page
int UpdateLooked(std::string& version);  // once: 1 none, 2 this one, -1 no answer; 0: not yet
bool StartAnew(bool update);             // the game, without co-op; update: it offers the newer version

// ---- engine.cpp
typedef int(__cdecl* FileIO)(void*, int, int);
void EngineInit(const char* log);
void Cmd(const char* s); // a console command

// ---- coop.cpp
void CoopInit();
void CoopFrame();
bool CoopWrite(const void* p, int n, int h);    // the game writes a file; true: taken, nothing goes to disk
bool CoopRead(void* p, int n, int h, int* got); // the game reads a file; true: answered from the network
// only with COOP_TEST, from cmd.txt
void CoopWin(const char* next);                 // ends the mission ...
void CoopKill(int n);                           // ... kills a player ...
void CoopHurt(int n, int health);               // ... leaves them this much health ...
void CoopPress(int ms, int key);                // ... or holds one of this player's keys

// ---- menu.cpp
int __cdecl MenuOpen(const char* name, int* h, int a, int b);
bool MenuRead(char* p, int n, int h, FileIO read);

// clang-format off
// ---- entities. Player 1 (the host) is entity 0, player 2 (the guest) entity 1
static const int ENT = 0x1b15f00, ENTSZ = 0x1fc, CLSZ = 0xaa08, GCLSZ = 0x86b8, PSSZ = 0x85c0;
static const u32 E0 = ENT, E1 = ENT + ENTSZ;
static const u32 NOBODY = 0x7ff; // "no entity" in Rides()
static const u8 SOLDIER = 9;     // Type() of a soldier

inline u32 Ent(int n) { return ENT + n * ENTSZ; }
inline int EntNo(u32 e) { return (e - ENT) / ENTSZ; }
inline u8& Type(u32 e) { return G(u8, e); }
inline u16& Number(u32 e) { return G(u16, e + 8); }
inline int& MoveKind(u32 e) { return G(int, e + 0x14); } // how the body's place goes on between two snapshots
inline float* BodyAt(u32 e) { return (float*)(e + 0x20); }
inline int& TurnKind(u32 e) { return G(int, e + 0x38); }
inline float& BodyPitch(u32 e) { return G(float, e + 0x44); }
inline float& BodyYaw(u32 e) { return G(float, e + 0x48); }
inline u8& InWorld(u32 e) { return G(u8, e + 0xa0); }
inline u8& InUse(u32 e) { return G(u8, e + 0xa4); }
inline int& Contents(u32 e) { return G(int, e + 0xc0); }
inline float* Origin(u32 e) { return (float*)(e + 0xdc); }
inline float* Angles(u32 e) { return (float*)(e + 0xe8); }
inline u32& Rides(u32 e) { return G(u32, e + 0xf4); } // a player's vehicle or gun; the user of a vehicle or gun
inline u32& Ps(u32 e) { return G(u32, e + 0xfc); } // the player state, see below
inline u32& Actor(u32 e) { return G(u32, e + 0x100); }
inline u32& Sentient(u32 e) { return G(u32, e + 0x104); }
inline u32& Vehicle(u32 e) { return G(u32, e + 0x108); }
inline u8& OnGun(u32 e) { return G(u8, e + 0x112); }
inline u8& Model(u32 e) { return G(u8, e + 0x114); }
inline u8& ModelSkin(u32 e) { return G(u8, e + 0x115); }
inline u16& ClassName(u32 e) { return G(u16, e + 0x118); }
inline u16& TargetName(u32 e) { return G(u16, e + 0x120); }
inline u32& Flags(u32 e) { return G(u32, e + 0x128); } // 1: takes no damage, 4: no target for the enemy
inline int& Health(u32 e) { return G(int, e + 0x13c); }
inline u32& Link(u32 e) { return G(u32, e + 0x1c8); } // what the entity is attached to: the parent, and at +8 the tag
inline u32 LinkParent(u32 link) { return G(u32, link); }
inline u16 LinkTag(u32 link) { return G(u16, link + 8); }
inline u32 VehicleInfo(u32 e) { return 0x1c7fa80 + G(short, Vehicle(e) + 0x170) * 0x270; } // starts with its name
inline u8* Parts(u32 e) { return (u8*)(e + 0x1d4); } // seven attached models ...
inline u16* PartTags(u32 e) { return (u16*)(e + 0x1dc); } // ... and where they hang
inline u32& Tree(u32 e) { return G(u32, e + 0x1f4); } // the running animations

// ---- the player state, and the command (Cmd...) and settings the game keeps behind it
inline int& PsTime(u32 p) { return G(int, p); }
inline u32& PsFlags(u32 p) { return G(u32, p + 0xc); } // 1: prone, 2: crouched, 0x20: on a ladder, 0x10000000: view held by a vehicle
inline float* PsOrigin(u32 p) { return (float*)(p + 0x14); }
inline float* PsVelocity(u32 p) { return (float*)(p + 0x20); }
inline int& PsWeaponTime(u32 p) { return G(int, p + 0x34); } // ms until the weapon has done what it does
inline int* PsTurn(u32 p) { return (int*)(p + 0x54); } // what is added to the mouse's angles
inline int& PsGround(u32 p) { return G(int, p + 0x60); } // the entity underfoot, 0x7ff: in the air
inline float* PsLadder(u32 p) { return (float*)(p + 0x64); } // away from the ladder
inline u32& PsSeat(u32 p) { return G(u32, p + 0x7c); } // on a gun (0x300), in a vehicle (0x60000)
inline int& PsOffhand(u32 p) { return G(int, p + 0xac); }
inline int& PsWeapon(u32 p) { return G(int, p + 0xb0); }
inline int& PsWeaponState(u32 p) { return G(int, p + 0xb4); }
inline float& PsAim(u32 p) { return G(float, p + 0xb8); } // 0 to 1: how far the sights are up
inline float* PsAngles(u32 p) { return (float*)(p + 0xc4); }
inline int* PsAmmo(u32 p) { return (int*)(p + 0x118); }
inline u32* PsWeapons(u32 p) { return (u32*)(p + 0x518); } // a bit for each weapon the player has
inline u8* PsSlots(u32 p) { return (u8*)(p + 0x528); } // 1 and 2: the guns
inline u32& PsGun(u32 p) { return G(u32, p + 0x564); }
inline u32& PsGunEnt(u32 p) { return G(u32, p + 0x568); }
inline u32& PsConnected(u32 p) { return G(u32, p + 0x85c0); } // 2: plays
inline u32& PsButtons(u32 p) { return G(u32, p + 0x85c8); }
inline u8& PsWanted(u32 p) { return G(u8, p + 0x85cc); } // the weapon the command asks for
inline int* PsMouse(u32 p) { return (int*)(p + 0x85d0); }

// ---- weapons: definitions by number
inline u32 WeaponDef(int w) { return G(u32, 0x1c64548 + w * 4); }

// ---- the game's globals
#define g_recording G(u8, 0x617dbe)
#define g_demoFile G(int, 0x617e00)
#define g_catcher G(int, 0x617f04) // who takes the keys: 0: the mission, 1: the console, others: menus
#define g_connState G(int, 0x5d5680) // 0: main menu, 1: film, 4: in a mission
#define g_demoPlaying G(u8, 0x617dbc)
#define g_time G(int, 0x1c60534) // the server's
#define g_speed G(float, 0x747edc) // below 1: slow motion
#define g_entities G(int, 0x1c6050c)
#define g_clients G(u32, 0x1c60500)
#define g_nextMap ((char*)0x1c57d88) // the mission was won, this one is next
#define g_snapTime G(int, 0x617f14)  // guest: the newest snapshot's time, the clock, and the times that go with it
#define g_clock G(int, 0x825a04)
#define g_clockBase G(int, 0x82243c)
#define g_clockOld G(int, 0x6204ec)
#define g_drawnTime G(int, 0xf708dc)
#define SVCL(i) (G(u32, 0x825508) + (i) * CLSZ) // the server's client

// ---- texts and models by number
#define g_strings G(u32, 0x8aed00)

inline const char* Str(u32 id) { return id ? (const char*)(g_strings + 4 + id * 8) : ""; }
inline void KeepStr(u32 id) { G(u16, g_strings + id * 8 + 2)++; } // one more user of the text
inline u16& ConfigStr(int i) { return G(u16, 0x815420 + i * 2); }
inline u16& ModelName(int m) { return G(u16, 0x81545a + m * 2); }

// ---- script calls: the arguments lie from ArgTop downwards, each a value and its type
#define g_argTop G(u32, 0xa01890)
#define g_argCount G(u32, 0xa01898)
// clang-format on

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

inline void SetOrigin(u32 e, const float* at) {
    CallA(0x4e8890, e, (u32)at);
}

// Off whatever the entity is attached to.
inline void Detach(u32 e) {
    CallA(0x4d6720, e);
}

// After every change of an entity's model or attached models.
inline void ModelChanged(u32 e) {
    CallA(0x4d6110, e);
}

inline void SpawnPlayer(u32 e) {
    ((void(__cdecl*)(u32))0x4e9010)(e);
}

inline void EndDemo() {
    ((void (*)())0x408270)();
}
