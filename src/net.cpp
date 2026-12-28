// The link on the GTA mods' transport (core/shared/coop_transport.h): UDP, one peer, everything on one thread of our
// own. World frames may be lost: each is packed against the newest one the guest has confirmed. Everything else arrives
// once and in order.
#include "../core/shared/coop_transport.h"
#include "../core/shared/coop_natlink.h"
#include "../core/shared/coopupnp.h"
#include "../core/shared/coop_update.h"
#include "net.h"
#include "../build/version.h" // made by build.sh from VERSION
#include <stdio.h>
#include "../third_party/zlib/zlib.h"
#include <string.h>
#include <string>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include <algorithm>
#include <ctype.h>
#include <stddef.h>
extern "C" __declspec(dllimport) unsigned __stdcall timeBeginPeriod(unsigned);
void Log(const char* f, ...);

static const u32 MAGIC = 0x32444f43; // "COD2"
static const u32 PROTO = 5;          // raised whenever the two sides would no longer understand each other

enum { HELLO = 1, WELCOME, PART, REL, INP, KEEP, BYE };

#pragma pack(push, 1)

struct Head {
    u32 magic, conn;
    u8 kind, part, parts, zero;
    u32 num, ack, relAck; // ack: the newest frame or input that arrived; relAck: reliable pieces received in a row
};

struct Hello {
    Head h;
    u32 proto, id, tagLo, tagHi;
    char version[24]; // of the mod, for the players only; may be missing
};

#pragma pack(pop)
static const int PIECE = 1100, KEEPFRAMES = 64;
static const int SEAL = 8;               // bytes at the end of every packet but the greetings
static const u32 MESSAGE = 4 << 20;      // the longest message; the start of a mission is about 300 KB
static const u32 WAITING = 64 << 20;     // the most that may wait for a guest's game that loads
static const u8 PACKED = 0x80; // in the type of a reliable message

static bool Pack(const u8* in, u32 n, u8* out, u32 room, u32* to) {
    z_stream z = {};
    if (deflateInit(&z, 6) != Z_OK) return false;
    z.next_in = (Bytef*)in;
    z.avail_in = n;
    z.next_out = out;
    z.avail_out = room;
    int r = deflate(&z, Z_FINISH);
    *to = z.total_out;
    deflateEnd(&z);
    return r == Z_STREAM_END;
}

static bool Unpack(const u8* in, u32 n, u8* out, u32 room, u32* to) {
    z_stream z = {};
    if (inflateInit(&z) != Z_OK) return false;
    z.next_in = (Bytef*)in;
    z.avail_in = n;
    z.next_out = out;
    z.avail_out = room;
    int r = inflate(&z, Z_FINISH);
    *to = z.total_out;
    inflateEnd(&z);
    return r == Z_STREAM_END;
}

// SipHash-2-4: without the key nobody can make the seal of a packet.
static uint64_t Sip(const uint64_t key[2], const u8* d, u32 n) {
    uint64_t v0 = key[0] ^ 0x736f6d6570736575ull, v1 = key[1] ^ 0x646f72616e646f6dull,
             v2 = key[0] ^ 0x6c7967656e657261ull, v3 = key[1] ^ 0x7465646279746573ull;
    auto turn = [](uint64_t v, int k) { return v << k | v >> (64 - k); };
    auto round = [&] {
        v0 += v1, v1 = turn(v1, 13) ^ v0, v0 = turn(v0, 32);
        v2 += v3, v3 = turn(v3, 16) ^ v2;
        v0 += v3, v3 = turn(v3, 21) ^ v0;
        v2 += v1, v1 = turn(v1, 17) ^ v2, v2 = turn(v2, 32);
    };
    for (u32 at = 0; at <= n; at += 8) {
        uint64_t m = 0;
        if (n - at >= 8)
            memcpy(&m, d + at, 8);
        else {
            memcpy(&m, d + at, n - at);
            m |= (uint64_t)(n & 255) << 56;
        }
        v3 ^= m;
        round(), round();
        v0 ^= m;
    }
    v2 ^= 255;
    round(), round(), round(), round();
    return v0 ^ v1 ^ v2 ^ v3;
}

static std::mutex g_mx; // everything the game's thread also touches
static std::deque<NetRec> g_recs;
static u32 g_queued; // guest: bytes in g_recs, without the world frames
static std::deque<Bytes> g_inputs;
static Frame g_next;
static bool g_haveNext;
static u32 g_nextNeed;

struct Piece {
    Bytes d;
    u32 sent = 0;
    bool twice = false;
};

static std::deque<Piece> g_rel;
static u32 g_relFirst = 1, g_relMsgs; // the pieces not confirmed yet; g_relFirst numbers the first of them

struct Input {
    u32 n;
    Bytes d;
};

