// Copyright (C) 2026 Sacrappy

/* The lifted 0x80833760 as an oracle (tests/test_state_oracle.py copies its text into f_80833760.h in a temporary folder at run time: nothing of the
   game is kept in the repo). A guest window and the page holding the generator cell are mapped at the runtime's host base. The function's three callees are
   stubs that jump straight out of the call (longjmp): the driver then knows the guest took a path with a translated callee and checks that the native declined. */
#include <math.h>
#include <setjmp.h>
#include <immintrin.h>
#define A64_POLL(c) ((void)0)
#include "a64.h"
#include <stdio.h>
#include <windows.h>
static jmp_buf oracle_jb;
#define STUB(n) void f_##n(Ctx *__restrict A64_NOESC c); void f_##n(Ctx *__restrict A64_NOESC c){ (void)c; longjmp(oracle_jb, 1); }
void f_80210510(Ctx *__restrict A64_NOESC c);
void f_80834500(Ctx *__restrict A64_NOESC c);
void f_8020f260(Ctx *__restrict A64_NOESC c);
#include "f_80833760.h"
STUB(80210510) STUB(80834500) STUB(8020f260)
void hos_fpcr_follow(void){}
A64Fn a64_lookup(uint64_t addr){ (void)addr; return 0; }
void a64_icall_site(Ctx *A64_NOESC c, uint64_t target, uint64_t *site){ (void)c; (void)target; (void)site; abort(); }
uint8_t *oracle_mem(void){ return A64_PTR(0); }
static volatile int oracle_active;
static LONG CALLBACK oracle_veh(PEXCEPTION_POINTERS e){
  if(oracle_active && e->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION){ oracle_active = 0; longjmp(oracle_jb, 2); }
  return EXCEPTION_CONTINUE_SEARCH;
}
int oracle_init(void){
  AddVectoredExceptionHandler(1, oracle_veh);
  void *m = VirtualAlloc((void*)(A64_HOST_BASE + 0x10000), 0x100000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  void *a = VirtualAlloc((void*)(A64_HOST_BASE + 0x84c90000ULL), 0x10000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);   /* 0x84c9df08 */
  /* the first 64 KB are mapped too (zero): a path with a callee reads fields of records that scenes do not build, and must reach its stub rather than fault */
  void *z = VirtualAlloc((void*)(A64_HOST_BASE + 0), 0x10000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  return m && a && z;
}
int oracle_dbad;
uint64_t oracle_x0, oracle_fpsr;
/* 0: ran to its return; 1: reached a callee; 2: faulted (a path with a callee reading fields the scene does not build) */
int oracle_run(uint64_t x0, uint32_t w1, uint32_t w2, uint32_t w3, uint32_t w4, int fz){
  Ctx c; memset(&c,0,sizeof c);
  c.x[31]=0x108000; c.x[0]=x0; c.x[1]=w1; c.x[2]=w2; c.x[3]=w3; c.x[4]=w4;
  c.fpcr = fz ? (1ull<<24) : 0;
  for(int r=8;r<16;r++) for(int k=0;k<16;k++) c.vreg[r][k] = (uint8_t)(0x11*r + k + 1);
  uint8_t keep[8][16]; for(int r=8;r<16;r++) memcpy(keep[r-8], c.vreg[r], 16);
  for(int r=19;r<31;r++) c.x[r] = 0x1111000000ULL * r + 7;
  uint64_t xs[31]; memcpy(xs, c.x, sizeof xs);
  const unsigned csr = _mm_getcsr();
  if(fz) _mm_setcsr(csr | 0x8040u);
  int hit = setjmp(oracle_jb);
  if(!hit){ oracle_active = 1; f_80833760(&c); }
  oracle_active = 0;
  _mm_setcsr(csr);
  if(hit) return hit;
  for(int r=8;r<16;r++) if(memcmp(c.vreg[r], keep[r-8], 16)) { printf("bad v%d\n", r); oracle_dbad++; }
  for(int r=19;r<31;r++) if(c.x[r] != xs[r]) { printf("bad x%d\n", r); oracle_dbad++; }
  if(c.x[31] != 0x108000) oracle_dbad++;
  oracle_x0 = c.x[0]; oracle_fpsr = c.fpsr;
  return 0;
}
