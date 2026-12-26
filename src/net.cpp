// The link on the GTA mods' transport (core/shared/coop_transport.h): UDP, one peer, everything on one thread of our
// own. World frames may be lost: each is packed against the newest one the guest has confirmed. Everything else arrives
// once and in order.
#include "../core/shared/coop_transport.h"
#include "../core/shared/coop_natlink.h"
#include "../core/shared/coopupnp.h"
#include "net.h"
#include <stdio.h>
#include "../third_party/zlib/zlib.h"
#include <string.h>
#include <string>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
extern "C" __declspec(dllimport) unsigned __stdcall timeBeginPeriod(unsigned);
void Log(const char* f, ...);

static const u32 MAGIC = 0x32444f43,
                 PROTO = 3; // "COD2"; PROTO: raised whenever the two sides would no longer understand each other

enum { HELLO = 1, WELCOME, PART, REL, INP, KEEP, BYE };

#pragma pack(push, 1)

struct Head {
    u32 magic, conn;
    u8 kind, part, parts, zero;
    u32 num, ack, relAck;
}; // ack: host's newest confirmed frame or input; relAck: reliable pieces received in a row

struct Hello {
    Head h;
    u32 proto, id, tagLo, tagHi;
};

#pragma pack(pop)
static const int PIECE = 1100, KEEPFRAMES = 64;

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

static std::mutex g_mx; // everything the game's thread also touches
static std::deque<NetRec> g_recs;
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
static std::atomic<bool> g_linked, g_bye, g_byeDone;
static bool g_isHost;
static std::atomic<u32> g_linkNo, g_taken;
static char g_status[256], g_invite[64]; // each link has a number; the game's side sees it as up once it has taken it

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
    if (n > 200) {
        u32 to = 0;
        Bytes z(9 + n);
        if (Pack(d.data(), n, &z[9], n, &to) && to + 4 < n) {
            memcpy(&z[5], &n, 4);
            n = to + 4;
            z.resize(5 + n);
            b.swap(z);
            type |= 0x80;
        }
    } // the start of a mission is much smaller packed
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
    g_mine.push_back({++g_mineN, Bytes(c, c + 48)});
    if (g_mine.size() > 16) g_mine.pop_front();
}

bool NetNextInput(u8* c) {
    std::lock_guard<std::mutex> l(g_mx);
    if (g_inputs.empty()) return false;
    memcpy(c, g_inputs.front().data(), 48);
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
        if (x.type == 'S' && s-- > 3) {
            skipped++;
            continue;
        }
        r = std::move(x);
        return true;
    }
    return false;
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
static u32
    g_whole; // guest: the frame that could not be read; host: until a newer one than this is confirmed, frames go whole
static u32 g_wireBytes, g_packBytes, g_packMax, g_packN, g_lostParts;

static void Send(int kind, u32 num, int part, int parts, const void* d, int n) {
    u8 b[COOP_MAX_PACKET];
    Head h = {MAGIC, g_conn, (u8)kind, (u8)part, (u8)parts, 0, num, g_isHost ? g_ackIn : g_confirmed, g_relIn};
    if (n > (int)sizeof b - (int)sizeof h) return;
    memcpy(b, &h, sizeof h);
    if (n) memcpy(b + sizeof h, d, n);
    g_wireBytes += PackedLength(b, sizeof h + n) + COOP_IP_UDP_HEADERS;
    Out(b, sizeof h + n);
}

static void SendHello(int kind) {
    Hello h = {};
    h.h.magic = MAGIC;
    h.h.kind = kind;
    h.proto = PROTO;
    h.id = g_myId;
    h.tagLo = (u32)g_tag;
    h.tagHi = (u32)(g_tag >> 32);
    Out(&h, sizeof h);
}

static u32 ConnOf(u32 host, u32 guest) {
    u32 c = host * 2654435761u ^ guest;
    return c ? c : 1;
}

