// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the animation-curve kernels of hl/math/AnimCurve.h, the guest's operations in its order (the remainder is a fused multiply-subtract), the
// values tested by Guard (hl/math/Exact.h): any value the translation and x86 could tell differently makes the call give up.
#include "hl/math/AnimCurve.h"

#include <cstring>

#include "hl/math/Exact.h"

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
inline uint16_t rd16(const uint8_t* p) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    return v;
}
inline int32_t rd32(const uint8_t* p) {
    int32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
inline float neg(float a) { return f32(bits(a) ^ 0x80000000u); }
// float to 32-bit integer conversion (toward zero) of an ordinary value: false when it would saturate
inline bool cvt32(float q, int32_t& n) {
    if (!(q > -2147483648.0f && q < 2147483648.0f)) return false;
    n = static_cast<int32_t>(q);
    return true;
}

}   // namespace

int curve_wrap(const WrapIn& a, WrapOut& o) {
    Guard g;
    std::memset(&o, 0, sizeof o);
    const uint16_t flags = rd16(a.obj + 0x10);
    const float t = g.in(a.t);
    const float lo = g.in(rdf(a.obj + 0x18)), hi = g.in(rdf(a.obj + 0x1c));
    if (!g.ok) return 2;
    float s = t;
    bool written = false;
    float add_scale_n = 0.0f;   // (the offset-looping modes' float to add to the accumulator)
    bool acc_mode = false;
    if (t > hi) {   // the time is past the end
        const float rng = g.sub(hi, lo), off = g.sub(t, lo);
        const float q = g.div(off, rng);
        int32_t n;
        if (!g.ok || !cvt32(q, n)) return 2;
        const float nf = static_cast<float>(n);
        const float rem = g.fma(off, neg(rng), nf);   // off - rng * n, fused
        const unsigned m = (flags >> 12) & 3u;
        written = true;
        if (m == 0) s = hi;
        else if (m == 1) s = g.add(lo, rem);
        else if (m == 2) {
            const float x0 = g.add(lo, rem), x1 = g.sub(hi, rem);
            s = (n & 1) == 0 ? x0 : x1;
        } else {
            s = g.add(lo, rem);
            add_scale_n = g.mul(g.in(rdf(a.obj + 0x2c)), nf);
            acc_mode = true;
        }
    } else if (!(t >= lo)) {   // before the start
        const float rng = g.sub(hi, lo), off = g.sub(lo, t);
        const float q = g.div(off, rng);
        int32_t n;
        if (!g.ok || !cvt32(q, n)) return 2;
        const float nf = static_cast<float>(n);
        const float rem = g.fma(off, neg(rng), nf);   // off - rng * n, fused
        const unsigned m = (flags >> 8) & 3u;
        written = true;
        if (m == 0) s = lo;
        else if (m == 1) s = g.sub(hi, rem);
        else if (m == 2) {
            const float x0 = g.add(lo, rem), x1 = g.sub(hi, rem);
            s = (n & 1) == 0 ? x0 : x1;
        } else {
            s = g.sub(hi, rem);
            add_scale_n = g.mul(g.in(rdf(a.obj + 0x2c)), static_cast<float>(~n));
            acc_mode = true;
        }
    }
    if (acc_mode) {
        o.acc_out = g.add(add_scale_n, g.in(a.acc));
        o.store_acc = true;
    }
    // the cached segment [st0, st1]: inside it, the time is the answer
    bool rebuild = true;
    const float st1 = g.in(rdf(a.st + 4));
    if (!g.ok) return 2;
    if (st1 > s) {
        const float st0 = g.in(rdf(a.st));
        if (!g.ok) return 2;
        if (!(s < st0)) rebuild = false;
    }
    o.s = s;
    o.s_written = written;
    o.action = WrapAction::none;
    if (rebuild) {
        if ((flags & 0xf0u) == 0x20u) {   // a uniform curve: the segment is the unit interval holding the time
            const float d = g.sub(s, lo);
            int32_t n;
            if (!g.ok || !cvt32(d, n)) return 2;
            o.seg_idx = n;
            o.seg_lo = g.add(lo, static_cast<float>(n));
            o.seg_hi = g.add(o.seg_lo, 1.0f);
            o.action = WrapAction::set_segment;
        } else {
            o.tbl_off = ((flags >> 10) & 1u) * 0x30u + (flags & 3u) * 16u;
            o.action = WrapAction::call;
            o.s_written = true;   // (the function's tail passes the time through a callee-saved register and back)
        }
    }
    if (!g.ok) return 2;
    return 0;
}

int curve_inline(const InlineIn& a, InlineOut& o) {
    Guard g;
    std::memset(&o, 0, sizeof o);
    const uint8_t b1c = a.seg_set ? 0 : a.st[0x1c];
    const float t = g.in(a.t), acc = g.in(a.acc);
    float value, slope = 0.0f;
    bool interp = true;
    if (b1c != 0) {
        value = g.in(rdf(a.st + 0xc));
        slope = g.in(rdf(a.st + 0x10));
    } else {
        const int32_t idx = a.seg_set ? a.seg_idx : rd32(a.st + 8);
        const uint32_t cnt1 = static_cast<uint32_t>(rd16(a.obj + 0x12)) - 1u;
        const uint8_t* e = a.arr + static_cast<int64_t>(idx) * 4;
        value = g.in(rdf(e));
        if (static_cast<uint32_t>(idx) == cnt1) {
            interp = false;   // the last point: its own value
        } else {
            o.d3 = true;
            o.st3 = value;
            slope = g.sub(g.in(rdf(e + 4)), value);
            o.d1c = true;
            o.b1c = 1;
            o.d4 = true;
            o.st4 = slope;
        }
    }
    if (interp) {
        const float st0 = g.in(a.seg_set ? a.seg_lo : rdf(a.st)), st1 = g.in(a.seg_set ? a.seg_hi : rdf(a.st + 4));
        const float x = g.mul(slope, g.sub(t, st0));
        value = g.add(value, g.div(x, g.sub(st1, st0)));
    }
    o.result = g.add(value, acc);
    return g.ok ? 0 : 2;
}

}   // namespace hl::math
