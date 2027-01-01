// Copyright (C) 2026 Sacrappy

/* The lifted 0x80733be0 as an oracle (tests/test_fit_oracle.py copies its text into f_80733be0.h in a temporary folder at run time: nothing of the
   game is kept in the repo). A guest window and the three pages of globals the function reads are mapped at the runtime's host base. The function's
   callees (all on the mode-0 path or the other, never-taken ones) are stubs that only say they were reached: the driver never runs the oracle on a scene
   whose mode word is 0, so a stub being reached is a failure. */
#include <math.h>
#include <immintrin.h>
#define A64_POLL(c) ((void)0)
#include "a64.h"
#include <stdio.h>
#include <windows.h>
int oracle_callee_hit;
#define STUB(n) void f_##n(Ctx *__restrict A64_NOESC c); void f_##n(Ctx *__restrict A64_NOESC c){ (void)c; oracle_callee_hit |= 1; }
void f_8025b910(Ctx *__restrict A64_NOESC c);
void f_802a5b60(Ctx *__restrict A64_NOESC c);
void f_807339c0(Ctx *__restrict A64_NOESC c);
void f_80734f60(Ctx *__restrict A64_NOESC c);
void f_807350e0(Ctx *__restrict A64_NOESC c);
void f_8572f020(Ctx *__restrict A64_NOESC c);
void f_8572f300(Ctx *__restrict A64_NOESC c);
void f_85754d70(Ctx *__restrict A64_NOESC c);
#include "f_80733be0.h"
STUB(8025b910) STUB(802a5b60) STUB(807339c0) STUB(80734f60) STUB(807350e0) STUB(8572f020) STUB(8572f300) STUB(85754d70)
void hos_fpcr_follow(void){}
A64Fn a64_lookup(uint64_t addr){ (void)addr; return 0; }
void a64_icall_site(Ctx *A64_NOESC c, uint64_t target, uint64_t *site){ (void)c; (void)target; (void)site; abort(); }
uint8_t *oracle_mem(void){ return A64_PTR(0); }
int oracle_init(void){
  void *m = VirtualAlloc((void*)(A64_HOST_BASE + 0x10000), 0x100000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  /* one 64 KB granule holds the two global pages (0x84ca2000 and 0x84ca5000..0x84ca6fff) */
  void *a = VirtualAlloc((void*)(A64_HOST_BASE + 0x84ca0000ULL), 0x10000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  void *b = a;
  void *k = VirtualAlloc((void*)(A64_HOST_BASE + 0x83e40000ULL), 0x1000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  return m && a && b && k;
}
int oracle_dbad;
uint64_t oracle_run(uint64_t x0, uint64_t x1, uint32_t w2, uint64_t x3, int fz){
  Ctx c; memset(&c,0,sizeof c);
  c.x[31]=0x108000; c.x[0]=x0; c.x[1]=x1; c.x[2]=w2; c.x[3]=x3;
  c.fpcr = fz ? (1ull<<24) : 0;
  uint8_t keep[16]; for(int k=0;k<16;k++) c.vreg[8][k] = (uint8_t)(0x91 + k); memcpy(keep, c.vreg[8], 16);
  uint8_t keep9[8][16];
  for(int r=8;r<16;r++){ for(int k=0;k<16;k++) c.vreg[r][k] = (uint8_t)(0x11*r + k + 1); memcpy(keep9[r-8], c.vreg[r], 16); }
  for(int r=19;r<31;r++) c.x[r] = 0x1111000000ULL * r + 7;
  uint64_t xs[31]; memcpy(xs, c.x, sizeof xs);
  const unsigned csr = _mm_getcsr();
  if(fz) _mm_setcsr(csr | 0x8040u);
  f_80733be0(&c);
  _mm_setcsr(csr);
  for(int r=8;r<16;r++){ static const uint8_t z[8]={0}; if(memcmp(c.vreg[r], keep9[r-8], 8) || memcmp((uint8_t*)c.vreg[r]+8, z, 8)) oracle_dbad++; }
  for(int r=19;r<31;r++) if(c.x[r] != xs[r]) oracle_dbad++;
  if(c.x[31] != 0x108000) oracle_dbad++;
  if(c.x[0] != x0) oracle_dbad++;
  (void)keep;
  return c.x[0];
}
