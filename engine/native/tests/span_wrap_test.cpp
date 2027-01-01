// Copyright (C) 2026 Sacrappy

// Game-free differential test of hl/math/SpanWrap.h (0x814ee4a0's key selection and its result). The reference below is written from the
// meaning of the function in plain float operations with std::fma for the guest's fused operations (one rounding, the same as Arm's); the
// kernel's Guard-based fused sums are checked against it where the kernel answers. Build: see docs/native-engine/b2-p12.md.
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>

#include "hl/math/SpanWrap.h"

using hl::math::span_key;
using hl::math::span_result;
using hl::math::SpanIn;
using hl::math::SpanKey;

namespace {

struct Ref {
    bool ok;
    float x, addend;
};

// the reference: inside the span the key; outside, the side's mode folds it; the fold uses the whole count and the fused rest
Ref ref_key(uint16_t flags, float lo, float hi, float k, float addend, float t) {
    if (lo <= t && t <= hi) return {true, t, addend};
    const float s3 = lo - t;
    const bool below = s3 > 0.0f;
    const int mode = below ? (flags >> 8) & 3 : (flags >> 12) & 3;
    if (mode == 0) return {true, below ? lo : hi, addend};
    const float d = below ? s3 : t - hi;
    const float L = hi - lo;
    const float whole = d / L;
    if (!(std::fabs(whole) < 1073741824.0f)) return {false, 0, 0};
    const int32_t q = (int32_t)whole;
    const float qf = (float)q;
    const float r = std::fma(-L, qf, d);
    int side;
    if (mode == 1) {
        side = 1;
    } else if (mode == 2) {
        side = q & 1;
    } else {
        const float p = k * (float)(q + 1);
        addend = below ? addend + -p : addend + p;
        side = 1;
    }
    const bool from_lo = side == (below ? 0 : 1);
    return {true, from_lo ? lo + r : hi - r, addend};
}

int failures = 0;

void check(bool c, const char* what) {
    if (!c) {
        std::printf("FAIL %s\n", what);
        failures++;
    }
}

bool same(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }

// a hand case: the kernel and the value worked out by hand
void hand(uint16_t flags, float lo, float hi, float k, float addend, float t, float want_x, float want_addend, const char* name) {
    SpanIn in{flags, lo, hi, k, addend, t};
    SpanKey o{};
    const int st = span_key(in, o);
    char buf[160];
    std::snprintf(buf, sizeof buf, "hand %s: answered", name);
    check(st == 1, buf);
    if (st != 1) return;
    std::snprintf(buf, sizeof buf, "hand %s: key %g (want %g)", name, (double)o.x, (double)want_x);
    check(same(o.x, want_x), buf);
    std::snprintf(buf, sizeof buf, "hand %s: addend %g (want %g)", name, (double)o.addend, (double)want_addend);
    check(same(o.addend, want_addend), buf);
}

uint16_t fl(int lowmode, int highmode, int table = 0) {   // bits 8-9 below, 12-13 above, bits 2-7 the table slot
    return (uint16_t)((lowmode & 3) << 8 | (highmode & 3) << 12 | (table & 0xff) << 2);
}

}   // namespace

