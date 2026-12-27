// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the lazy world-transform kernel (hl/math/PoseWorld.h) with no game. The reference is the guest function's
// instruction sequence written as plain C++ on a flat byte array (fused steps through std::fmaf, in the guest's order, memory
// updated in place as the guest's stores do). A call the kernel answers must reproduce the reference's final bytes and result; a
// call it declines is only counted. The replay check of the translated function (host/hl_b2g18.c) is the proof against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/math/Exact.h"
#include "hl/math/PoseWorld.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x1234567887654321ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

struct M {
    std::vector<uint8_t> v;
    uint32_t u32(uint64_t a) const { uint32_t x; std::memcpy(&x, &v[a], 4); return x; }
    uint64_t u64(uint64_t a) const { uint64_t x; std::memcpy(&x, &v[a], 8); return x; }
    int32_t s16(uint64_t a) const { int16_t x; std::memcpy(&x, &v[a], 2); return x; }
    float f(uint64_t a) const { float x; std::memcpy(&x, &v[a], 4); return x; }
    void sf(uint64_t a, float x) { std::memcpy(&v[a], &x, 4); }
    void w32(uint64_t a, uint32_t x) { std::memcpy(&v[a], &x, 4); }
    void w64(uint64_t a, uint64_t x) { std::memcpy(&v[a], &x, 8); }
};

