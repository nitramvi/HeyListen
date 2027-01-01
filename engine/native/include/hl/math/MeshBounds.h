// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the baked-box path of the model bounds function (guest 0x80ba37a0; docs/native-engine/b2-g3.md).
//
// The guest function takes a model object, an output box of six floats (min xyz, max xyz) and a flags word. It starts the output
// at (+FLT_MAX x3, -FLT_MAX x3) and, for every mesh of the model, builds the mesh's box and widens the output with it. A mesh's
// box comes from one of three places: its stored local box under one matrix (a single affine box), its stored local box under each
// of its bone matrices (a union), or its vertex streams (the skinned path). This kernel answers the first two, which are all the
// arithmetic the guest does when the vertex path is not taken, and gives up (returns a reason) for anything else, before the
// caller has written a byte. The affine box itself is hl::math::affine_box (0x80ba6d80); when that kernel declines a box (a value
// it does not take) the environment's `affine_slow` runs the translated function for it.
//
// The model is read through `at`, which turns a guest address into a readable host pointer: the kernel holds no guest header.
#ifndef HL_MATH_MESHBOUNDS_H
#define HL_MATH_MESHBOUNDS_H

#include <cstdint>

namespace hl::math {

struct MeshBoundsEnv {
    const uint8_t* (*at)(void* user, uint64_t guest);
    // The translated 0x80ba6d80 for the box at `box` under the matrix at `mat`: its 32 bytes (min xyzw, max xyzw) into out.
    // false when it cannot be run.
    bool (*affine_slow)(void* user, uint64_t box, uint64_t mat, float out[8]);
    void* user;
    // The two virtual functions of the model class the guest compares against (their default bodies are inlined in the
    // function): a class that overrides either is not answered here.
    uint64_t default_mesh_getter, default_bounds_fn;
};

// Why a call was given up (0 = answered).
enum MeshBoundsWhy : int {
    MB_OK = 0,
    MB_VIRTUAL = 1,        // an overridden accessor (the guest would call it)
    MB_VERTEX_PATH = 2,    // a mesh whose box is built from its vertices
    MB_VALUE = 3,          // a value the exact-arithmetic rules do not take (NaN, infinity, subnormal, a tiny result)
    MB_SLOW_FAILED = 4,    // the translated affine box could not be run
};

// model: guest address of the model; flags: the guest's w2 (bit 0: "exact": a mesh without its box flag takes the vertex path).
// out: six floats, only written when the answer is MB_OK.
int mesh_bounds(const MeshBoundsEnv& env, uint64_t model, uint32_t flags, float out[6]);

}   // namespace hl::math

#endif