static std::deque<Input> g_mine;
static u32 g_mineN;
static std::atomic<bool> g_linked, g_bye, g_byeDone, g_rejoin;
static bool g_isHost;
// each link has a number; the game's side sees it as up once it has taken it
static std::atomic<u32> g_linkNo, g_taken;
static char g_status[256], g_invite[64];
static std::atomic<bool> g_hasCode; // host: friends join by a code

bool NetUp() {
    return g_linked && g_taken == g_linkNo;
}

bool NetTake() {
    if (!g_linked || g_taken == g_linkNo) return false;
    g_taken = (u32)g_linkNo;
    return true;
}

void NetStatus(char* status, char* invite, int size) {
    std::lock_guard<std::mutex> l(g_mx);
    snprintf(status, size, "%s", g_status);
    snprintf(invite, size, "%s", g_invite);
}

bool NetOnline() {
    return g_hasCode;
}

// For the menu: one line, or two with a line end between them.
static void Status(const char* s) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!strcmp(s, g_status)) return;
        snprintf(g_status, sizeof g_status, "%s", s);
    }
    Log("status: %s", s);
}

// ---- the game's side
void NetSendReliable(char type, const Bytes& d) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!NetUp()) return;
    u32 n = d.size();
    Bytes b(5 + n);
    if (n) memcpy(&b[5], d.data(), n);
    // the start of a mission is much smaller packed
    if (n > 200) {
        u32 to = 0;
        Bytes z(9 + n);
        if (Pack(d.data(), n, &z[9], n, &to) && to + 4 < n) {
            memcpy(&z[5], &n, 4);
            n = to + 4;
            z.resize(5 + n);
            b.swap(z);
            type |= PACKED;
        }
    }
    b[0] = type;
    memcpy(&b[1], &n, 4);
    g_relMsgs++;
    for (size_t at = 0; at < b.size(); at += PIECE) {
        Piece p;
        p.d.assign(b.begin() + at, b.begin() + (at + PIECE < b.size() ? at + PIECE : b.size()));
        g_rel.push_back(p);
    }
}

void NetSendFrame(Frame& f) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!NetUp()) return;
    std::swap(g_next, f);
    g_haveNext = true;
    g_nextNeed = g_relMsgs;
}

void NetSendInput(const u8* c) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!NetUp()) return;
    g_mine.push_back({++g_mineN, Bytes(c, c + INPUTSZ)});
    if (g_mine.size() > 28) g_mine.pop_front(); // as many as fit in a packet
}

bool NetNextInput(u8* c) {
    std::lock_guard<std::mutex> l(g_mx);
    if (g_inputs.empty()) return false;
    memcpy(c, g_inputs.front().data(), INPUTSZ);
    g_inputs.pop_front();
    return true;
}

char NetHead() {
    std::lock_guard<std::mutex> l(g_mx);
    return g_recs.empty() || !NetUp() ? 0 : g_recs.front().type;
}

bool NetNextRec(NetRec& r, u32& skipped) {
    std::lock_guard<std::mutex> l(g_mx);
    int s = 0;
    for (auto& x : g_recs) s += x.type == 'S';
    while (!g_recs.empty()) {
        NetRec x = std::move(g_recs.front());
        g_recs.pop_front();
        if (x.type != 'S')
            g_queued -= x.d.size() + sizeof(NetRec);
        else if (s-- > 3) {
            skipped++;
            continue;
        }
        r = std::move(x);
        return true;
    }
    return false;
}

static std::string g_bug; // the other player's report, or ""

void NetSendBug(const std::string& id) {
    NetSendReliable('B', Bytes(id.begin(), id.end()));
}

bool NetTakeBug(std::string& id) {
    std::lock_guard<std::mutex> l(g_mx);
    id.swap(g_bug);
    g_bug.clear();
    return !id.empty();
}

u32 NetLinkNo() {
    return NetUp() ? (u32)g_linkNo : 0;
}

static std::atomic<bool> g_running;

void NetBye() {
    if (!g_running) return;
    g_bye = true;
    for (int i = 0; i < 200 && !g_byeDone; i++) CoopSleepMs(2);
}

// ---- the network thread's own state
static u32 g_conn, g_myId, g_relIn, g_ackIn, g_minRtt = 0xffff, g_rtt;
static uint64_t g_tag;
static std::string g_key;        // the invite code's, "" without one
static uint64_t g_seal[2][2];    // of this link: what the guest sends, what the host sends
static bool g_broken;            // the other side sent what our mod never sends
static std::map<u32, Frame> g_frames;
static std::map<u32, u32> g_sentAt;
static u32 g_frameN, g_confirmed; // host: the frames sent; guest: the frames held, g_confirmed the newest
static std::deque<Bytes> g_out;   // parts waiting for their turn
static std::deque<Bytes> g_again;
static u32 g_againAt, g_lossAt; // host: the parts once more a moment later, while the line loses some
static u32 g_shown, g_msgsIn;
static Bytes g_stream;
static std::map<u32, Bytes> g_early;

