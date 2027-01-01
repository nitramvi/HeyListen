// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the packet P01 kernels (hl/math/B2P01.h) with no game: a made-up guest memory, an independent scalar
// reference for each kernel written from the header's description (plain float / double operations in the order described), many
// random inputs, and the declines (NaN, subnormal under FZ, null pointers, overlapping outputs, the paths left translated). The
// translated code's replay check (host/hl_b2p01.c under host/hl_replay.c) is the proof against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/math/B2P01.h"
#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x9e3779b97f4a7c15ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }
// a float that is zero now and then (both signs), else a normal value
float pick(float lo, float hi) {
    const uint32_t r = rnd() % 16;
    if (r == 0) return 0.0f;
    if (r == 1) return -0.0f;
    return frnd(lo, hi);
}

constexpr uint64_t BASE = 0x80000000ull;
struct Mem {
    std::vector<uint8_t> b = std::vector<uint8_t>(1 << 20, 0);
    static const uint8_t* map(void* u, uint64_t a) { return static_cast<Mem*>(u)->b.data() + (a - BASE); }
    GuestMem gm() { GuestMem g; g.map = &Mem::map; g.user = this; return g; }
    template <class T> void put(uint64_t a, T v) { std::memcpy(b.data() + (a - BASE), &v, sizeof v); }
    template <class T> T get(uint64_t a) const { T v; std::memcpy(&v, b.data() + (a - BASE), sizeof v); return v; }
    void putf(uint64_t a, float v) { put<float>(a, v); }
};

