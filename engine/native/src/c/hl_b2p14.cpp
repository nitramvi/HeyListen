// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p14.h) over hl/math/RangeKernels.h.
#include "hl/c/hl_b2p14.h"

#include "hl/math/RangeKernels.h"

extern "C" int hl_b2p14_cursor(const uint8_t* keys, uint32_t n, float key, const HlB2P14Cursor* in, HlB2P14Cursor* out) {
    return hl::math::cursor_locate(keys, n, key, *in, *out);
}

extern "C" int hl_b2p14_range(const HlB2P14Mem* mem, const HlB2P14Param* p, uint64_t items, int32_t count, int32_t stride, int32_t cap,
                              HlB2P14Out* out) {
    return hl::math::range_select(*mem, *p, items, count, stride, cap, *out);
}
