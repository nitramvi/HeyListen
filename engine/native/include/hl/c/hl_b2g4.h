// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g4 kernels for the OS layer (engine/host/hl_b2g4.c). Pointers
   are host pointers to the guest's memory. */
#ifndef HL_C_B2G4_H
#define HL_C_B2G4_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *out, *a, *b;
    float dt;
    int normalise, fz;
    const uint8_t *tbl[5];
    const uint8_t *thr;
    void *user;
    float (*angle)(void *user, const float v[4]);
} hl_b2g4_rate_args;

/* 0x801c0d7c (hl/math/QuatRows.h): the quaternion of the three rows at rows. 0 answered, 2 a value outside the exact rules */
int hl_b2g4_quat_rows(const void *rows, float q[4]);

/* 0x81b3a558 (hl/math/PoseRate.h): 0 answered (out70 / out80 are the two vectors for +0x70 and +0x80; the host stores them and the
   0x50 bytes of b at out+0x20), 1 the output overlaps an input, 2 a value outside the exact rules. */
int hl_b2g4_pose_rate(const hl_b2g4_rate_args *a, float out70[4], float out80[4]);

#ifdef __cplusplus
}
#endif
#endif
