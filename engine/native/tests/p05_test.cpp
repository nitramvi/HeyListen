// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: NATIVE batch 2 packet P05 with no game: the tree descent driver (hl/physics/KeyWalk.h) over a made-up
// guest memory with scripted callbacks, and the pair updater's kernels (hl/physics/PairKernels.h) against references written from
// the headers' descriptions. The proof against the guest is the replay check (host/hl_p05.c, HL_REPLAY=0x81855ca0).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/physics/KeyWalk.h"
#include "hl/physics/PairKernels.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::physics;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x9e3779b97f4a7c15ull;
uint32_t rnd() {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return uint32_t(rng_state >> 16);
}
float rf(float lo, float hi) { return lo + (hi - lo) * (float(rnd() & 0xffffff) / float(0x1000000)); }
uint32_t bitsof(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }

// ---- the walk ----
constexpr uint64_t kTable = 0x1000, kWalker = 0x2000, kCursor = 0x3000, kState = 0x4000, kSource = 0x6000, kNode = 0x7000;
constexpr uint64_t kClassTable = 0x8000;

struct Fake {
    std::vector<uint8_t> mem = std::vector<uint8_t>(0x10000, 0);
    std::vector<int> log;   // the callbacks in order: 1 refresh, 2 accepts, 3 descend, 4 next_key
    std::vector<uint32_t> keys;   // the source's keys, then the end marker
    size_t next = 0;
    int accept_answer = 1;
    uint64_t node_for_refresh = kNode;
    template <class T> T rd(uint64_t a) { T v; std::memcpy(&v, &mem[a], sizeof v); return v; }
    template <class T> void wr(uint64_t a, T v) { std::memcpy(&mem[a], &v, sizeof v); }
};

KeyWalkIO io_for(Fake& f) {
    KeyWalkIO io;
    io.mem = f.mem.data();
    io.user = &f;
    io.store = [](void* u, uint64_t a, const void* p, uint32_t n) { std::memcpy(&static_cast<Fake*>(u)->mem[a], p, n); };
    io.refresh = [](void* u, uint64_t, uint64_t) {
        Fake& f = *static_cast<Fake*>(u);
        f.log.push_back(1);
        f.wr<uint64_t>(kState + 0x128, f.node_for_refresh);
    };
    io.accepts = [](void* u, uint64_t, uint64_t, uint64_t) -> int { Fake& f = *static_cast<Fake*>(u); f.log.push_back(2); return f.accept_answer; };
    io.descend = [](void* u, uint64_t, uint64_t, uint64_t, uint64_t) {
        Fake& f = *static_cast<Fake*>(u);
        f.log.push_back(3);
        // the callback consumes keys like the real descent: leaves the next key in the cursor
        const uint32_t k = f.next < f.keys.size() ? f.keys[f.next++] : 0xffffffffu;
        f.wr<uint32_t>(kCursor + 0x24, k);
    };
    io.next_key = [](void* u, uint64_t, uint64_t) -> uint32_t {
        Fake& f = *static_cast<Fake*>(u);
        f.log.push_back(4);
        return f.next < f.keys.size() ? f.keys[f.next++] : 0xffffffffu;
    };
    return io;
}

void setup(Fake& f, uint8_t shift, uint32_t level, uint32_t mask, uint32_t pos, uint8_t node_type, uint8_t filter) {
    f.wr<uint64_t>(kTable, kClassTable);
    f.wr<uint8_t>(kWalker + 0x1c, shift);
    f.wr<uint64_t>(kCursor + 0x00, kState);
    for (int i = 0; i < 16; i++) f.mem[kCursor + 0x10 + i] = uint8_t(0xa0 + i);
    f.wr<uint8_t>(kCursor + 0x20, filter);
    f.wr<uint32_t>(kCursor + 0x24, 5);
    f.wr<uint32_t>(kCursor + 0x28, pos);
    f.wr<uint32_t>(kCursor + 0x2c, 5);
    f.wr<uint32_t>(kCursor + 0x30, level);
    f.wr<uint32_t>(kCursor + 0x34, mask);
    for (int i = 0; i < 0x50; i++) f.mem[kState + i] = uint8_t(i + 1);
    f.wr<uint32_t>(kState + 0x110, 2);
    f.wr<uint16_t>(kState + 0x118, 0x1234);
    f.wr<uint32_t>(kState + 0x11c, 0x40);
    f.wr<uint32_t>(kState + 0x990, level);
    f.wr<uint64_t>(kSource, kSource + 0x100);
    f.wr<uint64_t>(kSource + 0x100, 0x99999999);
    f.wr<uint8_t>(kNode + 0x18, 1);
    f.wr<uint8_t>(kNode + 0x19, node_type);
    f.wr<uint64_t>(kClassTable + 0x200 + 0xf8, 0xd0d0);   // descend slot of class 1
    f.wr<uint64_t>(kClassTable + 0x200 + 0x128, 0xacce);  // accept slot of class 1
}

