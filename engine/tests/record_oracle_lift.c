// Copyright (C) 2026 Sacrappy

/* The lifted 0x80210ae0 as an oracle (tests/test_record_oracle.py copies its text into f_80210ae0.h in a temporary folder at run time: nothing of the
   game is kept in the repo). A guest window is mapped at the runtime's host base. The function's callees (ten direct, two indirect) are
   stubs that jump straight out of the call (longjmp): the driver then knows the guest took a path with a translated callee and checks that the native declined. */
#include <math.h>
#include <setjmp.h>
#include <immintrin.h>
static jmp_buf oracle_jb;
static volatile long oracle_polls;
/* a guest that loops on the garbage a scene builds (an aliased record read as a list) is cut off: the driver treats it like a callee (the native must decline) */
#define A64_POLL(c) do { if (++oracle_polls > 200000) longjmp(oracle_jb, 3); } while (0)
#include "a64.h"
#include <stdio.h>
#include <windows.h>
#define STUB(n) void f_##n(Ctx *__restrict A64_NOESC c); void f_##n(Ctx *__restrict A64_NOESC c){ (void)c; longjmp(oracle_jb, 1); }
void f_80200210(Ctx *__restrict A64_NOESC c);
void f_80200f10(Ctx *__restrict A64_NOESC c);
void f_80204ee0(Ctx *__restrict A64_NOESC c);
void f_80211c00(Ctx *__restrict A64_NOESC c);
void f_802158b0(Ctx *__restrict A64_NOESC c);
void f_80215990(Ctx *__restrict A64_NOESC c);
void f_802175d0(Ctx *__restrict A64_NOESC c);
void f_80382ce0(Ctx *__restrict A64_NOESC c);
void f_80a41550(Ctx *__restrict A64_NOESC c);
void f_80b51ed0(Ctx *__restrict A64_NOESC c);
#include "f_80210ae0.h"
STUB(80200210) STUB(80200f10) STUB(80204ee0) STUB(80211c00) STUB(802158b0) STUB(80215990) STUB(802175d0) STUB(80382ce0) STUB(80a41550) STUB(80b51ed0)
void hos_fpcr_follow(void){}
A64Fn a64_lookup(uint64_t addr){ (void)addr; return 0; }
void a64_icall_site(Ctx *A64_NOESC c, uint64_t target, uint64_t *site){ (void)c; (void)target; (void)site; longjmp(oracle_jb, 1); }
uint8_t *oracle_mem(void){ return A64_PTR(0); }
static volatile int oracle_active;
static LONG CALLBACK oracle_veh(PEXCEPTION_POINTERS e){
  if(oracle_active && e->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION){ oracle_active = 0; longjmp(oracle_jb, 2); }
  return EXCEPTION_CONTINUE_SEARCH;
}
int oracle_init(void){
  AddVectoredExceptionHandler(1, oracle_veh);
  void *m = VirtualAlloc((void*)(A64_HOST_BASE + 0x10000), 0x100000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  /* the first 64 KB are mapped too (zero): a path with a callee reads fields of records that scenes do not build, and must reach its stub rather than fault */
  void *z = VirtualAlloc((void*)(A64_HOST_BASE + 0), 0x10000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  return m && z;
}
int oracle_dbad, oracle_v8_low_ok, oracle_v8_upper_zero, oracle_v8_upper_same;
uint64_t oracle_x0, oracle_fpsr;
/* 0: ran to its return; 1: reached a callee; 3: looped; 2: faulted (a path with a callee reading fields the scene does not build) */
int oracle_run(uint64_t x0, uint64_t x1, uint64_t x2, int fz, int unused){
  Ctx c; memset(&c,0,sizeof c);
  c.x[31]=0x108000; c.x[0]=x0; c.x[1]=x1; c.x[2]=x2;
  c.fpcr = fz ? (1ull<<24) : 0;
  for(int r=8;r<16;r++) for(int k=0;k<16;k++) c.vreg[r][k] = (uint8_t)(0x11*r + k + 1);
  uint8_t keep[8][16]; for(int r=8;r<16;r++) memcpy(keep[r-8], c.vreg[r], 16);
  for(int r=19;r<31;r++) c.x[r] = 0x1111000000ULL * r + 7;
  uint64_t xs[31]; memcpy(xs, c.x, sizeof xs);
  const unsigned csr = _mm_getcsr();
  if(fz) _mm_setcsr(csr | 0x8040u);
  oracle_polls = 0;
  int hit = setjmp(oracle_jb);
  if(!hit){ oracle_active = 1; f_80210ae0(&c); }
  oracle_active = 0;
  _mm_setcsr(csr);
  if(hit) return hit;
  { static const uint8_t z[8]={0};   /* d8 is saved and reloaded (upper half zero) except on the early return at the entry, which leaves it alone: the driver says which it expects */
    oracle_v8_low_ok = !memcmp(c.vreg[8], keep[0], 8); oracle_v8_upper_zero = !memcmp((uint8_t*)c.vreg[8]+8, z, 8); oracle_v8_upper_same = !memcmp((uint8_t*)c.vreg[8]+8, keep[0]+8, 8); }
  for(int r=9;r<16;r++) if(memcmp(c.vreg[r], keep[r-8], 16)) { printf("bad v%d\n", r); oracle_dbad++; }
  for(int r=19;r<31;r++) if(c.x[r] != xs[r]) { printf("bad x%d\n", r); oracle_dbad++; }
  if(c.x[31] != 0x108000) oracle_dbad++;
  oracle_x0 = c.x[0]; oracle_fpsr = c.fpsr;
  return 0;
}
