// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group p18 unit 0x820e2350 (the crowd probe's frame: hl/math/CrowdFrame.h)
   for the OS layer (engine/host/hl_b2p18.c). Every pointer is a host pointer to the guest's memory. */
#ifndef HL_C_B2P18_H
#define HL_C_B2P18_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *point, *axis, *a, *b;   /* guest x0+0x30, x2, x1, x1+0x10 (16 bytes each) */
    float k_radius, k_limit;               /* guest x0+0xa0, x0+0x60 */
} hl_b2p18_in;

typedef struct {
    int kind;             /* 0 the guest returns 0 at once, 1 probe (0x820e2520), 2 segment (0x820e1ae0) */
    float point[4], a[4], b[4], radius[2];
} hl_b2p18_out;

/* 0 answered (out holds the frame), 1 a value outside the exact rules (the translated function runs; nothing to be stored) */
int hl_b2p18_frame(const hl_b2p18_in *in, hl_b2p18_out *out);

#ifdef __cplusplus
}
#endif
#endif
