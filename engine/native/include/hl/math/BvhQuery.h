// Copyright (C) 2026 Sacrappy

// HeyListen native engine: NATIVE batch 2, group g3, unit "bvhq" (guest 0x81e69500): the box query over a physics system's linked
// bounding-volume trees (docs/native-engine/b2-g3d.md). Our words: f(P the physics system, h a packed node handle, Q the query box
// {lo, hi} as two float4, F a nullable filter object, L an output list {pointer, count, capacity word}) walks the trees from h with a
// 64-entry stack of (node, "came from" leaf) pairs and a 128-slot open-addressing set of visited node ids (both in 1 KB blocks
// the driver takes from the thread's arena), and appends to L, as pairs of float4, the leaf segments that lie within the query box
// (clipped to it when they stick out), after an orientation test and a bounding-sphere test of each. Callbacks: the filter's two
// virtual methods (+0x20 for a node, +0x28 for a leaf link), which stay translated. The kernel computes with hl/math/ArmFp.h, so it is
// exact for any value: it never declines once it has started (the driver declines before, on the profiler, the FPCR, a missing
// thread block).
#ifndef HL_MATH_BVHQUERY_H
#define HL_MATH_BVHQUERY_H

#include <array>
#include <cstdint>

#include "hl/math/ArmFp.h"

namespace hl::math {

using V4 = std::array<float, 4>;

struct BvhEnv {
    uint8_t* (*at)(void* user, uint64_t guest);                              // host pointer of guest memory
    void (*store)(void* user, uint64_t guest, const void* p, uint32_t n);    // a store of the native (logged by the replay)
    int (*node_filter)(void* user, uint64_t id, uint64_t rec);               // filter vtable +0x20 (F, P, id, rec): bit 0
    int (*leaf_filter)(void* user, uint64_t id);                             // filter vtable +0x28 (F, P, id): bit 0
    void* user;
};

struct BvhArgs {
    uint64_t sys = 0;       // x0: the physics system
    uint64_t handle = 0;    // x1: the start handle (not -1)
    uint64_t box = 0;       // x2: the query box, lo (4 floats) then hi
    uint64_t out = 0;       // x5: the output list
    uint64_t stack = 0;     // the 1 KB node stack (guest address)
    uint64_t table = 0;     // the 1 KB visited table (guest address)
    uint64_t consts = 0;    // *0x84ca4680: the constants block (+0x50 d, +0x60 q, +0x150 d, +0x250 q)
    bool has_filter = false;
    bool fz = false;
};

struct BvhStats {
    uint32_t flags = 0;     // FPSR bits raised (IXC only from slow paths; the caller ORs IXC itself)
    uint32_t popped = 0, visited = 0, leaves = 0, appended = 0, links = 0, rejected = 0;
    bool grow_hit = false;  // the translation's table growth (never reached: its guard exits first); the kernel stopped there
};

void bvh_query(const BvhEnv& env, const BvhArgs& a, BvhStats& st);

// ---- the leaf's pure pieces, for the test ----
struct BvhFront {   // what the query box gives
    V4 c, lo, hi;
    float r2[2];
};
struct BvhConsts {
    V4 g60, g250;
    float g50[2];
};
struct BvhLeaf {
    V4 A, B, e, d;      // the transformed ends, e = A - B, d = B - A
    float den[2];       // |e|^2 (two lanes of one value)
};
struct BvhXform { V4 m0, m1, m2, m3; };

BvhFront bvh_front(arm::Fpu& f, const V4& lo, const V4& hi, const float g150[2]);
V4 bvh_xform(arm::Fpu& f, const BvhXform& m, const V4& p);                  // m3 + (m2 z + (m0 x + m1 y))
// the orientation and sphere tests of one segment: true when it stays (ends transformed in leaf.A, leaf.B)
bool bvh_leaf_front(arm::Fpu& f, const BvhFront& q, const V4& v7, BvhLeaf& leaf);
// the clip of the segment to the box: 0 outside the box, 1 inside (leaf.A, leaf.B are the ends to append)
int bvh_leaf_clip(arm::Fpu& f, const BvhFront& q, const BvhConsts& k, BvhLeaf& leaf);
uint64_t bvh_hash(uint64_t key);

}   // namespace hl::math

#endif
