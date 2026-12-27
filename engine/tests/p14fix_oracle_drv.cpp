// Copyright (C) 2026 Sacrappy

// Driver of tests/test_p14fix_oracle.py: random worlds through the native kernels of the integrator's four fixes (p14 range hl_b2p14_range, p06 clone
// hl/p06/Clone.h) and through the REAL lifted functions (tests/p14fix_oracle_lift.c). Memory the function writes (the output records, the destination
// record, over a 0xAB pattern so a byte written by one side only shows) and the result register are compared; the inputs must be unchanged. Exit 1 on a mismatch.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <random>
#include "hl/c/hl_b2p14.h"
#include "hl/p06/Clone.h"
extern "C" { uint8_t *oracle_mem(void); int oracle_init(void); uint32_t oracle_range(uint64_t, uint32_t, uint64_t, uint64_t); void oracle_clone(uint64_t, uint64_t); extern int oracle_fatal; void oracle_scan(uint64_t, uint32_t, uint64_t, uint64_t, uint64_t, uint32_t); extern uint64_t oracle_emit_x1, oracle_emit_sp, oracle_emit_x29, oracle_emit_n; }
static uint8_t *g_mem;
static int host_read(void *, uint64_t a, void *p, uint64_t n) {
    if (a < 0x10000 || a + n > 0x110000 || a + n < a) return 0;
    std::memcpy(p, g_mem + a, n);
    return 1;
}
static std::mt19937_64 rng(1);
static uint32_t R(uint32_t n) { return (uint32_t)(rng() % n); }
static const uint64_t OUT = 0x20000, OUTLEN = 0x600, LIST = 0x24000, PRM = 0x24100, ITEMS = 0x25000, SUBS = 0x28000, NAMES = 0x2c000, INLEN = 0x30000 - 0x24000;
static const uint64_t SRC = 0x40000, DST = 0x41000, RECLEN = 0x420;

static void put(uint64_t a, const void *p, size_t n) { std::memcpy(g_mem + a, p, n); }
static void put32(uint64_t a, uint32_t v) { put(a, &v, 4); }
static void put64(uint64_t a, uint64_t v) { put(a, &v, 8); }
static void putf(uint64_t a, float f) { put(a, &f, 4); }
static float pick_float() {
    switch (R(10)) {
        case 0: return -3.0f;
        case 1: return -2.0f;
        case 2: return -1.0f;
        case 3: return 0.0f;
        case 4: return (float)R(7);
        case 5: return -(float)R(5) - 0.5f;
        case 6: return -4.0f + 13.0f * (float)(R(1 << 20) / 1048576.0);
        default: return (float)R(12) - 3.0f;
    }
}
static float bad_float() { const uint32_t k[] = {0x7fc00000u, 0x7f800000u, 0xff800000u, 0x00000001u}; float f; uint32_t b = k[R(4)]; std::memcpy(&f, &b, 4); return f; }

