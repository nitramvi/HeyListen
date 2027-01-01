// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the BVH box query (hl/math/BvhQuery.h) and its Arm float layer (hl/math/ArmFp.h) with no game.
//  1. ArmFp: the Arm rules for NaN, infinity, subnormal and FZ against cases written from the Architecture Reference's pseudocode,
//     and random ordinary operands against binary64 references;
//  2. the leaf pieces on hand-made geometry (a segment inside, crossing, missing the box; the orientation and sphere tests);
//  3. the whole traversal on random logical trees laid out in four ways in a fake guest memory (second range, first range, remapped,
//     mixed), against a plain reference traversal on the logical tree (std containers, written from the meaning, not the guest's
//     index arithmetic), with and without a filter, with cross-set links, a small output list and a full visited set.
// The translated code's replay check (HL_REPLAY=81e69500, host/hl_b2g3d.c) proves the unit against the guest.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <vector>

#include "hl/math/ArmFp.h"
#include "hl/math/BvhQuery.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;
using namespace hl::math::arm;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x9e3779b97f4a7c15ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

// ---------------------------------------------------------------- 1. ArmFp
void test_fp_specials() {
    const uint32_t qn = 0x7fc00001u, qn2 = 0x7fc00002u, sn = 0x7f800001u, sn2 = 0x7f800002u, inf = 0x7f800000u, ninf = 0xff800000u;
    {
        Fpu f;
        CHECK(fb(f.add(bf(qn), 1.0f)) == qn && f.flags == 0);
        CHECK(fb(f.add(1.0f, bf(qn))) == qn && f.flags == 0);
        CHECK(fb(f.add(bf(qn), bf(qn2))) == qn);
        f.flags = 0;
        CHECK(fb(f.add(bf(sn), 1.0f)) == (sn | 0x400000u) && f.flags == IOC);
        f.flags = 0;
        CHECK(fb(f.add(bf(qn), bf(sn2))) == (sn2 | 0x400000u) && f.flags == IOC);   // a signalling NaN beats a quiet one
        f.flags = 0;
        CHECK(fb(f.sub(bf(inf), bf(inf))) == kDefaultNaN && f.flags == IOC);
        f.flags = 0;
        CHECK(fb(f.add(bf(inf), bf(ninf))) == kDefaultNaN && f.flags == IOC);
        f.flags = 0;
        CHECK(fb(f.sub(bf(inf), bf(ninf))) == inf && f.flags == 0);
        CHECK(fb(f.mul(0.0f, bf(inf))) == kDefaultNaN && f.flags == IOC);
        f.flags = 0;
        CHECK(fb(f.mul(-2.0f, bf(inf))) == ninf && f.flags == 0);
        CHECK(fb(f.div(0.0f, 0.0f)) == kDefaultNaN && f.flags == IOC);
        f.flags = 0;
        CHECK(fb(f.div(bf(inf), bf(inf))) == kDefaultNaN && f.flags == IOC);
        f.flags = 0;
        CHECK(fb(f.div(1.0f, 0.0f)) == inf && f.flags == DZC);
        f.flags = 0;
        CHECK(fb(f.div(-1.0f, 0.0f)) == ninf && f.flags == DZC);
        f.flags = 0;
        CHECK(fb(f.div(1.0f, -0.0f)) == ninf && f.flags == DZC);
        f.flags = 0;
        CHECK(fb(f.div(1.0f, bf(inf))) == 0u && f.flags == 0);
        CHECK(fb(f.div(-1.0f, bf(inf))) == 0x80000000u);
        CHECK(fb(f.sqrt(-1.0f)) == kDefaultNaN && (f.flags & IOC));
        f.flags = 0;
        CHECK(fb(f.sqrt(-0.0f)) == 0x80000000u && f.flags == 0);
        CHECK(fb(f.sqrt(4.0f)) == fb(2.0f));
        // overflow: the sum of two large numbers
        f.flags = 0;
        CHECK(fb(f.add(3.0e38f, 3.0e38f)) == inf && (f.flags & OFC) && (f.flags & IXC));
        f.flags = 0;
        CHECK(fb(f.sub(3.0e38f, -3.0e38f)) == inf && (f.flags & OFC));
        // not FZ: a subnormal result is the subnormal, UFC only when inexact
        f.flags = 0;
        CHECK(fb(f.mul(bf(0x00800000u), 0.5f)) == 0x00400000u);
        CHECK(!(f.flags & UFC));
        f.flags = 0;
        CHECK(fb(f.mul(1.0e-30f, 1.0e-30f)) == 0u && (f.flags & UFC) && (f.flags & IXC));
    }
    {   // FZ
        Fpu f;
        f.fz = true;
        CHECK(fb(f.add(bf(0x00000001u), 1.0f)) == fb(1.0f) && (f.flags & IDC));
        f.flags = 0;
        CHECK(fb(f.add(bf(0x80000001u), -0.0f)) == 0x80000000u && (f.flags & IDC));   // a flushed operand keeps its sign
        f.flags = 0;
        CHECK(fb(f.mul(bf(0x00800000u), 0.5f)) == 0u && f.flags == UFC);   // tiny result flushed
        f.flags = 0;
        CHECK(fb(f.mul(bf(0x00800000u), -0.5f)) == 0x80000000u && f.flags == UFC);
        f.flags = 0;
        CHECK(fb(f.sub(bf(0x00800001u), bf(0x00800000u))) == 0u && (f.flags & UFC));   // exact tiny difference: flushed
        f.flags = 0;
        CHECK(fb(f.mul(bf(0x00800000u), 1.0f)) == 0x00800000u && f.flags == 0);
        CHECK(!f.ge(bf(0x00000001u), 0.0f) == false);   // flushed to 0: 0 >= 0
        CHECK(f.flags & IDC);
        f.flags = 0;
        CHECK(!f.lt_zero(bf(0x80000001u)));   // -subnormal flushed to -0: not less than zero
        CHECK(f.flags == IDC);
    }
    {   // min / max
        Fpu f;
        CHECK(fb(f.min(0.0f, -0.0f)) == 0x80000000u && fb(f.min(-0.0f, 0.0f)) == 0x80000000u);
        CHECK(fb(f.max(0.0f, -0.0f)) == 0u && fb(f.max(-0.0f, 0.0f)) == 0u);
        CHECK(fb(f.min(1.0f, 2.0f)) == fb(1.0f) && fb(f.max(1.0f, 2.0f)) == fb(2.0f));
        CHECK(fb(f.min(bf(qn), 1.0f)) == qn && fb(f.max(1.0f, bf(qn))) == qn && f.flags == 0);
        CHECK(fb(f.min(bf(qn), bf(qn2))) == qn);
        f.flags = 0;
        CHECK(fb(f.minnm(bf(qn), 1.0f)) == fb(1.0f) && fb(f.minnm(1.0f, bf(qn))) == fb(1.0f) && f.flags == 0);
        CHECK(fb(f.minnm(bf(qn), bf(qn2))) == qn);
        CHECK(fb(f.minnm(bf(qn), bf(sn))) == (sn | 0x400000u) && f.flags == IOC);
        f.flags = 0;
        CHECK(fb(f.min(bf(sn), 1.0f)) == (sn | 0x400000u) && f.flags == IOC);
        f.flags = 0;
        CHECK(fb(f.minnm(bf(inf), 1.0f)) == fb(1.0f));
        CHECK(fb(f.max(bf(ninf), -5.0f)) == fb(-5.0f));
        // FCMGE: any NaN is false and signals; FCMP only a signalling NaN
        CHECK(!f.ge(bf(qn), 1.0f) && f.flags == IOC);
        f.flags = 0;
        CHECK(f.ge(1.0f, 1.0f) && f.ge(2.0f, 1.0f) && !f.ge(1.0f, 2.0f) && f.flags == 0);
        CHECK(f.ge(bf(inf), 1.0f) && f.ge(-1.0f, bf(ninf)));
        CHECK(!f.lt_zero(bf(qn)) && f.flags == 0);
        CHECK(!f.lt_zero(bf(sn)) && f.flags == IOC);
        f.flags = 0;
        CHECK(f.lt_zero(-1.0f) && !f.lt_zero(1.0f) && !f.lt_zero(-0.0f) && f.lt_zero(bf(ninf)));
    }
}

