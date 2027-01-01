// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the crowd step's probe kernel of hl/math/CrowdProbe.h, written as the geometry it computes.
//
// The setting: a point A, a capsule (the segment P-C, radius r) and a plane frame (axisU, axisV). A table of 32 records is scanned; for
// row i a cell position (two four-float vectors: the record's origins for row 0, then K + kk * byte of the byte table's row i - 1) is
// combined with the point's and the segment's plane coordinates, and the record becomes a candidate distance when it passes the
// variant's test (and, for most variants, is smaller than the record).
//
// Exactness: every operation is the float operation the translated function performs, in the same order, through hl/math/Vec.h's Block
// (each lane tested once at the end for the translation's own fast-path rules). A two-lane quantity (a pair of floats: the radius, the
// amplitude, the scale) lives in lanes 0 and 1 of a vector, upper lanes zero, as the translation's 64-bit operations leave it. Nothing is
// stored here: the whole answer is built in ProbeOut.
#include "hl/math/CrowdProbe.h"

#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/Vec.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

inline F4 load4(const uint8_t* p) {
    float f[4];
    std::memcpy(f, p, 16);
    return _mm_loadu_ps(f);
}
inline F4 load_pair(const uint8_t* p) {   // two floats in lanes 0 and 1, the rest zero
    uint64_t v;
    std::memcpy(&v, p, 8);
    return _mm_castsi128_ps(_mm_cvtsi64_si128((long long)v));
}
inline F4 pair_only(F4 x) { return _mm_and_ps(x, fb(lanes(3))); }      // keep lanes 0 and 1
inline F4 pair_twice(F4 x) { return _mm_movelh_ps(x, x); }            // (a, b, ., .) -> (a, b, a, b)
inline F4 vand(F4 a, F4 b) { return _mm_and_ps(a, b); }
inline F4 select(F4 mask, F4 yes, F4 no) { return _mm_or_ps(_mm_and_ps(mask, yes), _mm_andnot_ps(mask, no)); }
inline F4 negate(F4 x) { return _mm_xor_ps(x, _mm_set1_ps(-0.0f)); }
inline F4 magnitude(F4 x) { return _mm_andnot_ps(_mm_set1_ps(-0.0f), x); }
inline F4 zeros() { return _mm_setzero_ps(); }
inline bool first_lane(F4 mask) { return (_mm_movemask_ps(mask) & 1) != 0; }
inline float first_value(F4 x) { return _mm_cvtss_f32(x); }
inline bool no_exponent(float f) { return (bits(f) & 0x7f800000u) == 0; }
inline bool overlap(const uint8_t* a, size_t an, const uint8_t* b, size_t bn) {
    const uintptr_t x = reinterpret_cast<uintptr_t>(a), y = reinterpret_cast<uintptr_t>(b);
    return x < y + bn && y < x + an;
}
// the eight bytes of a table row as two vectors of floats (exact)
inline void row_bytes(const uint8_t* p, F4& low, F4& high) {
    const M4 x = _mm_loadl_epi64(reinterpret_cast<const M4*>(p));
    low = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(x));
    high = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_srli_si128(x, 4)));
}

constexpr uint32_t kDivideByZero = 2;

struct Kern {
    Block B;
    const ProbeIn& in;
    ProbeOut& o;
    const M4 L4 = lanes(15), L2 = lanes(3);
    F4 K, ONE, KK;   // the constants: a vector, the 1.0 vector, and the scale pair (twice)
    F4 axisU, axisV, originLo, originHi, scalePair;
    uint32_t flags = 0;

    Kern(const ProbeIn& i, ProbeOut& out) : B(i.fz), in(i), o(out) {
        K = load4(in.k);
        ONE = load4(in.one);
        KK = pair_twice(load_pair(in.kk));
        axisU = load4(in.s + 0x10);
        axisV = load4(in.s + 0x20);
        originLo = load4(in.s + 0x30);
        originHi = load4(in.s + 0x40);
        scalePair = load_pair(in.s + 0x50);
    }

    F4 less(F4 a, F4 b, M4 l) { B.give_up(B.fz_operands(ib(a), ib(b)), l); return _mm_cmplt_ps(a, b); }
    F4 greater(F4 a, F4 b, M4 l) { B.give_up(B.fz_operands(ib(a), ib(b)), l); return _mm_cmpgt_ps(a, b); }
    F4 at_most(F4 a, F4 b, M4 l) { B.give_up(B.fz_operands(ib(a), ib(b)), l); return _mm_cmple_ps(a, b); }
    F4 equal(F4 a, F4 b, M4 l) { B.give_up(B.fz_operands(ib(a), ib(b)), l); return _mm_cmpeq_ps(a, b); }