static long range_ans = 0, range_dec = 0, range_rec = 0, range_with = 0, range_mism = 0;
static void range_case(int it) {
    std::memset(g_mem + 0x20000, 0xab, OUTLEN);
    std::memset(g_mem + LIST, 0, 0x10000 - 0x4000 * 0 - 0x4000 + 0x4000);   // 0x24000..0x34000
    HlB2P14Param p{};
    p.p0 = pick_float(); p.p4 = pick_float(); p.p8 = pick_float();
    p.id = R(3) == 0 ? -1 : (int32_t)R(3);
    p.b14 = R(3) == 0 ? 1 : (uint8_t)R(3);
    p.b15 = R(3) == 0 ? 1 : (uint8_t)R(3);
    p.b16 = R(4) == 0 ? 0 : 1;
    p.b17 = R(4) == 0 ? 0 : 1;
    p.b18 = R(2) ? 1 : (uint8_t)R(3);
    p.b19 = R(2) ? 1 : (uint8_t)R(3);
    p.b1a = R(3) == 0 ? (uint8_t)R(3) : 0;
    putf(PRM, p.p0); putf(PRM + 4, p.p4); putf(PRM + 8, p.p8); put32(PRM + 0x10, (uint32_t)p.id);
    uint8_t *pb = g_mem + PRM + 0x14;
    pb[0] = p.b14; pb[1] = p.b15; pb[2] = p.b16; pb[3] = p.b17; pb[4] = p.b18; pb[5] = p.b19; pb[6] = p.b1a;
    const int32_t count = (int32_t)R(6);
    const int32_t stride = 0x30 + (int32_t)R(3) * 8;
    uint64_t subp = SUBS, namep = NAMES;
    for (int32_t j = 0; j < count; j++) {
        const uint64_t ia = ITEMS + (uint64_t)j * stride;
        const int type = R(12) == 0 ? 2 : (int)R(2);
        const int32_t n = (int32_t)R(5);
        const int32_t sstride = 0x18 + (int32_t)R(2) * 8;
        const uint64_t sub = subp;
        subp += (uint64_t)(n + 1) * sstride;
        for (int32_t k = 0; k < n; k++) {
            const uint64_t sa = sub + (uint64_t)k * sstride;
            putf(sa + 0x10, R(16) == 0 ? bad_float() : pick_float());
            putf(sa + 0x14, R(4) == 0 ? bad_float() : pick_float());
        }
        uint64_t name = 0;
        if (R(5)) {
            const char *words[] = {"ab", "cdef", "", "hello_world", "x"};
            const char *w = words[R(5)];
            name = namep; namep += 32;
            put(name, w, std::strlen(w) + 1);
        }
        put64(ia, name);
        if (type == 0) { put64(ia + 8, sub); put32(ia + 0x10, (uint32_t)n); put32(ia + 0x14, (uint32_t)sstride); }
        else { put64(ia + 0x18, sub); put32(ia + 0x20, (uint32_t)n); put32(ia + 0x24, (uint32_t)sstride); }
        put32(ia + 0x28, (uint32_t)type);
        put32(ia + 0x2c, R(3));
    }
    put64(LIST, ITEMS); put32(LIST + 8, (uint32_t)count); put32(LIST + 0xc, (uint32_t)stride);
    const int32_t cap = (int32_t)R(9) - 1;
    uint8_t inputs[0x10000]; std::memcpy(inputs, g_mem + LIST, INLEN);
    HlB2P14Mem mem{host_read, nullptr};
    static HlB2P14Out out;
    std::memset(&out, 0, sizeof out);
    if (hl_b2p14_range(&mem, &p, ITEMS, count, stride, cap, &out) != 0) { range_dec++; return; }
    range_ans++;
    uint8_t nat[OUTLEN]; std::memset(nat, 0xab, sizeof nat);
    for (uint32_t i = 0; i < out.emitted; i++) {
        if ((uint64_t)out.emit[i].index * 0x30 + 0x30 > OUTLEN) { std::printf("range: record %u beyond the compared window (it %d)\n", out.emit[i].index, it); range_mism++; return; }
        std::memcpy(nat + (uint64_t)out.emit[i].index * 0x30, out.emit[i].rec, HL_B2P14_REC);
    }
    oracle_fatal = 0;
    const uint32_t ret = oracle_range(OUT, (uint32_t)cap, LIST, PRM);
    if (out.emitted) range_with++;
    range_rec += out.emitted;
    if (oracle_fatal || ret != out.total || std::memcmp(nat, g_mem + OUT, OUTLEN) || std::memcmp(inputs, g_mem + LIST, INLEN)) {
        if (++range_mism < 6) {
            std::printf("RANGE MISMATCH it %d cap %d count %d: oracle total %u native total %u fatal %d inputs %s\n", it, cap, count, ret, out.total, oracle_fatal,
                        std::memcmp(inputs, g_mem + LIST, INLEN) ? "CHANGED" : "same");
            for (uint32_t o = 0; o < OUTLEN; o++) if (nat[o] != g_mem[OUT + o]) { std::printf("  out+%03x native %02x oracle %02x\n", o, nat[o], g_mem[OUT + o]); break; }
        }
    }
}

static long clone_ans = 0, clone_dec = 0, clone_mism = 0, clone_inline = 0;
static void clone_case(int it) {
    uint8_t src[RECLEN];
    for (auto &b : src) b = (uint8_t)rng();
    bool any_inline = false;
    for (int k = 0; k < 8; k++) {
        const uint32_t b = 0x48 * k, pick = R(5);
        const uint32_t nbits = pick == 0 ? 0 : pick == 1 ? R(9) : pick == 2 ? R(0x100) : pick == 3 ? 0xfffffff9u + R(7) : (R(8) == 0 ? 0x1000 + R(0x1000) : R(0x20));
        std::memcpy(src + b + 0x14, &nbits, 4);   // the bit count the guest copies by (+0x14)
        const uint32_t other = R(0x30);
        std::memcpy(src + b + 0x10, &other, 4);   // +0x10: another small count the guest only copies (a kernel that took it for the length would differ)
        src[b + 0x20] = (uint8_t)R(4);
        if (k == 0 ? src[b + 0x20] == 1 : (src[b + 0x20] & 1)) any_inline = true;
    }
    const int32_t m = (int32_t)R(14) - 3;
    std::memcpy(src + 0x400, &m, 4);
    for (int i = 0; i < 8; i++) src[0x280 + 0x30 * i + 0x10] = (uint8_t)R(3);
    put(SRC, src, RECLEN);
    std::memset(g_mem + DST, 0xab, RECLEN);
    uint8_t img[0x404];
    if (hl::p06::clone_build(src, SRC, DST, 0x849d5118ull, img) != 0) { clone_dec++; return; }
    clone_ans++;
    if (any_inline) clone_inline++;
    uint8_t nat[RECLEN]; std::memset(nat, 0xab, sizeof nat);
    for (unsigned r = 0; r < hl::p06::kCloneRunCount; r++) std::memcpy(nat + hl::p06::kCloneRuns[r].off, img + hl::p06::kCloneRuns[r].off, hl::p06::kCloneRuns[r].len);
    oracle_clone(DST, SRC);
    uint8_t srcafter[RECLEN]; std::memcpy(srcafter, g_mem + SRC, RECLEN);
    if (std::memcmp(nat, g_mem + DST, RECLEN) || std::memcmp(srcafter, src, RECLEN)) {
        if (++clone_mism < 6) {
            std::printf("CLONE MISMATCH it %d\n", it);
            int shown = 0;
            for (uint32_t o = 0; o < RECLEN && shown < 8; o++) if (nat[o] != g_mem[DST + o]) { std::printf("  dst+%03x native %02x oracle %02x\n", o, nat[o], g_mem[DST + o]); shown++; }
        }
    }
}