struct Half {
    std::vector<Bytes> p;
    int have = 0;
};

static std::map<u32, Half> g_half;
static u32 g_turn, g_lastFrame;
// guest: the frame that could not be read; host: until a newer one than this is confirmed, frames go whole
static u32 g_whole;
static u32 g_wireBytes, g_packBytes, g_packMax, g_packN, g_lostParts;

static void Send(int kind, u32 num, int part, int parts, const void* d, int n) {
    u8 b[COOP_MAX_PACKET + SEAL];
    Head h = {MAGIC, g_conn, (u8)kind, (u8)part, (u8)parts, 0, num, g_isHost ? g_ackIn : g_confirmed, g_relIn};
    if (n > COOP_MAX_PACKET - SEAL - (int)sizeof h) return;
    memcpy(b, &h, sizeof h);
    if (n) memcpy(b + sizeof h, d, n);
    n += sizeof h;
    uint64_t s = Sip(g_seal[g_isHost], b, n);
    memcpy(b + n, &s, SEAL);
    g_wireBytes += PackedLength(b, n + SEAL) + COOP_IP_UDP_HEADERS;
    Out(b, n + SEAL);
}

static Hello MyHello(int kind) {
    Hello h = {};
    h.h.magic = MAGIC;
    h.h.kind = kind;
    h.proto = PROTO;
    h.id = g_myId;
    h.tagLo = (u32)g_tag;
    h.tagHi = (u32)(g_tag >> 32);
    snprintf(h.version, sizeof h.version, "%s", MOD_VERSION);
    return h;
}

static void SendHello(int kind) {
    Hello h = MyHello(kind);
    Out(&h, sizeof h);
}

// To every PC on the networks this one is in, a VPN's too. Only a host without an invite code answers.
static void CallAround() {
    Hello h = MyHello(HELLO);
    u32 mine[16], to[18] = {htonl(INADDR_LOOPBACK), htonl(INADDR_BROADCAST)};
    int n = CoopLocalIPv4(mine, 16);
    for (int i = 0; i < n; i++) to[2 + i] = mine[i] | htonl(0xff);
    AllowBroadcast();
    for (int i = 0; i < n + 2; i++) {
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_port = htons(COOP_PORT);
        a.sin_addr.s_addr = to[i];
        SendTo(&h, sizeof h, a);
    }
}

static u32 ConnOf(u32 host, u32 guest) {
    u32 c = host * 2654435761u ^ guest;
    return c ? c : 1;
}

// The seals' keys come from the invite code and from both sides' numbers, which are new for each link. Without a code
// they only keep out what comes from an older link.
static void MakeSeals(u32 host, u32 guest) {
    char text[128];
    for (int side = 0; side < 2; side++) {
        snprintf(text, sizeof text, "coop link 1 %s %08x %08x %d", g_key.c_str(), host, guest, side);
        std::string hash = CoopSha256Hex(text, strlen(text));
        for (int i = 0; i < 2; i++) g_seal[side][i] = strtoull(hash.substr(i * 16, 16).c_str(), 0, 16);
    }
}

static bool Sealed(const u8* b, int n) {
    uint64_t s = Sip(g_seal[!g_isHost], b, n - SEAL);
    return !memcmp(b + n - SEAL, &s, SEAL);
}

// Nothing of an earlier link may be left.
static void LinkUp(const sockaddr_in& from, u32 conn, u32 now) {
    AdoptPeer(from);
    g_conn = conn;
    g_queued = 0;
    g_broken = false;
    lastRecv = now;
    g_relIn = g_ackIn = g_rtt = g_frameN = g_confirmed = g_shown = g_msgsIn = g_turn = g_lastFrame = g_whole = 0;
    g_minRtt = 0xffff;
    g_frames.clear();
    g_sentAt.clear();
    g_out.clear();
    g_again.clear();
    g_lossAt = 0;
    g_stream.clear();
    g_early.clear();
    g_half.clear();
    std::lock_guard<std::mutex> l(g_mx);
    g_recs.clear();
    g_bug.clear();
    g_inputs.clear();
    g_rel.clear();
    g_mine.clear();
    g_haveNext = false;
    g_relFirst = 1;
    g_relMsgs = g_mineN = 0;
    g_linkNo++;
    g_linked = true;
    Log("link up");
}

// Guest: a whole frame.
static void FrameArrived(u32 num, const Bytes& blob) {
    u32 base, need;
    if (blob.size() < 8) return;
    memcpy(&base, blob.data(), 4);
    memcpy(&need, blob.data() + 4, 4);
    auto b = g_frames.find(base);
    if (base && b == g_frames.end()) {
        Log("frame %u needs frame %u, which is gone", num, base);
        g_whole = num;
        return;
    }
    Frame f;
    if (!FrameUnpack(Bytes(blob.begin() + 8, blob.end()), base ? &b->second : 0, num - base, f)) {
        Log("frame %u does not unpack", num);
        g_whole = num;
        return;
    }
    f.n = need;
    g_frames[num] = std::move(f);
    g_confirmed = num;
    while (g_frames.size() > KEEPFRAMES) g_frames.erase(g_frames.begin());
}

