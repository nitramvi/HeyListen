// Copyright (C) 2026 Sacrappy

// HeyListen native engine (NATIVE batch 2, packet P07): the bind-pose builder of the animation step. For every bone of a skeleton
// it reads the bone's placement matrix (three rotation rows and a translation row of a 4x4 stored in the owning model's pool),
// turns the rotation into a unit quaternion by the largest-component method, scales the translation by the parent bone's scale
// when the bone is not hidden, and records {quaternion, translation} (28 bytes) in the owner's output array plus a "written" mark
// byte (value 2) in its flag array. Notes: docs/native-engine/b2-p07.md.
//
// The kernel works on a flat view of guest memory (`mem` = the host pointer of guest address 0) and returns the stores it wants
// as a list instead of writing them: nothing is written when it declines. Every read goes through a check against the stores
// already planned, so a layout where the output aliases an input declines (the translation runs it). The guest calls virtual
// functions through three function-pointer slots of the model's vtable when those hold other than the expected targets: such a
// bone declines the whole call.
#ifndef HL_MATH_POSEBIND_H
#define HL_MATH_POSEBIND_H

#include <cstdint>

namespace hl::math {

struct PoseBindStore {
    uint64_t addr;
    uint32_t len;     // 1..28
    uint8_t data[28];
};

struct PoseBindArgs {
    const uint8_t* mem;         // host pointer of guest address 0
    uint64_t owner;             // the owner record (x0 of the guest function)
    uint64_t cell[3];           // guest addresses of the cells that hold the three expected vtable targets (slots 0xa0, 0x68, 0x30)
    PoseBindStore* stores;      // out: the planned stores, in program order (capacity `cap`)
    uint32_t cap;
};

enum PoseBindWhy : int {
    kPoseBindOk = 0,
    kPoseBindVirtual = 1,   // a vtable slot is not the expected target (a real virtual call would run)
    kPoseBindValue = 2,     // a float outside the exact rules (NaN, subnormal, a result Arm and x86 could tell differently)
    kPoseBindMemory = 3,    // a null-ish pointer or a read that overlaps a planned store
    kPoseBindSize = 4,      // more bones than the store list holds
};

// Plans the call. Returns kPoseBindOk and sets `*n_stores`, or a reason and leaves everything as it was.
int pose_bind_plan(const PoseBindArgs& a, uint32_t* n_stores);

}   // namespace hl::math

#endif
