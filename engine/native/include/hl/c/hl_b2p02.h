// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 packet P02 kernels (hl/math/SmallKernels.h) for the OS layer
   (engine/host/hl_b2p02.c). Pointers are host pointers to the guest's memory. Each returns 0 answered (size: 1 = answered with the scale itself), 2 a value outside the exact rules. */
#ifndef HL_C_B2P02_H
#define HL_C_B2P02_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

int hl_b2p02_box_within(const void *a, const void *b, float eps, int *within);
int hl_b2p02_transpose(const void *m, const void *translation_or_null, float out[12]);
int hl_b2p02_size(int has_flag, uint32_t sel, int has_cfg, int32_t mode, const void *v, float scale, uint32_t *bits);
int64_t hl_b2p02_table_index(uint32_t count, uint32_t stride, uint32_t row, uint64_t sel6);
uint32_t hl_b2p02_table_post(uint32_t bits, uint32_t row, int replace, uint32_t fallback_bits);

#ifdef __cplusplus
}
#endif
#endif