// the reference: 0x8031ef80 as the guest runs it
uint64_t ref(M& m, uint64_t P, uint32_t w1) {
    auto flag = [&](uint32_t i) -> uint8_t& { return m.v[m.u64(P + 0x68) + (int64_t)(int32_t)i]; };
    auto fidx = [&](uint32_t i) { return i < m.u32(P + 0x60) ? i : 0u; };
    auto wslot = [&](uint32_t i) { return m.u64(P + 0x18) + (uint64_t)((int64_t)(int32_t)(i < m.u32(P + 0x10) ? i : 0u) * 0x1c); };
    if (!(flag(fidx(w1)) & 2)) return wslot(w1);
    uint32_t w8 = w1, w11;
    for (;;) {
        const uint64_t H = m.u64(P + 8);
        const int32_t n = (int32_t)m.u32(H + 0x18);
        const bool ok = (int32_t)w8 < n && !(w8 & 0x80000000u);
        int32_t par = -1;
        if (ok) par = m.s16(m.u64(H + 0x20) + (uint64_t)w8 * 4);
        if (!ok || par == -1) {
            const uint32_t sb = w8 < m.u32(P + 0x20) ? w8 : 0;
            std::memcpy(&m.v[wslot(w8)], &m.v[m.u64(P + 0x28) + (uint64_t)((int64_t)(int32_t)sb * 0x1c)], 28);
            flag(fidx(w8)) &= 0xfd;
            w11 = w8;
            break;
        }
        flag(fidx(w8)) |= 8;
        w11 = (uint32_t)par;
        const uint32_t i2 = m.u32(P + 0x60) > w11 ? w11 : 0;
        w8 = w11;
        if (!(flag(i2) & 2)) break;
    }
    if (!((int32_t)w11 >= (int32_t)w1)) {
        int64_t x13 = (int32_t)w11;
        uint32_t w9 = w11 + 1;
        const int64_t x8 = (int32_t)w1;
        for (;;) {
            const int64_t k = x13 + 1;
            const uint32_t F = m.u32(P + 0x60), A = m.u32(P + 0x10), B = m.u32(P + 0x20);
            const uint64_t fi = F <= w9 ? 0 : (uint64_t)k;
            if (m.v[m.u64(P + 0x68) + fi] & 8) {
                const uint64_t H = m.u64(P + 8);
                int32_t p;
                if (x13 <= -2 || !((int32_t)m.u32(H + 0x18) > (int32_t)w9)) p = -1;
                else p = m.s16(m.u64(H + 0x20) + (uint64_t)(uint32_t)k * 4);
                const uint64_t x12 = m.u64(P + 0x18) + (A <= w9 ? 0 : (uint64_t)k * 0x1c);
                const uint32_t w14 = (uint32_t)p < A ? (uint32_t)p : 0;
                const uint64_t x14 = m.u64(P + 0x18) + (uint64_t)((int64_t)(int32_t)w14 * 0x1c);
                const uint64_t x13p = m.u64(P + 0x28) + (B <= w9 ? 0 : (uint64_t)k * 0x1c);
                float s0 = m.f(x14 + 8), s2 = m.f(x14 + 12), s7 = m.f(x14), s6 = m.f(x14 + 4);
                float s4 = m.f(x13p + 16), s3 = m.f(x13p + 20), s1 = m.f(x13p + 24);
                float s16 = s0 * s4, s5 = -(s3 * s0), s17 = -(s4 * s6);
                s5 = std::fmaf(s6, s1, s5);
                s17 = std::fmaf(s7, s3, s17);
                s16 = std::fmaf(-s7, s1, s16);
                s5 = std::fmaf(s2, s4, s5);
                s17 = std::fmaf(s2, s1, s17);
                s16 = std::fmaf(s2, s3, s16);
                s3 = -(s3 * s6);
                s3 = std::fmaf(-s7, s4, s3);
                s1 = std::fmaf(-s0, s1, s3);
                s3 = -(s0 * s16);
                s4 = s2 * s16;
                s16 = s7 * s16;
                s3 = std::fmaf(s5, s2, s3);
                s4 = std::fmaf(s5, s0, s4);
                s5 = std::fmaf(-s5, s6, s16);
                s3 = std::fmaf(s17, s6, s3);
                s4 = std::fmaf(-s17, s7, s4);
                s5 = std::fmaf(s17, s2, s5);
                s3 = std::fmaf(-s1, s7, s3);
                s4 = std::fmaf(-s1, s6, s4);
                s1 = std::fmaf(-s1, s0, s5);
                s5 = m.f(x14 + 16), s16 = m.f(x14 + 20);
                s3 = s5 + s3;
                s4 = s16 + s4;
                m.sf(x12 + 16, s3), m.sf(x12 + 20, s4);
                s3 = m.f(x14 + 24);
                s1 = s3 + s1;
                m.sf(x12 + 24, s1);
                s16 = m.f(x13p + 8), s5 = m.f(x13p + 12), s1 = m.f(x13p), s3 = m.f(x13p + 4);
                s17 = s7 * s5;
                s4 = -(s1 * s7);
                const float s18a = -(s16 * s7);
                float s18 = s18a;
                s4 = std::fmaf(s2, s5, s4);
                s18 = std::fmaf(s2, s3, s18);
                s17 = std::fmaf(s2, s1, s17);
                s4 = std::fmaf(-s6, s3, s4);
                s18 = std::fmaf(s6, s5, s18);
                s17 = std::fmaf(s6, s16, s17);
                s18 = std::fmaf(s0, s1, s18);
                s4 = std::fmaf(-s0, s16, s4);
                s17 = std::fmaf(-s0, s3, s17);
                s3 = s7 * s3;
                s2 = std::fmaf(s2, s16, s3);
                m.sf(x12, s17), m.sf(x12 + 4, s18);
                s1 = std::fmaf(-s6, s1, s2);
                s0 = std::fmaf(s0, s5, s1);
                m.sf(x12 + 8, s0), m.sf(x12 + 12, s4);
                uint8_t* f0 = &m.v[m.u64(P + 0x68) + (F <= w9 ? 0 : (uint64_t)k)];
                *f0 &= 0xf7;
                *f0 &= 0xfd;
            }
            w9++;
            x13 = k;
            if (x8 == k) break;
        }
    }
    const uint32_t A = m.u32(P + 0x10);
    const uint64_t a = wslot(w1);
    (void)A;
    float s0 = m.f(a), s1 = m.f(a + 4), s2 = m.f(a + 8), s3 = m.f(a + 12);
    float s4 = s0 * s0;
    s4 = std::fmaf(s3, s3, s4);
    s4 = std::fmaf(s1, s1, s4);
    s4 = std::fmaf(s2, s2, s4);
    s4 = std::sqrt(s4);
    if (s4 > f32(0x29cccccdu)) {
        CHECK(s4 != INFINITY);
        const float r = 1.0f / s4;
        m.sf(a, r * s0), m.sf(a + 4, r * s1), m.sf(a + 12, s3 * r), m.sf(a + 8, r * s2);
    }
    return wslot(w1);
}

constexpr uint64_t kP = 0x100, kH = 0x200, kPT = 0x300, kFL = 0x1000, kW = 0x2000, kL = 0x8000;