void test_walk() {
    // 1. nothing left to enter (span zero: pos all ones, level 0 -> pos | ~(-1<<0)... -1 + 1 = 0): the source is asked once, the end ends
    {
        Fake f;
        setup(f, 2, 0, 0xffffffffu, 0xffffffffu, 2, 1);
        f.keys = {};
        const KeyWalkIO io = io_for(f);
        const std::vector<uint8_t> before = f.mem;
        key_walk(io, kTable, kWalker, kCursor, kSource);
        CHECK((f.log == std::vector<int>{1, 4}));
        CHECK(f.rd<uint32_t>(kCursor + 0x24) == 0xffffffffu);
        CHECK(f.rd<uint32_t>(kState + 0x110) == 2);   // nothing pushed
        (void)before;
    }
    // 2. a node with children (type 2): entered once, the callback gives the end marker: the walk ends with the cursor's level and
    //    mask as before the descent, one stack entry pushed
    {
        Fake f;
        setup(f, 2, 4, 0xf0000000u, 0x30000000u, 2, 0);
        f.keys = {};
        const KeyWalkIO io = io_for(f);
        key_walk(io, kTable, kWalker, kCursor, kSource);
        CHECK((f.log == std::vector<int>{1, 3}));
        CHECK(f.rd<uint32_t>(kCursor + 0x30) == 4);
        CHECK(f.rd<uint32_t>(kCursor + 0x34) == 0xf0000000u);
        CHECK(f.rd<int32_t>(kState + 0x110) == 3);
        const uint64_t e = kState + 2 * 0x18 + 0x50;
        CHECK(f.rd<uint16_t>(e) == 0x1234);
        CHECK(f.rd<uint64_t>(e + 8) == kNode);
        CHECK(f.rd<uint64_t>(e + 0x10) == kWalker);
        CHECK(f.rd<uint32_t>(e + 4) == (0x30000000u >> ((0u - 2u) & 31)));   // pos >> (32 - shift)
        CHECK(f.rd<uint32_t>(kState + 0x990) == 6);   // level + shift, left by the descent (the restore only comes after a continued key)
    }
    // 3. a leaf, filter on, the acceptance callback says no: the next key is pulled; a key outside the prefix ends the walk
    {
        Fake f;
        setup(f, 2, 4, 0xf0000000u, 0x30000000u, 1, 1);
        f.accept_answer = 0;
        f.keys = {0x80000001u};   // differs from the last key (5) in the masked bits
        const KeyWalkIO io = io_for(f);
        key_walk(io, kTable, kWalker, kCursor, kSource);
        CHECK((f.log == std::vector<int>{1, 2, 4}));
        CHECK(f.rd<uint32_t>(kCursor + 0x24) == 0x80000001u);
        CHECK(f.rd<uint32_t>(kCursor + 0x2c) == 5);   // not taken
    }
    // 4. a leaf rejected, the next key inside the prefix: position moves to key << level, the saved frame is put back with flag 2, then
    //    the loop runs again (refresh) and the source ends it
    {
        Fake f;
        setup(f, 2, 4, 0xf0000000u, 0x30000000u, 1, 1);
        f.accept_answer = 0;
        f.keys = {0x00000007u};   // 5 ^ 7 = 2, masked by 0xf0000000 -> 0
        std::vector<uint8_t> blk(f.mem.begin() + kState, f.mem.begin() + kState + 0x50);
        for (int i = 0; i < 0x50; i++) f.mem[kState + i] = 0;   // clobber: the restore must bring the entry's block back... of the saved copy
        for (int i = 0; i < 0x50; i++) f.mem[kState + i] = blk[i];
        const KeyWalkIO io = io_for(f);
        key_walk(io, kTable, kWalker, kCursor, kSource);
        CHECK((f.log == std::vector<int>{1, 2, 4, 1, 2, 4}));
        CHECK(f.rd<uint32_t>(kCursor + 0x2c) == 7);
        CHECK(f.rd<uint32_t>(kCursor + 0x28) == (7u << 4));
        CHECK(f.rd<uint32_t>(kState + 0x11c) == (0x40u | 2u));
        CHECK(std::memcmp(&f.mem[kState], blk.data(), 0x50) == 0);
        for (int i = 0; i < 16; i++) CHECK(f.mem[kCursor + 0x10 + i] == uint8_t(0xa0 + i));
    }
    // 5. a leaf without an acceptance function takes the node's flag byte
    {
        Fake f;
        setup(f, 2, 4, 0xf0000000u, 0x30000000u, 1, 1);
        f.wr<uint64_t>(kClassTable + 0x200 + 0x128, 0);
        f.wr<uint8_t>(kNode + 0x1c, 1);
        f.keys = {};
        const KeyWalkIO io = io_for(f);
        key_walk(io, kTable, kWalker, kCursor, kSource);
        CHECK((f.log == std::vector<int>{1, 3}));   // entered with no acceptance call
    }
    // 6. a descent whose key stays under the prefix: frame restored, round again
    {
        Fake f;
        setup(f, 2, 4, 0xf0000000u, 0x30000000u, 2, 0);
        f.keys = {0x00000009u, 0xffffffffu};   // the descent leaves 9 (inside the prefix), the second round's descent leaves the end marker
        std::vector<uint8_t> blk(f.mem.begin() + kState, f.mem.begin() + kState + 0x50);
        const KeyWalkIO io = io_for(f);
        key_walk(io, kTable, kWalker, kCursor, kSource);
        CHECK((f.log == std::vector<int>{1, 3, 1, 3}));
        CHECK(std::memcmp(&f.mem[kState], blk.data(), 0x50) == 0);
        CHECK(f.rd<uint32_t>(kState + 0x11c) == (0x40u | 2u));
        CHECK(f.rd<int32_t>(kState + 0x110) == 3);   // restored to 2, then pushed once by the second round
    }
}