void test_fp_random() {
    for (int i = 0; i < 200000; i++) {
        Fpu f;
        const float a = frnd(-1000.0f, 1000.0f) * (rnd() & 1 ? 1.0f : 1e-3f), b = frnd(-1000.0f, 1000.0f) * (rnd() & 1 ? 1.0f : 1e3f);
        if (a == 0.0f || b == 0.0f) continue;
        CHECK(fb(f.mul(a, b)) == fb((float)((double)a * (double)b)));
        CHECK(fb(f.add(a, b)) == fb((float)((double)a + (double)b)));
        CHECK(fb(f.sub(a, b)) == fb((float)((double)a - (double)b)));
        CHECK(fb(f.div(a, b)) == fb((float)((double)a / (double)b)));
        if (a > 0) CHECK(fb(f.sqrt(a)) == fb((float)std::sqrt((double)a)));
        CHECK(f.flags == 0 || f.flags == IXC);
        CHECK(f.ge(a, b) == (a >= b));
        CHECK(fb(f.min(a, b)) == fb(a < b ? a : b));
        CHECK(fb(f.max(a, b)) == fb(a > b ? a : b));
    }
}

// ---------------------------------------------------------------- 2. the leaf pieces
BvhConsts consts() { return BvhConsts{V4{1, 1, 1, 1}, V4{1e30f, 1e30f, 1e30f, 1e30f}, {0.0f, 0.0f}}; }
const float kHalf[2] = {0.5f, 0.5f};

