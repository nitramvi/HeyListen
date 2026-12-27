// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the kernel of NATIVE batch 2 packet P21 (TRIAGE1), written from what 0x835c1d10 computes (stage 1: the
// plain path and the bit-3 path; the occlusion branch is declined). It decides whether the query record's mask word loses the bit of
// the record's index (and bit 3), from two projections of the query vector against the object's planes and boxes.
// Every float operation goes through hl/math/Exact.h's Guard: a NaN, infinity, subnormal or any value Guard gives up on declines.
// A call returns HL_B2P21_ANSWERED (out holds the result) or a decline code (nothing is written, out is not used).
#ifndef HL_MATH_MASKKERNELS_H
#define HL_MATH_MASKKERNELS_H

#include <cstdint>

#include "hl/c/hl_b2p21.h"

namespace hl::math {

// mem: guest reads; rec, in: guest addresses of x0 and x1; s: s0; flags: w2. Reads guest memory only through mem.
int mask_update(const HlB2P21Mem& mem, uint64_t rec, uint64_t in, float s, uint32_t flags, HlB2P21Out& out);

}   // namespace hl::math

#endif
