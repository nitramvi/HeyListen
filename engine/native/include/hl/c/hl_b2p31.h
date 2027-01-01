// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry point of the NATIVE batch 2 packet P31 kernel (hl/math/CurveKernels.h) for the OS
   layer (engine/host/hl_b2p31.c). The kernel reads nothing: the host reads the record, the cursor and the table bytes the guest reads,
   and stores what the kernel returns. The entries' bytes are decoded here (16-bit or 8-bit (u, v) pairs, little-endian).
   Result: 1 answered, 0 declined (nothing to undo). */
#ifndef HL_C_B2P31_H
#define HL_C_B2P31_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct HlB2P31In {
    float key;                     /* s0 */
    float lo, hi;                  /* the cursor's +0, +4 (key times of the interval) */
    int32_t index;                 /* the cursor's +8 */
    uint8_t armed;                 /* the cursor's +0x1c (nonzero: the coefficients are valid) */
    float coef[4];                 /* the cursor's +0xc, +0x10, +0x14, +0x18: D, C, B, A */
    float a, b;                    /* the record's +0x24, +0x28: keyframe value = u a + b */
    float c0, c1;                  /* the table's +0, +4: tangent = v c0 + c1 (read when a segment is computed) */
    uint32_t n;                    /* the record's +0x12 (u16): the entry count */
    int32_t wide;                  /* 1: entries are 16-bit (u, v) pairs (4 bytes); 0: 8-bit pairs (2 bytes) */
    /* the table bytes from entry index on, as the guest reads them: 2 entries (4 * component bytes) when a segment is computed
       (index < n - 1), else the entry index alone (2 * component bytes); NULL when not armed is not allowed unless armed */
    const uint8_t *entries;
} HlB2P31In;

typedef struct HlB2P31Out {
    float result;                  /* s0 */
    uint8_t stores;                /* 1: write coef[] at the cursor's +0xc..+0x18 and the armed byte 1 at +0x1c */
    float coef[4];
} HlB2P31Out;

int hl_b2p31_curve(const HlB2P31In *in, HlB2P31Out *out);

/* 0x81501180 (the bone-row loop): a guest read callback (1 when the bytes were copied) and the call's arguments; out receives the
   64-byte matrices of [first, last) in order (cap bytes); 1 answered, 0 declined */
typedef struct HlB2P31Mem {
    int (*read)(void *ctx, uint64_t addr, void *p, uint64_t n);
    void *ctx;
} HlB2P31Mem;
int hl_b2p31_rows(const HlB2P31Mem *mem, uint64_t recs, uint64_t mats, uint64_t table, int32_t first, int32_t last, uint8_t *out, uint32_t cap);

/* 0x800a8120 (the run iterator): the answer (w0) and the cursor's three words (idx at +0, res at +8, cnt at +0xc; store 0: not written) */
typedef struct HlB2P31Run {
    int32_t w0;
    uint8_t store;
    uint32_t idx, res, cnt;
} HlB2P31Run;
int hl_b2p31_run(const HlB2P31Mem *mem, uint64_t ctx, uint64_t cur, uint64_t qb, int32_t w3, HlB2P31Run *out);

#ifdef __cplusplus
}
#endif
#endif
