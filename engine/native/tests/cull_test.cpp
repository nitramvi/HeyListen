// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the box-against-frustum kernel of hl/math/Cull.h with no game (tests/test_native_engine.py): against a reference
// written with std::fmaf and plain float operations (a second route to the same bits), over random records and boxes, the boundary cases
// (a distance exactly zero, a corner exactly on a bound), each stage's rejection, and its give-ups.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>

#include "hl/math/Cull.h"
#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl;
using math::BoxCull;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint32_t rng_state = 987654321;
uint32_t rnd() {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}
float frand(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xffff) / 65536.0f; }
// short-mantissa values make exact zeros and exact midpoints likely
float qrand(float lo, float hi, int steps) { return lo + (hi - lo) * (float)(rnd() % (uint32_t)steps) / (float)(steps - 1); }

struct Scene {
    alignas(16) uint8_t rec[0x270];
    alignas(16) uint8_t view[0x90];
    float lo[4], hi[3];   // lo[3] is the float the guest reads after lo[2]
};

void put(uint8_t* base, uint32_t off, float f) { std::memcpy(base + off, &f, 4); }

float plane_ref(const uint8_t* rec, uint32_t off, const float lo[3], const float hi[3]) {
    float p[4];
    std::memcpy(p, rec + off, 16);
    const float sx = p[0] < 0 ? hi[0] : lo[0], sy = p[1] < 0 ? hi[1] : lo[1], sz = p[2] < 0 ? hi[2] : lo[2];
    float v = p[0] * sx;
    v = std::fmaf(sy, p[1], v);
    v = std::fmaf(sz, p[2], v);
    return p[3] + v;
}

BoxCull reference(const Scene& s) {
    float inner[3], outer[3];
    for (int k = 0; k < 3; k++) {
        float a, b, c;
        std::memcpy(&a, s.rec + 0x25c + 4 * k, 4);
        std::memcpy(&b, s.view + 0x80 + 4 * k, 4);
        std::memcpy(&c, s.rec + 0x250 + 4 * k, 4);
        inner[k] = a - s.lo[k];
        outer[k] = b - c;
    }
    if (inner[0] < 0 || inner[1] < 0 || inner[2] < 0) return BoxCull::out_inner;
    if (outer[0] < 0 || outer[1] < 0 || outer[2] < 0) return BoxCull::out_outer;
    for (int k = 0; k < 3; k++)
        if (plane_ref(s.rec, 0x1f0 + 16 * k, s.lo, s.hi) > 0) return BoxCull::out_planes_a;
    for (int k = 0; k < 2; k++)
        if (plane_ref(s.rec, 0x230 + 16 * k, s.lo, s.hi) > 0) return BoxCull::out_planes_b;
    return BoxCull::visible;
}

void fill(Scene& s, bool quantised) {
    auto r = [&](float lo, float hi) { return quantised ? qrand(lo, hi, 9) : frand(lo, hi); };
    std::memset(&s, 0, sizeof s);
    for (int k = 0; k < 3; k++) {
        s.lo[k] = r(-4, 0);
        s.hi[k] = r(0, 4);
    }
    s.lo[3] = s.hi[0];
    for (int k = 0; k < 3; k++) {
        // inner / outer bounds: mostly passing, sometimes not
        put(s.rec, 0x25c + 4 * k, s.lo[k] + r(-0.5f, 4));
        put(s.rec, 0x250 + 4 * k, r(-4, 0));
        put(s.view, 0x80 + 4 * k, r(-1, 4));
    }
    for (int p = 0; p < 6; p++) {
        const uint32_t off = p < 4 ? 0x1f0 + 16 * p : 0x230 + 16 * (p - 4);
        for (int k = 0; k < 3; k++) put(s.rec, off + 4 * k, r(-1, 1));
        put(s.rec, off + 12, r(-3, 3));
    }
}

void matches_the_reference() {
    int counts[6] = {};
    for (int round = 0; round < 400000; round++) {
        Scene s;
        fill(s, (round & 1) != 0);
        const BoxCull got = math::frustum_box(s.rec, s.view, s.lo, s.lo[3], s.hi);
        counts[(int)got]++;
        if (got == BoxCull::give_up) continue;
        const BoxCull want = reference(s);
        if (got != want) std::fprintf(stderr, "round %d: got %d want %d\n", round, (int)got, (int)want);
        CHECK(got == want);
    }
    // every outcome is reached, and the kernel answers almost always (give-ups are values the exactness rules do not cover)
    for (int k = 1; k < 6; k++) CHECK(counts[k] > 1000);
    CHECK(counts[0] < 20000);
}

