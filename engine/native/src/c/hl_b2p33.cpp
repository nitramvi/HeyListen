// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p33.h) over hl/math/PaletteBlend.h.
#include "hl/c/hl_b2p33.h"

#include "hl/math/PaletteBlend.h"

extern "C" int hl_b2p33_palette(const HlB2P33Bind* bind, const HlB2P33Matrix* pose, uint32_t n1, uint32_t n2, HlB2P33Record* out) {
    static_assert(sizeof(HlB2P33Bind) == sizeof(hl::math::PaletteBind) && sizeof(HlB2P33Matrix) == sizeof(hl::math::PaletteMatrix) &&
                      sizeof(HlB2P33Record) == sizeof(hl::math::PaletteRecord),
                  "the C and C++ layouts are the guest's");
    return hl::math::palette_build(reinterpret_cast<const hl::math::PaletteBind*>(bind),
                                   reinterpret_cast<const hl::math::PaletteMatrix*>(pose), n1, n2,
                                   reinterpret_cast<hl::math::PaletteRecord*>(out))
               ? 1
               : 0;
}
