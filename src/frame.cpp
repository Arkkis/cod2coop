// World frames: the engine's demo format taken apart and put together again, and the packing of one frame against an
// older one.
#include "net.h"
#include <math.h>
#include <string.h>
#include "../third_party/zlib/zlib.h"

// the entity state's position and angles; everything else is compared as whole words
static const int XYZ[6] = {32, 36, 40, 68, 72, 76};
static const int WORDS = STATESZ / 4;
static const u32 MAXIDS = 2048; // entities and animations have smaller numbers: the game keeps them in tables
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
        while (at < STATESZ) {
            u8 b = r.B();
            int z = b & 63, l = b >> 6;
            if (!l) l = r.B();
            if (r.bad || at + l + z > STATESZ || l + z == 0) return false;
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
        // literals, then up to 63 zeros; the first byte is always a literal, as in the engine's own writer
        for (int at = 0; at < STATESZ;) {
            int l = 1, z = 0;
            for (;;) {
                while (at + l < STATESZ && l < 255 && e.state[at + l]) l++;
                z = 0;
                while (at + l + z < STATESZ && z < 63 && !e.state[at + l + z]) z++;
                if (z > 2 || at + l + z >= STATESZ || l + z >= 255) break;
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

// 0, or 1/65536 to 1.
static bool Time(u32 w) {
    return !w || (w >= 0x37800000 && w < 0x3f800000);
}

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
    std::vector<const FrameAnim*> old(MAXIDS);
    for (auto& a : t.last)
        if (a.id < MAXIDS) old[a.id] = &a;
    std::vector<FrameAnim> now = f.anims;
    for (size_t i = 0; i < now.size(); i++) {
        FrameAnim &a = now[i], &o = f.anims[i];
        const FrameAnim* p = a.id < MAXIDS ? old[a.id] : 0;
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

static u16 Num(const u8* s) {
    u16 v;
    memcpy(&v, s + 8, 2);
    return v;
}

// The older frame, and where in it each entity and animation is; -1: not there.
struct Base {
    const Frame* f;
    int span;
    std::vector<int> ents, anims;

    Base(const Frame* base, int span) : f(base), span(span), ents(MAXIDS, -1), anims(MAXIDS, -1) {
        if (!f) return;
        for (size_t i = 0; i < f->ents.size(); i++) Set(ents, Num(f->ents[i].state), i);
        for (size_t i = 0; i < f->anims.size(); i++) Set(anims, f->anims[i].id, i);
    }

    const FrameEnt* Ent(u32 n) const { return n < MAXIDS && ents[n] >= 0 ? &f->ents[ents[n]] : 0; }

    const FrameAnim* Anim(u32 n) const { return n < MAXIDS && anims[n] >= 0 ? &f->anims[anims[n]] : 0; }

private:
    static void Set(std::vector<int>& at, u32 n, int i) {
        if (n < MAXIDS) at[n] = i;
    }
};

static bool Moving(int word) {
    return word < 32 && MOVEWORDS >> word & 1;
}

static void AddBlock(Bytes& o, const Bytes& b) {
    AddV(o, b.size());
    Add(o, b.data(), b.size());
}

// A block of its own, as a copy. Bad: empty, and r.bad.
static Bytes TakeBlock(Rd& r) {
    u32 n = r.V();
    const u8* p = r.Get(n);
    return r.bad ? Bytes() : Bytes(p, p + n);
}

// The entities' numbers: the same ones as before, or a list.
static void PackIds(const Frame& f, const Frame* base, Bytes& o) {
    bool same = base && base->ents.size() == f.ents.size();
    for (size_t i = 0; same && i < f.ents.size(); i++) same = Num(f.ents[i].state) == Num(base->ents[i].state);
    o.push_back(same);
    if (same) return;
    AddV(o, f.ents.size());
    int last = 0;
    for (auto& e : f.ents) {
        int n = Num(e.state);
        AddV(o, Zig(n - last));
        last = n;
    }
}

static bool UnpackIds(Rd& r, const Frame* base, std::vector<u16>& ids) {
    if (r.B()) {
        if (!base) return false;
        for (auto& e : base->ents) ids.push_back(Num(e.state));
        return true;
    }
    u32 c = r.V();
    if (c > MAXIDS) return false;
    int last = 0;
    while (c--) {
        last = (int)((u32)last + (u32)Zag(r.V()));
        ids.push_back(last);
    }
    return true;
}

// The changed entities: how many unchanged ones lie before each, flags and a bit per changed word, the movements, the
// other words, the tails. Each kind in a block of its own, which packs better.
static void PackEnts(Frame& f, const Base& base, Bytes& o) {
    static const FrameEnt fresh = {};
    Bytes nums, flags, words, move[6], tails;
    u32 gap = 0, count = 0;
    for (auto& e : f.ents) {
        const FrameEnt* old = base.Ent(Num(e.state));
        const FrameEnt& b = old ? *old : fresh;
        unsigned long long mask = 0;
        for (int w = 0; w < WORDS; w++)
            if (memcmp(e.state + w * 4, b.state + w * 4, 4)) mask |= 1ull << w;
        if (!old) mask &= ~4ull;                             // the number itself is known from the list ...
        if (!old && (e.state[10] || e.state[11])) mask |= 4; // ... unless the word holds more
        u8 fl = old ? 0 : F_NEW;
        if (e.tail != b.tail) fl |= F_TAIL;
        int now[6], was[6], more[6];
        e.span = base.span;
        memset(e.v, 0, sizeof e.v);
        if (AllSteps(e.state, now) && AllSteps(b.state, was)) {
            mask &= ~(unsigned long long)MOVEWORDS;
            for (int k = 0; k < 6; k++) {
                more[k] = now[k] - Guess(b, k, was[k], base.span);
                if (more[k]) mask |= 1ull << (XYZ[k] / 4);
                if (old) e.v[k] = now[k] - was[k];
            }
        } else if (mask & MOVEWORDS)
            fl |= F_RAWMOVE;
        if (!mask && !fl) {
            gap++;
            continue;
        }
        count++;
        AddV(nums, gap);
        gap = 0;
        flags.push_back(fl);
        u8 rest = 0; // which bytes of the mask follow
        for (int i = 0; i < WORDS / 8; i++)
            if (mask >> (i * 8) & 255) rest |= 1u << i;
        flags.push_back(rest);
        for (int i = 0; i < WORDS / 8; i++)
            if (rest >> i & 1) flags.push_back(mask >> (i * 8) & 255);
        for (int w = 0, k = 0; w < WORDS; w++) {
            if (mask >> w & 1) {
                if (Moving(w) && !(fl & F_RAWMOVE))
                    AddV(move[k], Zig(more[k]));
                else
                    Add(words, e.state + w * 4, 4);
            }
            k += Moving(w);
        }
        if (fl & F_TAIL) {
            tails.push_back(e.tail.size());
            Add(tails, e.tail.data(), e.tail.size());
        }
    }
    AddV(o, count ? 1 : 0);
    if (count) AddV(o, count);
    AddBlock(o, nums);
    AddBlock(o, flags);
    for (auto& m : move) AddBlock(o, m);
    AddBlock(o, words);
    AddBlock(o, tails);
}

// An entity that nothing is said about: new and empty, or gone on as it did.
static void Expect(FrameEnt& e, u16 id, const FrameEnt* old, int span) {
    if (!old) {
        memset(e.state, 0, STATESZ);
        memcpy(e.state + 8, &id, 2);
        e.span = span;
        return;
    }
    e = *old;
    e.span = span;
    memset(e.v, 0, sizeof e.v);
    int q[6];
    if (!AllSteps(old->state, q)) return;
    for (int k = 0; k < 6; k++) {
        int g = Guess(*old, k, q[k], span);
        if (g != q[k]) {
            SetSteps(e.state, k, g);
            e.v[k] = g - q[k];
        }
    }
}

static bool UnpackEnts(Rd& r, const Base& base, Frame& f) {
    std::vector<u16> ids;
    if (!UnpackIds(r, base.f, ids)) return false;
    f.ents.assign(ids.size(), FrameEnt());
    for (size_t i = 0; i < ids.size(); i++) Expect(f.ents[i], ids[i], base.Ent(ids[i]), base.span);
    u32 count = r.V() ? r.V() : 0;
    Bytes block[10];
    for (auto& b : block) b = TakeBlock(r);
    if (r.bad) return false;
    Rd nums(block[0]), flags(block[1]), words(block[8]), tails(block[9]);
    std::vector<Rd> move(block + 2, block + 8);
    for (size_t i = 0; count--; i++) {
        i += nums.V();
        if (nums.bad || i >= f.ents.size()) return false;
        FrameEnt& e = f.ents[i];
        const FrameEnt* old = base.Ent(ids[i]);
        u8 fl = flags.B(), rest = flags.B();
        unsigned long long mask = 0;
        for (int b = 0; b < WORDS / 8; b++)
            if (rest >> b & 1) mask |= (unsigned long long)flags.B() << (b * 8);
        if (!(fl & F_NEW) != !!old) return false;
        if (fl & F_RAWMOVE) {
            memset(e.v, 0, sizeof e.v);
            if (old)
                for (int k : XYZ) memcpy(e.state + k, old->state + k, 4);
        }
        for (int w = 0, k = 0; w < WORDS; w++) {
            if (mask >> w & 1) {
                if (Moving(w) && !(fl & F_RAWMOVE)) {
                    int q = 0, d = Zag(move[k].V());
                    if (old) {
                        if (!Steps(old->state, k, q)) return false;
                        q = Guess(*old, k, q, base.span);
                        e.v[k] += d;
                    }
                    SetSteps(e.state, k, (int)((u32)q + (u32)d)); // the guess alone may lie outside what Steps takes
                } else
                    memcpy(e.state + w * 4, words.Get(4), 4);
            }
            k += Moving(w);
        }
        if (fl & F_TAIL) {
            int t = tails.B();
            const u8* q = tails.Get(t);
            if (tails.bad) return false;
            e.tail.assign(q, q + t);
        }
    }
    for (Rd& m : move)
        if (m.bad) return false;
    return !flags.bad && !words.bad;
}

// How an animation travels: as the old one with its clocks moved on, with other bytes changed too, or anew. The first
// two also with a new list of clocks (+3).
enum { SAME, CHANGED, ANEW, CLOCKS };

static void AddClocks(Bytes& o, const std::vector<u16>& clocks) {
    AddV(o, clocks.size());
    int last = 0;
    for (u16 c : clocks) {
        AddV(o, c - last);
        last = c;
    }
}

static bool TakeClocks(Rd& r, size_t size, std::vector<u16>& clocks) {
    u32 n = r.V(), at = 0;
    if (r.bad || n > 8192) return false;
    clocks.clear();
    while (n--) {
        at += r.V();
        if (r.bad || at > size || size - at < 8) return false;
        clocks.push_back(at);
    }
    return true;
}

static void PackAnims(const Frame& f, const Base& base, Bytes& o) {
    Bytes ticks, trees;
    AddV(o, f.anims.size());
    u32 last = 0;
    for (auto& a : f.anims) {
        const FrameAnim* old = base.Anim(a.id);
        int how = ANEW;
        if (!old || old->tree.size() != a.tree.size()) {
            AddClocks(ticks, a.clocks);
            Add(trees, a.tree.data(), a.tree.size());
        } else {
            Bytes x = old->tree;
            bool list = old->clocks != a.clocks;
            if (list) AddClocks(ticks, a.clocks);
            for (u16 c : a.clocks) {
                int t, b;
                Ahead(*old, c, base.span, t, b);
                AddV(ticks, Zig((short)(Tick(a.tree, c) - t)));
                AddV(ticks, Zig((short)(Tick(a.tree, c + 4) - b)));
                memcpy(&x[c], &a.tree[c], 8);
            }
            how = x == a.tree ? SAME : CHANGED;
            if (how == CHANGED)
                for (size_t i = 0; i < x.size(); i++) trees.push_back(a.tree[i] ^ x[i]);
            if (list) how += CLOCKS;
        }
        AddV(o, (a.id - last) * 5 + how);
        last = a.id;
        if (how == ANEW) AddV(o, a.tree.size());
    }
    AddBlock(o, ticks);
    Add(o, trees.data(), trees.size());
}

static bool UnpackAnims(Rd& r, const Base& base, Frame& f) {
    u32 count = r.V(), id = 0;
    if (r.bad || count > MAXIDS) return false;
    std::vector<u8> how(count);
    std::vector<u32> size(count);
    f.anims.assign(count, FrameAnim());
    for (u32 i = 0; i < count; i++) {
        u32 v = r.V();
        id += v / 5;
        how[i] = v % 5;
        f.anims[i].id = id;
        if (how[i] == ANEW)
            size[i] = r.V();
        else if (const FrameAnim* old = base.Anim(id))
            size[i] = old->tree.size();
        else
            return false;
    }
    Bytes block = TakeBlock(r);
    if (r.bad) return false;
    Rd ticks(block);
    for (u32 i = 0; i < count; i++) {
        FrameAnim& a = f.anims[i];
        const FrameAnim* old = how[i] == ANEW ? 0 : base.Anim(a.id);
        if (old) {
            a.tree = old->tree;
            a.clocks = old->clocks;
        }
        if (how[i] >= ANEW && !TakeClocks(ticks, size[i], a.clocks)) return false;
        if (old)
            for (u16 c : a.clocks) {
                int t, b;
                Ahead(*old, c, base.span, t, b);
                t += Zag(ticks.V());
                b += Zag(ticks.V());
                SetTick(a.tree, c, t);
                SetTick(a.tree, c + 4, b);
            }
        if (how[i] % 3 == SAME) continue;
        const u8* q = r.Get(size[i]);
        if (r.bad) return false;
        if (old)
            for (size_t k = 0; k < a.tree.size(); k++) a.tree[k] ^= q[k];
        else
            a.tree.assign(q, q + size[i]);
    }
    return true;
}

// The length before packing, then the packed bytes.
static Bytes Deflate(Bytes& o, const Bytes& dict) {
    z_stream z = {};
    deflateInit2(&z, 6, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY);
    if (!dict.empty()) deflateSetDictionary(&z, dict.data(), dict.size());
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

static bool Inflate(const Bytes& in, const Bytes& dict, Bytes& out) {
    if (in.size() < 5) return false;
    u32 n;
    memcpy(&n, in.data(), 4);
    if (n > 4 << 20) return false;
    out.resize(n);
    z_stream z = {};
    inflateInit2(&z, -15);
    if (!dict.empty()) inflateSetDictionary(&z, dict.data(), dict.size());
    z.next_in = (Bytef*)in.data() + 4;
    z.avail_in = in.size() - 4;
    z.next_out = out.data();
    z.avail_out = n;
    bool ok = inflate(&z, Z_FINISH) == Z_STREAM_END && z.total_out == n;
    inflateEnd(&z);
    return ok;
}

Bytes FramePack(Frame& f, const Frame* old, int span) {
    Base base(old, span);
    Bytes o;
    AddBlock(o, f.msg);
    PackIds(f, old, o);
    PackEnts(f, base, o);
    PackAnims(f, base, o);
    return Deflate(o, Dict(old));
}

bool FrameUnpack(const Bytes& in, const Frame* old, int span, Frame& f) {
    Bytes raw;
    if (!Inflate(in, Dict(old), raw)) return false;
    Base base(old, span);
    Rd r(raw);
    f.msg = TakeBlock(r);
    if (r.bad || !UnpackEnts(r, base, f) || !UnpackAnims(r, base, f) || r.bad || r.at != r.n) return false;
    for (auto& e : f.ents) // the other half of the number's word is a field of its own: shots and hits use it
        if (Num(e.state) >= MAXIDS) return false;
    for (auto& a : f.anims)
        if (!a.id || a.id >= MAXIDS) return false;
    return true;
}
