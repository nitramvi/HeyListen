// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry points of the RESCUE10 kernels for the OS layer (engine/host/hl_b2ee.c).
   Result of hl_b2ee_push: 0 answered (out.nstores stores to make, flags to add, x0 to set), else a decline code (HL_B2EE_*). */
#ifndef HL_C_B2EE_H
#define HL_C_B2EE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define HL_B2EE_ANSWERED 0
#define HL_B2EE_PROFILER 1  /* the profiler scope would call translated callees */
#define HL_B2EE_READ 2      /* a guest read outside guest memory */
#define HL_B2EE_OVERLAP 3   /* a store would land on bytes the guest reads after it, or on its frame */
#define HL_B2EE_VALUE 4     /* a value outside the exact rules */
#define HL_B2EE_BIG 5       /* more entries than the unit walks */

typedef struct HlB2EEMem {
    int (*read)(void *ctx, uint64_t addr, void *out, uint64_t n);   /* 1 when the range is guest memory */
    void *ctx;
} HlB2EEMem;

#define HL_B2EE_MAX_ENTRIES 1024
typedef struct HlB2EEStore {
    uint64_t addr;
    uint32_t len;   /* 4 or 16 */
    uint8_t bytes[16];
} HlB2EEStore;

/* 0x81b409e0: the vertex transform and push-out (hl/math/VertexPush.h). */
typedef struct HlB2EEPushOut {
    uint32_t nstores;
    HlB2EEStore stores[HL_B2EE_MAX_ENTRIES * 2];
    uint32_t fpsr_add;
    int set_x0;
    uint64_t x0val;
} HlB2EEPushOut;

int hl_b2ee_push(const HlB2EEMem *mem, uint64_t x0, uint64_t x1, uint64_t x2, uint64_t x3, uint64_t tpidr, uint64_t sp, uint32_t s0bits, HlB2EEPushOut *out);

/* 0x80833760: the call-free path of the object state step (hl/app/ObjStateStep.h). Result of hl_b2ee_objstep: 0 answered (runs to store, x0 to set), else
   HL_B2EE_CALL (a child would be handed to a translated callee), HL_B2EE_READ, HL_B2EE_OVERLAP (the function's own frame) or HL_B2EE_BIG. */
#define HL_B2EE_CALL 6
#define HL_B2EE_MAX_RUNS 192
typedef struct HlB2EERun {
    uint64_t addr;
    uint32_t len;   /* 1..16 */
    uint8_t bytes[16];
} HlB2EERun;
typedef struct HlB2EEObjOut {
    uint32_t nruns;
    HlB2EERun runs[HL_B2EE_MAX_RUNS];
    int set_x0;
    uint64_t x0val;
    int stage;
} HlB2EEObjOut;

int hl_b2ee_objstep(const HlB2EEMem *mem, uint64_t obj, uint32_t flags, uint32_t w2, uint32_t w3, uint32_t w4, uint64_t sp, HlB2EEObjOut *out);

/* 0x80210ae0: path A of the record update (hl/app/RecordStep.h). Result of hl_b2ee_record: 0 answered (runs to store), HL_B2EE_CALL when the call is on a path
   other than A, else HL_B2EE_READ / OVERLAP / VALUE / BIG. */
#define HL_B2EE_MAX_RECRUNS 48
typedef struct HlB2EERecOut {
    uint32_t nruns;
    HlB2EERun runs[HL_B2EE_MAX_RECRUNS];
    int total;
    int stage;
} HlB2EERecOut;

int hl_b2ee_record(const HlB2EEMem *mem, uint64_t x1, uint64_t x2, uint64_t sp, int fz, HlB2EERecOut *out);

#ifdef __cplusplus
}
#endif
#endif
