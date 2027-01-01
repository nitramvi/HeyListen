// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p12.h) over hl/math/SpanWrap.h and hl/math/RotQuat.h.
#include "hl/c/hl_b2p12.h"

#include <cstring>

#include "hl/math/RotQuat.h"
#include "hl/math/SpanWrap.h"

extern "C" int hl_b2p12_span_key(const HlB2P12SpanIn* in, HlB2P12SpanKey* out) {
    hl::math::SpanIn s{in->flags, in->lo, in->hi, in->k, in->addend, in->t};
    hl::math::SpanKey k{};
    const int r = hl::math::span_key(s, k);
    if (r == 1) {
        out->x = k.x;
        out->addend = k.addend;
        out->keep_upper = k.keep_upper ? 1 : 0;
    }
    return r;
}

extern "C" uint32_t hl_b2p12_span_result(uint32_t r, uint32_t scale, uint32_t addend, int fz, uint32_t* fpsr_flags) {
    return hl::math::span_result(r, scale, addend, fz != 0, fpsr_flags);
}

extern "C" int hl_b2p12_rot_quat(const HlB2P12RotIn* in, HlB2P12RotOut* out) {
    hl::math::RotQuatIn a{in->p, in->e, in->tbl, in->ident, in->damped != 0, in->h, in->user, in->powf};
    hl::math::RotQuatOut o{};
    const int r = hl::math::rot_quat_step(a, o);
    if (r != 1) return r;
    std::memcpy(out->e0, o.e0, 16);
    std::memcpy(out->e10, o.e10, 16);
    std::memcpy(out->e20, o.e20, 16);
    std::memcpy(out->e30, o.e30, 16);
    out->w40 = o.w40;
    out->s44 = o.s44;
    return 1;
}