// Guest: frames go to the game once the reliable messages sent before them are in.
static void Deliver(u32 msgsIn) {
    for (auto i = g_frames.upper_bound(g_shown); i != g_frames.end() && i->second.n <= msgsIn; ++i) {
        NetRec r = {'S', Bytes(), GetTickCount()};
        FrameToDemo(i->second, i->first, r.d);
        g_shown = i->first;
        std::lock_guard<std::mutex> l(g_mx);
        g_recs.push_back(std::move(r));
        // the game takes the newest three only (NetNextRec): while it loads, the others need not wait
        int s = 0;
        for (auto& x : g_recs) s += x.type == 'S';
        if (s > 8)
            g_recs.erase(std::find_if(g_recs.begin(), g_recs.end(), [](const NetRec& x) { return x.type == 'S'; }));
    }
}

// What the other side has got need not be sent again.
static void Confirmed(const Head& h, u32 now) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        while (!g_rel.empty() && (int)(h.relAck - g_relFirst) >= 0 && g_rel.front().sent) {
            g_rel.pop_front();
            g_relFirst++;
        }
        if (!g_isHost)
            while (!g_mine.empty() && (int)(h.ack - g_mine.front().n) >= 0) g_mine.pop_front();
    }
    if (g_isHost && (int)(h.ack - g_confirmed) > 0 && g_frames.count(h.ack)) {
        if (h.ack - g_confirmed > 1 && g_confirmed) g_lossAt = now;
        g_confirmed = h.ack;
        u32 r = now - g_sentAt[h.ack];
        g_rtt = g_rtt ? (g_rtt * 7 + r) / 8 : r;
        if (r < g_minRtt) g_minRtt = r;
        g_frames.erase(g_frames.begin(), g_frames.find(h.ack));
        g_sentAt.erase(g_sentAt.begin(), g_sentAt.find(h.ack));
    }
}

// The first whole message of the reliable stream, for the game.
static bool TakeMessage() {
    u32 l;
    if (g_stream.size() < 5) return false;
    memcpy(&l, &g_stream[1], 4);
    // a guest sends nothing but the number of a report
    if (l > (g_isHost ? 1024 : MESSAGE)) {
        g_broken = true;
        return false;
    }
    if (g_stream.size() - 5 < l) return false;
    Bytes d(g_stream.begin() + 5, g_stream.begin() + 5 + l);
    u8 type = g_stream[0];
    g_stream.erase(g_stream.begin(), g_stream.begin() + 5 + l);
    if (type & PACKED) {
        u32 raw = 0, to = 0;
        if (l >= 4) memcpy(&raw, &d[0], 4);
        Bytes o(raw && raw <= MESSAGE ? raw : 1);
        if (l < 4 || !Unpack(&d[4], l - 4, &o[0], o.size(), &to) || to != raw) {
            Log("a message does not unpack");
            o.clear();
        }
        d.swap(o);
        type &= ~PACKED;
    }
    g_msgsIn++;
    std::lock_guard<std::mutex> k(g_mx);
    if (type != 'B') {
        if (g_isHost) return true;
        g_queued += d.size() + sizeof(NetRec);
        if (g_queued > WAITING) g_broken = true;
        g_recs.push_back({(char)type, d});
        return !g_broken;
    }
    std::string id(d.begin(), d.end());
    if (id.size() == 16 && id.find_first_not_of("0123456789abcdef") == id.npos) g_bug = id;
    return true;
}

static void PieceArrived(u32 num, const u8* d, int n) {
    if (num - g_relIn - 1 >= 256) return;
    g_early[num] = Bytes(d, d + n);
    while (!g_early.empty() && g_early.begin()->first == g_relIn + 1) {
        Bytes& p = g_early.begin()->second;
        g_stream.insert(g_stream.end(), p.begin(), p.end());
        g_early.erase(g_early.begin());
        g_relIn++;
    }
    while (TakeMessage()) {}
}

// Guest: a part of a world frame.
static void PartArrived(const Head& h, const u8* d, int n) {
    if (!h.parts || h.part >= h.parts || h.num <= g_confirmed) return;
    Half& f = g_half[h.num];
    if (f.p.empty()) f.p.resize(h.parts);
    if (f.p.size() == h.parts && f.p[h.part].empty() && n > 0) {
        f.p[h.part].assign(d, d + n);
        if (++f.have == h.parts) {
            Bytes all;
            for (auto& p : f.p) all.insert(all.end(), p.begin(), p.end());
            FrameArrived(h.num, all);
            g_half.erase(g_half.begin(), g_half.upper_bound(h.num));
        }
    }
    while (g_half.size() > 8) g_half.erase(g_half.begin());
}

