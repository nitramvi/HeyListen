// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the kernels of NATIVE batch 2 packet P06 (hl/p06/*.h) with no game, over a fake guest memory.
// The references are written here from the headers' descriptions in a different shape (byte-tracked writes for the record copy,
// plain float operations in the guest's order with std::fmaf for the shape query). The replay check of the translated functions
// (host/hl_p06.c under the generic module) is the proof against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

#include "hl/p06/Clone.h"
#include "hl/p06/Extent.h"
#include "hl/p06/Uniform.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::p06;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x243f6a8885a308d3ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

int g_dbg = 0;
constexpr uint64_t kBase = 0x80000000ull, kSize = 1u << 20;
struct Mem {
    std::vector<uint8_t> b = std::vector<uint8_t>(kSize, 0);
    uint8_t* at(uint64_t g) {
        if (!(g >= kBase && g + 16 <= kBase + kSize)) { std::fprintf(stderr, "bad address %llx\n", (unsigned long long)g); if (g_dbg < 0) std::abort(); std::fprintf(stderr, "case %d\n", g_dbg); std::exit(1); }
        return &b[g - kBase];
    }
    template <class T> T rd(uint64_t g) { T v; std::memcpy(&v, at(g), sizeof v); return v; }
    template <class T> void wr(uint64_t g, T v) { std::memcpy(at(g), &v, sizeof v); }
};

// ------------------------------------------------------------------------------------------------ 0x80561a20
// reference: sequential writes into a tracked buffer: the zero pattern slot by slot, then the field copies
struct Tracked {
    uint8_t v[0x404 + 8] = {};
    bool w[0x404 + 8] = {};
    void put(uint32_t o, const void* p, uint32_t n) { std::memcpy(v + o, p, n); for (uint32_t i = 0; i < n; i++) w[o + i] = true; }
    void zero(uint32_t o, uint32_t n) { std::memset(v + o, 0, n); for (uint32_t i = 0; i < n; i++) w[o + i] = true; }
};
void clone_ref(const uint8_t* s, uint64_t dg, uint64_t vt, Tracked& t) {
    t.put(0, &vt, 8);
    t.zero(8, 0x41);                                   // 8..0x48
    for (int k = 1; k < 8; k++) t.zero(0x48 * k + 8, 0x41);
    t.zero(0x248, 0x2d);
    uint32_t seven = 7;
    t.put(0x248, &seven, 4);
    t.zero(0x278, 4);
    for (int i = 0; i < 8; i++) t.zero(0x280 + 0x30 * i, 0x2d);
    int32_t m1 = -1;
    t.put(0x400, &m1, 4);
    for (int k = 0; k < 8; k++) {
        const uint32_t b = 0x48 * k;
        const uint8_t flag = s[b + 0x20];
        t.put(b + 0x20, &flag, 1);
        t.put(b + 0x1c, s + b + 0x1c, 4);
        t.put(b + 0x10, s + b + 0x10, 12);
        const bool inl = k == 0 ? flag == 1 : (flag & 1);
        if (inl) {
            uint32_t n; std::memcpy(&n, s + b + 0x14, 4);   // (+0x14, NOT +0x10: the integrator's replay found the first version wrong)
            const uint32_t len = ((n + 7) >> 3) + 1;
            t.put(b + 0x21, s + b + 0x21, len);
            const uint64_t p = dg + b + 0x21;
            t.put(b + 8, &p, 8);
        } else {
            t.put(b + 8, s + b + 8, 8);
        }
    }
    t.put(0x258, s + 0x258, 12);
    t.put(0x264, s + 0x264, 12);
    t.put(0x24c, s + 0x24c, 12);
    t.put(0x270, s + 0x270, 4);
    t.put(0x274, s + 0x274, 1);
    t.put(0x278, s + 0x278, 4);
    int32_t m; std::memcpy(&m, s + 0x400, 4);
    t.put(0x400, &m, 4);
    if (m < 0) return;
    for (int i = 0; i <= m; i++) {
        const uint32_t e = 0x280 + 0x30 * (i < 8 ? i : 0);
        t.put(e + 0x10, s + e + 0x10, 1);
        t.put(e, s + e, 8);
        if (s[e + 0x10] == 1) {
            t.put(e + 0x11, s + e + 0x11, 0x1c);
            const uint64_t p = dg + e + 0x11;
            t.put(e + 8, &p, 8);
        } else {
            t.put(e + 8, s + e + 8, 8);
        }
    }
}

