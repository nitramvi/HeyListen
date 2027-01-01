// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p21.h) over hl/math/MaskKernels.h.
#include "hl/c/hl_b2p21.h"

#include "hl/math/MaskKernels.h"

extern "C" int hl_b2p21_mask(const HlB2P21Mem* mem, uint64_t rec, uint64_t in, float s, uint32_t flags, HlB2P21Out* out) {
    return hl::math::mask_update(*mem, rec, in, s, flags, *out);
}
