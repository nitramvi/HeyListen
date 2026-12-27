// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the baked-box path of the model bounds function (hl/math/MeshBounds.h). The guest's order of
// operations is kept: every widening is a strict compare (a value equal to the current bound, a zero of the other sign, or a
// NaN never replaces it), and the multi-bone union also folds each bone box's minimum into the maximum and its maximum into the
// minimum (the guest widens both bounds with both corners, minimum corner first). Nothing is written until the answer is final.
#include "hl/math/MeshBounds.h"

#include <cstring>

#include "hl/math/Bounds.h"
#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

constexpr float kMax = 3.40282347e+38f;   // FLT_MAX (0x7f7fffff)

template <class T>
inline T rd(const MeshBoundsEnv& e, uint64_t a) {
    T v;
    std::memcpy(&v, e.at(e.user, a), sizeof v);
    return v;
}

struct Local {
    float min[3], max[3];
    void reset() {
        for (int k = 0; k < 3; k++) min[k] = kMax, max[k] = -kMax;
    }
};

// 0x80ba6d80 for the box at `box` under the matrix at `mat`, native or (when the kernel declines it) translated.
bool affine(const MeshBoundsEnv& e, uint64_t box, uint64_t mat, Box& out) {
    float ce[6], m[4][4];
    std::memcpy(ce, e.at(e.user, box), sizeof ce);
    std::memcpy(m, e.at(e.user, mat), sizeof m);
    if (affine_box(ce, m, out)) return true;
    float raw[8];
    if (!e.affine_slow || !e.affine_slow(e.user, box, mat, raw)) return false;
    std::memcpy(out.min, raw, 16);
    std::memcpy(out.max, raw + 4, 16);
    return true;
}

}   // namespace

int mesh_bounds(const MeshBoundsEnv& env, uint64_t model, uint32_t flags, float out[6]) {
    const uint64_t vt = rd<uint64_t>(env, model);
    const unsigned meshes = rd<uint16_t>(env, model + 0x24);
    Local acc;
    acc.reset();
    Guard g;
    for (unsigned i = 0; i < meshes; i++) {
        if (rd<uint64_t>(env, vt + 0x1f8) != env.default_mesh_getter) return MB_VIRTUAL;
        const unsigned mesh_no = rd<uint16_t>(env, rd<uint64_t>(env, model + 0x30) + 2ull * i);
        const uint64_t mesh = rd<uint64_t>(env, rd<uint64_t>(env, model + 0x158) + 8ull * mesh_no);
        const unsigned rec_no = rd<uint16_t>(env, mesh + 0x18);
        if (rd<uint64_t>(env, vt + 0x2f8) != env.default_bounds_fn) return MB_VIRTUAL;
        const uint64_t mats_obj = rd<uint64_t>(env, model + 0xf8), recs = rd<uint64_t>(env, model + 0x100);
        const uint64_t geo = rd<uint64_t>(env, recs + 0x70ull * rec_no);
        if ((flags & 1) && !(rd<uint32_t>(env, geo + 4) & 0x10)) return MB_VERTEX_PATH;
        const uint64_t box_base = rd<uint64_t>(env, geo + 0x38);
        uint64_t box = box_base;
        if (rd<uint8_t>(env, geo + 0x5b)) box += 0x18ull * rd<uint16_t>(env, rd<uint64_t>(env, geo + 0x18) + 0x34);
        const uint64_t mats = rd<uint64_t>(env, mats_obj + 0x20);

        Local loc;
        loc.reset();
        if (!rd<uint8_t>(env, geo + 0x5a)) {
            // one box under one matrix: the local box is the answer as it is
            Box b;
            if (!affine(env, box, mats + 64ull * rd<uint16_t>(env, geo + 0x54), b)) return MB_SLOW_FAILED;
            for (int k = 0; k < 3; k++) {
                if (!ordinary(b.min[k]) || !ordinary(b.max[k])) return MB_VALUE;
                loc.min[k] = b.min[k], loc.max[k] = b.max[k];
            }
        } else {
            const unsigned bones = rd<uint16_t>(env, geo + 0x58);
            const uint64_t list = rd<uint64_t>(env, geo + 0x20);
            for (unsigned k = 0; k < bones; k++) {
                Box b;
                if (!affine(env, box, mats + 64ull * rd<uint16_t>(env, list + 2ull * k), b)) return MB_SLOW_FAILED;
                for (int l = 0; l < 3; l++)
                    if (!ordinary(b.min[l]) || !ordinary(b.max[l])) return MB_VALUE;
                // the new minimum corner, then the new maximum corner, each into both bounds
                for (int c = 0; c < 2; c++) {
                    const float* v = c ? b.max : b.min;
                    for (int l = 0; l < 3; l++) {
                        if (loc.min[l] > v[l]) loc.min[l] = v[l];
                        if (loc.max[l] < v[l]) loc.max[l] = v[l];
                    }
                }
            }
        }
        if (rd<uint16_t>(env, model + 0x2fc) & 0x100) {
            const float o[3] = {g.in(rd<float>(env, model + 0x2d0)), g.in(rd<float>(env, model + 0x2d4)),
                                g.in(rd<float>(env, model + 0x2d8))};
            for (int l = 0; l < 3; l++) {
                loc.min[l] = g.add(loc.min[l], o[l]);
                loc.max[l] = g.add(loc.max[l], o[l]);
            }
            if (!g.ok) return MB_VALUE;
        }
        for (int l = 0; l < 3; l++) {
            if (acc.min[l] > loc.min[l]) acc.min[l] = loc.min[l];
            if (acc.max[l] < loc.max[l]) acc.max[l] = loc.max[l];
        }
    }
    std::memcpy(out, acc.min, 12);
    std::memcpy(out + 3, acc.max, 12);
    return MB_OK;
}

}   // namespace hl::math