void build(M& m, int n, int mode) {
    m.v.assign(0x10000, 0);
    const uint32_t A = mode == 1 && n > 2 ? (uint32_t)(n - 1) : (uint32_t)n;
    m.w32(kP + 0x10, A), m.w64(kP + 0x18, kW), m.w32(kP + 0x20, (uint32_t)n), m.w64(kP + 0x28, kL);
    m.w32(kP + 0x60, (uint32_t)n), m.w64(kP + 0x68, kFL), m.w64(kP + 8, kH);
    m.w32(kH + 0x18, (uint32_t)n), m.w64(kH + 0x20, kPT);
    for (int i = 0; i < n; i++) {
        const int par = (i == 0 || rnd() % 8 == 0) ? -1 : (int)(rnd() % (uint32_t)i);
        const uint32_t e = ((uint32_t)(rnd() & 0xffff) << 16) | (uint16_t)(int16_t)par;
        m.w32(kPT + 4 * i, e);
        m.v[kFL + i] = (uint8_t)((rnd() % 3 ? 2 : 0) | (rnd() % 5 == 0 ? 8 : 0) | (rnd() % 7 == 0 ? 0x40 : 0));
        float q[4];
        float len = 0;
        for (float& c : q) { c = frnd(-1, 1); len += c * c; }
        const float sc = (rnd() % 4 == 0) ? 1.7f : 1.0f / std::sqrt(len);
        for (int c = 0; c < 4; c++) { m.sf(kL + 0x1c * i + 4 * c, q[c] * sc); m.sf(kW + 0x1c * i + 4 * c, frnd(-1, 1)); }
        for (int c = 0; c < 3; c++) { m.sf(kL + 0x1c * i + 16 + 4 * c, frnd(-3, 3)); m.sf(kW + 0x1c * i + 16 + 4 * c, frnd(-3, 3)); }
    }
}

}   // namespace

int main() {
    int answered = 0, declined = 0, dirty = 0, stores = 0;
    for (int it = 0; it < 60000; it++) {
        M a, b;
        const int n = 1 + (int)(rnd() % 40), mode = it % 5 == 0;
        build(a, n, mode);
        b = a;
        const uint32_t idx = rnd() % (uint32_t)n;
        PoseWorldOut out;
        const int why = pose_world(a.v.data(), kP, idx, out);
        const uint64_t want = ref(b, kP, idx);
        if (why) { declined++; CHECK(why == 2 || why == 3); continue; }
        answered++;
        if (out.n_slots || out.n_flags) dirty++;
        stores += out.n_slots + out.n_flags;
        CHECK(out.result == want);
        for (int i = 0; i < out.n_slots; i++) std::memcpy(&a.v[out.slot[i].addr], out.slot[i].b, 28);
        for (int i = 0; i < out.n_flags; i++) a.v[out.flag[i].addr] = out.flag[i].val;
        if (a.v != b.v) {
            for (size_t i = 0; i < a.v.size(); i++)
                if (a.v[i] != b.v[i]) { std::fprintf(stderr, "iteration %d n %d idx %u: byte %zx kernel %02x reference %02x\n", it, n, idx, i, a.v[i], b.v[i]); break; }
            CHECK(false);
        }
    }
    std::printf("pose_world_test: answered %d (with stores %d, %d stores), declined %d\n", answered, dirty, stores, declined);
    CHECK(answered > 30000 && dirty > 10000);
    // values the rules cannot hold: a NaN in a local transform declines and leaves nothing to commit
    {
        M a;
        build(a, 6, 0);
        for (int i = 0; i < 6; i++) a.v[kFL + i] = 2;
        a.w32(kPT + 4 * 5, 4), a.w32(kPT + 4 * 4, 3), a.w32(kPT + 4 * 3, 2), a.w32(kPT + 4 * 2, 1), a.w32(kPT + 4 * 1, 0), a.w32(kPT, 0xffffu);
        a.w32(kL + 0x1c * 3 + 4, 0x7fc00000u);
        PoseWorldOut out;
        CHECK(pose_world(a.v.data(), kP, 5, out) == 2);
    }
    // arrays that overlap decline
    {
        M a;
        build(a, 6, 0);
        for (int i = 0; i < 6; i++) a.v[kFL + i] = 2;
        a.w64(kP + 0x68, kW + 0x10);
        PoseWorldOut out;
        CHECK(pose_world(a.v.data(), kP, 3, out) == 3);
    }
    std::printf("pose_world_test: ok\n");
    return 0;
}
