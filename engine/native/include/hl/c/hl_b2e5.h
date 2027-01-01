// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry point of the RESCUE1 kernels (hl/math/PlaneSet.h) for the OS layer (engine/host/hl_b2e5.c).
   Result: 1 answered, 2 declined (the list as it was). */
#ifndef HL_C_B2E5_H
#define HL_C_B2E5_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct HlB2E5Planes {
    float m4[16], m3[12];
    float z_a, z_b;
    int has_ref, edges, fz;
    float ref[3];
    int32_t face[24];
    uint32_t count;        /* in: the list's count; out: the count after */
    float e[24][4];        /* in: the list; out: the list after */
    uint8_t dirty[24];     /* out: bit 0 the whole entry written, bit 1 only its offset lane */
    int count_dirty;       /* out */
} HlB2E5Planes;

int hl_b2e5_planes(HlB2E5Planes *p);

#ifdef __cplusplus
}
#endif
#endif
