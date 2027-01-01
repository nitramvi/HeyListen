// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry point of the NATIVE batch 2 packet P21 kernel (hl/math/MaskKernels.h) for the OS
   layer (engine/host/hl_b2p21.c). The kernel reads guest memory only through the callback in HlB2P21Mem and writes nothing: the
   host stores the one word it returns. Results: 0 answered, otherwise a decline code (see HL_B2P21_*). */
#ifndef HL_C_B2P21_H
#define HL_C_B2P21_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* a guest read: 1 when the n bytes at addr were copied to p, 0 when that range is not guest memory */
typedef struct HlB2P21Mem {
    int (*read)(void *ctx, uint64_t addr, void *p, uint64_t n);
    void *ctx;
} HlB2P21Mem;

#define HL_B2P21_ANSWERED 0    /* out holds the result (store or no store) */
#define HL_B2P21_OCCLUSION 1   /* flags bit 4 set and the occlusion object's mode byte (+0x6de) is not 0 (its fillers stay translated), translated runs */
#define HL_B2P21_READ 2        /* a guest read is outside guest memory */
#define HL_B2P21_OVERLAP 3     /* the record's mask word overlaps a span the guest reads after its store */
#define HL_B2P21_VALUE 4       /* a NaN, infinity, subnormal or an operation Exact.h gives up on */

typedef struct HlB2P21Out {
    uint32_t store;            /* 1: the guest stores word at addr (4 bytes), 0: nothing is stored */
    uint32_t word;             /* the new value of the word */
    uint64_t addr;             /* rec + 0x10 */
    uint32_t store30;          /* (stage 2, the occlusion walk) 1: the guest stores word30 (4 bytes) at addr30 = rec + 0x30 */
    uint32_t word30;
    uint64_t addr30;
} HlB2P21Out;

/* 0x835c1d10: rec = x0 (the query record), in = x1 (the query vector: floats at +0, +4, +8 and the radius at +0xc), flags = w2,
   s = s0 (the scalar input) */
int hl_b2p21_mask(const HlB2P21Mem *mem, uint64_t rec, uint64_t in, float s, uint32_t flags, HlB2P21Out *out);

#ifdef __cplusplus
}
#endif
#endif
