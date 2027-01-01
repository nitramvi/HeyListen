// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p19.h) over hl/math/CosSinf.h and hl/math/CityHash.h.
#include "hl/c/hl_b2p19.h"

#include "hl/math/CityHash.h"
#include "hl/math/CosSinf.h"

extern "C" int hl_b2p19_cosf(const uint8_t* tab, float x, float* out, int32_t* inexact) {
    bool ix = false;
    const int k = hl::math::cosf_fast(tab, x, out, &ix);
    *inexact = ix ? 1 : 0;
    return k == 1 ? 1 : 0;
}

extern "C" int hl_b2p19_sincosf(const uint8_t* tab, float x, HlB2P19SinCos* out) {
    hl::math::SinCosfOut o{};
    const int k = hl::math::sincosf_fast(tab, x, &o);
    if (k != 1) return 0;
    out->sin = o.sin;
    out->cos = o.cos;
    out->cos_first = o.cos_first ? 1 : 0;
    out->inexact = o.inexact ? 1 : 0;
    return 1;
}

extern "C" int hl_b2p19_cityhash(const uint8_t* p, size_t len, uint64_t* out) {
    return hl::math::cityhash64_short(p, len, out) ? 1 : 0;
}
