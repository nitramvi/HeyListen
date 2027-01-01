// Copyright (C) 2026 Sacrappy

/* The lifted 0x835c1d10 as an oracle (tests/test_mask_oracle.py copies its text into f_835c1d10.h in a temporary folder at run time: nothing of the game is
   kept in the repo). A guest window is mapped at the runtime's host base. The two translated fillers the occlusion modes 1 and 2 call (0x834bc250,
   0x834bc460) are stubs that only say they were reached: a native answer must never come with one of them reached. */
#include <math.h>
#include <immintrin.h>
#define A64_POLL(c) ((void)0)
#include "a64.h"
#include <stdio.h>
#include <windows.h>
int oracle_callee_hit;
void f_834bc250(Ctx *__restrict A64_NOESC c);
void f_834bc460(Ctx *__restrict A64_NOESC c);
#include "f_835c1d10.h"
void f_834bc250(Ctx *__restrict A64_NOESC c){ (void)c; oracle_callee_hit |= 1; }
void f_834bc460(Ctx *__restrict A64_NOESC c){ (void)c; oracle_callee_hit |= 2; }
void hos_fpcr_follow(void){}
A64Fn a64_lookup(uint64_t addr){ (void)addr; return 0; }
void a64_icall_site(Ctx *A64_NOESC c, uint64_t target, uint64_t *site){ (void)c; (void)target; (void)site; abort(); }
uint8_t *oracle_mem(void){ return A64_PTR(0); }
int oracle_init(void){
  void *m = VirtualAlloc((void*)(A64_HOST_BASE + 0x10000), 0x100000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  return m != 0;
}
int oracle_dbad;
void oracle_run(uint64_t x0, uint64_t x1, uint32_t w2, float s0, int fz){
  Ctx c; memset(&c,0,sizeof c);
  c.x[31]=0x108000;   /* the stack: above the grid (0x60000..0xdffff) */ c.x[0]=x0; c.x[1]=x1; c.x[2]=w2;
  c.fpcr = fz ? (1ull<<24) : 0;
  memcpy(c.vreg[0], &s0, 4);
  uint8_t keep[16]; for(int k=0;k<16;k++) c.vreg[8][k] = (uint8_t)(0x91 + k); memcpy(keep, c.vreg[8], 16);
  const unsigned csr = _mm_getcsr();
  if(fz) _mm_setcsr(csr | 0x8040u);
  f_835c1d10(&c);
  _mm_setcsr(csr);
  { static const uint8_t z[8]={0}; if(memcmp(c.vreg[8], keep, 8) || memcmp((uint8_t*)c.vreg[8]+8, z, 8)) oracle_dbad++; }
}