uint32_t fb(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

// ---- octant ----
void test_octant() {
    int answered = 0, declined = 0;
    for (int it = 0; it < 60000; it++) {
        Mem m;
        const uint64_t obj = BASE + 0x1000, vec = BASE + 0x8000;
        const uint64_t table = BASE + 0x4000;
        m.put<int32_t>(obj + 0x38, (int32_t)(table - (obj + 0x38)));
        float r[3][4];
        for (auto& row : r) for (float& f : row) f = pick(-4.0f, 4.0f);
        float v[4];
        for (float& f : v) f = pick(-4.0f, 4.0f);
        for (int i = 0; i < 3; i++) std::memcpy(&m.b[obj + 0x38 + 0x48 + 16 * i - BASE], r[i], 16);
        std::memcpy(&m.b[vec - BASE], v, 16);
        for (int e = 0; e < 8; e++) for (int k = 0; k < 3; k++) m.put<uint32_t>(table + e * 12 + k * 4, rnd());
        if (it % 977 == 0) r[2][3] = m.get<float>(obj + 0x38 + 0x48 + 32 + 12), m.putf(obj + 0x38 + 0x48 + 32 + 12, std::nanf(""));
        const bool fz = rnd() & 1;
        GuestMem g = m.gm();
        OctantOut o;
        const int why = octant_lookup(g, obj, vec, fz, o);
        // the reference: all four lanes of the guest's registers
        float cols[3][4] = {{r[0][0], r[1][0], r[2][0], r[2][1]}, {r[0][1], r[1][1], r[2][1], r[2][3]}, {r[0][2], r[1][2], r[2][2], r[2][3]}};
        if (it % 977 == 0) cols[1][3] = cols[2][3] = std::nanf("");
        float s[4];
        bool ordinary_all = true;
        for (int l = 0; l < 4; l++) {
            const float a = cols[0][l] * v[0], b = cols[1][l] * v[1], c = cols[2][l] * v[2];
            s[l] = c + (a + b);
            if (std::isnan(s[l]) || std::isinf(s[l])) ordinary_all = false;
        }
        if (!ordinary_all) { CHECK(why == K_VALUE); declined++; continue; }
        if (why) { declined++; continue; }   // (a tiny or flushed intermediate: allowed to decline, never to answer wrongly)
        answered++;
        const int idx = (s[0] < 0 ? 1 : 0) | (s[1] < 0 ? 2 : 0) | (s[2] < 0 ? 4 : 0);
        for (int k = 0; k < 3; k++) CHECK(o.words[k] == m.get<uint32_t>(table + idx * 12 + k * 4));
        CHECK(o.words[3] == (0x3f000000u | (uint32_t)idx));
        CHECK(o.x0 == obj + 0x38);
    }
    CHECK(answered > 40000);
    std::printf("octant: %d answered, %d declined\n", answered, declined);
    // a subnormal input under FZ declines, a NaN declines
    Mem m;
    const uint64_t obj = BASE + 0x1000, vec = BASE + 0x8000;
    m.put<int32_t>(obj + 0x38, 0x3000);
    for (int i = 0; i < 12; i++) m.putf(obj + 0x38 + 0x48 + 4 * i, 1.0f);
    for (int i = 0; i < 4; i++) m.putf(vec + 4 * i, 1.0f);
    GuestMem g = m.gm();
    OctantOut o;
    CHECK(octant_lookup(g, obj, vec, true, o) == K_ANSWERED);
    m.putf(vec, f32(0x00000400u));
    g = m.gm();
    CHECK(octant_lookup(g, obj, vec, true, o) == K_VALUE);
    m.putf(vec, std::nanf(""));
    g = m.gm();
    CHECK(octant_lookup(g, obj, vec, false, o) == K_VALUE);
}

// ---- affine box ----
float ref_min(float a, float b) { return a < b ? a : b; }   // (the inputs are finite and not both zero of different sign in a way the test cares about: signed zeros are compared as equal by the guest too)
double outward(double d, bool is_min) {
    uint64_t u = bits(d);
    if (is_min) u += (d <= 0.0) ? 0x10000000ull : 0xfffffffff0000000ull;   // (a NaN never gets here)
    else u += (d >= 0.0) ? 0x10000000ull : 0xfffffffff0000000ull;
    return f64(u);
}
void test_box() {
    int answered = 0, declined = 0;
    for (int it = 0; it < 20000; it++) {
        Mem m;
        const uint64_t pts = BASE + 0x1000, mat = BASE + 0x6000, init = BASE + 0x7000, out = BASE + 0x8000;
        (void)out;
        const int n = it % 11 == 0 ? (it % 22 == 0 ? 0 : -3) : 1 + (int)(rnd() % 40);
        float lim[4];
        for (float& f : lim) f = frnd(1e5f, 1e6f);
        std::memcpy(&m.b[init - BASE], lim, 16);
        float mt[4 * 3 + 7];
        for (int i = 0; i < 12; i++) mt[i] = pick(-3.0f, 3.0f);
        for (int i = 12; i < 19; i++) mt[i] = frnd(-0.5f, 0.5f);
        // the layout: three rows (0, 0x10, 0x20) then +0x30 ... +0x48 (the floats after the rows)
        for (int i = 0; i < 12; i++) m.putf(mat + 4 * i, mt[i]);
        for (int i = 0; i < 7; i++) m.putf(mat + 0x30 + 4 * i, mt[12 + i]);
        std::vector<float> p(3 * (size_t)(n > 0 ? n : 0));
        for (float& f : p) f = pick(-50.0f, 50.0f);
        if (n > 0) std::memcpy(&m.b[pts - BASE], p.data(), p.size() * 4);
        GuestMem g = m.gm();
        uint32_t o32[8];
        const bool fz = rnd() & 1;
        const int why = affine_box(g, pts, n, mat, init, fz, o32);
        // the reference
        float lo[4], hi[4];
        for (int i = 0; i < 4; i++) { lo[i] = lim[i]; hi[i] = -lim[i]; }
        if (n > 0) {
            for (int i = 0; i < n; i++) {
                for (int l = 0; l < 4; l++) {
                    const float t = (mt[l] * p[3 * i] + mt[4 + l] * p[3 * i + 1]) + mt[8 + l] * p[3 * i + 2];
                    if (t < lo[l] || (t == 0.0f && lo[l] == 0.0f && std::signbit(t))) lo[l] = t;
                    if (t > hi[l] || (t == 0.0f && hi[l] == 0.0f && !std::signbit(t))) hi[l] = t;
                }
            }
        }
        if (why) { declined++; CHECK(why == K_VALUE); continue; }
        answered++;
        if (n <= 0) {
            for (int l = 0; l < 4; l++) { CHECK(o32[l] == fb(lim[l])); CHECK(o32[4 + l] == fb(-lim[l])); }
            continue;
        }
        const float* ex = &mt[12];
        const double off[4] = {(double)ex[0] + (double)ex[4], (double)ex[1] + (double)ex[5], (double)ex[2] + (double)ex[6],
                               (double)ex[3] + (double)ex[6]};
        for (int l = 0; l < 4; l++) {
            const float emin = (float)outward(off[l] + (double)lo[l], true);
            const float emax = (float)outward(off[l] + (double)hi[l], false);
            CHECK(o32[l] == fb(emin));
            CHECK(o32[4 + l] == fb(emax));
        }
    }
    CHECK(answered > 10000);
    {   // a NaN point, a subnormal matrix float under FZ, an overflowing sum: declined
        Mem m;
        const uint64_t pts = BASE + 0x1000, mat = BASE + 0x6000, init = BASE + 0x7000;
        for (int i = 0; i < 4; i++) m.putf(init + 4 * i, 1e6f);
        for (int i = 0; i < 12; i++) m.putf(mat + 4 * i, i % 5 == 0 ? 1.0f : 0.0f);
        for (int i = 0; i < 7; i++) m.putf(mat + 0x30 + 4 * i, 0.25f);
        for (int i = 0; i < 6; i++) m.putf(pts + 4 * i, (float)i);
        uint32_t o32[8];
        GuestMem g = m.gm();
        CHECK(affine_box(g, pts, 2, mat, init, true, o32) == K_ANSWERED);
        m.putf(pts + 8, std::nanf(""));
        g = m.gm();
        CHECK(affine_box(g, pts, 2, mat, init, false, o32) == K_VALUE);
        m.putf(pts + 8, 1.0f);
        m.putf(mat + 0x38, f32(0x00000100u));
        g = m.gm();
        CHECK(affine_box(g, pts, 2, mat, init, true, o32) == K_VALUE);
        m.putf(mat + 0x38, 0.25f);
        m.putf(pts + 4, 3.0e38f);
        m.putf(mat + 4, 3.0e38f);
        g = m.gm();
        CHECK(affine_box(g, pts, 2, mat, init, false, o32) == K_VALUE);
    }
    std::printf("box: %d answered, %d declined\n", answered, declined);
    (void)ref_min;
}

// ---- pair ----
void test_pair() {
    int answered = 0;
    for (int it = 0; it < 30000; it++) {
        Mem m;
        PairArgs a{};
        a.rec = BASE + 0x100;
        a.world = BASE + 0x1000;
        a.obj_a = BASE + 0x1100;
        a.obj_b = BASE + 0x1180;
        a.pair_a = BASE + 0x1200;
        a.pair_b = (it & 4) ? a.obj_b : BASE + 0x1280;
        a.info = BASE + 0x1300;
        a.owner = BASE + 0x1400;
        a.vtable_slot = BASE + 0x1500;
        a.perm_table = BASE + 0x1600;
        a.fz = rnd() & 1;
        const bool bit5 = it & 1;
        const uint64_t w1 = BASE + 0x2000, shape = BASE + 0x2100, tab = BASE + 0x3000;
        const uint64_t body_a = BASE + 0x4000, body_b = (it & 4) ? BASE + 0x5400 : BASE + 0x4200, sa = BASE + 0x5000, sb = BASE + 0x5200, ra = BASE + 0x5400, rb = BASE + 0x5600;
        m.put<uint64_t>(a.vtable_slot, 0x84000000ull + 16 * (rnd() % 64));
        m.put<uint16_t>(a.info + 0xa, (uint16_t)((rnd() & 0xffdf) | (bit5 ? 0x20 : 0)));
        m.put<uint8_t>(a.info + 0xe, (uint8_t)rnd());
        m.put<uint8_t>(a.info + 0x3e, (uint8_t)rnd());
        m.put<uint64_t>(a.world, BASE + 0x2800);
        m.put<uint64_t>(a.world + 8, w1);
        m.put<uint64_t>(a.world + 0x18, ((uint64_t)rnd() << 32) | rnd());
        m.put<uint64_t>(w1 + 8, shape);
        m.put<uint64_t>(BASE + 0x2800 + 0x10, tab);
        m.put<uint64_t>(a.obj_a, body_a);
        if (it & 4) m.put<uint64_t>(a.obj_b + 8, rb);   // (the second body is the first point record: obj_b is pair_b)
        else m.put<uint64_t>(a.obj_b, body_b);
        m.put<uint16_t>(body_a + 0x94, (uint16_t)rnd());
        m.put<uint16_t>(body_b + 0x94, (uint16_t)rnd());
        m.put<uint8_t>(body_a + 0x8d, (uint8_t)(rnd() % 8));
        m.put<uint8_t>(body_b + 0x8d, (uint8_t)(rnd() % 8));
        for (int i = 0; i < 8; i++) m.putf(tab + 0x68 * i + 0x50, frnd(0.01f, 2.0f));
        m.put<uint64_t>(shape + 0x30, ((uint64_t)rnd() << 32) | rnd());
        for (int i = 0; i < 2; i++) {
            m.putf(shape + 0x40 + 4 * i, frnd(-2, 2));
            m.putf(shape + 0x48 + 4 * i, frnd(0.1f, 2));
            m.putf(shape + 0x60 + 4 * i, frnd(-2, 2));
            m.putf(shape + 0x70 + 4 * i, frnd(-2, 2));
        }
        m.put<uint64_t>(a.pair_a, sa);
        m.put<uint64_t>(a.pair_a + 8, sb);
        m.put<uint64_t>(a.pair_b, ra);
        m.put<uint64_t>(a.pair_b + 8, rb);
        for (uint64_t base : {sa, ra}) {
            m.put<uint16_t>(base + 0x4e, (uint16_t)rnd());
            m.put<uint16_t>(base + 0x5c, (uint16_t)rnd());
            m.put<uint16_t>(base + 0x96, (uint16_t)rnd());
            m.put<uint16_t>(base + 0x5e, (uint16_t)rnd());
        }
        // the permutation: indices of the bytes of a vector, now and then out of range (zero)
        uint8_t perm[16];
        for (int i = 0; i < 16; i++) perm[i] = (uint8_t)(rnd() % 4 == 0 ? 0xff : (i / 4) * 4 + ((i % 4)));
        if (it % 3 == 0) for (int i = 0; i < 16; i++) perm[i] = (uint8_t)((i % 4) + 4 * (rnd() % 4));
        std::memcpy(&m.b[a.perm_table - BASE], perm, 16);
        for (uint64_t base : {rb + 0x30, sb + 0x30, rb + 0x48, sb + 0x48}) for (int i = 0; i < 4; i++) m.putf(base + 4 * i, frnd(-5, 5));
        // the bodies' fields are read from obj_a's pointee; keep the pointers distinct from each other
        GuestMem g = m.gm();
        PairOut o{};
        const int why = pair_init(g, a, o);
        if (why) { CHECK(why == K_VALUE); continue; }
        answered++;
        // the reference
        CHECK(o.vtbl == m.get<uint64_t>(a.vtable_slot) + 0x10);
        CHECK(o.kind == m.get<uint8_t>(a.info + 0x3e));
        CHECK(o.mode == m.get<uint8_t>(a.info + 0xe));
        CHECK(o.flag == (bit5 ? 1 : 0));
        CHECK(o.distinct == (a.pair_b != a.obj_b));
        CHECK(o.world_word == m.get<uint64_t>(a.world + 0x18));
        if (!bit5) {
            const float k = (float)(int32_t)((uint32_t)m.get<uint16_t>(body_a + 0x94) + m.get<uint16_t>(body_b + 0x94));
            CHECK(o.scale[0] == fb(m.get<float>(shape + 0x48) * k));
            CHECK(o.scale[1] == fb(m.get<float>(shape + 0x4c) * k));
            CHECK(o.damp_raw == ((uint64_t)o.scale[1] << 32 | o.scale[0]));
        } else {
            const float f0 = m.get<float>(tab + 0x68 * m.get<uint8_t>(body_a + 0x8d) + 0x50), f1 = m.get<float>(tab + 0x68 * m.get<uint8_t>(body_b + 0x8d) + 0x50);
            const float e = f0 < f1 ? f0 : f1;
            CHECK(o.scale[0] == fb(e) && o.scale[1] == fb(e));
            CHECK(o.damp_raw == m.get<uint64_t>(shape + 0x30));
        }
        auto lane = [&](uint64_t base, int l) {   // the permuted float of lane l
            uint8_t src[16], dst[4];
            std::memcpy(src, &m.b[base - BASE], 16);
            for (int i = 0; i < 4; i++) dst[i] = perm[4 * l + i] < 16 ? src[perm[4 * l + i]] : 0;
            float f;
            std::memcpy(&f, dst, 4);
            return f;
        };
        for (int l = 0; l < 4; l++) {
            const float d1 = lane(rb + 0x30, l) - lane(sb + 0x30, l), d2 = lane(rb + 0x48, l) - lane(sb + 0x48, l);
            const float k40 = m.get<float>(shape + 0x40 + 4 * (l & 1)), k60 = m.get<float>(shape + 0x60 + 4 * (l & 1)), k70 = m.get<float>(shape + 0x70 + 4 * (l & 1));
            CHECK(o.rows[l] == fb(k40 * (k70 * d1)));
            CHECK(o.rows[4 + l] == fb(k40 * (k60 * d2)));
        }
        CHECK(o.count_a == (uint32_t)m.get<uint16_t>(sa + 0x4e) + m.get<uint16_t>(ra + 0x4e) + (((uint32_t)m.get<uint16_t>(ra + 0x5c) | m.get<uint16_t>(sa + 0x5c)) >> 10 & 1));
        CHECK(o.count_b == (uint32_t)m.get<uint16_t>(sa + 0x96) + m.get<uint16_t>(ra + 0x96));
        CHECK(o.count_c == (uint32_t)m.get<uint16_t>(ra + 0x5e) + m.get<uint16_t>(sa + 0x5e));
    }
    CHECK(answered > 15000);
    std::printf("pair: %d answered\n", answered);
    // declines: a record on top of what the function reads, a null pointer, a NaN
    Mem m;
    PairArgs a{};
    a.rec = BASE + 0x100; a.world = BASE + 0x1000; a.obj_a = BASE + 0x1100; a.obj_b = BASE + 0x1180; a.pair_a = BASE + 0x1200; a.pair_b = BASE + 0x1280;
    a.info = BASE + 0x1300; a.owner = BASE + 0x1400; a.vtable_slot = BASE + 0x1500; a.perm_table = BASE + 0x1600;
    GuestMem g = m.gm();
    PairOut o{};
    CHECK(pair_init(g, a, o) == K_VALUE);   // (the zeroed world: null chain)
    {   // a record that overlaps what is read (the world's first shape record): declined
        Mem mm;
        PairArgs b = a;
        const uint64_t w1 = BASE + 0x2000, shape = BASE + 0x2100;
        mm.put<uint64_t>(b.vtable_slot, 0x84000000ull);
        mm.put<uint64_t>(b.world, BASE + 0x2800);
        mm.put<uint64_t>(b.world + 8, w1);
        mm.put<uint64_t>(w1 + 8, shape);
        mm.put<uint64_t>(b.obj_a, BASE + 0x4000);
        mm.put<uint64_t>(b.obj_b, BASE + 0x4200);
        mm.put<uint64_t>(b.pair_a, BASE + 0x5000);
        mm.put<uint64_t>(b.pair_a + 8, BASE + 0x5200);
        mm.put<uint64_t>(b.pair_b, BASE + 0x5400);
        mm.put<uint64_t>(b.pair_b + 8, BASE + 0x5600);
        mm.put<uint16_t>(b.info + 0xa, 0x20);
        mm.put<uint64_t>(BASE + 0x2800 + 0x10, BASE + 0x3000);
        for (int i = 0; i < 16; i++) mm.b[b.perm_table - BASE + i] = (uint8_t)i;
        b.rec = BASE + 0x1000 - 0x100;   // covers world (0x1000) .. : the record's range reaches the world words
        GuestMem gg = mm.gm();
        PairOut oo{};
        CHECK(pair_init(gg, b, oo) == K_OVERLAP);
        b.rec = BASE + 0x8000;
        gg = mm.gm();
        CHECK(pair_init(gg, b, oo) == K_ANSWERED);
    }
    PairArgs z = a;
    z.world = 0;
    g = m.gm();
    CHECK(pair_init(g, z, o) == K_VALUE);
}

// ---- pool ----
void test_pool() {
    int fast = 0;
    for (uint64_t size = 0; size <= 0x2010; size++) {
        Mem m;
        const uint64_t pool = BASE + 0x100, size_ptr = BASE + 0x200, classes = BASE + 0x1000;
        m.put<uint64_t>(pool + 0x18, classes);
        m.put<uint64_t>(size_ptr, size);
        // the class by its definition: size <= 0x30 is class 0, then each class doubles from 0x50
        uint32_t k = 0;
        if (size > 0x30) { k = 1; while (size > (((uint64_t)0x20 << k) | 0x10)) k++; }
        const uint64_t ns = ((uint64_t)0x20 << k) | 0x10;
        CHECK(ns >= size);
        for (uint32_t kk = 0; kk <= 8; kk++) {
            m.put<int32_t>(classes + kk * 0x48 + 0x40, 5);
            for (int i = 0; i < 5; i++) m.put<uint64_t>(classes + kk * 0x48 + 8 * i, 0x70000000ull + kk * 16 + i);
        }
        GuestMem g = m.gm();
        PoolPopOut o{};
        CHECK(pool_pop(g, pool, size_ptr, o) == K_ANSWERED);
        CHECK(o.new_size == ns);
        CHECK(o.depth == 4 && o.block == 0x70000000ull + k * 16 + 4);
        CHECK(o.depth_addr == classes + k * 0x48 + 0x40);
        fast++;
        // an empty class stays translated
        m.put<int32_t>(classes + k * 0x48 + 0x40, 0);
        g = m.gm();
        CHECK(pool_pop(g, pool, size_ptr, o) == K_PATH);
        // the size word inside the class record: the translated function would read its own store
        m.put<int32_t>(classes + k * 0x48 + 0x40, 3);
        m.put<uint64_t>(pool + 0x18, size_ptr - k * 0x48 - 0x18);   // (the records now cover the size word at +0x18 of a record)
        g = m.gm();
        const int why = pool_pop(g, pool, size_ptr, o);
        CHECK(why == K_OVERLAP || why == K_PATH || why == K_ANSWERED);
    }
    Mem m;
    m.put<uint64_t>(BASE + 0x200, 0x2011);
    GuestMem g = m.gm();
    PoolPopOut o{};
    CHECK(pool_pop(g, BASE + 0x100, BASE + 0x200, o) == K_PATH);
    std::printf("pool: %d sizes\n", fast);
}

}   // namespace

int main() {
    test_octant();
    test_box();
    test_pair();
    test_pool();
    std::printf("b2p01_test: ok\n");
    return 0;
}
