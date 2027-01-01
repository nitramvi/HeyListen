// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the run iterator of hl/math/BoxRuns.h, each float operation guarded by hl/math/Exact.h.
//
// A box passes when (1) the box test, if the query's flag is set, finds no lane where Q0 > B1 and none where B0 > Q1 (strict,
// the guest's fcmgt), and (2) for every plane k, s = ((p2 + p0) + (p3 + p1)) + d_k is not above 0, where p_l = N_l * (N_l >= 0 ? B0_l :
// B1_l) and N, d are the plane's normal and distance. The walk: from the cursor's index, skip boxes that fail until one passes (the
// run's start, stored at +8 at each step); then extend while the next box passes, up to the list's count n. The cursor's index is
// stored as the next box (or the failing one), the count as the run's length. A start index at or past n answers 0 with count 1 and
// index start + 1; a scan that reaches n answers 0 with index n + 1, count 1 and res n (the guest's own stores, mirrored).
//
// Every operand the guest compares or multiplies is checked in full (a NaN is an invalid-operation flag on the guest's compare, a
// subnormal an input flag under FZ). The cursor is written only after everything else is read: a read that falls on the cursor declines.
#include "hl/math/BoxRuns.h"

#include <cstring>

#include "hl/math/Exact.h"

namespace hl::math {

namespace {

constexpr int kAnswered = 1;
constexpr int kDeclined = 0;

struct Vec4 {
    float v[4];
};

Vec4 load_vec(const uint8_t* p) {
    Vec4 r;
    std::memcpy(r.v, p, 16);
    return r;
}

struct Reader {
    const BoneMem& mem;
    uint64_t cur;   // the cursor's 16 bytes: never read through this (the guest reads it before its stores, see box_run)

