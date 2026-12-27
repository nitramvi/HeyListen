// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the lazy pose accessor (hl/math/PoseSync.h) with no game. The reference is the header's description written
// as plain loops over a byte image that is changed in the guest's order (std::fmaf for the fused steps, no contraction otherwise); a
// call the kernel answers must leave the image and the returned address the reference's, a call it gives up must change nothing.
// The translated function's replay check (host/hl_b2g7.c, HL_REPLAY=0x8031ef80) proves the kernel against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2g7.h"
#include "hl/math/Exact.h"
#include "hl/math/PoseSync.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x9e3779b97f4a7c15ull;
uint32_t rnd() {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}
uint32_t below(uint32_t n) { return rnd() % n; }

constexpr uint64_t POSE = 0x100, SKEL = 0x200, PARENTS = 0x300, FLAGS = 0x700, AARR = 0x1000, BARR = 0x3000, SIZE = 0x6000;

struct Img {
    std::vector<uint8_t> b = std::vector<uint8_t>(SIZE, 0);
    template <class T> T get(uint64_t a) const { T v; std::memcpy(&v, &b[a], sizeof v); return v; }
    template <class T> void put(uint64_t a, T v) { std::memcpy(&b[a], &v, sizeof v); }
    float f(uint64_t a) const { return get<float>(a); }
    void setf(uint64_t a, float v) { put<float>(a, v); }
};

float rndf(bool wild) {
    switch (below(wild ? 12 : 10)) {
        case 0: return 0.0f;
        case 1: return 1.0f;
        case 2: return -1.0f;
        case 3: case 4: return (float)((int)below(9) - 4) * 0.25f;
        case 10: return f32(0x7fc00000u);                  // a NaN
        case 11: return f32(below(2) ? 0x00000400u : 0x7f800000u);   // a subnormal or an infinity
        default: return ((float)(int)below(20001) - 10000.0f) / 5000.0f;
    }
}

void build(Img& m, uint32_t nb, bool wild) {
    const uint32_t cntA = nb + (below(4) == 0 ? below(3) : 0), cntB = nb + (below(4) == 0 ? below(3) : 0), nfl = nb + (below(5) == 0 ? below(3) : 0);
    m.put<uint32_t>(POSE + 0x10, cntA);
    m.put<uint64_t>(POSE + 0x18, AARR);
    m.put<uint32_t>(POSE + 0x20, cntB);
    m.put<uint64_t>(POSE + 0x28, BARR);
    m.put<uint32_t>(POSE + 0x60, nfl);
    m.put<uint64_t>(POSE + 0x68, FLAGS);
    m.put<uint64_t>(POSE + 0x08, SKEL);
    m.put<uint32_t>(SKEL + 0x18, nb);
    m.put<uint64_t>(SKEL + 0x20, PARENTS);
    for (uint32_t k = 0; k < nb; k++) {
        int p = k == 0 ? -1 : below(6) == 0 ? -1 : below(3) ? (int)k - 1 : (int)below(k);
        m.put<int16_t>(PARENTS + 4 * k, (int16_t)p);
        m.put<int16_t>(PARENTS + 4 * k + 2, (int16_t)below(3));
    }
    for (uint32_t k = 0; k < nfl; k++) m.b[FLAGS + k] = (uint8_t)(((below(2) ? 2 : 0) | (below(4) == 0 ? 8 : 0) | (below(3) == 0 ? 1 : 0) | (below(5) == 0 ? 0x10 : 0)));
    for (uint32_t k = 0; k < cntA + 3; k++)
        for (uint32_t j = 0; j < 7; j++) m.setf(AARR + 28 * k + 4 * j, rndf(wild));
    for (uint32_t k = 0; k < cntB + 3; k++) {
        for (uint32_t j = 0; j < 7; j++) m.setf(BARR + 28 * k + 4 * j, rndf(wild));
        if (below(2)) {   // a unit-ish quaternion
            float q[4], n = 0;
            for (float& x : q) { x = ((float)(int)below(2001) - 1000.0f) / 1000.0f; n += x * x; }
            n = std::sqrt(n) + 1e-3f;
            for (int j = 0; j < 4; j++) m.setf(BARR + 28 * k + 4 * j, q[j] / n);
        }
    }
}

