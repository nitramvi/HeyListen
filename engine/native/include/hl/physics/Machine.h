// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: a register machine for ONE straight guest function whose body is generated (tools/gen_native_body.py)
// from its instructions: the guest's registers are locals (not the lifter's context in memory), every floating point operation is
// the guest's under the exactness rules of hl/math/Exact.h and hl/math/Vec.h (an operation on a value those rules do not
// cover marks the call declined), and the guest's stores are collected and only written when the whole call is answered.
//
// What the machine models: x0..x30, sp, v0..v31 (128 bits, as four binary32 lanes), NZCV; the guest's stack below the entry sp as
// a private buffer (it is dead data once the function returns); memory elsewhere is the guest's, read in place, with two
// regions the function writes and reads back (the output record, the solver's block) kept as overlays, and any other store
// kept in an ordered journal. Nothing here knows an address of the game: the generated body and its bridge do.
//
// A call is declined (nothing written, nothing changed) when: a value falls outside the exactness rules (Why::value, the
// first Guard reason is in hl::math::last_why), the body reaches code the machine does not model (a call out, an indirect
// jump: Why::callout), a loop runs more than `kMaxBack` back edges (Why::loop), or a store falls outside what the machine
// can keep (Why::store).
#ifndef HL_PHYSICS_MACHINE_H
#define HL_PHYSICS_MACHINE_H

#include <immintrin.h>

#include <cstdint>
#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/Vec.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::physics {

using hl::math::Block;
using hl::math::F4;
using hl::math::Guard;
using hl::math::M4;

enum class Why : uint8_t { none, value, callout, loop, store, state };

struct Machine {
    static constexpr uint32_t kMaxBack = 4096;
    static constexpr uint32_t kFrame = 0x400;   // bytes of private stack below the entry sp
    static constexpr uint32_t kRec = 0x200;     // the record overlay
    static constexpr uint32_t kSolver = 0x40;   // the solver block overlay
    static constexpr uint32_t kJournal = 32;

    uint64_t x[32] = {};   // x[31] is sp
    F4 v[32];
    bool fN = false, fZ = false, fC = false, fV = false;
    Block B;
    Guard G;
    uint32_t fpsr_or = 0;   // flags the body raised (IOC)
    uint32_t steps = 0;
    Why why = Why::none;

    uint8_t* mem;           // guest address 0 on the host
    uint64_t frame_hi;      // the entry sp: the private stack is [frame_hi - kFrame, frame_hi)
    alignas(16) uint8_t frame[kFrame];
    uint64_t rec0 = 0, sol0 = 0;
    alignas(16) uint8_t rec[kRec], sol[kSolver];
    uint8_t rec_dirty[kRec] = {}, sol_dirty[kSolver] = {};
    struct J { uint64_t a; uint32_t n; uint8_t d[16]; } jr[kJournal];
    uint32_t nj = 0;

    Machine(bool fz, uint8_t* guest_mem, uint64_t entry_sp) : B(fz), mem(guest_mem), frame_hi(entry_sp) {
        for (int i = 0; i < 32; i++) v[i] = _mm_setzero_ps();
    }

    bool ok() const { return B.ok() && G.ok && why == Why::none; }

