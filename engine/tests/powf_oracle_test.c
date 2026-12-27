// Copyright (C) 2026 Sacrappy

/* RESCUE2 unit powf (guest 0x85751000, host/hl_b2r2_body.h b2r2_powf_body) replayed against the REAL lifted text of the function (tests/test_powf_oracle.py
   builds this over a temporary copy of it): random and boundary operands, both FPCR.FZ settings, the replay comparing the callee-saved registers, FPSR
   (but IXC), v0 and every written byte. argv: segments file [mutate]: with "mutate" the native reads a table copy with one coefficient off by one unit in the
   last place: the replay must then report mismatches (the test bites). */
#include "hl_oracle_env.h"
#include "hl_oracle_gen.h"
#include "hl/c/hl_b2r2.h"
#include "hl_b2r2_body.h"
#include <math.h>

static HlB2R2PowfTables tables;
static int why_counts[8], answered_by_native;
static int native_powf(Ctx *c, void *user) {
    (void)user;
    int why = 0;
    const int d = b2r2_powf_body(c, &tables, &why);
    if (!d) why_counts[why & 7]++;
    else answered_by_native++;
    return d;
}
HL_REPLAY_UNIT(powf_unit, 0x85751000ULL, "powf", native_powf, NULL, HLR_V0, 0, 0, NULL)

