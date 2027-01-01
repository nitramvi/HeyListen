// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the game's lazy pose accessor at 0x8031ef80 (NATIVE batch 2, group g7; docs/native-engine/b2-g7.md). A pose
// record keeps a skeleton's bones twice, as two arrays of 28-byte transforms (a quaternion x, y, z, w then a translation x, y, z), the
// "model" one at +0x10 (count) / +0x18 (pointer) and the "local" one at +0x20 / +0x28, and a flags byte a bone at +0x60 (count) / +0x68
// (pointer): bit 1 says the bone's model transform is stale, bit 3 that it is marked for the combine below. The skeleton at +0x08 has
// a count at +0x18 and, at +0x20, 4 bytes a bone whose first int16 is the bone's parent (-1: a root).
//
// model_space(pose, i) is the function "the model transform of bone i, made current": a bone with bit 1 clear is returned as it is; else
// the chain of stale ancestors is marked (bit 3), the first current ancestor (or the root, whose model transform is its local one,
// bit 1 cleared) is found, the bones after it up to i that carry the mark get model = parent model x local (rotation: the quaternion
// product, translation: the parent's rotation applied to the local translation, plus the parent's translation; the guest's fused
// multiply-add and subtract sequences, in its order), and both bits are cleared as each is combined; finally bone i's quaternion is
// normalised when its length is above 9.09e-14 (one divide, four multiplies). The function returns the address of bone i's model
// transform (index 0's when i is not below the array's count).
//
// The whole answer is computed before the first store: the result is a list of edits (flag bytes and 28-byte rows, each with the words
// really written) the host stores. A call that gives up writes nothing.
#ifndef HL_MATH_POSESYNC_H
#define HL_MATH_POSESYNC_H

#include <cstdint>

namespace hl::math {

enum : uint32_t { kPoseMaxEdits = 256 };

struct PoseSyncArgs {
    const uint8_t* mem;   // the host address of guest address 0: guest address a is mem + a
    uint64_t pose;        // the pose record's guest address (x0)
    uint32_t index;       // the bone (w1)
};

struct PoseFlagEdit {
    uint64_t addr;   // guest address of the flags byte
    uint8_t value;   // its final value
};
struct PoseRowEdit {
    uint64_t addr;    // guest address of the 28-byte transform
    uint32_t words;   // bit k: the float at +4k is written
    float v[7];
};
struct PoseSyncOut {
    uint64_t ret;   // x0
    uint32_t nflags, nrows;
    PoseFlagEdit flag[kPoseMaxEdits];
    PoseRowEdit row[kPoseMaxEdits];
    uint32_t combined;   // bones combined (a counter for the host)
};

// 0: *o is the answer; 1: an array written overlaps another range the function reads or writes (nothing to store); 2: a value outside
// the exact rules (a non-finite or subnormal operand, a result the translation would round differently); 3: the data is not in the
// shape the kernel follows (an index below -1, a chain or an edit list too long, a null array)
int pose_model_space(const PoseSyncArgs& a, PoseSyncOut& o);

}   // namespace hl::math

#endif