// Host: inputs up to number num, oldest first, each but the first as its difference from the one before.
static void InputsArrived(u32 num, const u8* d, int n) {
    if (n < INPUTSZ || n % INPUTSZ) return;
    int c = n / INPUTSZ;
    Bytes v(INPUTSZ);
    for (int i = 0; i < c; i++) {
        for (int k = 0; k < INPUTSZ; k++) v[k] ^= d[i * INPUTSZ + k];
        u32 at = num - (c - 1 - i);
        if ((int)(at - g_ackIn) <= 0) continue;
        g_ackIn = at;
        std::lock_guard<std::mutex> l(g_mx);
        g_inputs.push_back(v);
        if (g_inputs.size() > 120) g_inputs.pop_front();
    }
}

static void Received(const u8* b, int n) {
    Head h;
    memcpy(&h, b, sizeof h);
    const u8* d = b + sizeof h;
    n -= sizeof h;
    u32 now = NowMs();
    lastRecv = now;
    Confirmed(h, now);
    if (h.kind == REL && n > 0)
        PieceArrived(h.num, d, n);
    else if (h.kind == KEEP && g_isHost && h.num > g_whole && h.num <= g_frameN)
        g_whole = h.num;
    else if (h.kind == PART && !g_isHost)
        PartArrived(h, d, n);
    else if (h.kind == INP && g_isHost)
        InputsArrived(h.num, d, n);
    if (!g_isHost) Deliver(g_msgsIn);
}

// The line has lost something in the last ten seconds.
static bool Lossy(u32 now) {
    return g_lossAt && now - g_lossAt < 10000;
}

// A frame in parts for the wire: number, count, then the bytes.
static bool QueueParts(const Bytes& all) {
    if (!g_out.empty()) {
        // the older frame can no longer arrive in time
        g_lostParts += g_out.size();
        g_out.clear();
    }
    int size = WireLimit() - (int)sizeof(Head) - SEAL;
    int parts = ((int)all.size() + size - 1) / size;
    if (parts > 255) {
        Log("frame of %u bytes is too big", (u32)all.size());
        return false;
    }
    for (int i = 0; i < parts; i++) {
        Bytes o = {(u8)i, (u8)parts};
        size_t e = (size_t)(i + 1) * size;
        o.insert(o.end(), all.begin() + i * size, e < all.size() ? all.begin() + e : all.end());
        g_out.push_back(o);
    }
    return true;
}

static void SendPart(std::deque<Bytes>& from) {
    Bytes& o = from.front();
    Send(PART, g_frameN, o[0], o[1], o.data() + 2, o.size() - 2);
    from.pop_front();
}

// The oldest frames go, but not the confirmed one that new frames are packed against.
static void ForgetFrames() {
    while (g_frames.size() > KEEPFRAMES) {
        auto i = g_frames.begin();
        if (i->first == g_confirmed && g_frames.size() < KEEPFRAMES * 2) ++i;
        g_sentAt.erase(i->first);
        g_frames.erase(i);
    }
}

static void SendFrameNow(u32 now) {
    Frame f;
    u32 need;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_haveNext) return;
        std::swap(f, g_next);
        g_haveNext = false;
        need = g_nextNeed;
    }
    g_turn++;
    // the line is filling up, or nothing comes back
    bool late = g_rtt > g_minRtt + 200,
         stuck = g_confirmed && !g_sentAt.empty() && now - g_sentAt.begin()->second > 1500;
    if ((late && g_turn % 2) || (stuck && now - g_lastFrame < 250)) return;
    g_lastFrame = now;
    auto b = g_frames.find(g_confirmed);
    u32 num = ++g_frameN,
        base = b != g_frames.end() && num - g_confirmed < KEEPFRAMES - 8 && g_confirmed >= g_whole ? g_confirmed : 0;
    Bytes p = FramePack(f, base ? &b->second : 0, num - base), all(8);
    memcpy(&all[0], &base, 4);
    memcpy(&all[4], &need, 4);
    all.insert(all.end(), p.begin(), p.end());
    if (!QueueParts(all)) return;
    g_again.clear();
    if (Lossy(now) && !late) {
        g_again = g_out;
        g_againAt = now + 6;
    }
    g_frames[num] = std::move(f);
    g_sentAt[num] = now;
    ForgetFrames();
    g_packN++;
    g_packBytes += all.size();
    if (all.size() > g_packMax) g_packMax = all.size();
}

