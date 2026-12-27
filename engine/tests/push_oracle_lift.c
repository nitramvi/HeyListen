// Copyright (C) 2026 Sacrappy

/* The lifted 0x81b409e0 as an oracle (tests/test_push_oracle.py copies its text into f_81b409e0.h in a temporary folder at run time: nothing of the
   game is kept in the repo). A guest window, the thread record and the two pages of globals the function reads are mapped at the runtime's host base.
   Every callee (the profiler scope's) is a stub that only says it was reached: the driver never runs the oracle on a scene where the guest takes them. */
#include <math.h>
#include <immintrin.h>
#define A64_POLL(c) ((void)0)
#include "a64.h"
#include <stdio.h>
#include <windows.h>
int oracle_callee_hit;
#define STUB(n) void f_##n(Ctx *__restrict A64_NOESC c); void f_##n(Ctx *__restrict A64_NOESC c){ (void)c; oracle_callee_hit |= 1; }
void f_800430a0(Ctx *__restrict A64_NOESC c);
void f_800431c8(Ctx *__restrict A64_NOESC c);
void f_816e09e0(Ctx *__restrict A64_NOESC c);
void f_816e1700(Ctx *__restrict A64_NOESC c);
void f_816e23f0(Ctx *__restrict A64_NOESC c);
void f_816e2558(Ctx *__restrict A64_NOESC c);
void f_857ec268(Ctx *__restrict A64_NOESC c);
void f_857ec2f0(Ctx *__restrict A64_NOESC c);
#include "f_81b409e0.h"
STUB(800430a0) STUB(800431c8) STUB(816e09e0) STUB(816e1700) STUB(816e23f0) STUB(816e2558) STUB(857ec268) STUB(857ec2f0)
void hos_fpcr_follow(void){}
A64Fn a64_lookup(uint64_t addr){ (void)addr; return 0; }
void a64_icall_site(Ctx *A64_NOESC c, uint64_t target, uint64_t *site){ (void)c; (void)target; (void)site; abort(); }
uint8_t *oracle_mem(void){ return A64_PTR(0); }
int oracle_init(void){
  void *m = VirtualAlloc((void*)(A64_HOST_BASE + 0x10000), 0x100000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  void *a = VirtualAlloc((void*)(A64_HOST_BASE + 0x84ca0000ULL), 0x10000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);   /* 0x84ca4680 */
  void *b = VirtualAlloc((void*)(A64_HOST_BASE + 0x84cb0000ULL), 0x10000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);   /* 0x84cb83b0 */
  return m && a && b;
}
int oracle_dbad;
uint64_t oracle_x0, oracle_fpsr;
void oracle_run(uint64_t x0, uint64_t x1, uint64_t x2, uint64_t x3, uint64_t tpidr, uint32_t s0bits, int fz){
  Ctx c; memset(&c,0,sizeof c);
  c.x[31]=0x108000; c.x[0]=x0; c.x[1]=x1; c.x[2]=x2; c.x[3]=x3; c.tpidr_el0=tpidr;
  c.fpcr = fz ? (1ull<<24) : 0;
  memcpy(c.vreg[0], &s0bits, 4);
  uint8_t keep[8][16];
  for(int r=8;r<16;r++){ for(int k=0;k<16;k++) c.vreg[r][k] = (uint8_t)(0x11*r + k + 1); memcpy(keep[r-8], c.vreg[r], 16); }
  for(int r=19;r<31;r++) c.x[r] = 0x1111000000ULL * r + 7;
  uint64_t xs[31]; memcpy(xs, c.x, sizeof xs);
  const unsigned csr = _mm_getcsr();
  if(fz) _mm_setcsr(csr | 0x8040u);
  f_81b409e0(&c);
  _mm_setcsr(csr);
  { static const uint8_t z[8]={0};   /* d8 is saved and reloaded (upper half zero); v9..v15 are never touched */
    if(memcmp(c.vreg[8], keep[0], 8) || memcmp((uint8_t*)c.vreg[8]+8, z, 8)) { printf("bad v8\n"); oracle_dbad++; } }
  for(int r=9;r<16;r++) if(memcmp(c.vreg[r], keep[r-8], 16)) { printf("bad v%d\n", r); oracle_dbad++; }
  for(int r=19;r<31;r++) if(c.x[r] != xs[r]) { printf("bad x%d\n", r); oracle_dbad++; }
  if(c.x[31] != 0x108000) oracle_dbad++;
  oracle_x0 = c.x[0]; oracle_fpsr = c.fpsr;
}
