// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p03.h) over the kernels of NATIVE batch 2, packet P03.
#include "hl/c/hl_b2p03.h"

#include <cstring>

#include "hl/math/AnimRows.h"

using namespace hl;

namespace {
inline float rf(const uint8_t* p, int i) {
    float f;
    std::memcpy(&f, p + 4 * i, 4);
    return f;
}
inline void rf3(const uint8_t* p, float d[3]) {
    for (int i = 0; i < 3; i++) d[i] = rf(p, i);
}
inline void poly(const uint8_t* p, math::EvenPoly& e) {
    e.lead = rf(p, 0);
    for (int i = 0; i < 4; i++) e.c[i] = rf(p, 1 + i);
}
}   // namespace

extern "C" int hl_b2p03_anchor_offset(const hl_b2p03_anchor_args* a, float out[3]) {
    math::AnchorArgs k;
    rf3(a->vec, k.v);
    k.rotate = a->rotate;
    k.base_scale = a->base_scale;
    k.dt = a->dt;
    if (a->rotate) {
        for (int r = 0; r < 3; r++) std::memcpy(k.basis[r].v, a->rows + 16 * r, 16);
        rf3(a->row_scale, k.scale);
        rf3(a->ang_base, k.ang_base);
        rf3(a->ang_mul0, k.ang_mul0);
        rf3(a->ang_mul1, k.ang_mul1);
        rf3(a->shift, k.shift);
        poly(a->sin_poly, k.sin_poly);
        poly(a->cos_poly, k.cos_poly);
    }
    return math::anchor_offset(k, out);
}

extern "C" int hl_b2p03_build_record(const hl_b2p03_record_args* a, uint8_t out[0x1d0]) {
    math::RecordArgs k;
    k.c70 = a->c70; k.c270 = a->c270; k.c2b0 = a->c2b0; k.c300 = a->c300; k.c320 = a->c320; k.c330 = a->c330; k.o_ea0 = a->o_ea0;
    k.pe4 = a->pe4; k.pdc = a->pdc; k.pe0 = a->pe0; k.pd4 = a->pd4; k.pd8 = a->pd8;
    rf3(a->scale, k.scale);
    rf3(a->a_base, k.a_base); rf3(a->a_mul0, k.a_mul0); rf3(a->a_mul1, k.a_mul1);
    rf3(a->b_base, k.b_base); rf3(a->b_mul0, k.b_mul0); rf3(a->b_mul1, k.b_mul1);
    poly(a->sin_poly, k.sin_poly);
    poly(a->cos_poly, k.cos_poly);
    return math::build_record(k, out);
}