// Reliable pieces that are new, or not confirmed in time.
static void SendPieces(u32 now) {
    std::lock_guard<std::mutex> l(g_mx);
    bool lossy = Lossy(now);
    u32 again = g_isHost && g_rtt ? g_rtt + g_rtt / 4 + 40 : 250; // frames wait for these
    int burst = 0;
    for (size_t i = 0; i < g_rel.size() && i < 32 && burst < 2; i++) {
        Piece& p = g_rel[i];
        if (p.sent && now - p.sent < (lossy && !p.twice ? 6 : again)) continue;
        p.twice = p.sent != 0;
        p.sent = now;
        Send(REL, g_relFirst + i, 0, 1, p.d.data(), p.d.size());
        burst++;
    }
}

// Guest: every input that is not confirmed, each as its difference from the one before. False: nothing to send.
static bool SendInputs(u32 now) {
    static u32 last, lastN;
    if (now - last < 5) return false;
    Bytes in;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (g_mine.empty() || (g_mine.back().n == lastN && now - last <= 50)) return false;
        lastN = g_mine.back().n;
        const Bytes* o = 0;
        for (auto& m : g_mine) {
            for (int k = 0; k < INPUTSZ; k++) in.push_back(m.d[k] ^ (o ? (*o)[k] : 0));
            o = &m.d;
        }
    }
    last = now;
    Send(INP, lastN, 0, 1, in.data(), in.size());
    return true;
}

static void SendWaiting(u32 now) {
    for (int i = 0; i < 2 && !g_out.empty(); i++) SendPart(g_out);
    if (g_out.empty() && !g_again.empty() && (int)(now - g_againAt) >= 0) SendPart(g_again);
    SendPieces(now);
    static u32 lastKeep, asked;
    // a frame could not be read: a whole one, please
    if (!g_isHost && g_whole > g_confirmed && now - asked >= 20) {
        asked = now;
        Send(KEEP, g_whole, 0, 1, 0, 0);
    }
    if (!g_isHost && SendInputs(now))
        lastKeep = now;
    else if (now - lastKeep >= 50) {
        lastKeep = now;
        Send(KEEP, 0, 0, 1, 0, 0);
    }
}

// Why the link ended stays on the guest's page while it tries again by itself.
static bool g_kept;

static void Trying(const char* s) {
    static std::string last;
    if (!g_kept) return Status(s);
    if (last != s) Log("still trying: %s", s);
    last = s;
}

static bool g_fromMenu;
static char g_to[128]; // what the player typed in the menu
static bool g_search;  // for a host on this network
static char g_newTo[128]; // the next g_to, once g_rejoin is set

static void Setting(const char* env, const char* key, char* out, int size) {
    const char* e = getenv(env);
    if (e)
        snprintf(out, size, "%s", e);
    else
        CoopIniString("coop", key, "", out, size);
}

// To an address, or by the host's invite code.
static bool GuestSocket(u32 now) {
    g_tag = 0; // an earlier code's
    g_key.clear();
    char to[128];
    if (g_to[0])
        snprintf(to, sizeof to, "%s", g_to);
    else
        Setting("COOP_JOIN", "join", to, sizeof to);
    for (int n = strlen(to); n && (u8)to[n - 1] <= 32;) to[--n] = 0;
    CoopNetInit();
    g_search = !to[0] && g_fromMenu;
    if (!to[0]) snprintf(to, sizeof to, "127.0.0.1");
    static CoopInvite last;
    static std::string lastOf;
    CoopInvite code;
    char plain[16];
    bool got = CoopInviteDecode(to, &code);
    if (!got && CoopShortRead(to, plain, sizeof plain)) {
        NatLookupStart(plain);
        int r;
        while ((r = NatLookupPoll(&code)) == 2 && !g_bye && !g_rejoin) CoopSleepMs(20);
        if (r == 2) return false;
        got = r == 1;
        if (got) {
            last = code;
            lastOf = plain;
        } else if (lastOf == plain) {
            // the code server forgot it: the host may still be where it was
            code = last;
            got = true;
        }
        if (!got) {
            Trying(r ? "No answer from the code server. Trying again."
                     : "No game has that code. Check it, or ask for a new one.");
            return false;
        }
    }
    if (got) {
        char key[64], addr[COOP_HOST_NAME];
        CoopInviteKey(code.secret, key, sizeof key);
        g_tag = CoopInviteTag(key);
        g_key = key;
        CoopFormatIPv4(code.ip, addr, sizeof addr);
        snprintf(addr + strlen(addr), sizeof addr - strlen(addr), ":%u", code.port);
        if (ResolvePeer(addr) != 1 || !Join(now)) {
            Trying("The connection could not be opened. Trying again.");
            return false;
        }
        NatJoinStart(code, now);
        return true;
    }
    int r = ResolvePeer(to);
    while (r == 2) {
        CoopSleepMs(20);
        r = ResolvePoll();
    }
    if (r == 1 && Join(now)) return true;
    Trying("That address was not found. Check it.");
    return false;
}

static void NewId() {
    u32 was = g_myId;
    while (!g_myId || g_myId == was) CoopRandom(&g_myId, 4);
}

