// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the P20 BVH split kernel (hl/math/BvhSplit.h) with no game. A fake guest memory holds the items, the
// boxes, the cost cell and the outputs; the kernel's plan is compared with a reference written separately from the guest's
// behaviour: a recursive quicksort and a stable insertion sort (the same permutation as the guest's loops, ties included), a
// brute-force search of the split over the same candidates in the guest's order (descending, strict less), and the guest's
// cost words (the left cost of a split the prefix sweep did not compute is read from memory, as the guest reads it).
// Build and run (game-free):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/bvh_split_test.cpp \
//       engine/native/src/math/BvhSplit.cpp engine/native/src/c/hl_b2p20.cpp -o bvh_split_test && ./bvh_split_test
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "hl/c/hl_b2p20.h"
#include "hl/math/BvhSplit.h"

namespace {

constexpr uint64_t kMemSize = 1u << 22;
constexpr uint64_t kPrm = 0x100, kCell = 0x140, kOut5 = 0x160, kOut6 = 0x170, kBoxes = 0x2000, kItems = 0x80000, kCost = 0x200000;

std::vector<uint8_t> mem(kMemSize);
int failures = 0;
float box_scale = 1.0f;   // the boxes' size of the next setup (large ones make the costs exceed the initial best)

int read_mem(void*, uint64_t a, void* p, uint64_t n) {
    if (a + n > kMemSize || a + n < a) return 0;
    std::memcpy(p, mem.data() + a, n);
    return 1;
}
void put(uint64_t a, const void* p, uint64_t n) { std::memcpy(mem.data() + a, p, n); }

uint32_t bits_of(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }
float float_of(uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; }
uint32_t conv(uint32_t k) { return k ^ ((int32_t)k < 0 ? 0x7fffffffu : 0u); }
uint32_t g_nodes(uint32_t c) {   // the node estimate, written from the guest's three ranges
    if (c < 5) return (c + 3) / 4;
    if (c < 17) return (c + 3) / 4 + (c + 15) / 16;
    return (c + 3) / 4 + (c + 15) / 16 + (c + 63) / 64;
}

struct Item { uint32_t l[4]; };
struct Box { float mn[4], mx[4]; };

Box box_at(uint32_t idx) {
    Box b;
    std::memcpy(b.mn, mem.data() + kBoxes + 32ull * idx, 16);
    std::memcpy(b.mx, mem.data() + kBoxes + 32ull * idx + 16, 16);
    return b;
}

// the area of a box with extents e: (e0 e1 + e1 e2) + e2 e0, in the guest's order
float area_of(const float* e) {
    const float p0 = e[0] * e[1], p1 = e[1] * e[2], p2 = e[2] * e[0];
    return (p0 + p1) + p2;
}
Box union_of(const std::vector<Item>& v, int from, int to) {   // the boxes of v[from..to] (inclusive)
    Box u = box_at(v[from].l[3]);
    for (int i = from + 1; i <= to; i++) {
        const Box b = box_at(v[i].l[3]);
        for (int l = 0; l < 4; l++) {
            u.mn[l] = std::fmin(u.mn[l], b.mn[l]);   // no NaN here: the fills are finite
            u.mx[l] = std::fmax(u.mx[l], b.mx[l]);
        }
    }
    return u;
}
float area_box(const Box& b) {
    float e[4];
    for (int l = 0; l < 4; l++) e[l] = b.mx[l] - b.mn[l];
    return area_of(e);
}

// reference sorts: a stable insertion sort up to 15 items, a recursive Hoare quicksort (middle pivot) above
void ref_qs(std::vector<Item>& v, int lo, int hi, int ax) {
    if (lo >= hi) return;
    const int32_t pv = (int32_t)v[lo + (hi - lo) / 2].l[ax];
    int i = lo, j = hi;
    while (i <= j) {
        while ((int32_t)v[i].l[ax] < pv) i++;
        while (pv < (int32_t)v[j].l[ax]) j--;
        if (i <= j) {
            std::swap(v[i], v[j]);
            i++;
            j--;
        }
    }
    // [lo, j] and [i, hi] (the same ranges as the guest's partition ends with)
    if (lo < j) ref_qs(v, lo, j, ax);
    if (i < hi) ref_qs(v, i, hi, ax);
}

struct Expect {
    uint64_t ret;
    uint32_t lf, lc, rf, rc;
    std::vector<Item> sorted;
    std::vector<std::pair<uint32_t, uint32_t>> costs;   // index, float bits
};

// the reference of one call: nullptr-free, the inputs are finite and the keys are of finite floats
Expect reference(uint32_t first, int n, uint32_t flags, const std::vector<uint32_t>& csnap) {
    Expect x;
    std::vector<Item> v(n);
    for (int i = 0; i < n; i++) std::memcpy(v[i].l, mem.data() + kItems + 16ull * (first + i), 16);
    // extents of the key ranges (the lane 3 key is lane 2's)
    float mnf[4], mxf[4];
    for (int l = 0; l < 3; l++) {
        int32_t lo = 0x7f800000, hi = (int32_t)0x807fffff;
        for (int i = 0; i < n; i++) {
            lo = std::min(lo, (int32_t)v[i].l[l]);
            hi = std::max(hi, (int32_t)v[i].l[l]);
        }
        mnf[l] = float_of(conv((uint32_t)lo));
        mxf[l] = float_of(conv((uint32_t)hi));
    }
    mnf[3] = mnf[2];
    mxf[3] = mxf[2];
    float e[4];
    for (int l = 0; l < 4; l++) e[l] = mxf[l] - mnf[l];
    const float M = std::max(e[2], std::max(e[0], e[1]));
    const int ax = e[2] == M ? 2 : (e[1] == M ? 1 : 0);
    if (n <= 15)
        std::stable_sort(v.begin(), v.end(), [ax](const Item& a, const Item& b) { return (int32_t)a.l[ax] < (int32_t)b.l[ax]; });
    else
        ref_qs(v, 0, n - 1, ax);
    x.sorted = v;
    const int32_t m = (flags & 1u) ? 2 : 1;
    const int lo = std::min(n - m, m), hi = std::max(n - m, m);
    int k = 1;
    if (n >= 3) {
        // the left costs the guest stores: items 0..idx (idx from max(1, lo - 1) to hi - 2 and hi - 1 is the last stored)
        auto left_cost = [&](int idx) -> float {   // the word of cost[idx] as the guest reads it at that point
            if (idx >= std::max(1, lo - 1) && idx <= hi - 1) {
                const Box b = union_of(v, 0, idx);
                return (float)(idx + 1) * area_box(b);
            }
            return float_of(csnap[idx]);
        };
        for (int idx = std::max(1, lo - 1); idx <= hi - 1; idx++)
            x.costs.push_back({(uint32_t)idx, bits_of(left_cost(idx))});
        k = lo;
        float best = float_of(0x7f7fffeeu);
        for (int L = hi - 1; L >= lo; L--) {   // the guest's order: the largest split first
            const Box r = union_of(v, L, n - 1);
            const int R = n - L;
            const uint32_t Lp = (flags & 1u) ? (uint32_t)(L + 1) / 2 : (uint32_t)L;
            const uint32_t Rp = (flags & 1u) ? (uint32_t)(R + 1) / 2 : (uint32_t)R;
            const uint32_t nodes = g_nodes(Lp) + g_nodes(Rp) + 2;
            const float tot = (left_cost(L - 1) + (float)R * area_box(r)) * (float)nodes;
            if (tot < best) {
                best = tot;
                k = L;
            }
        }
    }
    const float s0 = float_of(conv(v[k - 1].l[ax])), s1 = float_of(conv(v[k].l[ax]));
    const float mid = (s0 + s1) * 0.5f;
    x.ret = (uint64_t)ax | ((uint64_t)bits_of(mid) << 32);
    x.lf = first;
    x.lc = (uint32_t)k;
    x.rf = first + (uint32_t)k;
    x.rc = (uint32_t)(n - k);
    return x;
}

void setup(uint32_t first, int n, int nboxes, std::mt19937& rng, bool coarse) {
    std::fill(mem.begin(), mem.end(), 0);
    const uint32_t prm[2] = {first, (uint32_t)n};
    put(kPrm, prm, 8);
    const uint64_t cost = kCost;
    put(kCell, &cost, 8);
    for (int i = 0; i < n; i++) {
        Item it;
        for (int l = 0; l < 3; l++) {
            // coarse keys make ties; fine ones make a spread of floats (both signs, zero included)
            const float f = coarse ? (float)((int)(rng() % 9) - 4) : (float)((int)(rng() % 20001) - 10000) / 97.0f;
            it.l[l] = conv(bits_of(f));
        }
        it.l[3] = rng() % nboxes;
        put(kItems + 16ull * (first + i), it.l, 16);
    }
    for (int b = 0; b < nboxes; b++) {
        float f[8];
        for (int k = 0; k < 4; k++) {
            const float lo = (float)((int)(rng() % 2001) - 1000) / 13.0f;
            f[k] = lo * box_scale;
            f[4 + k] = (lo + (float)(rng() % 400) / 7.0f) * box_scale;
        }
        put(kBoxes + 32ull * b, f, 32);
    }
    for (int i = 0; i < 80; i++) {   // stale cost words: some of them read by the guest's suffix sweep
        const float f = (float)((int)(rng() % 1000) - 500) / 3.0f;
        const uint32_t w = bits_of(f);
        put(kCost + 4ull * i, &w, 4);
    }
}

void check(bool cond, const char* what, int case_no) {
    if (!cond) {
        if (failures < 10) std::printf("FAIL case %d: %s\n", case_no, what);
        failures++;
    }
}

bool compare(const HlB2P20Plan& p, const Expect& x, uint32_t first, int n, int case_no) {
    bool ok = true;
    ok = p.ret == x.ret;
    check(ok, "x0 (axis, split bits)", case_no);
    check(p.left_first == x.lf && p.left_count == x.lc && p.right_first == x.rf && p.right_count == x.rc, "children", case_no);
    check(p.cost_base == kCost, "cost base", case_no);
    // the moved items: the sorted array against what the guest holds before
    uint32_t moved = 0;
    for (int i = 0; i < n; i++) {
        uint32_t cur[4];
        std::memcpy(cur, mem.data() + kItems + 16ull * (first + i), 16);
        if (std::memcmp(cur, x.sorted[i].l, 16) != 0) moved++;
    }
    check(moved == 0 || p.moved > 0, "moved items present", case_no);
    uint32_t pm = 0;
    for (uint32_t t = 0; t < p.moved; t++) {
        const uint32_t i = p.moved_index[t];
        check(i < (uint32_t)n, "moved index range", case_no);
        if (std::memcmp(p.moved_bytes[t], x.sorted[i].l, 16) != 0) check(false, "moved bytes differ from the reference sort", case_no);
        pm++;
    }
    check(pm == p.moved, "count", case_no);
    check(p.costs == x.costs.size(), "cost word count", case_no);
    for (uint32_t t = 0; t < p.costs && t < x.costs.size(); t++) {
        check(p.cost_index[t] == x.costs[t].first, "cost index", case_no);
        check(p.cost_bits[t] == x.costs[t].second, "cost bits", case_no);
    }
    return ok;
}

}  // namespace