void each_stage_alone() {
    Scene s;
    fill(s, false);
    // make everything pass: bounds far inside, planes far from the box (distance negative)
    for (int k = 0; k < 3; k++) {
        put(s.rec, 0x25c + 4 * k, 100.0f);
        put(s.rec, 0x250 + 4 * k, -100.0f);
        put(s.view, 0x80 + 4 * k, 100.0f);
    }
    for (int p = 0; p < 6; p++) {
        const uint32_t off = p < 4 ? 0x1f0 + 16 * p : 0x230 + 16 * (p - 4);
        put(s.rec, off, 1.0f), put(s.rec, off + 4, 0.0f), put(s.rec, off + 8, 0.0f), put(s.rec, off + 12, -1000.0f);
    }
    CHECK(math::frustum_box(s.rec, s.view, s.lo, s.lo[3], s.hi) == BoxCull::visible);
    Scene t = s;
    put(t.rec, 0x260, s.lo[1] - 1.0f);   // inner bound of y below the box
    CHECK(math::frustum_box(t.rec, t.view, t.lo, t.lo[3], t.hi) == BoxCull::out_inner);
    t = s;
    put(t.view, 0x88, -200.0f);   // view's z below the outer bound
    CHECK(math::frustum_box(t.rec, t.view, t.lo, t.lo[3], t.hi) == BoxCull::out_outer);
    for (int p = 0; p < 3; p++) {   // plane p outside: x >= 0 so the low corner decides: d + lo.x > 0
        t = s;
        put(t.rec, 0x1f0 + 16 * p + 12, 1000.0f);
        CHECK(math::frustum_box(t.rec, t.view, t.lo, t.lo[3], t.hi) == BoxCull::out_planes_a);
    }
    t = s;   // the dropped fourth plane at 0x220 never rejects
    put(t.rec, 0x220 + 12, 1000.0f);
    CHECK(math::frustum_box(t.rec, t.view, t.lo, t.lo[3], t.hi) == BoxCull::visible);
    for (int p = 0; p < 2; p++) {
        t = s;
        put(t.rec, 0x230 + 16 * p + 12, 1000.0f);
        CHECK(math::frustum_box(t.rec, t.view, t.lo, t.lo[3], t.hi) == BoxCull::out_planes_b);
    }
    // a negative x component picks the high corner: d + hi.x * nx
    t = s;
    put(t.rec, 0x1f0, -1.0f);
    put(t.rec, 0x1f0 + 12, 0.0f);
    put(t.rec, 0x1f0 + 12, -s.hi[0] * 1.0f * -1.0f - 1.0f + 1.0f);   // d = hi.x: v = -hi.x, sum 0: not rejected (needs > 0)
    CHECK(math::frustum_box(t.rec, t.view, t.lo, t.lo[3], t.hi) == BoxCull::visible);
    put(t.rec, 0x1f0 + 12, s.hi[0] + 0.5f);   // outside by 0.5
    CHECK(math::frustum_box(t.rec, t.view, t.lo, t.lo[3], t.hi) == BoxCull::out_planes_a);
}

void gives_up() {
    Scene s;
    fill(s, false);
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity(), sub = 1e-40f;
    const uint32_t offs[] = {0x1f0, 0x1f8, 0x20c, 0x220, 0x22c, 0x230, 0x24c, 0x250, 0x258, 0x25c, 0x264};
    for (float bad : {nan, inf, -inf, sub}) {
        for (uint32_t o : offs) {
            Scene t = s;
            // every stage passes, so each value is read (the tests reach it)
            for (int k = 0; k < 3; k++) {
                put(t.rec, 0x25c + 4 * k, 100.0f);
                put(t.rec, 0x250 + 4 * k, -100.0f);
                put(t.view, 0x80 + 4 * k, 100.0f);
            }
            for (int p = 0; p < 6; p++) {
                const uint32_t off = p < 4 ? 0x1f0 + 16 * p : 0x230 + 16 * (p - 4);
                put(t.rec, off, 1.0f), put(t.rec, off + 4, 0.0f), put(t.rec, off + 8, 0.0f), put(t.rec, off + 12, -1000.0f);
            }
            if (o == 0x264) continue;   // (read by the guest's lane load only to be overwritten: the lane is the third of the inner bound)
            put(t.rec, o, bad);
            const BoxCull got = math::frustum_box(t.rec, t.view, t.lo, t.lo[3], t.hi);
            CHECK(got == BoxCull::give_up || (o == 0x25c && got == BoxCull::out_inner) || (o == 0x250 && got == BoxCull::out_outer));
            CHECK(got != BoxCull::visible);
        }
        Scene t = s;
        for (int k = 0; k < 3; k++) {
            put(t.rec, 0x25c + 4 * k, 100.0f), put(t.rec, 0x250 + 4 * k, -100.0f), put(t.view, 0x80 + 4 * k, 100.0f);
        }
        for (int p = 0; p < 6; p++) {
            const uint32_t off = p < 4 ? 0x1f0 + 16 * p : 0x230 + 16 * (p - 4);
            put(t.rec, off, 1.0f), put(t.rec, off + 4, 0.0f), put(t.rec, off + 8, 0.0f), put(t.rec, off + 12, -1000.0f);
        }
        float lo[4] = {t.lo[0], t.lo[1], t.lo[2], t.lo[3]}, hi[3] = {t.hi[0], t.hi[1], t.hi[2]};
        lo[1] = bad;
        CHECK(math::frustum_box(t.rec, t.view, lo, lo[3], hi) == BoxCull::give_up);
        lo[1] = t.lo[1];
        hi[2] = bad;
        CHECK(math::frustum_box(t.rec, t.view, lo, lo[3], hi) == BoxCull::give_up);
        // the high corner of the first float word (the lane after lo[2]) too
        CHECK(math::frustum_box(t.rec, t.view, t.lo, bad, t.hi) == BoxCull::give_up);
    }
}

void fma_agrees_with_fmaf() {
    // the kernel's fused steps go through binary64 (Exact.h); on every case it answers it must equal std::fmaf
    int answered = 0;
    for (int round = 0; round < 2000000; round++) {
        math::Guard g;
        const float w = qrand(-8, 8, 33), a = qrand(-4, 4, 17), b = qrand(-4, 4, 17);
        const float v = g.fma(w, a, b);
        if (!g.ok) continue;
        answered++;
        CHECK(math::bits(v) == math::bits(std::fmaf(a, b, w)));
    }
    CHECK(answered > 1000000);
}

}   // namespace

int main() {
    matches_the_reference();
    each_stage_alone();
    gives_up();
    fma_agrees_with_fmaf();
    std::puts("cull: ok");
    return 0;
}
