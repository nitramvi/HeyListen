// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the game's libm functions that are plain arithmetic on their argument (guest 0x8574adb0 acosf,
// 0x8574aad0 acos, 0x85756090 atanf, 0x85755bc0 atan2f, 0x8575c7f0 tanf, 0x8574c1b0 expf, 0x85759b10 log10f, 0x85758cc0 fmodf), answered natively
// where the result is bit-exact to the guest's and declined elsewhere (docs/native-engine/libm1.md).
//
// Each kernel is written from the guest's own operation order: one line per guest operation, the fused ones (FMADD / FMSUB /
// FNMSUB) as one fused multiply-add, the plain ones as one rounding. The constants are the polynomials' and the pi parts' bit
// patterns. Only the exp table (the guest's 32-entry 2^(i/32) table and its three polynomial constants) comes from the caller,
// as pointers into the guest's read-only data, as the pow unit's tables do.
//
// An answer says how the guest leaves its registers:
//   kind 0  declined (nothing written; the translation runs)
//   kind 1  v0 = {bits, 0, 0, 0} (every write to s0 clears the rest of the register)
//   kind 2  v0 untouched (the guest returns without writing s0)
//   kind 3  v0 = (old v0 & 0x80000000 in each 32-bit lane) | 0x3fc90fdb in lane 0 (the guest's bit-insert of the magnitude of pi / 2)
//   kind 4  v0 = {0, 0, 0, 0} (the guest clears the whole register: a 64-bit move of zero)
//   ixc     the guest raises the inexact flag (FPSR.IXC): set on every path that does arithmetic (the answers of those paths are
//           inexact but for a few exact inputs: a flag set where the guest's own run would raise none is harmless, IXC being
//           sticky and read by no code; the harness counts those). No other flag is raised on an answered input.
//   d89     the guest saved and restored d8 and d9: their upper halves are zero afterwards
#ifndef HL_MATH_LIBM_H
#define HL_MATH_LIBM_H

#include <cstdint>

namespace hl::math {

struct LibmF32 {
    uint32_t bits;
    uint8_t kind, ixc, d89, pad;
};
struct LibmF64 {
    uint64_t bits;
    uint8_t kind, ixc, d89, pad;
};

// the guest's exp table: T[32] (uint64) at +0 of the first pointer; the second points at InvLn2N, C0, C1, C2 (four binary64)
struct LibmExpTab {
    const uint64_t* T;
    const double* K;   // K[0] = 32 / ln 2, K[1..3] = the quadratic's constants
};

LibmF32 libm_acosf(uint32_t x);
LibmF64 libm_acos(uint64_t x);
LibmF32 libm_atanf(uint32_t x);
LibmF32 libm_atan2f(uint32_t y, uint32_t x);
LibmF32 libm_tanf(uint32_t x);
LibmF32 libm_expf(uint32_t x, const LibmExpTab& t);
LibmF32 libm_log10f(uint32_t x);
LibmF32 libm_fmodf(uint32_t x, uint32_t y);

}   // namespace hl::math

#endif
