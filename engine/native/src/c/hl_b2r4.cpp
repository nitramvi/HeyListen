// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2r4.h) over the kernels of NATIVE batch 2, rescue4.
#include "hl/c/hl_b2r4.h"

#include "hl/math/PlaneBox.h"

using namespace hl;

extern "C" int hl_b2r4_planebox(const void* mem, uint64_t volume, uint64_t box, hl_b2r4_planebox_out* out) {
    math::PlaneBoxOut o;
    const math::PlaneBoxWhy why = math::plane_box(static_cast<const uint8_t*>(mem), volume, box, o);
    if (why != math::PlaneBoxWhy::answered) return static_cast<int>(why);
    out->result = o.result;
    out->inexact = o.inexact ? 1u : 0u;
    out->planes = o.planes;
    return 0;
}