static void LinkUp(const sockaddr_in& from, u32 conn, u32 now) { // nothing of an earlier link may be left
    AdoptPeer(from);
    g_conn = conn;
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

static void FrameArrived(u32 num, const Bytes& blob) { // guest: a whole frame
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

static void Deliver(u32 msgsIn) { // guest: frames go to the game once the reliable messages sent before them are in
    for (auto i = g_frames.upper_bound(g_shown); i != g_frames.end() && i->second.n <= msgsIn; ++i) {
        NetRec r = {'S', Bytes(), GetTickCount()};
        FrameToDemo(i->second, i->first, r.d);
        g_shown = i->first;
        std::lock_guard<std::mutex> l(g_mx);
        g_recs.push_back(std::move(r));
    }
}

static void Received(const u8* b, int n) {
    Head h;
    memcpy(&h, b, sizeof h);
    const u8* d = b + sizeof h;
    n -= sizeof h;
    u32 now = NowMs();
    lastRecv = now;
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
    if (h.kind == KEEP && g_isHost && h.num > g_whole && h.num <= g_frameN) g_whole = h.num;
    if (h.kind == REL && n > 0 && h.num - g_relIn - 1 < 256) {
        g_early[h.num] = Bytes(d, d + n);
        while (!g_early.empty() && g_early.begin()->first == g_relIn + 1) {
            Bytes& p = g_early.begin()->second;
            g_stream.insert(g_stream.end(), p.begin(), p.end());
            g_early.erase(g_early.begin());
            g_relIn++;
        }
        for (;;) {
            u32 l;
            if (g_stream.size() < 5) break;
            memcpy(&l, &g_stream[1], 4);
            if (g_stream.size() - 5 < l) break;
            Bytes d(g_stream.begin() + 5, g_stream.begin() + 5 + l);
            u8 type = g_stream[0];
            if (type & 0x80) {
                u32 raw = 0;
                if (l >= 4) memcpy(&raw, &d[0], 4);
                Bytes o(raw && raw < 1u << 26 ? raw : 1);
                u32 to = 0;
                if (l < 4 || !Unpack(&d[4], l - 4, &o[0], o.size(), &to) || to != raw) {
                    Log("a message does not unpack");
                    o.clear();
                }
                d.swap(o);
                type &= 0x7f;
            }
            {
                std::lock_guard<std::mutex> k(g_mx);
                g_recs.push_back({(char)type, d});
            }
            g_stream.erase(g_stream.begin(), g_stream.begin() + 5 + l);
            g_msgsIn++;
        }
    } else if (h.kind == PART && !g_isHost && h.parts && h.part < h.parts && h.num > g_confirmed) {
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
    } else if (h.kind == INP && g_isHost && n >= 48 &&
               n % 48 == 0) { // oldest first, each but the first as its difference from the one before
        int c = n / 48;
        Bytes v(48);
        for (int i = 0; i < c; i++) {
            for (int k = 0; k < 48; k++) v[k] ^= d[i * 48 + k];
            u32 num = h.num - (c - 1 - i);
            if ((int)(num - g_ackIn) > 0) {
                g_ackIn = num;
                std::lock_guard<std::mutex> l(g_mx);
                g_inputs.push_back(v);
                if (g_inputs.size() > 120) g_inputs.pop_front();
            }
        }
    }
    if (!g_isHost) Deliver(g_msgsIn);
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
    bool late = g_rtt > g_minRtt + 200,
         stuck = g_confirmed && !g_sentAt.empty() &&
                 now - g_sentAt.begin()->second > 1500; // the line is filling up, or nothing comes back
    if ((late && g_turn % 2) || (stuck && now - g_lastFrame < 250)) return;
    g_lastFrame = now;
    auto b = g_frames.find(g_confirmed);
    u32 num = ++g_frameN,
        base = b != g_frames.end() && num - g_confirmed < KEEPFRAMES - 8 && g_confirmed >= g_whole ? g_confirmed : 0;
    Bytes p = FramePack(f, base ? &b->second : 0, num - base), all(8);
    memcpy(&all[0], &base, 4);
    memcpy(&all[4], &need, 4);
    all.insert(all.end(), p.begin(), p.end());
    if (!g_out.empty()) {
        g_lostParts += g_out.size();
        g_out.clear();
    } // the older frame can no longer arrive in time
    int size = WireLimit() - (int)sizeof(Head);
    int parts = ((int)all.size() + size - 1) / size;
    if (parts > 255) {
        Log("frame of %u bytes is too big", (u32)all.size());
        return;
    }
    for (int i = 0; i < parts; i++) {
        Bytes o(3);
        o[0] = i;
        o[1] = parts;
        o[2] = 0;
        size_t e = (size_t)(i + 1) * size;
        o.insert(o.end(), all.begin() + i * size, e < all.size() ? all.begin() + e : all.end());
        g_out.push_back(o);
    }
    g_again.clear();
    if (g_lossAt && now - g_lossAt < 10000 && !late) {
        g_again = g_out;
        g_againAt = now + 6;
    }
    g_frames[num] = std::move(f);
    g_sentAt[num] = now;
    while (g_frames.size() > KEEPFRAMES) {
        u32 k = g_frames.begin()->first;
        if (k == g_confirmed && g_frames.size() < KEEPFRAMES * 2) {
            auto i = std::next(g_frames.begin());
            g_sentAt.erase(i->first);
            g_frames.erase(i);
        } else {
            g_sentAt.erase(k);
            g_frames.erase(k);
        }
    }
    g_packN++;
    g_packBytes += all.size();
    if (all.size() > g_packMax) g_packMax = all.size();
}

static void SendWaiting(u32 now) {
    for (int i = 0; i < 2 && !g_out.empty(); i++) {
        Bytes& o = g_out.front();
        Send(PART, g_frameN, o[0], o[1], o.data() + 3, o.size() - 3);
        g_out.pop_front();
    }
    if (g_out.empty() && !g_again.empty() && (int)(now - g_againAt) >= 0) {
        Bytes& o = g_again.front();
        Send(PART, g_frameN, o[0], o[1], o.data() + 3, o.size() - 3);
        g_again.pop_front();
    }
    {
        std::lock_guard<std::mutex> l(g_mx);
        bool lossy = g_lossAt && now - g_lossAt < 10000;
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
    static u32 lastKeep, lastInput, lastN;
    Bytes in;
    u32 num = 0;
    if (!g_isHost && now - lastInput >= 5) {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_mine.empty() && (g_mine.back().n != lastN || now - lastInput > 50)) {
            num = lastN = g_mine.back().n;
            const Bytes* o = 0;
            for (auto& m : g_mine) {
                for (int k = 0; k < 48; k++) in.push_back(m.d[k] ^ (o ? (*o)[k] : 0));
                o = &m.d;
            }
        }
    }
    static u32 asked;
    if (!g_isHost && g_whole > g_confirmed && now - asked >= 20) {
        asked = now;
        Send(KEEP, g_whole, 0, 1, 0, 0);
    }
    if (num) {
        lastInput = lastKeep = now;
        Send(INP, num, 0, 1, in.data(), in.size());
    } else if (now - lastKeep >= 50) {
        lastKeep = now;
        Send(KEEP, 0, 0, 1, 0, 0);
    }
}

static bool g_fromMenu;
static char g_to[128]; // what the player typed in the menu

static void Setting(const char* env, const char* key, char* out, int size) {
    const char* e = getenv(env);
    if (e)
        snprintf(out, size, "%s", e);
    else
        CoopIniString("coop", key, "", out, size);
}

static bool GuestSocket(u32 now) { // an address, or the host's invite code
    char to[128];
    if (g_to[0])
        snprintf(to, sizeof to, "%s", g_to);
    else
        Setting("COOP_JOIN", "join", to, sizeof to);
    for (int n = strlen(to); n && (u8)to[n - 1] <= 32;) to[--n] = 0;
    if (!to[0]) snprintf(to, sizeof to, "127.0.0.1");
    CoopNetInit();
    static CoopInvite last;
    static std::string lastOf;
    CoopInvite code;
    char plain[16];
    bool got = CoopInviteDecode(to, &code);
    if (!got && CoopShortRead(to, plain, sizeof plain)) {
        NatLookupStart(plain);
        int r;
        while ((r = NatLookupPoll(&code)) == 2 && !g_bye) CoopSleepMs(20);
        got = r == 1;
        if (got) {
            last = code;
            lastOf = plain;
        } else if (lastOf == plain) {
            code = last;
            got = true;
        } /* the code server forgot it: the host may still be where it was */
        if (!got) {
            Status(r ? "No answer from the code server. Trying again."
                     : "No game has that code. Check it, or ask for a new one.");
            return false;
        }
    }
    if (got) {
        char key[64], addr[COOP_HOST_NAME];
        CoopInviteKey(code.secret, key, sizeof key);
        g_tag = CoopInviteTag(key);
        CoopFormatIPv4(code.ip, addr, sizeof addr);
        snprintf(addr + strlen(addr), sizeof addr - strlen(addr), ":%u", code.port);
        if (ResolvePeer(addr) != 1 || !Join(now)) {
            Status("The connection could not be opened. Trying again.");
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
    Status("That address was not found. Check it.");
    return false;
}

static void KeepSecret() { // the host's invite key stays the same from one start to the next, so a friend's game finds
                           // a restarted host. Deleting the file makes a new one
    if (getenv("COOP_INVITESECRET")) return;
    char hex[16] = "";
    if (FILE* f = fopen("coop-host.key", "r")) {
        if (fscanf(f, "%12[0-9a-f]", hex) != 1) hex[0] = 0;
        fclose(f);
    }
    if (strlen(hex) != 12) {
        u8 r[6];
        if (!CoopRandom(r, 6)) return;
        for (int i = 0; i < 6; i++) sprintf(hex + i * 2, "%02x", r[i]);
        if (FILE* f = fopen("coop-host.key", "w")) {
            fputs(hex, f);
            fclose(f);
        }
    }
    _putenv((std::string("COOP_INVITESECRET=") + hex).c_str());
}

static void NewId() {
    u32 was = g_myId;
    while (!g_myId || g_myId == was) CoopRandom(&g_myId, 4);
}

static void Run() {
    timeBeginPeriod(1);
    u32 now = NowMs();
    NewId();
    char on[8];
    Setting("COOP_ONLINE", "online", on, sizeof on);
    bool online = g_isHost && (on[0] ? atoi(on) != 0 : g_fromMenu), open = false, coded = false, other = false;
    static u8 b[4096];
    sockaddr_in from;
    u32 lastHello = 0, statAt = now, tryAt = now;
    const char* wait =
        g_isHost ? online ? "Getting an invite code..." : "Waiting for the other player." : "Connecting...";
    Status(wait);
    g_running = true;
    auto drop = [&](const char* why) {
        Status(why);
        g_linked = false;
        NewId();
        if (!g_isHost) {
            NatStop();
            CloseSocket();
            open = false;
            tryAt = NowMs() + 1000;
        }
    }; // the host keeps its port, and with it the invite code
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
        if (!g_linked && !g_isHost && open && (int)(now - tryAt) > 30000) {
            NatStop();
            CloseSocket();
            open = false;
        } // nobody answers: look the code up again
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
            Status(wait);
            if (online) {
                KeepSecret();
                CoopUpnpStart(COOP_PORT);
                NatHostStart(now);
            }
        }
        if (online && !g_linked) g_tag = NatInviteKey()[0] ? CoopInviteTag(NatInviteKey()) : 0;
        while ((n = NextPacket(b, sizeof b, from)) >= 0) {
            Head h;
            if (n < (int)sizeof h) continue;
            memcpy(&h, b, sizeof h);
            if (h.magic != MAGIC) continue;
            if (h.kind == HELLO || h.kind == WELCOME) {
                Hello e;
                if (n < (int)sizeof e) continue;
                memcpy(&e, b, sizeof e);
                if (e.tagLo != (u32)g_tag || e.tagHi != (u32)(g_tag >> 32) || h.kind != (g_isHost ? HELLO : WELCOME))
                    continue;
                if (g_isHost) {
                    u32 c = ConnOf(g_myId, e.id);
                    if (g_linked && c != g_conn) continue;
                    if (e.proto == PROTO) {
                        if (!g_linked) {
                            LinkUp(from, c, now);
                            Status("Connected.");
                        }
                    } else
                        AdoptPeer(from);
                    SendHello(WELCOME);
                } // another version gets an answer too, so that both players can read why it does not work
                if (e.proto != PROTO) {
                    if (!g_linked) {
                        other = true;
                        Status(e.proto > PROTO ? "The other player has a newer version of the mod. Update yours."
                                               : "The other player has an older version of the mod. They must update.");
                    }
                } else if (!g_isHost && !g_linked) {
                    LinkUp(from, ConnOf(e.id, g_myId), now);
                    Status("Connected.");
                }
                continue;
            }
            if (!g_linked || h.conn != g_conn) continue;
            if (PeerMatch(from) != 1) AdoptPeer(from);
            if (h.kind == BYE) {
                drop(g_isHost ? "The other player left. They can join again." : "The host left. Trying to join again.");
                break;
            }
            Received(b, n);
        }
        if (!open) continue;
        NatFrame(now, online, !g_isHost && !g_linked);
        if (NatTakeNotice(text, sizeof text)) {
            if (g_linked || other)
                Log("%s", text);
            else
                Status(text);
        }
        if (online && !coded && NatInviteText(text, sizeof text)) {
            coded = true;
            if (FILE* f = fopen("coop-invite.txt", "w")) {
                fprintf(f, "%s\n", text);
                fclose(f);
            }
            {
                std::lock_guard<std::mutex> l(g_mx);
                snprintf(g_invite, sizeof g_invite, "%s", text);
            }
            if (!g_linked && !other) Status("Waiting for the other player.");
            Log("the invite code is in coop-invite.txt");
        }
        if (!g_linked) {
            if (!g_isHost && now - lastHello >= 250) {
                lastHello = now;
                SendHello(HELLO);
            }
            continue;
        }
        if (PeerSilent(now)) {
            Log("nothing received for %d ms", COOP_TIMEOUT_MS);
            drop(g_isHost ? "The connection was lost. The other player can join again."
                          : "The connection was lost. Trying to join again.");
            continue;
        }
        if (g_isHost) SendFrameNow(now);
        SendWaiting(now);
        if (now - statAt >= 5000) {
            Log("link: %u kbit/s out, round trip %u ms, %u frames of %u bytes, max %u, %u parts dropped, frame %u "
                "confirmed %u",
                g_wireBytes * 8 / (now - statAt), g_rtt, g_packN, g_packN ? g_packBytes / g_packN : 0, g_packMax,
                g_lostParts, g_frameN, g_confirmed);
            statAt = now;
            g_wireBytes = g_packN = g_packBytes = g_packMax = g_lostParts = 0;
        }
        NetStats(g_isHost ? "host" : "guest", (float)g_rtt, [](uint32) { return "all"; }, "");
    }
}

void NetStart(bool host, const char* join, bool menu) {
    g_isHost = host;
    g_fromMenu = menu;
    snprintf(g_to, sizeof g_to, "%s", join);
    if (!freopen("coop-net.log", "w", stdout)) {}
    setvbuf(stdout, 0, _IONBF, 0);
    std::thread(Run).detach();
}
