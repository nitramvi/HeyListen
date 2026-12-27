// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2e9.h) over the RESCUE5 kernels.
#include "hl/c/hl_b2e9.h"

#include <cstring>

#include "hl/math/ViewVolume.h"

extern "C" int hl_b2e9_view(HlB2E9View* p) {
    hl::math::ViewVolumeIn in{};
    std::memcpy(in.a, p->a, sizeof in.a);
    std::memcpy(in.b, p->b, sizeof in.b);
    in.depth_mode = p->depth_mode;
    in.flags = p->flags;
    in.f66c = p->f66c; in.f678 = p->f678; in.f6a4 = p->f6a4; in.f6a8 = p->f6a8; in.f6ac = p->f6ac; in.f6b4 = p->f6b4; in.f6b8 = p->f6b8;
    in.f7cc = p->f7cc; in.f7d0 = p->f7d0; in.f838 = p->f838; in.f83c = p->f83c; in.f840 = p->f840; in.f848 = p->f848; in.f84c = p->f84c;
    in.f850 = p->f850; in.f854 = p->f854; in.f858 = p->f858; in.f85c = p->f85c;
    in.w80c = p->w80c; in.w810 = p->w810; in.w860 = p->w860;
    in.b844 = (uint8_t)p->b844;
    in.k = p->k;
    in.fz = p->fz != 0;
    hl::math::ViewVolumeOut out{};
    const int r = hl::math::view_volume(in, out);
    if (r != 1) return r;
    std::memcpy(p->mid, out.mid, 12);
    p->mid_radius = out.mid_radius;
    std::memcpy(p->near_c, out.near_c, 12);
    p->far_radius = out.far_radius;
    std::memcpy(p->far_c, out.far_c, 12);
    std::memcpy(p->pack, out.pack, sizeof out.pack);
    return 1;
}