    // ---- memory ----
    bool in_frame(uint64_t a, uint32_t n) const { return a >= frame_hi - kFrame && a + n <= frame_hi; }
    void set_rec(uint64_t a) { rec0 = a; }   // the overlays hold only what the body wrote (guest bytes are read in place)
    void set_sol(uint64_t a) { sol0 = a; }
    void ld(uint64_t a, void* out, uint32_t n) const {
        if (in_frame(a, n)) {
            std::memcpy(out, frame + (a - (frame_hi - kFrame)), n);
            return;
        }
        std::memcpy(out, mem + a, n);
        uint8_t* o = static_cast<uint8_t*>(out);
        if (rec0 && a + n > rec0 && a < rec0 + kRec) {
            for (uint32_t k = 0; k < n; k++) {
                const uint64_t i = a + k - rec0;
                if (a + k >= rec0 && i < kRec && rec_dirty[i]) o[k] = rec[i];
            }
        }
        if (sol0 && a + n > sol0 && a < sol0 + kSolver) {
            for (uint32_t k = 0; k < n; k++) {
                const uint64_t i = a + k - sol0;
                if (a + k >= sol0 && i < kSolver && sol_dirty[i]) o[k] = sol[i];
            }
        }
    }
    void st(uint64_t a, const void* p, uint32_t n) {
        if (in_frame(a, n)) {
            std::memcpy(frame + (a - (frame_hi - kFrame)), p, n);
        } else if (rec0 && a >= rec0 && a + n <= rec0 + kRec) {
            std::memcpy(rec + (a - rec0), p, n);
            std::memset(rec_dirty + (a - rec0), 1, n);
        } else if (sol0 && a >= sol0 && a + n <= sol0 + kSolver) {
            std::memcpy(sol + (a - sol0), p, n);
            std::memset(sol_dirty + (a - sol0), 1, n);
        } else if (nj < kJournal && n <= 16) {
            jr[nj].a = a;
            jr[nj].n = n;
            std::memcpy(jr[nj].d, p, n);
            nj++;
        } else {
            why = Why::store;
        }
    }
    uint64_t ld8(uint64_t a) const { uint8_t t; ld(a, &t, 1); return t; }
    uint64_t ld16(uint64_t a) const { uint16_t t; ld(a, &t, 2); return t; }
    uint64_t ld32(uint64_t a) const { uint32_t t; ld(a, &t, 4); return t; }
    uint64_t ld64(uint64_t a) const { uint64_t t; ld(a, &t, 8); return t; }
    uint64_t ldsw(uint64_t a) const { return (uint64_t)(int64_t)(int32_t)ld32(a); }
    F4 ld128(uint64_t a) const { alignas(16) uint8_t t[16]; ld(a, t, 16); return _mm_load_ps((const float*)t); }
    F4 ld64v(uint64_t a) const { uint64_t t = ld64(a); return _mm_castsi128_ps(_mm_cvtsi64_si128((long long)t)); }
    F4 ld32v(uint64_t a) const { uint32_t t = (uint32_t)ld32(a); return _mm_castsi128_ps(_mm_cvtsi32_si128((int)t)); }
    void st8(uint64_t a, uint64_t t) { uint8_t b = (uint8_t)t; st(a, &b, 1); }
    void st16(uint64_t a, uint64_t t) { uint16_t b = (uint16_t)t; st(a, &b, 2); }
    void st32(uint64_t a, uint64_t t) { uint32_t b = (uint32_t)t; st(a, &b, 4); }
    void st64(uint64_t a, uint64_t t) { st(a, &t, 8); }
    void st128(uint64_t a, F4 t) { alignas(16) uint8_t b[16]; _mm_store_ps((float*)b, t); st(a, b, 16); }
    void st64v(uint64_t a, F4 t) { uint64_t b = (uint64_t)_mm_cvtsi128_si64(_mm_castps_si128(t)); st(a, &b, 8); }
    void st32v(uint64_t a, F4 t) { uint32_t b = (uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(t)); st(a, &b, 4); }
    template <int I> void st16lane(uint64_t a, F4 t) {
        alignas(16) uint16_t h[8];
        _mm_store_ps((float*)h, t);
        st(a, &h[I], 2);
    }

    // the stores that go to the guest: calls f(address, bytes, n) in order for each run of the overlays and each journal entry
    template <class Fn> void commit(Fn&& f) {
        for (uint32_t i = 0; i < kRec;) {
            if (!rec_dirty[i]) { i++; continue; }
            uint32_t j = i;
            while (j < kRec && rec_dirty[j]) j++;
            f(rec0 + i, rec + i, j - i);
            i = j;
        }
        for (uint32_t i = 0; i < kSolver;) {
            if (!sol_dirty[i]) { i++; continue; }
            uint32_t j = i;
            while (j < kSolver && sol_dirty[j]) j++;
            f(sol0 + i, sol + i, j - i);
            i = j;
        }
        for (uint32_t i = 0; i < nj; i++) f(jr[i].a, jr[i].d, jr[i].n);
    }

    // ---- flags ----
    void flags_sub(uint64_t a, uint64_t b, bool w) {
        if (w) {
            const uint32_t x32 = (uint32_t)a, y32 = (uint32_t)b, r = x32 - y32;
            fN = r >> 31; fZ = r == 0; fC = x32 >= y32; fV = (((x32 ^ y32) & (x32 ^ r)) >> 31) != 0;
        } else {
            const uint64_t r = a - b;
            fN = r >> 63; fZ = r == 0; fC = a >= b; fV = (((a ^ b) & (a ^ r)) >> 63) != 0;
        }
    }
    void flags_logic(uint64_t r, bool w) {
        fN = w ? ((uint32_t)r >> 31) : (r >> 63);
        fZ = w ? (uint32_t)r == 0 : r == 0;
        fC = false; fV = false;
    }
    bool cond(int c) const {   // 0 eq 1 ne 2 hs 3 lo 4 mi 5 pl 6 vs 7 vc 8 hi 9 ls 10 ge 11 lt 12 gt 13 le
        switch (c) {
            case 0: return fZ;
            case 1: return !fZ;
            case 2: return fC;
            case 3: return !fC;
            case 4: return fN;
            case 5: return !fN;
            case 6: return fV;
            case 7: return !fV;
            case 8: return fC && !fZ;
            case 9: return !fC || fZ;
            case 10: return fN == fV;
            case 11: return fN != fV;
            case 12: return !fZ && fN == fV;
            default: return fZ || fN != fV;
        }
    }
    void back() { if (++steps > kMaxBack) why = Why::loop; }
    uint64_t where = 0;
    void callout(uint64_t pc) { why = Why::callout; where = pc; }

