// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2g4c.h) over the kernel of NATIVE batch 2, group g4c.
#include "hl/c/hl_b2g4c.h"

#include "hl/math/SkinPose.h"

using namespace hl;

extern "C" int hl_b2g4c_skin_pose(const uint8_t* in, uint32_t n, const uint8_t* ref, const uint8_t* scale, const uint8_t* const tbl[5],
                                  int fz, float* out) {
    math::SkinPoseArgs k;
    k.in = in;
    k.n = n;
    k.ref = ref;
    k.scale = scale;
    for (int i = 0; i < 5; i++) k.tbl[i] = tbl[i];
    k.fz = fz != 0;
    return math::skin_pose(k, out);
}