// Of the other game. It comes from the network and goes into a line of the menu.
static std::string Version(const Hello& e) {
    std::string v(e.version, strnlen(e.version, sizeof e.version));
    for (char c : v)
        if (!isalnum((u8)c) && c != '.' && c != '-') return "";
    return v;
}

static const char* HowToUpdate(bool newer) {
    return newer ? "Restart the game and press Install." : "They must restart the game and press Install.";
}

// Two versions of the mod that understand each other may still play differently: the players should know.
static void Connected(const Hello& e) {
    std::string theirs = Version(e);
    if (theirs.empty() || theirs == MOD_VERSION) return Status("Connected.");
    bool newer = CoopVersionCompare(theirs.c_str(), MOD_VERSION) > 0;
    char text[200];
    snprintf(text, sizeof text, "Connected. Your friend has %s version (%s, you have %s).\n%s",
             newer ? "a newer" : "an older", theirs.c_str(), MOD_VERSION, HowToUpdate(newer));
    Status(text);
}

// A greeting from the other side. A host answers another version too, so that both players can read why it does not
// work.
static void Greeted(const Hello& e, const sockaddr_in& from, u32 now, bool& other) {
    if (e.tagLo != (u32)g_tag || e.tagHi != (u32)(g_tag >> 32) || e.h.kind != (g_isHost ? HELLO : WELCOME)) return;
    u32 conn = g_isHost ? ConnOf(g_myId, e.id) : ConnOf(e.id, g_myId);
    bool same = e.proto == PROTO;
    if (g_isHost && g_linked && conn != g_conn) return;
    if (same && !g_linked) {
        g_isHost ? MakeSeals(g_myId, e.id) : MakeSeals(e.id, g_myId);
        LinkUp(from, conn, now);
        Connected(e);
    }
    if (g_isHost) {
        if (!same) AdoptPeer(from);
        SendHello(WELCOME);
    }
    if (!same && !g_linked) {
        other = true;
        bool newer = e.proto > PROTO;
        std::string theirs = Version(e);
        char text[200];
        snprintf(text, sizeof text, "Your friend has %s version (%s%syou have %s).\n%s", newer ? "a newer" : "an older",
                 theirs.c_str(), theirs.empty() ? "" : ", ", MOD_VERSION, HowToUpdate(newer));
        Status(text);
    }
}

static void ShowInvite(const char* text) {
    if (FILE* f = fopen("coop-invite.txt", "w")) {
        fprintf(f, "%s\n", text);
        fclose(f);
    }
    std::lock_guard<std::mutex> l(g_mx);
    snprintf(g_invite, sizeof g_invite, "%s", text);
}

static void ShowTraffic(u32 now) {
    static u32 at = now;
    if (now - at < 5000) return;
    Log("link: %u kbit/s out, round trip %u ms, %u frames of %u bytes, max %u, %u parts dropped, frame %u confirmed %u",
        g_wireBytes * 8 / (now - at), g_rtt, g_packN, g_packN ? g_packBytes / g_packN : 0, g_packMax, g_lostParts,
        g_frameN, g_confirmed);
    at = now;
    g_wireBytes = g_packN = g_packBytes = g_packMax = g_lostParts = 0;
}