    // ---- lane helpers ----
    static F4 zero() { return _mm_setzero_ps(); }
    static F4 s1(float f) { return _mm_set_ss(f); }
    static F4 d1(double d) { return _mm_castpd_ps(_mm_set_sd(d)); }
    static float lf(F4 a) { return _mm_cvtss_f32(a); }
    static double ldb(F4 a) { return _mm_cvtsd_f64(_mm_castps_pd(a)); }
    static uint32_t lbits(F4 a) { return (uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(a)); }
    static uint64_t dbits(F4 a) { return (uint64_t)_mm_cvtsi128_si64(_mm_castps_si128(a)); }
    static F4 from32(uint32_t b) { return _mm_castsi128_ps(_mm_cvtsi32_si128((int)b)); }
    static F4 from64(uint64_t b) { return _mm_castsi128_ps(_mm_cvtsi64_si128((long long)b)); }
    static F4 lo64(F4 a) { return _mm_castsi128_ps(_mm_move_epi64(_mm_castps_si128(a))); }
    static F4 lo32(F4 a) { return _mm_move_ss(_mm_setzero_ps(), a); }
    template <int I> static F4 bc(F4 a) { return _mm_shuffle_ps(a, a, _MM_SHUFFLE(I, I, I, I)); }
    template <int I> static uint32_t lane_bits(F4 a) {
        return (uint32_t)_mm_extract_epi32(_mm_castps_si128(a), I);
    }
    // vD.s[I] = vS.s[J]
    template <int I, int J> static F4 ins_s(F4 d, F4 s) { return _mm_insert_ps(d, s, (J << 6) | (I << 4)); }
    template <int I> static F4 ins_w(F4 d, uint32_t w) {
        return _mm_castsi128_ps(_mm_insert_epi32(_mm_castps_si128(d), (int)w, I));
    }
    // vD.d[I] = vS.d[J]
    template <int I, int J> static F4 ins_d(F4 d, F4 s) {
        const __m128d dd = _mm_castps_pd(d), ss = _mm_castps_pd(s);
        const __m128d e = J ? _mm_unpackhi_pd(ss, ss) : ss;
        return _mm_castpd_ps(I ? _mm_unpacklo_pd(dd, e) : _mm_move_sd(dd, e));
    }
    template <int N> static F4 ext(F4 a, F4 b) {   // EXT .16b #N
        return _mm_castsi128_ps(_mm_alignr_epi8(_mm_castps_si128(b), _mm_castps_si128(a), N));
    }
    template <int N> static F4 ext8b(F4 a, F4 b) {   // EXT .8b #N (low halves; the high half zero)
        const __m128i t = _mm_unpacklo_epi64(_mm_castps_si128(a), _mm_castps_si128(b));
        return lo64(_mm_castsi128_ps(_mm_srli_si128(t, N)));
    }
    static F4 zip1_2s(F4 a, F4 b) { return lo64(_mm_unpacklo_ps(a, b)); }
    static F4 zip2_2s(F4 a, F4 b) {
        const F4 z = _mm_unpacklo_ps(a, b);
        return lo64(_mm_movehl_ps(z, z));
    }
    static F4 andv(F4 a, F4 b) { return _mm_and_ps(a, b); }
    static F4 orv(F4 a, F4 b) { return _mm_or_ps(a, b); }
    static F4 xorv(F4 a, F4 b) { return _mm_xor_ps(a, b); }
    static F4 bicv(F4 a, F4 b) { return _mm_andnot_ps(b, a); }
    static F4 ornv(F4 a, F4 b) { return _mm_or_ps(a, _mm_xor_ps(b, _mm_castsi128_ps(_mm_set1_epi32(-1)))); }
    static F4 notv(F4 a) { return _mm_xor_ps(a, _mm_castsi128_ps(_mm_set1_epi32(-1))); }
    // BSL: d = (d & n) | (~d & m); BIT: d = (n & m) | (d & ~m); BIF: d = (n & ~m) | (d & m)
    static F4 bsl(F4 d, F4 n, F4 m) { return _mm_or_ps(_mm_and_ps(d, n), _mm_andnot_ps(d, m)); }
    static F4 bit(F4 d, F4 n, F4 m) { return _mm_or_ps(_mm_and_ps(n, m), _mm_andnot_ps(m, d)); }
    static F4 bif(F4 d, F4 n, F4 m) { return _mm_or_ps(_mm_andnot_ps(m, n), _mm_and_ps(m, d)); }
    static F4 tbl1(F4 table, F4 idx) {
        alignas(16) uint8_t t[16], i[16], r[16];
        _mm_store_ps((float*)t, table);
        _mm_store_ps((float*)i, idx);
        for (int k = 0; k < 16; k++) r[k] = i[k] < 16 ? t[i[k]] : 0;
        return _mm_load_ps((const float*)r);
    }
    static F4 cmeq4(F4 a, F4 b) { return _mm_castsi128_ps(_mm_cmpeq_epi32(_mm_castps_si128(a), _mm_castps_si128(b))); }
    static F4 add4i(F4 a, F4 b) { return _mm_castsi128_ps(_mm_add_epi32(_mm_castps_si128(a), _mm_castps_si128(b))); }
    static F4 neg4(F4 a) { return _mm_xor_ps(a, _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u))); }
    static F4 neg2(F4 a) { return lo64(neg4(a)); }
    static F4 negs(F4 a) { return lo32(neg4(a)); }
    static F4 negd(F4 a) { return lo64(_mm_xor_ps(a, _mm_castsi128_ps(_mm_set_epi32(0, 0, (int)0x80000000u, 0)))); }
    // SHRN .4h, .4s, #N: each 32-bit lane shifted right and narrowed to 16 bits, in the low 64 bits
    template <int N> static F4 shrn4h(F4 a) {
        const __m128i s = _mm_srli_epi32(_mm_castps_si128(a), N);
        const __m128i m = _mm_and_si128(s, _mm_set1_epi32(0xffff));
        return lo64(_mm_castsi128_ps(_mm_packus_epi32(m, m)));
    }
    // SSRA .2s #N: d += (signed) a >> N, in the low 64 bits
    template <int N> static F4 ssra2s(F4 d, F4 a) {
        return lo64(_mm_castsi128_ps(_mm_add_epi32(_mm_castps_si128(d), _mm_srai_epi32(_mm_castps_si128(a), N))));
    }

    // ---- floating point, the guest's operations under the exactness rules ----
    static M4 kL(int m) { return hl::math::lanes(m); }
    F4 fadd4(F4 a, F4 b) { return B.add(a, b); }
    F4 fsub4(F4 a, F4 b) { return B.sub(a, b); }
    F4 fmul4(F4 a, F4 b) { return B.mul(a, b); }
    F4 fadd2(F4 a, F4 b) { return lo64(B.add(a, b, kL(3))); }
    F4 fsub2(F4 a, F4 b) { return lo64(B.sub(a, b, kL(3))); }
    F4 fmul2(F4 a, F4 b) { return lo64(B.mul(a, b, kL(3))); }
    F4 fadds(F4 a, F4 b) { return lo32(B.add(a, b, kL(1))); }
    F4 fsubs(F4 a, F4 b) { return lo32(B.sub(a, b, kL(1))); }
    F4 fmuls(F4 a, F4 b) { return lo32(B.mul(a, b, kL(1))); }
    F4 faddp2(F4 a, F4 b) {   // (a0 + a1, b0 + b1)
        const F4 e = _mm_shuffle_ps(a, b, _MM_SHUFFLE(0, 0, 0, 0)), o = _mm_shuffle_ps(a, b, _MM_SHUFFLE(1, 1, 1, 1));
        const F4 ee = _mm_shuffle_ps(e, e, _MM_SHUFFLE(3, 3, 2, 0)), oo = _mm_shuffle_ps(o, o, _MM_SHUFFLE(3, 3, 2, 0));
        return lo64(B.add(ee, oo, kL(3)));
    }
    // FDIV by lane: a zero divisor is not a failure (the body masks the lane afterwards); the lane holds what Arm gives (an
    // infinity, or the default NaN with IOC for 0 / 0). Arm also raises DZC for x / 0, which the translation does not (its fast
    // path takes an infinite quotient as it is): we follow the translation, which is what the replay check compares with
    F4 fdiv_lanes(F4 a, F4 b, int mask) {
        using namespace hl::math;
        const M4 zd = hl::math::vec_detail::zero(ib(b));
        const M4 live = _mm_andnot_si128(zd, kL(mask));
        F4 t = B.div(a, b, live);
        const int zm = _mm_movemask_ps(fb(_mm_and_si128(zd, kL(mask))));
        if (zm) {
            const M4 za = hl::math::vec_detail::zero(ib(a));
            const M4 bad = _mm_and_si128(_mm_and_si128(zd, kL(mask)), hl::math::vec_detail::nan(ib(a)));
            B.give_up(bad, kL(15));
            const M4 nzn = _mm_andnot_si128(za, _mm_and_si128(zd, kL(mask)));   // x / 0
            const M4 zz = _mm_and_si128(za, _mm_and_si128(zd, kL(mask)));        // 0 / 0
            (void)nzn;   // x / 0: the translation (a64_fpx_nat_div32: an infinite quotient is taken as it is) raises nothing, so neither do we
            if (!_mm_testz_si128(zz, zz)) fpsr_or |= 1;
            const M4 sgn = _mm_and_si128(_mm_xor_si128(ib(a), ib(b)), _mm_set1_epi32((int)0x80000000u));
            const M4 inf = _mm_or_si128(sgn, _mm_set1_epi32(0x7f800000));
            t = fb(sel(nzn, inf, ib(t)));
            t = fb(sel(zz, _mm_set1_epi32(0x7fc00000), ib(t)));
        }
        return t;
    }
    static M4 sel(M4 m, M4 a, M4 b) { return hl::math::vec_detail::sel(m, a, b); }
    F4 fdiv4(F4 a, F4 b) { return fdiv_lanes(a, b, 15); }
    F4 fdivs(F4 a, F4 b) { return lo32(fdiv_lanes(a, b, 1)); }
    F4 fsqrt4(F4 a) { return B.sqrt(a, kL(15)); }
    F4 fmin4(F4 a, F4 b) { return B.min(a, b); }
    F4 fmax4(F4 a, F4 b) { return B.max(a, b); }
    // compares (masks): a NaN lane is false
    F4 fcmgt4(F4 a, F4 b) { return fb(B.gt(a, b, kL(15))); }
    F4 fcmgt2(F4 a, F4 b) { return lo64(fb(B.gt(a, b, kL(3)))); }
    F4 fcmge4(F4 a, F4 b) {
        B.give_up(B.fz_operands(ib(a), ib(b)), kL(15));
        return _mm_cmpge_ps(a, b);
    }
    F4 fcmeqz4(F4 a) { return fb(B.eqz(a, kL(15))); }
    static M4 ib(F4 x) { return hl::math::ib(x); }
    static F4 fb(M4 x) { return hl::math::fb(x); }
    // FCVTZS .4s: toward zero, saturating (a value outside the int range gives up: Arm raises IOC)
    F4 fcvtzs4(F4 a) {
        alignas(16) float f[4];
        alignas(16) int32_t r[4];
        _mm_store_ps(f, a);
        for (int k = 0; k < 4; k++) {
            const float ff = G.in(f[k]);
            if (!(ff > -2147483648.0f && ff < 2147483648.0f)) G.fail(hl::math::Why::in_nan_inf, hl::math::bits(ff), 0, 0);
            r[k] = (int32_t)ff;
        }
        return _mm_load_ps((const float*)r);
    }
    F4 scvtfs(uint32_t w) {
        const int32_t i = (int32_t)w;
        if (i > (1 << 24) || i < -(1 << 24)) G.fail(hl::math::Why::in_nan_inf, w, 0, 0);
        return s1((float)i);
    }
    // doubles and the conversions
    F4 fadd_d(F4 a, F4 b) { return d1(G.add(ldb(a), ldb(b))); }
    F4 fsub_d(F4 a, F4 b) { return d1(G.sub(ldb(a), ldb(b))); }
    F4 fcvt_ds(F4 s) { return d1((double)G.in(lf(s))); }
    F4 fcvt_sd(F4 d) { return s1(G.narrow(ldb(d))); }
    // FCMP: sets NZCV (a NaN or an infinity gives up)
    void fcmp_f(float a, float b) {
        G.in(a); G.in(b);
        if (a < b) { fN = true; fZ = false; fC = false; fV = false; }
        else if (a == b) { fN = false; fZ = true; fC = true; fV = false; }
        else { fN = false; fZ = false; fC = true; fV = false; }
    }
    void fcmp_d(double a, double b) {
        G.in(a); G.in(b);
        if (a < b) { fN = true; fZ = false; fC = false; fV = false; }
        else if (a == b) { fN = false; fZ = true; fC = true; fV = false; }
        else { fN = false; fZ = false; fC = true; fV = false; }
    }
};

}   // namespace hl::physics

#endif
