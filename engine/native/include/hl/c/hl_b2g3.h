// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g3 kernels for the OS layer (engine/host/hl_b2g3.c).
   Pointers are host pointers to the guest's memory, reached through the callbacks. Each function returns 0 when it answered
   (everything it should write is in its output) or a reason with nothing written (the OS layer then runs the translated code). */
#ifndef HL_C_B2G3_H
#define HL_C_B2G3_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *(*at)(void *user, uint64_t guest);
    int (*affine_slow)(void *user, uint64_t box, uint64_t mat, float out8[8]);   /* 1 ok */
    void *user;
    uint64_t default_mesh_getter, default_bounds_fn;
} hl_b2g3_mb_env;

/* 0x80ba37a0 (hl/math/MeshBounds.h): the model's bounds, six floats (min xyz, max xyz). Reasons: 1 overridden accessor,
   2 a mesh on the vertex path, 3 a value outside the exact rules, 4 the translated affine box could not run */
int hl_b2g3_mesh_bounds(const hl_b2g3_mb_env *env, uint64_t model, uint32_t flags, float out[6]);

#ifdef __cplusplus
}
#endif
#endif