void test_leaf() {
    Fpu f;
    const BvhFront q = bvh_front(f, V4{-1, -1, -1, 0}, V4{1, 1, 1, 0}, kHalf);
    CHECK(q.c[0] == 0 && q.c[1] == 0 && q.c[2] == 0);
    CHECK(q.r2[0] == 3.0f);   // (1^2 + 1^2) + 1^2 of the half extents
    const V4 v7 = {0, 0, 0, 0};
    // v7 = 0: the orientation product is 0, not below zero: every segment stays this test
    {
        BvhLeaf L;
        L.A = V4{-0.5f, 0, 0, 0};
        L.B = V4{0.5f, 0, 0, 0};
        CHECK(bvh_leaf_front(f, q, v7, L));
        CHECK(bvh_leaf_clip(f, q, consts(), L) == 1);
        CHECK(L.A[0] == -0.5f && L.B[0] == 0.5f);   // inside: untouched
    }
    {   // one end out along +x: clipped to the face x = 1
        BvhLeaf L;
        L.A = V4{0, 0.25f, 0.25f, 0};
        L.B = V4{3, 0.25f, 0.25f, 0};
        CHECK(bvh_leaf_front(f, q, v7, L));
        CHECK(bvh_leaf_clip(f, q, consts(), L) == 1);
        CHECK(std::fabs(L.B[0] - 1.0f) < 1e-6f && L.B[1] == 0.25f && L.B[2] == 0.25f);
        CHECK(L.A[0] == 0.0f);
    }
    {   // both ends out, crossing: both clipped
        BvhLeaf L;
        L.A = V4{-3, 0.5f, 0, 0};
        L.B = V4{3, 0.5f, 0, 0};
        CHECK(bvh_leaf_front(f, q, v7, L));
        CHECK(bvh_leaf_clip(f, q, consts(), L) == 1);
        CHECK(std::fabs(L.A[0] + 1.0f) < 1e-6f && std::fabs(L.B[0] - 1.0f) < 1e-6f);
    }
    {   // within the sphere but missing the box: the clip rejects it
        BvhLeaf L;
        L.A = V4{1.2f, 0.5f, 0, 0};
        L.B = V4{1.2f, 1.0f, 0, 0};
        const bool near = bvh_leaf_front(f, q, v7, L);
        CHECK(near);
        CHECK(bvh_leaf_clip(f, q, consts(), L) == 0);
    }
    {   // far from the sphere
        BvhLeaf L;
        L.A = V4{10, 10, 10, 0};
        L.B = V4{11, 10, 10, 0};
        CHECK(!bvh_leaf_front(f, q, v7, L));
    }
    {   // the orientation test: v7 = (0, 0, 1, 0) against a z = cross(a, d) of one sign
        BvhLeaf L;
        L.A = V4{0.5f, 0, 0, 0};   // a = A - c = (0.5, 0, 0)
        L.B = V4{0.5f, 0.5f, 0, 0};   // d = (0, 0.5, 0): a x d = (0, 0, 0.25)
        const V4 up = {0, 0, 1, 0}, down = {0, 0, -1, 0};
        BvhLeaf L1 = L, L2 = L;
        CHECK(bvh_leaf_front(f, q, up, L1));
        CHECK(!bvh_leaf_front(f, q, down, L2));
    }
    // the transform: m3 + (m2 z + (m0 x + m1 y)) of a general matrix against the same expression
    for (int i = 0; i < 1000; i++) {
        BvhXform m;
        for (int k = 0; k < 4; k++) m.m0[k] = frnd(-2, 2), m.m1[k] = frnd(-2, 2), m.m2[k] = frnd(-2, 2), m.m3[k] = frnd(-2, 2);
        const V4 p = {frnd(-5, 5), frnd(-5, 5), frnd(-5, 5), 1};
        const V4 r = bvh_xform(f, m, p);
        for (int k = 0; k < 4; k++) {
            const float t0 = m.m0[k] * p[0], t1 = m.m1[k] * p[1], t2 = m.m2[k] * p[2];
            CHECK(fb(r[k]) == fb(m.m3[k] + (t2 + (t0 + t1))));
        }
    }
    // special values do not crash and raise what Arm raises: an infinite extent box (FLT_MAX corners) overflows to infinity
    {
        Fpu g;
        const BvhFront w = bvh_front(g, V4{-3.4e38f, -3.4e38f, -3.4e38f, 0}, V4{3.4e38f, 3.4e38f, 3.4e38f, 0}, kHalf);
        CHECK(g.flags & OFC);
        CHECK(std::isinf(w.r2[0]));
    }
}

