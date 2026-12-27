// differential harness: lifted f_81779980 (oracle) against the native unit, on random synthetic memory (local only)
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include "hl/c/hl_jac.h"
extern "C" {
struct Ctx {
    uint64_t x[32]; uint64_t pc; uint8_t n, z, c, v; int halted; uint64_t vreg[32][2]; uint64_t tpidr_el0, tpidrro_el0, fpcr, fpsr;
    uint64_t excl_addr, excl_lo, excl_hi; uint32_t excl_size; int excl_valid; void* thread; uint32_t poll;
};
void f_81779980(Ctx*);
size_t ctx_size(void); size_t ctx_off_fpsr(void); size_t ctx_off_vreg(void); size_t ctx_off_x(void); size_t ctx_off_fpcr(void);
}
static uint8_t* const BASE = (uint8_t*)0x100000000000ULL;
static uint64_t seed = 88172645463325252ULL;
static uint64_t rnd() { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static double urand() { return (rnd() >> 11) * (1.0 / 9007199254740992.0); }
static float rfloat(int kind = 0) {
    const uint64_t r = rnd();
    if ((r & 15) == 0) return 0.0f;
    if ((r & 15) == 1) return 1.0f;
    if ((r & 15) == 2) return -1.0f;
    float f = (float)((urand() * 2 - 1) * std::ldexp(1.0, (int)(rnd() % 9) - 4));
    if (kind == 1) f = std::fabs(f) + 0.01f;   // positive
    return f;
}
static void commit(uint64_t lo, uint64_t size) {
    if (!VirtualAlloc(BASE + lo, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) { std::fprintf(stderr, "commit %llx failed\n", (unsigned long long)lo); std::exit(2); }
}
template <class T> static void put(uint64_t a, T v) { std::memcpy(BASE + a, &v, sizeof v); }
static void putf(uint64_t a, float f) { put<float>(a, f); }
static void fillf(uint64_t a, int nfloats, int kind = 0) { for (int i = 0; i < nfloats; i++) putf(a + 4 * i, rfloat(kind)); }
static void putd(uint64_t a, double d) { put<double>(a, d); }

enum : uint64_t { P = 0x10100000, M = 0x10110000, A = 0x10120000, S = 0x10130000, SOL = 0x10130100, B0 = 0x10140000, B1 = 0x10140200, B2 = 0x10140400, B3 = 0x10140600,
    PT6 = 0x10141000, PT7 = 0x10141010, W1 = 0x10150000, X26 = 0x10160000, X23 = 0x10170000, OBJ = 0x10180000, XB = 0x10400000, XC = 0x10410000, TB = 0x10420000,
    R = 0x10200000, SP = 0x10300000 };
static const uint64_t DAT_LO = 0x10100000, DAT_SZ = 0x00400000;   // 0x10100000 .. 0x10500000

static void setup_const() {
    commit(0x83e40000, 0x2000); commit(0x84ca4000, 0x1000); commit(0x84cb8000, 0x1000); commit(0x84cc1000, 0x1000); commit(0x83eb4000, 0x1000);
    commit(DAT_LO, DAT_SZ);
}
static void fill_const() {
    // permutation table for tbl (0x83e411a0): a lane shuffle, with out-of-range bytes as zeros now and then
    uint8_t idx[16];
    for (int i = 0; i < 16; i++) idx[i] = (uint8_t)(i);
    if (rnd() & 1) { for (int i = 0; i < 16; i += 4) { idx[i] = (uint8_t)(4 * (rnd() & 3)); idx[i+1] = (uint8_t)(idx[i]+1); idx[i+2]=(uint8_t)(idx[i]+2); idx[i+3]=(uint8_t)(idx[i]+3);} }
    std::memcpy(BASE + 0x83e411a0, idx, 16);
    fillf(0x83e404f0, 4); fillf(0x83e40d10, 4);
    // 0x83e40d10 and 0x83e404f0 are tbl byte indices in the guest: use shuffles
    uint8_t t1[16], t2[16];
    for (int i = 0; i < 16; i += 4) { const uint8_t l1 = (uint8_t)(rnd() % 5), l2 = (uint8_t)(rnd() % 5);   // lane 4 = out of range: zero
        for (int k = 0; k < 4; k++) { t1[i + k] = (uint8_t)(l1 * 4 + k); t2[i + k] = (uint8_t)(l2 * 4 + k); } }
    std::memcpy(BASE + 0x83e404f0, t1, 16); std::memcpy(BASE + 0x83e40d10, t2, 16);
    put<uint64_t>(0x84ca4680, XB);
    fillf(XB, 0x100, 1);
    for (int i = 0; i < 4; i++) putf(XB + 0x350 + 4 * i, 100.0f + 1000.0f * (float)urand());
    fillf(XB + 0x60, 4, 1); fillf(XB + 0x280, 2, 1);
    put<uint64_t>(0x84cb81f0, XC);
    for (int i = 0; i < 4; i++) put<int32_t>(XC + 4 * i, (int32_t)(rnd() % 40000) - 20000 + 0x40000000);
    // deferred-list tables
    for (int k = 0; k < 6; k++) {
        const uint64_t pa = 0x84cc1a78 + 8 * k;
        put<uint64_t>(pa, TB + 0x100 * k);
        for (int i = 0; i < 256; i++) put<uint8_t>(TB + 0x100 * k + i, (uint8_t)(0x40 + 0x20 * (rnd() % 5)));
    }
}
static void fill_case(bool& tb_out, uint64_t cs[8], float& s0, uint64_t& fpcr) {
    // pair
    fillf(P, 0x24); fillf(P + 0x60, 0x20); // floats everywhere, ints overwritten below
    for (int i = 0; i < 0x40 / 4; i++) putf(P + 4 * i, rfloat());
    putd(P + 0x40, urand() * 20 - 10); putd(P + 0x48, urand() * 20 - 10); putd(P + 0x50, urand() * 20 - 10);
    const int n = (int)(rnd() % 5) ; put<int32_t>(P + 0x58, n == 0 ? (int)(rnd()%4+1) : n);
    for (uint64_t o = 0x5c; o < 0x180; o += 4) putf(P + o, rfloat(o >= 0x80 && o < 0xa0 ? 1 : 0));
    put<int32_t>(P + 0x58, n == 0 ? 1 + (int)(rnd() % 4) : n);
    put<uint8_t>(P + 0x94, (uint8_t)(rnd() % 4)); put<uint8_t>(P + 0x96, (uint8_t)(rnd() & 1)); put<uint8_t>(P + 0x99, (uint8_t)rnd()); put<uint8_t>(P + 0x9a, (uint8_t)rnd());
    put<uint64_t>(P + 0xa0, OBJ);
    const uint64_t e8 = (rnd() & 3) ? (rnd() & 0xffff) : 0;
    put<uint64_t>(P + 0xe8, e8); put<uint16_t>(P + 0xf0, (uint16_t)rnd()); put<uint64_t>(P + 0xf8, W1);
    put<uint8_t>(P + 0x10a, (uint8_t)rnd());
    // manifold
    for (uint64_t o = 0; o < 0x120; o += 4) putf(M + o, rfloat());
    putd(M + 0x10, urand() * 20 - 10); putd(M + 0x18, urand() * 20 - 10); putd(M + 0x20, urand() * 20 - 10);
    putd(M + 0x28, urand() * 20 - 10); putd(M + 0x30, urand() * 20 - 10); putd(M + 0x38, urand() * 20 - 10);
    put<uint8_t>(M + 0xd4, (uint8_t)rnd());
    putf(M + 0xd0, (rnd() & 3) ? 5.0f : 3.0e19f);
    put<uint16_t>(M + 0xf0, (uint16_t)rnd());
    put<uint32_t>(M + 0xdc, (rnd() & 1) ? 0 : 1);
    put<uint64_t>(M + 0xe8, rnd());
    put<uint64_t>(M + 0xf8, W1); put<uint64_t>(M + 0x100, X26);
    put<uint8_t>(M + 0x108, (uint8_t)(rnd() & 1)); put<uint8_t>(M + 0x10a, (uint8_t)(rnd() & 1)); put<uint8_t>(M + 0x10b, (uint8_t)rnd());
    // world and modifier list: no entry whose mask meets e8
    const int cnt = (int)(rnd() % 5);
    put<uint64_t>(W1 + 0x990, (rnd() & 1) ? (e8 | 1) : 0);
    put<uint64_t>(X26 + 0x40, X23); put<int32_t>(X23 + 0x998, cnt);
    for (int i = 0; i < 6; i++) { put<uint64_t>(X23 + 0x9a0 + 16 * i + 8, (rnd() & 0xffff0000ULL) & ~e8 & 0xffff0000ULL); put<uint64_t>(X23 + 0x9a8 + 16 * i, 0); }
    // object A
    for (uint64_t o = 0; o < 0x100; o += 4) putf(A + o, rfloat(1));
    // solver
    put<uint64_t>(S + 0x20, SOL); for (int i = 0; i < 8; i++) putf(S + 4 * i, rfloat(1));
    for (int i = 0; i < 16; i++) putf(SOL + 4 * i, rfloat());
    // bodies
    const uint64_t bs[4] = {B0, B1, B2, B3};
    for (int k = 0; k < 4; k++) { for (uint64_t o = 0; o < 0x100; o += 4) putf(bs[k] + o, rfloat()); put<int32_t>(bs[k] + 0x58, (rnd() % 5 == 0) ? 0x7fffffff : (int32_t)(rnd() & 0xffff)); }
    put<uint64_t>(PT6, B0); put<uint64_t>(PT6 + 8, B1); put<uint64_t>(PT7, B2); put<uint64_t>(PT7 + 8, B3);
    // record
    for (uint64_t o = 0; o < 0x300; o += 4) put<uint32_t>(R + o, (uint32_t)rnd());
    // stack args
    static const uint8_t flags5[] = {0, 1, 2, 3, 4, 5, 8, 9, 15, 0x20, 0x21, 0x2f, 6, 7, 12, 10};
    put<uint64_t>(SP + 0x00, rnd() & 0xff); put<uint64_t>(SP + 0x08, flags5[rnd() % sizeof flags5]); put<uint64_t>(SP + 0x10, rnd() & 0xff);
    put<uint64_t>(SP + 0x18, rnd() & 0xff); put<uint64_t>(SP + 0x20, rnd() & 0xffffffff); put<uint64_t>(SP + 0x28, R);
    cs[0] = rnd() & 1; cs[1] = A; cs[2] = P; cs[3] = M; cs[4] = S; cs[5] = rnd() & 0xff; cs[6] = PT6; cs[7] = PT7;
    tb_out = cs[0] & 1;
    s0 = rfloat(1);
    fpcr = (rnd() & 4) ? (1ull << 24) : 0;
}
struct Snap { std::vector<uint8_t> d; };
static void snap(Snap& s) { s.d.assign(BASE + DAT_LO, BASE + DAT_LO + DAT_SZ); }
static void restore(const Snap& s) { std::memcpy(BASE + DAT_LO, s.d.data(), DAT_SZ); }
static void native_store(void*, uint64_t a, const uint8_t* p, uint32_t n) { std::memcpy(BASE + a, p, n); }

int main(int argc, char** argv) {
    const int N = argc > 1 ? std::atoi(argv[1]) : 20000;
    if (argc > 2) seed ^= (uint64_t)std::atoll(argv[2]) * 0x9e3779b97f4a7c15ULL;
    if (ctx_size() != sizeof(Ctx) || ctx_off_fpsr() != offsetof(Ctx, fpsr) || ctx_off_vreg() != offsetof(Ctx, vreg)) { std::fprintf(stderr, "Ctx layout mismatch\n"); return 2; }
    setup_const();
    fill_const();
    int changed = 0, answered = 0, mism = 0, declined[8] = {}, guard_why[32] = {}; long fpsr_diff = 0;
    uint64_t callouts[8]; int ncall = 0;
    for (int it = 0; it < N; it++) {
        bool tb; uint64_t cs[8]; float s0; uint64_t fpcr;
        fill_case(tb, cs, s0, fpcr);
        if (std::getenv("JAC_NAN") && it % 5 == 0) { uint32_t bad[3] = {0x7fc00000, 0x00000001, 0x7f800000}; put<uint32_t>(M + 0x40 + 4 * (rnd() % 0x20), bad[rnd() % 3]); put<uint32_t>(P + 4 * (rnd() % 0x10), bad[rnd() % 3]); }
        Snap init; snap(init);
        // native first (declined: nothing to compare)
        Ctx c; std::memset(&c, 0, sizeof c);
        for (int i = 0; i < 8; i++) c.x[i] = cs[i];
        c.x[31] = SP; c.x[30] = 0x12345678; for (int i = 8; i < 30; i++) c.x[i] = rnd();
        for (int i = 0; i < 32; i++) { c.vreg[i][0] = rnd(); c.vreg[i][1] = rnd(); }
        uint32_t sb; std::memcpy(&sb, &s0, 4); c.vreg[0][0] = sb;
        for (int i = 1; i < 8; i++) { float a = rfloat(), b = rfloat(); uint32_t ab, bb; std::memcpy(&ab, &a, 4); std::memcpy(&bb, &b, 4); c.vreg[i][0] = ab | ((uint64_t)bb << 32); c.vreg[i][1] = ab | ((uint64_t)bb << 32); }
        for (int i = 8; i < 32; i++) { float a = rfloat(), b = rfloat(); uint32_t ab, bb; std::memcpy(&ab, &a, 4); std::memcpy(&bb, &b, 4); c.vreg[i][0] = ab | ((uint64_t)bb << 32); c.vreg[i][1] = bb | ((uint64_t)ab << 32); }
        c.fpcr = fpcr;
        hl_jac_in in; in.mem = BASE; in.x = c.x; in.sp = SP; in.v = c.vreg; in.fpcr = fpcr; in.store = native_store; in.user = nullptr;
        hl_jac_out out;
        const int r = hl_jac_run(&in, &out);
        Snap nat; snap(nat);
        restore(init);
        if (!r) {
            declined[out.why]++;
            if (out.why == HL_JAC_VALUE) guard_why[out.guard & 31]++;
            if (out.why == HL_JAC_CALLOUT && ncall < 8) callouts[ncall++] = out.where;
            if (r == 0 && (std::memcmp(nat.d.data(), init.d.data(), DAT_SZ) != 0)) { std::printf("case %d: declined (%d) but wrote memory\n", it, out.why); mism++; }
            continue;
        }
        // oracle
        Ctx o = c; o.fpsr = 0;
        f_81779980(&o);
        // dead stack below SP is not compared
        Snap ora; snap(ora);
        const uint64_t lo = SP - 0x1000 - DAT_LO, hi = SP - DAT_LO;
        std::memset(ora.d.data() + lo, 0, hi - lo); std::memset(nat.d.data() + lo, 0, hi - lo);
        answered++; if (std::memcmp(ora.d.data(), init.d.data(), DAT_SZ) != 0) changed++;
        if (std::getenv("JAC_NAN") && (it % 7 == 0)) {}
        bool bad = std::memcmp(ora.d.data(), nat.d.data(), DAT_SZ) != 0;
        const uint64_t ofp = o.fpsr & ~0x10ull, nfp = out.fpsr_or & ~0x10ull;
        if (ofp != nfp) { fpsr_diff++; bad = true; }
        if (bad) {
            mism++;
            if (mism <= 5) {
                std::printf("case %d MISMATCH (tb=%d fpcr=%llx) fpsr oracle %llx native %llx\n", it, tb, (unsigned long long)fpcr, (unsigned long long)ofp, (unsigned long long)nfp);
                int shown = 0;
                for (uint64_t i = 0; i < DAT_SZ && shown < 8; i++) if (ora.d[i] != nat.d[i]) { std::printf("   %llx: oracle %02x native %02x\n", (unsigned long long)(DAT_LO + i), ora.d[i], nat.d[i]); shown++; }
            }
        }
        restore(init);
    }
    std::printf("changed %d ", changed); std::printf("cases %d answered %d mismatches %d fpsr-diff %ld; declined: value %d callout %d loop %d store %d state %d\n", N, answered, mism, fpsr_diff,
                declined[HL_JAC_VALUE], declined[HL_JAC_CALLOUT], declined[HL_JAC_LOOP], declined[HL_JAC_STORE], declined[HL_JAC_STATE]);
    for (int i = 0; i < ncall; i++) std::printf(" callout at %llx\n", (unsigned long long)callouts[i]);
    for (int i = 0; i < 32; i++) if (guard_why[i]) std::printf(" guard why %d: %d\n", i, guard_why[i]);
    return mism ? 1 : 0;
}
