// Copyright (C) 2026 Sacrappy

/* The lifted 0x8025bcc0 and its callee 0x8025b910 as an oracle (tests/test_viewvolume_oracle.py copies their text into f_8025bcc0.h / f_8025b910.h in a
   temporary folder at run time: nothing of the game is kept in the repo). A guest window is mapped at the runtime's host base for the lifted code's
   memory accesses. The callee is the real lifted one, linked: the driver sets the record so that it answers at once (returns x0 + 12), which leaves the
   4x4 block under the driver's control. */
#include <math.h>
#include <immintrin.h>
#define A64_POLL(c) ((void)0)
#include "a64.h"
#include <stdio.h>
#include <windows.h>
volatile float hos_wide_ratio = 0.0f;
void f_8025b910(Ctx *__restrict A64_NOESC c);
#include "f_8025b910.h"
#include "f_8025bcc0.h"
void hos_fpcr_follow(void){}
/* the callee's virtual branches are never taken here (the driver makes it answer at once): no guest functions to look up */
A64Fn a64_lookup(uint64_t addr){ (void)addr; return 0; }
void a64_icall_site(Ctx *A64_NOESC c, uint64_t target, uint64_t *site){ (void)c; (void)target; (void)site; abort(); }
uint8_t *oracle_mem(void){ return A64_PTR(0); }
int oracle_init(void){
  void *m = VirtualAlloc((void*)(A64_HOST_BASE + 0x10000), 0x100000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  void *t = VirtualAlloc((void*)(A64_HOST_BASE + 0x83e61000ULL), 0x1000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  void *u = VirtualAlloc((void*)(A64_HOST_BASE + 0x84ca5000ULL), 0x2000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  return m && t && u;
}
int oracle_dbad; /* calls after which v8..v15 were not "low half kept, upper half zero" (the epilogue's ldp d) */
uint64_t oracle_callee(uint64_t x0, int fz){
  Ctx c; memset(&c,0,sizeof c);
  c.x[31]=0x80000; c.x[0]=x0; c.fpcr = fz ? (1ull<<24) : 0;
  f_8025b910(&c);
  return c.x[0];
}
uint64_t oracle_run(uint64_t x0, uint64_t x1, int fz){
  Ctx c; memset(&c,0,sizeof c);
  c.x[31]=0x80000; c.x[0]=x0; c.x[1]=x1;
  c.fpcr = fz ? (1ull<<24) : 0;
  uint8_t keep[8][16];
  for(int r=8;r<16;r++){ for(int k=0;k<16;k++) c.vreg[r][k] = (uint8_t)(0x11*r + k + 1); memcpy(keep[r-8], c.vreg[r], 16); }
  const unsigned csr = _mm_getcsr();
  if(fz) _mm_setcsr(csr | 0x8040u); /* FTZ | DAZ: the lift's native FP path follows FPCR.FZ */
  f_8025bcc0(&c);
  _mm_setcsr(csr);
  for(int r=8;r<16;r++){ static const uint8_t z[8]={0}; if(memcmp(c.vreg[r], keep[r-8], 8) || memcmp((uint8_t*)c.vreg[r]+8, z, 8)) oracle_dbad++; }
  return c.x[0];
}