static float F(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static uint32_t B(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static uint32_t pick_x(void) {
    switch (rnd() % 16) {
    case 0: return 0x00800000u + rnd() % 4;                 /* the smallest normals */
    case 1: return 0x7effffffu - rnd() % 4;                 /* the largest answered */
    case 2: return 0x7f000000u + rnd() % 8;                 /* just outside: the guest's slow path */
    case 3: return rnd() % 0x00800000u;                     /* zero, subnormals */
    case 4: return 0x80000000u | rnd();                     /* negative */
    case 5: return 0x7f800000u + rnd() % 0x800000u;         /* infinity, NaNs */
    case 6: return 0x3f800000u + (rnd() % 9) - 4;           /* around 1.0 (log2 near zero) */
    case 7: return B(ldexpf(1.0f, (int)(rnd() % 250) - 125));   /* exact powers of two */
    case 8: return B(ldexpf(1.0f + (rnd() & 0x7fffff) / 8388608.0f, (int)(rnd() % 20) - 10));
    default: return B(ldexpf(1.0f + (rnd() & 0x7fffff) / 8388608.0f, (int)(rnd() % 80) - 40));
    }
}
static uint32_t pick_y(uint32_t x) {
    switch (rnd() % 18) {
    case 0: return 0x3f800000u;                             /* +1.0 */
    case 1: return 0xbf800000u;                             /* -1.0 */
    case 2: return 0;                                       /* +0 */
    case 3: return 0x80000000u;
    case 4: return rnd() % 0x00800000u;                     /* subnormal */
    case 5: return 0x80000000u | (rnd() % 0x00800000u);
    case 6: return 0x7f800000u + (rnd() % 3 ? 0 : (rnd() % 0x7fffff));   /* inf, NaN */
    case 7: return 0xff800000u;
    case 8: return B((float)((int)(rnd() % 9) - 4));        /* small integers */
    case 9: case 10: {   /* y so that y * log2(x) * 32 sits at the range limit 4032 or at the underflow side */
        const double l = log2((double)F(x));
        if (!(fabs(l) > 1e-3)) return B(0.5f);
        const double target = (rnd() % 2 ? 126.0 : -126.0) + ((double)(int)(rnd() % 2001) - 1000) / 1000.0;
        return B((float)(target / l));
    }
    case 11: return B(F(rnd()) );                           /* anything */
    case 12: return B(0.5f);
    case 13: return B((float)(rnd() % 1000) / 100.0f);
    default: return B(((float)(int)(rnd() % 2000) - 1000.0f) / 64.0f);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const int mutate = argc > 2 && !strcmp(argv[2], "mutate");
    oracle_window();
    oracle_load(argv[1]);
    oracle_register_all();
    tables.log2 = (const uint8_t *)A64_PTR(0x85c7f808ULL);
    tables.exp2 = (const uint8_t *)A64_PTR(0x85c80a10ULL);
    static uint8_t mut_log[0x128], mut_exp[0x148];
    if (mutate) {
        memcpy(mut_log, tables.log2, sizeof mut_log);
        memcpy(mut_exp, tables.exp2, sizeof mut_exp);
        mut_log[0x116] ^= 0x08;   /* A[2], a bit of its fraction about 2^-8 of its size (a one-ulp change would not show in a binary32 result) */
        tables.log2 = mut_log;
        tables.exp2 = mut_exp;
    }
    const uint64_t SP = 0x10000000ull;
    oracle_commit(SP - 0x2000, 0x4000);
    hl_replay_enable(&powf_unit, 0);
    const int N = 400000;
    int nfz = 0;
    for (int trial = 0; trial < N; trial++) {
        Ctx c;
        memset(&c, 0, sizeof c);
        const uint32_t x = pick_x(), y = pick_y(x);
        c.vreg[0][0] = x | ((uint64_t)(rnd() & 0xff) << 40);   /* (garbage in the upper lanes: the guest ignores them, the result must zero them) */
        c.vreg[0][1] = rnd64();
        c.vreg[1][0] = y;
        c.vreg[8][0] = rnd64(); c.vreg[8][1] = rnd64(); c.vreg[9][0] = rnd64(); c.vreg[9][1] = rnd64();
        c.x[19] = rnd64(); c.x[29] = 0x2929; c.x[30] = 0x3030; c.x[31] = SP;
        c.fpcr = (rnd() % 2) ? (1ull << 24) : 0;
        nfz += c.fpcr != 0;
        hl_replay_gate(&powf_unit, &c);
    }
    /* the game's usual operands (a gamma, a falloff: x in about [1e-3, 1e3], y in [0.05, 8]): the decline rate there */
    const HlReplayCounters before = powf_unit.n;
    const int M = 100000;
    for (int trial = 0; trial < M; trial++) {
        Ctx c;
        memset(&c, 0, sizeof c);
        c.vreg[0][0] = B(ldexpf(1.0f + (rnd() & 0x7fffff) / 8388608.0f, (int)(rnd() % 21) - 10));
        c.vreg[1][0] = B(0.05f + (rnd() % 8000) / 1000.0f);
        c.x[31] = SP;
        c.fpcr = (rnd() % 2) ? (1ull << 24) : 0;
        hl_replay_gate(&powf_unit, &c);
    }
    printf("usual operands: %lld of %d compared, %lld declined\n", (long long)(powf_unit.n.compared - before.compared), M, (long long)(powf_unit.n.declined - before.declined));
    const HlReplayCounters n = powf_unit.n;
    printf("powf unit: %lld calls, %lld compared, %lld declined, %lld mismatching, %lld outside stores, %lld register diffs, %lld fpsr diffs (FZ %d of %d)\n",
           (long long)n.calls, (long long)n.compared, (long long)n.declined, (long long)n.mismatch_calls, (long long)n.outside_calls, (long long)n.reg_calls,
           (long long)n.fpsr_calls, nfz, N);
    printf("declined by the body (compared as a decline, nothing run): x domain %d, y domain %d, y=-1 %d, range %d, tiny %d, fpcr %d; the native answered %d calls\n",
           why_counts[1], why_counts[2], why_counts[3], why_counts[4], why_counts[5], why_counts[6], answered_by_native);
    const int dirty = n.mismatch_calls || n.outside_calls || n.reg_calls || n.fpsr_calls || n.declined_dirty;
    if (mutate) {
        printf(dirty ? "OK (mutation): the replay found the changed table\n" : "FAILED: the mutated table was not detected\n");
        return dirty ? 0 : 1;
    }
    if (dirty || n.compared < (long long)N / 4) failed = 1;
    printf(failed ? "FAILED\n" : "OK: the powf unit is CLEAN against the lifted text\n");
    return failed;
}
