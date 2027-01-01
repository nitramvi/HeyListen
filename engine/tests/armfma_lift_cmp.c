// Copyright (C) 2026 Sacrappy

/* Driver of tests/test_armfma_lift.py: hl/math/ArmFma.h against the lift runtime's own exact FMADD (recomp_fpe_fma32): value and FPSR flags (IXC apart), 4 million cases. */
#include <math.h>
#define A64_POLL(c) ((void)0)
#include "a64.h"
#include <stdio.h>
void hos_fpcr_follow(void){}
extern uint32_t arm_fmadd32_c(uint32_t a, uint32_t n, uint32_t m, int fz, int dn, uint32_t *flags);
static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void){ rs ^= rs<<13; rs ^= rs>>7; rs ^= rs<<17; return (uint32_t)(rs>>11); }
static uint32_t gen(void){
  uint32_t s = (rnd()&1)<<31, f = rnd()&0x7fffff;
  switch(rnd()%12){
   case 0: return s; case 1: return s|(1+rnd()%0x7fffff); case 2: return s|0x7f800000; case 3: return s|0x7fc00000|(rnd()&0x3fffff);
   case 4: return s|0x7f800000|(1+rnd()%0x3fffff); case 5: return s|((rnd()%40+1)<<23)|f; case 6: return s|((254-rnd()%30)<<23)|f;
   case 7: return s|((112+rnd()%30)<<23)|f; default: return s|((rnd()%254+1)<<23)|(f&0x7ff000);}
}
int main(void){
  long n=0, bad=0, badv=0, badf=0; long fz_bad=0;
  for(int fz=0; fz<2; fz++) for(int i=0;i<2000000;i++){
    uint32_t a=gen(), x=gen(), y=gen();
    Ctx c; memset(&c,0,sizeof c); c.fpcr = fz ? (1u<<24) : 0; c.fpsr=0;
    uint64_t r = recomp_fpe_fma32(&c, x, y, a);   // x*y + a
    uint32_t fl=0; uint32_t m = arm_fmadd32_c(a, x, y, fz, 0, &fl);
    n++;
    uint32_t cf = (uint32_t)c.fpsr & 0x9f;   // IOC DZC OFC UFC IXC IDC
    int vb = (uint32_t)r != m, fb = (cf & ~0x10u) != (fl & ~0x10u);
    if(vb||fb){ bad++; if(vb) badv++; if(fb) badf++; if(bad<12) printf("fz=%d a=%08x x=%08x y=%08x: lift %08x fl %02x | mine %08x fl %02x\n", fz,a,x,y,(uint32_t)r,cf,m,fl); }
  }
  printf("fma compare: %ld cases, %ld differ (value %ld, flags %ld)\n", n, bad, badv, badf);
  return bad?1:0; }
