// World frames: the engine's demo format taken apart and put together again, and the packing of one frame against an
// older one.
#include "net.h"
#include <math.h>
#include <string.h>
#include "../third_party/zlib/zlib.h"

static const int XYZ[6] = {
    32, 36, 40, 68, 72, 76}; // the entity state's position and angles; everything else is compared as whole words
static const u32 MOVEWORDS = 7u << 8 | 7u << 17;
static const u8 F_RAWMOVE = 1, F_TAIL = 2, F_NEW = 4;

// ---- coordinates: 1/16 unit and 1/182 degree
static bool Steps(const u8* s, int k, int& q) {
    float v;
    memcpy(&v, s + XYZ[k], 4);
    if (!(fabsf(v) < (k < 3 ? 131072.f : 1440.f))) return false;
    q = (int)lrint(k < 3 ? v * 16.0 : v * 8192.0 / 45.0);
    return true;
}

static void SetSteps(u8* s, int k, int q) {
    float v = (float)(k < 3 ? q / 16.0 : q * 45.0 / 8192.0);
    memcpy(s + XYZ[k], &v, 4);
}

// ---- the demo format
struct Rd {
    const u8* p;
    size_t n, at = 0;
    bool bad = false;

    Rd(const Bytes& b) : p(b.data()), n(b.size()) {}

    const u8* Get(size_t k) {
        static const u8 none[256] = {};
        if (bad || k > n - at) {
            bad = true;
            return k <= 256 ? none : 0;
        }
        const u8* r = p + at;
        at += k;
        return r;
    }

    u8 B() { return *Get(1); }

    u16 W() {
        u16 v;
        memcpy(&v, Get(2), 2);
        return v;
    }

    u32 D() {
        u32 v;
        memcpy(&v, Get(4), 4);
        return v;
    }

    u32 V() {
        u32 v = 0;
        for (int s = 0; s < 35; s += 7) {
            u8 b = B();
            v |= (u32)(b & 127) << s;
            if (!(b & 128)) return v;
        }
        bad = true;
        return 0;
    }
};

static void Add(Bytes& o, const void* p, size_t n) {
    o.insert(o.end(), (const u8*)p, (const u8*)p + n);
}

static void AddV(Bytes& o, u32 v) {
    while (v > 127) {
        o.push_back(v | 128);
        v >>= 7;
    }
    o.push_back(v);
}

static u32 Zig(int v) {
    return (u32)v << 1 ^ (u32)(v >> 31);
}

static int Zag(u32 v) {
    return (int)(v >> 1) ^ -(int)(v & 1);
}

bool FrameFromDemo(const Bytes& msg, const Bytes& ents, u32 count, const Bytes& anims, Frame& out) {
    out.msg = msg;
    out.ents.resize(count);
    out.anims.clear();
    Rd r(ents);
    for (auto& e : out.ents) {
        int at = 0;
        while (at < 160) {
            u8 b = r.B();
            int z = b & 63, l = b >> 6;
            if (!l) l = r.B();
            if (r.bad || at + l + z > 160 || l + z == 0) return false;
            memcpy(e.state + at, r.Get(l), l);
            at += l;
            memset(e.state + at, 0, z);
            at += z;
        }
        int t = r.B();
        const u8* p = r.Get(t);
        if (r.bad) return false;
        e.tail.assign(p, p + t);
        for (int k = 0; k < 6; k++) {
            int q;
            if (Steps(e.state, k, q)) SetSteps(e.state, k, q);
        }
    }
    if (r.at != r.n) return false;
    Rd a(anims);
    for (;;) {
        u16 id = a.W();
        if (a.bad) return false;
        if (!id) return a.at == a.n;
        u32 l = a.D();
        const u8* p = a.Get(l);
        if (a.bad) return false;
        out.anims.push_back({id, Bytes(p, p + l)});
    }
}