    // the sum of the first three lanes, added as (x + y) + z, in lanes 0 and 1
    F4 sum3(F4 p) {
        const F4 h = B.add(bcast<0>(p), bcast<1>(p), L2);
        return pair_only(B.add(h, bcast<2>(p), L2));
    }
    F4 dot3(F4 a, F4 b) { return sum3(B.mul(a, b, L4)); }
    // num / den where a lane whose divisor has no exponent bits (a zero) gives 0: such a division raises "divide by zero" (a subnormal
    // divisor, or a zero or non-finite dividend, is given up)
    F4 reciprocal_masked(F4 num, F4 den) {
        const M4 zx = _mm_cmpeq_epi32(_mm_and_si128(ib(den), _mm_set1_epi32(0x7f800000)), _mm_setzero_si128());
        const F4 q = B.div(num, den, _mm_and_si128(vec_detail::notm(zx), L4));
        if (!_mm_testz_si128(zx, zx)) {
            const M4 subnormal_den = vec_detail::notm(vec_detail::zero(ib(den)));
            const M4 bad_num = _mm_or_si128(vec_detail::zero(ib(num)), vec_detail::nonfin(ib(num)));
            B.give_up(_mm_and_si128(zx, _mm_or_si128(subnormal_den, bad_num)), zx);
            flags |= kDivideByZero;
        }
        return _mm_andnot_ps(fb(zx), q);
    }
    F4 old_row(int i) const { return load4(in.rows + 16 * i); }
    void set_row(int i, F4 v) { _mm_storeu_ps(o.rows[i], v); }
    // the cell vectors of row i + 1 from the byte row i
    void next_cell(int i, F4& low, F4& high) {
        F4 l, h;
        row_bytes(in.bytes + 8 * i, l, h);
        low = B.add(K, B.mul(KK, l, L4), L4);
        high = B.add(K, B.mul(KK, h, L4), L4);
    }
    void finish(int result) {
        o.rows_written = true;
        o.result = result;
    }

