// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the box-against-plane-set test (hl/math/PlaneBox.h) with no game. The reference is the header's description as plain
// loops over a byte image, with the floating point flags read from the host's own (an add or a multiply that rounded sets FE_INEXACT). A call the
// kernel answers must give the reference's result and inexact flag; a call it gives up must be one where the reference met a value the exact rules
// refuse (a NaN or subnormal read, an infinite or tiny plane value). The translated function's replay check (host/hl_b2r4.c,
// HL_REPLAY=0x80029240) proves the kernel against the guest.
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2r4.h"
#include "hl/math/Exact.h"
#include "hl/math/PlaneBox.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x2545f4914f6cdd1dull;
uint32_t rnd() {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}
uint32_t below(uint32_t n) { return rnd() % n; }

constexpr uint64_t VOL = 0x100, BOX = 0x400, SIZE = 0x4000;

struct Img {
    std::vector<uint8_t> b = std::vector<uint8_t>(SIZE, 0);
    float f(uint64_t a) const { float v; std::memcpy(&v, &b[a], 4); return v; }
    void setf(uint64_t a, float v) { std::memcpy(&b[a], &v, 4); }
    void setw(uint64_t a, uint32_t v) { std::memcpy(&b[a], &v, 4); }
};

// a value for a coordinate: mostly small short-mantissa numbers (exact products, exact zero distances), some wide ones
float rndf(bool wild) {
    switch (below(wild ? 14 : 10)) {
        case 0: return 0.0f;
        case 1: return -0.0f;
        case 2: return 1.0f;
        case 3: return -1.0f;
        case 4: case 5: return (float)((int)below(17) - 8) * 0.25f;
        case 6: case 7: return (float)((int)below(21) - 10);
        case 10: return f32(0x7fc00000u);                                          // a NaN
        case 11: return f32(below(2) ? 0x00000400u : 0x80000400u);                 // a subnormal
        case 12: return f32(below(2) ? 0x7f800000u : 0xff800000u);                 // an infinity
        case 13: return f32(below(2) ? 0x00800000u : 0x7f7fffffu);                 // the smallest normal, the largest finite
        default: return ((float)(int)below(20001) - 10000.0f) / 5000.0f;
    }
}

struct Ref {
    bool refused = false;   // a value the exact rules refuse was read or made
    uint32_t result = 0;
    bool inexact = false;
};

bool ord(float v) { const int c = std::fpclassify(v); return c == FP_ZERO || c == FP_NORMAL; }
bool tiny_or_bad(float r, bool zero_ok) { return !(std::fpclassify(r) == FP_NORMAL ? std::fabs(r) > 1.17549435e-38f : zero_ok && r == 0.0f); }

Ref reference(const Img& m) {
    Ref r;
    auto any_above = [&](uint64_t x, uint64_t y) {
        bool any = false;
        for (int i = 0; i < 4; i++) {
            const float p = m.f(x + 4 * i), q = m.f(y + 4 * i);
            if (std::isnan(p) || std::isnan(q) || std::fpclassify(p) == FP_SUBNORMAL || std::fpclassify(q) == FP_SUBNORMAL) r.refused = true;
            any |= p > q;
        }
        return any;
    };
    uint32_t flag, countw;
    std::memcpy(&flag, &m.b[VOL + 0xe4], 4);
    std::memcpy(&countw, &m.b[VOL + 0xe0], 4);
    const int32_t count = (int32_t)countw;
    if (flag) {
        const bool first = any_above(VOL, BOX + 0x10);
        if (r.refused) return r;
        if (first) { r.result = 0; return r; }
        const bool second = any_above(BOX, VOL + 0x10);
        if (r.refused) return r;
        if (second) { r.result = 0; return r; }
    }
    r.result = 1;
    std::feclearexcept(FE_ALL_EXCEPT);
    for (int32_t k = 0; k < count && !r.refused; k++) {
        const uint64_t pl = VOL + 0x20 + 0x20 * (uint64_t)k;
        volatile float mm[4];
        for (int i = 0; i < 4; i++) {
            const volatile float n = m.f(pl + 4 * i);
            const volatile float pick = n >= 0.0f ? m.f(BOX + 4 * i) : m.f(BOX + 0x10 + 4 * i);
            if (!ord(n) || !ord(pick)) { r.refused = true; break; }
            mm[i] = n * pick;
            if (tiny_or_bad(mm[i], n == 0.0f || pick == 0.0f)) r.refused = true;
        }
        if (r.refused) break;
        volatile float t0 = mm[2] + mm[0], t1 = mm[3] + mm[1];
        volatile float t = t0 + t1;
        const volatile float d = m.f(pl + 0x10);
        if (!ord(d)) { r.refused = true; break; }
        volatile float s = t + d;
        for (float x : {(float)t0, (float)t1, (float)t, (float)s})
            if (tiny_or_bad(x, true)) r.refused = true;
        if (r.refused) break;
        if (s > 0.0f) { r.result = 0; break; }
    }
    r.inexact = std::fetestexcept(FE_INEXACT) != 0;
    return r;
}

}  // namespace

