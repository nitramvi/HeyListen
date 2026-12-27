// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) RESCUE6: the register-level body of guest 0x8173b340, the expanding-polytope penetration query over a work object `o`
   (notes: docs/native-engine/b2-rescue6.md). Header only, so that tests/test_epa_oracle.py compiles it over the REAL lifted text.
   It needs from the including file: Ctx, GP(), hl_replay_store, hl_translated, HOS_WRITTEN (host/hl_replay.h), and EPA_OK(a, n) (hl_game_ok in the engine).

   Our words, not the guest's: the function asks two shapes (virtual slot +8) for their boxes and sets tolerances from the box sizes and the centre
   distance (a bit-trick square-root estimate), asks the GJK helper 0x81738fa0 whether the shapes overlap (no: the closest feature is read back from
   the work object), else grows a polytope of Minkowski-difference points: the face with the largest key is asked for a support point (virtual slot 0), the
   point is accepted or the face's plane is refined in binary64, and the helpers 0x8173a220 / 0x8173a5c0 / 0x8173ae00 (all stay translated, called back)
   update the face lists; the end copies the closest vertex / edge / face points to the two output arrays.

   Exactness: every float operation is the game's in the game's order. The x86 operations agree with the Arm ones bit for bit except on NaN, infinity,
   overflow, subnormal and invalid cases: the host MXCSR follows FPCR.FZ (FTZ|DAZ), its flags are cleared and read back, and any of invalid / denormal /
   divide-by-zero / overflow / underflow, or a NaN reaching a comparison, makes the call DECLINE. Before the first store a decline leaves no trace. After
   it (the translated GJK and the polytope helpers have written the object) the object is put back from a snapshot of o[0 .. 0x4e40) and the call
   declines: the translated function then runs from the start (the helpers are deterministic given memory). The stack frame below the entry sp is dead
   stack: only the buffers the callees read are written (plain stores). A decline after the snapshot is counted `late`. */
#ifndef HL_EPA_BODY_H
#define HL_EPA_BODY_H
#include <immintrin.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#define EPA_FZ (1ull << 24)
#define EPA_OBJ 0x4e40u        /* the object's size: every access of the function lies in o[0 .. 0x4e40) */
#define EPA_MAXFACES 128
#define EPA_ROUND_FLAGS 0x1fu  /* MXCSR IE, DE, ZE, OE, UE (PE, bit 5, is the usual inexact) */

enum { EPA_WHY_NONE, EPA_WHY_FPCR, EPA_WHY_RANGE, EPA_WHY_FLAGS_EARLY, EPA_WHY_LATE_FLAGS, EPA_WHY_LATE_NAN, EPA_WHY_LATE_BAD, EPA_WHY_NOTARGET, EPA_WHY_N };
enum { EPA_P_NONOVERLAP, EPA_P_VERTEX0, EPA_P_FACE_CAP, EPA_P_FACE_DONE, EPA_P_EDGE_DONE, EPA_P_REFINE, EPA_P_ACCEPT, EPA_P_SPLIT_V1, EPA_P_SPLIT_LIST,
       EPA_P_NEWBRANCH, EPA_P_STATE8, EPA_P_STATE8_FAR, EPA_P_CAPPED, EPA_P_LOOPS, EPA_P_MODE1, EPA_P_MODE2, EPA_P_MODE3, EPA_P_N };
typedef struct HlEpaCounters { volatile int64_t calls, answered, why[EPA_WHY_N], path[EPA_P_N]; } HlEpaCounters;

/* the oracle test's mutants (tests/test_epa_oracle.py): -DEPA_MUTANT=n changes one formula; 0 (the default) is the body */
#ifndef EPA_MUTANT
#define EPA_MUTANT 0
#endif
#define EPA_MUT(n) (EPA_MUTANT == (n))

typedef __m128 EpaV;

typedef struct EpaCtx {
    Ctx w;              /* the working registers: callbacks run on this copy */
    uint64_t o, F;      /* the work object; the callees' stack pointer (the entry sp minus the guest's frame) */
    uint32_t orig, mine;/* MXCSR at entry; the one this body computes under */
    uint32_t acc;       /* flags seen so far (OR of MXCSR flags before each callback) */
    int why;            /* first reason to decline (0: none) */
    int snapped;        /* the snapshot is taken: a decline now rolls the object back */
    HlEpaCounters *cnt;
} EpaCtx;

static _Thread_local uint8_t epa_snap[EPA_OBJ];

