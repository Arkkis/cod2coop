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

// ---- host.cpp: the host's frame, player 2 on the host's server, the stream for the guest
extern bool g_streaming; // the mission is being recorded for the guest
extern bool g_joined;    // the guest sees the mission and plays
extern int g_first;      // inputs left of the guest's first second
extern bool g_between;   // the guest waits on the screen between two missions
extern bool g_waiting;   // the mission crawls until the guest has loaded it
extern u32 g_restarts;   // counts the streams: a new one begins with every mission, load and link
void Alone();            // the guest is gone
int WaitLeft();          // seconds until the mission starts without the guest
void HostLink();
void HostFrame();
void HookHost();

// ---- playback.cpp: the guest's game plays the host's stream
void GuestLink();
void GuestFrame();
void GuestLevel(); // every frame, whatever the role
void EndLate();
void HookPlayback();

// ---- place.cpp: where the guest stands, rides and drives
extern bool g_place;  // the guest still needs a place on foot
extern u32 g_tank;    // the guest's own tank
extern int g_tankOut; // until when it is knocked out
void CopyModel(u32 to, u32 from);
void Face(u32 ps, const float* angles); // turns a player whose mouse stands somewhere else
void Look();                            // the guest looks the same way as the host
u32 HostTank();
u32 Cannon(u32 player);
void LeaveCannon(u32 player);
bool Riding(u32 player);
void Follow(); // each server frame
void DressAgain(); // each server frame
extern "C" void MateEntry();
// the guest beside the host, or with 0 the host beside the guest; false: they are on one ride already, or there is no room
bool Bring(int n = 1);
bool ShutIn(int n); // each server frame while player n is down: nobody can walk to them
void HookPlace();

// ---- health.cpp: down and up again, the hurt screen, messages
extern bool g_down[2];
extern int g_maxHealth[2];
extern int g_red, g_redEnd;
void Tell(const char* s); // a server command for the guest
void TellSound(const char* alias); // only the guest hears it
void Say(const char* s);  // a message on both screens
void SayTo(int n, const char* s); // on player n's only
void Each(int n, const char* own, const char* other); // one for player n, another one for their friend
extern bool g_over; // both were down, the mission is lost
extern int g_upAt; // when player 1 last got up
void Up(int n, int health);
// instead of the game's death
void __cdecl hDie(u32 e, u32 by, u32 who, int dmg, int mod, int weapon, float* dir, int place);
void Downed(); // each server frame
int ReviveLeft(); // seconds until the one who is down dies; 0: no limit, -1: they get up by themselves, -2: too late
int HelpedUp(); // how far the one who is down has been helped up, in percent
int GivingUp(); // how long they have held USE to give up, in percent
void HurtScreen(u32 huds);
void SetReviveTime(int seconds); // until a downed player dies without help; 0: never
void HookHealth();
void HookPickups();

// ---- scripts.cpp: what the mission's scripts ask and do about "the player"
extern "C" void __cdecl SelectHook(int w, int offhand); // tells the guest which weapon to take in hand
void KeepArgs(bool on);
int TankNo(); // the entity number of the guest's tank, or -2
void Sentients();
extern "C" u32 ObjectOf(u32 n); // the script object of an entity
void Script(u32 at, const char* name, void* to, void* old); // replaces a script function
void ForgetGuns(); // a new mission or a checkpoint
void GunAgain();   // player 2 has got off
void HookScripts();

// ---- checkpoint.cpp: player 2 beside the game's saves
extern bool g_loaded; // a save was loaded since the last server frame
const char* MapName();
void FindKept();
void SaveKeys(); // host, each picture: the save and reload keys
extern bool g_saveLater; // the save at the start of a mission waits until nobody is down
int LoadHeld();  // how far the reload key has been held, in percent
void Join(bool all);
void HookCheckpoints();

// ---- body.cpp: the players' bodies, seen from outside
u32 BodySet(); // the players' own set of animations, made anew for each level; 0: none
void HideTrees(bool on);
void Animate();
void Flinch(int n, const float* dir);
void Hands(int n);
void Share();
void Sample(int k);
void Smooth(int k);

// ---- lag.cpp: player 2's shots count in the picture they aimed at
void SeenAt(int time); // the time in their picture, with each command
void Remember();       // each server frame
void HookLag();

// ---- sound.cpp: what each player hears
void TouchPlace(u32 trig, int n); // player n stands in this trigger
void Places();                    // each server frame
void JoinSound();
bool TakeSound(const char* name, const char* value); // from the host
void GuestSong();                                    // guest: each frame of a level that is ready
void LateEcho();
void HookSound();

// ---- ambient.cpp: the random sounds of the place where each player is
void AmbientFresh(); // a new mission or a checkpoint
void AmbientJoin();
void AmbientEnter(int n, const std::string& in);
bool AmbientLoop(int ent, const char* alias, const std::string& now); // the mission plays one
bool AmbientSilent(int ent);
void Ambients(); // each server frame

// ---- tag.cpp: the other player's name, markers and the co-op key
static const u32 KEYBIT = 0x40000000; // the guest's co-op key among the buttons of a command
enum { KEY_COOP, KEY_SAVE, KEY_LOAD, KEYS };
bool CoopKey(int key = KEY_COOP); // held now
bool SetKey(int key, const char* name); // false: no such key, or another one has it
std::string PressedKey();
bool OtherKey();              // one that SetKey does not take is pressed
std::string KeyName(int key); // or "" for none
void ShowBig(const char* s);  // in the middle of this player's screen
void DrawBig();
void HostKey();                       // each picture
void KeyIs(int n, bool held, int time);
void Tags(); // each server frame
void ClearTags();
bool TakeTag(const char* name, const char* value); // from the host
bool GuestDown(); // in the guest's game
bool MeDown();    // the player at this computer
void DrawTags();
void HookTags();

// ---- bugreport.cpp: Report bug on the Co-op page
void ReportBug();
void BugFrame(); // each frame, menus too
extern std::string g_notice; // for this player only, drawn for a while
void Notice(const char* s, bool page = true, int ms = 12000); // page: on the Co-op page too

// ---- settings.cpp: settings and aim names that the guest is told of
u32 Dvar(const char* name); // the game's setting, or 0
void TakeValue(const Bytes& b);
void SendValue(const char* name, const std::string& value); // to the guest
void Values(bool link); // link: a new one has begun
void KeepTexts(); // host: the header is about to be written
extern bool g_headed; // host: the guest has been sent the header
void NewTexts();  // guest: a header has come
void LogState(int time, u32 ps);
void LogTables(); // host
void LateTexts(); // guest: the level is ready
void LoadGuns(bool level); // guest: the host's weapons. level: it starts to load
void HookSettings();