void test_clone() {
    int answered = 0, declined_len = 0;
    for (int it = 0; it < 20000; it++) {
        uint8_t src[0x420];
        for (auto& b : src) b = (uint8_t)rnd();
        for (int k = 0; k < 8; k++) {
            const uint32_t b = 0x48 * k;
            const uint32_t pick = rnd() % 5;
            const uint32_t nbits = pick == 0 ? 0 : pick == 1 ? rnd() % 9 : pick == 2 ? rnd() % 0x100 : pick == 3 ? 0xfffffff9u + rnd() % 7 : (rnd() % 8 == 0 ? 0x1000 + rnd() % 0x1000 : rnd() % 0x20);
            std::memcpy(src + b + 0x14, &nbits, 4);   // the length word; +0x10 stays random garbage
            src[b + 0x20] = (uint8_t)(rnd() % 4);
        }
        int32_t m = (int32_t)(rnd() % 14) - 3;
        std::memcpy(src + 0x400, &m, 4);
        for (int i = 0; i < 8; i++) src[0x280 + 0x30 * i + 0x10] = (uint8_t)(rnd() % 3);
        uint8_t img[0x404];
        std::memset(img, 0xcc, sizeof img);
        const uint64_t sg = 0x80010000ull, dg = 0x80020000ull + (rnd() & 0xff0), vt = 0x849d5118ull;
        const int why = clone_build(src, sg, dg, vt, img);
        // the reference's own length rule decides the decline
        bool too_long = false;
        for (int k = 0; k < 8; k++) {
            const uint32_t b = 0x48 * k;
            const bool inl = k == 0 ? src[b + 0x20] == 1 : (src[b + 0x20] & 1);
            uint32_t n; std::memcpy(&n, src + b + 0x14, 4);
            if (inl && ((n + 7) >> 3) + 1 > 0x28) too_long = true;
        }
        if (too_long) { CHECK(why == 2); declined_len++; continue; }
        CHECK(why == 0);
        Tracked t;
        clone_ref(src, dg, vt, t);
        bool mask[0x404] = {};
        for (unsigned r = 0; r < kCloneRunCount; r++) for (uint32_t i = 0; i < kCloneRuns[r].len; i++) mask[kCloneRuns[r].off + i] = true;
        for (uint32_t i = 0; i < 0x404; i++) {
            CHECK(mask[i] == t.w[i]);
            if (mask[i]) CHECK(img[i] == t.v[i]);
        }
        answered++;
    }
    CHECK(answered > 5000 && declined_len > 100);
    uint8_t src[0x420] = {}, img[0x404];
    CHECK(clone_build(src, 0x80010000, 0x80010000 + 0x300, 0, img) == 1);   // overlap
    CHECK(clone_build(src, 0x80010000, 0x80010000 - 0x404, 0, img) == 1);
    CHECK(clone_build(src, 0x80010000, 0x80010000 + 0x414, 0, img) == 0);
    {   // regression (integrator's replay, 2451 calls): the copied length comes from the bit count at +0x14, never +0x10
        uint8_t r[0x420] = {}, im[0x404];
        for (uint32_t i = 0; i < sizeof r; i++) r[i] = (uint8_t)(0x40 + i);
        const uint32_t base = 5 * 0x48, c10 = 0, c14 = 0x30;   // slot 5: inline flag set; length (0x30+7)/8+1 = 7 bytes
        r[base + 0x20] = 1;
        std::memcpy(r + base + 0x10, &c10, 4); std::memcpy(r + base + 0x14, &c14, 4);
        const int32_t m1 = -1; std::memcpy(r + 0x400, &m1, 4);
        CHECK(clone_build(r, 0x80010000, 0x80020000, 0, im) == 0);
        CHECK(std::memcmp(im + base + 0x21, r + base + 0x21, 7) == 0);
        std::memset(r + base + 0x10, 0, 4);
        const uint32_t big = 0xffffffffu; std::memcpy(r + base + 0x10, &big, 4);   // +0x10 huge must not decline or lengthen
        CHECK(clone_build(r, 0x80010000, 0x80020000, 0, im) == 0);
        std::memcpy(r + base + 0x14, &big, 4);   // +0x14 near 2^32: wraps to one byte
        CHECK(clone_build(r, 0x80010000, 0x80020000, 0, im) == 0 && im[base + 0x21] == r[base + 0x21]);
        const uint32_t huge = 0x1000; std::memcpy(r + base + 0x14, &huge, 4);   // +0x14 long: declined before any store
        CHECK(clone_build(r, 0x80010000, 0x80020000, 0, im) == 2);
    }
    std::printf("clone: %d answered, %d declined for length\n", answered, declined_len);
}