// ---------------------------------------------------------------- 3. the traversal on logical trees
struct LLeaf { V4 p0, p1; int twin = -1, next = -1, nextset = -1; bool nolink = false; };
struct LNode { int first = 0, count = 0; };
struct LSet { BvhXform m; V4 v7; std::vector<LNode> nodes; std::vector<LLeaf> leaves; };
struct Tree { std::vector<LSet> sets; };

struct Image {
    std::vector<uint8_t> mem = std::vector<uint8_t>(1 << 21);
    static constexpr uint64_t base = 0x80100000ull;
    uint64_t top = 0x100;
    uint64_t alloc(size_t n) { top = (top + 15) & ~15ull; const uint64_t a = top; top += n; CHECK(top < mem.size()); return base + a; }
    uint8_t* at(uint64_t g) { CHECK(g >= base && g - base < mem.size()); return &mem[g - base]; }
    template <class T> void put(uint64_t g, T v) { std::memcpy(at(g), &v, sizeof v); }
    template <class T> T get(uint64_t g) { T v; std::memcpy(&v, at(g), sizeof v); return v; }
};

enum Layout { SECOND, FIRST, REMAP, MIXED };

// the guest's structures for one set under a layout: the logical node i at a memory position, leaf l at a memory position, point k placed
struct Placed { uint64_t S; };
Placed place_set(Image& im, const LSet& s, int setno, Layout lay) {
    const int nn = (int)s.nodes.size(), nl = (int)s.leaves.size(), npt = 2 * nl;
    const uint64_t S = im.alloc(0x120), T = im.alloc(0x200);
    im.put<uint64_t>(S + 0x20, T);
    im.put(S + 0x60, s.m.m0), im.put(S + 0x70, s.m.m1), im.put(S + 0x80, s.m.m2), im.put(S + 0x90, s.m.m3);
    im.put(S + 0xc0, s.v7);
    im.put<int32_t>(T + 0x180, setno);
    // the three cut points (a node / leaf / point with an index below the cut is in the first range)
    int32_t n20 = 0, n30 = 0, n40 = 0;
    if (lay == FIRST || lay == REMAP) n20 = 0x10000, n30 = 0x10000, n40 = 0x10000;
    if (lay == MIXED) n20 = nn / 2, n30 = nl / 2, n40 = npt / 2;
    im.put<int32_t>(T + 0x20, n20), im.put<int32_t>(T + 0x30, n30), im.put<int32_t>(T + 0x40, n40);
    // points
    const int firstPts = std::min(n40, npt);
    const uint64_t PA = im.alloc(16 * (firstPts + 1)), PB = im.alloc(16 * (npt - firstPts + 1));
    im.put<uint64_t>(T + 0x38, PA), im.put<uint64_t>(T + 0xf0, PB);
    for (int l = 0; l < nl; l++)
        for (int e = 0; e < 2; e++) {
            const int k = 2 * l + e;
            im.put(k < n40 ? PA + 16ull * k : PB + 16ull * (k - n40), e ? s.leaves[l].p1 : s.leaves[l].p0);
        }
    // leaves: memory position of logical leaf l
    std::vector<int> lpos(nl), npos(nn);
    for (int l = 0; l < nl; l++) lpos[l] = l;
    for (int i = 0; i < nn; i++) npos[i] = i;
    const bool remap = lay == REMAP;
    if (remap) {
        for (int l = 0; l < nl; l++) lpos[l] = nl - 1 - l;
        for (int i = 0; i < nn; i++) npos[i] = nn - 1 - i;
    }
    const uint64_t NA = im.alloc(12 * (nn + 1)), NB = im.alloc(12 * (nn + 1)), NC = im.alloc(12 * (nn + 1));   // node arrays: +0xb0 (first range), +0xd0 (second), +0x18 (remap miss)
    const uint64_t LA = im.alloc(24 * (nl + 1)), LB = im.alloc(24 * (nl + 1)), LC = im.alloc(24 * (nl + 1));   // leaf arrays: +0xc0, +0xe0, +0x28
    im.put<uint64_t>(T + 0xb0, NA), im.put<uint64_t>(T + 0xd0, NB), im.put<uint64_t>(T + 0x18, NC);
    im.put<uint64_t>(T + 0xc0, LA), im.put<uint64_t>(T + 0xe0, LB), im.put<uint64_t>(T + 0x28, LC);
    uint64_t remapN = 0, remapL = 0;
    if (remap) {
        remapN = im.alloc(4 * (nn + 1)), remapL = im.alloc(4 * (nl + 1));
        im.put<int32_t>(T + 0x98, nn), im.put<uint64_t>(T + 0x90, remapN);
        im.put<int32_t>(T + 0x78, nl), im.put<uint64_t>(T + 0x70, remapL);
        // an index the remap table does not know (-1) is found raw in the other arrays: odd ones
        for (int i = 0; i < nn; i++) im.put<int32_t>(remapN + 4ull * i, (i & 3) == 3 ? -1 : npos[i]);
        for (int l = 0; l < nl; l++) im.put<int32_t>(remapL + 4ull * l, (l & 3) == 3 ? -1 : lpos[l]);
    }
    for (int i = 0; i < nn; i++) {
        uint64_t rec;
        if (remap) rec = (i & 3) == 3 ? NC + 12ull * i : NA + 12ull * npos[i];
        else rec = i < n20 ? NA + 12ull * i : NB + 12ull * (i - n20);
        im.put<int32_t>(rec, s.nodes[i].first);
        im.put<int16_t>(rec + 8, (int16_t)s.nodes[i].count);
    }
    for (int l = 0; l < nl; l++) {
        const LLeaf& lf = s.leaves[l];
        uint64_t rec;
        if (remap) rec = (l & 3) == 3 ? LC + 24ull * l : LA + 24ull * lpos[l];
        else rec = l < n30 ? LA + 24ull * l : LB + 24ull * (l - n30);
        im.put<int32_t>(rec, 2 * l), im.put<int32_t>(rec + 4, 2 * l + 1);
        im.put<int32_t>(rec + 8, lf.nextset);
        im.put<int32_t>(rec + 0xc, lf.twin);
        im.put<int32_t>(rec + 0x10, lf.next);
        im.put<uint8_t>(rec + 0x14, lf.nolink ? 0x20 : 0);
    }
    return {S};
}

