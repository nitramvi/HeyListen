// Copyright (C) 2026 Sacrappy

// Driver of tests/test_record_oracle.py: random scenes through hl/app/RecordStep.h and through the REAL lifted 0x80210ae0 (tests/record_oracle_lift.c).
// Everything the guest could have written (the whole window but its stack frame) is compared byte for byte after applying the native's stores; the callee-saved
// registers and d8 too. A scene where the guest reaches a callee (or faults on a record the scene does not build) must not be answered by the native; a scene the
// guest answers may be declined (path A is one path of many), and the declines are counted by reason. Exit 1 on any mismatch.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <random>
#include <vector>
#include "hl/app/RecordStep.h"
extern "C" { uint8_t *oracle_mem(void); int oracle_init(void); int oracle_run(uint64_t, uint64_t, uint64_t, int, int); extern uint64_t oracle_x0, oracle_fpsr; extern int oracle_dbad, oracle_v8_low_ok, oracle_v8_upper_zero, oracle_v8_upper_same; }
using namespace hl::app;
static uint8_t* g_mem;
static bool in_win(uint64_t a, uint64_t n) { return a >= 0x10000 && a + n <= 0x110000 && a + n >= a; }
static int host_read(void*, uint64_t a, void* p, uint64_t n) {
  if (!in_win(a, n)) return 0;
  std::memcpy(p, g_mem + a, n);
  return 1;
}
static const uint64_t X0 = 0x1f000, X1 = 0x20000, TBL = 0x21000, RECS = 0x22000, X2 = 0x23000, SUB = 0x23800, LST = 0x24000;
static const uint64_t FRAME = 0x1200;
static RsOut g_out;
int main(int argc, char** argv) {
  const int N = argc > 1 ? atoi(argv[1]) : 20000;
  const int fzmode = argc > 3 ? atoi(argv[3]) : 0;
  if (!oracle_init()) { puts("init failed"); return 2; }
  g_mem = oracle_mem();
  std::mt19937_64 rng(argc > 2 ? atoll(argv[2]) : 1);
  auto U = [&](float a, float b) { return a + (b - a) * (float)((rng() >> 40) / 16777216.0); };
  // values with few mantissa bits half of the time: sums and products land on exact and midpoint cases
  static const uint32_t special[] = {0x00000001u, 0x007fffffu, 0x80000001u, 0x7fc00000u, 0xff800000u, 0x7f800000u, 0x7f7fffffu, 0x00800000u, 0x80000000u, 0x3f800000u};
  auto V = [&](float a, float b) {
    if (rng() % 90 == 0) { float f; const uint32_t sb = special[rng() % 10]; std::memcpy(&f, &sb, 4); return f; }   // subnormals, NaN, infinities, extremes: the native must decline
    return (rng() % 2) ? std::round(U(a, b) * 64.0f) / 64.0f : U(a, b);
  };
  auto put = [&](uint64_t a, const void* p, size_t n) { std::memcpy(g_mem + a, p, n); };
  auto putf = [&](uint64_t a, float f) { put(a, &f, 4); };
  auto put32 = [&](uint64_t a, uint32_t v) { put(a, &v, 4); };
  auto put64 = [&](uint64_t a, uint64_t v) { put(a, &v, 8); };
  auto put8 = [&](uint64_t a, uint8_t v) { g_mem[a] = v; };
  long why[32] = {0}, answered = 0, called = 0, faulted = 0, declined_guest_ok = 0, mism = 0, total_ans = 0, picks_neg = 0, dec[6] = {0, 0, 0, 0, 0, 0}, stg[16] = {0}, skipped = 0, runs_total = 0;
  std::vector<uint8_t> snap(0x100000), after(0x100000), img(0x100000);
  for (int it = 0; it < N; it++) {
    std::memset(g_mem + 0x10000, 0, 0x100000);
    // the owner
    put64(X1 + 0x10, TBL);
    put64(X1 + 0x30, (rng() % 5 == 0) ? LST : 0);
    putf(X1 + 0x38, V(0, 2)); putf(X1 + 0x3c, V(0, 2));
    put8(X1 + 0x29, (rng() % 4 == 0) ? 1 : 0);
    put8(X1 + 0x4f, (uint8_t)(rng() % 3)); put8(X1 + 0x4d, (uint8_t)(rng() % 3));
    const uint32_t count = 1 + (uint32_t)(rng() % 3);
    put32(TBL + 0x180, count); put64(TBL + 0x188, RECS); putf(TBL + 0xd4, V(0.1f, 2)); put32(TBL + 0xcc, (uint32_t)rng());
    // the records
    static const uint32_t extra[] = {0, 0, 0, 0, 0, 0, 0x10000, 0x40000, 0x80000, 0x100000, 0x200000, 0x400000, 0x800000, 8, 0x20};
    for (uint32_t r = 0; r < 4; r++) {
      const uint64_t R = RECS + 0x4c * r;
      uint32_t F = (uint32_t)rng() & 0xffffu;
      if (rng() % 3 == 0) F &= ~0x30u;
      F &= ~0x8u;
      if (rng() % 7 == 0) F |= extra[rng() % 15];
      put32(R, F);
      putf(R + 4, V(-1, 1)); putf(R + 8, V(-1, 1)); putf(R + 0xc, (rng() % 24 == 0) ? 0.0f : V(0.05f, 2)); putf(R + 0x10, V(-1, 1)); putf(R + 0x14, V(-0.5f, 3));
      putf(R + 0x18, V(-1, 1)); putf(R + 0x20, V(-1, 1)); putf(R + 0x24, (rng() % 8) ? V(-2, -0.1f) : V(0, 2)); putf(R + 0x30, V(-1, 1));
    }
    // the entity
    int pick = (int)(rng() % 5) - ((rng() % 14 == 0) ? 5 : 0);   // -5..-1 returns at once; 3 and 4 are past the table (read record 0)
    put8(X2 + 0x96, (uint8_t)(int8_t)pick);
    put64(X2 + 0x48, (rng() % 14 == 0) ? SUB : 0);
    // the flagged records' route: a table of handlers indexed by the halfword at +0x9a (a set entry is called)
    if (rng() % 3 == 0) {
      put32(X2 + 0x9a - 2, 0); g_mem[X2 + 0x9a] = (uint8_t)(rng() % 4); g_mem[X2 + 0x9b] = (rng() % 6 == 0) ? 0x80 : 0;
      put64(X0 + 0x10, TBL); put32(TBL + 0x38, 1 + (uint32_t)(rng() % 3)); put64(TBL + 0x40, 0x25000);
      for (int e = 0; e < 3; e++) put64(0x25000 + 8 * e, (rng() % 3) ? X2 : 0);
    }
    { const uint32_t k = (uint32_t)(rng() % 30); putf(X2 + 0xbc, k == 0 ? 0.0f : k == 1 ? -0.0f : (k < 4) ? V(0, 1) : -1.0f); }
    put32(X2 + 0xa0, (uint32_t)rng());
    // ties the compares are sharp on: the table's limit equals the rounded sum
    if (rng() % 4 == 0 && pick >= 0) {
      const uint64_t R = RECS + 0x4c * (uint32_t)((uint32_t)pick < count ? pick : 0);
      float f38, t, prog, s3, s1; std::memcpy(&f38, g_mem + X1 + 0x38, 4); std::memcpy(&t, g_mem + TBL + 0xd4, 4); std::memcpy(&prog, g_mem + X1 + 0x3c, 4);
      std::memcpy(&s3, g_mem + R + 4, 4); std::memcpy(&s1, g_mem + R + 0xc, 4);
      volatile float prod = f38 * t, m = prod * s1, a = s3 + m, sc = a * 10000.0f;
      const float s5 = std::round(sc) / 10000.0f;
      (void)prog;
      switch (rng() % 9) {
        case 0: putf(R + 0x14, s5); break;                                     // s5 >= s3b at equality
        case 1: putf(R + 0x10, s5); putf(R + 0x14, s5 + 1.0f); break;
        case 2: { float a4 = s5; putf(R + 8, a4); } break;
        case 3: putf(X1 + 0x3c, 0.0f); break;                                  // sc == 0
        case 4: putf(X1 + 0x38, 0.0f); break;                                  // no product: the progress is exactly 0 more often
        case 5: putf(R + 0x24, 0.0f); break;                                   // limit == 0
        case 6: putf(R + 4, -m); break;                                        // the sum is exactly zero
        case 7: { float v; std::memcpy(&v, g_mem + R + 0x10, 4); putf(R + 0x14, v); } break;   // s3b == s0c
        default: {                                                              // c20 == room (owner byte 0x29 set: the sum block does not rewrite +0x20)
          put8(X1 + 0x29, 1);
          float c24, c14, c18; std::memcpy(&c24, g_mem + R + 0x24, 4); std::memcpy(&c14, g_mem + R + 0x14, 4); std::memcpy(&c18, g_mem + R + 0x18, 4);
          volatile float top = c24 < 0.0f ? c14 : c24, diff = top - c18, lowv = c18 > 0.0f ? diff : 0.0f, used = lowv < 0.0f ? 0.0f : lowv, room = top - used;
          putf(R + 0x20, room);
        } break;
      }
    }
    // aliasing: the picked record placed over the owner, the entity or the table, so that its stores land on fields read later (and its reads on fields it stored)
    if (rng() % 7 == 0) {
      static const uint64_t bases[] = {X1 + 0x20, X1 + 0x34, X2 + 0x60, X2 + 0x70, TBL + 0xc0, TBL + 0xb8, X2 + 0xa0 - 0x18, X2 + 0xbc - 0x24};
      const uint64_t B = bases[rng() % 8];
      put32(TBL + 0x180, 1);
      put8(X2 + 0x96, 0);
      put64(TBL + 0x188, B);
      put(B, g_mem + RECS, 0x4c);
      if (B == X2 + 0xbc - 0x24) putf(X2 + 0xbc, -1.0f);
    }
    const int8_t pk = (int8_t)g_mem[X2 + 0x96];
    if (pk < 0) picks_neg++;
    const uint64_t sp = 0x108000;
    RsArgs va{X1, X2, sp, fzmode != 0};
    const int rc = record_step({host_read, nullptr}, va, g_out);
    if (rc == RS_READ) { skipped++; continue; }
    std::memcpy(snap.data(), g_mem + 0x10000, snap.size());
    const int hit = oracle_run(X0, X1, X2, fzmode, pk >= 0);
    std::memcpy(after.data(), g_mem + 0x10000, after.size());
    std::memcpy(g_mem + 0x10000, snap.data(), snap.size());
    if (hit) {
      called++;
      if (hit == 2) faulted++;
      if (rc == RS_ANSWERED) { mism++; if (mism < 6) printf("the guest reaches a callee but the native answers (it %d)\n", it); }
      continue;
    }
    if (rc != RS_ANSWERED) { declined_guest_ok++; dec[rc]++; if (rc == RS_PATH) why[g_out.why & 31]++; continue; }
    answered++;
    if (!oracle_v8_low_ok || !(g_out.stage != 0 ? oracle_v8_upper_zero : oracle_v8_upper_same)) { mism++; if (mism < 6) printf("d8 differs (it %d stage %d)\n", it, g_out.stage); }
    // the guest leaves the context in x0 and raises no flag but the inexact one (its stores are the whole effect; the host leaves x0 and FPSR alone)
    if (oracle_x0 != X0) { mism++; if (mism < 6) printf("x0 changed %llx (it %d)\n", (unsigned long long)oracle_x0, it); }
    if (oracle_fpsr & ~0x10ull) { mism++; if (mism < 6) printf("fpsr %llx (it %d)\n", (unsigned long long)oracle_fpsr, it); }
    stg[g_out.stage & 15]++;
    if (g_out.total) total_ans++;
    runs_total += g_out.nruns;
    bool outside = false;
    for (uint32_t k = 0; k < g_out.nruns; k++) if (!in_win(g_out.runs[k].addr, g_out.runs[k].len)) outside = true;
    if (outside) { mism++; printf("a store outside the window (it %d)\n", it); continue; }
    std::memcpy(img.data(), snap.data(), img.size());
    for (uint32_t k = 0; k < g_out.nruns; k++) std::memcpy(img.data() + (g_out.runs[k].addr - 0x10000), g_out.runs[k].bytes, g_out.runs[k].len);
    // the guest's frame (saved registers and locals) is not compared
    std::memcpy(img.data() + (sp - FRAME - 0x10000), after.data() + (sp - FRAME - 0x10000), FRAME);
    if (std::memcmp(img.data(), after.data(), img.size())) {
      mism++;
      if (mism < 6) {
        printf("MISMATCH it %d pick %d stage %d runs %u total %d\n", it, pick, g_out.stage, g_out.nruns, g_out.total);
        int shown = 0;
        for (size_t o = 0; o < img.size() && shown < 12; o += 4) if (std::memcmp(img.data() + o, after.data() + o, 4)) { printf("  +%05zx native %08x oracle %08x\n", o + 0x10000, *(uint32_t*)(img.data() + o), *(uint32_t*)(after.data() + o)); shown++; }
      }
    }
  }
  printf("  path A declines by branch:"); for (int k = 1; k < 32; k++) if (why[k]) printf(" %d:%ld", k, why[k]); printf("\n");
  int cov_fail = 0;
  if (answered * 3 < (answered + declined_guest_ok)) { cov_fail = 1; printf("COVERAGE: path A covers too little: %ld of %ld guest-completed scenes\n", answered, answered + declined_guest_ok); }
  printf("record oracle (fz %d): %d runs, answered %ld (total policy %ld; stage bits: at once/%ld; owner flag %ld; sum block %ld, +e2c %ld; exit flag changes %ld; %ld byte runs), guest reached a callee %ld (%ld by faulting), guest finished but native declined %ld (path %ld, value %ld, frame %ld, big %ld), skipped %ld, mismatches %ld, bad regs %d\n",
         fzmode, N, answered, total_ans, picks_neg, stg[8 + 1], stg[8 + 2], stg[8 + 2 + 4], stg[8 + 1] + stg[8 + 2] + stg[8 + 6], runs_total, called, faulted, declined_guest_ok, dec[RS_PATH], dec[RS_VALUE], dec[RS_OVERLAP], dec[RS_BIG], skipped, mism, oracle_dbad);
  return (mism || oracle_dbad) ? 1 : cov_fail ? 3 : 0;
}
