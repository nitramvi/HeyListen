// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

/* (HeyListen native engine) The register-level bodies of the libm units (docs/native-engine/libm1.md): what a gate does to the
   guest's Ctx for one call, written without the engine so that a test harness can run the very same code over the lifted text.
   Include after the definition of Ctx (the engine's a64.h, or a harness's copy of its fields: x, vreg, fpcr, fpsr).

   A body returns 1 when it answered (the registers are as the guest leaves them) and 0 when it declined (nothing written).
   Every body declines an FPCR with a bit other than FZ: the kernels run in the host's own rounding mode, and an operand or result
   the flush-to-zero bit could tell apart is a subnormal one, which the kernels decline. */
#ifndef HL_LIBM_BODY_H
#define HL_LIBM_BODY_H
#include <stdint.h>
#include "hl/c/hl_libm.h"

#define HL_LIBM_FPCR_FZ (1ull << 24)
#define HL_LIBM_FPSR_IXC 0x10ull

/* the guest's data of the exp unit (read-only module data: the 32-entry table, and 32 / ln 2 with the quadratic's constants) */
#define HL_LIBM_EXP_TAB 0x85c80a10ULL
#define HL_LIBM_EXP_K (HL_LIBM_EXP_TAB + 0x128ULL)

/* a subnormal operand under FZ is flushed by the guest's arithmetic, which raises IDC: those calls are left to the translation */
static inline int hl_libm_subn32(uint32_t b) { return (b & 0x7f800000u) == 0u && (b & 0x7fffffffu) != 0u; }

static inline void hl_libm_put32(Ctx *c, HlLibmF32 a) {
    switch (a.kind) {
    case 1: c->vreg[0][0] = a.bits; c->vreg[0][1] = 0; break;
    case 2: break;
    case 3:
        c->vreg[0][0] = (c->vreg[0][0] & 0x8000000080000000ULL) | 0x3fc90fdbULL;
        c->vreg[0][1] &= 0x8000000080000000ULL;
        break;
    case 4: c->vreg[0][0] = 0; c->vreg[0][1] = 0; break;
    }
    if (a.ixc) c->fpsr |= HL_LIBM_FPSR_IXC;
    if (a.d89) { c->vreg[8][1] = 0; c->vreg[9][1] = 0; }
}

static inline int hl_libm_acosf_body(Ctx *c) {
    if (c->fpcr & ~HL_LIBM_FPCR_FZ) return 0;
    const HlLibmF32 a = hl_libm_acosf((uint32_t)c->vreg[0][0]);
    if (!a.kind) return 0;
    hl_libm_put32(c, a);
    return 1;
}
static inline int hl_libm_acos_body(Ctx *c) {
    if (c->fpcr & ~HL_LIBM_FPCR_FZ) return 0;
    const HlLibmF64 a = hl_libm_acos(c->vreg[0][0]);
    if (!a.kind) return 0;
    c->vreg[0][0] = a.bits;
    c->vreg[0][1] = 0;
    if (a.ixc) c->fpsr |= HL_LIBM_FPSR_IXC;
    if (a.d89) { c->vreg[8][1] = 0; c->vreg[9][1] = 0; }
    return 1;
}
static inline int hl_libm_atanf_body(Ctx *c) {
    if (c->fpcr & ~HL_LIBM_FPCR_FZ) return 0;
    const HlLibmF32 a = hl_libm_atanf((uint32_t)c->vreg[0][0]);
    if (!a.kind) return 0;
    hl_libm_put32(c, a);
    return 1;
}
static inline int hl_libm_atan2f_body(Ctx *c) {
    if (c->fpcr & ~HL_LIBM_FPCR_FZ) return 0;
    if ((c->fpcr & HL_LIBM_FPCR_FZ) && (hl_libm_subn32((uint32_t)c->vreg[0][0]) || hl_libm_subn32((uint32_t)c->vreg[1][0]))) return 0;
    const HlLibmF32 a = hl_libm_atan2f((uint32_t)c->vreg[0][0], (uint32_t)c->vreg[1][0]);
    if (!a.kind) return 0;
    hl_libm_put32(c, a);
    return 1;
}
static inline int hl_libm_tanf_body(Ctx *c) {
    if (c->fpcr & ~HL_LIBM_FPCR_FZ) return 0;
    const HlLibmF32 a = hl_libm_tanf((uint32_t)c->vreg[0][0]);
    if (!a.kind) return 0;
    hl_libm_put32(c, a);
    return 1;
}
/* tab / k: the guest's exp table and constants as host pointers (the caller checked them once) */
static inline int hl_libm_expf_body(Ctx *c, const uint64_t *tab, const double *k) {
    if (c->fpcr & ~HL_LIBM_FPCR_FZ) return 0;
    if ((c->fpcr & HL_LIBM_FPCR_FZ) && hl_libm_subn32((uint32_t)c->vreg[0][0])) return 0;
    const HlLibmF32 a = hl_libm_expf((uint32_t)c->vreg[0][0], tab, k);
    if (!a.kind) return 0;
    hl_libm_put32(c, a);
    return 1;
}
static inline int hl_libm_log10f_body(Ctx *c) {
    if (c->fpcr & ~HL_LIBM_FPCR_FZ) return 0;
    const HlLibmF32 a = hl_libm_log10f((uint32_t)c->vreg[0][0]);
    if (!a.kind) return 0;
    hl_libm_put32(c, a);
    return 1;
}
static inline int hl_libm_fmodf_body(Ctx *c) {
    if (c->fpcr & ~HL_LIBM_FPCR_FZ) return 0;
    if ((c->fpcr & HL_LIBM_FPCR_FZ) && (hl_libm_subn32((uint32_t)c->vreg[0][0]) || hl_libm_subn32((uint32_t)c->vreg[1][0]))) return 0;
    const HlLibmF32 a = hl_libm_fmodf((uint32_t)c->vreg[0][0], (uint32_t)c->vreg[1][0]);
    if (!a.kind) return 0;
    hl_libm_put32(c, a);
    return 1;
}
#endif