// ------------------------------------------------------------------------------------------------ 0x80364ee0
struct UEnv {
    Mem* m;
    std::vector<std::pair<uint64_t, std::vector<uint8_t>>> stores;   // in order
    std::vector<std::pair<uint64_t, uint32_t>> zeroed;
};
uint8_t* u_ptr(void* u, uint64_t g) { return static_cast<UEnv*>(u)->m->at(g); }
void u_store(void* u, uint64_t g, const void* p, uint32_t n) {
    UEnv* e = static_cast<UEnv*>(u);
    e->stores.push_back({g, std::vector<uint8_t>((const uint8_t*)p, (const uint8_t*)p + n)});
    std::memcpy(e->m->at(g), p, n);
}
void u_zero(void* u, uint64_t g, uint32_t n) {
    UEnv* e = static_cast<UEnv*>(u);
    e->zeroed.push_back({g, n});
    CHECK(g + n <= kBase + kSize);
    std::memset(e->m->at(g), 0, n);
}

void test_uniform() {
    int answered = 0, declined = 0;
    for (int it = 0; it < 300; it++) {
        Mem m;
        UEnv env{&m, {}, {}};
        const UniformAddrs ad{0x80000100, 0x80000200, 0x80000300, 0x80000308};
        // globals: handle root -> pointer -> owner whose +8 starts the handles
        const uint64_t owner = 0x80001000, handles = owner + 8, root_cell = 0x80000110;
        m.wr<uint64_t>(ad.handle_root, root_cell);
        m.wr<uint64_t>(root_cell, owner);
        for (int j = 0; j < 64; j++) m.wr<uint64_t>(handles + 8 * j, 0x1111000000000000ull + j * 0x10001 + rnd());
        for (int j = 0; j < 44; j++) m.wr<int32_t>(ad.index_table + 4 * j, (int32_t)(rnd() % 60));
        const uint64_t method = 0x83e00100ull;
        m.wr<uint64_t>(ad.impl_slot, method);
        const uint64_t table = 0x80000400, block_src = 0x80000500;
        m.wr<uint64_t>(ad.block_slot, block_src);
        for (int j = 0; j < 0x30; j++) m.at(block_src)[j] = (uint8_t)rnd();
        const uint64_t self = 0x80010000;
        const int nBig = (int)(rnd() % 4), nSmall = (int)(rnd() % 4), nTiny = (int)(rnd() % 4);
        const uint64_t bigs = 0x80020000, smalls = 0x80030000, tinies = 0x80034000, arenaLink = 0x80040000, arenaMid = 0x80040100, arenaBase = 0x80040400,
                       layouts = 0x80050000, owners = 0x80051000, vtbl = 0x80052000;
        m.wr<int32_t>(self + 0x10, nBig); m.wr<int32_t>(self + 0x590, nSmall); m.wr<int32_t>(self + 0x448, nTiny);
        m.wr<uint64_t>(self + 0x18, bigs); m.wr<uint64_t>(self + 0x598, smalls); m.wr<uint64_t>(self + 0x450, tinies);
        m.wr<uint8_t>(self + 8, (uint8_t)rnd());
        m.wr<uint64_t>(self + 0x5e8, (rnd() & 1) ? 0x80060000ull : 0);
        for (uint32_t o = 0x180; o < 0x440; o++) m.wr<uint8_t>(self + o, (uint8_t)rnd());
        for (uint32_t o = 0x520; o < 0x530; o++) m.wr<uint8_t>(self + o, 0x77);
        m.wr<uint64_t>(arenaLink + 0x10, arenaMid);
        m.wr<uint64_t>(arenaMid + 0x100, arenaBase);
        m.wr<uint64_t>(vtbl + 0x28, method);
        m.wr<uint64_t>(table, vtbl);
        // layout offsets (the destination's sub-blocks); site 5 overlaps site 4 on purpose
        m.wr<uint32_t>(layouts + 0xac, 0x10); m.wr<uint32_t>(layouts + 0xc4, 0x20); m.wr<uint32_t>(layouts + 0x100, 0x400); m.wr<uint32_t>(layouts + 0xe8, 0x3c0);
        m.wr<uint64_t>(owners, layouts);
        for (int i = 0; i < nBig; i++) {
            const uint64_t r = bigs + 0x480ull * i;
            m.wr<uint64_t>(r + 0x3e0, vtbl);   // the embedded object's method table pointer sits at its first word
            m.wr<uint64_t>(r + 0x3f0, owners);
            m.wr<uint64_t>(r + 0x400, 0x10000ull * i);
            m.wr<uint64_t>(r + 0x418, arenaLink);
            m.wr<uint32_t>(r + 0x420, rnd() % 300);
            m.wr<uint16_t>(r + 0x428, (uint16_t)(rnd() % 4));
            m.wr<uint8_t>(r + 0x42a, (uint8_t)rnd());
            m.wr<uint8_t>(r + 0x46a, (uint8_t)rnd());
        }
        for (int i = 0; i < nSmall; i++) {
            const uint64_t r = smalls + 0xc8ull * i;
            m.wr<uint64_t>(r, vtbl);
            m.wr<uint64_t>(r + 0x20, 0x1000ull * i);
            m.wr<uint64_t>(r + 0x38, (rnd() & 3) ? arenaLink : 0);
            m.wr<uint32_t>(r + 0x40, rnd() % 300);
            m.wr<uint16_t>(r + 0x48, (uint16_t)(rnd() % 4));
            m.wr<uint8_t>(r + 0x4a, (uint8_t)rnd());
        }
        const int idx = (rnd() % 5 == 0) ? -1 : (int)(rnd() % 40);
        Mem before = m;
        const int bad = (int)(rnd() % 4);   // 0: all good, 1: a wrong method, 2: a negative count, 3: all good
        if (bad == 1 && nBig > 0) m.wr<uint64_t>(vtbl + 0x28, method + 4);
        if (bad == 2) m.wr<int32_t>(self + 0x448, -1);
        before = m;
        const Env e{&env, u_ptr, u_store, u_zero};
        const UniformWhy why = uniform_reset(e, ad, self, idx);
        if ((bad == 1 && nBig > 0 && idx != -1) || (bad == 2 && idx != -1)) {
            CHECK(why != UniformWhy::ok);
            CHECK(env.stores.empty() && env.zeroed.empty());
            CHECK(m.b == before.b);
            declined++;
            continue;
        }
        CHECK(why == UniformWhy::ok);
        answered++;
        // expected final bytes, built independently
        Mem x = before;
        x.wr<uint8_t>(self + 0xa, 0); x.wr<uint16_t>(self + 0xc, 0); x.wr<uint64_t>(self + 0x520, 0); x.wr<uint64_t>(self + 0x528, 0);
        for (int j = 0; j < 44; j++) {
            const int32_t at = before.rd<int32_t>(ad.index_table + 4 * j);
            x.wr<uint64_t>(self + 0x20 + 8 * j, before.rd<uint64_t>(handles + 8 * (int64_t)at));
            x.wr<uint8_t>(self + 0x188 + 16 * j, (uint8_t)(before.rd<uint8_t>(self + 0x188 + 16 * j) | 1));
            x.wr<uint64_t>(self + 0x180 + 16 * j, 0);
        }
        if (before.rd<uint64_t>(self + 0x5e8)) std::memset(x.at(0x80060000), 0, 0xa8);
        x.wr<uint8_t>(self + 0xe, 0xff);
        if (idx != -1) {
            float oh[4] = {0, 0, 0, 0};
            oh[before.rd<uint8_t>(self + 8) & 3] = 1.0f;
            for (int i = 0; i < nBig; i++) {
                const uint64_t r = bigs + 0x480ull * i;
                const uint32_t off = before.rd<uint32_t>(r + 0x420), aligned = (off + 255) & ~255u;
                const uint32_t scale = (uint32_t)(idx & 15) * before.rd<uint16_t>(r + 0x428);
                const uint64_t dest = before.rd<uint64_t>(r + 0x400) + (uint64_t)aligned * scale + arenaBase;
                x.wr<uint8_t>(r + 0x42a, (uint8_t)((before.rd<uint8_t>(r + 0x42a) & 15) | (idx << 4)));
                x.wr<uint8_t>(r + 0x46a, (uint8_t)(before.rd<uint8_t>(r + 0x46a) & 0xfe));
                x.wr<uint64_t>(r + 0x3f8, dest);
                x.wr<uint64_t>(dest + 0x10, ((uint64_t)i << 32) + before.rd<uint8_t>(self + 8));
                std::memcpy(x.at(dest + 0x20), oh, 16);
                uint8_t blk[0x60] = {};
                auto put64 = [&](int o, uint64_t v) { std::memcpy(blk + o, &v, 8); };
                put64(0, 0x100000001ull); put64(0x10, 0x100000000ull); put64(0x18, 1);
                { uint32_t one = 1; std::memcpy(blk + 0x18, &one, 4); std::memset(blk + 0x1c, 0, 0x1c); }
                put64(0x38, 0x3dcccccdull); put64(0x40, 0x3f8000003f800000ull); put64(0x48, 0x100000001ull); put64(0x50, 0x3f800000461c4000ull); put64(0x58, 0x3f800000447a0000ull);
                std::memcpy(x.at(dest + 0x400), blk, 0x60);
                uint8_t big[0x160] = {};
                std::memcpy(big + 0x10, before.at(block_src), 0x30);
                for (int o = 0x40; o < 0x150; o += 0x10) { uint64_t one = 0x3f80000000000000ull; std::memcpy(big + o + 8, &one, 8); }
                std::memcpy(x.at(dest + 0x3c0), big, 0x160);
            }
            for (int i = 0; i < nSmall; i++) {
                const uint64_t r = smalls + 0xc8ull * i;
                x.wr<uint64_t>(r + 0x88, 0xffffffffull);
                x.wr<uint8_t>(r + 0x4a, (uint8_t)((before.rd<uint8_t>(r + 0x4a) & 15) | (idx << 4)));
                uint64_t dest = 0;
                if (before.rd<uint64_t>(r + 0x38)) {
                    const uint32_t off = before.rd<uint32_t>(r + 0x40), aligned = (off + 255) & ~255u;
                    dest = before.rd<uint64_t>(r + 0x20) + (uint64_t)aligned * ((uint32_t)(idx & 15) * before.rd<uint16_t>(r + 0x48)) + arenaBase;
                }
                x.wr<uint64_t>(r + 0x18, dest);
                x.wr<uint32_t>(r + 0xc0, 0);
            }
            for (int i = 0; i < nTiny; i++) { x.wr<uint8_t>(tinies + 0x18 * i + 0x10, (uint8_t)idx); x.wr<uint8_t>(tinies + 0x18 * i + 0x11, 0); }
        }
        // site 4 and 5 of different records can overlap in the arena: the expected image applies them in the guest's order, as above
        CHECK(m.b == x.b);
    }
    CHECK(answered > 100 && declined > 20);
    std::printf("uniform: %d answered, %d declined\n", answered, declined);
}