// the p10 scan's frame (docs/native-engine/b2-p10.md): the guest does sub sp, sp, #0xe0, keeps x29 = sp + 0x80, and passes sp + 0x48 (= entry sp - 0x98) to the emit
static int scan_probe() {
    const uint64_t CTX = 0x50000, TBL = 0x50100, RB = 0x50200, PTAB = 0x50300, ELEMS = 0x50400, OBJ = 0x50500, BLK = 0x50700, S = 0x50800, LST = 0x50900;
    std::memset(g_mem + 0x50000, 0, 0x1000);
    put64(CTX + 0x20, TBL); put64(CTX + 0x38, RB); put64(CTX + 0x50, PTAB); put64(CTX + 0x930, 0);
    put64(TBL, ELEMS); put32(RB, 0); put32(RB + 4, 1);
    put64(ELEMS, OBJ);
    g_mem[OBJ + 0x18] = 1; put64(OBJ + 0x30, ~0ull); put64(OBJ + 0x38, ~0ull); put64(OBJ + 0x40, ~0ull);
    putf(OBJ + 0x28, -1.0f); for (int i = 0; i < 4; i++) putf(OBJ + 0xa0 + 4 * i, 1.0f);
    put64(BLK, S); for (int i = 0; i < 4; i++) putf(S + 0x60 + 4 * i, 1.0f);
    put64(PTAB, LST); put64(LST, LST + 0x40); put64(LST + 8, LST + 0x40);
    oracle_emit_n = 0;
    oracle_scan(CTX, 0, ~0ull, ~0ull, BLK, 0);
    const uint64_t sp0 = 0x108000;
    if (oracle_emit_n != 1) { std::printf("scan probe: the emit was called %llu times (expected 1)\n", (unsigned long long)oracle_emit_n); return 1; }
    if (oracle_emit_x1 != sp0 - 0x98 || oracle_emit_sp != sp0 - 0xe0 || oracle_emit_x29 != sp0 - 0xe0 + 0x80) {
        std::printf("scan probe: emit x1 %llx (want %llx) sp %llx (want %llx) x29 %llx (want %llx)\n", (unsigned long long)oracle_emit_x1, (unsigned long long)(sp0 - 0x98),
                    (unsigned long long)oracle_emit_sp, (unsigned long long)(sp0 - 0xe0), (unsigned long long)oracle_emit_x29, (unsigned long long)(sp0 - 0xe0 + 0x80));
        return 1;
    }
    std::printf("scan frame probe: emit x1 = entry sp - 0x98, callee sp = entry sp - 0xe0, x29 = sp + 0x80 (as the host now sets them)\n");
    return 0;
}

int main(int argc, char **argv) {
    const int N = argc > 1 ? atoi(argv[1]) : 20000;
    rng.seed(argc > 2 ? atoll(argv[2]) : 1);
    if (!oracle_init()) { std::puts("init failed"); return 2; }
    g_mem = oracle_mem();
    for (int it = 0; it < N; it++) range_case(it);
    for (int it = 0; it < N; it++) clone_case(it);
    std::printf("p14fix oracle: range %ld answered (%ld with records, %ld records) %ld declined, mismatches %ld; clone %ld answered (%ld with an inline set) %ld declined, mismatches %ld\n",
                range_ans, range_with, range_rec, range_dec, range_mism, clone_ans, clone_inline, clone_dec, clone_mism);
    if (scan_probe()) return 1;
    return (range_mism || clone_mism || range_ans < N / 4 || clone_ans < N / 4) ? 1 : 0;
}
