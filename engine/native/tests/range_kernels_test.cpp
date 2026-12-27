// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the P14 kernels (hl/math/RangeKernels.h) with no game. Each is compared with a reference written from the
// guest's behaviour, in a different formulation (brute-force search over sorted tables; the record predicates as sets; a fake guest
// memory image for the item tables). An answered call must give the reference's bits and records; a call the reference declines
// (a NaN, infinity or subnormal operand, an out-of-range key, a cursor outside its table, a type the guest stops on) must decline.
// The replay check of the translated functions (host/hl_b2p14.c) is the proof against the guest.
//
// Build and run (game-free):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/range_kernels_test.cpp \
//       engine/native/src/math/RangeKernels.cpp engine/native/src/c/hl_b2p14.cpp -o range_kernels_test && ./range_kernels_test
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2p14.h"
#include "hl/math/Exact.h"
#include "hl/math/RangeKernels.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond)                                                                                      \
    do {                                                                                                 \
        if (!(cond)) {                                                                                   \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                \
            std::exit(1);                                                                                \
        }                                                                                                \
    } while (0)

namespace {

uint64_t rs = 0x9e3779b97f4a7c15ull;
uint32_t rnd() {
    rs = rs * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rs >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

// ---------------- cursor ----------------

// the reference: the guest's rules as written in the guest's own terms (keys are floor(key) with an unsigned view below zero, so any
// negative floor is past the end); the general answer by brute force (the last key not above k, for a sorted table)
struct Ref {
    bool declined = false;
    uint32_t lo = 0, hi = 0;
    int32_t idx = 0;
};

// t holds the table's n keys and the byte after them (n + 1 bytes in all, as the caller passes it)
Ref ref_cursor(const std::vector<uint8_t>& t, float key, const HlB2P14Cursor& in) {
    Ref r;
    const int n = (int)t.size() - 1;
    if (n < 2) { r.declined = true; return r; }
    if (!ordinary(key) || !(key >= -2147483648.0f && key < 2147483648.0f)) { r.declined = true; return r; }
    const int64_t k = (int64_t)std::floor((double)key);
    const int64_t last = t[n - 1];
    if (k < 0 || k >= last) {
        r.lo = bits((float)last);
        r.hi = bits((float)last + 1.0f);
        r.idx = n - 1;
        return r;
    }
    if (in.armed == 1) {
        if (in.index < 0 || in.index >= n) { r.declined = true; return r; }
        const int i = in.index;
        // a key below the cursor's first key: one step back, when the key is not below the interval before it
        if ((int64_t)t[i] >= k) {
            if (i >= 1 && (int64_t)t[i - 1] <= k) {
                r.lo = bits((float)t[i - 1]);
                r.hi = in.lo;
                r.idx = i - 1;
                return r;
            }
        } else if (i < n - 1 && (int64_t)t[i + 2] > k) {
            // a key above the cursor's first key, and below the key after the next one: one step forward
            r.lo = in.hi;
            r.hi = bits((float)t[i + 2]);
            r.idx = i + 1;
            return r;
        }
    }
    if (k < t[0]) { r.declined = true; return r; }
    int p = 0;
    for (int j = 0; j < n - 1; j++) if ((int64_t)t[j] <= k) p = j;
    r.lo = bits((float)t[p]);
    r.hi = bits((float)t[p + 1]);
    r.idx = p;
    return r;
}

// a float key of the kinds the guest sees: whole values, fractions, the ends of the range, and bad ones
float key_value() {
    switch (rnd() % 12) {
        case 0: return f32(0x7fc00000u);          // NaN
        case 1: return f32(0x7f800000u);          // +inf
        case 2: return f32(0x00000001u);          // subnormal
        case 3: return 2147483648.0f;             // out of int32 (saturates)
        case 4: return frnd(-3.0f, 0.0f);
        case 5: return (float)(int)(rnd() % 300) - 4.0f;
        default: return frnd(-2.0f, 260.0f);
    }
}

void test_cursor() {
    int answered = 0, declined = 0;
    for (int it = 0; it < 300000; it++) {
        const int n = 2 + (int)(rnd() % 40);
        std::vector<uint8_t> t(n + 1, 0);   // the byte after the table exists (the fast path reads it)
        int v = rnd() % 4;
        for (int i = 0; i < n; i++) {
            t[i] = (uint8_t)(v > 255 ? 255 : v);
            v += rnd() % 9;
        }
        t[n] = (uint8_t)(rnd() & 0xff);   // whatever follows: a value the guest may read on the fast path (both sides see it)
        const float key = rnd() % 8 == 0 ? key_value() : frnd(-2.0f, 260.0f);

        HlB2P14Cursor in{};
        in.lo = bits(frnd(-5.0f, 300.0f));
        in.hi = bits(frnd(-5.0f, 300.0f));
        in.index = (int32_t)(rnd() % (n + 4)) - 2;
        in.armed = rnd() % 4 == 0 ? 0 : (rnd() % 8 == 0 ? 2 : 1);

        Ref r = ref_cursor(t, key, in);
        HlB2P14Cursor out{};
        out.armed = 9;
        const int code = hl_b2p14_cursor(t.data(), (uint32_t)n, key, &in, &out);
        if (r.declined) {
            CHECK(code == kDeclined);
            CHECK(out.armed == 9);   // a declined call writes nothing
            declined++;
            continue;
        }
        CHECK(code == kAnswered);
        CHECK(out.lo == r.lo && out.hi == r.hi && out.index == r.idx && out.armed == 0);
        answered++;
    }
    std::printf("cursor: %d answered, %d declined (reference agrees on all)\n", answered, declined);
}

// hand cases: the general walk, the edges, the armed steps, a stale armed cursor (the guest's own answer, kept)
void test_cursor_hand() {
    const std::vector<uint8_t> tab = {0, 10, 20, 30};
    std::vector<uint8_t> t(tab);
    t.push_back(40);   // the byte after the table
    HlB2P14Cursor none{};
    none.armed = 0;
    auto run = [&](float key, const HlB2P14Cursor& in, HlB2P14Cursor& out) {
        out = HlB2P14Cursor{};
        return hl_b2p14_cursor(t.data(), 4, key, &in, &out);
    };
    HlB2P14Cursor o{};
    CHECK(run(5.0f, none, o) == 0 && o.index == 0 && o.lo == bits(0.0f) && o.hi == bits(10.0f));
    CHECK(run(10.0f, none, o) == 0 && o.index == 1 && o.lo == bits(10.0f) && o.hi == bits(20.0f));
    CHECK(run(29.9f, none, o) == 0 && o.index == 2 && o.lo == bits(20.0f) && o.hi == bits(30.0f));
    CHECK(run(30.0f, none, o) == 0 && o.index == 3 && o.lo == bits(30.0f) && o.hi == bits(31.0f));
    CHECK(run(-0.5f, none, o) == 0 && o.index == 3 && o.lo == bits(30.0f));   // floor -1: past the end
    CHECK(run(f32(0x7fc00000u), none, o) == kDeclined);
    CHECK(run(f32(0x7f800000u), none, o) == kDeclined);
    CHECK(run(f32(0x00000001u), none, o) == kDeclined);
    CHECK(run(2147483648.0f, none, o) == kDeclined);
    o = HlB2P14Cursor{};
    o.armed = 7;
    CHECK(hl_b2p14_cursor(t.data(), 1, 5.0f, &none, &o) == kDeclined && o.armed == 7);   // n < 2
    // below the first key (5): the walk would leave the table, so declined
    const std::vector<uint8_t> up = {5, 10, 20, 30, 40};
    CHECK(hl_b2p14_cursor(up.data(), 4, 2.0f, &none, &o) == kDeclined);
    CHECK(hl_b2p14_cursor(up.data(), 4, 5.0f, &none, &o) == 0 && o.index == 0);

    // duplicates: the last key not above the key
    const std::vector<uint8_t> d = {0, 0, 5, 5, 9, 0};
    HlB2P14Cursor dd{};
    CHECK(hl_b2p14_cursor(d.data(), 5, 5.0f, &none, &dd) == 0 && dd.index == 3 && dd.lo == bits(5.0f) && dd.hi == bits(9.0f));

    // an armed step back: the cursor at 2 (20, 30), the key 15 is under it, the key before it is 10
    HlB2P14Cursor a{};
    a.armed = 1;
    a.index = 2;
    a.lo = bits(20.0f);
    a.hi = bits(30.0f);
    CHECK(run(15.0f, a, o) == 0 && o.index == 1 && o.lo == bits(10.0f) && o.hi == bits(20.0f));
    // an armed step forward: the cursor at 0 (0, 10), the key 15 is above it, the key after the next key (20) is above 15
    a.index = 0;
    a.lo = bits(0.0f);
    a.hi = bits(10.0f);
    CHECK(run(15.0f, a, o) == 0 && o.index == 1);
    // a stale armed cursor with the same key: the step forward is taken although the key is still in interval 0. This is the
    // guest's own answer (its fast path does not test the interval it steps into), kept as it is.
    a.index = 0;
    a.lo = bits(0.0f);
    a.hi = bits(10.0f);
    CHECK(run(5.0f, a, o) == 0 && o.index == 1 && o.lo == bits(10.0f) && o.hi == bits(20.0f));
    // an armed cursor whose index is outside the table: declined
    a.index = -1;
    CHECK(run(15.0f, a, o) == kDeclined);
    a.index = 4;
    CHECK(run(15.0f, a, o) == kDeclined);
    // the cursor at the last interval, key above the last key's floor: past the end (the armed path is not reached)
    a.index = 2;
    CHECK(run(35.0f, a, o) == 0 && o.index == 3);
    std::printf("cursor hand cases: ok\n");
}

// ---------------- range ----------------

// a fake guest: one image at BASE; reads outside it fail
constexpr uint64_t BASE = 0x40000;
struct Image {
    std::vector<uint8_t> m;
    uint64_t next = BASE + 0x100;
    uint64_t alloc(uint64_t n) {
        const uint64_t a = next;
        next += (n + 15) & ~15ull;
        if (next > BASE + m.size()) { std::fprintf(stderr, "image full\n"); std::exit(1); }
        return a;
    }
    void put32(uint64_t a, uint32_t v) { std::memcpy(&m[a - BASE], &v, 4); }
    void put64(uint64_t a, uint64_t v) { std::memcpy(&m[a - BASE], &v, 8); }
    void putf(uint64_t a, float f) { std::memcpy(&m[a - BASE], &f, 4); }
};

int read_image(void* ctx, uint64_t a, void* p, uint64_t n) {
    const Image* im = static_cast<const Image*>(ctx);
    if (a < BASE || a + n > BASE + im->m.size()) return 0;
    std::memcpy(p, &im->m[a - BASE], n);
    return 1;
}

float pick_float() {
    switch (rnd() % 10) {
        case 0: return -3.0f;
        case 1: return -2.0f;
        case 2: return -1.0f;
        case 3: return 0.0f;
        case 4: return (float)(rnd() % 7);
        case 5: return -(float)(rnd() % 5) - 0.5f;
        case 6: return frnd(-4.0f, 9.0f);
        default: return (float)(rnd() % 12) - 3.0f;
    }
}
float bad_float() {
    const uint32_t k[] = {0x7fc00000u, 0x7f800000u, 0xff800000u, 0x00000001u};
    return f32(k[rnd() % 4]);
}

struct Expect {
    bool declined = false;
    uint32_t total = 0;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> recs;   // (index, 0x2a bytes)
};

// the reference: the item loop and the sub-record predicates, from the guest's behaviour (a type other than 0 or 1 that passes the id
// filter is the guest's fatal path: declined)
Expect ref_range(const Image& im, const HlB2P14Param& p, uint64_t items, int32_t count, int32_t stride, int32_t cap) {
    Expect e;
    if (count < 1) return e;
    int64_t total = 0;
    for (int64_t j = 0; j < count; j++) {
        const uint64_t ia = items + (uint64_t)(j * (int64_t)stride);
        const int32_t id = (int32_t)[&] { uint32_t v; std::memcpy(&v, &im.m[ia + 0x2c - BASE], 4); return v; }();
        const int32_t type = (int32_t)[&] { uint32_t v; std::memcpy(&v, &im.m[ia + 0x28 - BASE], 4); return v; }();
        if (p.id >= 0 && id != p.id) continue;
        if (type != 0 && type != 1) { e.declined = true; return e; }
        auto u32 = [&](uint64_t a) { uint32_t v; std::memcpy(&v, &im.m[a - BASE], 4); return v; };
        auto u64 = [&](uint64_t a) { uint64_t v; std::memcpy(&v, &im.m[a - BASE], 8); return v; };
        auto flt = [&](uint64_t a) { float v; std::memcpy(&v, &im.m[a - BASE], 4); return v; };
        const bool t0 = type == 0;
        if (t0 ? p.b16 != 1 : p.b17 != 1) continue;
        const int32_t n = (int32_t)u32(ia + (t0 ? 0x10 : 0x20));
        if (n < 1) continue;
        const uint64_t sub = u64(ia + (t0 ? 0x08 : 0x18));
        const int32_t sstride = (int32_t)u32(ia + (t0 ? 0x14 : 0x24));
        const int64_t room = (int64_t)cap - total;
        int64_t got = 0;   // the matches of this item
        for (int64_t k = 0; k < n; k++) {
            const uint64_t sa = sub + (uint64_t)(k * (int64_t)sstride);
            bool match;
            uint8_t b28 = 1, b29 = 1;
            if (t0) {
                const float V = flt(sa + 0x10);
                // a type 0 sub-record: the tests on the value -2, -1 and -3 and the interval (P0, e]
                if (!ordinary(V) || !ordinary(p.p0) || !ordinary(p.p4)) { e.declined = true; return e; }
                const float e3 = V == -3.0f ? p.p8 : V;
                if (V == -3.0f && !ordinary(p.p8)) { e.declined = true; return e; }
                const bool is_m2 = V == -2.0f, is_m1 = V == -1.0f;
                const bool in_interval = !is_m1 && !is_m2 && p.p0 < e3 && e3 <= p.p4;
                match = (is_m2 && (p.b15 & 1)) || (is_m1 && (p.b14 & 1)) || in_interval || ((p.b1a & 1) != 0);
            } else {
                const float S = flt(sa + 0x10), W = flt(sa + 0x14);
                if (!ordinary(S) || !ordinary(W) || !ordinary(p.p0) || !ordinary(p.p4)) { e.declined = true; return e; }
                const bool set_a = p.b18 == 1 && S <= p.p4 && (W < 0.0f || p.p4 <= W);
                const bool set_b = !(W < 0.0f) && (p.b1a & 1) == 0 && (p.b19 & 1) != 0 && p.p0 < S && W <= p.p4;
                match = set_a || set_b || p.b1a != 0;
                b28 = set_b ? 1 : 0;
                b29 = ((p.p0 < S) || (p.b14 & 1)) ? 1 : 0;
            }
            if (!match) continue;   // (only a match counts and takes a place; the integrator's replay found the first version counting every sub-record)
            if (got < room) {
                // the record: the item, its name, the name's length (the guest's strlen), the sub-record, the type, the id, the flags
                const uint64_t name = u64(ia);
                uint64_t len = 0;
                if (name) while (im.m[name + len - BASE] != 0) len++;
                std::vector<uint8_t> r(0x2a, 0);
                auto w64 = [&](int off, uint64_t v) { std::memcpy(&r[off], &v, 8); };
                auto w32 = [&](int off, uint32_t v) { std::memcpy(&r[off], &v, 4); };
                w64(0, ia);
                w64(8, name);
                w64(0x10, len);
                w64(0x18, sa);
                w32(0x20, t0 ? 0u : 1u);
                w32(0x24, (uint32_t)id);
                r[0x28] = t0 ? 1 : b28;
                r[0x29] = t0 ? 1 : b29;
                e.recs.push_back({(uint32_t)(total + got), r});
            }
            got++;
        }
        total += got;
    }
    e.total = (uint32_t)total;
    return e;
}

void test_range() {
    int answered = 0, declined = 0, with_records = 0, records = 0;
    for (int it = 0; it < 40000; it++) {
        Image im;
        im.m.assign(1 << 14, 0);
        // the parameter block
        HlB2P14Param p{};
        const uint64_t pa = im.alloc(0x40);
        p.p0 = pick_float();
        p.p4 = pick_float();
        p.p8 = pick_float();
        p.id = rnd() % 3 == 0 ? -1 : (int32_t)(rnd() % 3);
        p.b14 = rnd() % 3 == 0 ? 1 : (uint8_t)(rnd() % 3);
        p.b15 = rnd() % 3 == 0 ? 1 : (uint8_t)(rnd() % 3);
        p.b16 = rnd() % 4 == 0 ? 0 : 1;
        p.b17 = rnd() % 4 == 0 ? 0 : 1;
        p.b18 = rnd() % 2 ? 1 : (uint8_t)(rnd() % 3);
        p.b19 = rnd() % 2 ? 1 : (uint8_t)(rnd() % 3);
        p.b1a = rnd() % 3 == 0 ? (uint8_t)(rnd() % 3) : 0;
        im.putf(pa + 0, p.p0);
        im.putf(pa + 4, p.p4);
        im.putf(pa + 8, p.p8);
        im.put32(pa + 0x10, (uint32_t)p.id);
        im.m[pa + 0x14 - BASE] = p.b14;
        im.m[pa + 0x15 - BASE] = p.b15;
        im.m[pa + 0x16 - BASE] = p.b16;
        im.m[pa + 0x17 - BASE] = p.b17;
        im.m[pa + 0x18 - BASE] = p.b18;
        im.m[pa + 0x19 - BASE] = p.b19;
        im.m[pa + 0x1a - BASE] = p.b1a;

        // the items
        const int32_t count = (int32_t)(rnd() % 6);
        const int32_t stride = 0x30 + (int32_t)(rnd() % 3) * 8;
        const uint64_t items = im.alloc((uint64_t)(count + 1) * (uint64_t)stride);
        for (int32_t j = 0; j < count; j++) {
            const uint64_t ia = items + (uint64_t)j * stride;
            const int type = rnd() % 12 == 0 ? 2 : (int)(rnd() % 2);
            const int32_t n = (int32_t)(rnd() % 5);
            const int32_t sstride = 0x18 + (int32_t)(rnd() % 2) * 8;
            const uint64_t sub = im.alloc((uint64_t)(n + 1) * (uint64_t)sstride);
            for (int32_t k = 0; k < n; k++) {
                const uint64_t sa = sub + (uint64_t)k * (uint64_t)sstride;
                if (rnd() % 16 == 0) im.putf(sa + 0x10, bad_float());
                else im.putf(sa + 0x10, pick_float());
                im.putf(sa + 0x14, rnd() % 4 == 0 ? bad_float() : pick_float());
            }
            // the name (or none)
            uint64_t name = 0;
            if (rnd() % 5) {
                const char* words[] = {"ab", "cdef", "", "hello_world", "x"};
                const char* w = words[rnd() % 5];
                name = im.alloc(32);
                std::memcpy(&im.m[name - BASE], w, std::strlen(w) + 1);
            }
            im.put64(ia + 0x00, name);
            if (type == 0) {
                im.put64(ia + 0x08, sub);
                im.put32(ia + 0x10, (uint32_t)n);
                im.put32(ia + 0x14, (uint32_t)sstride);
            } else {
                im.put64(ia + 0x18, sub);
                im.put32(ia + 0x20, (uint32_t)n);
                im.put32(ia + 0x24, (uint32_t)sstride);
            }
            im.put32(ia + 0x28, (uint32_t)type);
            im.put32(ia + 0x2c, (uint32_t)(rnd() % 3));
        }
        const int32_t cap = (int32_t)(rnd() % 9) - 1;

        Expect e = ref_range(im, p, items, count, stride, cap);
        HlB2P14Mem mem{read_image, &im};
        HlB2P14Out out;
        std::memset(&out, 0, sizeof out);
        const int code = hl_b2p14_range(&mem, &p, items, count, stride, cap, &out);
        if (e.declined) {
            CHECK(code == kDeclined);
            declined++;
            continue;
        }
        CHECK(code == kAnswered);
        CHECK(out.total == e.total);
        CHECK(out.emitted == e.recs.size());
        for (size_t i = 0; i < e.recs.size(); i++) {
            CHECK(out.emit[i].index == e.recs[i].first);
            CHECK(std::memcmp(out.emit[i].rec, e.recs[i].second.data(), HL_B2P14_REC) == 0);
        }
        answered++;
        if (!e.recs.empty()) with_records++;
        records += (int)e.recs.size();
    }
    std::printf("range: %d answered (%d with records, %d records), %d declined (reference agrees on all)\n", answered, with_records,
                records, declined);
}

// a hand case with known bytes: a type 0 item, one sub-record at -2 with the flag b15 set (a match), a name "ab"
void test_range_hand() {
    Image im;
    im.m.assign(1 << 12, 0);
    HlB2P14Param p{};
    p.p0 = 0.0f;
    p.p4 = 1.0f;
    p.p8 = 2.0f;
    p.id = -1;
    p.b15 = 1;
    p.b16 = 1;
    const uint64_t pa = im.alloc(0x40);
    im.putf(pa, p.p0);
    im.putf(pa + 4, p.p4);
    im.putf(pa + 8, p.p8);
    im.put32(pa + 0x10, 0xffffffffu);
    im.m[pa + 0x15 - BASE] = 1;
    im.m[pa + 0x16 - BASE] = 1;
    const uint64_t name = im.alloc(8);
    std::memcpy(&im.m[name - BASE], "ab", 3);
    const uint64_t sub = im.alloc(0x20);
    im.putf(sub + 0x10, -2.0f);
    const uint64_t items = im.alloc(0x30);
    im.put64(items + 0, name);
    im.put64(items + 8, sub);
    im.put32(items + 0x10, 1);
    im.put32(items + 0x14, 0x18);
    im.put32(items + 0x28, 0);
    im.put32(items + 0x2c, 7);
    HlB2P14Mem mem{read_image, &im};
    HlB2P14Out out;
    CHECK(hl_b2p14_range(&mem, &p, items, 1, 0x30, 4, &out) == kAnswered);
    CHECK(out.total == 1 && out.emitted == 1 && out.emit[0].index == 0);
    const uint8_t* r = out.emit[0].rec;
    uint64_t v64;
    std::memcpy(&v64, r + 0, 8);
    CHECK(v64 == items);
    std::memcpy(&v64, r + 8, 8);
    CHECK(v64 == name);
    std::memcpy(&v64, r + 0x10, 8);
    CHECK(v64 == 2);   // strlen("ab")
    std::memcpy(&v64, r + 0x18, 8);
    CHECK(v64 == sub);
    uint32_t v32;
    std::memcpy(&v32, r + 0x20, 4);
    CHECK(v32 == 0);
    std::memcpy(&v32, r + 0x24, 4);
    CHECK(v32 == 7);
    CHECK(r[0x28] == 1 && r[0x29] == 1);

    // a type 2 item that passes the id filter: the guest's fatal path, declined
    im.put32(items + 0x28, 2);
    CHECK(hl_b2p14_range(&mem, &p, items, 1, 0x30, 4, &out) == kDeclined);
    // the same item filtered out by the id: no fatal path, nothing matched
    im.put32(items + 0x28, 2);
    im.put32(pa + 0x10, 3);
    p.id = 3;
    CHECK(hl_b2p14_range(&mem, &p, items, 1, 0x30, 4, &out) == kAnswered && out.total == 0 && out.emitted == 0);
    // a bad float that the walk uses declines
    im.put32(items + 0x28, 0);
    im.putf(sub + 0x10, f32(0x7fc00000u));
    p.id = -1;
    CHECK(hl_b2p14_range(&mem, &p, items, 1, 0x30, 4, &out) == kDeclined);
    // capacity 0: the match is counted but not stored
    im.putf(sub + 0x10, -2.0f);
    CHECK(hl_b2p14_range(&mem, &p, items, 1, 0x30, 0, &out) == kAnswered && out.total == 1 && out.emitted == 0);
    // no items: the result is 0, nothing stored
    CHECK(hl_b2p14_range(&mem, &p, items, 0, 0x30, 4, &out) == kAnswered && out.total == 0 && out.emitted == 0);
    // regression (integrator's replay, 1993 mismatching calls): a sub-record that does not match takes no place and is not counted
    {
        const uint64_t arr = im.alloc(0x60);
        im.putf(arr + 0x10, -1.0f);
        im.putf(arr + 0x18 + 0x10, -2.0f);
        im.putf(arr + 0x30 + 0x10, -1.0f);
        im.put64(items + 8, arr);
        im.put32(items + 0x10, 3);
        im.put32(items + 0x14, 0x18);
        im.put32(items + 0x28, 0);
        im.put32(pa + 0x10, 0xffffffffu);
        p.id = -1;
        // sub-records -1, -2, -1 with only the -2 flag set: one match, at index 0, result 1
        CHECK(hl_b2p14_range(&mem, &p, items, 1, 0x30, 4, &out) == kAnswered);
        CHECK(out.total == 1 && out.emitted == 1 && out.emit[0].index == 0);
        uint64_t sa;
        std::memcpy(&sa, out.emit[0].rec + 0x18, 8);
        CHECK(sa == arr + 0x18);
        // two items of that shape: the second item's match takes place 1
        const uint64_t items2 = im.alloc(0x60);
        std::memcpy(&im.m[items2 - BASE], &im.m[items - BASE], 0x30);
        std::memcpy(&im.m[items2 + 0x30 - BASE], &im.m[items - BASE], 0x30);
        CHECK(hl_b2p14_range(&mem, &p, items2, 2, 0x30, 8, &out) == kAnswered);
        CHECK(out.total == 2 && out.emitted == 2 && out.emit[0].index == 0 && out.emit[1].index == 1);
        // matches at sub-records 0 and 2 around a miss, capacity 1: both counted (2), the first stored at index 0
        im.putf(arr + 0x10, -2.0f);
        im.putf(arr + 0x18 + 0x10, -1.0f);
        im.putf(arr + 0x30 + 0x10, -2.0f);
        CHECK(hl_b2p14_range(&mem, &p, items, 1, 0x30, 1, &out) == kAnswered);
        CHECK(out.total == 2 && out.emitted == 1 && out.emit[0].index == 0);
    }
    std::printf("range hand cases: ok\n");
}

}   // namespace

int main() {
    test_cursor_hand();
    test_cursor();
    test_range_hand();
    test_range();
    std::printf("range_kernels_test: all checks passed\n");
    return 0;
}
