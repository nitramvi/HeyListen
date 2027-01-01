// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the lazy world-transform lookup of a pose (guest 0x8031ef80, NATIVE batch 2 group g18; notes in
// docs/native-engine/b2-g18.md). x0 is a pose object, w1 a bone index; the answer (x0) is the address of the bone's world
// transform (28 bytes: a quaternion, then a position), brought up to date first when the bone's flag byte says its local
// transform is newer (bit 1): the chain of such ancestors is walked up to a clean one (or a root, whose world transform is
// its local one), then the transforms are composed down the chain in index order (the parent's world transform applied to
// the local one: rotated local position plus parent position, parent quaternion times local quaternion), the flags cleared,
// and the answer bone's quaternion normalised.
//
// The kernel reads the guest's memory through `mem` (the host address of guest address 0: a pointer stored in the pose is a
// guest address) and writes nothing: the stores it would make come back in PoseWorldOut, final bytes by place (28-byte
// slots of the world array, single flag bytes), for the caller to commit. It gives up (returns non-zero, nothing to commit)
// on any value outside the exact rules (hl/math/Exact.h), on arrays that overlap each other or the pose, and on a chain
// longer than the limits below.
#ifndef HL_MATH_POSE_WORLD_H
#define HL_MATH_POSE_WORLD_H

#include <cstdint>

namespace hl::math {

struct PoseWorldOut {
    static constexpr int kMaxSlots = 128, kMaxFlags = 256, kMaxSteps = 512;
    uint64_t result = 0;                       // the guest's x0
    int n_slots = 0, n_flags = 0;
    struct Slot { uint64_t addr; uint8_t b[28]; } slot[kMaxSlots];
    struct Flag { uint64_t addr; uint8_t val; } flag[kMaxFlags];
};

// 0: answered (out holds the stores, none when the pose was clean); 2: a value outside the exact rules; 3: overlapping
// arrays or a chain / range past the limits (both: nothing to commit, the translated function runs)
int pose_world(const uint8_t* mem, uint64_t pose, uint32_t index, PoseWorldOut& out);

}   // namespace hl::math

#endif