// ---- the reference: the guest's loops on the image, in the guest's order ----
uint64_t ref_model(Img& m, uint32_t i, bool& ok) {
    ok = true;
    auto nfl = [&] { return m.get<uint32_t>(POSE + 0x60); };
    auto flagp = [&](uint32_t idx) { return m.get<uint64_t>(POSE + 0x68) + (uint64_t)(int64_t)(int32_t)(idx < nfl() ? idx : 0); };
    auto rowA = [&](uint32_t idx) { return m.get<uint64_t>(POSE + 0x18) + (uint64_t)((int64_t)(int32_t)(idx < m.get<uint32_t>(POSE + 0x10) ? idx : 0) * 28); };
    auto rowB = [&](uint32_t idx) { return m.get<uint64_t>(POSE + 0x28) + (uint64_t)((int64_t)(int32_t)(idx < m.get<uint32_t>(POSE + 0x20) ? idx : 0) * 28); };
    auto parent = [&](uint32_t idx) -> int32_t {
        const uint64_t S = m.get<uint64_t>(POSE + 8);
        if ((int32_t)idx < 0 || (int32_t)idx >= (int32_t)m.get<uint32_t>(S + 0x18)) return -2;   // outside the skeleton
        return m.get<int16_t>(m.get<uint64_t>(S + 0x20) + 4ull * idx);
    };
    const uint32_t cntA = m.get<uint32_t>(POSE + 0x10);
    const uint64_t A = m.get<uint64_t>(POSE + 0x18);
    if (!(m.b[flagp(i)] & 2)) return i >= cntA ? A : A + (uint64_t)((int64_t)(int32_t)i * 28);
    // walk up
    int32_t cur = (int32_t)i;
    int32_t r;
    for (;;) {
        const int32_t p = parent((uint32_t)cur);
        if (p < 0) {   // a root
            CHECK(p == -1 || p == -2);
            std::memcpy(&m.b[rowA((uint32_t)cur)], &m.b[rowB((uint32_t)cur)], 28);
            m.b[flagp((uint32_t)cur)] &= 0xfd;
            r = cur;
            break;
        }
        m.b[flagp((uint32_t)cur)] |= 8;
        const uint32_t t = (uint32_t)p < nfl() ? (uint32_t)p : 0;
        const uint8_t fb = m.b[m.get<uint64_t>(POSE + 0x68) + t];
        cur = p;
        if (!(fb & 2)) { r = p; break; }
    }
    if (r < (int32_t)i) {
        for (int32_t k = r + 1; k <= (int32_t)i; k++) {
            if (!(m.b[flagp((uint32_t)k)] & 8)) continue;
            const int32_t pk = parent((uint32_t)k) == -2 ? -1 : parent((uint32_t)k);
            const uint64_t d = rowA((uint32_t)k), q = rowA((uint32_t)pk), l = rowB((uint32_t)k);
            const float p0 = m.f(q), p1 = m.f(q + 4), p2 = m.f(q + 8), p3 = m.f(q + 12);
            const float l4 = m.f(l + 16), l5 = m.f(l + 20), l6 = m.f(l + 24);
            // the translation: t' = t_par + rot(p) * l   (the guest's fused sequence, its names)
            auto fma = [](float a, float n, float mm) { return std::fmaf(n, mm, a); };   // a + n m
            auto fms = [](float a, float n, float mm) { return std::fmaf(-n, mm, a); };  // a - n m
            float s16 = p2 * l4, s5 = -(l5 * p2), s17 = -(l4 * p1);
            s5 = fma(s5, p1, l6); s17 = fma(s17, p0, l5); s16 = fms(s16, p0, l6);
            s5 = fma(s5, p3, l4); s17 = fma(s17, p3, l6); s16 = fma(s16, p3, l5);
            float s3 = -(l5 * p1);
            s3 = fms(s3, p0, l4);
            float s1 = fms(s3, p2, l6);
            s3 = -(p2 * s16);
            float s4 = p3 * s16;
            s16 = p0 * s16;
            s3 = fma(s3, s5, p3); s4 = fma(s4, s5, p2); s5 = fms(s16, s5, p1);
            s3 = fma(s3, s17, p1); s4 = fms(s4, s17, p0); s5 = fma(s5, s17, p3);
            s3 = fms(s3, s1, p0); s4 = fms(s4, s1, p1); s1 = fms(s5, s1, p2);
            const float d4 = m.f(q + 16) + s3, d5 = m.f(q + 20) + s4;
            m.setf(d + 16, d4); m.setf(d + 20, d5);
            const float d6 = m.f(q + 24) + s1;
            m.setf(d + 24, d6);
            const float l0 = m.f(l), l1 = m.f(l + 4), l2 = m.f(l + 8), l3 = m.f(l + 12);
            s17 = p0 * l3; s4 = -(l0 * p0); float s18 = -(l2 * p0);
            s4 = fma(s4, p3, l3); s18 = fma(s18, p3, l1); s17 = fma(s17, p3, l0);
            s4 = fms(s4, p1, l1); s18 = fma(s18, p1, l3); s17 = fma(s17, p1, l2);
            s18 = fma(s18, p2, l0); s4 = fms(s4, p2, l2); s17 = fms(s17, p2, l1);
            const float u3 = p0 * l1;
            const float u2 = fma(u3, p3, l2);
            m.setf(d, s17); m.setf(d + 4, s18);
            const float u1 = fms(u2, p1, l0);
            const float u0 = fma(u1, p2, l3);
            m.setf(d + 8, u0); m.setf(d + 12, s4);
            m.b[flagp((uint32_t)k)] &= 0xf7;
            m.b[flagp((uint32_t)k)] &= 0xfd;
        }
    }
    const uint64_t row = rowA(i);
    const float q0 = m.f(row), q1 = m.f(row + 4), q2 = m.f(row + 8), q3 = m.f(row + 12);
    float n = q0 * q0;
    n = std::fmaf(q3, q3, n); n = std::fmaf(q1, q1, n); n = std::fmaf(q2, q2, n);
    n = std::sqrt(n);
    if (n > f32(0x29cccccdu)) {
        const float inv = 1.0f / n;
        m.setf(row, inv * q0); m.setf(row + 4, inv * q1); m.setf(row + 8, inv * q2); m.setf(row + 12, q3 * inv);
    }
    return row;
}

