// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p07.h) over the kernels of NATIVE batch 2, packet P07.
#include "hl/c/hl_b2p07.h"

#include <cstring>

#include "hl/math/PoseBind.h"

using namespace hl;

extern "C" int hl_b2p07_bind(const uint8_t* mem, uint64_t owner, const uint64_t cell[3], hl_b2p07_store* stores, uint32_t cap, uint32_t* n_stores) {
    static_assert(sizeof(hl_b2p07_store) == sizeof(math::PoseBindStore), "store layout");
    math::PoseBindArgs a;
    a.mem = mem;
    a.owner = owner;
    for (int i = 0; i < 3; i++) a.cell[i] = cell[i];
    a.stores = reinterpret_cast<math::PoseBindStore*>(stores);
    a.cap = cap;
    return math::pose_bind_plan(a, n_stores);
}