void FrameToDemo(const Frame& f, int seq, Bytes& o) {
    o.clear();
    int head[2] = {seq, (int)f.msg.size()};
    Add(o, head, 8);
    Add(o, f.msg.data(), f.msg.size());
    for (auto& e : f.ents) {
        for (int at = 0;
             at <
             160;) { // literals, then up to 63 zeros; the first byte is always a literal, as in the engine's own writer
            int l = 1, z = 0;
            for (;;) {
                while (at + l < 160 && l < 255 && e.state[at + l]) l++;
                z = 0;
                while (at + l + z < 160 && z < 63 && !e.state[at + l + z]) z++;
                if (z > 2 || at + l + z >= 160 || l + z >= 255) break;
                l += z;
            }
            if (l < 4)
                o.push_back(z | l << 6);
            else {
                o.push_back(z);
                o.push_back(l);
            }
            Add(o, e.state + at, l);
            at += l + z;
        }
        o.push_back((u8)e.tail.size());
        Add(o, e.tail.data(), e.tail.size());
    }
    for (auto& a : f.anims) {
        u32 l = a.tree.size();
        Add(o, &a.id, 2);
        Add(o, &l, 4);
        Add(o, a.tree.data(), l);
    }
    o.push_back(0);
    o.push_back(0);
}

// ---- running animations: the tree holds the time (0 to 1) and, right after it, the time one frame earlier
static const float CLOCK = 65536;

static u32 Word(const Bytes& b, size_t at) {
    u32 v;
    memcpy(&v, &b[at], 4);
    return v;
}

static bool Time(u32 w) {
    return !w || (w >= 0x37800000 && w < 0x3f800000);
} // 0, or 1/65536 to 1

static int Tick(const Bytes& b, size_t at) {
    float v;
    memcpy(&v, &b[at], 4);
    return v > 0 && v < 1 ? (int)(v * CLOCK) : 0;
}

static void SetTick(Bytes& b, size_t at, int q) {
    float v = (float)(q & 65535) / CLOCK;
    memcpy(&b[at], &v, 4);
}

void FrameClocks(Frame& f, FrameTimes& t) {
    std::vector<const FrameAnim*> old(2048);
    for (auto& a : t.last)
        if (a.id < 2048) old[a.id] = &a;
    std::vector<FrameAnim> now = f.anims;
    for (size_t i = 0; i < now.size(); i++) {
        FrameAnim &a = now[i], &o = f.anims[i];
        const FrameAnim* p = a.id < 2048 ? old[a.id] : 0;
        if (!p || p->tree.size() != a.tree.size() || a.tree.size() < 8) continue;
        size_t k = 0;
        for (size_t at = 0; at + 8 <= a.tree.size(); at++) {
            while (k < p->clocks.size() && p->clocks[k] < at) k++;
            bool was = k < p->clocks.size() && p->clocks[k] == at;
            if (!was && a.tree[at + 3] == p->tree[at + 3] && a.tree[at + 2] == p->tree[at + 2] &&
                a.tree[at + 1] == p->tree[at + 1])
                continue;
            u32 w = Word(a.tree, at), before = Word(a.tree, at + 4);
            if (before != Word(p->tree, at) || !Time(w) || !Time(before)) continue;
            a.clocks.push_back(at);
            SetTick(o.tree, at, Tick(a.tree, at));
            SetTick(o.tree, at + 4, Tick(a.tree, at + 4));
            at += 7;
        }
        o.clocks = a.clocks;
    }
    t.last.swap(now);
}

static void Ahead(const FrameAnim& b, size_t at, int span, int& time, int& before) {
    int t = Tick(b.tree, at), s = (short)(t - Tick(b.tree, at + 4));
    time = (t + s * span) & 65535;
    before = (t + s * (span - 1)) & 65535;
}

// ---- movement: whatever moved goes on as it did
static int Guess(const FrameEnt& b, int k, int q, int span) {
    long long m = (long long)b.v[k] * span;
    return m ? q + (int)((m + (m > 0 ? b.span : -b.span) / 2) / b.span) : q;
}

static bool AllSteps(const u8* s, int* q) {
    for (int k = 0; k < 6; k++)
        if (!Steps(s, k, q[k])) return false;
    return true;
}

// ---- one frame against an older one. deflate also sees the end of the old animations (names) and the old message
static Bytes Dict(const Frame* b) {
    Bytes d;
    if (!b) return d;
    for (auto i = b->anims.rbegin(); i != b->anims.rend() && d.size() < 24000; ++i)
        Add(d, i->tree.data(), i->tree.size());
    Add(d, b->msg.data(), b->msg.size());
    if (d.size() > 32000) d.erase(d.begin(), d.end() - 32000);
    return d;
}

struct Index {
    std::vector<int> at;

    Index() : at(2048, -1) {}

    int operator[](u32 i) const { return i < 2048 ? at[i] : -1; }

    void Set(u32 i, int v) {
        if (i < 2048) at[i] = v;
    }
};

static u16 Num(const u8* s) {
    u16 v;
    memcpy(&v, s + 8, 2);
    return v;
}

