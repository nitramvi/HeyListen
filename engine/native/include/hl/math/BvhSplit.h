// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the BVH split kernel of NATIVE batch 2, packet P20 (TRIAGE1 row 166, 0x81a2bba0). See
// docs/native-engine/b2-p20.md for the function's computation as read from the guest code and for the rules it keeps.
#ifndef HL_MATH_BVHSPLIT_H
#define HL_MATH_BVHSPLIT_H

#include <cstdint>

#include "hl/c/hl_b2p20.h"

namespace hl::math {

// true: answered (the plan is what the guest stores, nothing is written here); false: declined (the translation runs)
bool bvh_split(const HlB2P20Mem& mem, uint64_t boxes, uint64_t items, uint64_t cell, uint64_t prm, uint32_t flags, uint64_t out5,
               uint64_t out6, HlB2P20Plan& plan);

}  // namespace hl::math

#endif