void apply(Img& m, const PoseSyncOut& o) {
    for (uint32_t k = 0; k < o.nflags; k++) m.b[o.flag[k].addr] = o.flag[k].value;
    for (uint32_t k = 0; k < o.nrows; k++)
        for (uint32_t j = 0; j < 7; j++)
            if (o.row[k].words >> j & 1) m.setf(o.row[k].addr + 4 * j, o.row[k].v[j]);
}

}   // namespace

int main() {
    uint64_t calls = 0, answered = 0, declined[4] = {0, 0, 0, 0}, combined = 0, clean = 0, rootonly = 0;
    for (uint32_t round = 0; round < 60000; round++) {
        Img m;
        const bool wild = below(8) == 0;
        const uint32_t nb = 1 + below(14);
        build(m, nb, wild);
        const uint32_t i = below(nb + 3);
        Img before = m, expect = m;
        PoseSyncOut o;
        PoseSyncArgs a;
        a.mem = m.b.data();
        a.pose = POSE;
        a.index = i;
        const int why = pose_model_space(a, o);
        calls++;
        // the C surface gives the same answer
        hl_b2g7_out co;
        CHECK((hl_b2g7_model_space(m.b.data(), POSE, i, &co) != 0) == (why != 0));
        CHECK(m.b == before.b);   // the kernel never stores
        if (why) {
            CHECK(why >= 1 && why <= 3);
            declined[why]++;
            continue;
        }
        bool ok;
        const uint64_t ret = ref_model(expect, i, ok);
        apply(m, o);
        CHECK(o.ret == ret);
        CHECK(m.b == expect.b);
        answered++;
        combined += o.combined;
        if (!o.nflags && !o.nrows) clean++;
        else if (!o.combined) rootonly++;
    }
    std::printf("pose_sync_test: %llu calls, %llu answered (%llu clean, %llu root only, %llu bones combined), declined: overlap %llu, value %llu, shape %llu\n",
                (unsigned long long)calls, (unsigned long long)answered, (unsigned long long)clean, (unsigned long long)rootonly,
                (unsigned long long)combined, (unsigned long long)declined[1], (unsigned long long)declined[2], (unsigned long long)declined[3]);
    CHECK(answered > calls / 3);
    CHECK(combined > 1000);
    // a call whose arrays overlap is refused whole
    {
        Img m;
        build(m, 5, false);
        for (uint32_t k = 0; k < 5; k++) m.b[FLAGS + k] = 2;
        m.put<uint64_t>(POSE + 0x28, AARR + 28);   // the local array inside the model array
        PoseSyncOut o;
        PoseSyncArgs a{m.b.data(), POSE, 3};
        CHECK(pose_model_space(a, o) == 1);
        m.put<uint64_t>(POSE + 0x28, BARR);
        m.put<uint64_t>(POSE + 0x68, AARR + 56);   // the flags inside the model array
        CHECK(pose_model_space(a, o) == 1);
    }
    return 0;
}