struct Filter {
    bool on = false;
    std::set<uint64_t> deny_node, deny_leaf;
};

struct Run {
    Image* im;
    const Filter* flt;
    std::vector<std::pair<uint64_t, uint32_t>> stores;
    std::map<uint64_t, uint64_t> nodeid_of_rec;   // (unused) kept for debugging
    uint64_t node_calls = 0, leaf_calls = 0;
};
uint8_t* r_at(void* u, uint64_t g) { return static_cast<Run*>(u)->im->at(g); }
void r_store(void* u, uint64_t g, const void* p, uint32_t n) {
    Run* r = static_cast<Run*>(u);
    std::memcpy(r->im->at(g), p, n);
    r->stores.push_back({g, n});
}
int r_node(void* u, uint64_t id, uint64_t) { Run* r = static_cast<Run*>(u); r->node_calls++; return r->flt->deny_node.count(id) ? 0 : 1; }
int r_leaf(void* u, uint64_t id) { Run* r = static_cast<Run*>(u); r->leaf_calls++; return r->flt->deny_leaf.count(id) ? 0 : 1; }

// the reference: the traversal on the logical tree, written from its meaning
std::vector<V4> reference(const Tree& t, uint64_t h, const V4& lo, const V4& hi, const V4& v7, const Filter& flt, const BvhConsts& K, size_t cap, uint32_t& flags) {
    Fpu f;
    const BvhFront Q = bvh_front(f, lo, hi, kHalf);
    std::vector<V4> out;
    std::vector<std::pair<uint64_t, uint64_t>> stack = {{h, ~0ull}};
    std::set<uint64_t> seen;
    const auto seg = [&](const LSet& s, int l, BvhLeaf& L) {
        L.A = bvh_xform(f, s.m, s.leaves[l].p0);
        L.B = bvh_xform(f, s.m, s.leaves[l].p1);
    };
    while (!stack.empty()) {
        const auto [id, aux] = stack.back();
        stack.pop_back();
        if (seen.count(id)) continue;
        if (seen.size() * 2 >= 128) break;
        const int setno = (int)(id >> 31), ni = (int)(id & 0x7fffffff);
        const LSet& s = t.sets[setno];
        if (flt.on && flt.deny_node.count(id)) {
            if (aux == ~0ull) continue;
            const LSet& s2 = t.sets[aux >> 31];
            BvhLeaf L;
            seg(s2, (int)(aux & 0x7fffffff), L);
            out.push_back(L.A), out.push_back(L.B);
            if (out.size() == cap) break;
            continue;
        }
        seen.insert(id);
        const LNode& nd = s.nodes[ni];
        bool full = false;
        for (int j = 0; j < nd.count && !full; j++) {
            const int l = nd.first + j;
            const LLeaf& lf = s.leaves[l];
            const uint64_t lid = ((uint64_t)setno << 31) | (uint64_t)l;
            const int twinset = lf.nextset == -1 ? setno : lf.nextset;
            if (aux != ~0ull && lf.twin != -1 && (((uint64_t)twinset << 31) | (uint64_t)lf.twin) == aux) continue;
            BvhLeaf L;
            seg(s, l, L);
            if (!bvh_leaf_front(f, Q, v7, L)) continue;
            const bool has_link = !lf.nolink && lf.twin != -1;
            const bool follow = has_link && (!flt.on || !flt.deny_leaf.count(lid));
            if (follow) {
                if (stack.size() <= 0x3f) stack.push_back({((uint64_t)twinset << 31) | (uint64_t)lf.next, lid});
            } else if (bvh_leaf_clip(f, Q, K, L)) {
                out.push_back(L.A), out.push_back(L.B);
                if (out.size() == cap) full = true;
            }
        }
        if (full) break;
    }
    flags = f.flags;
    return out;
}

