// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the C surface (hl/c/hl_libm.h) over hl/math/Libm.h.
#include "hl/c/hl_libm.h"

#include "hl/math/Libm.h"

namespace {
inline HlLibmF32 out(const hl::math::LibmF32& a) { return HlLibmF32{a.bits, a.kind, a.ixc, a.d89, 0}; }
}   // namespace

extern "C" HlLibmF32 hl_libm_acosf(uint32_t x) { return out(hl::math::libm_acosf(x)); }
extern "C" HlLibmF64 hl_libm_acos(uint64_t x) {
    const hl::math::LibmF64 a = hl::math::libm_acos(x);
    return HlLibmF64{a.bits, a.kind, a.ixc, a.d89, 0};
}
extern "C" HlLibmF32 hl_libm_atanf(uint32_t x) { return out(hl::math::libm_atanf(x)); }
extern "C" HlLibmF32 hl_libm_atan2f(uint32_t y, uint32_t x) { return out(hl::math::libm_atan2f(y, x)); }
extern "C" HlLibmF32 hl_libm_tanf(uint32_t x) { return out(hl::math::libm_tanf(x)); }
extern "C" HlLibmF32 hl_libm_expf(uint32_t x, const uint64_t* tab, const double* k) {
    return out(hl::math::libm_expf(x, hl::math::LibmExpTab{tab, k}));
}
extern "C" HlLibmF32 hl_libm_log10f(uint32_t x) { return out(hl::math::libm_log10f(x)); }
extern "C" HlLibmF32 hl_libm_fmodf(uint32_t x, uint32_t y) { return out(hl::math::libm_fmodf(x, y)); }
