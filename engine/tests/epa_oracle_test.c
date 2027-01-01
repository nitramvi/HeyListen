// Copyright (C) 2026 Sacrappy

/* RESCUE6 unit EPA (guest 0x8173b340, host/hl_epa_body.h b2r6_epa_body) replayed against the REAL lifted text of the function and of its helpers
   (tests/test_epa_oracle.py builds this over a temporary copy of them). The shapes are MOCKS (the two virtuals of the shape pair, registered in the call
   table at made-up addresses): slot +8 accumulates the box of a point cloud, slot 0 gives the support point of the Minkowski difference A - R(B - t).
   argv: segments file [mutate-N]. The replay compares every written byte, x19..x30, sp, d8..d15, FPCR, FPSR (but IXC) and x0. */
#include "hl_oracle_env.h"
#include "hl_oracle_gen.h"
#define EPA_OK(a, n) ((a) >= 0x10000000ull && (a) + (n) <= 0x90000000ull)
#include "hl_epa_body.h"
#include <math.h>

static HlEpaCounters cnt;
static int mutate_id;
static int native_epa(Ctx *c, void *user) { (void)user; return b2r6_epa_body(c, &cnt); }
HL_REPLAY_UNIT(epa_unit, 0x8173b340ULL, "epa", native_epa, NULL, HLR_X0, 0, 0, NULL)

#define O 0x30000000ull
#define SHA 0x30010000ull
#define SHB 0x30012000ull
#define DISP 0x30015000ull
#define VTAB 0x30015100ull
#define OUTB 0x30020000ull
#define ARRA 0x30021000ull
#define ARRB 0x30022000ull
#define SLOT0 0x3fff0000ull
#define SLOT8 0x3fff0100ull

static float rf(uint64_t a) { float f; memcpy(&f, GP(a), 4); return f; }
static void wf(uint64_t a, float f) { memcpy(GP(a), &f, 4); }
static uint64_t r64(uint64_t a) { uint64_t v; memcpy(&v, GP(a), 8); return v; }

/* shape: u32 count at +0, points (4 floats) from +0x10 */
static void mock_box(Ctx *A64_NOESC c) {   /* x1 shape, x2 buffer {min, max} */
    const uint64_t sh = c->x[1], buf = c->x[2];
    const uint32_t n = *(uint32_t *)GP(sh);
    float mn[4], mx[4];
    for (int k = 0; k < 4; k++) { mn[k] = rf(buf + 4 * k); mx[k] = rf(buf + 16 + 4 * k); }
    for (uint32_t i = 0; i < n; i++)
        for (int k = 0; k < 4; k++) {
            const float v = rf(sh + 0x10 + 16 * i + 4 * k);
            if (v < mn[k]) mn[k] = v;
            if (v > mx[k]) mx[k] = v;
        }
    memcpy(GP(buf), mn, 16);
    memcpy(GP(buf + 16), mx, 16);
}
static void mock_support(Ctx *A64_NOESC c) {   /* x1 A, x2 dir, x3 B, x4 R rows (+0x30: t), x5 out {pA, pB} */
    const uint64_t A = c->x[1], dir = c->x[2], B = c->x[3], Rp = c->x[4], out = c->x[5];
    float d[3], row[3][3];
    for (int k = 0; k < 3; k++) { d[k] = rf(dir + 4 * k); for (int j = 0; j < 3; j++) row[k][j] = rf(Rp + 16 * k + 4 * j); }
    float u[3];
    for (int j = 0; j < 3; j++) u[j] = (d[0] * row[0][j] + d[1] * row[1][j]) + d[2] * row[2][j];
    float bestA = -INFINITY, bestB = -INFINITY;
    uint64_t pa = A + 0x10, pb = B + 0x10;
    const uint32_t na = *(uint32_t *)GP(A), nb = *(uint32_t *)GP(B);
    for (uint32_t i = 0; i < na; i++) {
        const uint64_t p = A + 0x10 + 16 * i;
        const float s = (rf(p) * d[0] + rf(p + 4) * d[1]) + rf(p + 8) * d[2];
        if (s > bestA) { bestA = s; pa = p; }
    }
    for (uint32_t i = 0; i < nb; i++) {
        const uint64_t p = B + 0x10 + 16 * i;
        const float s = -((rf(p) * u[0] + rf(p + 4) * u[1]) + rf(p + 8) * u[2]);
        if (s > bestB) { bestB = s; pb = p; }
    }
    memcpy(GP(out), GP(pa), 16);
    memcpy(GP(out + 16), GP(pb), 16);
}

