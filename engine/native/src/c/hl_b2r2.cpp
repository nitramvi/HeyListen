// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2r2.h) over hl/math/PowfKernel.h.
#include "hl/c/hl_b2r2.h"

#include "hl/math/PowfKernel.h"

extern "C" int hl_b2r2_powf(uint32_t x, uint32_t y, const HlB2R2PowfTables* t, uint32_t* out, int* why) {
    const hl::math::PowfTables tt{t->log2, t->exp2};
    hl::math::PowfWhy w = hl::math::PowfWhy::none;
    const int r = hl::math::powf_answer(x, y, tt, out, &w);
    *why = (int)w;
    return r;
}
