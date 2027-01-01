// Copyright (C) 2026 Sacrappy

// Driver of tests/test_planeset_oracle.py: random inputs through hl/math/PlaneSet.h and through the REAL lifted 0x80731c40 (tests/planeset_oracle_lift.c),
// the list bytes compared. Prints the counts; exit 1 on any mismatch.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <random>
#include "hl/math/PlaneSet.h"
extern "C" { uint8_t *oracle_mem(void); int oracle_init(void); void oracle_run(uint64_t,uint64_t,uint64_t,uint64_t,uint32_t,float,float,int); extern int oracle_dbad; }
using namespace hl::math;
static const int faces_cube[6][4] = {{0,1,5,4},{3,2,6,7},{0,3,7,4},{1,2,6,5},{0,1,2,3},{4,5,6,7}};
int main(int argc,char**argv){
  int N = argc>1? atoi(argv[1]) : 20000;
  const int fzmode = argc>3? atoi(argv[3]) : 0;
  if(!oracle_init()){ puts("init failed"); return 2; }
  uint8_t* mem = oracle_mem();
  std::mt19937_64 rng(argc>2? atoll(argv[2]) : 1);
  auto U=[&](float a,float b){ return a + (b-a)*(float)((rng()>>40)/16777216.0); };
  const float picks[] = {0,1,-1,0.5f,-0.5f,2,-2,0.25f};
  long total_ans=0, chg=0, lane_only=0, answered=0, declined=0, mism=0, withref=0, edges=0, fullcnt=0, totalpath=0;
  for(int it=0; it<N; it++){
    PlaneSetIn in{}; 
    const bool structured = rng()%3==0;
    for(int i=0;i<16;i++) in.m4[i] = structured ? picks[rng()%8] : U(-2,2);
    for(int i=0;i<12;i++) in.m3[i] = structured ? picks[rng()%8] : U(-2,2);
    if(!structured){ for(int i=0;i<4;i++) in.m4[i*5] += (rng()&1)?2.0f:-2.0f; for(int i=0;i<3;i++) in.m3[i*5] += (rng()&1)?2.0f:-2.0f; }
    in.z_a = U(-1,1); in.z_b = U(-1,1);
    in.has_ref = rng()%2; in.edges = in.has_ref && (rng()%2);
    for(int i=0;i<3;i++) in.ref[i] = structured? picks[rng()%8] : U(-1,1);
    for(int f=0;f<6;f++) for(int k=0;k<4;k++) in.face[f*4+k] = (rng()%16==0)? (int)(rng()%8) : faces_cube[f][k];
    in.fz = fzmode != 0;
    // guest memory
    memset(mem+0x20000, 0, 0x1000);
    uint32_t cnt = rng()%4==0 ? (uint32_t)(rng()%25) : (uint32_t)(rng()%4);
    memcpy(mem+0x20490,&cnt,4);
    float ents[24][4]; for(int e=0;e<24;e++) for(int k=0;k<4;k++) ents[e][k] = U(-1,1);
    // some existing entries are unit vectors, some repeat a likely face normal direction (from a first oracle run)
    for(int e=0;e<24;e++){ float n=ents[e][0]*ents[e][0]+ents[e][1]*ents[e][1]+ents[e][2]*ents[e][2]; n=sqrtf(n); if(n>0) for(int k=0;k<3;k++) ents[e][k]/=n; }
    memcpy(mem+0x20494, ents, sizeof ents);
    memcpy(mem+0x40000, in.m4, 64); memcpy(mem+0x30000, in.m3, 48); memcpy(mem+0x38000, in.ref, 12);
    memcpy(mem+0x83f498ac, in.face, 96);
    // a second pass: seed the list from a first oracle run so that directions repeat (merge path)
    if(rng()%2){
      oracle_run(0x20000,0x30000,0x40000, in.has_ref?0x38000:0, in.edges?1:0, in.z_b, in.z_a, fzmode);
      uint32_t c2; memcpy(&c2, mem+0x20490,4);
      if(c2>24) { c2 = 24; memcpy(mem+0x20490,&c2,4);} 
      // jitter nothing; keep it as the existing list but force a smaller count to re-add
      uint32_t c3 = c2 > 1 ? (uint32_t)(rng()% c2 + 1) : c2; memcpy(mem+0x20490,&c3,4);
    }
    PlaneList list{}; memcpy(&list.count, mem+0x20490, 4); memcpy(list.e, mem+0x20494, 24*16);
    if((int32_t)list.count < 0 || list.count > 0x18) continue;
    uint8_t before[0x20490+0x1000-0x20490+0x200]; (void)before;
    PlaneList orig = list;
    // careful: the oracle takes args s0,s1; native: s0 = z_b?, s1 = z_a (corners 0,1,4,5 take s1)
    bool used_total=false; int r = plane_set(in, list, &used_total);
    // oracle
    uint8_t snap[0x500]; memcpy(snap, mem+0x20490, 0x500);
    oracle_run(0x20000,0x30000,0x40000, in.has_ref?0x38000:0, in.edges?1:0, in.z_b, in.z_a, fzmode);
    if(r!=1){ declined++; continue; }
    answered++; if(used_total) total_ans++; if(in.has_ref) withref++; if(in.edges) edges++; if(orig.count>=0x16) fullcnt++;
    { uint32_t c0,c1; memcpy(&c0,snap,4); memcpy(&c1,mem+0x20490,4); if(c1!=c0) chg++; else if(memcmp(snap,mem+0x20490,0x500)) lane_only++; }
    // native image
    uint8_t img[0x500]; memcpy(img, snap, 0x500);
    if(list.count_dirty) memcpy(img, &list.count, 4);
    for(int e=0;e<24;e++){ if(list.dirty[e]&1) memcpy(img+4+e*16, list.e[e], 16); else if(list.dirty[e]&2) memcpy(img+4+e*16+12, &list.e[e][3], 4); }
    if(memcmp(img, mem+0x20490, 4+24*16)){
      mism++;
      if(mism<4){ printf("MISMATCH it %d has_ref %d edges %d cnt %u structured %d\n", it, in.has_ref, in.edges, orig.count, structured);
        for(int b=0;b<4+24*16;b+=4) if(memcmp(img+b, mem+0x20490+b,4)) { float a,c; memcpy(&a,img+b,4); memcpy(&c,mem+0x20490+b,4); printf("  off %d native %g(%08x) oracle %g(%08x)\n", b, a, *(uint32_t*)(img+b), c, *(uint32_t*)(mem+0x20490+b)); } }
    }
  }
  printf("count changed in %ld runs, only entries changed in %ld\n", chg, lane_only); printf("planeset oracle (fz %d): %d runs, answered %ld (by the total policy %ld) declined %ld mismatches %ld, v8-v15 bad %d (with ref %ld, edges %ld, near-full lists %ld)\n", fzmode, N, answered, total_ans, declined, mism, oracle_dbad, withref, edges, fullcnt);
  return (mism||oracle_dbad)?1:0;
}
