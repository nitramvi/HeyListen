// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2g13.h) over the kernels of NATIVE batch 2, group g13.
#include "hl/c/hl_b2g13.h"

#include "hl/math/PoseRebuild.h"

using namespace hl;

extern "C" int hl_b2g13_pose_rebuild(const hl_b2g13_env* e, uint64_t obj, uint32_t flag, const uint64_t defaults[4]) {
    math::PoseRebuildEnv k;
    k.mem = e->mem;
    k.ok = e->ok;
    k.store = e->store;
    k.call = e->call;
    k.user = e->user;
    return math::pose_rebuild(k, obj, flag, defaults);
}
