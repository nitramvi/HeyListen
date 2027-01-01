// Copyright (C) 2026 Sacrappy

/* The lifted 0x80731c40 as an oracle (tests/test_planeset_oracle.py copies its text into f_80731c40.h in a temporary folder at run time: nothing of the game is kept
   in the repo). A guest window is mapped at the runtime's host base for the lifted code's memory accesses. */
#include <math.h>
#include <immintrin.h>
#define A64_POLL(c) ((void)0)
#include "a64.h"
#include <stdio.h>
#include <windows.h>
#include "f_80731c40.h"
void hos_fpcr_follow(void){}
uint8_t *oracle_mem(void){ return A64_PTR(0); }
int oracle_init(void){
  void *m = VirtualAlloc((void*)(A64_HOST_BASE + 0x10000), 0x100000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  void *t = VirtualAlloc((void*)(A64_HOST_BASE + 0x83e60000ULL), 0x2000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  void *u = VirtualAlloc((void*)(A64_HOST_BASE + 0x83f49000ULL), 0x1000, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
  return m && t && u;
}
int oracle_dbad; /* calls after which v8..v15 were not "low half kept, upper half zero" (the epilogue's ldp d) */
void oracle_run(uint64_t x0, uint64_t x1, uint64_t x2, uint64_t x3, uint32_t w4, float s0, float s1, int fz){
  Ctx c; memset(&c,0,sizeof c);
  c.x[31]=0x80000; c.x[0]=x0; c.x[1]=x1; c.x[2]=x2; c.x[3]=x3; c.x[4]=w4;
  c.fpcr = fz ? (1ull<<24) : 0;
  memcpy(c.vreg[0], &s0, 4); memcpy(c.vreg[1], &s1, 4);
  uint8_t keep[8][16];
  for(int r=8;r<16;r++){ for(int k=0;k<16;k++) c.vreg[r][k] = (uint8_t)(0x11*r + k + 1); memcpy(keep[r-8], c.vreg[r], 16); }
  const unsigned csr = _mm_getcsr();
  if(fz) _mm_setcsr(csr | 0x8040u); /* FTZ | DAZ: the lift's native FP path follows FPCR.FZ */
  f_80731c40(&c);
  _mm_setcsr(csr);
  for(int r=8;r<16;r++){ static const uint8_t z[8]={0}; if(memcmp(c.vreg[r], keep[r-8], 8) || memcmp((uint8_t*)c.vreg[r]+8, z, 8)) oracle_dbad++; }
}
