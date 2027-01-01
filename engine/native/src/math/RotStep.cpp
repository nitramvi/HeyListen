// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the angular-step integrator of hl/math/RotStep.h. The operations are the guest's, in its order and with its
// fused steps, the scalar ones tested by Guard (hl/math/Exact.h), the four-lane ones by block
// (hl/math/Vec.h): any value the translation and x86 could tell differently makes the call give up with nothing written.
#include "hl/math/RotStep.h"

#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/Vec.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

inline float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
inline uint32_t rdw(const uint8_t* p) {
    uint32_t w;
    std::memcpy(&w, p, 4);
    return w;
}
inline float neg(float a) { return f32(bits(a) ^ 0x80000000u); }

// the float to 64-bit integer conversion, then the split the game makes: the top byte of the 32-bit integer part indexes the table, the low 24 bits over 2^24 are
// the fraction (UCVTF with 24 fractional bits: exact). False when the conversion would saturate (or the value is not finite).
inline bool split(float s, uint32_t& idx, float& frac) {
    if (!(s >= -9223372036854775808.0f && s < 9223372036854775808.0f)) return false;
    const uint64_t x = static_cast<uint64_t>(static_cast<int64_t>(s));
    idx = static_cast<uint32_t>(x >> 24) & 0xffu;
    frac = static_cast<float>(static_cast<uint32_t>(x) & 0xffffffu) * (1.0f / 16777216.0f);
    return true;
}

}   // namespace

int rot_step(const RotStepArgs& a, RotStepOut& o) {
    Guard g;
    Block b(a.fz);
    const float dt = g.in(a.dt);
    const F4 dtv = _mm_set1_ps(dt);

    // the three angles in fixed point
    const float kTurn = f32(0x4e22f983u);   // 2^32 / 2 pi
    const float u1 = g.mul(g.in(rdf(a.p + 0x20)), kTurn);
    const float u2 = g.mul(g.in(rdf(a.p + 0x24)), kTurn);
    const float u3 = g.mul(g.in(rdf(a.p + 0x28)), kTurn);
    if (!g.ok) return 2;
    uint32_t i1, i2, i3;
    float f1, f2, f3;
    if (!split(u1, i1, f1) || !split(u2, i2, f2) || !split(u3, i3, f3)) return 2;
    // each angle's table entry (e0, e1, e2, e3) interpolated by its fraction: x = e0 + e2 f, y = e1 + e3 f (one fused step each)
    auto entry = [&](const uint8_t* e, float f, float& x, float& y) {
        const float e0 = g.in(rdf(e)), e1 = g.in(rdf(e + 4)), e2 = g.in(rdf(e + 8)), e3 = g.in(rdf(e + 12));
        y = g.fma(e1, e3, f);
        x = g.fma(e0, e2, f);
    };
    float ax, ay, bx, by, cx, cy;
    entry(a.tbl + (size_t)i1 * 16, f1, ax, ay);
    entry(a.tbl + (size_t)i2 * 16, f2, bx, by);
    entry(a.tbl + (size_t)i3 * 16, f3, cx, cy);
    // the increment's six lanes from the three (x, y) pairs, each product rounded as written and the fused steps once
    const float ay_by = g.mul(ay, by), bx_cx = g.mul(bx, cx), ax_cx = g.mul(ax, cx), ax_cy = g.mul(ax, cy), bx_cy = g.mul(bx, cy);
    const float ay_cy = g.mul(ay, cy);
    const float l1 = g.fma(neg(ax_cy), ay_by, cx);      // ay_by * cx - ax_cy
    const float l2 = g.fma(ay_cy, ax_cx, by);           // ay_cy + ax_cx * by
    const float k1 = g.fma(ax_cx, ay_by, cy);           // ax_cx + ay_by * cy
    const float k2 = g.fma(neg(g.mul(cx, ay)), ax_cy, by);   // ax_cy * by - cx * ay
    if (!g.ok) return 2;

    // the entry's +0x20 / +0x30 vectors plus the increments times dt (lane 3 adds 0 * dt)
    const F4 inc20 = _mm_setr_ps(bx_cx, l1, l2, 0.0f), inc30 = _mm_setr_ps(bx_cy, k1, k2, 0.0f);
    b.chk(dtv, lanes(15));
    const F4 n20 = b.add(load4(reinterpret_cast<const float*>(a.rec + 0x20)), b.mul(inc20, dtv));
    const F4 n30 = b.add(load4(reinterpret_cast<const float*>(a.rec + 0x30)), b.mul(inc30, dtv));
    if (!b.ok()) return 2;

    const float old44 = g.in(rdf(a.rec + 0x44));
    const uint32_t w40 = rdw(a.rec + 0x40) | ~rdw(a.p);
    F4 n00, n10;
    const F4 q10 = load4(reinterpret_cast<const float*>(a.rec + 0x10));
    const F4 t456 = _mm_setr_ps(rdf(a.p + 0x10), rdf(a.p + 0x14), rdf(a.p + 0x18), 0.0f);
    if (!a.damped) {
        const F4 t123 = _mm_setr_ps(rdf(a.p + 4), rdf(a.p + 8), rdf(a.p + 0xc), 0.0f);
        n00 = b.add(load4(reinterpret_cast<const float*>(a.rec)), b.mul(t123, dtv));
    } else {
        const float x1 = rdf(a.p + 4), x2 = rdf(a.p + 8), x3 = rdf(a.p + 0xc);
        const float w1 = a.powf(a.user, x1, dt), w2 = a.powf(a.user, x2, dt), w3 = a.powf(a.user, x3, dt);
        // |+0x44| below 0.00001 (ordered: both are ordinary here) selects the game's constant vector
        const bool small = fabs_bits(old44) < f32(0x3727c5acu);
        const F4 base = small ? load4(reinterpret_cast<const float*>(a.ident)) : load4(reinterpret_cast<const float*>(a.rec));
        n00 = b.mul(_mm_setr_ps(w1, w2, w3, 0.0f), base);
    }
    n10 = b.add(q10, b.mul(t456, dtv));
    const float s44 = g.add(dt, old44);
    if (!b.ok() || !g.ok) return 2;

    store4(o.v00, n00);
    store4(o.v10, n10);
    store4(o.v20, n20);
    store4(o.v30, n30);
    o.w40 = w40;
    o.s44 = s44;
    return 0;
}

}   // namespace hl::math
