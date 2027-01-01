// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2e5.h) over hl/math/PlaneSet.h.
#include "hl/c/hl_b2e5.h"

#include <cstring>

#include "hl/math/PlaneSet.h"

extern "C" int hl_b2e5_planes(HlB2E5Planes* p) {
    hl::math::PlaneSetIn in{};
    std::memcpy(in.m4, p->m4, sizeof in.m4);
    std::memcpy(in.m3, p->m3, sizeof in.m3);
    in.z_a = p->z_a;
    in.z_b = p->z_b;
    in.has_ref = p->has_ref != 0;
    in.edges = p->edges != 0;
    in.fz = p->fz != 0;
    std::memcpy(in.ref, p->ref, sizeof in.ref);
    std::memcpy(in.face, p->face, sizeof in.face);
    hl::math::PlaneList l{};
    l.count = p->count;
    std::memcpy(l.e, p->e, sizeof l.e);
    const int r = hl::math::plane_set(in, l);
    if (r != 1) return r;
    p->count = l.count;
    std::memcpy(p->e, l.e, sizeof l.e);
    std::memcpy(p->dirty, l.dirty, sizeof l.dirty);
    p->count_dirty = l.count_dirty ? 1 : 0;
    return 1;
}