// ---- the pair kernels ----
void test_rel_frame() {
    for (int it = 0; it < 20000; it++) {
        float a[20], b[20];
        for (float& x : a) x = rf(-4.0f, 4.0f);
        for (float& x : b) x = rf(-4.0f, 4.0f);
        float out[4][4];
        CHECK(rel_frame(a, b, out));
        // reference: columns of a, applied to the four vectors, (c2*s2) + ((c0*s0) + (c1*s1)) lane by lane
        const float cx[3][4] = {{a[0], a[4], a[8], a[9]}, {a[1], a[5], a[9], a[11]}, {a[2], a[6], a[10], a[11]}};
        float s[4][4];
        std::memcpy(s, b, 48);
        for (int l = 0; l < 3; l++) s[3][l] = (b[12 + l] - a[12 + l]) + (b[16 + l] - a[16 + l]);
        s[3][3] = (b[15] - a[15]) + (b[18] - a[18]);
        for (int v = 0; v < 4; v++)
            for (int l = 0; l < 4; l++) {
                volatile float t0 = cx[0][l] * s[v][0], t1 = cx[1][l] * s[v][1], t2 = cx[2][l] * s[v][2];
                volatile float t01 = t0 + t1;
                CHECK(bitsof(out[v][l]) == bitsof(t2 + t01));
            }
    }
    // identity rows: the first three outputs are the inputs' x, y, z
    float a[20] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0}, b[20];
    for (float& x : b) x = 2.5f;
    float out[4][4];
    CHECK(rel_frame(a, b, out));
    for (int v = 0; v < 3; v++)
        for (int l = 0; l < 3; l++) CHECK(out[v][l] == 2.5f);
    // declines: NaN, infinity, subnormal, a product that underflows
    float bad = std::nanf("");
    b[3] = bad;
    CHECK(!rel_frame(a, b, out));
    b[3] = 2.5f;
    a[16] = 1e-39f;
    CHECK(!rel_frame(a, b, out));
    a[16] = 0;
    a[0] = 1e-30f;
    b[0] = 1e-30f;
    CHECK(!rel_frame(a, b, out));
}