Tree random_tree(int nsets) {
    Tree t;
    t.sets.resize(nsets);
    for (int si = 0; si < nsets; si++) {
        LSet& s = t.sets[si];
        const bool axis = rnd() % 3 == 0;
        for (int k = 0; k < 4; k++) {
            s.m.m0[k] = k == 0 ? 1.0f : axis ? 0.0f : frnd(-0.4f, 0.4f);
            s.m.m1[k] = k == 1 ? 1.0f : axis ? 0.0f : frnd(-0.4f, 0.4f);
            s.m.m2[k] = k == 2 ? 1.0f : axis ? 0.0f : frnd(-0.4f, 0.4f);
            s.m.m3[k] = k == 3 ? 0.0f : frnd(-1, 1);
        }
        s.v7 = V4{frnd(-1, 1), frnd(-1, 1), frnd(-1, 1), 0};
        const int nn = 1 + (int)(rnd() % 14);
        int leaf = 0;
        for (int i = 0; i < nn; i++) {
            LNode n;
            n.first = leaf;
            n.count = 1 + (int)(rnd() % 3);
            leaf += n.count;
            s.nodes.push_back(n);
        }
        s.leaves.resize(leaf);
        for (LLeaf& lf : s.leaves) {
            lf.p0 = V4{frnd(-4, 4), frnd(-4, 4), frnd(-4, 4), 1};
            lf.p1 = rnd() % 3 ? V4{frnd(-4, 4), frnd(-4, 4), frnd(-4, 4), 1} : lf.p0;
            if (rnd() % 3 == 0) lf.p1[1] = lf.p0[1];   // axis-aligned lanes: zero direction components
            if (rnd() % 4 == 0) lf.p1[2] = lf.p0[2];
        }
    }
    // symmetric links between leaves (possibly of different sets)
    const int links = 2 + (int)(rnd() % 10);
    for (int k = 0; k < links; k++) {
        const int sa = (int)(rnd() % nsets), sb = (int)(rnd() % nsets);
        LSet &A = t.sets[sa], &B = t.sets[sb];
        const int la = (int)(rnd() % A.leaves.size()), lb = (int)(rnd() % B.leaves.size());
        if (&A == &B && la == lb) continue;
        LLeaf &a = A.leaves[la], &b = B.leaves[lb];
        if (a.twin != -1 || b.twin != -1) continue;
        // node of each leaf
        int na = -1, nb = -1;
        for (size_t i = 0; i < A.nodes.size(); i++) if (la >= A.nodes[i].first && la < A.nodes[i].first + A.nodes[i].count) na = (int)i;
        for (size_t i = 0; i < B.nodes.size(); i++) if (lb >= B.nodes[i].first && lb < B.nodes[i].first + B.nodes[i].count) nb = (int)i;
        // a leaf links to the node holding its twin
        a.twin = lb, a.next = nb, a.nextset = sb == sa ? -1 : sb;
        b.twin = la, b.next = na, b.nextset = sa == sb ? -1 : sa;
        if (rnd() % 8 == 0) a.nolink = true;
    }
    return t;
}

