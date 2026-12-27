// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) RESCUE2: the register-level bodies of the units of host/hl_b2r2.c, in a header of their own so that a test compiles them
   over the real lifted text (tests/test_powf_oracle.py) without the engine. They need from the including file: Ctx, uint types, hl/c/hl_b2r2.h, and for
   the units that read the guest, the macros named at each one. A body returns 1 answered (the registers set as the guest leaves them), 0 declined (c
   untouched, nothing stored). Notes: docs/native-engine/b2-rescue2.md. */
#ifndef HL_B2R2_BODY_H
#define HL_B2R2_BODY_H
#include <stdint.h>
#include <string.h>
#include "hl/c/hl_b2r2.h"

#define B2R2_FPCR_FZ (1ull << 24)

enum { B2R2_WHY_FPCR = 6 };   /* (after the kernel's own reasons 1..5) */

/* powf 0x85751000: s0 = x, s1 = y; result s0. The guest saves and restores d9 / d8 with STP / LDP of D registers: the upper halves of v8 and v9 are
   zero when it returns, on every path. FPSR: the cumulative IXC the fused operations and the narrowing raise (the replay ignores it). */
static inline int b2r2_powf_body(Ctx *c, const HlB2R2PowfTables *t, int *why) {
    if (c->fpcr & ~B2R2_FPCR_FZ) { *why = B2R2_WHY_FPCR; return 0; }
    uint32_t x, y, out = 0;
    memcpy(&x, c->vreg[0], 4);
    memcpy(&y, c->vreg[1], 4);
    const int r = hl_b2r2_powf(x, y, t, &out, why);
    if (!r) return 0;
    if (r == 1) {
        c->vreg[0][0] = out;   /* a scalar result: the other lanes are zero */
        c->vreg[0][1] = 0;
        c->fpsr |= 0x10;
    }
    c->vreg[8][1] = 0;
    c->vreg[9][1] = 0;
    return 1;
}
#endif