    // ---- a point against the end of a segment (the callee, and what the main function repeats on the nearer end) ----
    // c0 = |A - end|^2 - radius^2 (the radius is lane 3 of end). Negative: the point is inside the radius.
    int end_probe(F4 A, F4 end, F4 second) {
        const F4 rel = B.sub(A, end, L4);
        const F4 swapped = _mm_shuffle_ps(end, end, _MM_SHUFFLE(1, 0, 3, 2));   // (z, w, x, y)
        const F4 rad2 = pair_only(bcast<1>(pair_only(B.mul(swapped, swapped, L2))));   // w^2 in both lanes
        const F4 relU = dot3(axisU, rel), relV = dot3(rel, axisV);
        const F4 dist2 = dot3(rel, rel);
        const F4 c0 = pair_only(B.sub(dist2, rad2, L2));
        const F4 shiftU = pair_twice(dot3(axisU, second)), shiftV = pair_twice(dot3(axisV, second));
        const F4 scale = pair_twice(scalePair);
        F4 posLo = B.sub(B.mul(scale, originLo, L4), shiftU, L4);
        F4 posHi = B.sub(B.mul(scale, originHi, L4), shiftV, L4);
        const F4 u4 = pair_twice(relU), v4 = pair_twice(relV);
        if (first_value(c0) < 0.0f) {
            // inside: push the accumulator along the unit direction by sqrt(-c0) * amplitude
            F4 dir;
            if (no_exponent(first_value(dist2))) {
                dir = B.mul(rel, zeros(), L4);
            } else {
                dir = B.div(rel, pair_twice(pair_only(B.sqrt(dist2, L2))), L4);
            }
            const F4 push = pair_twice(pair_only(B.mul(pair_only(B.sqrt(pair_only(negate(c0)), L2)), load_pair(in.e), L2)));
            _mm_storeu_ps(o.out, B.add(load4(in.out), B.mul(dir, push, L4), L4));
            o.out_written = true;
            for (int i = 0; i < 32; i++) {
                posLo = B.mul(u4, posLo, L4);
                posHi = B.mul(v4, posHi, L4);
                const F4 side = B.add(posHi, posLo, L4);
                const F4 old = old_row(i);
                F4 lo, hi;
                row_bytes(in.bytes + 8 * i, lo, hi);
                const F4 cellLo = B.add(K, B.mul(KK, lo, L4), L4), cellHi = B.add(K, B.mul(KK, hi, L4), L4);
                posLo = B.sub(B.mul(scale, cellLo, L4), shiftU, L4);
                posHi = B.sub(B.mul(scale, cellHi, L4), shiftV, L4);
                set_row(i, select(at_most(side, zeros(), L4), KK, old));
            }
            finish(1);
            return 0;
        }
        // outside: the nearer root of a s^2 + 2 b s + c0 = 0 along the cell's direction
        const F4 c4 = pair_twice(c0);
        for (int i = 0; i < 32; i++) {
            F4 a = B.mul(posLo, posLo, L4);
            const F4 a2 = B.mul(posHi, posHi, L4);
            posLo = B.mul(u4, posLo, L4);
            posHi = B.mul(v4, posHi, L4);
            a = B.add(a2, a, L4);
            const F4 b = B.add(posHi, posLo, L4);
            const F4 nb = negate(b);
            F4 disc = B.sub(B.mul(b, b, L4), B.mul(c4, a, L4), L4);
            const F4 b_neg = less(b, zeros(), L4);
            const F4 positive = greater(disc, zeros(), L4);
            disc = vand(disc, positive);
            const F4 take = vand(b_neg, positive);
            const F4 root_num = B.sub(nb, B.sqrt(disc, L4), L4);
            F4 lo, hi;
            row_bytes(in.bytes + 8 * i, lo, hi);
            const F4 old = old_row(i);
            const F4 root = B.div(root_num, a, L4);
            const F4 cellLo = B.add(K, B.mul(KK, lo, L4), L4), cellHi = B.add(K, B.mul(KK, hi, L4), L4);
            posLo = B.sub(B.mul(scale, cellLo, L4), shiftU, L4);
            posHi = B.sub(B.mul(scale, cellHi, L4), shiftV, L4);
            const F4 nearer = greater(old, root, L4);
            set_row(i, select(vand(take, nearer), root, old));
        }
        finish(0);
        return 0;
    }