int main() {
    std::mt19937 rng(20261206u);
    HlB2P20Mem m = {read_mem, nullptr};
    static HlB2P20Plan plan;
    int answered = 0, cases = 0;
    // random: sizes from 2 to 300, both sorts, both leaf flags, offsets, coarse (ties) and fine keys
    for (int t = 0; t < 4000; t++) {
        const int n = t % 10 == 0 ? 16 + (int)(rng() % 285) : 2 + (int)(rng() % 14);
        const uint32_t first = rng() % 40;
        const uint32_t flags = (rng() % 2) ? 1u : 0u;
        const int nboxes = n + (int)(rng() % 20);
        box_scale = t % 7 == 0 ? 1e12f : 1.0f;
        setup(first, n, nboxes, rng, t % 3 == 0);
        const Expect x = reference(first, n, flags, [] {
            std::vector<uint32_t> s(80);
            for (int i = 0; i < 80; i++) std::memcpy(&s[i], mem.data() + kCost + 4ull * i, 4);
            return s;
        }());
        std::vector<uint8_t> before(mem.begin(), mem.end());
        const int r = hl::math::bvh_split(m, kBoxes, kItems, kCell, kPrm, flags, kOut5, kOut6, plan) ? 0 : 2;
        cases++;
        check(r == 0, "answered", t);
        if (r != 0) continue;
        answered++;
        compare(plan, x, first, n, t);
    }
    // hand cases: declines
    {
        setup(0, 20, 20, rng, false);
        uint32_t used = 0;
        std::memcpy(&used, mem.data() + kItems + 16ull * 0 + 12, 4);   // the box of item 0 (its lane 3 key)
        const float nan = float_of(0x7fc00000u);
        put(kBoxes + 32ull * used, &nan, 4);   // a NaN box float, under an item of the range
        HlB2P20Plan p;
        check(!hl::math::bvh_split(m, kBoxes, kItems, kCell, kPrm, 0, kOut5, kOut6, p), "NaN box declines", 9001);
        setup(0, 20, 20, rng, false);
        const uint64_t cell_in_items = kItems;   // the cost array over the items
        put(kCell, &cell_in_items, 8);
        check(!hl::math::bvh_split(m, kBoxes, kItems, kCell, kPrm, 0, kOut5, kOut6, p), "cost over items declines", 9002);
        setup(0, 20, 20, rng, false);
        check(!hl::math::bvh_split(m, kBoxes, kItems, kCell, kPrm, 0, kItems + 4, kOut6, p), "out over items declines", 9003);
        setup(0, 1, 1, rng, false);
        const uint32_t one[2] = {0, 1};
        put(kPrm, one, 8);
        check(!hl::math::bvh_split(m, kBoxes, kItems, kCell, kPrm, 0, kOut5, kOut6, p), "one item declines", 9004);
        setup(0, 40, 40, rng, true);   // all keys equal (coarse with one value): the sort keeps the order, the axis is the last
        for (int i = 0; i < 40; i++) {
            Item it;
            std::memcpy(it.l, mem.data() + kItems + 16ull * i, 16);
            it.l[0] = it.l[1] = it.l[2] = conv(bits_of(2.0f));
            put(kItems + 16ull * i, it.l, 16);
        }
        const Expect x = reference(0, 40, 0, std::vector<uint32_t>(80, 0));
        check(hl::math::bvh_split(m, kBoxes, kItems, kCell, kPrm, 0, kOut5, kOut6, p), "equal keys answered", 9005);
        compare(p, x, 0, 40, 9005);
        check((p.ret & 0xffffffffu) == 2, "equal keys: last axis", 9005);
    }
    box_scale = 1.0f;
    std::printf("bvh split: %d cases, %d answered, %d failures\n", cases, answered, failures);
    std::printf(failures ? "FAILED\n" : "OK\n");
    return failures ? 1 : 0;
}
