// Copyright (C) 2026 Sacrappy

// Driver of tests/test_fit_oracle.py: random scenes (a record with an affine and a projective block, a mode table, a two-level vertex table, a pixel grid)
// through hl/math/FrustumFit.h and through the REAL lifted 0x80733be0 (tests/fit_oracle_lift.c). Everything the guest could have written (the whole window
// but its stack, the global pages) is compared byte for byte after applying the native's stores. Exit 1 on any mismatch.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <random>
#include <vector>
#include "hl/math/FrustumFit.h"
extern "C" { uint8_t *oracle_mem(void); int oracle_init(void); uint64_t oracle_run(uint64_t, uint64_t, uint32_t, uint64_t, int); extern int oracle_callee_hit; extern int oracle_dbad; }
using namespace hl::math;
static uint8_t* g_mem;
static const uint64_t PG_A = 0x84ca2000ULL, PG_B = 0x84ca5000ULL, PG_K = 0x83e40000ULL;
static int host_read(void*, uint64_t a, void* p, uint64_t n) {
  const bool win = a >= 0x10000 && a + n <= 0x110000 && a + n >= a;
  const bool pg = (a >= PG_A && a + n <= PG_A + 0x1000) || (a >= PG_B && a + n <= PG_B + 0x2000) || (a >= PG_K && a + n <= PG_K + 0x1000);
  if (!win && !pg) return 0;
  std::memcpy(p, g_mem + a, n);
  return 1;
}
static const uint64_t REC = 0x20000, TABLE = 0x24000, PAIR = 0x25000, ARR = 0x30000, SUBS = 0x31000, VERTS = 0x40000, GVAL = 0x84ca5900ULL;
int main(int argc, char** argv) {
  const int N = argc > 1 ? atoi(argv[1]) : 20000;
  const int fzmode = argc > 3 ? atoi(argv[3]) : 0;
  if (!oracle_init()) { puts("init failed"); return 2; }
  g_mem = oracle_mem();
  std::mt19937_64 rng(argc > 2 ? atoll(argv[2]) : 1);
  auto U = [&](float a, float b) { return a + (b - a) * (float)((rng() >> 40) / 16777216.0); };
  auto put = [&](uint64_t a, const void* p, size_t n) { std::memcpy(g_mem + a, p, n); };
  auto putf = [&](uint64_t a, float f) { put(a, &f, 4); };
  auto put32 = [&](uint64_t a, uint32_t v) { put(a, &v, 4); };
  auto put64 = [&](uint64_t a, uint64_t v) { put(a, &v, 8); };
  const float picks[] = {0, 1, -1, 0.5f, -0.5f, 2, -2, 0.25f, -0.0f, 0, 0, -0.0f};   // zeros of both signs: the guest's products with the zero vector decide a sign of zero
  long answered = 0, declined = 0, mism = 0, total_ans = 0, stores = 0, empty = 0, flagged = 0, skipped = 0, bymode[3] = {0, 0, 0};
  std::vector<uint8_t> snap(0x100000 - 0x10000), after(0x100000 - 0x10000), img(0x100000 - 0x10000);
  for (int it = 0; it < N; it++) {
    std::memset(g_mem + 0x10000, 0, 0x100000);
    std::memset(g_mem + PG_A, 0, 0x1000); std::memset(g_mem + PG_B, 0, 0x2000); std::memset(g_mem + PG_K, 0, 0x1000);
    const bool structured = rng() % 4 == 0;
    // the globals
    put64(PG_A + 0xd48, TABLE);
    const uint32_t idx = (uint32_t)(rng() % 5);   // 3 and 4 read the table's first word
    uint32_t modes[3];
    for (int k = 0; k < 3; k++) modes[k] = (rng() % 12 == 0) ? 0u : (1u + (uint32_t)(rng() % 2));
    put(TABLE, modes, 12);
    const uint32_t mode = modes[idx < 3 ? idx : 0];
    put64(PG_B + 0x858, GVAL);
    put32(GVAL, (rng() % 3 == 0) ? 1u : (uint32_t)(rng() % 4));
    float rowA[4], rowB[4];
    for (int i = 0; i < 4; i++) { rowA[i] = U(-2, 2); rowB[i] = U(-2, 2); }
    put(PG_K + 0x490, rowA, 16); put(PG_K + 0xba0, rowB, 16);
    // the record
    float m[12], q[16];
    for (int i = 0; i < 12; i++) m[i] = structured ? picks[rng() % 12] : U(-1.5f, 1.5f);
    for (int i = 0; i < 16; i++) q[i] = structured ? picks[rng() % 12] : U(-1, 1);
    if (!structured) { q[12] = U(-0.3f, 0.3f); q[13] = U(-0.3f, 0.3f); q[14] = U(-0.3f, 0.3f); q[15] = (rng() % 8 == 0) ? U(-3, 3) : U(1, 3); }
    put(REC + 0x158, m, 48); put(REC + 0x188, q, 64);
    const uint32_t sel = (uint32_t)(rng() % 3);
    put32(REC + 0xc8, sel);
    put32(REC + 0x614, 0); g_mem[REC + 0x614] = (uint8_t)rng();
    putf(REC + 0x12c, (rng() % 4 == 0) ? 0.0f : U(0, 2));
    for (uint64_t o = 0; o < 0x40; o += 4) put32(REC + 0x238 + o, 0x5a5a5a5au);   // sentinel under the block's first words (stray stores show)
    // the vertex source (the two possible slots the selector can reach are both made; the guest uses one)
    for (int slot = 0; slot < 3; slot++) {
      const uint64_t S = REC + 0x98 + 0x18 * slot;
      const uint32_t outer = (rng() % 9 == 0) ? 0u : (uint32_t)(1 + rng() % 4);
      const uint32_t limit = (rng() % 3 == 0) ? (uint32_t)(rng() % 4) : 8u;
      const uint64_t arr = ARR + 0x100 * slot;
      put32(S, limit); put64(S + 8, arr); put32(S + 0x10, outer);
      for (uint32_t i = 0; i < 8; i++) {
        const uint64_t sub = SUBS + 0x400 * slot + 0x40 * i;
        put64(arr + 8 * i, sub);
        const uint32_t cnt = (rng() % 8 == 0) ? 0u : (uint32_t)(1 + rng() % 6);
        const uint32_t lim = (rng() % 3 == 0) ? (uint32_t)(rng() % 3) : 8u;
        const uint64_t vp = VERTS + 0x1000 * slot + 0x100 * i;
        put32(sub, lim); put64(sub + 8, vp); put32(sub + 0x10, cnt);
        for (uint32_t k = 0; k < 8; k++) for (int c2 = 0; c2 < 3; c2++) putf(vp + 12 * k + 4 * c2, structured ? picks[rng() % 12] : U(-3, 3));
      }
    }
    int32_t gw = (int32_t)(1 + rng() % 4096), gh = (int32_t)(1 + rng() % 4096);
    if (rng() % 10 == 0) gw = (int32_t)(rng() % 3);
    if (rng() % 10 == 0) gh = -(int32_t)(rng() % 100);
    put(PAIR, &gw, 4); put(PAIR + 4, &gh, 4);
    if (mode == 0) {   // the guest takes the translated-callee path: only the native's decline is checked
      FitMem fm{host_read, nullptr}; FitOut o{};
      if (frustum_fit(fm, REC, idx, PAIR, fzmode != 0, o) != FIT_MODE0) { mism++; printf("mode 0 not declined (it %d)\n", it); }
      skipped++;
      continue;
    }
    std::memcpy(snap.data(), g_mem + 0x10000, snap.size());
    oracle_callee_hit = 0;
    oracle_run(REC, 0, idx, PAIR, fzmode);
    std::memcpy(after.data(), g_mem + 0x10000, after.size());
    if (oracle_callee_hit) { mism++; printf("a callee stub was reached (it %d)\n", it); }
    // the native on the original scene (restore, run, apply)
    std::memcpy(g_mem + 0x10000, snap.data(), snap.size());
    FitMem fm{host_read, nullptr};
    FitOut out{};
    const int rc = frustum_fit(fm, REC, idx, PAIR, fzmode != 0, out);
    std::memcpy(g_mem + 0x10000, after.data(), after.size());
    if (rc != FIT_ANSWERED) { declined++; continue; }
    answered++;
    if (out.total) total_ans++;
    bymode[mode]++;
    if (mode == 2 && (g_mem[REC + 0x614] & 1)) flagged++;
    std::memcpy(img.data(), snap.data(), img.size());
    if (out.store) {
      stores++;
      std::memcpy(img.data() + (REC + 0x618 - 0x10000), out.rect, 16);
      std::memcpy(img.data() + (REC + 0x238 - 0x10000), out.block, 112);
    } else empty++;
    // the guest's stack lives at 0x108000 (outside this range); everything else must agree
    if (std::memcmp(img.data(), after.data(), img.size())) {
      mism++;
      if (mism < 6) {
        printf("MISMATCH it %d mode %u idx %u sel %u b614 %02x store %d\n", it, mode, idx, sel, g_mem[REC + 0x614], out.store);
        int shown = 0;
        for (size_t o = 0; o < img.size() && shown < 12; o += 4) if (std::memcmp(img.data() + o, after.data() + o, 4)) { printf("  +%05zx native %08x oracle %08x\n", o + 0x10000, *(uint32_t*)(img.data() + o), *(uint32_t*)(after.data() + o)); shown++; }
      }
    }
  }
  if (declined * 10 > answered + declined) { mism++; printf("too many declines: %ld of %ld (a kernel that declines what the guest answers is a regression, not a mismatch)\n", declined, answered + declined); }
  printf("fit oracle (fz %d): %d runs, answered %ld (total policy %ld; modes 1/2: %ld/%ld, pixel mode %ld; with stores %ld, nothing to store %ld), declined %ld, mode-0 scenes %ld, mismatches %ld, bad regs %d\n",
         fzmode, N, answered, total_ans, bymode[1], bymode[2], flagged, stores, empty, declined, skipped, mism, oracle_dbad);
  return (mism || oracle_dbad) ? 1 : 0;
}
