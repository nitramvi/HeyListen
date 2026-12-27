// Copyright (C) 2026 Sacrappy

// Driver of tests/test_push_oracle.py: random scenes through hl/math/VertexPush.h and through the REAL lifted 0x81b409e0 (tests/push_oracle_lift.c).
// Everything the guest could have written (the whole window but its stack frame) is compared byte for byte after applying the native's stores; x0, FPSR
// (but IXC) and the callee-saved registers too. Exit 1 on any mismatch.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <random>
#include <vector>
#include "hl/math/VertexPush.h"
#include "hl/math/Exact.h"
extern "C" { uint8_t *oracle_mem(void); int oracle_init(void); void oracle_run(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t, int); extern int oracle_callee_hit; extern int oracle_dbad; extern uint64_t oracle_x0, oracle_fpsr; }
using namespace hl::math;
static uint8_t* g_mem;
static const uint64_t CELL_BLOCK = 0x84ca4680ULL, CELL_FLAG = 0x84cb83b0ULL;
static int host_read(void*, uint64_t a, void* p, uint64_t n) {
  const bool win = a >= 0x10000 && a + n <= 0x110000 && a + n >= a;
  const bool pg = (a >= CELL_BLOCK && a + n <= CELL_BLOCK + 8) || (a >= CELL_FLAG && a + n <= CELL_FLAG + 8);
  if (!win && !pg) return 0;
  std::memcpy(p, g_mem + a, n);
  return 1;
}
static const uint64_t OBJ = 0x20000, X1 = 0x21000, X2 = 0x22000, X3 = 0x23000, GP = 0x24000, FLAGB = 0x25000, TP = 0x26000, SLOT = 0x27000;
static const uint64_t ENT = 0x30000, SRC = 0x40000, VOUT = 0x50000, FOUT = 0x58000;
static VpOut g_out;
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
  auto put16 = [&](uint64_t a, uint16_t v) { put(a, &v, 2); };
  long zdist = 0, unexpected = 0, answered = 0, declined = 0, mism = 0, stores = 0, profiler = 0, early = 0, overlapdecl = 0, flagged = 0;
  long path[10] = {0}, bymode[6] = {0}, byflag[3] = {0};
  std::vector<uint8_t> snap(0x100000), after(0x100000), img(0x100000);
  for (int it = 0; it < N; it++) {
    std::memset(g_mem + 0x10000, 0, 0x100000);
    std::memset(g_mem + (CELL_BLOCK & ~0xfffULL), 0, 0x1000); std::memset(g_mem + (CELL_FLAG & ~0xfffULL), 0, 0x1000);
    const bool structured = rng() % 6 == 0;
    const bool close = rng() % 2 == 0;
    uint32_t mode = 1 + (uint32_t)(rng() % 3);
    { const unsigned r = (unsigned)(rng() % 20); if (r == 0) mode = 0; else if (r == 1) mode = 4; else if (r == 2) mode = 5; }
    float s0 = U(0.3f, 3.0f);
    { const unsigned r = (unsigned)(rng() % 20); if (r == 0) s0 = 0.0f; else if (r == 1) s0 = U(-2, -0.1f); else if (r == 2) s0 = -0.0f; }
    uint32_t s0b; std::memcpy(&s0b, &s0, 4);
    const bool slot_null = rng() % 25 == 0, prof_set = rng() % 25 == 0;
    // globals
    put64(CELL_BLOCK, GP); put64(CELL_FLAG, FLAGB); g_mem[FLAGB] = (uint8_t)(rng() % 2);
    put64(TP + 0x20, slot_null ? 0 : SLOT); put64(SLOT + 0x3e0, prof_set ? 0x1234500 : 0);
    float q1[4] = {U(0.5f, 2.0f), U(-2, 2), U(-1, 1), U(-1, 1)};
    if (rng() % 25 == 0) q1[1] = 0.0f;
    if (rng() % 80 == 0) q1[1] = -0.0f;
    put(GP + 0x60, q1, 16); putf(GP + 0x50, U(-0.5f, 0.5f));
    // records
    const uint32_t n = (rng() % 12 == 0) ? (rng() % 2 ? 0u : 0xffffffffu) : (uint32_t)(1 + rng() % 12);
    put64(OBJ + 0x28, ENT); put32(OBJ + 0x30, n); putf(OBJ + 0x38, U(1.5f, 4.0f)); putf(OBJ + 0x40, U(1.5f, 4.0f));
    put64(X1 + 0x20, VOUT);
    const uint32_t stride = 16u * (1u + (uint32_t)(rng() % 3));
    put64(X2 + 0x18, SRC); g_mem[X2 + 0x24] = (uint8_t)stride;
    float M[16];
    for (int i = 0; i < 16; i++) M[i] = structured ? ((float[]){0, 1, -1, 0.5f, -0.0f, 2})[rng() % 6] : U(-1.5f, 1.5f);
    put(X2 + 0x90, M, 64);
    put64(X3 + 0x18, FOUT); putf(X3 + 0x28, U(0.0f, 3.5f)); put32(X3 + 0x40, mode);
    const bool alias = rng() % 40 == 0;
    if (alias) put64(X1 + 0x20, SRC + 16);   // output vectors landing on the sources: the native declines
    float srcv[16][4];
    for (int i = 0; i < 16; i++) { for (int l = 0; l < 4; l++) srcv[i][l] = structured ? ((float[]){0, 1, -1, 0.5f, -0.0f, 2})[rng() % 6] : U(-3, 3); put(SRC + (uint64_t)stride * i, srcv[i], 16); }
    for (uint32_t k = 0; k < (n < 16 ? n : 12); k++) {
      const uint64_t e = ENT + 16ull * k;
      const uint16_t oi = (uint16_t)(rng() % 10), si = (uint16_t)(rng() % 16);
      put16(e, oi); put16(e + 2, si);
      putf(e + 4, U(0, 3.5f)); putf(e + 8, U(0, 3.5f)); putf(e + 12, U(0, 2));
    }
    for (int i = 0; i < 10; i++) {
      float v[4];
      for (int l = 0; l < 4; l++) v[l] = U(-3, 3);
      if (close) {   // near where the entries put them: the push-out and its skip are both reached
        const uint64_t cnt = n < 16 ? n : 12;
        for (uint64_t k = 0; k < cnt; k++) {
          if (rng() % 8 == 0) break;
          uint16_t oi, si; std::memcpy(&oi, g_mem + ENT + 16 * k, 2); std::memcpy(&si, g_mem + ENT + 16 * k + 2, 2);
          if (oi != i) continue;
          for (int l = 0; l < 4; l++) {
            double t = M[12 + l] + (double)M[l] * srcv[si][0] + (double)M[4 + l] * srcv[si][1] + (double)M[8 + l] * srcv[si][2];
            v[l] = (float)(t + U(-0.4f, 0.4f));
          }
        }
      }
      put(VOUT + 16 * i, v, 16);
      putf(FOUT + 4 * i, U(0, 2));
    }
    bool tie = false, tied = false;
    if ((mode == 2 || mode == 3) && n >= 1 && n < 16 && rng() % 4 == 0) {   // ties the float compares of the guest are sharp on: the entry's s7 equals the limits, the distance equals the push limit
      tie = true;
      const uint32_t what = (uint32_t)(rng() % 3);
      float s0m; std::memcpy(&s0m, g_mem + X3 + 0x28, 4);
      const uint32_t k0 = (uint32_t)(rng() % n);
      float dd; std::memcpy(&dd, g_mem + ENT + 16 * k0 + (mode == 3 ? 8 : 4), 4);
      const float s7 = s0m - dd;
      if (what == 0) putf(GP + 0x50, s7);                                   // s7 <= s4 at equality
      else if (what == 1) putf(OBJ + (mode == 3 ? 0x40 : 0x38), s7);        // s7 >= limit at equality (the limit may be below s4: whichever the guest does)
      else {
        tied = true;
        for (uint32_t k = 0; k < n; k++) {   // distinct output slots, each holding exactly its moved vector, the push limit forced to zero
          const uint64_t e = ENT + 16ull * k;
          uint16_t si; std::memcpy(&si, g_mem + e + 2, 2);
          put16(e, (uint16_t)k);
          float v[4];
          for (int l = 0; l < 4; l++) {
            float t = M[12 + l] + M[l] * srcv[si][0];
            t = t + M[4 + l] * srcv[si][1];
            v[l] = t + M[8 + l] * srcv[si][2];
          }
          put(VOUT + 16 * k, v, 16);
          putf(e + 12, 0.0f); putf(FOUT + 4 * k, 0.0f);
        }
      }
    }
    const bool reaches = mode != 0 && !(!(s0 > 0.0f) && (mode & ~1u) == 2);
    const bool prof_scene = reaches && (slot_null || prof_set);
    VpArgs va{OBJ, X1, X2, X3, TP, 0x108000, s0b};
    if (prof_scene) {
      const int rc = vertex_push({host_read, nullptr}, va, g_out);
      if (rc != VP_PROFILER) { mism++; printf("profiler scene not declined (it %d rc %d)\n", it, rc); }
      profiler++;
      continue;
    }
    std::memcpy(snap.data(), g_mem + 0x10000, snap.size());
    oracle_callee_hit = 0;
    oracle_run(OBJ, X1, X2, X3, TP, s0b, fzmode);
    std::memcpy(after.data(), g_mem + 0x10000, after.size());
    if (oracle_callee_hit) { mism++; printf("a callee stub was reached (it %d)\n", it); }
    std::memcpy(g_mem + 0x10000, snap.data(), snap.size());
    const int rc = vertex_push({host_read, nullptr}, va, g_out);
    std::memcpy(g_mem + 0x10000, after.data(), after.size());
    if (rc != VP_ANSWERED) {
      if (rc == VP_OVERLAP) overlapdecl++;
      declined++;
      if (rc == VP_READ) { mism++; printf("read decline it %d\n", it); }
      // a decline the scene has no reason for (random values, not structured, not aliased, a non-zero scale): the kernel fails to answer what the guest answers
      const bool zerodist = !tied && rc == VP_VALUE && hl::math::last_why == hl::math::Why::div_range && hl::math::last_why_values[1] == 0;   // a push-out of a zero distance: the guest divides by zero
      if (zerodist) zdist++;
      else if (!structured && !alias && s0 != 0.0f && rc != VP_OVERLAP) { unexpected++; if (unexpected < 4) printf("unexpected decline %d: it %d mode %u n %u tie %d why %d v %08llx %08llx %08llx\n", rc, it, mode, n, (int)tie, (int)hl::math::last_why, (unsigned long long)hl::math::last_why_values[0], (unsigned long long)hl::math::last_why_values[1], (unsigned long long)hl::math::last_why_values[2]); }
      else if (rc == VP_OVERLAP && !alias) { unexpected++; if (unexpected < 4) printf("unexpected overlap decline: it %d mode %u\n", it, mode); }
      continue;
    }
    answered++;
    bymode[mode < 5 ? mode : 5]++;
    for (int k = 0; k < 10; k++) path[k] += g_out.path[k];
    std::memcpy(img.data(), snap.data(), img.size());
    for (uint32_t k = 0; k < g_out.nstores; k++) { std::memcpy(img.data() + (g_out.stores[k].addr - 0x10000), g_out.stores[k].bytes, g_out.stores[k].len); }
    if (g_out.nstores) stores++;
    if (g_out.fpsr_add) flagged++;
    // the guest's stack frame is below 0x108000 (its saved registers): not compared
    std::memcpy(img.data() + (0x108000 - 0x100 - 0x10000), after.data() + (0x108000 - 0x100 - 0x10000), 0x100);
    bool bad = false;
    if (std::memcmp(img.data(), after.data(), img.size())) bad = true;
    const uint64_t wantx0 = g_out.set_x0 ? g_out.x0val : OBJ;
    if (oracle_x0 != wantx0) bad = true;
    if ((oracle_fpsr & ~0x10ULL) != (uint64_t)g_out.fpsr_add) bad = true;
    if (bad) {
      mism++;
      if (mism < 6) {
        printf("MISMATCH it %d mode %u n %u stores %u x0 %llx/%llx fpsr %llx/%x\n", it, mode, n, g_out.nstores, (unsigned long long)oracle_x0, (unsigned long long)wantx0, (unsigned long long)oracle_fpsr, g_out.fpsr_add);
        int shown = 0;
        for (size_t o = 0; o < img.size() && shown < 12; o += 4) if (std::memcmp(img.data() + o, after.data() + o, 4)) { printf("  +%05zx native %08x oracle %08x\n", o + 0x10000, *(uint32_t*)(img.data() + o), *(uint32_t*)(after.data() + o)); shown++; }
      }
    }
  }
  (void)early; (void)byflag;
  if (unexpected) mism += unexpected;
  if (declined * 5 > answered + declined) { mism++; printf("too many declines: %ld of %ld\n", declined, answered + declined); }
  printf("push oracle (fz %d): %d runs, answered %ld (modes 1/2/3/other: %ld/%ld/%ld/%ld; with stores %ld; flag raised %ld), declined %ld (overlap %ld; zero-distance push %ld; unexpected %ld), profiler scenes %ld, mismatches %ld, bad regs %d\n"
         "  branches: m1 %ld | m3 near %ld exit %ld push %ld skip %ld | m2 dist %ld pos %ld push %ld skip %ld\n",
         fzmode, N, answered, bymode[1], bymode[2], bymode[3], bymode[4] + bymode[5], stores, flagged, declined, overlapdecl, zdist, unexpected, profiler, mism, oracle_dbad,
         path[0], path[1], path[2], path[3], path[4], path[5], path[6], path[7], path[8]);
  return (mism || oracle_dbad) ? 1 : 0;
}
