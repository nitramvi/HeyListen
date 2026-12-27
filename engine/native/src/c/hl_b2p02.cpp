// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p02.h) over hl/math/SmallKernels.h.
#include "hl/c/hl_b2p02.h"

#include "hl/math/SmallKernels.h"

using namespace hl::math;

extern "C" int hl_b2p02_box_within(const void* a, const void* b, float eps, int* within) {
    return box_within(static_cast<const uint8_t*>(a), static_cast<const uint8_t*>(b), eps, within);
}
extern "C" int hl_b2p02_transpose(const void* m, const void* t, float out[12]) {
    return transpose_rows(static_cast<const uint8_t*>(m), static_cast<const uint8_t*>(t), out);
}
extern "C" int hl_b2p02_size(int has_flag, uint32_t sel, int has_cfg, int32_t mode, const void* v, float scale, uint32_t* bits) {
    const SizeSel s{has_flag != 0, sel, has_cfg != 0, mode};
    return size_by_mode(s, static_cast<const uint8_t*>(v), scale, bits);
}
extern "C" int64_t hl_b2p02_table_index(uint32_t count, uint32_t stride, uint32_t row, uint64_t sel6) {
    return table_index(count, stride, row, sel6);
}
extern "C" uint32_t hl_b2p02_table_post(uint32_t bits, uint32_t row, int replace, uint32_t fallback_bits) {
    return table_post(bits, row, replace != 0, fallback_bits);
}
