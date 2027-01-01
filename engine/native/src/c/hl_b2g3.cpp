// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// The C surface of the NATIVE batch 2 group g3 kernels (hl/c/hl_b2g3.h).
#include "hl/c/hl_b2g3.h"

#include "hl/math/MeshBounds.h"

namespace {
const uint8_t* fwd_at(void* u, uint64_t a) {
    const auto* c = static_cast<const hl_b2g3_mb_env*>(u);
    return c->at(c->user, a);
}
bool fwd_slow(void* u, uint64_t box, uint64_t mat, float out[8]) {
    const auto* c = static_cast<const hl_b2g3_mb_env*>(u);
    return c->affine_slow(c->user, box, mat, out) != 0;
}
}   // namespace

extern "C" int hl_b2g3_mesh_bounds(const hl_b2g3_mb_env* env, uint64_t model, uint32_t flags, float out[6]) {
    hl::math::MeshBoundsEnv e;
    e.at = fwd_at;
    e.affine_slow = env->affine_slow ? fwd_slow : nullptr;
    e.user = const_cast<hl_b2g3_mb_env*>(env);
    e.default_mesh_getter = env->default_mesh_getter;
    e.default_bounds_fn = env->default_bounds_fn;
    return hl::math::mesh_bounds(e, model, flags, out);
}