// The network thread. Meanings: online, the host has an invite code; coded, it is shown; other, another version called.
static void Run() {
    timeBeginPeriod(1);
    u32 now = NowMs();
    NewId();
    char on[8];
    Setting("COOP_ONLINE", "online", on, sizeof on);
    bool online = g_isHost && (on[0] ? atoi(on) != 0 : g_fromMenu), open = false, coded = false, other = false;
    static u8 b[4096];
    sockaddr_in from;
    u32 lastHello = 0, tryAt = now, since = now; // since: the guest has been trying
    const char* wait = g_isHost ? online ? "Getting an invite code..." : "Waiting for your friend." : "Connecting...";
    static char router[160];
    g_hasCode = online;
    Status(wait);
    g_running = true;
    // the host keeps its port, and with it the invite code
    auto drop = [&](const char* why) {
        Status(why);
        g_kept = !g_isHost;
        since = NowMs();
        g_linked = false;
        NewId();
        if (!g_isHost) {
            NatStop();
            CloseSocket();
            open = false;
            tryAt = NowMs() + 1000;
        }
    };
    for (;; CoopSleepMs(1)) {
        now = NowMs();
        int n;
        char text[256];
        if (g_bye) {
            if (g_linked)
                for (int i = 0; i < 5; i++) {
                    Send(BYE, 0, 0, 1, 0, 0);
                    CoopSleepMs(20);
                }
            if (online) CoopUpnpStopSync();
            g_linked = false;
            g_byeDone = true;
            return;
        }
        // the player entered another code
        if (g_rejoin.exchange(false)) {
            if (g_linked)
                for (int i = 0; i < 5; i++) Send(BYE, 0, 0, 1, 0, 0);
            {
                std::lock_guard<std::mutex> l(g_mx);
                memcpy(g_to, g_newTo, sizeof g_to);
            }
            g_fromMenu = true;
            other = false;
            drop(wait);
            g_kept = false;
            tryAt = now;
        }
        // nobody answers: look the code up again
        if (!g_linked && !g_isHost && open && (int)(now - tryAt) > 30000) {
            NatStop();
            CloseSocket();
            open = false;
        }
        if (!open) {
            if ((int)(now - tryAt) < 0) continue;
            open = g_isHost ? OpenSocket(true) : GuestSocket(now);
            now = tryAt = NowMs();
            lastHello = 0;
            if (!open) {
                tryAt = now + 5000;
                if (g_isHost) Status("The game's network port is in use. Close the other game.");
                continue;
            }
            if (g_isHost || now - since < 20000)
                Trying(g_search ? "Looking for your friend's game on this network..." : wait);
            if (online) {
                // up to 0.1.2 it held the code's key; now each start of the game makes a new one
                remove("coop-host.key");
                CoopUpnpStart(COOP_PORT);
                NatHostStart(now);
            }
        }
        if (online && !g_linked) {
            g_key = NatInviteKey();
            g_tag = g_key.empty() ? 1 : CoopInviteTag(g_key.c_str()); // 1: nobody yet, 0 would be a guest without a code
        }
        while ((n = NextPacket(b, sizeof b, from)) >= 0) {
            Head h;
            if (n < (int)sizeof h) continue;
            memcpy(&h, b, sizeof h);
            if (h.magic != MAGIC) continue;
            if (h.kind == HELLO || h.kind == WELCOME) {
                Hello e = {};
                if (n < (int)offsetof(Hello, version)) continue;
                memcpy(&e, b, std::min(n, (int)sizeof e));
                Greeted(e, from, now, other);
                continue;
            }
            if (!g_linked || h.conn != g_conn || n < (int)sizeof h + SEAL || !Sealed(b, n)) continue;
            if (PeerMatch(from) != 1) AdoptPeer(from);
            if (h.kind == BYE) {
                drop(g_isHost        ? "Your friend left. They can join again."
                     : g_key.empty() ? "The host left. You join again by yourself when they are back."
                                     : "The host left. You join again by yourself when they are back.\n"
                                       "If they restarted the game, ask for the new code.");
                break;
            }
            Received(b, n - SEAL);
            if (g_broken) {
                Log("the other side sent something that cannot be right");
                drop("The connection was lost. Trying again.");
                break;
            }
        }
        if (!open) continue;
        NatFrame(now, online, !g_isHost && !g_linked);
        if (NatTakeNotice(text, sizeof text)) {
            Log("%s", text);
            if (g_isHost) { // the one thing it tells: the router gives every friend another port
                snprintf(router, sizeof router,
                         "Your router may block friends who join by code.\nIf they cannot join, forward UDP port %d.",
                         COOP_PORT);
                if (!g_linked && !other) Status(router);
            }
        }
        if (online && !coded && NatInviteText(text, sizeof text)) {
            coded = true;
            ShowInvite(text);
            if (!g_linked && !other) Status(*router ? router : "Waiting for your friend.");
            Log("the invite code is in coop-invite.txt");
        }
        if (g_linked) g_kept = other = false;
        if (!g_linked) {
            if (!g_isHost && !other && now - since > 20000)
                Trying(g_search ? "No game found on this network yet. The host's game must run,\n"
                                  "play over the same network, and be let through the firewall."
                                : "Still connecting. Check that the host's game is running, that\n"
                                  "the code is right, and that no firewall blocks the game.");
            if (!g_isHost && now - lastHello >= (g_search ? 500u : 250u)) {
                lastHello = now;
                g_search ? CallAround() : SendHello(HELLO);
            }
            continue;
        }
        if (PeerSilent(now)) {
            Log("nothing received for %d ms", COOP_TIMEOUT_MS);
            drop(g_isHost        ? "The connection was lost. Your friend can join again."
                 : g_key.empty() ? "The connection was lost. Trying to join again."
                                 : "The connection was lost. Trying to join again.\n"
                                   "If the host restarted the game, ask for the new code.");
            continue;
        }
        if (g_isHost) SendFrameNow(now);
        SendWaiting(now);
        ShowTraffic(now);
        NetStats(g_isHost ? "host" : "guest", (float)g_rtt, [](uint32) { return "all"; }, "");
    }
}

void NetJoin(const char* join) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        snprintf(g_newTo, sizeof g_newTo, "%s", join);
    }
    g_rejoin = true;
}

void NetStart(bool host, const char* join, bool menu) {
    g_isHost = host;
    g_fromMenu = menu;
    snprintf(g_to, sizeof g_to, "%s", join);
    if (!freopen("coop-net.log", "w", stdout)) {}
    setvbuf(stdout, 0, _IONBF, 0);
    std::thread(Run).detach();
}
