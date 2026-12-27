// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p31.h) over hl/math/CurveKernels.h. It decodes the table bytes the host hands over.
#include "hl/c/hl_b2p31.h"

#include "hl/math/BoneRows.h"
#include "hl/math/BoxRuns.h"
#include "hl/math/CurveKernels.h"

namespace {

// one component of an entry: 16-bit little-endian when wide, else one byte
uint32_t component(const uint8_t* p, int wide) {
    return wide ? (uint32_t)p[0] | ((uint32_t)p[1] << 8) : (uint32_t)p[0];
}

}  // namespace

extern "C" int hl_b2p31_curve(const HlB2P31In* in, HlB2P31Out* out) {
    hl::math::CurveInput k;
    k.key = in->key;
    k.cursor.lo = in->lo;
    k.cursor.hi = in->hi;
    k.cursor.index = in->index;
    k.cursor.armed = in->armed;
    for (int i = 0; i < 4; i++) k.cursor.coef[i] = in->coef[i];
    k.table.a = in->a;
    k.table.b = in->b;
    k.table.c0 = in->c0;
    k.table.c1 = in->c1;
    k.table.n = in->n;
    // the entries: only when the kernel can read them (not armed, index in the table); the second entry only when a segment is computed
    if (!in->armed && in->n >= 1 && in->index >= 0 && in->index <= (int32_t)in->n - 1) {
        if (!in->entries) return 0;           // the bytes the kernel reads were not handed over: decline
        const uint8_t* e = in->entries;
        const int eb = in->wide ? 2 : 1;      // bytes per component
        k.u_i = component(e, in->wide);
        k.v_i = component(e + eb, in->wide);
        if (in->index < (int32_t)in->n - 1) {
            k.u_j = component(e + 2 * eb, in->wide);
            k.v_j = component(e + 3 * eb, in->wide);
        }
    }
    hl::math::CurveOutput o;
    if (!hl::math::curve_eval(k, o)) return 0;
    out->result = o.result;
    out->stores = o.stores ? 1 : 0;
    for (int i = 0; i < 4; i++) out->coef[i] = o.coef[i];
    return 1;
}

extern "C" int hl_b2p31_rows(const HlB2P31Mem* mem, uint64_t recs, uint64_t mats, uint64_t table, int32_t first, int32_t last, uint8_t* out,
                             uint32_t cap) {
    const hl::math::BoneMem m{mem->read, mem->ctx};
    return hl::math::bone_rows(m, recs, mats, table, first, last, out, cap);
}

extern "C" int hl_b2p31_run(const HlB2P31Mem* mem, uint64_t ctx, uint64_t cur, uint64_t qb, int32_t w3, HlB2P31Run* out) {
    const hl::math::BoneMem m{mem->read, mem->ctx};
    hl::math::RunResult r;
    if (!hl::math::box_run(m, ctx, cur, qb, w3, r)) return 0;
    out->w0 = r.w0;
    out->store = r.store ? 1 : 0;
    out->idx = r.idx;
    out->res = r.res;
    out->cnt = r.cnt;
    return 1;
}
