// tests/frametest <frames.bin>: frames recorded with COOP_DUMP through the packer, against the frame 1, 3 and 8 back,
// compared byte for byte. Damaged frames, packed and unpacked ones, must only fail: build with -fsanitize=address.
#include "../src/frame.cpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <deque>

// what the next frame builds on
static bool Alike(const Frame& a, const Frame& b) {
    for (size_t i = 0; i < a.ents.size(); i++)
        if (memcmp(a.ents[i].v, b.ents[i].v, sizeof a.ents[i].v) || a.ents[i].span != b.ents[i].span) return false;
    for (size_t i = 0; i < a.anims.size(); i++)
        if (a.anims[i].clocks != b.anims[i].clocks) return false;
    return true;
}

static bool Same(const Frame& a, const Frame& b) {
    Bytes x, y;
    FrameToDemo(a, 1, x);
    FrameToDemo(b, 1, y);
    return x == y;
}

// Damage behind the packing, where nothing but the reader's own checks finds it.
static void Damaged(const Bytes& packed, const Frame* o, int back) {
    Bytes raw;
    Inflate(packed, Dict(o), raw);
    for (int i = 0; i < 40 && !raw.empty(); i++) {
        Bytes x = raw;
        for (int m = 1 + rand() % 4; m--;) {
            size_t at = rand() % x.size();
            switch (rand() % 4) {
            case 0: x[at] = rand(); break;
            case 1: x[at] ^= 1 << rand() % 8; break;
            case 2: // the largest number there is
                for (int j = 0; j < 5 && at + j < x.size(); j++) x[at + j] = j < 4 ? 255 : 15;
                break;
            default: x.resize(at + 1);
            }
        }
        Frame t;
        if (!FrameUnpack(Deflate(x, Dict(o)), o, back, t)) continue;
        Bytes d;
        FrameToDemo(t, 1, d);
    }
}

// Two clocks whose places add up to more than 32 bits hold.
static bool Overflow() {
    Bytes b;
    AddV(b, 2);
    AddV(b, 40);
    AddV(b, 0xfffffff0u - 40);
    Rd r(b);
    std::vector<u16> clocks;
    return !TakeClocks(r, 64, clocks);
}

int main(int c, char** v) {
    if (!Overflow()) {
        puts("a clock outside its tree was taken");
        return 1;
    }
    FILE* f = c > 1 ? fopen(v[1], "rb") : 0;
    if (!f) {
        puts("usage: frametest frames.bin");
        return 2;
    }
    std::deque<Frame> chain[4];
    FrameTimes times;
    u32 h[4], n = 0, bad = 0, full = 0;
    unsigned long long sum[4] = {}, demo = 0;
    u32 most = 0;
    while (fread(h, 4, 4, f) == 4 && h[0] == 0x504d5544) {
        Bytes msg(h[2]), ents, anims;
        u32 k;
        Frame a, b;
        if (fread(msg.data(), 1, h[2], f) != h[2]) break;
        if (fread(&k, 4, 1, f) != 1) break;
        ents.resize(k);
        if (fread(ents.data(), 1, k, f) != k) break;
        if (fread(&k, 4, 1, f) != 1) break;
        anims.resize(k);
        if (fread(anims.data(), 1, k, f) != k) break;
        if (!FrameFromDemo(msg, ents, h[3], anims, a)) {
            printf("frame %u does not parse\n", n);
            return 1;
        }
        Bytes d;
        FrameToDemo(a, 1, d);
        demo += d.size();
        size_t head = 8 + msg.size(); // our own writer's output must read back the same
        if (d.size() < head + anims.size() ||
            !FrameFromDemo(msg, Bytes(d.begin() + head, d.end() - anims.size()), h[3], anims, b) || !Same(a, b))
            bad++;
        FrameClocks(a, times);
        int back[4] = {1, 3, 8, 0};
        for (int i = 0; i < 4; i++) {
            auto& old = chain[i];
            if (!back[i] && n % 50) continue;
            const Frame* o = back[i] && old.size() >= (size_t)back[i] ? &old[old.size() - back[i]] : 0;
            Frame s = a, g;
            Bytes p = FramePack(s, o, back[i]);
            if (!FrameUnpack(p, o, back[i], g) || !Same(s, g) || !Alike(s, g)) bad++;
            if (o || !back[i]) {
                sum[i] += p.size();
                if (!back[i]) full++;
                if (i == 1 && p.size() > most) most = p.size();
            }
            if (n % 50 == 0)
                for (size_t q = 0; q < p.size(); q += 97) {
                    Bytes x = p;
                    x[q] ^= 0x55;
                    Frame t;
                    FrameUnpack(x, o, back[i], t);
                }
            if (n % 10 == 0) Damaged(p, o, back[i]);
            old.push_back(s);
            if (old.size() > 8) old.pop_front();
        }
        n++;
    }
    if (!n) return 2;
    printf("%u frames, %u bad; demo format %llu bytes, packed against 1 back %llu, 3 back %llu (max %u), 8 back %llu, "
           "alone %llu\n",
           n, bad, demo / n, sum[0] / n, sum[1] / n, most, sum[2] / n, sum[3] / full);
    return bad != 0;
}
