// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

/* HeyListen native engine: the C entry points of the libm kernels (hl/math/Libm.h) for the OS layer (engine/host/hl_libm.c). The
   kernels read no guest memory but the exp table the caller points them at. kind: 0 declined (nothing to undo), 1 v0 = {bits, 0},
   2 v0 untouched, 3 the sign bits of v0 kept and the magnitude of pi / 2 in lane 0, 4 v0 = 0; ixc 1: the guest raises IXC;
   d89 1: the guest's d8 / d9 come back with a zero upper half. */
#ifndef HL_C_LIBM_H
#define HL_C_LIBM_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct HlLibmF32 {
    uint32_t bits;
    uint8_t kind, ixc, d89, pad;
} HlLibmF32;
typedef struct HlLibmF64 {
    uint64_t bits;
    uint8_t kind, ixc, d89, pad;
} HlLibmF64;

HlLibmF32 hl_libm_acosf(uint32_t x);
HlLibmF64 hl_libm_acos(uint64_t x);
HlLibmF32 hl_libm_atanf(uint32_t x);
HlLibmF32 hl_libm_atan2f(uint32_t y, uint32_t x);
HlLibmF32 hl_libm_tanf(uint32_t x);
/* tab: the 32 table entries (uint64) of the guest's exp table; k: its four binary64 constants (32 / ln 2 and the quadratic's three) */
HlLibmF32 hl_libm_expf(uint32_t x, const uint64_t *tab, const double *k);
HlLibmF32 hl_libm_log10f(uint32_t x);
HlLibmF32 hl_libm_fmodf(uint32_t x, uint32_t y);

#ifdef __cplusplus
}
#endif
#endif
