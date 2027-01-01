// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the P02 kernels (hl/math/SmallKernels.h) with no game. Each is compared with a plain scalar reference
// (std::fmaf for the fused steps) on random ordinary values: an answered call must give the reference's bits; a call with a NaN,
// infinity or subnormal input must decline (2). The replay check of the translated functions (host/hl_b2p02.c) is the proof
// against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "hl/c/hl_b2p02.h"
#include "hl/math/Exact.h"
#include "hl/math/SmallKernels.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {
uint64_t rs = 0x1234567899abcdefull;
uint32_t rnd() { rs = rs * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(rs >> 33); }
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }
// a random ordinary float, with some round values so that equal / tied operands occur
float val() {
    switch (rnd() % 6) {
        case 0: return (float)(int)(rnd() % 7) - 3.0f;
        case 1: return frnd(-1000.0f, 1000.0f);
        case 2: return frnd(-1.0f, 1.0f);
        case 3: return 0.0f;
        default: return frnd(-20.0f, 20.0f);
    }
}
float bad() {
    const uint32_t k[] = {0x7fc00000u, 0x7f800000u, 0xff800000u, 0x00000001u, 0x80400000u, 0x7f800001u};
    return f32(k[rnd() % 6]);
}
void put(uint8_t* p, int i, float f) { std::memcpy(p + i * 4, &f, 4); }
float get(const uint8_t* p, int i) { float f; std::memcpy(&f, p + i * 4, 4); return f; }
bool ordinary_all(const uint8_t* p, int n) {
    for (int i = 0; i < n; i++) if (!ordinary(get(p, i))) return false;
    return true;
}

void test_box() {
    int answered = 0, yes = 0;
    for (int it = 0; it < 200000; it++) {
        uint8_t a[48], b[48];
        for (int i = 0; i < 12; i++) {
            put(a, i, val());
            put(b, i, rnd() % 3 ? get(a, i) + frnd(-0.01f, 0.01f) : val());
        }
        const float eps = rnd() % 4 ? frnd(0.0f, 0.02f) : val();
        if (rnd() % 20 == 0) put(rnd() & 1 ? a : b, rnd() % 12, bad());
        int w = -1;
        const int why = hl_b2p02_box_within(a, b, eps, &w);
        bool ok = ordinary_all(a, 12) && ordinary_all(b, 12) && ordinary(eps);
        float m[3];
        for (int l = 0; l < 4; l++) {
            float best = 0;
            for (int r = 0; r < 3; r++) {
                const float d = std::fabs(get(b, r * 4 + l) - get(a, r * 4 + l));
                if (ok && d != 0.0f && !big(d)) ok = false;
                if (r == 0 || d > best) best = d;
            }
            if (l < 3) m[l] = best;
        }
        if (!ok) { CHECK(why == 2 && w == -1); continue; }
        CHECK(why == 0);
        answered++;
        const int ref = (eps >= m[0] && eps >= m[1] && eps >= m[2]) ? 1 : 0;
        CHECK(w == ref);
        yes += ref;
    }
    CHECK(answered > 100000 && yes > 1000 && yes < answered - 1000);
}

void test_transpose() {
    for (int it = 0; it < 100000; it++) {
        uint8_t m[64], t[12];
        for (int i = 0; i < 16; i++) put(m, i, rnd() % 50 == 0 ? bad() : val());   // (a bad lane is moved untouched)
        for (int i = 0; i < 3; i++) put(t, i, val());
        float out[12], ref[12];
        const bool with = rnd() & 1;
        for (int c = 0; c < 3; c++) {
            for (int r = 0; r < 4; r++) ref[c * 4 + r] = get(m, r * 4 + c);
        }
        bool ok = true;
        if (with) {
            for (int c = 0; c < 3; c++) {
                const float a = get(m, 12 + c), b = get(t, c);
                const float s = a + b;
                if (!ordinary(a) || !(big(s) || s == 0.0f)) ok = false;
                ref[c * 4 + 3] = s;
            }
        }
        const int why = hl_b2p02_transpose(m, with ? t : nullptr, out);
        if (!ok) { CHECK(why == 2); continue; }
        CHECK(why == 0);
        CHECK(!std::memcmp(out, ref, 48));
    }
}

// the reference of the mode function, the guest's pairs of compares written as selects
float sel2(float a, float b, bool a_wins) { return a_wins ? a : b; }
float extent_ref(const float* v) {
    const float c = sel2(v[0], v[2], v[0] > v[2]), d = sel2(v[1], v[2], v[1] > v[2]);
    return sel2(c, d, v[0] > v[1]);
}
float length_ref(const float* v) {
    float s = v[0] * v[0];
    s = std::fmaf(v[1], v[1], s);
    s = std::fmaf(v[2], v[2], s);
    return std::sqrt(s);
}

