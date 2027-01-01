// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the span key selection of 0x814ee4a0 (hl/math/SpanWrap.h). Exact rules: hl/math/Exact.h.
#include "hl/math/SpanWrap.h"

#include "hl/math/ArmFma.h"
#include "hl/math/Exact.h"

namespace hl::math {

namespace {

// the folded key of a value d past one end of the span (d > 0: the distance past it); below tells which end. The whole periods q and
// the rest r are as the guest computes them: q = trunc(d / L), r = d - L * q with one rounding, L = hi - lo. Mode 1 loops, mode 2 bounces
// (the parity of q), mode 3 loops and adds k * (q + 1) to the addend, signed by the side.
int fold(Guard& g, const SpanIn& in, float lo, float hi, float d, bool below, int mode, float& addend, float& x) {
    const float L = g.sub(hi, lo);
    const float whole = g.div(d, L);
    if (!g.ok) return 2;
    if (!(whole > -1073741824.0f && whole < 1073741824.0f)) return 2;   // a whole count that converts exactly, with q + 1 too
    const int32_t q = (int32_t)whole;
    const float qf = (float)q;
    const float r = g.fma(d, -L, qf);
    int folded_side;   // w9: which way the key runs from its end
    switch (mode) {
    case 1: folded_side = 1; break;
    case 2: folded_side = q & 1; break;
    default: {   // 3
        const float k = g.in(in.k);
        const float period = g.mul(k, (float)(q + 1));
        addend = g.add(addend, below ? -period : period);
        folded_side = 1;
        break;
    }
    }
    if (!g.ok) return 2;
    const float up = g.add(lo, r), down = g.sub(hi, r);   // the guest computes both before it selects one: both are checked
    if (!g.ok) return 2;
    const int from_lo = below ? 0 : 1;   // the guest's cset of (lo - t <= 0)
    x = folded_side == from_lo ? up : down;
    return 1;
}

}   // namespace

int span_key(const SpanIn& in, SpanKey& out) {
    Guard g;
    const float lo = g.in(in.lo), hi = g.in(in.hi), t = g.in(in.t);
    float addend = g.in(in.addend);
    if (!g.ok) return 2;
    if (lo <= t && t <= hi) {   // inside: the key as it is
        out.x = t;
        out.addend = addend;
        out.keep_upper = true;
        return 1;
    }
    const float s3 = g.sub(lo, t);   // positive exactly when the key is below the span
    if (!g.ok) return 2;
    const bool below = s3 > 0.0f;
    const int mode = below ? (in.flags >> 8) & 3 : (in.flags >> 12) & 3;
    if (mode == 0) {   // clamp
        out.x = below ? lo : hi;
        out.addend = addend;
        out.keep_upper = false;
        return 1;
    }
    const float d = below ? s3 : g.sub(t, hi);   // the distance past the end
    if (!g.ok) return 2;
    float x = 0.0f;
    const int st = fold(g, in, lo, hi, d, below, mode, addend, x);
    if (st != 1) return st;
    out.x = x;
    out.addend = addend;
    out.keep_upper = false;
    return 1;
}

uint32_t span_result(uint32_t r, uint32_t scale, uint32_t addend, bool fz, uint32_t* fpsr_flags) {
    return arm_fmadd32(addend, r, scale, fz, false, fpsr_flags);   // the guest's FMADD: addend + r * scale
}

}   // namespace hl::math
