// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry points of the RESCUE2 kernels (hl/math/PowfKernel.h) for the OS layer (engine/host/hl_b2r2.c,
   hl_b2r2_body.h). Results: 1 answered, 2 answered with the guest's "return x unchanged", 0 declined (nothing written by the kernel). */
#ifndef HL_C_B2R2_H
#define HL_C_B2R2_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct HlB2R2PowfTables {
    const uint8_t *log2;   /* guest 0x85c7f808: 16 x {invc, logc}, A[5] at +0x100 */
    const uint8_t *exp2;   /* guest 0x85c80a10: T[32] at +0, C[3] at +0x130 */
} HlB2R2PowfTables;

/* *why: 0 none, 1 x domain, 2 y domain, 3 y == -1, 4 range, 5 result tiny (hl::math::PowfWhy) */
int hl_b2r2_powf(uint32_t x, uint32_t y, const HlB2R2PowfTables *t, uint32_t *out, int *why);

#ifdef __cplusplus
}
#endif
#endif
