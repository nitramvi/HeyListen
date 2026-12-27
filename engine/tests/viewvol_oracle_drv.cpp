// Copyright (C) 2026 Sacrappy

// Driver of tests/test_viewvolume_oracle.py: random records through hl/math/ViewVolume.h and through the REAL lifted 0x8025bcc0 (tests/viewvol_oracle_lift.c),
// the two output blocks (every byte, stray stores included) and the record compared. Prints the counts; exit 1 on any mismatch.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <random>
#include "hl/math/ViewVolume.h"
extern "C" { uint8_t *oracle_mem(void); int oracle_init(void); uint64_t oracle_run(uint64_t, uint64_t, int); uint64_t oracle_callee(uint64_t, int); extern int oracle_dbad; }
using namespace hl::math;
static const uint64_t REC = 0x20000, PAIR = 0x30000, OUT20 = 0x40000, OUT21 = 0x41000, GPTR = 0x84ca5858ULL, GVAL = 0x84ca5900ULL, KADDR = 0x83e61010ULL;
int main(int argc, char** argv) {
  const int N = argc > 1 ? atoi(argv[1]) : 20000;
  const int fzmode = argc > 3 ? atoi(argv[3]) : 0;
  if (!oracle_init()) { puts("init failed"); return 2; }
  uint8_t* mem = oracle_mem();
  std::mt19937_64 rng(argc > 2 ? atoll(argv[2]) : 1);
  auto U = [&](float a, float b) { return a + (b - a) * (float)((rng() >> 40) / 16777216.0); };
  const float picks[] = {0, 1, -1, 0.5f, -0.5f, 2, -2, 0.25f};
  auto logu = [&](int lo, int hi) { const float m = std::ldexp(U(1, 2), lo + (int)(rng() % (uint64_t)(hi - lo + 1))); return (rng() & 1) ? m : -m; };
  auto fbits = [](float f) { uint32_t u; memcpy(&u, &f, 4); return u; };
  auto pack_bits = [&]() -> uint32_t {
    const int kind = (int)(rng() % 10);
    uint32_t sign = (rng() & 1) ? 0x80000000u : 0;
    if (kind < 3) return (uint32_t)rng();
    if (kind < 5) { const uint32_t e = (uint32_t)(rng() % 256) << 23; return sign | e | ((uint32_t)rng() & 0x7fffffu); }
    if (kind < 6) { const uint32_t m[] = {0, 1, 0x3fffff, 0x400000, 0x400001, 0x7fffff, 0x200000}; return sign | 0x7f800000u | m[rng() % 7]; }
    const uint32_t E[] = {0, 1, 111, 112, 113, 114, 126, 127, 128, 141, 142, 143, 144, 254};
    return sign | (E[rng() % 14] << 23) | ((uint32_t)rng() & 0x7fffffu);
  };
  long answered = 0, declined = 0, mism = 0, total_ans = 0, quick = 0, by_mode[4] = {0, 0, 0, 0}, nanpack = 0, cl_neg = 0;
  for (int it = 0; it < N; it++) {
    const bool structured = rng() % 3 == 0;
    float a[16], b[12];
    for (int i = 0; i < 16; i++) a[i] = structured ? picks[rng() % 8] : U(-2, 2);
    for (int i = 0; i < 12; i++) b[i] = structured ? picks[rng() % 8] : U(-2, 2);
    if (!structured) { for (int i = 0; i < 4; i++) a[i * 5] += (rng() & 1) ? 2.0f : -2.0f; for (int i = 0; i < 3; i++) b[i * 5] += (rng() & 1) ? 2.0f : -2.0f; }
    if (!structured && rng() % 4 == 0) { a[14] = U(-1.5f, 1); a[10] = U(-1, 1); a[11] = U(-1, 1); }
    memset(mem + REC, 0, 0x1000);
    for (int i = 0; i < 0x1000; i += 4) { uint32_t r = (uint32_t)rng(); if (i >= 0x240 && i < 0x280) memcpy(mem + REC + i, &r, 4); }
    memcpy(mem + REC + 0x110, b, 48);
    memcpy(mem + REC + 0x1a4, a, 64);   // the callee (answering at once) returns x0 + 12: the block it "made"
    uint32_t flags = (rng() % 8 == 0) ? 0u : 4u; if (rng() % 3 == 0) flags |= 0x80u; flags |= (uint32_t)(rng() & 0x300);
    memcpy(mem + REC + 0x5f8, &flags, 4);
    mem[REC + 0x5f0] = (rng() % 5 == 0) ? 1 : (uint8_t)(rng() & 0xfe);
    auto setf = [&](uint32_t off, float f) { memcpy(mem + REC + off, &f, 4); };
    auto setu = [&](uint32_t off, uint32_t v) { memcpy(mem + REC + off, &v, 4); };
    const bool wide = rng() % 2;
    auto pf = [&]() { return rng() % 5 == 0 ? picks[rng() % 8] : (wide ? logu(-20, 20) : U(-3, 3)); };
    setf(0x66c, pf()); setf(0x678, pf()); setf(0x6a4, pf()); setf(0x6a8, pf()); setf(0x6ac, pf()); setf(0x838, pf()); setf(0x83c, pf()); setf(0x840, pf());
    auto cf = [&]() { return rng() % 6 == 0 ? picks[rng() % 8] : U(-0.3f, 1.4f); };
    setf(0x6b4, cf()); setf(0x6b8, cf()); setf(0x7cc, cf()); setf(0x7d0, cf()); setf(0x854, cf()); setf(0x858, cf()); setf(0x85c, rng() % 5 == 0 ? 0.0f : cf());
    setf(0x848, U(0.05f, 8)); setf(0x84c, cf()); setf(0x850, cf());
    setu(0x80c, pack_bits()); setu(0x810, pack_bits()); setu(0x860, (uint32_t)rng()); mem[REC + 0x844] = (uint8_t)rng();
    const float kvals[] = {15.0f, 255.0f, 7.0f, 3.5f, -2.0f, 15.0f, 15.0f};
    const float kv = kvals[rng() % 7]; memcpy(mem + KADDR, &kv, 4);
    const uint64_t gp = GVAL; memcpy(mem + GPTR, &gp, 8);
    const uint32_t gm = (rng() % 4 == 0) ? (uint32_t)(rng() % 4) : (uint32_t)(rng() % 3); memcpy(mem + GVAL, &gm, 4);
    const uint64_t pair[2] = {OUT20, OUT21}; memcpy(mem + PAIR, pair, 16);
    // the native's inputs, read the way the host reads them
    ViewVolumeIn in{};
    memcpy(in.a, mem + REC + 0x1a4, 64); memcpy(in.b, mem + REC + 0x110, 48);
    in.depth_mode = gm; memcpy(&in.flags, mem + REC + 0x5f8, 4);
    auto rf = [&](uint32_t off) { float f; memcpy(&f, mem + REC + off, 4); return f; };
    auto ru = [&](uint32_t off) { uint32_t v; memcpy(&v, mem + REC + off, 4); return v; };
    in.f66c = rf(0x66c); in.f678 = rf(0x678); in.f6a4 = rf(0x6a4); in.f6a8 = rf(0x6a8); in.f6ac = rf(0x6ac); in.f6b4 = rf(0x6b4); in.f6b8 = rf(0x6b8);
    in.f7cc = rf(0x7cc); in.f7d0 = rf(0x7d0); in.f838 = rf(0x838); in.f83c = rf(0x83c); in.f840 = rf(0x840); in.f848 = rf(0x848); in.f84c = rf(0x84c);
    in.f850 = rf(0x850); in.f854 = rf(0x854); in.f858 = rf(0x858); in.f85c = rf(0x85c);
    in.w80c = ru(0x80c); in.w810 = ru(0x810); in.w860 = ru(0x860); in.b844 = mem[REC + 0x844]; in.k = kv; in.fz = fzmode != 0;
    // oracle
    memset(mem + OUT20, 0xA5, 0x1000); memset(mem + OUT21, 0xA5, 0x1000);
    uint8_t recbefore[0x1000]; memcpy(recbefore, mem + REC, 0x1000);
    uint8_t guard20[0x100], guard21[0x100]; memcpy(guard20, mem + OUT20 + 0x60, 0x100 - 0x60 + 0x60); memcpy(guard21, mem + OUT21 + 0x40, 0x100);
    const uint64_t r = oracle_run(REC, PAIR, fzmode);
    if (memcmp(recbefore, mem + REC, 0x1000)) { mism++; if (mism < 4) printf("record changed (it %d)\n", it); }
    const bool nothing = !(flags & 4u) && !(mem[REC + 0x5f0] & 1);
    if (nothing) { quick++; if (r != 0) { mism++; printf("quick path returned %llu\n", (unsigned long long)r); } continue; }
    // native
    ViewVolumeOut out{};
    bool used_total = false;
    const int nr = view_volume(in, out, &used_total);
    if (nr != 1) { declined++; continue; }
    answered++; if (used_total) total_ans++; by_mode[gm & 3]++;
    uint8_t img20[0x60], img21[0x40]; memset(img20, 0xA5, sizeof img20); memset(img21, 0xA5, sizeof img21);
    const uint32_t three = 3; memcpy(img21, &three, 4);
    float v[11]; memcpy(v, out.mid, 12); v[3] = out.mid_radius; memcpy(v + 4, out.near_c, 12); v[7] = out.far_radius; memcpy(v + 8, out.far_c, 12);
    memcpy(img21 + 0x10, v, 44);
    const uint64_t konst = 0xffffffff000000caULL; memcpy(img20, &konst, 8);
    memcpy(img20 + 0x10, mem + REC + 0x248, 0x30); memcpy(img20 + 0x40, out.pack, 32);
    if (r != 1 || memcmp(img20, mem + OUT20, 0x60) || memcmp(img21, mem + OUT21, 0x40) || memcmp(guard20, mem + OUT20 + 0x60, 0x100) || memcmp(guard21, mem + OUT21 + 0x40, 0x100)) {
      mism++;
      if (mism < 5) {
        printf("MISMATCH it %d structured %d mode %u ret %llu\n", it, structured, gm, (unsigned long long)r);
        for (int o = 0; o < 0x60; o += 4) if (memcmp(img20 + o, mem + OUT20 + o, 4)) { float x, y; memcpy(&x, img20 + o, 4); memcpy(&y, mem + OUT20 + o, 4); printf("  x20+%02x native %08x (%g) oracle %08x (%g)\n", o, *(uint32_t*)(img20 + o), x, *(uint32_t*)(mem + OUT20 + o), y); }
        for (int o = 0; o < 0x40; o += 4) if (memcmp(img21 + o, mem + OUT21 + o, 4)) { float x, y; memcpy(&x, img21 + o, 4); memcpy(&y, mem + OUT21 + o, 4); printf("  x21+%02x native %08x (%g) oracle %08x (%g)\n", o, *(uint32_t*)(img21 + o), x, *(uint32_t*)(mem + OUT21 + o), y); }
      }
    }
    (void)fbits; (void)nanpack; (void)cl_neg;
  }
  printf("viewvol oracle (fz %d): %d runs, answered %ld (by the total policy %ld; depth modes 0/1/2/3 = %ld/%ld/%ld/%ld) declined %ld, nothing-to-do %ld, mismatches %ld, v8-v15 bad %d\n",
         fzmode, N, answered, total_ans, by_mode[0], by_mode[1], by_mode[2], by_mode[3], declined, quick, mism, oracle_dbad);
  return (mism || oracle_dbad) ? 1 : 0;
}