Bytes FramePack(Frame& f, const Frame* base, int span) {
    static const FrameEnt fresh = {};
    static const Bytes none;
    Index ie, ia;
    if (base) {
        for (size_t i = 0; i < base->ents.size(); i++) ie.Set(Num(base->ents[i].state), i);
        for (size_t i = 0; i < base->anims.size(); i++) ia.Set(base->anims[i].id, i);
    }
    Bytes o, nums, flags, words, move[6], tails;
    AddV(o, f.msg.size());
    Add(o, f.msg.data(), f.msg.size());
    bool same = base && base->ents.size() == f.ents.size();
    if (same)
        for (size_t i = 0; i < f.ents.size(); i++)
            if (Num(f.ents[i].state) != Num(base->ents[i].state)) {
                same = false;
                break;
            }
    o.push_back(same);
    if (!same) {
        AddV(o, f.ents.size());
        int last = 0;
        for (auto& e : f.ents) {
            int n = Num(e.state);
            AddV(o, Zig(n - last));
            last = n;
        }
    }
    u32 gap = 0;
    for (auto& e : f.ents) {
        int bi = ie[Num(e.state)];
        const FrameEnt& be = bi < 0 ? fresh : base->ents[bi];
        const u8* old = be.state;
        const Bytes& ot = be.tail;
        unsigned long long mask = 0;
        for (int w = 0; w < 40; w++)
            if (memcmp(e.state + w * 4, old + w * 4, 4)) mask |= 1ull << w;
        if (bi < 0) mask &= ~4ull;                             // the number itself is known from the list ...
        if (bi < 0 && (e.state[10] || e.state[11])) mask |= 4; // ... unless the word holds more
        u8 fl = bi < 0 ? F_NEW : 0;
        if (e.tail != ot) fl |= F_TAIL;
        int qa[6], qb[6], dq[6];
        bool steps = AllSteps(e.state, qa) && AllSteps(old, qb);
        e.span = span;
        memset(e.v, 0, sizeof e.v);
        if (steps) {
            mask &= ~(unsigned long long)MOVEWORDS;
            for (int k = 0; k < 6; k++) {
                dq[k] = qa[k] - Guess(be, k, qb[k], span);
                if (dq[k]) mask |= 1ull << (XYZ[k] / 4);
                if (bi >= 0) e.v[k] = qa[k] - qb[k];
            }
        } else if (mask & MOVEWORDS)
            fl |= F_RAWMOVE;
        if (!mask && !fl) {
            gap++;
            continue;
        }
        AddV(nums, gap);
        gap = 0;
        flags.push_back(fl);
        bool raw = fl & F_RAWMOVE;
        u32 rest = 0; // a bit per changed word, then the words
        for (int b = 0; b < 40; b += 8)
            if (mask >> b & 255) rest |= 1u << (b / 8);
        flags.push_back(rest);
        for (int b = 0; b < 40; b += 8)
            if (rest >> (b / 8) & 1) flags.push_back(mask >> b & 255);
        for (int w = 0, k = 0; w < 40; w++) {
            bool mv = MOVEWORDS >> (w & 31) & 1 && w < 32;
            if (mask >> w & 1) {
                if (mv && !raw)
                    AddV(move[k], Zig(dq[k]));
                else
                    Add(words, e.state + w * 4, 4);
            }
            k += mv;
        }
        if (fl & F_TAIL) {
            tails.push_back(e.tail.size());
            Add(tails, e.tail.data(), e.tail.size());
        }
    }
    AddV(o, flags.empty() ? 0 : 1);
    if (!flags.empty()) {
        u32 cnt = 0;
        for (u8 b : nums) cnt += !(b & 128);
        AddV(o, cnt);
    }
    for (const Bytes* b : {&nums, &flags, &move[0], &move[1], &move[2], &move[3], &move[4], &move[5], &words, &tails}) {
        AddV(o, b->size());
        Add(o, b->data(), b->size());
    }
    Bytes ticks, trees;
    AddV(o, f.anims.size());
    u32 last = 0;
    for (auto& a : f.anims) {
        int bi = ia[a.id];
        const Bytes& old = bi < 0 ? none : base->anims[bi].tree;
        int how = bi < 0 || old.size() != a.tree.size() ? 2 : 1;
        Bytes x;
        if (how == 1) {
            x = old;
            auto& bc = base->anims[bi].clocks;
            bool ahead = bc == a.clocks;
            Bytes off;
            if (!ahead) {
                AddV(off, a.clocks.size());
                int l = 0;
                for (u16 c : a.clocks) {
                    AddV(off, c - l);
                    l = c;
                }
            }
            for (u16 c : a.clocks) {
                int t, b;
                Ahead(base->anims[bi], c, span, t, b);
                AddV(off, Zig((short)(Tick(a.tree, c) - t)));
                AddV(off, Zig((short)(Tick(a.tree, c + 4) - b)));
                memcpy(&x[c], &a.tree[c], 8);
            }
            how = (x == a.tree ? 0 : 1) + (ahead ? 0 : 3);
            Add(ticks, off.data(), off.size());
        } else {
            AddV(ticks, a.clocks.size());
            int l = 0;
            for (u16 c : a.clocks) {
                AddV(ticks, c - l);
                l = c;
            }
        }
        AddV(o, (a.id - last) * 5 + how);
        last = a.id;
        if (how == 2) {
            AddV(o, a.tree.size());
            Add(trees, a.tree.data(), a.tree.size());
        } else if (how % 3 == 1)
            for (size_t i = 0; i < x.size(); i++) trees.push_back(a.tree[i] ^ x[i]);
    }
    AddV(o, ticks.size());
    Add(o, ticks.data(), ticks.size());
    Add(o, trees.data(), trees.size());
    Bytes d = Dict(base);
    z_stream z = {};
    deflateInit2(&z, 6, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY);
    if (!d.empty()) deflateSetDictionary(&z, d.data(), d.size());
    u32 n = o.size();
    Bytes r(4 + deflateBound(&z, n) + 64);
    memcpy(r.data(), &n, 4);
    z.next_in = o.data();
    z.avail_in = n;
    z.next_out = r.data() + 4;
    z.avail_out = r.size() - 4;
    deflate(&z, Z_FINISH);
    r.resize(4 + z.total_out);
    deflateEnd(&z);
    return r;
}

