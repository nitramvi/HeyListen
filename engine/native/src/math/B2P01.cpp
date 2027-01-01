// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the kernels of NATIVE batch 2, packet P01 (hl/math/B2P01.h).
#include "hl/math/B2P01.h"

#include <bit>

#include "hl/math/Exact.h"
#include "hl/math/Vec.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

F4 rd4(GuestMem& m, uint64_t a) { return load4(reinterpret_cast<const float*>(m.at(a, 16))); }
// (unaligned: the guest memory holds no promise)
float rdf(GuestMem& m, uint64_t a) { return m.get<float>(a); }

// the guest's byte-wise table lookup of a 16-byte source: an index past the end gives zero
void permute16(const uint8_t src[16], const uint8_t idx[16], uint8_t dst[16]) {
    for (int i = 0; i < 16; i++) dst[i] = idx[i] < 16 ? src[idx[i]] : 0;
}

}   // namespace

// ---- octant_lookup ----
int octant_lookup(GuestMem& m, uint64_t obj, uint64_t vec, bool fz, OctantOut& out) {
    const uint64_t base = obj + 0x38;
    const int32_t off = m.get<int32_t>(base);
    const uint64_t table = base + (uint64_t)(int64_t)off;
    float r[3][4];
    for (int i = 0; i < 3; i++) std::memcpy(r[i], m.at(base + 0x48 + 16 * i, 16), 16);
    float v[4];
    std::memcpy(v, m.at(vec, 16), 16);
    // the three columns of the rows, as the guest gathers them (the fourth lane of each repeats a w value: it is computed and
    // tested like the others, a NaN or tiny value there declines too)
    const F4 c0 = _mm_setr_ps(r[0][0], r[1][0], r[2][0], r[2][1]);
    const F4 c1 = _mm_setr_ps(r[0][1], r[1][1], r[2][1], r[2][3]);
    const F4 c2 = _mm_setr_ps(r[0][2], r[1][2], r[2][2], r[2][3]);
    Block b(fz);
    const F4 sum = b.add(b.mul(c2, splat(v[2])), b.add(b.mul(c0, splat(v[0])), b.mul(c1, splat(v[1]))));
    if (!b.ok()) return K_VALUE;
    const int neg = _mm_movemask_ps(_mm_cmplt_ps(sum, _mm_setzero_ps())) & 7;
    const uint8_t* e = m.at(table + (uint64_t)neg * 12, 12);
    std::memcpy(out.words, e, 12);
    out.words[3] = 0x3f000000u | (uint32_t)neg;
    out.x0 = base;
    return K_ANSWERED;
}

// ---- affine_box ----
int affine_box(GuestMem& m, uint64_t pts, int32_t n, uint64_t mat, uint64_t init, bool fz, uint32_t out32[8]) {
    float lo[4], hi[4];
    std::memcpy(lo, m.at(init, 16), 16);
    for (int i = 0; i < 4; i++) hi[i] = f32(bits(lo[i]) ^ 0x80000000u);
    if (n <= 0) {
        std::memcpy(out32, lo, 16);
        std::memcpy(out32 + 4, hi, 16);
        return K_ANSWERED;
    }
    const F4 r0 = rd4(m, mat), r1 = rd4(m, mat + 0x10), r2 = rd4(m, mat + 0x20);
    float extra[7];   // the floats at +0x30 .. +0x48
    std::memcpy(extra, m.at(mat + 0x30, 28), 28);
    const uint8_t* p = m.at(pts, 12u * (uint32_t)n);
    Block b(fz);
    F4 vlo = load4(lo), vhi = load4(hi);
    for (int32_t i = 0; i < n; i++, p += 12) {
        float xyz[3];
        std::memcpy(xyz, p, 12);
        const F4 t = b.add(b.add(b.mul(r0, splat(xyz[0])), b.mul(r1, splat(xyz[1]))), b.mul(r2, splat(xyz[2])));
        vlo = b.min(vlo, t);
        vhi = b.max(vhi, t);
        if (!b.ok()) return K_VALUE;   // (checked every point: a bad value ends the work early)
    }
    store4(lo, vlo);
    store4(hi, vhi);
    // outward rounding in binary64: lane k of the offset is extra[0..3] plus extra[4], extra[5], extra[6], extra[6]
    Guard g;
    double off[4];
    const float e[7] = {g.in(extra[0]), g.in(extra[1]), g.in(extra[2]), g.in(extra[3]), g.in(extra[4]), g.in(extra[5]), g.in(extra[6])};
    off[0] = g.add((double)e[0], (double)e[4]);
    off[1] = g.add((double)e[1], (double)e[5]);
    off[2] = g.add((double)e[2], (double)e[6]);
    off[3] = g.add((double)e[3], (double)e[6]);
    for (int k = 0; k < 4; k++) {
        const double dmin = g.add(off[k], (double)g.in(lo[k]));
        const double dmax = g.add(off[k], (double)g.in(hi[k]));
        const float fmin_k = g.narrow(outward_min_bits(dmin));
        const float fmax_k = g.narrow(outward_max_bits(dmax));
        std::memcpy(&out32[k], &fmin_k, 4);
        std::memcpy(&out32[4 + k], &fmax_k, 4);
    }
    return g.ok ? K_ANSWERED : K_VALUE;
}

