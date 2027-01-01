// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g18 kernels for the OS layer (engine/host/hl_b2g18.c). Guest
   addresses are given as values; `mem` is the host address of guest address 0 (a pointer stored in the guest's data is a guest address). */
#ifndef HL_C_B2G18_H
#define HL_C_B2G18_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define HL_B2G18_POSE_MAX_SLOTS 128
#define HL_B2G18_POSE_MAX_FLAGS 256
typedef struct {
    uint64_t result;   /* the guest's x0 */
    int32_t n_slots, n_flags;
    struct { uint64_t addr; uint8_t b[28]; } slot[HL_B2G18_POSE_MAX_SLOTS];   /* final bytes of 28-byte world slots */
    struct { uint64_t addr; uint8_t val; } flag[HL_B2G18_POSE_MAX_FLAGS];     /* final flag bytes */
} hl_b2g18_pose_out;

/* 0x8031ef80 (hl/math/PoseWorld.h): 0 answered (the stores to make are in out), 2 a value outside the exact rules, 3 overlapping
   arrays or a chain past the limits (nothing to commit in both) */
int hl_b2g18_pose_world(const uint8_t *mem, uint64_t pose, uint32_t index, hl_b2g18_pose_out *out);

typedef struct {
    float acos_arg;   /* the argument of the arc cosine */
    float axis[3];    /* the three floats for x2 (only with an output) */
} hl_b2g18_angle_out;

/* 0x8031c540 (hl/math/QuatAngle.h): 0 done (the host calls the translated arc cosine on acos_arg, doubles it, stores axis at x2 when x2 is
   not zero), 2 a value outside the exact rules. thr is the guest's float at 0x83e604ac, read by the host */
int hl_b2g18_quat_angle(const void *a, const void *b, float thr, int want_axis, hl_b2g18_angle_out *out);

#ifdef __cplusplus
}
#endif
#endif