// ------------------------------------------------------------------------------------------------ 0x803a70c0
constexpr uint64_t FN_SLOT0 = 0x83e10000, FN_BBOX = 0x83e10010, FN_PREP = 0x83e10020, FN_CHILD = 0x83e10030, FN_SELF = 0x83e10040, FN_KIND = 0x83e10050,
                   FN_KIND_A = 0x83e10060, FN_KIND_C = 0x83e10070, FN_KIND_B = 0x83e10080;
struct XEnv {
    Mem* m;
    uint64_t record = 0;      // what method 0 returns
    int code = 0;             // what the kind method returns
    float box[6] = {};        // what the bounding-box method writes
    float child_centre[3] = {};
    const ExtentAddrs* ad = nullptr;
    int calls = 0;
};
uint8_t* x_ptr(void* u, uint64_t g) { return static_cast<XEnv*>(u)->m->at(g); }
uint64_t x_call(void* u, uint64_t fn, const uint64_t* a, unsigned n, float s0, float* s0_out);
ExtentEnv x_env(XEnv& x) { return ExtentEnv{&x, x_ptr, x_call}; }
uint64_t x_call(void* u, uint64_t fn, const uint64_t* a, unsigned n, float s0, float* s0_out) {
    XEnv* x = static_cast<XEnv*>(u);
    x->calls++;
    (void)n;
    switch (fn) {
    case FN_SLOT0: return x->record;
    case FN_KIND: return (uint64_t)(uint32_t)x->code;
    case FN_PREP: return 0;
    case FN_BBOX: std::memcpy(x->m->at(a[1]), x->box, sizeof x->box); return 0;
    case FN_CHILD: std::memcpy(x->m->at(a[0]), x->child_centre, 12); return 0;
    case FN_SELF: {   // the recursion: the child's own query (always a plain box here)
        ExtentResult r{};
        const ExtentEnv e = x_env(*x);
        const uint64_t save_rec = x->record;
        const int save_code = x->code;
        x->code = 99;   // the default kind: prepare + bounding box
        const ExtentWhy w = extent_query(e, *x->ad, a[1], a[2], a[3], s0, 0x800f0000, r);
        x->record = save_rec; x->code = save_code;
        CHECK(w == ExtentWhy::ok);
        std::memcpy(x->m->at(a[0]), &r.out, 4);
        if (s0_out) *s0_out = r.ret;
        return 0;
    }
    }
    CHECK(!"unknown guest function");
    return 0;
}