// ---- pair_init ----
int pair_init(GuestMem& m, const PairArgs& a, PairOut& out) {
    // everything the translated function stores lies in [rec, rec + 0x160): a read of it would see the translation's own earlier stores
    m.avoid_lo = a.rec;
    m.avoid_hi = a.rec + 0x160;
    if (!a.world || !a.obj_a || !a.obj_b || !a.pair_a || !a.pair_b || !a.info) return K_VALUE;
    const uint64_t vt = m.get<uint64_t>(a.vtable_slot);
    out.vtbl = vt + 0x10;
    const uint16_t info_flags = m.get<uint16_t>(a.info + 0xa);
    const uint8_t info_mode = m.get<uint8_t>(a.info + 0xe);
    const uint8_t info_kind = m.get<uint8_t>(a.info + 0x3e);
    const bool bit5 = (info_flags >> 5) & 1;
    const uint64_t w1 = m.get<uint64_t>(a.world + 8);
    if (!w1) return K_VALUE;
    const uint64_t shape = m.get<uint64_t>(w1 + 8);   // the record of the world's first shape
    if (!shape) return K_VALUE;
    out.world_word = m.get<uint64_t>(a.world + 0x18);
    out.kind = info_kind;
    out.mode = info_mode;
    out.flag = bit5;
    out.distinct = a.pair_b != a.obj_b;
    const uint64_t body_a = m.get<uint64_t>(a.obj_a), body_b = m.get<uint64_t>(a.obj_b);
    if (!body_a || !body_b) return K_VALUE;
    Block blk(a.fz);
    if (!bit5) {
        // the damping scale: the shape's two floats times the sum of the two bodies' 16-bit counts
        const uint32_t sum = (uint32_t)m.get<uint16_t>(body_a + 0x94) + m.get<uint16_t>(body_b + 0x94);
        const float k = (float)(int32_t)sum;
        float pair2[4] = {rdf(m, shape + 0x48), rdf(m, shape + 0x4c), 0.0f, 0.0f};
        const F4 s = blk.mul(load4(pair2), splat(k), lanes(3));
        if (!blk.ok()) return K_VALUE;
        float res[4];
        store4(res, s);
        std::memcpy(out.scale, res, 8);
        out.damp_raw = (uint64_t)out.scale[0] | ((uint64_t)out.scale[1] << 32);
    } else {
        // the smaller of two table entries' floats (a quiet or unordered pair picks the second), written to both lanes
        const uint64_t tab = m.get<uint64_t>(m.get<uint64_t>(a.world) + 0x10);
        if (!tab) return K_VALUE;
        Guard g;
        const float f0 = g.in(rdf(m, tab + (uint64_t)m.get<uint8_t>(body_a + 0x8d) * 0x68 + 0x50));
        const float f1 = g.in(rdf(m, tab + (uint64_t)m.get<uint8_t>(body_b + 0x8d) * 0x68 + 0x50));
        if (!g.ok) return K_VALUE;
        const float pick = f0 < f1 ? f0 : f1;
        out.scale[0] = out.scale[1] = bits(pick);
        out.damp_raw = m.get<uint64_t>(shape + 0x30);
    }
    // the two points' records
    const uint64_t ra = m.get<uint64_t>(a.pair_b), rb = m.get<uint64_t>(a.pair_b + 8);   // x9, x10
    const uint64_t sa = m.get<uint64_t>(a.pair_a), sb = m.get<uint64_t>(a.pair_a + 8);   // x12, x13
    if (!ra || !rb || !sa || !sb) return K_VALUE;
    float d70[4], d60[4], d40[4];
    for (int i = 0; i < 2; i++) {
        d70[i] = d70[i + 2] = rdf(m, shape + 0x70 + 4 * i);
        d60[i] = d60[i + 2] = rdf(m, shape + 0x60 + 4 * i);
        d40[i] = d40[i + 2] = rdf(m, shape + 0x40 + 4 * i);
    }
    uint8_t perm[16];
    std::memcpy(perm, m.at(a.perm_table, 16), 16);
    auto diff = [&](uint64_t off_a, uint64_t off_b) {
        uint8_t qa[16], qb[16], pa[16], pb[16];
        std::memcpy(qa, m.at(rb + off_a, 16), 16);
        std::memcpy(qb, m.at(sb + off_b, 16), 16);
        permute16(qa, perm, pa);
        permute16(qb, perm, pb);
        float fa[4], fb4[4];
        std::memcpy(fa, pa, 16);
        std::memcpy(fb4, pb, 16);
        return blk.sub(load4(fa), load4(fb4));
    };
    const F4 diff1 = diff(0x30, 0x30);
    const F4 diff2 = diff(0x48, 0x48);
    const F4 k40 = load4(d40), k60 = load4(d60), k70 = load4(d70);
    const F4 row0 = blk.mul(k40, blk.mul(k70, diff1));
    const F4 row1 = blk.mul(k40, blk.mul(k60, diff2));
    if (!blk.ok()) return K_VALUE;
    std::memcpy(out.rows, &row0, 16);
    std::memcpy(out.rows + 4, &row1, 16);
    const uint32_t halves_a = m.get<uint16_t>(sa + 0x4e), halves_b = m.get<uint16_t>(ra + 0x4e);
    const uint32_t flags = (uint32_t)m.get<uint16_t>(ra + 0x5c) | m.get<uint16_t>(sa + 0x5c);
    out.count_a = halves_a + halves_b + ((flags >> 10) & 1);
    out.count_b = (uint32_t)m.get<uint16_t>(sa + 0x96) + m.get<uint16_t>(ra + 0x96);
    out.count_c = (uint32_t)m.get<uint16_t>(ra + 0x5e) + m.get<uint16_t>(sa + 0x5e);
    return m.clash ? K_OVERLAP : K_ANSWERED;
}