static inline uint32_t epa_g32(uint64_t a) { uint32_t v; memcpy(&v, GP(a), 4); return v; }
static inline uint64_t epa_g64(uint64_t a) { uint64_t v; memcpy(&v, GP(a), 8); return v; }
static inline uint32_t epa_g16(uint64_t a) { uint16_t v; memcpy(&v, GP(a), 2); return v; }
static inline float epa_gf(uint64_t a) { float v; memcpy(&v, GP(a), 4); return v; }
static inline EpaV epa_gv(uint64_t a) { return _mm_loadu_ps((const float *)GP(a)); }
static inline void epa_s8(uint64_t a, uint32_t v) { uint8_t x = (uint8_t)v; hl_replay_store(a, &x, 1); }
static inline void epa_s16(uint64_t a, uint32_t v) { uint16_t x = (uint16_t)v; hl_replay_store(a, &x, 2); }
static inline void epa_s32(uint64_t a, uint32_t v) { hl_replay_store(a, &v, 4); }
static inline void epa_sf(uint64_t a, float v) { hl_replay_store(a, &v, 4); }
static inline void epa_sv(uint64_t a, EpaV v) { float f[4]; _mm_storeu_ps(f, v); hl_replay_store(a, f, 16); }
static inline void epa_sd(uint64_t a, double v) { hl_replay_store(a, &v, 8); }
static inline void epa_stack(uint64_t a, EpaV v) { _mm_storeu_ps((float *)GP(a), v); }   /* dead stack: not logged, not marked */
static inline float epa_lane(EpaV v, int i) { float f[4]; _mm_storeu_ps(f, v); return f[i]; }
static inline uint32_t epa_bits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static inline float epa_fl(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static inline EpaV epa_neg(EpaV v) { return _mm_xor_ps(v, _mm_set1_ps(-0.0f)); }
static inline float epa_neg1(float f) { return epa_fl(epa_bits(f) ^ 0x80000000u); }
/* (v4s) the guest's (l0 + l1) + l2 of a product vector: FADDP, then the third lane added */
static inline float epa_sum3(EpaV p) { float f[4]; _mm_storeu_ps(f, p); return EPA_MUT(1) ? f[0] + (f[1] + f[2]) : (f[0] + f[1]) + f[2]; }
/* the square-root estimate of the guest: 0x1fbb4000 + (bits >>s 1) */
static inline float epa_est(float x) { return epa_fl((EPA_MUT(2) ? 0x1fbb4001u : 0x1fbb4000u) + (uint32_t)((int32_t)epa_bits(x) >> 1)); }
/* R * w with R's rows r0, r1, r2: lane i = r_i.x * w.x + r_i.y * w.y + r_i.z * w.z in the game's order z + (x + y); lane 3 is 0 (the guest's is unused or replaced) */
static inline EpaV epa_mat3(EpaV r0, EpaV r1, EpaV r2, EpaV w) {
    float a[4], b[4], c[4], v[4];
    _mm_storeu_ps(a, r0); _mm_storeu_ps(b, r1); _mm_storeu_ps(c, r2); _mm_storeu_ps(v, w);
    const EpaV c0 = _mm_setr_ps(a[0], b[0], c[0], 0.0f), c1 = _mm_setr_ps(a[1], b[1], c[1], 0.0f), c2 = _mm_setr_ps(a[2], b[2], c[2], 0.0f);
    const EpaV t = _mm_add_ps(_mm_mul_ps(c0, _mm_set1_ps(v[0])), _mm_mul_ps(c1, _mm_set1_ps(v[1])));
    if (EPA_MUT(5)) return _mm_add_ps(_mm_add_ps(_mm_mul_ps(c0, _mm_set1_ps(v[0])), _mm_mul_ps(c2, _mm_set1_ps(v[2]))), _mm_mul_ps(c1, _mm_set1_ps(v[1])));
    return _mm_add_ps(_mm_mul_ps(c2, _mm_set1_ps(v[2])), t);
}
static inline EpaV epa_lanes_mul(EpaV v, float s) { return _mm_mul_ps(v, _mm_set1_ps(s)); }

#define EPA_FAIL(e, w) do { if (!(e)->why) (e)->why = (w); } while (0)
/* a NaN reaching a comparison: Arm's flags and x86's differ in what follows: decline */
static inline int epa_nan(EpaCtx *e, float a, float b) {
    if (a != a || b != b) { EPA_FAIL(e, e->snapped ? EPA_WHY_LATE_NAN : EPA_WHY_FLAGS_EARLY); return 1; }
    return 0;
}
/* FMAX of the guest on two ordinary floats: +0 above -0 */
static inline float epa_fmax(EpaCtx *e, float a, float b) {
    if (epa_nan(e, a, b)) return 0.0f;
    if (a == b) return epa_fl(epa_bits(a) & epa_bits(b));   /* both zero: positive unless both negative */
    return EPA_MUT(6) ? (a < b ? a : b) : (a > b ? a : b);
}

/* a call back into translated code: the working registers x0..x5, sp = the callees' frame; MXCSR as the translation runs it (entry's) around the call */
static int epa_call(EpaCtx *e, uint64_t target, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5) {
    const A64Fn f = hl_translated(target);
    if (!f) { EPA_FAIL(e, EPA_WHY_NOTARGET); return 0; }
    e->acc |= (uint32_t)_mm_getcsr() & 0x3fu;
    _mm_setcsr(e->orig);
    Ctx *w = &e->w;
    w->x[0] = a0; w->x[1] = a1; w->x[2] = a2; w->x[3] = a3; w->x[4] = a4; w->x[5] = a5;
    w->x[31] = e->F;
    w->x[29] = e->F + 0x100;
    f(w);
    _mm_setcsr(e->mine);
    return 1;
}

static inline int epa_in(const EpaCtx *e, uint64_t a, uint64_t n) { return a >= e->o && a + n <= e->o + EPA_OBJ; }

/* ---- the body. 1 answered (c as the guest leaves it), 0 declined (c untouched; after the snapshot the object is put back) ---- */
static int b2r6_epa_body(Ctx *c, HlEpaCounters *cnt) {
    if (c->fpcr & ~EPA_FZ) { cnt->why[EPA_WHY_FPCR]++; return 0; }
    EpaCtx E;
    EpaCtx *const e = &E;
    e->o = c->x[0];
    e->why = 0; e->snapped = 0; e->acc = 0; e->cnt = cnt;
    const uint64_t o = e->o, out = c->x[1];
    const uint64_t sp = c->x[31];
    e->F = sp - 0x160;
    if (!EPA_OK(o, EPA_OBJ) || !EPA_OK(out, 0x24) || !EPA_OK(0x84cbe428ULL, 8) || (sp & 0xf) || !EPA_OK(e->F - 0x400, 0x400 + 0x160)) { cnt->why[EPA_WHY_RANGE]++; return 0; }
    const uint64_t K = epa_g64(0x84cbe428ULL);
    const uint64_t o0 = epa_g64(o), oA = epa_g64(o + 8), oB = epa_g64(o + 0x10);
    const uint64_t arrA = epa_g64(o + 0x70), arrB = epa_g64(o + 0x78);
    if (!EPA_OK(K, 0x260) || !EPA_OK(o0, 8) || !EPA_OK(arrA, 0x30) || !EPA_OK(arrB, 0x30)) { cnt->why[EPA_WHY_RANGE]++; return 0; }
    const uint64_t vt = epa_g64(o0);
    if (!EPA_OK(vt, 16)) { cnt->why[EPA_WHY_RANGE]++; return 0; }
    /* the outputs must not alias the object (the guest's reads and writes are interleaved: not modelled) */
    if ((out + 0x24 > o && out < o + EPA_OBJ) || (arrA + 0x30 > o && arrA < o + EPA_OBJ) || (arrB + 0x30 > o && arrB < o + EPA_OBJ)) { cnt->why[EPA_WHY_RANGE]++; return 0; }
    const uint64_t vbox = epa_g64(vt + 8), vsup = epa_g64(vt);
    e->w = *c;
    e->orig = (uint32_t)_mm_getcsr();
    e->mine = 0x1f80u | ((c->fpcr & EPA_FZ) ? 0x8040u : 0u);
    _mm_setcsr(e->mine);
    int ret = 0;

    /* ---- the prologue's pure part: two box queries, tolerances ---- */
    const uint64_t BA = e->F + 0xc0, BB = e->F + 0xa0;   /* the two box buffers: min, max (the guest's x29-0x40 and x29-0x60) */
    const EpaV kbox = epa_gv(K + 0x250), kneg = epa_neg(kbox);
    epa_stack(BA, kbox); epa_stack(BA + 16, kneg);
    if (!epa_call(e, vbox, o0, oA, BA, 0, 0, 0)) goto decline_early;
    const EpaV minA = epa_gv(BA), maxA = epa_gv(BA + 16);
    const EpaV extA = _mm_sub_ps(maxA, minA);
    const EpaV k150 = epa_gv(K + 0x150);
    const EpaV half = _mm_shuffle_ps(k150, k150, _MM_SHUFFLE(1, 0, 1, 0));   /* dup of the low 64 bits */
    const EpaV ctrA = _mm_mul_ps(_mm_add_ps(maxA, minA), half);
    epa_stack(BB, kbox); epa_stack(BB + 16, kneg);
    if (!epa_call(e, vbox, o0, oB, BB, 0, 0, 0)) goto decline_early;
    const EpaV minB = epa_gv(BB), maxB = epa_gv(BB + 16);
    const EpaV extB = _mm_sub_ps(maxB, minB);
    const EpaV ctrB = _mm_mul_ps(half, _mm_add_ps(maxB, minB));
    const EpaV R0 = epa_gv(o + 0x20), R1 = epa_gv(o + 0x30), R2 = epa_gv(o + 0x40), T = epa_gv(o + 0x50);
    const EpaV rot = epa_mat3(R0, R1, R2, _mm_sub_ps(ctrB, T));
    const float sA = epa_est(epa_sum3(_mm_mul_ps(extA, extA))), sB = epa_est(epa_sum3(_mm_mul_ps(extB, extB)));
    const float sAB = sA + sB;
    float k0 = epa_lane(k150, 0) * sAB, k1 = epa_lane(k150, 1) * sAB;
    const float dist = epa_est(epa_sum3(_mm_mul_ps(_mm_sub_ps(ctrA, rot), _mm_sub_ps(ctrA, rot))));
    const float scale = epa_fl(0x3f83d70au), eps23 = epa_fl(0x34000000u);
    const float d0 = (EPA_MUT(11) ? (dist + k0) * scale * 1.0000001f : (k0 + dist) * scale), d1 = (k1 + dist) * scale;
    const float tol0 = epa_gf(o + 0x60), tol1 = epa_gf(o + 0x64);
    float lim = (1024.0f * tol0) * 1024.0f;
    if (epa_nan(e, d0, lim)) goto decline_early;
    const float pick = d0 > lim ? d0 : lim;
    const float p = epa_fl(epa_bits(pick) & 0x7f800000u);
    float a3 = p * 4.0f;
    const float a6 = p * 6.0f;
    const float a36 = a6 * a6;
    a3 = a3 * eps23;
    const float cube0 = (d0 * (d0 * d0)) * 16.0f * eps23, cube1 = (d1 * (d1 * d1)) * 16.0f * eps23;
    const float m2 = a3 + a3;
    const float m0 = epa_fmax(e, tol0, m2), m1 = epa_fmax(e, tol1, m2);
    const float m0s = m0 * m0, m1s = m1 * m1;
    if (e->why) goto decline_early;
    {
        const uint32_t fl = (uint32_t)_mm_getcsr() & EPA_ROUND_FLAGS;
        if (fl || e->acc & EPA_ROUND_FLAGS) { EPA_FAIL(e, EPA_WHY_FLAGS_EARLY); goto decline_early; }
    }

    /* ---- the first stores: the snapshot first ---- */
    memcpy(epa_snap, GP(o), EPA_OBJ);
    e->snapped = 1;
    epa_s32(o + 0xc0, 0);
    epa_s32(o + 0xd58, 0);
    epa_s32(o + 0x4de8, 8);
    epa_sf(o + 0xb0, a3);
    {
        float t[4];
        t[0] = t[1] = t[2] = t[3] = a6;
        hl_replay_store(o + 0x90, t, 16);
        t[0] = t[1] = t[2] = t[3] = a36;
        hl_replay_store(o + 0xa0, t, 16);
        float u[2] = {cube0, cube1};
        hl_replay_store(o + 0xb8, u, 8);
        float m[4] = {m0, m1, m0s, m1s};
        hl_replay_store(o + 0x60, m, 16);
    }
    /* the pointers the guest keeps in registers */
    const uint64_t PA = o + 0xd0, PB = o + 0x4d0, PW = o + 0x8d0, FREC = o + 0xd60, FPT = o + 0x1560, FNRM = o + 0x1d60, KEYS = o + 0x2760,
                   FLAGS = o + 0x2b60, FARR = o + 0x2960, FINV = o + 0x2560, PLQ = o + 0x2be0, PLR = o + 0x3be0, LINK = o + 0x4be4, SILH = o + 0xcd4;
    const uint64_t SKEY = o + 0x4de8;   /* state word */
    const float K60 = epa_gf(K + 0x60);

    /* ---- GJK ---- */
    if (!epa_call(e, 0x81738fa0ULL, o, 0, 0, 0, 0, 0)) goto fail;
    if (!(e->w.x[0] & 1)) {   /* no overlap: read the closest feature back */
        cnt->path[EPA_P_NONOVERLAP]++;
        goto output;
    }

    /* ---- the main loop ---- */
    for (;;) {
        cnt->path[EPA_P_LOOPS]++;
        if (e->why) goto fail;
        const int32_t F = (int32_t)epa_g32(o + 0xd58);
        if (F < 0 || F > EPA_MAXFACES) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
        float best = epa_gf(KEYS);
        int32_t idx = 0;
        for (int32_t i = 1; i < F; i++) {
            const float k = epa_gf(KEYS + 4u * (uint32_t)i);
            if (epa_nan(e, k, best)) goto fail;
            if (k > best) { best = k; idx = i; }
        }
        if (epa_nan(e, best, 0.0f)) goto fail;
        if (best < 0.0f) epa_s32(SKEY, 1);
        const uint32_t flag0 = *(const uint8_t *)GP(FLAGS + (uint32_t)idx);   /* the guest's w28 */
        const uint64_t nrm = FNRM + 16u * (uint32_t)idx;
        uint32_t ws;   /* the state word as the guest holds it in w8 at baa0 */
        const int32_t count = (int32_t)epa_g32(o + 0xc0);
        if (count > 0x3f) {
            cnt->path[EPA_P_CAPPED]++;
            ws = epa_g32(SKEY);
            goto L_baa0;
        }
        if (count < 0) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
        {
            const EpaV facept = epa_gv(FPT + 16u * (uint32_t)idx);
            const EpaV six = epa_gv(o + 0x90);
            epa_stack(BB, epa_gv(nrm));
            const EpaV fpm = _mm_sub_ps(facept, six);
            if (!epa_call(e, vsup, o0, oA, BB, oB, o + 0x20, BA)) goto fail;
            const EpaV pA = epa_gv(BA), pB = epa_gv(BA + 16);
            EpaV wb = epa_mat3(R0, R1, R2, _mm_sub_ps(pB, T));
            {
                float t[4];
                _mm_storeu_ps(t, wb);
                t[3] = epa_lane(pB, 3);
                wb = _mm_loadu_ps(t);
            }
            const EpaV W = _mm_sub_ps(pA, wb);
            const EpaV dirv = epa_gv(BB);   /* (the guest reloads it from the frame) */
            const float dir2 = epa_sum3(_mm_mul_ps(dirv, dirv));
            const float num = epa_sum3(_mm_mul_ps(dirv, _mm_sub_ps(W, fpm)));
            const float sq = sqrtf(dir2);
            const float inv = K60 / sq;
            const float s3 = inv * num;
            const uint32_t state = epa_g32(SKEY);
            ws = state;
            const float tol = epa_gf(o + 0x60);
            int accept = 0, face = 0;
            if (state == 8) {
                cnt->path[EPA_P_STATE8]++;
                const float s16 = epa_neg1(epa_sum3(_mm_mul_ps(dirv, W))) * inv;
                if (epa_nan(e, s16, tol) || epa_nan(e, s3, tol)) goto fail;
                if (!(s16 > tol)) {
                    accept = !(s3 < tol);
                } else {
                    cnt->path[EPA_P_STATE8_FAR]++;
                    if ((epa_bits(dir2) & 0x7f800000u) == 0) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }   /* (zero direction: the guest's DZC) */
                    const EpaV nd = _mm_div_ps(dirv, _mm_set1_ps(sq));
                    const float s6 = epa_neg1(epa_sum3(_mm_mul_ps(W, nd)));
                    if (epa_nan(e, s6, tol)) goto fail;
                    if (s6 > tol) {
                        epa_s32(SKEY, 0);
                        epa_sv(o + 0x4e00, nd);
                        epa_sf(o + 0x4e10, s6);
                        if (!(tol > s3)) accept = 1;
                        else face = 1;
                    } else {
                        accept = !(s3 < tol);
                    }
                }
            } else {
                if (epa_nan(e, s3, tol)) goto fail;
                accept = !(s3 < tol);
            }
            if (face) goto L_bd70;
            if (!accept) goto L_baa0;
            /* b954: accept the vertex */
            cnt->path[EPA_P_ACCEPT]++;
            const int32_t n = (int32_t)epa_g32(o + 0xc0);
            if (n < 0 || n > 0x3f) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
            epa_sv(PA + 16u * (uint32_t)n, pA);
            epa_sv(PB + 16u * (uint32_t)n, wb);
            epa_sv(PW + 16u * (uint32_t)n, _mm_add_ps(W, epa_gv(o + 0x90)));
            epa_s32(o + 0xc0, (uint32_t)(n + 1));
            if (epa_g32(SKEY) == 0) {
                cnt->path[EPA_P_VERTEX0]++;
                epa_s32(o + 0x4dec, 1);
                epa_s32(o + 0x4df0, epa_g32(o + 0xc0) - 1u);
                goto output;
            }
            if (!epa_call(e, 0x8173a220ULL, o, 0, 0, 0, 0, 0)) goto fail;
            if (!(e->w.x[0] & 1)) goto L_baa4;
            if (epa_g32(o + 0x4de4) == 1) {
                cnt->path[EPA_P_NEWBRANCH]++;
                const int32_t f = (int32_t)epa_g32(o + 0x4be0);
                epa_s32(o + 0xd54, 3);
                const uint64_t ent = FREC + (uint64_t)(int64_t)((int32_t)((uint32_t)f << 2)) * 4u;
                if (!epa_in(e, ent, 12)) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
                for (int k = 0; k < 3; k++) {
                    const int32_t h = (int16_t)epa_g16(ent + 4u * k);
                    const uint32_t b = *(const uint8_t *)GP(ent + 4u * k + 2);
                    epa_s16(SILH + 2u * b, (uint32_t)h);
                    epa_s32(o + 0xcd0, (uint32_t)h);
                }
            } else {
                cnt->path[EPA_P_SPLIT_LIST]++;
                int32_t f = (int32_t)epa_g32(o + 0x4be0);
                epa_s32(o + 0xd54, 0);
                while (f < (int32_t)epa_g32(o + 0xd58)) {
                    const uint64_t ent = FREC + (uint64_t)(int64_t)((int32_t)((uint32_t)f << 2)) * 4u;
                    if (!epa_in(e, ent, 12)) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
                    for (int k = 0; k < 3; k++) {
                        const int32_t h = (int16_t)epa_g16(ent + 4u * k);
                        const uint64_t la = LINK + (uint64_t)(int64_t)(h >> 2) * 4u;
                        if (!epa_in(e, la, 4)) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
                        if (epa_g32(la) == 0) {
                            const uint32_t b = *(const uint8_t *)GP(ent + 4u * k + 2);
                            epa_s32(o + 0xcd0, (uint32_t)h);
                            if (!EPA_MUT(9)) epa_s32(o + 0xd54, epa_g32(o + 0xd54) + 1u);
                            epa_s16(SILH + 2u * b, (uint32_t)h);
                        }
                    }
                    const uint64_t na = LINK + (uint64_t)(int64_t)f * 4u;
                    if (!epa_in(e, na, 4)) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
                    f = (int32_t)epa_g32(na);
                }
            }
            if (!epa_call(e, 0x8173a5c0ULL, o, 0, 0, 0, 0, 0)) goto fail;
            continue;
        }
    L_baa0:
        if (ws == 0) goto L_bd70;
    L_baa4:;
        {
            const uint32_t flag = *(const uint8_t *)GP(FLAGS + (uint32_t)idx);
            uint32_t w8b = flag;
            if (!(flag & 1)) {
                const float s0 = epa_gf(FARR + 4u * (uint32_t)idx), tol = epa_gf(o + 0x60);
                if (epa_nan(e, s0, tol)) goto fail;
                if (s0 > tol) {
                    cnt->path[EPA_P_REFINE]++;
                    const uint64_t ent = FREC + 16u * (uint32_t)idx;
                    const uint32_t i0 = *(const uint8_t *)GP(ent + 2), i1 = *(const uint8_t *)GP(ent + 6), i2 = *(const uint8_t *)GP(ent + 0xa);
                    const EpaV v0 = epa_gv(PW + 16u * i0), v1 = epa_gv(PW + 16u * i1), v2 = epa_gv(PW + 16u * i2);
                    float e1[4], e2[4];
                    _mm_storeu_ps(e1, _mm_sub_ps(v1, v0));
                    _mm_storeu_ps(e2, _mm_sub_ps(v2, v0));
                    const double ax = e1[0], ay = e1[1], az = e1[2], bx = e2[0], by = e2[1], bz = e2[2];
                    const double nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = EPA_MUT(3) ? ay * bx - ax * by : ax * by - ay * bx;
                    const EpaV n32 = _mm_setr_ps((float)nx, (float)ny, (float)nz, 0.0f);
                    const float len = sqrtf(epa_sum3(_mm_mul_ps(n32, n32)));
                    const EpaV marg = epa_gv(o + 0xa0);
                    const EpaV qv = _mm_sub_ps(_mm_add_ps(marg, n32), marg);
                    const float inv = K60 / len;
                    float qf[4];
                    _mm_storeu_ps(qf, qv);
                    const double qx = qf[0], qy = qf[1], qz = qf[2], qw = qf[3];
                    const double rx = nx - qx, ry = ny - qy, rz = nz - qz, rw = 0.0 - qw;
                    const uint64_t pq = PLQ + 32u * (uint32_t)idx, pr = PLR + 32u * (uint32_t)idx;
                    epa_sd(pq + 0x10, qz); epa_sd(pq + 0x18, qw);
                    epa_sd(pq, qx); epa_sd(pq + 8, qy);
                    epa_sd(pr + 0x10, rz); epa_sd(pr + 0x18, rw);
                    epa_sd(pr, rx); epa_sd(pr + 8, ry);
                    epa_sf(FINV + 4u * (uint32_t)idx, inv);
                    float pv[4];
                    _mm_storeu_ps(pv, _mm_sub_ps(epa_gv(o + 0x90), v0));
                    const double x = pv[0], y = pv[1], z = pv[2];
                    const double qsum = (qz * z) + ((qx * x) + (qy * y));
                    const double rsum = (rz * z) + ((rx * x) + (ry * y));
                    const float s0n = EPA_MUT(10) ? (float)qsum + (float)rsum : (float)(qsum + rsum);
                    const float cc = epa_gf(o + 0xb0);
                    float s2 = cc * inv;
                    const float s0m = s0n * inv;
                    s2 = cc * s2;
                    s2 = cc * s2;
                    if (epa_nan(e, cc, s2)) goto fail;
                    const float cn = EPA_MUT(4) ? s2 : (cc > s2 ? cc : s2);
                    const float key = cn + s0m;
                    epa_sf(FARR + 4u * (uint32_t)idx, cn);
                    epa_sf(KEYS + 4u * (uint32_t)idx, key);
                    epa_sv(nrm, _mm_setr_ps((float)(qx + rx), (float)(qy + ry), (float)(qz + rz), (float)(qw + rw)));
                    epa_s8(FLAGS + (uint32_t)idx, 1);
                    w8b = 1;
                }
            }
            /* bc84: no flag: done; flagged now and not before: another round; else done */
            if (w8b != 0 && flag0 == 0) continue;
            cnt->path[EPA_P_EDGE_DONE]++;
            if (!epa_call(e, 0x8173ae00ULL, o, (uint64_t)(uint32_t)idx, 0, 0, 0, 0)) goto fail;
            goto output;
        }
    L_bd70:
        epa_s32(o + 0x4df0, (uint32_t)idx);
        epa_s32(o + 0x4dec, 3);
        cnt->path[EPA_P_FACE_DONE]++;
        if (!epa_call(e, 0x8173ae00ULL, o, (uint64_t)(uint32_t)idx, 0, 0, 0, 0)) goto fail;
        goto output;
    }

output:;
    /* the closest feature read back: mode 1 vertex, 2 edge, 3 face; the normal and depth to the caller's buffer, the points to the two arrays */
    {
        if (e->why) goto fail;
        const uint32_t mode = epa_g32(o + 0x4dec);
        const int32_t idx = (int32_t)epa_g32(o + 0x4df0);
        const EpaV nv = EPA_MUT(8) ? epa_neg(epa_gv(o + 0x4e00)) : _mm_sub_ps(_mm_setzero_ps(), epa_gv(o + 0x4e00));
        const float depth = epa_gf(o + 0x4e10);
        EpaV pt;
        uint32_t i0, i1, i2;
        if (mode == 1) {
            cnt->path[EPA_P_MODE1]++;
            if (idx < 0 || idx > 0x3f) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
            pt = epa_gv(PA + 16u * (uint32_t)idx);
            i0 = i1 = i2 = (uint32_t)idx;
        } else if (mode == 2) {
            cnt->path[EPA_P_MODE2]++;
            const float t = epa_gf(o + 0x4e30);
            const uint32_t ub = ((uint32_t)idx & 3u) << 1;
            const uint32_t nxt = (((0x2du >> ub) & 3u) ^ (uint32_t)idx);
            const uint64_t ea = FREC + (uint64_t)(int64_t)idx * 4u + 2, eb = FREC + (uint64_t)(int64_t)(int32_t)nxt + 2;
            if (!epa_in(e, ea, 1) || !epa_in(e, eb, 1)) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
            i0 = *(const uint8_t *)GP(ea);
            i1 = *(const uint8_t *)GP(eb);
            i2 = i1;
            const EpaV a = epa_gv(PA + 16u * i0), b = epa_gv(PA + 16u * i1);
            pt = _mm_add_ps(a, _mm_mul_ps(_mm_sub_ps(b, a), _mm_set1_ps(t)));
        } else if (mode == 3) {
            cnt->path[EPA_P_MODE3]++;
            const uint64_t ent = FREC + (uint64_t)(int64_t)((int32_t)((uint32_t)idx << 2)) * 4u;
            if (!epa_in(e, ent, 12)) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
            i0 = *(const uint8_t *)GP(ent + 2);
            i1 = *(const uint8_t *)GP(ent + 6);
            i2 = *(const uint8_t *)GP(ent + 0xa);
            const EpaV wq = epa_gv(o + 0x4e20);
            float wf[4]; _mm_storeu_ps(wf, wq);
            const EpaV a = _mm_mul_ps(epa_gv(PA + 16u * i0), _mm_set1_ps(wf[0])), b = _mm_mul_ps(epa_gv(PA + 16u * i1), _mm_set1_ps(wf[1])),
                       cc = _mm_mul_ps(epa_gv(PA + 16u * i2), _mm_set1_ps(wf[2]));
            pt = EPA_MUT(7) ? _mm_add_ps(a, _mm_add_ps(b, cc)) : _mm_add_ps(_mm_add_ps(a, b), cc);
        } else { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }   /* (the guest spins for ever) */
        if (i0 > 63 || i1 > 63 || i2 > 63) { EPA_FAIL(e, EPA_WHY_LATE_BAD); goto fail; }
        EpaV pa[3], pb[3];
        const uint32_t ii[3] = {i0, i1, i2};
        for (int k = 0; k < 3; k++) { pa[k] = epa_gv(PA + 16u * ii[k]); pb[k] = epa_gv(PB + 16u * ii[k]); }
        const int32_t count = (int32_t)epa_g32(o + 0xc0);
        const uint32_t state = epa_g32(SKEY);
        /* the last check: nothing abnormal in any float operation of the call */
        e->acc |= (uint32_t)_mm_getcsr() & 0x3fu;
        if (e->why) goto fail;
        if (e->acc & EPA_ROUND_FLAGS) { EPA_FAIL(e, EPA_WHY_LATE_FLAGS); goto fail; }
        epa_sv(out, nv);
        epa_sf(out + 0x20, depth);
        epa_sv(out + 0x10, pt);
        for (int k = 0; k < 3; k++) { epa_sv(arrA + 16u * k, pa[k]); epa_sv(arrB + 16u * k, pb[k]); }
        c->x[0] = (uint32_t)(count > 0x3f ? 3u : state);
        c->vreg[8][1] = 0;
        c->vreg[9][1] = 0;
        for (int k = 10; k < 16; k++) { c->vreg[k][0] = e->w.vreg[k][0]; c->vreg[k][1] = e->w.vreg[k][1]; }   /* (the translated helpers' epilogues restore d10..d15 with LDP of D registers: upper halves zero) */
        c->fpsr = e->w.fpsr | ((e->acc & 0x20u) ? 0x10u : 0x10u);
        ret = 1;
    }
    _mm_setcsr(e->orig);
    return ret;

fail:
    /* after the snapshot: put the object back, decline */
    hl_replay_store(o, epa_snap, EPA_OBJ);
    cnt->why[e->why ? e->why : EPA_WHY_LATE_BAD]++;
    _mm_setcsr(e->orig);
    return 0;
decline_early:
    cnt->why[e->why ? e->why : EPA_WHY_FLAGS_EARLY]++;
    _mm_setcsr(e->orig);
    return 0;
}
#endif