    bool read(uint64_t a, void* p, uint64_t n) const {
        if (a < cur + 16 && cur < a + n) return false;
        return mem.read(mem.ctx, a, p, n) != 0;
    }
};

// fcmgt over the four lanes, any lane true: the box test's cull (strict, as the guest's FCMGT)
bool any_greater(Guard& g, const Vec4& x, const Vec4& y) {
    bool any = false;
    for (int l = 0; l < 4; l++) {
        const float a = g.in(x.v[l]), b = g.in(y.v[l]);
        if (a > b) any = true;
    }
    return any;
}

}  // namespace

int box_run(const BoneMem& mem, uint64_t ctx, uint64_t cur, uint64_t qb, int32_t w3, RunResult& r) {
    Reader rd{mem, cur};
    r = RunResult();
    Guard g;

    // the list: P = [ctx], its count byte at P + 0x5b; the early out for an index past the list (no store, no read of the records)
    uint64_t P;
    uint8_t nb;
    if (!rd.read(ctx, &P, 8) || !rd.read(P + 0x5b, &nb, 1)) return kDeclined;
    if (w3 < 0) return kDeclined;   // before the table: the guest would read records below it
    if (w3 >= (int32_t)nb) {
        r.w0 = 0;
        r.store = false;
        return kAnswered;
    }

    uint64_t recs, boxes;
    if (!rd.read(P + 0x18, &recs, 8) || !rd.read(ctx + 0x40, &boxes, 8)) return kDeclined;
    uint32_t base = 0;   // the sum of the counts (u16 at +0x34) of the records before w3
    for (int32_t k = 0; k < w3; k++) {
        uint8_t c[2];
        if (!rd.read(recs + 0x38ull * (uint64_t)k + 0x34, c, 2)) return kDeclined;
        base += (uint32_t)c[0] | ((uint32_t)c[1] << 8);
    }
    uint8_t cn[2];
    if (!rd.read(recs + 0x38ull * (uint64_t)w3 + 0x34, cn, 2)) return kDeclined;
    const int32_t n = (int32_t)((uint32_t)cn[0] | ((uint32_t)cn[1] << 8));

    // the cursor's index: read first (its own bytes), the query block's words after
    uint32_t idx0;
    uint8_t ib[4];
    if (!mem.read(mem.ctx, cur, ib, 4)) return kDeclined;
    std::memcpy(&idx0, ib, 4);
    const int32_t i0 = (int32_t)idx0;

    if (i0 >= n) {   // the guest stores the start, then answers 0 with the next index and a count of 1
        r.w0 = 0;
        r.store = true;
        r.res = idx0;
        r.idx = idx0 + 1;
        r.cnt = 1;
        return kAnswered;
    }

    uint32_t flag = 0, pc = 0;
    uint8_t wb[4];
    if (!rd.read(qb + 0xe4, wb, 4)) return kDeclined;
    std::memcpy(&flag, wb, 4);
    if (!rd.read(qb + 0xe0, wb, 4)) return kDeclined;
    std::memcpy(&pc, wb, 4);
    uint8_t qbuf[32];
    if (!rd.read(qb, qbuf, 32)) return kDeclined;
    const Vec4 Q0 = load_vec(qbuf), Q1 = load_vec(qbuf + 16);
    if (pc > 64) return kDeclined;   // far more planes than a query carries: declined, not walked

    // visible(idx): the box test (when flagged), then the planes; false on a cull (the guest's branch to the next box or the end)
    auto visible = [&](int32_t idx) -> int {
        const uint64_t box = boxes + 32ull * (uint64_t)base + 32ull * (uint64_t)(uint32_t)idx;
        uint8_t bb[32];
        if (!rd.read(box, bb, 32)) return -1;
        const Vec4 B0 = load_vec(bb), B1 = load_vec(bb + 16);
        if (flag != 0) {
            if (any_greater(g, Q0, B1)) return 0;
            if (any_greater(g, B0, Q1)) return 0;
        }
        for (uint32_t k = 0; k < pc; k++) {
            uint8_t pb[32];
            if (!rd.read(qb + 0x20 + 32ull * k, pb, 16) || !rd.read(qb + 0x30 + 32ull * k, pb + 16, 4)) return -1;
            const Vec4 N = load_vec(pb);
            float d;
            std::memcpy(&d, pb + 16, 4);
            float prod[4];
            for (int l = 0; l < 4; l++) {
                const float nl = g.in(N.v[l]);
                const float sel = (nl >= 0.0f) ? g.in(B0.v[l]) : g.in(B1.v[l]);   // fcmge (N >= 0) picks the min or the max
                prod[l] = g.mul(nl, sel);
            }
            const float a = g.add(prod[2], prod[0]);       // ext then fadd: lane 0 of the pair sums
            const float b = g.add(prod[3], prod[1]);       // lane 1
            const float s = g.add(g.add(a, b), g.in(d));  // faddp, then the distance
            if (!g.ok) return -1;
            if (s > 0.0f) return 0;                        // fcmp s, #0; b.gt: culled
        }
        return 1;
    };

    int32_t idx = i0;
    uint32_t res = idx0;
    for (;;) {
        const int v = visible(idx);
        if (v < 0 || !g.ok) return kDeclined;
        if (v == 1) {  // (a checked operand that failed made visible() return 0 or -1: the g.ok test above)
            // found: the run starts at idx (res holds it); extend while the next box passes
            const int32_t start = idx;
            r.w0 = 1;
            idx += 1;
            while (idx < n) {
                const int w = visible(idx);
                if (w < 0) return kDeclined;
                if (w == 0) break;
                idx += 1;
            }
            if (!g.ok) return kDeclined;
            r.store = true;
            r.res = res;
            r.idx = (uint32_t)idx;
            r.cnt = (uint32_t)(idx - start);
            return kAnswered;
        }
        // culled: the next box; the guest stores it as the scan's res before it tests whether the list is done
        idx += 1;
        res = (uint32_t)idx;
        if (idx == n) {
            r.w0 = 0;
            r.store = true;
            r.res = res;
            r.idx = (uint32_t)(n + 1);
            r.cnt = 1;
            return g.ok ? kAnswered : kDeclined;
        }
    }
}

}  // namespace hl::math