// ---- pool_pop ----
int pool_pop(GuestMem& m, uint64_t pool, uint64_t size_ptr, PoolPopOut& out) {
    const uint64_t size = m.get<uint64_t>(size_ptr);
    if (size > 0x2010) return K_PATH;
    // the translated function stores the new size before it reads the pool: a read of those bytes is declined
    m.avoid_lo = size_ptr;
    m.avoid_hi = size_ptr + 8;
    uint32_t cls = 0;
    if (size >= 0x31) {
        const int lz = std::countl_zero((uint32_t)(size - 0x11));
        cls = lz > 27 ? 0u : (uint32_t)(27 - lz);
    }
    out.new_size = ((uint64_t)0x20 << cls) | 0x10;
    const uint64_t classes = m.get<uint64_t>(pool + 0x18);
    const uint64_t rec = classes + (uint64_t)cls * 0x48;
    out.depth_addr = rec + 0x40;
    const int32_t depth = m.get<int32_t>(out.depth_addr);
    if (depth - 1 < 0) return K_PATH;   // empty: the translated function asks the virtual refill
    out.depth = (uint32_t)(depth - 1);
    out.block = m.get<uint64_t>(rec + (uint64_t)out.depth * 8);
    if (m.clash) return K_OVERLAP;
    if (out.depth_addr < size_ptr + 8 && size_ptr < out.depth_addr + 4) return K_OVERLAP;   // (the two stores overlap)
    return K_ANSWERED;
}

}   // namespace hl::math
