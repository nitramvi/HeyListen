// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the BVH split of hl/math/BvhSplit.h, written from what the function computes (docs/native-engine/b2-p20.md).
// Items are 16-byte records of four sortable int32 keys (the lane 3 key is a box index); the function takes the key extents of all
// items, picks the axis with the largest extent (the last one of equals), sorts the items along it (insertion sort up to 15 items,
// an iterative Hoare quicksort above, middle pivot, the larger part pushed), and chooses the split k in [lo, hi] that minimises
// (k * area(left) + (n - k) * area(right)) * nodes, where nodes = 2 + g(L') + g(R') with g a node-count estimate. Every float
// operation goes through hl/math/Exact.h's Guard: an operand that is NaN, infinite or subnormal, or a result that is, declines.
#include "hl/math/BvhSplit.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

constexpr uint32_t kMinKey = 0x7f800000u;      // the guest's initial minimum: +inf, as a key
constexpr uint32_t kMaxKey = 0x807fffffu;      // the initial maximum: -inf as a key (its sortable form)
constexpr uint32_t kThreshold = 0x7f7fffeeu;   // the initial best cost
constexpr int kStack = 64;

struct Box {
    float mn[4], mx[4];
};
struct Ent {
    uint32_t l[4];   // the item's keys; l[3] is the box index
    Box b;           // the box of l[3]
};

// the sortable form of a key: the same map both ways (flip the low 31 bits of a negative value)
uint32_t conv(uint32_t k) { return k ^ ((int32_t)k < 0 ? 0x7fffffffu : 0u); }

// the guest's node-count estimate of c children
uint32_t nodes_of(uint32_t c) {
    const uint32_t s = (c + 3) >> 2;
    if (c < 5) return s;
    const uint32_t t = s + ((c + 15) >> 4);
    if (c < 17) return t;
    return t + ((c + 63) >> 6);
}

// half the surface of a box with extents e[0..3]: (e0 e1 + e1 e2 + e2 e0), summed in the guest's order; lanes 1 and 3 are
// computed too (their operations can raise flags the translation would raise)
float half_area(Guard& g, const float e[4]) {
    const float p0 = g.mul(e[0], e[1]), p1 = g.mul(e[1], e[2]), p2 = g.mul(e[2], e[0]), p3 = g.mul(e[3], e[3]);
    const float s01 = g.add(p0, p1);
    (void)g.add(s01, p3);
    return g.add(s01, p2);
}

void insertion(Ent* a, int n, int ax) {
    for (int i = 1; i < n; i++) {
        const Ent key = a[i];
        int j = i;
        while (j > 0 && (int32_t)key.l[ax] < (int32_t)a[j - 1].l[ax]) {
            a[j] = a[j - 1];
            j--;
        }
        a[j] = key;
    }
}

// the guest's quicksort: the range of the current pass, the pushed ranges (the larger part is pushed, the smaller one goes on)
bool quick(Ent* a, int n, int ax) {
    struct Rg {
        int lo, hi;
    };
    Rg st[kStack];
    int sp = 0;
    int lo = 0, hi = n - 1;
    for (;;) {
        const int mid = lo + (hi - lo) / 2;
        const int32_t pv = (int32_t)a[mid].l[ax];
        int i = lo, j = hi;
        for (;;) {
            while (i < n && (int32_t)a[i].l[ax] < pv) i++;
            while (j >= 0 && pv < (int32_t)a[j].l[ax]) j--;
            if (i >= n || j < 0) return false;   // out of the array: the guest would run off too (never on a valid tree)
            if (j < i) break;
            if (j == i) {
                i++;
                j--;
                break;
            }
            const Ent t = a[i];
            a[i] = a[j];
            a[j] = t;
            i++;
            j--;
            if (i > j) break;
        }
        if (lo >= j) {
            if (i >= hi) goto pop;
            lo = i;
            continue;
        }
        if (i >= hi) {
            hi = j;
            continue;
        }
        if (hi - i > j - lo) {
            if (sp >= kStack) return false;
            st[sp++] = {i, hi};
            hi = j;
        } else {
            if (sp >= kStack) return false;
            st[sp++] = {lo, j};
            lo = i;
        }
        continue;
    pop:
        if (sp == 0) return true;
        sp--;
        lo = st[sp].lo;
        hi = st[sp].hi;
    }
}