float fma_(float a, float b, float c) { return std::fmaf(a, b, c); }   // a*b + c, one rounding (the guest's FMADD)
float clampr(float h, float lo) { h = h < lo ? lo : h; h = h > 2000.0f ? 2000.0f : h; return (std::fabs(h) < INFINITY) ? h : 1.0f; }

void test_extent() {
    Mem m;
    XEnv x{&m};
    ExtentAddrs ad{};
    // pointer slots -> objects
    uint64_t cell = 0x80000800;
    auto slot = [&](uint64_t slot_addr, uint64_t value) { m.wr<uint64_t>(slot_addr, value); };
    ad.kind_fn_slot[0] = 0x80000010; ad.kind_fn_slot[1] = 0x80000018; ad.kind_fn_slot[2] = 0x80000020;
    slot(ad.kind_fn_slot[0], FN_KIND_A); slot(ad.kind_fn_slot[1], FN_KIND_C); slot(ad.kind_fn_slot[2], FN_KIND_B);
    ad.kind_a_slot0 = 0x80000028; slot(ad.kind_a_slot0, 0x83e1ffff);
    KeyPair* keys[5] = {&ad.key_a, &ad.key_zero, &ad.key_one, &ad.key_four, &ad.key_compound};
    for (int i = 0; i < 5; i++) {
        keys[i]->guard_slot = 0x80000100 + 0x20 * i; keys[i]->key_slot = 0x80000108 + 0x20 * i;
        slot(keys[i]->guard_slot, cell); m.wr<uint8_t>(cell, 1); cell += 8;
        slot(keys[i]->key_slot, cell); cell += 8;
    }
    ad.bbox_arg_slot = 0x80000200; slot(ad.bbox_arg_slot, 0x80000abc);
    ad.settings_slot = 0x80000208; slot(ad.settings_slot, 0x80000210); m.wr<uint64_t>(0x80000210, 0);   // no settings object
    ad.floor_default = 0x80000218; m.wr<float>(ad.floor_default, 0.25f);
    ad.tiny_threshold = 0x8000021c; m.wr<float>(ad.tiny_threshold, 1e-6f);
    ad.prepare_fn = FN_PREP; ad.child_fn = FN_CHILD; ad.self_fn = FN_SELF;
    x.ad = &ad;
    const uint64_t shape = 0x80001000, vtbl = 0x80001100, rec = 0x80002000, ref = 0x80003000, xf = 0x80004000;
    m.wr<uint64_t>(shape, vtbl);
    m.wr<uint64_t>(vtbl + 0, FN_SLOT0); m.wr<uint64_t>(vtbl + 0x10, FN_KIND); m.wr<uint64_t>(vtbl + 0x78, FN_BBOX);
    x.record = rec;
    int answered[8] = {};
    for (int it = 0; it < 20000; it++) {
        for (int j = 0; j < 12; j++) m.wr<float>(xf + 4 * j, frnd(-2, 2));
        m.wr<float>(ref + 4, frnd(-3, 3));
        for (int j = 0; j < 0x20; j++) m.wr<float>(rec + 4 * j, frnd(-2, 2));
        m.wr<float>(rec + 0x10, frnd(0.1f, 3));
        for (int j = 0; j < 3; j++) { x.box[j] = frnd(-5, 0); x.box[3 + j] = frnd(0, 5); }
        const float d = frnd(-4, 4);
        const int kind = (int)(rnd() % 6);
        g_dbg = kind;   // 0 default, 1 box A, 2 zero, 3 one, 4 four
        x.code = kind == 0 ? 99 : kind == 1 ? 3 : kind == 2 ? 0 : kind == 3 ? 1 : 4;
        if (kind == 0) m.wr<uint64_t>(vtbl + 0x10, FN_KIND_B);
        else if (kind == 5) m.wr<uint64_t>(vtbl + 0x10, FN_KIND_A);
        else m.wr<uint64_t>(vtbl + 0x10, FN_KIND);
        const bool is_a = kind == 1 || kind == 5;
        if (is_a) m.wr<uint64_t>(vtbl + 0, FN_SLOT0);   // slot 0 differs from kind_a_slot0 -> the record call (returns shape's record)
        ExtentResult res{};
        // box A: slot 0 call returns `rec` used as a shape: its vtable must answer the bounding box
        if (is_a) { m.wr<uint64_t>(rec, vtbl); }
        const ExtentWhy why = extent_query(x_env(x), ad, shape, ref, xf, d, 0x800e0000, res);
        if (is_a) { for (int j = 0; j < 0x20; j++) m.wr<float>(rec + 4 * j, 0); }
        if (why != ExtentWhy::ok) continue;
        // references
        auto fl = [&](uint64_t a) { return m.rd<float>(a); };
        float out_s9 = 0, ret = 0;
        auto box = [&]() {
            const float ey = x.box[4] - x.box[1], ez = x.box[5] - x.box[2], ex = x.box[3] - x.box[0];
            float s = ex * std::fabs(fl(xf + 0x10));
            s = fma_(std::fabs(fl(xf + 0x14)), ey, s);
            return fma_(std::fabs(fl(xf + 0x18)), ez, s);
        };
        if (kind == 0 || kind == 1 || kind == 5) {
            const float a = box();
            const float half = fma_(a, -0.5f, fl(ref + 4));
            out_s9 = d - half;
            ret = out_s9 / a;
            if (kind == 0) ret = a > 0 ? ret : 0.0f;
        } else if (kind == 2) {
            const float h = clampr(fl(rec + 0x10) * fl(rec + 0xcc), 0.25f);
            out_s9 = (h - fl(ref + 4)) + d;
            ret = out_s9 / (h + h);
        } else if (kind == 3) {
            const float k = fl(rec + 0x10), n0 = fl(xf + 0x10), n1 = fl(xf + 0x14), n2 = fl(xf + 0x18), n3 = fl(xf + 0x1c);
            float u = n0 * fl(rec + 0xc0);
            u = fma_(n1, fl(rec + 0xc4), u);
            u = fma_(n2, fl(rec + 0xc8), u);
            const float t0 = fl(rec + 0xcc) * n0;
            const float p = fma_(u, k, n3);
            float v = fma_(fl(rec + 0xd0), n1, t0);
            v = fma_(fl(rec + 0xd4), n2, v);
            const float q = fma_(v, k, n3);
            const float depth = fl(rec + 0xd8) * k;
            float lo = p < q ? p : q, hi = p > q ? p : q;
            const float w = clampr(depth, 0.25f);
            lo = lo - w;
            hi = hi - lo;
            out_s9 = d - lo;
            const float len = hi + w;
            ret = len > 0 ? out_s9 / len : 0.0f;
        } else {
            answered[4]++;   // four: no independent reference here (see the notes); it must answer for ordinary values, with out and ret not negative
            CHECK(res.out >= 0 && res.ret >= 0);
            continue;
        }
        if (out_s9 < 0) out_s9 = 0;
        if (ret < 0) ret = 0;
        uint32_t b1, b2, b3, b4;
        std::memcpy(&b1, &res.out, 4); std::memcpy(&b2, &out_s9, 4); std::memcpy(&b3, &res.ret, 4); std::memcpy(&b4, &ret, 4);
        CHECK(b1 == b2);
        CHECK(b3 == b4);
        answered[kind]++;
    }
    for (int k = 0; k < 4; k++) CHECK(answered[k] > 500);
    CHECK(answered[5] > 500);
    CHECK(answered[4] > 100);
    // a clear guard byte declines
    {
        m.wr<uint64_t>(vtbl + 0x10, FN_KIND_A);
        m.wr<uint8_t>(m.rd<uint64_t>(ad.key_a.guard_slot), 0);
        ExtentResult res{};
        CHECK(extent_query(x_env(x), ad, shape, ref, xf, 1.0f, 0x800e0000, res) == ExtentWhy::guard_byte);
        m.wr<uint8_t>(m.rd<uint64_t>(ad.key_a.guard_slot), 1);
    }
    // a NaN input declines
    {
        ExtentResult res{};
        CHECK(extent_query(x_env(x), ad, shape, ref, xf, NAN, 0x800e0000, res) == ExtentWhy::value);
    }
    std::printf("extent: default %d, box-A %d, zero %d, one %d, box-A(via record) %d answered\n", answered[0], answered[1], answered[2], answered[3], answered[5]);
}

