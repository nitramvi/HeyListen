// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p01.h) over the kernels of NATIVE batch 2, packet P01.
#include "hl/c/hl_b2p01.h"

#include <cstring>

#include "hl/math/B2P01.h"

using namespace hl::math;

static GuestMem mem_of(hl_b2p01_map map, void* user) {
    GuestMem m;
    m.map = map;
    m.user = user;
    return m;
}

extern "C" int hl_b2p01_octant_lookup(hl_b2p01_map map, void* user, uint64_t obj, uint64_t vec, int fz, hl_b2p01_octant* out) {
    GuestMem m = mem_of(map, user);
    OctantOut o;
    const int r = octant_lookup(m, obj, vec, fz != 0, o);
    if (!r) {
        std::memcpy(out->words, o.words, 16);
        out->x0 = o.x0;
    }
    return r;
}

extern "C" int hl_b2p01_affine_box(hl_b2p01_map map, void* user, uint64_t pts, int32_t n, uint64_t mat, uint64_t init, int fz, uint32_t out32[8]) {
    GuestMem m = mem_of(map, user);
    return affine_box(m, pts, n, mat, init, fz != 0, out32);
}

extern "C" int hl_b2p01_pair_init(hl_b2p01_map map, void* user, const hl_b2p01_pair_args* a, hl_b2p01_pair_out* out) {
    GuestMem m = mem_of(map, user);
    PairArgs k{a->rec, a->world, a->obj_a, a->obj_b, a->pair_a, a->pair_b, a->info, a->owner, a->vtable_slot, a->perm_table, a->fz != 0};
    PairOut o{};
    const int r = pair_init(m, k, o);
    if (!r) {
        out->vtbl = o.vtbl;
        out->damp_raw = o.damp_raw;
        out->scale[0] = o.scale[0];
        out->scale[1] = o.scale[1];
        out->world_word = o.world_word;
        out->kind = o.kind;
        out->mode = o.mode;
        out->flag = o.flag;
        out->distinct = o.distinct;
        std::memcpy(out->rows, o.rows, 32);
        out->count_a = o.count_a;
        out->count_b = o.count_b;
        out->count_c = o.count_c;
    }
    return r;
}

extern "C" int hl_b2p01_pool_pop(hl_b2p01_map map, void* user, uint64_t pool, uint64_t size_ptr, hl_b2p01_pool_out* out) {
    GuestMem m = mem_of(map, user);
    PoolPopOut o{};
    const int r = pool_pop(m, pool, size_ptr, o);
    if (!r) {
        out->new_size = o.new_size;
        out->depth_addr = o.depth_addr;
        out->depth = o.depth;
        out->block = o.block;
    }
    return r;
}