static float coord(int style) {
    switch (style) {
    case 0: return (float)((int)(rnd() % 5) - 2) * 0.5f;             /* grid: ties, zeros */
    case 1: return (float)((int)(rnd() % 3) - 1);
    default: return ((float)(int)(rnd() % 20001) - 10000.0f) / 5000.0f;
    }
}
static void make_shape(uint64_t sh, int style, float scale) {
    uint32_t n = 4 + rnd() % 9;
    if (rnd() % 12 == 0) n = 1 + rnd() % 3;   /* a point, a segment, a triangle */
    if (rnd() % 5 == 0) {   /* a round blob: many vertices, many polytope refinements (the 64-vertex cap, edge and face features) */
        n = 12 + rnd() % 80;
        *(uint32_t *)GP(sh) = n;
        for (uint32_t i = 0; i < n; i++) {
            float v[3], l;
            do { for (int k = 0; k < 3; k++) v[k] = ((float)(int)(rnd() % 20001) - 10000.0f) / 10000.0f; l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; } while (l < 0.05f || l > 1.0f);
            l = sqrtf(l);
            for (int k = 0; k < 3; k++) wf(sh + 0x10 + 16 * i + 4 * k, v[k] / l * scale);
            wf(sh + 0x10 + 16 * i + 12, 0.0f);
        }
        return;
    }
    *(uint32_t *)GP(sh) = n;
    for (uint32_t i = 0; i < n; i++) {
        wf(sh + 0x10 + 16 * i, coord(style) * scale);
        wf(sh + 0x10 + 16 * i + 4, coord(style) * scale);
        wf(sh + 0x10 + 16 * i + 8, coord(style) * scale);
        wf(sh + 0x10 + 16 * i + 12, 0.0f);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *ma = argc > 2 ? argv[2] : "";
    const int mutate = !strncmp(ma, "mutate", 6);
    mutate_id = mutate ? atoi(ma + 6) : 0;
    const int N = argc > 3 ? atoi(argv[3]) : 20000;
    oracle_window();
    oracle_load(argv[1]);
    oracle_register_all();
    oracle_register(SLOT0, mock_support);
    oracle_register(SLOT8, mock_box);
    oracle_commit(O, 0x6000);
    oracle_commit(SHA, 0x3000);
    oracle_commit(DISP, 0x1000);
    oracle_commit(SHB, 0x3000);
    oracle_commit(OUTB, 0x4000);
    oracle_commit(ARRA, 0x2000);
    oracle_commit(0x3fff0000ull, 0x1000);
    const uint64_t SP = 0x20000000ull;
    oracle_commit(SP - 0x40000, 0x42000);
    memcpy(GP(DISP), &(uint64_t){VTAB}, 8);
    memcpy(GP(VTAB), &(uint64_t){SLOT0}, 8);
    memcpy(GP(VTAB + 8), &(uint64_t){SLOT8}, 8);
    hl_replay_enable(&epa_unit, 0);
    int nfz = 0;
    for (int trial = 0; trial < N; trial++) {
        if (rnd() % 4 == 0) { for (uint32_t i = 0; i < 0x4e40; i += 4) *(uint32_t *)GP(O + i) = rnd(); }   /* garbage the function must not depend on (it sets what it reads) */
        const int style = rnd() % 3;
        const float scale = 0.25f + (float)(rnd() % 64) / 16.0f;
        make_shape(SHA, style, scale);
        make_shape(SHB, rnd() % 3, scale * (0.5f + (rnd() % 8) / 4.0f));
        memcpy(GP(O), &(uint64_t){DISP}, 8);
        memcpy(GP(O + 8), &(uint64_t){SHA}, 8);
        memcpy(GP(O + 0x10), &(uint64_t){SHB}, 8);
        /* B's frame: R (rows) and the translation t */
        float R[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        switch (rnd() % 6) {
        case 4: case 5: { /* a general rotation: a random unit quaternion */
            float q[4], l; do { for (int k = 0; k < 4; k++) q[k] = ((float)(int)(rnd() % 2001) - 1000.0f) / 1000.0f; l = q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]; } while (l < 0.1f || l > 1.0f); l = sqrtf(l); for (int k = 0; k < 4; k++) q[k] /= l;
            const float w = q[0], x = q[1], y = q[2], z = q[3];
            const float M[3][3] = {{1-2*(y*y+z*z), 2*(x*y-w*z), 2*(x*z+w*y)}, {2*(x*y+w*z), 1-2*(x*x+z*z), 2*(y*z-w*x)}, {2*(x*z-w*y), 2*(y*z+w*x), 1-2*(x*x+y*y)}}; memcpy(R, M, sizeof R); break; }
        case 0: break;
        case 1: { const float a = (float)(rnd() % 628) / 100.0f, cs = cosf(a), sn = sinf(a); R[0][0] = cs; R[0][1] = -sn; R[1][0] = sn; R[1][1] = cs; break; }
        case 2: { const float a = (float)(rnd() % 628) / 100.0f, cs = cosf(a), sn = sinf(a); R[1][1] = cs; R[1][2] = -sn; R[2][1] = sn; R[2][2] = cs; break; }
        default: { /* an axis permutation */ float P[3][3] = {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}}; memcpy(R, P, sizeof R); break; }
        }
        for (int k = 0; k < 3; k++) { for (int j = 0; j < 3; j++) wf(O + 0x20 + 16 * k + 4 * j, R[k][j]); wf(O + 0x20 + 16 * k + 12, 0.0f); }
        const float reach = (rnd() % 3) ? 1.5f : 6.0f;
        for (int k = 0; k < 3; k++) wf(O + 0x50 + 4 * k, ((float)(int)(rnd() % 2001) - 1000.0f) / 1000.0f * reach * scale);
        wf(O + 0x5c, 0.0f);
        static const float tols[] = {1e-3f, 1e-2f, 1e-6f, 1e-9f, 0.0f, 1e-4f};
        wf(O + 0x60, tols[rnd() % 6]);
        wf(O + 0x64, tols[rnd() % 6]);
        *(uint32_t *)GP(O + 0x80) = 0;
        if (rnd() % 3 == 0) {   /* a caller's initial simplex: points of A and of B (in A's frame) */
            const uint32_t k = 1 + rnd() % 4;
            *(uint32_t *)GP(O + 0x80) = k;
            for (uint32_t i = 0; i < k; i++) {
                const uint64_t pa = SHA + 0x10 + 16 * (rnd() % *(uint32_t *)GP(SHA)), pbl = SHB + 0x10 + 16 * (rnd() % *(uint32_t *)GP(SHB));
                float bl[3], bw[3], t3[3];
                for (int j = 0; j < 3; j++) { bl[j] = rf(pbl + 4 * j); t3[j] = rf(O + 0x50 + 4 * j); }
                for (int r = 0; r < 3; r++) bw[r] = (rf(O + 0x20 + 16 * r) * (bl[0] - t3[0]) + rf(O + 0x24 + 16 * r) * (bl[1] - t3[1])) + rf(O + 0x28 + 16 * r) * (bl[2] - t3[2]);
                memcpy(GP(ARRA + 16 * i), GP(pa), 16);
                for (int j = 0; j < 3; j++) wf(ARRB + 16 * i + 4 * j, bw[j]);
                wf(ARRB + 16 * i + 12, 0.0f);
            }
        }
        memcpy(GP(O + 0x70), &(uint64_t){ARRA}, 8);
        memcpy(GP(O + 0x78), &(uint64_t){ARRB}, 8);
        Ctx c;
        memset(&c, 0, sizeof c);
        c.x[0] = O; c.x[1] = OUTB;
        for (int k = 19; k <= 28; k++) c.x[k] = rnd64();
        c.x[29] = 0x2929; c.x[30] = 0x3030; c.x[31] = SP;
        for (int k = 8; k < 16; k++) { c.vreg[k][0] = rnd64(); c.vreg[k][1] = rnd64(); }
        c.fpcr = (rnd() % 3 == 0) ? EPA_FZ : 0;
        nfz += c.fpcr != 0;
        hl_replay_gate(&epa_unit, &c);
    }
    const HlReplayCounters n = epa_unit.n;
    printf("epa unit: %lld calls, %lld compared, %lld declined (%lld dirty), %lld mismatching, %lld outside stores, %lld register diffs, %lld fpsr diffs (FZ %d of %d)\n",
           (long long)n.calls, (long long)n.compared, (long long)n.declined, (long long)n.declined_dirty, (long long)n.mismatch_calls, (long long)n.outside_calls,
           (long long)n.reg_calls, (long long)n.fpsr_calls, nfz, N);
    printf("why:");
    for (int k = 1; k < EPA_WHY_N; k++) printf(" [%d] %lld", k, (long long)cnt.why[k]);
    printf("\npaths:");
    static const char *const pn[EPA_P_N] = {"nonoverlap", "vertex0", "face_cap", "face_done", "edge_done", "refine", "accept", "split_v1", "split_list", "newbranch", "state8",
                                            "state8_far", "capped", "loops", "mode1", "mode2", "mode3"};
    for (int k = 0; k < EPA_P_N; k++) printf(" %s=%lld", pn[k], (long long)cnt.path[k]);
    printf("\n");
    const int dirty = n.mismatch_calls || n.outside_calls || n.reg_calls || n.fpsr_calls;
    if (mutate) {
        printf(dirty ? "OK (mutation): the replay found it\n" : "FAILED: the mutation was not detected\n");
        return dirty ? 0 : 1;
    }
    if (dirty || n.compared < (long long)N / 20) failed = 1;
    printf(failed ? "FAILED\n" : "OK: the epa unit is CLEAN against the lifted text\n");
    return failed;
}
