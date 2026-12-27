// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2eb.h) over the RESCUE7 kernels.
#include "hl/c/hl_b2eb.h"

#include <cstring>

#include "hl/math/FrustumFit.h"

extern "C" int hl_b2eb_fit(const HlB2EBMem* mem, uint64_t rec, uint32_t idx, uint64_t pair, int fz, HlB2EBFitOut* out) {
    hl::math::FitMem m{mem->read, mem->ctx};
    hl::math::FitOut o{};
    const int rc = hl::math::frustum_fit(m, rec, idx, pair, fz != 0, o);
    if (rc != hl::math::FIT_ANSWERED) return rc;
    out->store = o.store;
    std::memcpy(out->rect, o.rect, sizeof out->rect);
    std::memcpy(out->block, o.block, sizeof out->block);
    out->total = o.total ? 1 : 0;
    return HL_B2EB_ANSWERED;
}
