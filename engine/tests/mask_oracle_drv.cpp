// Copyright (C) 2026 Sacrappy

// Driver of tests/test_mask_oracle.py: random scenes through hl/math/MaskKernels.h (stage 1 and the occlusion walk, stage 2) and through the REAL lifted
// 0x835c1d10 (tests/mask_oracle_lift.c). The record page is compared byte for byte after applying the native's stores; a native answer must not come
// with a filler call reached; every other guest page the function can read must be unchanged. Exit 1 on any mismatch.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <random>
#include "hl/math/MaskKernels.h"
extern "C" { uint8_t *oracle_mem(void); int oracle_init(void); void oracle_run(uint64_t, uint64_t, uint32_t, float, int); extern int oracle_callee_hit; extern int oracle_dbad; }
using namespace hl::math;
static uint8_t* g_mem;
static int host_read(void*, uint64_t a, void* p, uint64_t n) {
  if (a < 0x10000 || a + n > 0x110000 || a + n < a) return 0;
  std::memcpy(p, g_mem + a, n);
  return 1;
}
static const uint64_t REC = 0x20000, BIDX = 0x20800, TABLE = 0x21000, IN = 0x22000, OBJ = 0x30000, O0 = 0x34000, OCC = 0x40000, LEVELS = 0x42000, CELLS = 0x43000, GRID = 0x60000;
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
  long outside = 0, fillers = 0, answered = 0, declined = 0, mism = 0, occl = 0, walked = 0, stores10 = 0, stores30 = 0, hit = 0, levels_used = 0;
  for (int it = 0; it < N; it++) {
    std::memset(g_mem + 0x10000, 0, 0x100000);
    const uint32_t idx = (uint32_t)(rng() % 3);
    const bool friendly = rng() % 3 != 0;
    put64(REC, TABLE); put64(REC + 8, BIDX); g_mem[BIDX + 0x22] = (uint8_t)idx;
    put32(REC + 0x10, (uint32_t)rng()); put32(REC + 0x30, (uint32_t)rng());
    g_mem[REC + 0x24] = (rng() % 4 == 0) ? 8 : 0;
    for (int k = 0; k < 3; k++) put64(TABLE + 0x18 + 8 * k, OBJ + 0x400 * k);
    put64(TABLE + 0x30, O0);
    const bool has_occ = rng() % 4 != 0;
    put64(TABLE + 0x818, has_occ ? OCC : 0);
    // objects: rows at +8, planes at +0xa8, bound at +0x1c8; the bit-3 object also has rows at +0x108
    auto fill_obj = [&](uint64_t o) {
      for (int i = 0; i < 16; i++) putf(o + 8 + 4 * i, U(-2, 2));
      for (int i = 0; i < 8; i++) putf(o + 0xa8 + 4 * i, U(-2, 2));
      for (int i = 0; i < 16; i++) putf(o + 0x108 + 4 * i, U(-2, 2));
      putf(o + 0x1c8, friendly ? U(-4, -0.5f) : U(-3, 3));
      if (friendly) for (int l = 0; l < 4; l++) putf(o + 8 + 16 * l + 12, U(0.5f, 6));   // the offset of each row: v mostly below the radius
    };
    for (int k = 0; k < 3; k++) fill_obj(OBJ + 0x400 * k);
    fill_obj(O0);
    float in[4] = {U(-2, 2), U(-2, 2), U(-2, 2), U(0.05f, 2)};
    put(IN, in, 16);
    const float s = friendly ? U(-0.5f, 2.5f) : U(-1.5f, 3);
    // the occlusion object
    const bool deep = rng() % 2 == 0;
    const uint32_t dens[] = {2u, 8u, 150u, 1500u}, sparse = dens[rng() % 4], dens8 = (rng() % 3 == 0) ? 2u : (rng() % 2 ? 16u : 100000u), fmix = 2u + (uint32_t)(rng() % 3);   // density of the flag bytes in a deep scene's base grid   // deep: every depth far below the query, so the walk runs to its end and the flag bits can be stored
    putf(OCC + 0x6a0, deep ? U(-9, -6) : U(-4, 0.5f));
    g_mem[OCC + 0x6de] = (rng() % 6 == 0) ? (uint8_t)(1 + rng() % 2) : 0;   // modes 1 and 2 only: the stubs stand in for their fillers (other values are not exercised)
    putf(OCC + 0x5c8, U(-2, 2));
    const uint16_t Wd = (uint16_t)(32 + rng() % 200), Hd = (uint16_t)(32 + rng() % 200);
    put(OCC + 0x5d0, &Wd, 2); put(OCC + 0x5d2, &Hd, 2);
    putf(OCC + 0x5d4, U(-60, 60)); putf(OCC + 0x5d8, U(-60, 60)); putf(OCC + 0x5dc, U(0, 120)); putf(OCC + 0x5e0, U(0, 120));
    put32(OCC, (uint32_t)rng());
    g_mem[OCC + 0x6da] = (uint8_t)(int8_t)((int)(rng() % 5) - 1);
    const uint32_t cnt14 = (uint32_t)(1 + rng() % 4), cnt16 = (uint32_t)(1 + rng() % 200);
    put32(OCC + 0x6c0, cnt14); put64(OCC + 0x6c8, LEVELS); put32(OCC + 0x6b0, cnt16); put64(OCC + 0x6b8, CELLS);
    for (uint32_t l = 0; l < 4; l++) { const uint16_t st = (uint16_t)(1 + rng() % 40), off = (uint16_t)(rng() % 100); put(LEVELS + 6 * l, &st, 2); put(LEVELS + 6 * l + 4, &off, 2); }
    for (uint32_t c2 = 0; c2 < 200; c2++) {
      putf(CELLS + 12 * c2, deep ? U(-9, -6) : rng() % 3 ? U(-4, -0.3f) : U(-1, 1)); putf(CELLS + 12 * c2 + 4, deep ? (rng() % fmix == 0 ? U(-3, 3) : U(-9, -6)) : U(-3, 3));
      g_mem[CELLS + 12 * c2 + 8] = deep ? ((rng() % dens8 == 0) ? (uint8_t)rng() : 0) : ((rng() % 4 == 0) ? (uint8_t)rng() : 0);
    }
    const int32_t stride5c0 = (int32_t)(1 + rng() % 256);
    put(OCC + 0x5c0, &stride5c0, 4); put64(OCC + 0x668, GRID);
    for (uint32_t c2 = 0; c2 < 0x10000; c2++) { putf(GRID + 8 * c2, deep ? U(-9, -6) : rng() % 3 ? U(-4, -0.3f) : U(-1, 1)); g_mem[GRID + 8 * c2 + 7] = deep ? ((rng() % sparse == 0) ? (uint8_t)(1 + rng() % 3) : 0) : ((rng() % 3 == 0) ? (uint8_t)rng() : 0); }   // deep: sparse flag bytes, so the walk's extent decides the result
    const uint32_t flags = (rng() % 4 == 0) ? 0u : 0x10u;
    // oracle, then the native on the same (unchanged) scene
    uint8_t before[0x1000]; std::memcpy(before, g_mem + REC, 0x1000);
    uint8_t snapA[0x2000]; std::memcpy(snapA, g_mem + TABLE, 0x2000);
    // the native first, on the untouched scene: a decline for a read outside the guest means the guest would read wild memory too (the lifted text has no guard), so the oracle is skipped
    HlB2P21Mem mem{host_read, nullptr};
    HlB2P21Out out{};
    const int rc = mask_update(mem, REC, IN, s, flags, out);
    // an occlusion decline (modes 1 and 2) is not run either: the stub fillers leave the scratch the guest reads next unwritten, so the lifted text would read wild memory
    if (rc == HL_B2P21_OCCLUSION) { fillers++; continue; }
    if (rc == HL_B2P21_READ) { outside++; if (outside < 4) printf("native declined a read outside the window (it %d): the generator keeps every address inside\n", it); continue; }
    oracle_callee_hit = 0;
    oracle_run(REC, IN, flags, s, fzmode);
    // (the grid is not compared whole: the function does not write it; an unexpected store would show in the record page or the pages below)
    uint8_t after[0x1000]; std::memcpy(after, g_mem + REC, 0x1000);
    const int hitnow = oracle_callee_hit;
    if (rc != HL_B2P21_ANSWERED) { declined++; std::memcpy(g_mem + REC, after, 0x1000); continue; }
    answered++;
    if (hitnow) { hit++; mism++; if (mism < 5) printf("ANSWERED but a filler was reached (it %d)\n", it); }
    if ((flags & 0x10) && has_occ) occl++;
    uint8_t img[0x1000]; std::memcpy(img, before, 0x1000);
    if (out.store) { std::memcpy(img + 0x10, &out.word, 4); stores10++; }
    if (out.store30) { std::memcpy(img + 0x30, &out.word30, 4); stores30++; }
    if (out.store30) walked++;
    if (std::memcmp(img, after, 0x1000) || std::memcmp(snapA, g_mem + TABLE, 0x2000) ) {
      mism++;
      if (mism < 5) {
        printf("MISMATCH it %d flags %x idx %u occ %d mode %u f24 %x w30 %08x lev %d stride %d\n", it, flags, idx, (int)has_occ, g_mem[OCC + 0x6de], g_mem[REC + 0x24], *(uint32_t*)(before + 0x30), (int)(int8_t)g_mem[OCC + 0x6da], *(int32_t*)(g_mem + OCC + 0x5c0));
        for (int o = 0; o < 0x1000; o += 4) if (std::memcmp(img + o, after + o, 4)) printf("  rec+%03x native %08x oracle %08x\n", o, *(uint32_t*)(img + o), *(uint32_t*)(after + o));
      }
    }
    std::memcpy(g_mem + REC, after, 0x1000);
    (void)levels_used;
  }
  printf("mask oracle (fz %d): %d runs, answered %ld (with the occlusion object %ld; rec+0x10 stores %ld, rec+0x30 stores %ld) declined %ld, skipped: filler modes %ld, read outside the window %ld (must be 0), mismatches %ld, v8 bad %d\n", fzmode, N, answered, occl, stores10, stores30, declined, fillers, outside, mism, oracle_dbad);
  if (outside) mism++;
  return (mism || oracle_dbad) ? 1 : 0;
}
