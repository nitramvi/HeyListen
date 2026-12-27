// Copyright (C) 2026 Sacrappy

// Driver of tests/test_state_oracle.py: random scenes through hl/app/ObjStateStep.h and through the REAL lifted 0x80833760 (tests/state_oracle_lift.c).
// Everything the guest could have written (the whole window but its stack frame) is compared byte for byte after applying the native's stores; x0 and the
// callee-saved registers too. A scene where the guest reaches a callee must be declined by the native (CALL); a scene the guest answers must not be.
// A quarter of the scenes alias records onto the object (the kernel's overlay has to reproduce the guest's read-after-write). Exit 1 on any mismatch.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <random>
#include <vector>
#include "hl/app/ObjStateStep.h"
extern "C" { uint8_t *oracle_mem(void); int oracle_init(void); int oracle_run(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, int); extern int oracle_dbad; extern uint64_t oracle_x0, oracle_fpsr; }
using namespace hl::app;
static uint8_t* g_mem;
static const uint64_t RNG_CELL = 0x84c9df08ULL;
static bool in_win(uint64_t a, uint64_t n) { return a >= 0x10000 && a + n <= 0x110000 && a + n >= a; }
static int host_read(void*, uint64_t a, void* p, uint64_t n) {
  const bool pg = a >= (RNG_CELL & ~0xfffULL) && a + n <= (RNG_CELL & ~0xfffULL) + 0x1000;
  if (!in_win(a, n) && !pg) return 0;
  std::memcpy(p, g_mem + a, n);
  return 1;
}
static const uint64_t OBJ = 0x20000, OWNER = 0x21000, CTL = 0x2a000, REC = 0x23000, PP = 0x24000, WW = 0x25000, CH0 = 0x26000, AA = 0x27000, GG = 0x27100, LNK = 0x28000;
static OsOut g_out;
int main(int argc, char** argv) {
  const int N = argc > 1 ? atoi(argv[1]) : 20000;
  const int fzmode = argc > 3 ? atoi(argv[3]) : 0;
  if (!oracle_init()) { puts("init failed"); return 2; }
  g_mem = oracle_mem();
  std::mt19937_64 rng(argc > 2 ? atoll(argv[2]) : 1);
  auto put = [&](uint64_t a, const void* p, size_t n) { std::memcpy(g_mem + a, p, n); };
  auto put32 = [&](uint64_t a, uint32_t v) { put(a, &v, 4); };
  auto put64 = [&](uint64_t a, uint64_t v) { put(a, &v, 8); };
  auto put8 = [&](uint64_t a, uint8_t v) { g_mem[a] = v; };
  auto word = [&]() -> uint32_t {
    switch (rng() % 8) { case 0: case 1: return 0; case 2: return 1; case 3: return 2; case 4: return 3; case 5: return 0xffffffffu; case 6: return (uint32_t)(rng() % 256); default: return (uint32_t)rng(); }
  };
  long faulted = 0, answered = 0, called = 0, declined = 0, unexpected = 0, mism = 0, skipped_read = 0, bystage[3] = {0, 0, 0}, x0set = 0, aliased = 0, runs_total = 0, with_walk2 = 0;
  std::vector<uint8_t> snap(0x100000), after(0x100000), img(0x100000);
  for (int it = 0; it < N; it++) {
    std::memset(g_mem + 0x10000, 0, 0x100000);
    std::memset(g_mem + (RNG_CELL & ~0xfffULL), 0, 0x1000);
    uint64_t owner = OWNER, ctl = CTL, rec = REC, p = PP, ww = WW, gg = GG, c0 = CH0;
    const int alias = (rng() % 4 == 0) ? (int)(1 + rng() % 10) : 0;
    if (alias == 1) owner = OBJ + 0x100;
    if (alias == 2) ctl = OBJ + 0x200;
    if (alias == 3) rec = OBJ + 0x80;
    if (alias == 4) gg = OBJ + 0x1f0;
    if (alias == 5) p = OBJ + 0x300;
    if (alias == 6) c0 = OBJ + 0x2a0;
    if (alias == 7) ww = OBJ + 0x1c0;
    if (alias == 8) ctl = OBJ + 0x88;   // the control byte is the word the cell is filled from
    if (alias == 9 || alias == 10) p = 0x24100;   // bit 8 set, bit 9 clear: a child's reset of its word at +0xa0 (= the object's frame pointer) moves it to 0x24000
    // the object: random words, then the pointer fields it must hold
    for (uint64_t o = 0; o < 0x400; o += 4) put32(OBJ + o, word());
    const bool have_owner = rng() % 3 == 0, have_ctl = rng() % 2 == 0 || alias == 8, have_rec = rng() % 2 == 0;
    put32(OWNER + 0x2c, (uint32_t)(int32_t)((int)(rng() % 11) - 5));
    if (alias == 1) put32(owner + 0x2c, (uint32_t)(int32_t)((int)(rng() % 11) - 5));
    put8(ctl + 0x48, (uint8_t)(rng() % 4));
    for (uint64_t o = 0x24; o < 0x24 + 0x20 * 2; o += 4) put32(ctl + o, word());
    for (uint64_t o = 0x30; o < 0xb8; o += 4) put32(rec + o, word() | 1);
    // children and the frame record
    uint64_t chp[4] = {c0, CH0 + 0x400, CH0 + 0x800, CH0 + 0xc00};
    if (alias == 9) chp[0] = OBJ - 0x58;
    if (alias == 10) chp[2] = OBJ - 0x58;
    for (int k = 0; k < 4; k++) {
      put32(chp[k] + 0xa0, (rng() % 3 == 0) ? (0x200u | (uint32_t)rng()) : ((uint32_t)rng() & ~0x200u));
      put32(chp[k] + 0xbc, word());
    }
    const bool skipall = rng() % 2 == 0;
    static const int8_t sels[] = {-1, 0, 1, 2, 3, 4, 5, 127, -128, 0, 1, 2};
    for (int copy = 0; copy < ((alias == 9 || alias == 10) ? 2 : 1); copy++) {   // (the aliasing scenes also build the record the moved pointer lands on)
      const uint64_t pa = copy == 0 ? p : (p & ~0x300ULL);
      for (int k = 0; k < 4; k++) put64(pa + 0x28 + 8 * k, (rng() % 2) ? chp[k] : 0);
      for (int k = 0; k < 4; k++) put64(pa + 8 + 8 * k, (rng() % (skipall ? 4 : 12) == 0) ? LNK : 0);
      put8(pa + 0x95, (uint8_t)sels[rng() % 12]);
      put32(pa + 0xb8, word());
    }
    if (alias == 9) put64(p + 0x28, chp[0]);
    if (alias == 10) put64(p + 0x38, chp[2]);
    put32(ww + 0x12c, word());
    put64(AA, gg); put64(RNG_CELL, AA);
    for (int k = 0; k < 4; k++) put32(gg + 4 * k, (uint32_t)rng());
    // the object's pointer fields
    put64(OBJ + 0xa8, have_owner ? owner : 0); put64(OBJ + 0x40, have_ctl ? ctl : 0); put64(OBJ + 0x58, have_rec ? rec : 0);
    put64(OBJ + 0x48, p); put64(OBJ + 0x20, LNK); put64(OBJ + 0x88, ww);
    put32(OBJ + 0xf4, (uint32_t)(int32_t)((int)(rng() % 9) - 3)); put32(OBJ + 0xf8, (uint32_t)(rng() % 5));
    if (rng() % 3) put32(OBJ + 0xf4, (uint32_t)(rng() % 4));
    put8(OBJ + 0xc9, (rng() % 2) ? 0x80 | (uint8_t)rng() : (uint8_t)(rng() & 0x7f));
    put8(OBJ + 0xb8, (uint8_t)(rng() % 6));
    for (uint64_t o = 0x1a8; o < 0x1f8; o += 4) put32(OBJ + o, (uint32_t)(int32_t)((int)(rng() % 11) - 5));
    if (rng() % 4 == 0) { int32_t st; std::memcpy(&st, g_mem + OBJ + 0xf4, 4); std::memcpy(g_mem + owner + 0x2c, g_mem + OBJ + (int64_t)st * 16 + 0x1a8, 4); }   // a tie: the owner's value equals the table's
    uint32_t f = (rng() % 2) ? (0x0fu | ((uint32_t)rng() & 0xf0u)) : (uint32_t)(rng() & 0xffu);
    f |= ((uint32_t)rng() & 0xff) << 8;
    if (alias == 9) f &= ~1u;
    if (alias == 10) f &= ~4u;
    const uint32_t w2 = (uint32_t)rng(), w3 = (uint32_t)rng();
    uint32_t w4 = (uint32_t)(rng() % 6);
    { const unsigned r = (unsigned)(rng() % 6); if (r < 2) w4 = g_mem[OBJ + 0xb8]; else if (r == 2) w4 = (uint32_t)(-(int)(1 + rng() % 5)); }
    OsArgs va{OBJ, f, w2, w3, w4, 0x108000};
    // the native first: a scene it cannot read (a pointer the random words made) would take the guest's pages away
    const int rc = obj_state_step({host_read, nullptr}, va, g_out);
    if (rc == OS_READ || rc == OS_OVERLAP) { skipped_read++; if (!alias && rc == OS_OVERLAP) { mism++; printf("frame overlap in a plain scene (it %d)\n", it); } continue; }
    bool outside = false;
    if (rc == OS_ANSWERED) for (uint32_t k = 0; k < g_out.nruns; k++) if (!in_win(g_out.runs[k].addr, g_out.runs[k].len)) outside = true;
    if (outside) { skipped_read++; continue; }
    std::memcpy(snap.data(), g_mem + 0x10000, snap.size());
    const int hit = oracle_run(OBJ, f, w2, w3, w4, fzmode);
    std::memcpy(after.data(), g_mem + 0x10000, after.size());
    std::memcpy(g_mem + 0x10000, snap.data(), snap.size());
    if (alias) aliased++;
    if (hit) {
      called++;
      if (hit == 2) faulted++;
      if (rc != OS_CALL) { mism++; if (mism < 6) printf("the guest reaches a callee but the native says %d (it %d, alias %d)\n", rc, it, alias); }
      continue;
    }
    if (rc != OS_ANSWERED) {
      declined++;
      unexpected++;
      if (unexpected < 5) printf("unexpected decline %d (it %d, alias %d)\n", rc, it, alias);
      continue;
    }
    answered++;
    bystage[g_out.stage]++;
    if (g_out.set_x0) x0set++;
    if (g_out.stage == 2) with_walk2++;
    runs_total += g_out.nruns;
    std::memcpy(img.data(), snap.data(), img.size());
    for (uint32_t k = 0; k < g_out.nruns; k++) std::memcpy(img.data() + (g_out.runs[k].addr - 0x10000), g_out.runs[k].bytes, g_out.runs[k].len);
    // the guest's frame (0x107f00 .. 0x108000) is not compared
    std::memcpy(img.data() + (0x108000 - 0x100 - 0x10000), after.data() + (0x108000 - 0x100 - 0x10000), 0x100);
    bool bad = false;
    if (std::memcmp(img.data(), after.data(), img.size())) bad = true;
    const uint64_t wantx0 = g_out.set_x0 ? g_out.x0val : OBJ;
    if (oracle_x0 != wantx0) bad = true;
    if (oracle_fpsr != 0) bad = true;
    if (bad) {
      mism++;
      if (mism < 6) {
        printf("MISMATCH it %d alias %d stage %d runs %u x0 %llx/%llx fpsr %llx f %02x w2 %x w3 %x w4 %x\n", it, alias, g_out.stage, g_out.nruns, (unsigned long long)oracle_x0, (unsigned long long)wantx0, (unsigned long long)oracle_fpsr, f & 0xff, w2, w3, w4);
        int shown = 0;
        for (size_t o = 0; o < img.size() && shown < 12; o += 1) if (img[o] != after[o]) { printf("  +%05zx native %02x oracle %02x\n", o + 0x10000, img[o], after[o]); shown++; }
      }
    }
  }
  if (unexpected) mism += 0;   // already counted below
  mism += unexpected;
  printf("state oracle (fz %d): %d runs, answered %ld (stage 0/1/2: %ld/%ld/%ld; x0 set %ld; %ld runs of bytes stored), guest reached a callee %ld (%ld by faulting on a field the scene does not build; all declined), declined without reason %ld, skipped (unreadable) %ld, aliased scenes run %ld, mismatches %ld, bad regs %d\n",
         fzmode, N, answered, bystage[0], bystage[1], bystage[2], x0set, runs_total, called, faulted, declined, skipped_read, aliased, mism, oracle_dbad);
  (void)with_walk2;
  return (mism || oracle_dbad) ? 1 : 0;
}
