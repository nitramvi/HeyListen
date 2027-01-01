// Copyright (C) 2026 Sacrappy

// Game-free test of hl/math/ArmFma.h: Arm's scalar FMADD, total. Three checks:
//  1. NaN / invalid rules: a truth table written from the Arm pseudocode (FPMulAdd, FPProcessNaNs3) as expected constants;
//  2. every other class (zeros, subnormals, infinities, normals, huge) against an INDEPENDENT oracle: the CPU's own FMA3 instruction with
//     MXCSR's DAZ/FTZ standing for FPCR.FZ and its exception flags mapped to FPSR's. The only differences between that oracle and Arm
//     are the ones the header documents (tininess before rounding, the flush's IXC, x86's DE without DAZ, NaN propagation), so the test
//     lets exactly those through: a result whose magnitude is the smallest normal (the boundary of before / after rounding);
//  3. hand cases of that boundary, with the Arm answer fixed by hand.
// Then a random run (400k per FZ mode) over operands built to hit cancellation, the tiny range, overflow and midpoints.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "hl/math/ArmFma.h"

#ifdef __FMA__
#include <immintrin.h>
#endif

using namespace hl::math;

namespace {

int failures = 0;
long checked = 0;

uint32_t B(float f) { return std::bit_cast<uint32_t>(f); }

void expect(const char* what, uint32_t a, uint32_t n, uint32_t m, bool fz, bool dn, uint32_t want, uint32_t want_flags) {
    uint32_t fl = 0;
    const uint32_t got = arm_fmadd32(a, n, m, fz, dn, &fl);
    checked++;
    if (got != want || fl != want_flags) {
        if (failures < 30)
            std::printf("FAIL %s a=%08x n=%08x m=%08x fz=%d dn=%d: got %08x flags %02x, want %08x flags %02x\n", what, a, n, m, fz, dn, got, fl, want,
                        want_flags);
        failures++;
    }
}

// ---- 1. NaN / invalid truth table (from the pseudocode) ----
void nan_table() {
    const uint32_t snan = 0x7f800001u, qnan = 0x7fc12345u, snan2 = 0x7fa00000u, qnan2 = 0xffd00000u;
    const uint32_t one = 0x3f800000u, inf = 0x7f800000u, ninf = 0xff800000u, zero = 0, nzero = 0x80000000u, den = 0x00000100u;
    for (int fz = 0; fz < 2; fz++) {
        const uint32_t idc = 0;   // (operands below are never subnormal unless named)
        // a signalling NaN anywhere: the first signalling one in (addend, n, m) order, quieted, IOC
        expect("snan addend", snan, one, one, fz, false, snan | 0x400000u, 1 | idc);
        expect("snan n", one, snan, one, fz, false, snan | 0x400000u, 1);
        expect("snan m", one, one, snan, fz, false, snan | 0x400000u, 1);
        expect("snan beats qnan", qnan, snan, one, fz, false, snan | 0x400000u, 1);
        expect("snan order addend first", snan2, snan, qnan, fz, false, snan2 | 0x400000u, 1);
        expect("snan order n before m", one, snan2, snan, fz, false, snan2 | 0x400000u, 1);
        expect("snan with qnan before it", qnan2, one, snan, fz, false, snan | 0x400000u, 1);
        // quiet NaNs: first in order, no flag
        expect("qnan addend", qnan, one, one, fz, false, qnan, 0);
        expect("qnan n", one, qnan, one, fz, false, qnan, 0);
        expect("qnan m", one, one, qnan2, fz, false, qnan2, 0);
        expect("qnan order", qnan2, qnan, one, fz, false, qnan2, 0);
        expect("qnan n before m", one, qnan, qnan2, fz, false, qnan, 0);
        // a quiet NaN with an infinity or a zero elsewhere
        expect("qnan with inf", inf, qnan, one, fz, false, qnan, 0);
        expect("qnan n, m zero", zero, qnan, zero, fz, false, qnan, 0);
        // default NaN mode: every NaN result is the default NaN (IOC only for the signalling one)
        expect("dn snan", one, snan, one, fz, true, 0x7fc00000u, 1);
        expect("dn qnan", one, qnan, one, fz, true, 0x7fc00000u, 0);
        // 0 * inf: default NaN, IOC (the product), also under a quiet NaN addend
        expect("0*inf", one, zero, inf, fz, false, 0x7fc00000u, 1);
        expect("inf*0", one, inf, nzero, fz, false, 0x7fc00000u, 1);
        expect("0*inf with qnan addend", qnan, zero, inf, fz, false, 0x7fc00000u, 1);
        expect("inf*0 with qnan addend", qnan2, ninf, zero, fz, false, 0x7fc00000u, 1);
        expect("0*inf with snan addend", snan, zero, inf, fz, false, snan | 0x400000u, 1);
        // inf - inf
        expect("inf + (-inf*1)", inf, ninf, one, fz, false, 0x7fc00000u, 1);
        expect("-inf + inf*1", ninf, inf, one, fz, false, 0x7fc00000u, 1);
        expect("inf + inf*-1", inf, one, ninf, fz, false, 0x7fc00000u, 1);
        // same-sign infinities and a finite against an infinity
        expect("inf + inf", inf, inf, one, fz, false, inf, 0);
        expect("-inf + -inf", ninf, ninf, one, fz, false, ninf, 0);
        expect("1 + inf*1", one, inf, one, fz, false, inf, 0);
        expect("1 + inf*-1", one, ninf, one, fz, false, ninf, 0);
        expect("inf + 1*1", inf, one, one, fz, false, inf, 0);
        expect("-inf + 0*1", ninf, zero, one, fz, false, ninf, 0);
        // zeros: the sign of a zero sum
        expect("+0 + +0*1", zero, zero, one, fz, false, zero, 0);
        expect("-0 + -0*1", nzero, nzero, one, fz, false, nzero, 0);
        expect("-0 + +0*1", nzero, zero, one, fz, false, zero, 0);
        expect("+0 + -0*1", zero, nzero, one, fz, false, zero, 0);
        expect("-0 + -0*-1 (product +0)", nzero, nzero, B(-1.0f), fz, false, zero, 0);
        expect("1 + -1*1 cancels to +0", one, B(-1.0f), one, fz, false, zero, 0);
        expect("-1 + 1*1 cancels to +0", B(-1.0f), one, one, fz, false, zero, 0);
        // subnormal operands under FZ are zeros (IDC); not under FZ they are numbers
        if (fz) {
            expect("fz den addend", den, one, one, true, false, one, 0x80);
            expect("fz -den addend, 0 product", den | 0x80000000u, zero, one, true, false, zero, 0x80);
            expect("fz den * 1 + 0", zero, den, one, true, false, zero, 0x80);
            expect("fz -den * 1 + -0", nzero, den | 0x80000000u, one, true, false, nzero, 0x80);
            expect("fz den*den", zero, den, den, true, false, zero, 0x80);
            expect("fz den with qnan", qnan, den, one, true, false, qnan, 0x80);
        } else {
            expect("den addend exact", den, zero, one, false, false, den, 0);
            expect("den * 1 + 0", zero, den, one, false, false, den, 0);
        }
    }
}

// ---- 2. independent oracle: the CPU's FMA with DAZ/FTZ and the flags ----
#ifdef __FMA__
// operand generator: classes weighted toward the interesting ones
uint32_t gen(std::mt19937_64& rng, int cls) {
    const uint32_t sign = (uint32_t)(rng() & 1) << 31;
    const uint32_t frac = (uint32_t)(rng() & 0x7fffffu);
    switch (cls) {
    case 0: return sign;                                              // zero
    case 1: return sign | (uint32_t)(1 + rng() % 0x7fffffu);          // subnormal
    case 2: return sign | 0x7f800000u;                                // inf
    case 3: return sign | (uint32_t)(((rng() % 40) + 1) << 23) | frac;           // tiny normals (exp 1..40)
    case 4: return sign | (uint32_t)((254 - (rng() % 30)) << 23) | frac;          // huge
    case 5: return sign | (uint32_t)((127 - 15 + rng() % 30) << 23) | frac;       // near 1
    case 6: return sign | (uint32_t)((rng() % 254 + 1) << 23) | frac;             // any normal
    default: return sign | (uint32_t)((rng() % 254 + 1) << 23) | (frac & 0x7ff000u);   // few bits: exact products, midpoints
    }
}

struct Hw {
    uint32_t r, flags;
};
Hw hw_fmadd(uint32_t a, uint32_t n, uint32_t m, bool fz) {
    const unsigned saved = _mm_getcsr();
    unsigned csr = 0x1f80u;                // all masked, round to nearest
    if (fz) csr |= 0x8000u | 0x0040u;      // FTZ | DAZ
    _mm_setcsr(csr);
    __m128 va = _mm_castsi128_ps(_mm_cvtsi32_si128((int)a)), vn = _mm_castsi128_ps(_mm_cvtsi32_si128((int)n)),
           vm = _mm_castsi128_ps(_mm_cvtsi32_si128((int)m));
    volatile __m128 res = _mm_fmadd_ss(vn, vm, va);
    const unsigned out = _mm_getcsr();
    const __m128 r = res;
    _mm_setcsr(saved);
    Hw h;
    h.r = (uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(r));
    h.flags = 0;
    if (out & 0x01) h.flags |= kFmaIOC;
    if (out & 0x02) h.flags |= kFmaIDC;
    if (out & 0x08) h.flags |= kFmaOFC;
    if (out & 0x10) h.flags |= kFmaUFC;
    if (out & 0x20) h.flags |= kFmaIXC;
    return h;
}

bool special(uint32_t x) { return (x & 0x7f800000u) == 0x7f800000u && (x & 0x7fffffu); }   // NaN
bool is_inf_b(uint32_t x) { return (x & 0x7fffffffu) == 0x7f800000u; }
bool is_zero_b(uint32_t x) { return !(x & 0x7fffffffu); }

// one oracle comparison; skipped where the oracle's NaN rules apply (the table covers them)
bool oracle_check(uint32_t a, uint32_t n, uint32_t m, bool fz) {
    if (special(a) || special(n) || special(m)) return true;
    {   // (invalid products, with a subnormal read as zero under FZ: the oracle's default NaN is the negative one, the table covers it)
        auto fl0 = [fz](uint32_t x) { return (fz && !(x & 0x7f800000u)) ? x & 0x80000000u : x; };
        if ((is_inf_b(fl0(n)) && is_zero_b(fl0(m))) || (is_zero_b(fl0(n)) && is_inf_b(fl0(m)))) return true;
    }
    if (is_inf_b(a) && (is_inf_b(n) || is_inf_b(m)) && ((a ^ n ^ m) & 0x80000000u)) return true;
    // (subnormal operands without FZ and a flushed zero: the oracle's DAZ is the same as FZ's operand rule)
    uint32_t fl = 0;
    const uint32_t got = arm_fmadd32(a, n, m, fz, false, &fl);
    const Hw h = hw_fmadd(a, n, m, fz);
    checked++;
    uint32_t want_flags = h.flags;
    // (x86 raises DE for a subnormal operand only without DAZ, Arm's IDC only under FZ: from the operands, not from the oracle)
    want_flags &= ~(uint32_t)kFmaIDC;
    if (fz) {
        auto den = [](uint32_t x) { return !(x & 0x7f800000u) && (x & 0x7fffffu); };
        if (den(a) || den(n) || den(m)) want_flags |= kFmaIDC;
    }
    bool value_ok = got == h.r;
    bool flags_ok = fl == want_flags;
    const bool boundary = (h.r & 0x7fffffffu) == 0x00800000u;   // the result is the smallest normal: tininess before / after rounding
    if (boundary && fz && got == (h.r & 0x80000000u)) {          // Arm flushed it (exact value below 2^-126, rounding reached it)
        value_ok = true;
        flags_ok = (fl & ~(uint32_t)kFmaIXC) == (want_flags & ~(uint32_t)(kFmaIXC | kFmaUFC)) + kFmaUFC;
    } else if (boundary && !fz && value_ok) {
        flags_ok = (fl & ~(uint32_t)kFmaUFC) == (want_flags & ~(uint32_t)kFmaUFC) && (fl & kFmaUFC ? (fl & kFmaIXC) != 0 : true);
    }
    if (fz && (fl & kFmaUFC) && got == (h.r & 0x80000000u) && !boundary) {   // a flush: x86 raises PE too, Arm's flush does not
        flags_ok = (fl) == (want_flags & ~(uint32_t)kFmaIXC);
    }
    if (!value_ok || !flags_ok) {
        if (failures < 30)
            std::printf("FAIL oracle a=%08x n=%08x m=%08x fz=%d: got %08x flags %02x, hw %08x flags %02x\n", a, n, m, fz, got, fl, h.r, want_flags);
        failures++;
        return false;
    }
    return true;
}
#endif

}   // namespace

