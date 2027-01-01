// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 packet P01 kernels (hl/math/B2P01.h) for the OS layer
   (engine/host/hl_b2p01.c). `map` turns a guest address into a host pointer. Every call returns 0 answered, 1 an output overlaps what the
   translated function reads after its first stores, 2 a value outside the exact rules, 3 a path left to the translated function. */
#ifndef HL_C_B2P01_H
#define HL_C_B2P01_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef const uint8_t *(*hl_b2p01_map)(void *user, uint64_t guest);

typedef struct { uint32_t words[4]; uint64_t x0; } hl_b2p01_octant;
int hl_b2p01_octant_lookup(hl_b2p01_map map, void *user, uint64_t obj, uint64_t vec, int fz, hl_b2p01_octant *out);

int hl_b2p01_affine_box(hl_b2p01_map map, void *user, uint64_t pts, int32_t n, uint64_t mat, uint64_t init, int fz, uint32_t out32[8]);

typedef struct { uint64_t rec, world, obj_a, obj_b, pair_a, pair_b, info, owner, vtable_slot, perm_table; int fz; } hl_b2p01_pair_args;
typedef struct {
    uint64_t vtbl, damp_raw;
    uint32_t scale[2];
    uint64_t world_word;
    uint8_t kind, mode, flag, distinct;
    uint32_t rows[8], count_a, count_b, count_c;
} hl_b2p01_pair_out;
int hl_b2p01_pair_init(hl_b2p01_map map, void *user, const hl_b2p01_pair_args *a, hl_b2p01_pair_out *out);

typedef struct { uint64_t new_size, depth_addr; uint32_t depth; uint64_t block; } hl_b2p01_pool_out;
int hl_b2p01_pool_pop(hl_b2p01_map map, void *user, uint64_t pool, uint64_t size_ptr, hl_b2p01_pool_out *out);

#ifdef __cplusplus
}
#endif
#endif