void test_traversal() {
    uint64_t compared = 0, nonempty = 0, with_links = 0, full_runs = 0, flagged = 0;
    for (int it = 0; it < 6000; it++) {
        const int nsets = 1 + (int)(rnd() % 3);
        const Tree t = random_tree(nsets);
        const Layout lay = (Layout)(it % 4);
        Image im;
        std::vector<Placed> pl;
        const uint64_t P = im.alloc(0x100), arr = im.alloc(0x120ull * nsets), consts_g = im.alloc(0x300);
        im.put<uint64_t>(P + 0x40, arr);
        for (int si = 0; si < nsets; si++) {
            const Placed p = place_set(im, t.sets[si], si, lay);
            im.put<uint64_t>(arr + 0x120ull * si, p.S);
        }
        // the constants block
        const BvhConsts K = consts();
        im.put(consts_g + 0x60, K.g60), im.put(consts_g + 0x250, K.g250);
        im.put(consts_g + 0x50, K.g50[0]), im.put(consts_g + 0x54, K.g50[1]);
        im.put(consts_g + 0x150, 0.5f), im.put(consts_g + 0x154, 0.5f);
        // the query box
        const float r = frnd(0.5f, 6.0f);
        const V4 c = {frnd(-3, 3), frnd(-3, 3), frnd(-3, 3), 0};
        const V4 lo = {c[0] - r, c[1] - r * frnd(0.3f, 1), c[2] - r, 0}, hi = {c[0] + r, c[1] + r * frnd(0.3f, 1), c[2] + r, 0};
        const uint64_t box = im.alloc(32);
        im.put(box, lo), im.put(box + 16, hi);
        const size_t cap = rnd() % 5 == 0 ? 2 + 2 * (rnd() % 4) : 4096;
        const uint64_t list = im.alloc(16), data = im.alloc(16 * (cap + 4));
        im.put<uint64_t>(list, data), im.put<int32_t>(list + 8, 0), im.put<uint32_t>(list + 12, (uint32_t)cap | 0x80000000u);
        const uint64_t stack = im.alloc(0x400), table = im.alloc(0x400);
        Filter flt;
        flt.on = rnd() % 2;
        if (flt.on) {
            for (int si = 0; si < nsets; si++) {
                for (size_t i = 0; i < t.sets[si].nodes.size(); i++) if (rnd() % 5 == 0) flt.deny_node.insert(((uint64_t)si << 31) | i);
                for (size_t l = 0; l < t.sets[si].leaves.size(); l++) if (rnd() % 3 == 0) flt.deny_leaf.insert(((uint64_t)si << 31) | l);
            }
        }
        const int rs = (int)(rnd() % nsets), rn = (int)(rnd() % t.sets[rs].nodes.size());
        const uint64_t h = ((uint64_t)rs << 31) | (uint64_t)rn;

        Run run{&im, &flt, {}, {}, 0, 0};
        BvhEnv env{r_at, r_store, r_node, r_leaf, &run};
        BvhArgs a;
        a.sys = P, a.handle = h, a.box = box, a.out = list, a.stack = stack, a.table = table, a.consts = consts_g, a.has_filter = flt.on, a.fz = false;
        BvhStats st;
        bvh_query(env, a, st);

        uint32_t rflags;
        const std::vector<V4> ref = reference(t, h, lo, hi, t.sets[rs].v7, flt, K, cap, rflags);
        const int32_t count = im.get<int32_t>(list + 8);
        CHECK((size_t)count == ref.size());
        for (size_t k = 0; k < ref.size(); k++) {
            V4 got;
            std::memcpy(got.data(), im.at(data + 16 * k), 16);
            CHECK(std::memcmp(got.data(), ref[k].data(), 16) == 0);
        }
        CHECK(st.flags == rflags);
        // every store of the kernel is inside the table, the stack or the output list
        for (const auto& s : run.stores) {
            const bool ok = (s.first >= table && s.first + s.second <= table + 0x400) || (s.first >= stack && s.first + s.second <= stack + 0x400) ||
                            (s.first >= data && s.first + s.second <= data + 16 * (cap + 4)) || s.first == list + 8;
            CHECK(ok);
        }
        compared++;
        nonempty += !ref.empty();
        with_links += st.links > 0;
        full_runs += ref.size() == cap;
        flagged += st.flags != 0;
    }
    std::printf("traversal: %llu trees compared, %llu with output, %llu followed links, %llu filled the list, %llu raised flags\n", (unsigned long long)compared,
                (unsigned long long)nonempty, (unsigned long long)with_links, (unsigned long long)full_runs, (unsigned long long)flagged);
    CHECK(nonempty > compared / 4);
    CHECK(with_links > compared / 20);
    CHECK(full_runs > 20);
}