    // ---- the whole function ----
    int run_main() {
        float s0;
        std::memcpy(&s0, in.s + 0x50, 4);
        if (!ordinary(s0)) return 2;
        if (s0 == 0.0f) { o.result = 0; return 0; }   // a zero scale: nothing is computed or stored
        const F4 radius = load_pair(in.w);
        const F4 A = load4(in.a), P = load4(in.p), Cq = load4(in.c);
        // the segment in the plane frame
        const F4 d = B.sub(Cq, P, L4);
        const F4 segU = dot3(axisU, d), segV = dot3(axisV, d);
        const F4 len2 = pair_only(B.add(B.mul(segU, segU, L2), B.mul(segV, segV, L2), L2));
        const float len2_0 = first_value(len2);
        if (len2_0 == 0.0f) {
            // a point-sized segment: the end probe on P with the radius in lane 3 and a zero second point
            return end_probe(A, _mm_blend_ps(P, bcast<0>(radius), 8), zeros());
        }
        const F4 rel = B.sub(A, P, L4);
        const F4 relU = dot3(axisU, rel), relV = dot3(rel, axisV);
        if (no_exponent(len2_0)) return 2;
        const F4 invLen = pair_only(B.div(ONE, pair_only(B.sqrt(len2, L2)), L2));
        const F4 dirU = pair_only(B.mul(segU, invLen, L2)), dirV = pair_only(B.mul(segV, invLen, L2));
        const F4 r2 = pair_only(B.mul(radius, radius, L2));
        const F4 crossA = B.mul(relV, dirU, L2), crossB = B.mul(relU, dirV, L2);
        const F4 cross = pair_only(B.sub(crossA, crossB, L2));
        const F4 cross_mag = pair_only(magnitude(B.sub(crossA, crossB, L2)));
        const bool near_line = first_lane(greater(radius, cross_mag, L2));   // r > |distance to the line|
        if (near_line) {
            const F4 length = pair_only(B.div(ONE, invLen, L2));
            const F4 along = pair_only(B.add(B.mul(relU, dirU, L2), B.mul(relV, dirV, L2), L2));
            const F4 before = pair_only(less(along, zeros(), L2)), beyond = pair_only(greater(along, length, L2));
            const F4 past = pair_only(B.sub(length, along, L2));
            const F4 excess = select(beyond, past, vand(before, along));   // how far past an end
            const F4 d2 = pair_only(B.add(pair_only(B.mul(cross, cross, L2)), pair_only(B.mul(excess, excess, L2)), L2));
            if (first_lane(greater(r2, d2, L2))) {
                // inside the capsule: the accumulator moves by the side direction, the records are cut by the cell side
                const F4 dU = pair_twice(dirU), dV = pair_twice(dirV);
                F4 weight = pair_only(B.sub(radius, cross, L2));
                weight = pair_twice(pair_only(B.mul(weight, load_pair(in.e), L2)));
                const F4 side = B.sub(B.mul(axisV, dU, L4), B.mul(axisU, dV, L4), L4);
                _mm_storeu_ps(o.out, B.add(load4(in.out), B.mul(side, weight, L4), L4));
                o.out_written = true;
                F4 cellLo = originLo, cellHi = originHi;
                for (int i = 0; i < 32; i++) {
                    const F4 hi_term = B.mul(dU, cellHi, L4);
                    const F4 lo_term = B.mul(dV, cellLo, L4);
                    const F4 old = old_row(i);
                    F4 lo, hi;
                    row_bytes(in.bytes + 8 * i, lo, hi);
                    const F4 sign = B.sub(hi_term, lo_term, L4);
                    const F4 kl = B.mul(KK, lo, L4), kh = B.mul(KK, hi, L4);
                    const F4 keep = at_most(sign, zeros(), L4);
                    cellLo = B.add(K, kl, L4);
                    cellHi = B.add(K, kh, L4);
                    set_row(i, select(keep, KK, old));
                }
                finish(1);
                return 0;
            }
            if (first_value(cross) < 0.0f) { o.result = 0; return 0; }
            // past an end: the end probe on the nearer end, the radius in lane 3
            const F4 nearer_end = select(pair_twice(before), P, Cq);
            return end_probe(A, _mm_blend_ps(nearer_end, bcast<0>(radius), 8), zeros());
        }
        if (first_value(cross) < 0.0f) { o.result = 0; return 0; }
        const F4 invScale = pair_only(B.div(ONE, scalePair, L2));
        const F4 sU = pair_twice(segU), sV = pair_twice(segV);   // the segment's plane coordinates in every lane
        const F4 rU = pair_twice(relU), rV = pair_twice(relV);
        const bool thin = first_lane(less(radius, _mm_set1_ps(f32(0x38d1b717u)), L2));   // radius < 1e-4
        if (thin) {
            // a line: the record takes the crossing's parameter when the line crosses the segment inside it and the record is larger
            const F4 turn = pair_only(B.sub(pair_only(B.mul(relU, segV, L2)), pair_only(B.mul(relV, segU, L2)), L2));
            const F4 turnScaled = pair_twice(pair_only(B.mul(turn, invScale, L2)));
            F4 cellLo = originLo, cellHi = originHi;
            for (int i = 0; i < 32; i++) {
                F4 den = B.mul(sU, cellHi, L4);
                const F4 den2 = B.mul(sV, cellLo, L4);
                const F4 numHi = B.mul(rU, cellHi, L4);
                const F4 numLo = B.mul(rV, cellLo, L4);
                const F4 old = old_row(i);
                den = B.sub(den, den2, L4);
                const F4 num = B.sub(numHi, numLo, L4);
                const F4 inv = reciprocal_masked(ONE, den);
                const F4 param = B.mul(num, inv, L4);
                const F4 cand = B.mul(turnScaled, inv, L4);
                const F4 inside_seg = vand(greater(ONE, param, L4), greater(param, zeros(), L4));
                const F4 closer = vand(greater(cand, zeros(), L4), greater(old, cand, L4));
                set_row(i, select(vand(inside_seg, closer), cand, old));
                next_cell(i, cellLo, cellHi);
            }
            finish(0);
            return 0;
        }
        // a capsule: the swept circle's first contact with the cell's ray
        const F4 sideShift = pair_only(B.mul(radius, dirV, L2)), upShift = pair_only(B.mul(radius, dirU, L2));
        const F4 offU = pair_twice(pair_only(B.add(relU, sideShift, L2)));
        const F4 offV = pair_twice(pair_only(B.sub(relV, upShift, L2)));
        const F4 r2x2 = pair_twice(r2), invS2 = pair_twice(invScale);
        F4 cellLo = originLo, cellHi = originHi;
        for (int i = 0; i < 32; i++) {
            F4 den = B.mul(sU, cellHi, L4);
            const F4 den2 = B.mul(sV, cellLo, L4);
            F4 numHi = B.mul(offU, cellHi, L4);
            const F4 numLo = B.mul(offV, cellLo, L4);
            F4 sl = B.mul(sU, cellLo, L4);
            den = B.sub(den, den2, L4);
            const F4 inv = reciprocal_masked(ONE, den);
            const F4 sh = B.mul(sV, cellHi, L4);
            numHi = B.sub(numHi, numLo, L4);
            sl = B.add(sh, sl, L4);
            const F4 parallel = equal(den, zeros(), L4);
            F4 param = B.mul(numHi, inv, L4);
            const F4 behind = less(sl, zeros(), L4);
            const F4 seed = vand(ONE, vand(parallel, behind));
            const F4 below_one = greater(ONE, param, L4);
            const F4 hiSq = B.mul(cellHi, cellHi, L4);
            param = select(below_one, param, ONE);
            const F4 loSq = B.mul(cellLo, cellLo, L4);
            const F4 s = B.max(seed, param, L4);
            F4 X = B.mul(sU, s, L4), Y = B.mul(sV, s, L4);
            X = B.sub(rU, X, L4);
            Y = B.sub(rV, Y, L4);
            const F4 X2 = B.mul(X, X, L4);
            const F4 projLo = B.mul(cellLo, X, L4);
            const F4 projHi = B.mul(cellHi, Y, L4);
            const F4 Y2 = B.mul(Y, Y, L4);
            const F4 Xw = B.sub(X2, r2x2, L4);
            const F4 qa = B.add(hiSq, loSq, L4);
            const F4 qb = B.add(projLo, projHi, L4);
            const F4 nqb = negate(qb);
            const F4 qc = B.add(Y2, Xw, L4);
            const F4 qb2 = B.mul(qb, qb, L4);
            F4 ac = B.mul(qa, qc, L4);
            const F4 invA = reciprocal_masked(ONE, qa);
            ac = B.sub(qb2, ac, L4);
            F4 lo, hi;
            row_bytes(in.bytes + 8 * i, lo, hi);
            const F4 positive = greater(ac, zeros(), L4);
            ac = vand(ac, positive);
            ac = B.sqrt(ac, L4);
            const F4 old = old_row(i);
            ac = B.sub(nqb, ac, L4);
            ac = B.mul(invA, ac, L4);
            const F4 cand = B.mul(invS2, ac, L4);
            const F4 b_neg = less(qb, zeros(), L4);
            const F4 take = vand(b_neg, positive);
            const F4 nearer = greater(old, cand, L4);
            const F4 kh = B.mul(KK, hi, L4), kl = B.mul(KK, lo, L4);
            cellHi = B.add(K, kh, L4);
            cellLo = B.add(K, kl, L4);
            set_row(i, select(vand(take, nearer), cand, old));
        }
        finish(0);
        return 0;
    }
};