void test_box_reach() {
    for (int it = 0; it < 20000; it++) {
        uint8_t q[4];
        for (uint8_t& x : q) x = uint8_t(rnd());
        float pair[2] = {rf(0.001f, 0.1f), rf(0.001f, 0.1f)}, tab[4], u[4], v[4];
        for (float& x : tab) x = rf(0, 3);
        for (float& x : u) x = rf(-3, 3);
        for (float& x : v) x = rf(-3, 3);
        const int32_t b0 = int32_t(rnd() % 2000) - 1000, b1 = int32_t(rnd() % 2000) - 1000;
        int32_t lo, hi;
        bool ioc;
        CHECK(box_reach(q, pair, tab, u, v, b0, b1, lo, hi, ioc));
        volatile float sc[4], d[4], a[4];
        for (int i = 0; i < 4; i++) {
            sc[i] = pair[i & 1] * float(int(q[i]) - 127);
            a[i] = v[i] * sc[i];
            volatile float us = u[i] * sc[i], ab = std::fabs(u[i]) * tab[i];
            d[i] = ab + us;
        }
        volatile float sd = (d[0] + d[1]) + d[2], sa = (a[0] + a[1]) + a[2];
        CHECK(lo == int32_t(sd) + b0 && hi == int32_t(sa) + b1 && !ioc);
    }
    // a saturating sum sets the flag
    uint8_t q[4] = {255, 255, 255, 255};
    float pair[2] = {1e30f, 1e30f}, tab[4] = {0, 0, 0, 0}, u[4] = {1, 1, 1, 1}, v[4] = {0, 0, 0, 0};
    int32_t lo, hi;
    bool ioc = false;
    CHECK(box_reach(q, pair, tab, u, v, 0, 0, lo, hi, ioc));
    CHECK(ioc && lo == INT32_MAX);
}

void test_small() {
    uint16_t out;
    CHECK(!timer_clamp(10, 3, 100, out) && out == 0);
    CHECK(timer_clamp(500, 3, 100, out) && out == 497);
    CHECK(!timer_clamp(2, 3, -5, out) && out == 0);   // t = -1 is not > 0
    bool ioc;
    CHECK(life_min(0x3f80, 0x4000, 2.0f, 1.0f, 100.0f, 7.0f, out, ioc) && out == 200 && !ioc);   // min(2*1, 1*2) = 2 -> 200
    CHECK(life_max(0x3f80, 0x4000, 10.0f, 1.0f, 5, out, ioc) && out == 25 && !ioc);   // max(1,2)*10 + 5
    CHECK(life_min(0x3f80, 0xbf80, 2.0f, 1.0f, 100.0f, 7.0f, out, ioc) && out == 0);   // negative result saturates to zero, no flag
    CHECK(life_min(0x7f80 | 0, 0x3f80, 2.0f, 1.0f, 1, 1, out, ioc) == false);   // an infinity declines
    for (int it = 0; it < 20000; it++) {
        const uint16_t ha = uint16_t(0x3000 + rnd() % 0x1800), hb = uint16_t(0x3000 + rnd() % 0x1800);
        const float ea = rf(0.5f, 8), eb = rf(0.5f, 8), k = rf(0.1f, 50);
        CHECK(life_min(ha, hb, ea, eb, k, 1.0f, out, ioc));
        float fa, fb;
        uint32_t x = uint32_t(ha) << 16, y = uint32_t(hb) << 16;
        std::memcpy(&fa, &x, 4);
        std::memcpy(&fb, &y, 4);
        volatile float p = ea * fa, r = eb * fb;
        volatile float m = p < r ? p : r, z = m * k;
        long long iv = (long long)z;
        CHECK(out == (iv < 0 ? 0 : iv > 65535 ? 65535 : iv));
    }
}

}   // namespace

int main() {
    test_walk();
    test_rel_frame();
    test_box_reach();
    test_small();
    std::puts("p05_test: ok");
    return 0;
}