int main() {
    nan_table();

    // 3. hand cases of the tininess boundary and the flush
    {
        const uint32_t minn = 0x00800000u;
        const uint32_t n = B(-0x1p-75f), m = B(0x1p-75f);   // product -2^-150: the sum is 2^-126 - 2^-150, a tie that rounds up to 2^-126
        expect("boundary fz: tiny before rounding is flushed", minn, n, m, true, false, 0u, kFmaUFC);
        expect("boundary no fz: rounds to the smallest normal, UFC + IXC", minn, n, m, false, false, minn, kFmaUFC | kFmaIXC);
        // an exact subnormal result: flushed under FZ (UFC), delivered exactly otherwise (no flags)
        expect("exact subnormal fz", 0u, B(0x1p-100f), B(0x1p-40f), true, false, 0u, kFmaUFC);
        expect("exact subnormal no fz", 0u, B(0x1p-100f), B(0x1p-40f), false, false, B(0x1p-140f), 0);
        // negative tiny flushes to -0
        expect("negative tiny fz", 0u, B(-0x1p-100f), B(0x1p-40f), true, false, 0x80000000u, kFmaUFC);
        // an inexact subnormal result without FZ: UFC | IXC
        expect("inexact subnormal no fz", 0u, B(0x1.8p-100f), B(0x1.1p-45f), false, false, B(0x1.8p-100f * 0x1.1p-45f), kFmaUFC | kFmaIXC);
        // overflow: a huge product
        expect("overflow", 0u, B(0x1p100f), B(0x1p100f), false, false, 0x7f800000u, kFmaOFC | kFmaIXC);
        expect("overflow negative", 0u, B(-0x1p100f), B(0x1p100f), true, false, 0xff800000u, kFmaOFC | kFmaIXC);
        // the largest finite plus half an ulp of rounding: still finite when it rounds down
        expect("max finite plus one: inexact, finite", B(0x1.fffffep+127f), B(1.0f), B(1.0f), false, false, 0x7f7fffffu, kFmaIXC);
        // fusing: (1 + 2^-23) * (1 - 2^-23) - 1 = -2^-46 exactly (a separate multiply rounds the product to 1)
        expect("fused keeps the low bits", B(-1.0f), B(1.0f + 0x1p-23f), B(1.0f - 0x1p-24f), false, false, B(0x1p-24f - 0x1p-47f), 0);
        // a sum at the midpoint of two binary32 values with a nonzero binary64 tail: no double rounding
        // a = 1, n*m = 2^-24 + 2^-60: exact sum above the midpoint 1 + 2^-24: must round up to 1 + 2^-23 (a single rounding of the exact value)
        expect("midpoint with a tail rounds up", B(1.0f), B(0x1p-24f + 0x1p-47f), B(1.0f), false, false, B(1.0f + 0x1p-23f), kFmaIXC);
    }

#ifdef __FMA__
    {
        std::mt19937_64 rng(0x5eed);
        // a full table over representative operands, every FZ mode, against the oracle
        const uint32_t reps[] = {0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007fffffu, 0x807fffffu, 0x00800000u, 0x80800000u, 0x00800001u,
                                 0x3f800000u, 0xbf800000u, 0x3f800001u, 0x3f7fffffu, 0x40000000u, 0x34000000u, 0x33800000u, 0x7f7fffffu, 0xff7fffffu,
                                 0x7f000000u, 0x7f800000u, 0xff800000u, 0x1a000000u, 0x65000000u, 0x00400000u, 0x3e800000u, 0x4b000000u};
        long table = 0;
        for (int fz = 0; fz < 2; fz++)
            for (uint32_t a : reps)
                for (uint32_t n : reps)
                    for (uint32_t m : reps) {
                        oracle_check(a, n, m, fz);
                        table++;
                    }
        std::printf("oracle table: %ld cases\n", table);
        long random = 0;
        for (int fz = 0; fz < 2; fz++) {
            for (int i = 0; i < 400000; i++) {
                const int ca = (int)(rng() % 8), cn = (int)(rng() % 8), cm = (int)(rng() % 8);
                uint32_t a = gen(rng, ca), n = gen(rng, cn), m = gen(rng, cm);
                oracle_check(a, n, m, fz);
                random++;
                if (i % 4 == 0) {   // cancellation: a = -(n*m) rounded, so the fused result is the rounding error (tiny, exact in binary64)
                    const float p = std::bit_cast<float>(n) * std::bit_cast<float>(m);
                    oracle_check(B(-p), n, m, fz);
                    oracle_check(B(-p) ^ (uint32_t)(rng() & 1), n, m, fz);
                    random += 2;
                }
                if (i % 8 == 0) {   // the tiny range from normal operands: n, m such that the product is near 2^-126 .. 2^-150
                    const uint32_t en = (uint32_t)(40 + rng() % 40), em = (uint32_t)(40 + rng() % 40);   // exponents 2^-87 .. 2^-48
                    const uint32_t n2 = ((uint32_t)(rng() & 1) << 31) | (en << 23) | (uint32_t)(rng() & 0x7fffffu);
                    const uint32_t m2 = ((uint32_t)(rng() & 1) << 31) | (em << 23) | (uint32_t)(rng() & 0x7fffffu);
                    const uint32_t a2 = (uint32_t)(rng() & 0x80000000u) | ((uint32_t)(rng() % 3) << 23) | (uint32_t)(rng() & 0x7fffffu);   // around the smallest normal
                    oracle_check(a2, n2, m2, fz);
                    random++;
                }
            }
        }
        std::printf("oracle random: %ld cases\n", random);
    }
#else
    std::printf("SKIP the CPU oracle: this build has no FMA3 (-mfma)\n");
#endif

    std::printf("arm_fma_test: %ld checked, %d failures\n", checked, failures);
    return failures ? 1 : 0;
}