bool overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

}  // namespace

bool bvh_split(const HlB2P20Mem& mem, uint64_t boxes, uint64_t items, uint64_t cell, uint64_t prm, uint32_t flags, uint64_t out5,
               uint64_t out6, HlB2P20Plan& plan) {
    uint32_t pv[2];
    if (!mem.read(mem.ctx, prm, pv, 8)) return false;
    const uint32_t first = pv[0];
    const int32_t n = (int32_t)pv[1];
    if (n < 2 || n > (int32_t)HL_B2P20_MAX) return false;
    uint64_t cb;
    if (!mem.read(mem.ctx, cell, &cb, 8)) return false;

    static thread_local Ent a[HL_B2P20_MAX];
    static thread_local uint8_t raw[HL_B2P20_MAX * 16];
    static thread_local uint32_t orig[HL_B2P20_MAX][4];
    static thread_local uint32_t csnap[HL_B2P20_MAX];
    static thread_local float costv[HL_B2P20_MAX];
    static thread_local uint8_t written[HL_B2P20_MAX];

    const uint64_t ia = items + 16ull * first;
    if (!mem.read(mem.ctx, ia, raw, 16ull * (uint64_t)n)) return false;
    for (int i = 0; i < n; i++) {
        std::memcpy(a[i].l, raw + 16 * i, 16);
        std::memcpy(orig[i], raw + 16 * i, 16);
        float f[8];
        if (!mem.read(mem.ctx, boxes + 32ull * a[i].l[3], f, 32)) return false;
        for (int k = 0; k < 8; k++)
            if (!ordinary(f[k])) return false;
        std::memcpy(a[i].b.mn, f, 16);
        std::memcpy(a[i].b.mx, f + 4, 16);
    }

    // the sort's and the costs' memory: the stores are the items (in place), the cost words, out5 and out6; everything they could
    // reach that the function reads is a decline
    const int32_t m = (flags & 1u) ? 2 : 1;
    const int32_t lo = (n - m < m) ? n - m : m;
    const int32_t hi = (n - m > m) ? n - m : m;
    const uint64_t cost_bytes = n >= 3 ? 4ull * (uint64_t)hi : 0;
    const uint64_t items_bytes = 16ull * (uint64_t)n;
    if (cost_bytes && !mem.read(mem.ctx, cb, csnap, cost_bytes)) return false;
    for (int i = 0; i < n; i++) {
        if (overlaps(ia, items_bytes, boxes + 32ull * a[i].l[3], 32)) return false;
        if (overlaps(cb, cost_bytes, boxes + 32ull * a[i].l[3], 32)) return false;
    }
    if (overlaps(ia, items_bytes, cell, 8) || overlaps(ia, items_bytes, prm, 8) || overlaps(cb, cost_bytes, cell, 8) ||
        overlaps(cb, cost_bytes, prm, 8) || overlaps(ia, items_bytes, cb, cost_bytes) || overlaps(out5, 8, out6, 8) ||
        overlaps(out5, 8, ia, items_bytes) || overlaps(out6, 8, ia, items_bytes) || overlaps(out5, 8, cb, cost_bytes) ||
        overlaps(out6, 8, cb, cost_bytes) || overlaps(out5, 8, prm, 8) || overlaps(out6, 8, prm, 8) ||
        overlaps(out5, 8, cell, 8) || overlaps(out6, 8, cell, 8))
        return false;

    Guard g;
    // the key extents of all items (the lane 3 key stands for lane 2: the guest copies it), converted to floats
    uint32_t mnk[4] = {kMinKey, kMinKey, kMinKey, kMinKey}, mxk[4] = {kMaxKey, kMaxKey, kMaxKey, kMaxKey};
    for (int i = 0; i < n; i++)
        for (int l = 0; l < 3; l++) {
            if ((int32_t)a[i].l[l] < (int32_t)mnk[l]) mnk[l] = a[i].l[l];
            if ((int32_t)a[i].l[l] > (int32_t)mxk[l]) mxk[l] = a[i].l[l];
        }
    mnk[3] = mnk[2];
    mxk[3] = mxk[2];
    float e[4];
    for (int l = 0; l < 4; l++) {
        const float mnf = f32(conv(mnk[l])), mxf = f32(conv(mxk[l]));
        g.in(mnf);
        g.in(mxf);
        e[l] = g.sub(mxf, mnf);
    }
    const float M = fmax(e[2], fmax(e[0], e[1]));
    const int ax = e[2] >= M ? 2 : (e[1] >= M ? 1 : 0);

    if (n <= 15)
        insertion(a, n, ax);
    else if (!quick(a, n, ax))
        return false;

    int32_t k = 1;
    if (n >= 3) {
        for (uint32_t i = 0; i < (uint32_t)hi; i++) {
            costv[i] = f32(csnap[i]);
            written[i] = 0;
        }
        // prefix: the box of items 0..x (x from 1), costs at x from lo - 1 up to hi - 1
        Box U = a[0].b;
        for (int32_t x = 1;;) {
            for (int l = 0; l < 4; l++) {
                U.mn[l] = fmin(U.mn[l], a[x].b.mn[l]);
                U.mx[l] = fmax(U.mx[l], a[x].b.mx[l]);
            }
            if (x >= lo - 1) {
                float ex[4];
                for (int l = 0; l < 4; l++) ex[l] = g.sub(U.mx[l], U.mn[l]);
                const float area = half_area(g, ex);
                const float cst = g.mul((float)(x + 1), area);
                costv[x] = cst;
                written[x] = 1;
            }
            x++;
            if (x == hi) break;
        }
        // suffix: the box of items x12..n-1, the cost of the split at L = x12 (the left cost is read back from the array)
        k = lo;
        float best = f32(kThreshold);
        if (lo < hi && n - 2 >= lo) {
            Box S = a[n - 1].b;
            int32_t x12 = n - 2;
            const int32_t total = n - lo;
            for (int32_t w17 = 1;;) {
                for (int l = 0; l < 4; l++) {
                    S.mn[l] = fmin(S.mn[l], a[x12].b.mn[l]);
                    S.mx[l] = fmax(S.mx[l], a[x12].b.mx[l]);
                }
                if (x12 < hi) {
                    const int32_t L = x12, R = n - x12;
                    float ex[4];
                    for (int l = 0; l < 4; l++) ex[l] = g.sub(S.mx[l], S.mn[l]);
                    const float areaR = half_area(g, ex);
                    const uint32_t Lp = (flags & 1u) ? (uint32_t)(L + 1) >> 1 : (uint32_t)L;
                    const uint32_t Rp = (flags & 1u) ? (uint32_t)(R + 1) >> 1 : (uint32_t)R;
                    const uint32_t nodes = nodes_of(Lp) + nodes_of(Rp) + 2;
                    const float costL = costv[L - 1];
                    g.in(costL);
                    const float t = g.mul((float)R, areaR);
                    const float s = g.add(costL, t);
                    const float tot = g.mul(s, (float)nodes);
                    if (tot < best) {
                        best = tot;
                        k = L;
                    }
                }
                x12--;
                w17++;
                if (w17 == total) break;
            }
        }
    }

    // the split value: the midpoint of the axis key's floats of items k - 1 and k
    const float s0 = f32(conv(a[k - 1].l[ax])), s1 = f32(conv(a[k].l[ax]));
    g.in(s0);
    g.in(s1);
    const float mid = g.mul(g.add(s0, s1), 0.5f);
    if (!g.ok) return false;

    plan.ret = (uint64_t)ax | ((uint64_t)bits(mid) << 32);
    plan.left_first = first;
    plan.left_count = (uint32_t)k;
    plan.right_first = first + (uint32_t)k;
    plan.right_count = (uint32_t)(n - k);
    plan.cost_base = cb;
    plan.moved = 0;
    for (int i = 0; i < n; i++) {
        if (std::memcmp(a[i].l, orig[i], 16) != 0) {
            plan.moved_index[plan.moved] = (uint32_t)i;
            std::memcpy(plan.moved_bytes[plan.moved], a[i].l, 16);
            plan.moved++;
        }
    }
    plan.costs = 0;
    if (n >= 3)
        for (int32_t x = 0; x < hi; x++)
            if (written[x]) {
                plan.cost_index[plan.costs] = (uint32_t)x;
                plan.cost_bits[plan.costs] = bits(costv[x]);
                plan.costs++;
            }
    return true;
}

}  // namespace hl::math
