// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p18.h) over the crowd probe's frame of NATIVE batch 2, group p18.
#include "hl/c/hl_b2p18.h"

#include <cstring>

#include "hl/math/CrowdFrame.h"

using namespace hl;

extern "C" int hl_b2p18_frame(const hl_b2p18_in* a, hl_b2p18_out* out) {
    math::CrowdFrameIn in;
    in.point = a->point;
    in.axis = a->axis;
    in.a = a->a;
    in.b = a->b;
    in.k_radius = a->k_radius;
    in.k_limit = a->k_limit;
    math::CrowdFrameOut o;
    const int why = math::crowd_frame(in, o);
    if (why) return why;
    out->kind = (int)o.kind;
    std::memcpy(out->point, o.point, sizeof out->point);
    std::memcpy(out->a, o.a, sizeof out->a);
    std::memcpy(out->b, o.b, sizeof out->b);
    std::memcpy(out->radius, o.radius, sizeof out->radius);
    return 0;
}