void test_size() {
    int answered = 0, declined = 0;
    for (int it = 0; it < 400000; it++) {
        uint8_t v[12];
        for (int i = 0; i < 3; i++) put(v, i, val());
        float scale = rnd() % 3 ? frnd(0.0f, 4.0f) : val();
        if (rnd() % 40 == 0) { if (rnd() & 1) put(v, rnd() % 3, bad()); else scale = bad(); }
        const bool hf = rnd() & 1, hc = rnd() % 5 != 0;
        const uint32_t sel = rnd() % 8;
        const int32_t mode = rnd() % 4 ? (int32_t)(rnd() % 11) - 1 : (int32_t)rnd();
        uint32_t bits_out = 0;
        const int why = hl_b2p02_size(hf, sel, hc, mode, v, scale, &bits_out);
        const float* x = reinterpret_cast<const float*>(v);   // (v is only used through memcpy below)
        float f[3];
        std::memcpy(f, v, 12);
        (void)x;
        float r;
        bool nan_free = true;
        for (float q : f) if (!ordinary(q)) nan_free = false;
        const bool sc_ok = ordinary(scale);
        // which operands the guest reads for each way
        int way;   // 0 extent*s, 1 clamp, 2 length*s, 3 extent+s, 4 length+s, 5 (x+s)+y, 6 s
        float cap = 0;
        if (hf && sel == 1) way = 4;
        else if (hf && sel == 0) way = 3;
        else if (!hc) way = 0;
        else switch (mode) {
            case 1: way = 1; cap = 10.0f; break;
            case 0: way = 1; cap = 100.0f; break;
            case 2: way = 1; cap = 2.0f; break;
            case 4: way = 2; break;
            case 5: way = 3; break;
            case 6: way = 4; break;
            case 7: way = 5; break;
            case 8: way = 6; break;
            default: way = 0;
        }
        bool in_ok = way == 6 ? true : sc_ok;
        if (way == 5) in_ok = in_ok && ordinary(f[0]) && ordinary(f[1]);
        else if (way != 6) in_ok = in_ok && nan_free;
        switch (way) {
            case 0: r = extent_ref(f) * scale; break;
            case 1: { const float e = extent_ref(f); r = (e > cap ? cap : e) * scale; break; }
            case 2: r = length_ref(f) * scale; break;
            case 3: r = extent_ref(f) + scale; break;
            case 4: r = length_ref(f) + scale; break;
            case 5: r = (f[0] + scale) + f[1]; break;
            default: r = scale; break;
        }
        if (way != 6 && in_ok && !(big(r) || is_zero(r))) in_ok = false;
        if (in_ok && (way == 2 || way == 4)) {   // an intermediate of the length that is tiny or huge also declines
            const float a = f[0] * f[0];
            const float b = (float)((double)f[1] * f[1] + a), c = (float)((double)f[2] * f[2] + b);
            if (!(big(a) || is_zero(a)) || !(big(b) || is_zero(b)) || !(big(c) || is_zero(c))) in_ok = false;
        }
        if (in_ok && (way == 0 || way == 1 || way == 3)) {}
        if (!in_ok) { declined++; CHECK(why == 2); continue; }
        CHECK(why == (way == 6 ? 1 : 0));
        answered++;
        CHECK(bits_out == bits(r));
    }
    CHECK(answered > 200000 && declined > 100);
}

void test_table() {
    for (int it = 0; it < 200000; it++) {
        const uint32_t count = rnd() % 12, stride = rnd() % 14, row = rnd() % 12;
        const uint64_t sel6 = rnd() % 64;
        const int64_t got = hl_b2p02_table_index(count, stride, row, sel6);
        const uint32_t col = sel6 < 13 ? (uint32_t)sel6 : 0;
        int64_t ref = 0;
        if (count > row && col < stride) ref = (int32_t)(stride * row + col);
        CHECK(got == ref);
        const uint32_t b = rnd() % 4 == 0 ? rnd() : bits(val());
        const bool rep = rnd() & 1;
        const uint32_t post = hl_b2p02_table_post(b, row, rep, 0x3d75c28fu);
        const float f = f32(b);
        const bool negative_nonzero_finite = std::signbit(f) && std::isfinite(f) && std::fabs(f) > 0.0f;
        const bool keep = negative_nonzero_finite || std::isinf(f);
        const uint32_t want = (!keep && row >= 6 && row <= 8 && rep) ? 0x3d75c28fu : b;
        CHECK(post == want);
    }
}
}   // namespace

int main() {
    test_box();
    test_transpose();
    test_size();
    test_table();
    std::puts("small_kernels_test: ok");
    return 0;
}