void test_compound() {
    Mem m;
    XEnv x{&m};
    ExtentAddrs ad{};
    uint64_t cell = 0x80000800;
    ad.kind_fn_slot[0] = 0x80000010; ad.kind_fn_slot[1] = 0x80000018; ad.kind_fn_slot[2] = 0x80000020;
    m.wr<uint64_t>(ad.kind_fn_slot[0], FN_KIND_A); m.wr<uint64_t>(ad.kind_fn_slot[1], FN_KIND_C); m.wr<uint64_t>(ad.kind_fn_slot[2], FN_KIND_B);
    ad.kind_a_slot0 = 0x80000028; m.wr<uint64_t>(ad.kind_a_slot0, 0x83e1ffff);
    KeyPair* keys[5] = {&ad.key_a, &ad.key_zero, &ad.key_one, &ad.key_four, &ad.key_compound};
    for (int i = 0; i < 5; i++) {
        keys[i]->guard_slot = 0x80000100 + 0x20 * i; keys[i]->key_slot = 0x80000108 + 0x20 * i;
        m.wr<uint64_t>(keys[i]->guard_slot, cell); m.wr<uint8_t>(cell, 1); cell += 8;
        m.wr<uint64_t>(keys[i]->key_slot, cell); cell += 8;
    }
    ad.bbox_arg_slot = 0x80000200; m.wr<uint64_t>(ad.bbox_arg_slot, 0x80000abc);
    ad.settings_slot = 0x80000208; m.wr<uint64_t>(ad.settings_slot, 0x80000210);
    ad.floor_default = 0x80000218; m.wr<float>(ad.floor_default, 0.25f);
    ad.tiny_threshold = 0x8000021c; m.wr<float>(ad.tiny_threshold, 1e-6f);
    ad.prepare_fn = FN_PREP; ad.child_fn = FN_CHILD; ad.self_fn = FN_SELF;
    x.ad = &ad;
    const uint64_t shape = 0x80001000, vtbl = 0x80001100, set = 0x80002000, table = 0x80003000, idxarr = 0x80003100, blk = 0x80003200 - 0x38,
                   children = 0x80004000, childvt = 0x80005000, ref = 0x80006000, xf = 0x80007000;
    m.wr<uint64_t>(shape, vtbl);
    m.wr<uint64_t>(vtbl + 0, FN_SLOT0); m.wr<uint64_t>(vtbl + 0x10, FN_KIND_C); m.wr<uint64_t>(vtbl + 0x78, FN_BBOX);
    x.record = set;
    m.wr<int32_t>(set + 0x198, 3);
    m.wr<uint32_t>(set + 0x80, 3);
    m.wr<uint64_t>(set + 0x190, table);
    m.wr<uint64_t>(set + 0x88, children);
    m.wr<uint64_t>(table + 8, idxarr);
    m.wr<uint64_t>(table + 0x18, blk);
    m.wr<uint64_t>(blk + 0x38, 0x100);   // self-relative: the placements start 0x100 bytes on
    const uint64_t pl = blk + 0x38 + 0x100;
    for (int c = 0; c < 3; c++) {
        m.wr<uint64_t>(children + 0x48ull * c, 0x80008000ull + 0x100 * c);
        m.wr<uint64_t>(0x80008000ull + 0x100 * c, childvt);
        m.wr<int32_t>(idxarr + 4 * c, c == 1 ? -1 : c);   // child 1 reuses child 0's placement
        float q[4] = {frnd(-1, 1), frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)};
        for (int j = 0; j < 4; j++) { m.wr<float>(pl + 64 * c + 4 * j, q[j]); m.wr<float>(pl + 64 * c + 0x10 + 4 * j, frnd(-3, 3)); }
    }
    m.wr<uint64_t>(childvt + 0, FN_SLOT0); m.wr<uint64_t>(childvt + 0x10, FN_KIND_B); m.wr<uint64_t>(childvt + 0x78, FN_BBOX);
    for (int j = 0; j < 12; j++) m.wr<float>(xf + 4 * j, frnd(-1, 1));
    m.wr<float>(ref + 4, 0.5f);
    for (int j = 0; j < 3; j++) { x.box[j] = -1 - j; x.box[3 + j] = 1 + j; }
    x.child_centre[0] = 0.5f; x.child_centre[1] = -0.25f; x.child_centre[2] = 1.5f;
    ExtentResult r{};
    CHECK(extent_query(x_env(x), ad, shape, ref, xf, 2.0f, 0x800e0000, r) == ExtentWhy::ok);
    CHECK(r.out >= 0 && r.ret >= 0);
    // the first child without a placement declines
    m.wr<int32_t>(idxarr, -1);
    CHECK(extent_query(x_env(x), ad, shape, ref, xf, 2.0f, 0x800e0000, r) == ExtentWhy::stale);
    m.wr<int32_t>(set + 0x198, 0);
    CHECK(extent_query(x_env(x), ad, shape, ref, xf, 2.0f, 0x800e0000, r) == ExtentWhy::count);
    std::printf("compound: ok (out %g ret %g)\n", r.out, r.ret);
}

}   // namespace

int main() {
    test_clone();
    test_uniform();
    test_extent();
    test_compound();
    std::puts("p06_test: all passed");
    return 0;
}