// the ranges the function reads through other pointers: the records and the accumulator must not meet any of them
bool overlapping(const ProbeIn& in) {
    struct R { const uint8_t* p; size_t n; };
    const R reads[] = {{in.a, 16}, {in.p, 16}, {in.c, 16}, {in.w, 8}, {in.e, 8}, {in.s, 0x60}, {in.bytes, 256}, {in.k, 16}, {in.one, 16}, {in.kk, 8}};
    for (const R& r : reads) {
        if (overlap(in.rows, 512, r.p, r.n) || overlap(in.out, 16, r.p, r.n)) return true;
    }
    return overlap(in.rows, 512, in.out, 16);
}

int run(const ProbeIn& in, ProbeOut& o, bool callee) {
    o.result = 0;
    o.rows_written = o.out_written = false;
    o.fpsr = 0;
    if (overlapping(in)) return 1;
    Kern k(in, o);
    int why;
    if (callee) why = k.end_probe(load4(in.a), load4(in.p), load4(in.c));
    else why = k.run_main();
    if (why) return why;
    if (!k.B.ok()) return 2;
    o.fpsr = k.flags;
    return 0;
}

}   // namespace

int probe_main(const ProbeIn& in, ProbeOut& o) { return run(in, o, false); }
int probe_seg(const ProbeIn& in, ProbeOut& o) { return run(in, o, true); }

}   // namespace hl::math
