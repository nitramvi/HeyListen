// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2g7.h) over the kernels of NATIVE batch 2, group g7.
#include "hl/c/hl_b2g7.h"

#include <cstddef>
#include <cstring>

#include "hl/math/PoseSync.h"

using namespace hl;

static_assert(sizeof(math::PoseSyncOut) == sizeof(hl_b2g7_out), "the C surface's layout is the kernel's");
static_assert(sizeof(math::PoseFlagEdit) == sizeof(hl_b2g7_flag) && sizeof(math::PoseRowEdit) == sizeof(hl_b2g7_row), "edit layouts");
static_assert(offsetof(math::PoseSyncOut, flag) == offsetof(hl_b2g7_out, flag) && offsetof(math::PoseSyncOut, row) == offsetof(hl_b2g7_out, row) &&
                  offsetof(math::PoseSyncOut, combined) == offsetof(hl_b2g7_out, combined) && offsetof(math::PoseRowEdit, v) == offsetof(hl_b2g7_row, v),
              "field offsets");
static_assert((int)math::kPoseMaxEdits == (int)HL_B2G7_MAX_EDITS, "edit list size");

extern "C" int hl_b2g7_model_space(const void* mem, uint64_t pose, uint32_t index, hl_b2g7_out* out) {
    math::PoseSyncArgs a;
    a.mem = static_cast<const uint8_t*>(mem);
    a.pose = pose;
    a.index = index;
    return math::pose_model_space(a, *reinterpret_cast<math::PoseSyncOut*>(out));
}