int main() {
    long answered = 0, declined = 0, rejected = 0, planes = 0, inexact = 0;
    const int N = 400000;
    for (int round = 0; round < N; round++) {
        Img m;
        const bool wild = below(6) == 0;
        const uint32_t kind = below(10);
        const uint32_t count = kind == 0 ? (uint32_t)(int32_t)-(int)below(3) : kind == 1 ? 0u : 1 + below(6);
        m.setw(VOL + 0xe0, count);
        m.setw(VOL + 0xe4, below(4) ? 1u + below(3) * (below(2) ? 0u : 0x10000u) : 0u);
        // the bound and the box overlap most of the time, so the planes get tested
        for (int i = 0; i < 4; i++) {
            const float lo = rndf(wild), hi = below(5) ? lo + std::fabs(rndf(wild)) : rndf(wild);
            m.setf(VOL + 4 * i, lo);
            m.setf(VOL + 0x10 + 4 * i, hi);
            const float blo = below(3) ? rndf(wild) : lo, bhi = below(5) ? blo + std::fabs(rndf(wild)) : rndf(wild);
            m.setf(BOX + 4 * i, blo);
            m.setf(BOX + 0x10 + 4 * i, bhi);
        }
        for (uint32_t k = 0; k < std::min<uint32_t>((uint32_t)std::abs((int32_t)count), 6); k++) {
            for (int i = 0; i < 4; i++) m.setf(VOL + 0x20 + 0x20 * k + 4 * i, rndf(wild));
            m.setf(VOL + 0x30 + 0x20 * k, rndf(wild));
        }
        const Ref ref = reference(m);
        hl_b2r4_planebox_out out{};
        const int why = hl_b2r4_planebox(m.b.data(), VOL, BOX, &out);
        if (why == 0) {
            CHECK(!ref.refused);
            if (out.result != ref.result || (out.inexact != 0) != ref.inexact) {
                std::fprintf(stderr, "round %d: kernel %u/%u reference %u/%d\n", round, out.result, out.inexact, ref.result, (int)ref.inexact);
                std::exit(1);
            }
            answered++;
            rejected += out.result == 0;
            planes += out.planes;
            inexact += out.inexact;
        } else {
            if (!(why == 1 && ref.refused)) {
                std::fprintf(stderr, "round %d why %d refused %d cnt %d flag %u last_why %d vals %llx %llx %llx\n", round, why, (int)ref.refused, 0, (unsigned)m.b[VOL + 0xe4], (int)last_why,
                             (unsigned long long)last_why_values[0], (unsigned long long)last_why_values[1], (unsigned long long)last_why_values[2]);
                std::exit(1);
            }
            declined++;
        }
    }
    // a count no real volume has is given up before any plane is read
    {
        Img m;
        m.setw(VOL + 0xe0, 0x7fffffffu);
        hl_b2r4_planebox_out out{};
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 2);
        m.setw(VOL + 0xe0, 0x80000000u);   // INT_MIN: signed, below 1: the answer is 1
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 0 && out.result == 1 && !out.inexact);
    }
    // the first plane that rejects ends the test: a NaN in a later plane is never read
    {
        Img m;
        m.setw(VOL + 0xe0, 2);
        for (int i = 0; i < 4; i++) { m.setf(BOX + 4 * i, 1.0f); m.setf(BOX + 0x10 + 4 * i, 2.0f); m.setf(VOL + 0x20 + 4 * i, 1.0f); }
        m.setf(VOL + 0x30, 1.0f);                      // the first plane: n.box = 4 (low corners), + 1 > 0: rejects
        m.setf(VOL + 0x40, f32(0x7fc00000u));          // the second: a NaN normal
        hl_b2r4_planebox_out out{};
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 0 && out.result == 0 && out.planes == 1);
        m.setf(VOL + 0x30, -100.0f);                   // now the first accepts, the second is read: a NaN gives up
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 1);
    }
    // the bound's second compare is read only when the first rejected nothing: a NaN there does not matter when the first one rejects
    {
        Img m;
        m.setw(VOL + 0xe4, 1);
        for (int i = 0; i < 4; i++) { m.setf(VOL + 4 * i, 5.0f); m.setf(VOL + 0x10 + 4 * i, 6.0f); m.setf(BOX + 4 * i, f32(0x7fc00000u)); m.setf(BOX + 0x10 + 4 * i, 1.0f); }
        hl_b2r4_planebox_out out{};
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 0 && out.result == 0);   // the first compare reads a.low (5) and b.high (1): rejects before b.low's NaN
        m.setf(BOX + 0x10, 9.0f);                                                       // lane 0 passes now but lane 1 still rejects: still before the NaN
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 0 && out.result == 0);
        for (int i = 0; i < 4; i++) m.setf(BOX + 0x10 + 4 * i, 9.0f);                   // the first compare passes; the second reads the NaN: gives up
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 1);
    }
    // an infinite bound lane compares exactly (no give-up); an infinite plane value gives up
    {
        Img m;
        m.setw(VOL + 0xe4, 1);
        for (int i = 0; i < 4; i++) { m.setf(VOL + 4 * i, f32(0xff800000u)); m.setf(VOL + 0x10 + 4 * i, f32(0x7f800000u)); m.setf(BOX + 4 * i, -1.0f); m.setf(BOX + 0x10 + 4 * i, 1.0f); }
        hl_b2r4_planebox_out out{};
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 0 && out.result == 1);
        m.setw(VOL + 0xe0, 1);
        m.setf(VOL + 0x20, f32(0x7f800000u));
        CHECK(hl_b2r4_planebox(m.b.data(), VOL, BOX, &out) == 1);
    }
    std::printf("plane_box: %d rounds, %ld answered (%ld said no, %ld planes tested, %ld inexact), %ld declined\n", N, answered, rejected, planes, inexact, declined);
    CHECK(answered > N / 2 && rejected > N / 10 && inexact > 1000 && declined > 100);
    std::printf("plane_box: ok\n");
    return 0;
}
