// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g3 unit "bvhq" (guest 0x81e69500, hl/math/BvhQuery.h) for the OS
   layer (engine/host/hl_b2g3d.c). Guest memory is reached through the callbacks; the filter's two virtual methods stay translated (the
   callbacks call them). The kernel never declines once started: the OS layer declines before it (profiler, FPCR, thread block). */
#ifndef HL_C_B2G3D_H
#define HL_C_B2G3D_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *(*at)(void *user, uint64_t guest);
    void (*store)(void *user, uint64_t guest, const void *p, uint32_t n);
    int (*node_filter)(void *user, uint64_t id, uint64_t rec);
    int (*leaf_filter)(void *user, uint64_t id);
    void *user;
} hl_b2g3d_env;

typedef struct {
    uint64_t sys, handle, box, out, stack, table, consts;
    int has_filter, fz;
} hl_b2g3d_args;

typedef struct {
    uint32_t flags;   /* FPSR bits raised (the caller adds IXC) */
    uint32_t popped, visited, leaves, appended, links, rejected;
} hl_b2g3d_stats;

void hl_b2g3d_query(const hl_b2g3d_env *env, const hl_b2g3d_args *args, hl_b2g3d_stats *stats);

#ifdef __cplusplus
}
#endif
#endif
