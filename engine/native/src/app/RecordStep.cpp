// Copyright (C) 2026 Sacrappy

// HeyListen native engine: path A of the record update of 0x80210ae0 (hl/app/RecordStep.h). Our own formulation: the guest's operations in its order with its fused
// form (one FMSUB), over hl/math/ArmOps.h (the Fast policy; a value it gives up on is declined). Checked against the game's own function by tests/test_record_oracle.py.
#include "hl/app/RecordStep.h"

#include <cmath>

#include "hl/app/Overlay.h"
#include "hl/math/ArmOps.h"

namespace hl::app {

namespace {

using namespace hl::math;
using namespace hl::math::armops;

constexpr float kTenThousand = 10000.0f;   // 0x461c4000

float rdf(Overlay& m, uint64_t a) { return f32(m.rd<uint32_t>(a)); }
void wrf(Overlay& m, uint64_t a, float v) { m.wr<uint32_t>(a, bits(v)); }

template <class P>
int attempt(Ops<P>& o, const RsMem& mem, const RsArgs& a, RsOut& out) {
    Overlay m(mem.read, mem.ctx, a.sp, 0x1200);   // the function's own frame: the saved registers and 0x1080 bytes of locals
    out.nruns = 0; out.stage = 0; out.why = 0;
    auto done = [&](int rc) {
        if (m.frame) return (int)RS_OVERLAP;
        if (m.bad) return (int)RS_READ;
        if (rc != RS_ANSWERED) return rc;
        if (!o.ok()) return (int)RS_VALUE;
        return m.runs(out.runs, out.nruns, kRsMaxRuns) ? (int)RS_ANSWERED : (int)RS_BIG;
    };
    auto path = [&](int why) { out.why = why; return done(RS_PATH); };
    const uint64_t x1 = a.x1, x2 = a.x2;
    const int8_t pick = m.rd<int8_t>(x2 + 0x96);
    if (!m.ok()) return done(RS_READ);
    if (pick < 0) return done(RS_ANSWERED);   // returns at once, nothing stored
    // the record: owner's table (+0x10): count at +0x180, base at +0x188, 0x4c bytes each; an index at or past the count reads record 0
    const uint64_t table = m.rd<uint64_t>(x1 + 0x10);
    const uint32_t count = m.rd<uint32_t>(table + 0x180);
    const uint64_t base = m.rd<uint64_t>(table + 0x188);
    const uint64_t rec = base + 0x4cull * (count > (uint32_t)pick ? (uint32_t)pick : 0u);
    if (m.rd<uint64_t>(x2 + 0x48) != 0) return m.ok() ? path(13) : done(RS_READ);   // an entity with a sub-record
    m.wr<uint32_t>(rec + 0x18, 0);
    const uint32_t flags0 = m.rd<uint32_t>(rec);
    if (!m.ok()) return done(RS_READ);
    if ((flags0 & 0x5d0000u) || (flags0 & 0x200000u) || (flags0 & 0x800000u)) return path(1);
    const float bc = o.in(rdf(m, x2 + 0xbc));
    const uint32_t w10 = m.rd<uint32_t>(rec);
    if ((w10 & 0x30u) == 0x20u) return path(2);
    // the product of the owner's float (+0x38) and the table's (+0xd4)
    const uint64_t table2 = m.rd<uint64_t>(x1 + 0x10);
    const float f38 = o.in(rdf(m, x1 + 0x38));
    const float t_d4 = o.in(rdf(m, table2 + 0xd4));
    const float prod = o.mul(f38, t_d4);
    if (!m.ok()) return done(RS_READ);
    if (!(bc < 0.0f)) return path(3);   // the entity's sentinel: negative
    if (w10 & 8u) return path(4);
    const uint8_t own29 = m.rd<uint8_t>(x1 + 0x29);
    const uint32_t w8 = w10 & 0xffff3cefu;
    uint32_t cur;   // the flag word the rest of the path works on
    cur = w8;
    out.stage = 1;
    if (!(own29 & 1u)) {
        out.stage = 2;
        // the two sums, rounded to a ten-thousandth, and the limits derived from them
        const float prog = o.in(rdf(m, x1 + 0x3c));
        const float s3 = o.in(rdf(m, rec + 4));
        const uint8_t b4f = m.rd<uint8_t>(x1 + 0x4f);
        const float sc = o.mul(t_d4, prog);                    // (the table's float) * (the owner's progress)
        const float s1 = o.in(rdf(m, rec + 0xc));
        const bool pos = sc > 0.0f;
        const float lowered = o.fmsub(s1, sc, s3);              // s3 - s1 * sc, one rounding
        const float s4 = (pos && (b4f & 1u)) ? lowered : s3;
        const float add = o.add(s3, o.mul(prod, s1));
        const float scaled = o.mul(add, kTenThousand);
        if (!o.ok()) return done(RS_VALUE);
        const float s5 = o.div(std::round(scaled), kTenThousand);   // FRINTA: to nearest, ties away
        const float lim = o.in(rdf(m, rec + 0x24));
        const float s3b = o.in(rdf(m, rec + 0x14));
        m.wr<uint32_t>(rec + 4, bits(s5));
        m.wr<uint32_t>(rec + 8, bits(s4));
        if (!o.ok()) return done(RS_VALUE);
        if (!(s5 < s3b)) return path(5);
        if (s5 < 0.0f && (6u & ~w8) == 0) return path(6);
        if (!(lim < 0.0f)) return path(7);
        const float s0c = o.in(rdf(m, rec + 0x10));
        m.wr<uint32_t>(rec + 0x20, bits(s5));
        float t;
        if (w8 & 2u) {
            (void)o.sub(s3b, s0c);   // (computed, then replaced by s3b)
            t = s3b;
        } else {
            if (s3b < s0c) return path(8);
            t = o.sub(s3b, s0c);
        }
        if (!o.ok()) return done(RS_VALUE);
        if (!(t > 0.0f)) return path(9);
        wrf(m, rec + 0x30, o.div(s1, t));
    }
    // the progress division and the flag word
    m.wr<uint32_t>(rec, cur & 0xffffdfffu);
    const float s0 = o.in(rdf(m, rec + 0xc));
    if (s0 == 0.0f) return path(10);
    {
        const float a18 = o.in(rdf(m, rec + 0x18)), a4 = o.in(rdf(m, rec + 4));
        float v = (a18 < a4 && a18 > 0.0f) ? a18 : a4;
        v = o.sub(v, o.in(rdf(m, rec + 8)));
        if (!o.ok()) return done(RS_VALUE);
        if (v < 0.0f) return path(11);
        wrf(m, x1 + 0x3c, o.div(v, s0));
    }
    const uint8_t fb = m.rd<uint8_t>(rec);
    if (!m.ok()) return done(RS_READ);
    if (!(fb & 2u)) {
        out.stage |= 4;
        const float c24 = o.in(rdf(m, rec + 0x24));
        const float c14 = o.in(rdf(m, rec + 0x14)), c18 = o.in(rdf(m, rec + 0x18));
        const float top = c24 < 0.0f ? c14 : c24;
        const float diff = o.sub(top, c18);
        const float lowv = c18 > 0.0f ? diff : 0.0f;
        const float used = lowv < 0.0f ? 0.0f : lowv;
        const float c20 = o.in(rdf(m, rec + 0x20));
        const float room = o.sub(top, used);
        if (!o.ok()) return done(RS_VALUE);
        if (!(c20 < room)) {
            m.wr<uint32_t>(x2 + 0xa0, m.rd<uint32_t>(x2 + 0xa0) | 1u);
            if (m.rd<uint8_t>(x1 + 0x4d) == 1) return path(12);   // the call
        }
    }
    // the exit: no list on the owner; the owner's table gets bit 15, the entity's flag word bit 18 follows the owner's byte
    if (m.rd<uint64_t>(x1 + 0x30) != 0) return m.ok() ? path(14) : done(RS_READ);
    const uint64_t t3 = m.rd<uint64_t>(x1 + 0x10);
    m.wr<uint32_t>(t3 + 0xcc, m.rd<uint32_t>(t3 + 0xcc) | 0x8000u);
    const uint8_t b = m.rd<uint8_t>(x1 + 0x4f);
    const uint32_t ent = m.rd<uint32_t>(x2 + 0xa0);
    if (b != 1) m.wr<uint32_t>(x2 + 0xa0, ent & 0xfffbffffu);
    else m.wr<uint32_t>(x2 + 0xa0, ent | 0x40000u);
    out.stage |= 8;
    return done(RS_ANSWERED);
}

}   // namespace

int record_step(const RsMem& mem, const RsArgs& a, RsOut& out) {
    // Fast policy only: any value it gives up on (subnormal, NaN, infinity, a tiny or overflowing result, a binary64 midpoint in the fused step) is declined.
    // The Total policy (ArmFma.h) is not used here: no scene of the oracle reaches it, and a Total answer would need its FPSR flags compared; Fast answers raise none
    // (its guards decline whatever would), so the guest's FPSR is unchanged but for IXC.
    Ops<Fast> o;
    const int rc = attempt(o, mem, a, out);
    out.total = 0;
    return rc;
}

}   // namespace hl::app
