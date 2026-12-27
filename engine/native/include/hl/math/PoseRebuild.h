// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the pose rebuild loop of NATIVE batch 2, group g13 (guest function 0x83b873c0, docs/native-engine/b2-g13.md).
//
// An object with a bone-set state (object -> +0x20 -> state with a flag word at +0x228): when the state's mode bits are 8 (and not 0x80),
// the loop below walks the bone table of the state's second-level object and, for every bone that is present, rebuilds the pose
// record's 3x4 matrix from a stored quaternion and a scale vector (the inverse of a parent's scale, or one) and writes it back with
// the position it had. Everything else the function does is bookkeeping around it (flag word updates and one call on a sub-object).
//
// The kernel reads the guest through the environment (a base pointer and a range test, as the host's hl_game_ok), does every test
// and every float operation of the whole loop first (Guard rules of hl/math/Exact.h: the answers are bit-exact, anything else
// declines), and only then writes, in the guest's order, through the environment's store callback. A decline has stored nothing and
// called nothing. The virtual methods the guest dispatches through (four slots) are compared with the defaults the host read from
// the guest's function table; any other value declines (the translated function runs it).
#ifndef HL_MATH_POSEREBUILD_H
#define HL_MATH_POSEREBUILD_H

#include <cstdint>

namespace hl::math {

struct PoseRebuildEnv {
    const uint8_t* mem;                                    // the host pointer of guest address 0 (mem + a is guest address a)
    int (*ok)(uint64_t a, uint64_t n);                     // nonzero when [a, a + n) is guest memory that may be read
    void (*store)(void* user, uint64_t a, const void* p, uint32_t n);   // a guest store (logged while replayed)
    void (*call)(void* user, uint64_t x0);                 // the translated sub-object function (guest 0x809f5f70) on x0
    void* user;
};

// why a call was declined (0: answered)
enum PoseRebuildWhy : int { kPrAnswered = 0, kPrUnreadable = 1, kPrVirtual = 2, kPrRemoval = 3, kPrValue = 4 };

// obj = x0, flag = w1 (bit 0: skip the bone loop). defaults = the guest values of the four virtual slots the loop compares with
// (slot 0xa0 of the bone object's table, 0x68, 0x50, 0x30; the order of the guest's x13, x14, x16, x17).
int pose_rebuild(const PoseRebuildEnv& env, uint64_t obj, uint32_t flag, const uint64_t defaults[4]);

}   // namespace hl::math

#endif
