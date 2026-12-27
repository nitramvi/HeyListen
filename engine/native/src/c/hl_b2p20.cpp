// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p20.h) over hl/math/BvhSplit.h.
#include "hl/c/hl_b2p20.h"

#include "hl/math/BvhSplit.h"

extern "C" int hl_b2p20_split(const HlB2P20Mem* mem, uint64_t boxes, uint64_t items, uint64_t cell, uint64_t prm, uint32_t flags,
                              uint64_t out5, uint64_t out6, HlB2P20Plan* plan) {
    return hl::math::bvh_split(*mem, boxes, items, cell, prm, flags, out5, out6, *plan) ? 0 : 2;
}