int main() {
    // hand cases (span [0, 10])
    hand(fl(0, 1), 0, 10, 5, 2, 12, 2, 2, "loop above");             // 12 -> 2
    hand(fl(0, 2), 0, 10, 5, 2, 12, 8, 2, "bounce above, first pass"); // 12 -> 10 - 2
    hand(fl(0, 2), 0, 10, 5, 2, 25, 5, 2, "bounce above, second pass"); // 25 -> 5
    hand(fl(0, 3), 0, 10, 5, 2, 12, 2, 7, "offset above, one period");   // addend + 5
    hand(fl(1, 0), 0, 10, 5, 2, -3, 7, 2, "loop below");              // -3 -> 7
    hand(fl(2, 0), 0, 10, 5, 2, -3, 3, 2, "bounce below");            // -3 -> 3
    hand(fl(3, 0), 0, 10, 5, 2, -3, 7, -3, "offset below");           // addend - 5
    hand(fl(0, 0), 0, 10, 5, 2, 12, 10, 2, "clamp above");
    hand(fl(0, 0), 0, 10, 5, 2, -4, 0, 2, "clamp below");
    hand(fl(0, 0), 0, 10, 5, 2, 4, 4, 2, "inside");

    // declines: NaN key, zero span, huge count
    {
        SpanIn in{fl(1, 1), 0, 10, 5, 2, NAN};
        SpanKey o{};
        check(span_key(in, o) == 2, "decline: NaN key");
        SpanIn z{fl(1, 1), 5, 5, 5, 2, 6};
        check(span_key(z, o) == 2, "decline: zero span");
        SpanIn big{fl(1, 1), 0, 1, 5, 2, 1e9f};
        check(span_key(big, o) == 2, "decline: count beyond 2^30");
        // the result step never declines: a NaN, an infinity, a subnormal or an overflowing table result gets Arm's answer and flags
        uint32_t fl = 0;
        auto bb = [](float f) { return std::bit_cast<uint32_t>(f); };
        check(span_result(0x7fc00000u, bb(1), bb(1), false, &fl) == 0x7fc00000u && fl == 0, "total: quiet NaN result passes through");
        fl = 0;
        check(span_result(0x7f800001u, bb(1), bb(1), false, &fl) == 0x7fc00001u && fl == 1, "total: signalling NaN quieted, IOC");
        fl = 0;
        check(span_result(0x7f800000u, 0, bb(1), false, &fl) == 0x7fc00000u && fl == 1, "total: inf * 0 is the default NaN, IOC");
        fl = 0;
        check(span_result(bb(1e30f), bb(1e30f), bb(1), false, &fl) == 0x7f800000u && fl == 0x14, "total: overflow is inf, OFC | IXC");
        fl = 0;
        check(span_result(bb(1e-30f), bb(1e-30f), bb(1), true, &fl) == bb(1) && fl == 0x10, "total: a tiny product added to 1: 1, inexact only");
    }

    // random differential cases
    std::mt19937 rng(20261206u);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    long answered = 0, compared = 0, mismatch = 0, declined = 0, results = 0;
    for (int it = 0; it < 400000; it++) {
        const float lo = U(rng) * 10.0f;
        float hi = lo + std::fabs(U(rng)) * 20.0f + 0.01f;
        if (it % 7 == 0) hi = lo - std::fabs(U(rng)) * 5.0f;   // an inverted span sometimes
        const float spread = (std::fabs(hi - lo) + 1.0f) * 3.0f;
        float t = lo + (U(rng) * 0.5f + 0.5f) * (hi - lo) * 0.9f;
        if (it % 3 == 0) t = lo + U(rng) * spread;
        const float k = U(rng) * 4.0f;
        const float addend = U(rng) * 3.0f;
        const uint16_t flags = (uint16_t)(rng() & 0xffffu & ~0x4000u);
        SpanIn in{flags, lo, hi, k, addend, t};
        SpanKey o{};
        const int st = span_key(in, o);
        if (st != 1) {
            declined++;
            continue;
        }
        answered++;
        const Ref r = ref_key(flags, lo, hi, k, addend, t);
        if (!r.ok) {
            mismatch++;
            continue;
        }
        compared++;
        if (!same(o.x, r.x) || !same(o.addend, r.addend)) {
            if (mismatch < 5) std::printf("mismatch flags %04x lo %a hi %a k %a addend %a t %a: kernel %a/%a ref %a/%a\n", flags, lo, hi, k, addend, t, o.x, o.addend, r.x, r.addend);
            mismatch++;
        }
        // the result: addend + r * scale, the table result taken as the key itself
        {
            uint32_t fl = 0;
            const uint32_t got = span_result(std::bit_cast<uint32_t>(o.x), std::bit_cast<uint32_t>(k), std::bit_cast<uint32_t>(o.addend), false, &fl);
            const float want = std::fma(o.x, k, o.addend);
            if (std::isnormal(want) || want == 0.0f) {   // (outside it the reference's flags and flush differ by design: arm_fma_test.cpp covers those)
                results++;
                if (!same(std::bit_cast<float>(got), want)) {
                    if (mismatch < 5) std::printf("result mismatch\n");
                    mismatch++;
                }
            }
        }
    }
    std::printf("span_wrap: answered %ld compared %ld results %ld declined %ld mismatches %ld\n", answered, compared, results, declined,
                mismatch);
    check(mismatch == 0, "random cases agree with the reference");
    check(compared > 100000, "enough answered cases");
    std::printf(failures ? "span_wrap_test: FAILED (%d)\n" : "span_wrap_test: ok\n", failures);
    return failures ? 1 : 0;
}
