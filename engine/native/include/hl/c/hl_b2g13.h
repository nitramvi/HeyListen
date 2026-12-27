// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g13 kernels for the OS layer (engine/host/hl_b2g13.c). */
#ifndef HL_C_B2G13_H
#define HL_C_B2G13_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *mem;                                                    /* host pointer of guest address 0 */
    int (*ok)(uint64_t a, uint64_t n);                                     /* [a, a + n) is readable guest memory */
    void (*store)(void *user, uint64_t a, const void *p, uint32_t n);      /* a guest store (hl_replay_store) */
    void (*call)(void *user, uint64_t x0);                                 /* the translated callee 0x809f5f70 on x0 */
    void *user;
} hl_b2g13_env;

/* 0x83b873c0 (hl/math/PoseRebuild.h): 0 answered, 1 unreadable memory, 2 a virtual slot is not the default, 3 a removal element, 4 a value
   outside the exact rules. A decline stored nothing and called nothing. defaults: the guest's x13, x14, x16, x17 of that function. */
int hl_b2g13_pose_rebuild(const hl_b2g13_env *env, uint64_t obj, uint32_t flag, const uint64_t defaults[4]);

#ifdef __cplusplus
}
#endif
#endif