bool FrameUnpack(const Bytes& in, const Frame* base, int span, Frame& f) {
    if (in.size() < 5) return false;
    u32 n;
    memcpy(&n, in.data(), 4);
    if (n > 4 << 20) return false;
    Bytes raw(n), d = Dict(base);
    z_stream z = {};
    inflateInit2(&z, -15);
    if (!d.empty()) inflateSetDictionary(&z, d.data(), d.size());
    z.next_in = (Bytef*)in.data() + 4;
    z.avail_in = in.size() - 4;
    z.next_out = raw.data();
    z.avail_out = n;
    int zr = inflate(&z, Z_FINISH);
    bool ok = zr == Z_STREAM_END && z.total_out == n;
    inflateEnd(&z);
    if (!ok) return false;
    Index ie, ia;
    if (base) {
        for (size_t i = 0; i < base->ents.size(); i++) ie.Set(Num(base->ents[i].state), i);
        for (size_t i = 0; i < base->anims.size(); i++) ia.Set(base->anims[i].id, i);
    }
    Rd r(raw);
    u32 l = r.V();
    const u8* p = r.Get(l);
    if (r.bad) return false;
    f.msg.assign(p, p + l);
    std::vector<u16> ids;
    if (r.B()) {
        if (!base) return false;
        for (auto& e : base->ents) ids.push_back(Num(e.state));
    } else {
        u32 c = r.V();
        if (c > 2048) return false;
        int last = 0;
        while (c--) {
            last = (int)((u32)last + (u32)Zag(r.V()));
            ids.push_back(last);
        }
    }
    f.ents.assign(ids.size(), FrameEnt());
    std::vector<char> isNew(ids.size());
    for (size_t i = 0; i < ids.size(); i++) {
        int bi = ie[ids[i]];
        if (bi < 0) {
            memset(f.ents[i].state, 0, 160);
            memcpy(f.ents[i].state + 8, &ids[i], 2);
            isNew[i] = 1;
            f.ents[i].span = span;
            continue;
        }
        FrameEnt& e = f.ents[i];
        const FrameEnt& b = base->ents[bi];
        e = b;
        e.span = span;
        memset(e.v, 0, sizeof e.v);
        int q[6];
        if (AllSteps(b.state, q))
            for (int k = 0; k < 6; k++) {
                int g = Guess(b, k, q[k], span);
                if (g != q[k]) {
                    SetSteps(e.state, k, g);
                    e.v[k] = g - q[k];
                }
            }
    }
    u32 cnt = r.V() ? r.V() : 0;
    Bytes s[10];
    for (auto& b : s) {
        u32 k = r.V();
        const u8* q = r.Get(k);
        if (r.bad) return false;
        b.assign(q, q + k);
    }
    Rd nums(s[0]), flags(s[1]), m0(s[2]), m1(s[3]), m2(s[4]), m3(s[5]), m4(s[6]), m5(s[7]), words(s[8]), tails(s[9]);
    Rd* mv[6] = {&m0, &m1, &m2, &m3, &m4, &m5};
    for (size_t i = 0; cnt--; i++) {
        i += nums.V();
        if (nums.bad || i >= f.ents.size()) return false;
        FrameEnt& e = f.ents[i];
        u8 fl = flags.B(), rest = flags.B();
        unsigned long long mask = 0;
        for (int b = 0; b < 5; b++)
            if (rest >> b & 1) mask |= (unsigned long long)flags.B() << (b * 8);
        if (!!(fl & F_NEW) != !!isNew[i]) return false;
        if (fl & F_RAWMOVE) {
            memset(e.v, 0, sizeof e.v);
            if (!isNew[i])
                for (int k = 0; k < 6; k++) memcpy(e.state + XYZ[k], base->ents[ie[ids[i]]].state + XYZ[k], 4);
        }
        for (int w = 0, k = 0; w < 40; w++) {
            bool m = w < 32 && MOVEWORDS >> w & 1;
            if (mask >> w & 1) {
                if (m && !(fl & F_RAWMOVE)) {
                    int q = 0, d = Zag(mv[k]->V());
                    if (!isNew[i]) {
                        const FrameEnt& b = base->ents[ie[ids[i]]];
                        if (!Steps(b.state, k, q)) return false;
                        q = Guess(b, k, q, span);
                    }
                    SetSteps(e.state, k, (int)((u32)q + (u32)d)); /* the guess alone may lie outside what Steps takes */
                    if (!isNew[i]) e.v[k] += d;
                } else
                    memcpy(e.state + w * 4, words.Get(4), 4);
            }
            k += m;
        }
        if (fl & F_TAIL) {
            int t = tails.B();
            const u8* q = tails.Get(t);
            if (tails.bad) return false;
            e.tail.assign(q, q + t);
        }
    }
    if (flags.bad || words.bad) return false;
    for (Rd* m : mv)
        if (m->bad) return false;
    u32 c = r.V(), id = 0;
    if (r.bad || c > 2048) return false;
    std::vector<u8> how(c);
    std::vector<u32> len(c);
    f.anims.assign(c, FrameAnim());
    for (u32 i = 0; i < c; i++) {
        u32 v = r.V();
        id += v / 5;
        how[i] = v % 5;
        f.anims[i].id = id;
        if (how[i] == 2)
            len[i] = r.V();
        else if (ia[id] < 0)
            return false;
    }
    u32 nt = r.V();
    const u8* tp = r.Get(nt);
    if (r.bad) return false;
    Bytes tb(tp, tp + nt);
    Rd ticks(tb);
    for (u32 i = 0; i < c; i++) {
        FrameAnim& a = f.anims[i];
        const FrameAnim* b = how[i] == 2 ? 0 : &base->anims[ia[a.id]];
        if (b) {
            a.tree = b->tree;
            len[i] = b->tree.size();
            if (how[i] < 2) a.clocks = b->clocks;
        }
        if (how[i] >= 2) {
            u32 k = ticks.V(), at = 0;
            if (ticks.bad || k > 8192) return false;
            while (k--) {
                at += ticks.V();
                if (ticks.bad || at + 8 > len[i]) return false;
                a.clocks.push_back(at);
            }
        }
        if (b)
            for (u16 k : a.clocks) {
                int t, o;
                Ahead(*b, k, span, t, o);
                t += Zag(ticks.V());
                o += Zag(ticks.V());
                SetTick(a.tree, k, t);
                SetTick(a.tree, k + 4, o);
            }
        if (how[i] == 2) {
            const u8* q = r.Get(len[i]);
            if (r.bad) return false;
            a.tree.assign(q, q + len[i]);
        } else if (how[i] % 3 == 1) {
            const u8* q = r.Get(len[i]);
            if (r.bad) return false;
            for (size_t k = 0; k < a.tree.size(); k++) a.tree[k] ^= q[k];
        }
    }
    return !r.bad && r.at == r.n;
}
