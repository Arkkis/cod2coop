// The link between the two games: what the engine side (coop.cpp) hands over and gets back. The network itself runs on
// its own thread (net.cpp).
#pragma once
#include <vector>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef std::vector<u8> Bytes;

// One world frame, taken apart so that only its changes need to travel
struct FrameEnt {
    u8 state[160];
    Bytes tail;
    int v[6] = {}, span = 1;
}; // the entity state, and what the demo format writes after it; how far it moved in the span of frames since the one
   // it was packed against

struct FrameAnim {
    u16 id;
    Bytes tree;
    std::vector<u16> clocks;
}; // clocks: where in the tree a running animation's time stands, the time before it follows

struct FrameTimes {
    std::vector<FrameAnim> last;
}; // the frame before, as the game wrote it

struct Frame {
    u32 n = 0;
    Bytes msg;
    std::vector<FrameEnt> ents;
    std::vector<FrameAnim> anims;
};

// frame.cpp
bool FrameFromDemo(const Bytes& msg, const Bytes& ents, u32 count, const Bytes& anims,
                   Frame& out); // rounds the moving coordinates: both sides then hold the same frame
void FrameToDemo(const Frame& f, int seq, Bytes& out);
void FrameClocks(Frame& f, FrameTimes& t);              // finds the running animations and rounds their times
Bytes FramePack(Frame& f, const Frame* base, int span); // span: how many frames base is older
bool FrameUnpack(const Bytes& in, const Frame* base, int span, Frame& out);

// net.cpp
struct NetRec {
    char type;
    Bytes d;
    u32 at = 0;
}; // at: when it arrived, GetTickCount. Type: H the demo header, C server commands, S a world frame in the demo format.
   // V a game setting the mission changed: its name and value, both ended by a 0

void NetStart(
    bool host, const char* join,
    bool menu); // join: the code or address typed in the menu, or ""; menu: online unless the settings say otherwise
bool NetUp();
bool NetTake();                                       // true once for each new link, which counts as up from then on
void NetStatus(char* status, char* invite, int size); // for the menu
char NetHead();                                       // guest: the type of the record waiting first, or 0
void NetSendReliable(char type, const Bytes& d);      // host: arrives once, in order, before any frame sent after it
void NetSendFrame(Frame& f);                          // host: may be lost
void NetSendInput(const u8* cmd48);                   // guest
bool NetNextInput(u8* cmd48);                         // host
bool NetNextRec(NetRec& r, u32& skipped); // guest: the next record; frames older than the newest three are skipped
void NetBye();                            // tells the other side at once that this game is closing
