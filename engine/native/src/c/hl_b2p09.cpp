// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p09.h) over hl/math/BoxFrame.h.
#include "hl/c/hl_b2p09.h"

#include "hl/math/BoxFrame.h"

extern "C" int hl_b2p09_box_frame(const float in[16], uint32_t mode, float out[40]) {
    return hl::math::box_frame(in, mode, out) == hl::math::kBoxFrameAnswered ? 0 : 2;
}
