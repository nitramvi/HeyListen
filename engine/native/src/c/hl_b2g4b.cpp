// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2g4b.h) over the kernels of NATIVE batch 2, group g4b.
#include "hl/c/hl_b2g4b.h"

#include "hl/math/SkinPair.h"

using namespace hl;

extern "C" int hl_b2g4b_skin_pair(int32_t count, const void* vec, const void* sca, const void* post, const void* out, int fz, const void** result) {
    math::SkinPairArgs a;
    a.count = count;
    a.vec = static_cast<const float*>(vec);
    a.sca = static_cast<const float*>(sca);
    a.post = static_cast<const float*>(post);
    a.out = static_cast<const float*>(out);
    a.fz = fz != 0;
    const float* r = nullptr;
    const int why = math::skin_pair_apply(a, &r);
    if (!why) *result = r;
    return why;
}
