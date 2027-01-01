// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2g4.h) over the kernels of NATIVE batch 2, group g4.
#include "hl/c/hl_b2g4.h"

#include <cstring>

#include "hl/math/PoseRate.h"
#include "hl/math/QuatRows.h"

using namespace hl;

extern "C" int hl_b2g4_quat_rows(const void* rows, float q[4]) {
    return math::quat_from_rows(static_cast<const uint8_t*>(rows), q);
}

extern "C" int hl_b2g4_pose_rate(const hl_b2g4_rate_args* a, float out70[4], float out80[4]) {
    math::PoseRateArgs k;
    k.out = a->out;
    k.a = a->a;
    k.b = a->b;
    k.dt = a->dt;
    k.normalise = a->normalise != 0;
    k.fz = a->fz != 0;
    for (int i = 0; i < 5; i++) k.tbl[i] = a->tbl[i];
    k.thr = a->thr;
    k.user = a->user;
    k.angle = a->angle;
    math::PoseRateOut o;
    const int why = math::pose_rate(k, o);
    if (why) return why;
    std::memcpy(out70, o.v70, 16);
    std::memcpy(out80, o.v80, 16);
    return 0;
}