// the hash is the guest's: a few values worked out by hand from the instruction sequence
void test_hash() {
    // key 0: w11 = rev(0) = 0; w12 = 0x9e3779b1; w11 = w12 + (0 >> 2) = 0x9e3779b1; + (0 << 6) + 8; ^ 0
    CHECK(bvh_hash(0) == 0x9e3779b9u);
    // key 1: lo * k = 0x9e3779b1, rev = 0xb179379e: w12 = k + 0xb179379e = 0x4fb0b14f; w11 = w12 + (0xb179379e >> 2) = 0x4fb0b14f + 0x2c5ecde7;
    const uint32_t a = 0xb179379eu;
    const uint32_t expect = (0x9e3779b1u + a) + (a >> 2) + 8;
    CHECK(bvh_hash(1) == expect);
    // the high word: key 1 << 32: b = rev(0x9e3779b1) = 0xb179379e; w = (k + 0) + 0 + (b << 6) + 8 ^ b
    const uint32_t b = 0xb179379eu;
    CHECK(bvh_hash(1ull << 32) == ((0x9e3779b1u + (b << 6) + 8) ^ b));
}

}   // namespace

int main() {
    test_fp_specials();
    test_fp_random();
    test_leaf();
    test_hash();
    test_traversal();
    std::puts("bvhquery_test: ok");
    return 0;
}
