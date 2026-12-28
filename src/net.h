// The link between the two games: what the engine side (coop.cpp) hands over and gets back. The network itself runs on
// its own thread (net.cpp).
#pragma once
#include <string>
#include <vector>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef std::vector<u8> Bytes;
static const int INPUTSZ = 48; // a player's command, as the game keeps it

// One world frame, taken apart so that only its changes need to travel.
static const int STATESZ = 160; // the engine's entity state

struct FrameEnt {
    u8 state[STATESZ];
    Bytes tail;              // what the demo format writes after the state
    int v[6] = {}, span = 1; // how far it moved in the span of frames since the one it was packed against
};

struct FrameAnim {
    u16 id;
    Bytes tree;
    std::vector<u16> clocks; // where in the tree a running animation's time stands; the time before it follows
};

// The frame before, as the game wrote it.
struct FrameTimes {
    std::vector<FrameAnim> last;
};

struct Frame {
    u32 n = 0;
    Bytes msg;
    std::vector<FrameEnt> ents;
    std::vector<FrameAnim> anims;
};

// ---- frame.cpp
// Rounds the moving coordinates: both sides then hold the same frame.
bool FrameFromDemo(const Bytes& msg, const Bytes& ents, u32 count, const Bytes& anims, Frame& out);
void FrameToDemo(const Frame& f, int seq, Bytes& out);
// Finds the running animations and rounds their times.
void FrameClocks(Frame& f, FrameTimes& t);
// span: how many frames base is older.
Bytes FramePack(Frame& f, const Frame* base, int span);
bool FrameUnpack(const Bytes& in, const Frame* base, int span, Frame& out);

// ---- net.cpp
// H: the demo header, C: server commands, S: a world frame in the demo format, V: a game setting the mission changed
// (its name and value, both ended by a 0), M: the name of a film, E: the mission is over and the host in the main menu.
struct NetRec {
    char type;
    Bytes d;
    u32 at = 0; // when it arrived, GetTickCount
};

// join: the code or address typed in the menu, or "": from the menu, the first host found on this network. menu: online unless the settings say otherwise.
void NetStart(bool host, const char* join, bool menu);
void NetJoin(const char* join); // guest: leaves what it was joining and joins this one, as from the menu
bool NetUp();
bool NetTake();                                       // true once for each new link, which counts as up from then on
void NetStatus(char* status, char* invite, int size); // for the menu; status: up to two lines
bool NetOnline();                                     // host: friends join by a code
char NetHead();                                       // guest: the type of the record waiting first, or 0
void NetSendReliable(char type, const Bytes& d);      // host: arrives once, in order, before any frame sent after it
void NetSendFrame(Frame& f);                          // host: may be lost
void NetSendInput(const u8* cmd);                     // guest
bool NetNextInput(u8* cmd);                           // host
bool NetNextRec(NetRec& r, u32& skipped); // guest: the next record; frames older than the newest three are skipped
void NetSendBug(const std::string& id);                // to the other game: its player may add their log to this report
bool NetTakeBug(std::string& id);                      // from the other game
u32 NetLinkNo();                                       // which link this is; 0: none
void NetBye();                            // tells the other side at once that this game is closing
