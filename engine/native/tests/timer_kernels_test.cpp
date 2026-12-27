// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the P16 timer kernel (hl/math/TimerKernels.h) with no game. The reference is written in another shape:
// one explicit call per timer and family (no mode table), the guest's order of the flag tests. An answered call must give the
// reference's bits, store set, +0x48 / +0x49 bytes and result; a call the reference declines (a NaN, infinity or subnormal input or
// step, or a subnormal difference) must decline and leave the output untouched. The replay check (host/hl_b2p16.c) is the proof
// against the guest.
//
// Build and run (game-free):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/timer_kernels_test.cpp \
//       engine/native/src/math/TimerKernels.cpp engine/native/src/c/hl_b2p16.cpp -o timer_kernels_test && ./timer_kernels_test
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include "hl/c/hl_b2p16.h"
#include "hl/math/Exact.h"
#include "hl/math/TimerKernels.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

static int failures = 0;
#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            failures++;                                                             \
        }                                                                           \
    } while (0)

namespace {

struct Ref {
    bool answered;
    float r[12];
    uint32_t store;
    uint8_t b48, b49;
    uint32_t store48, ret;
};

bool usable(float f) { return std::isnormal(f) || f == 0.0f; }

// the reference: the guest's flow, one line per timer
Ref reference(const float v[12], float step, uint32_t flag1_raw, uint32_t flag2_raw, uint8_t old48) {
    Ref o{};
    o.answered = false;
    for (int i = 0; i < 12; i++)
        if (!usable(v[i])) return o;
    if (!usable(step)) return o;
    const bool flag1 = (flag1_raw & 1u) != 0, flag2 = (flag2_raw & 1u) != 0;
    bool active = false;
    for (int i = 0; i < 12; i++) {
        o.r[i] = v[i];
        if (v[i] > 0.0f) active = true;
    }
    bool decline = false;
    // d = t - step, declining a subnormal difference (the Arm and x86 flush rules)
    auto diff = [&](int i) {
        const float d = v[i] - step;
        if (d != 0.0f && !std::isnormal(d)) decline = true;
        return d;
    };
    // clamp and keep of one timer, written only when it is above zero
    auto clamp = [&](int i) {
        if (!(v[i] > 0.0f)) return;
        const float d = diff(i);
        o.r[i] = d < 0.0f ? 0.0f : d;
        o.store |= 1u << i;
    };
    auto keep = [&](int i) {
        if (!(v[i] > 0.0f)) return;
        const float d = diff(i);
        o.r[i] = d < 0.0f ? v[i] : d;
        o.store |= 1u << i;
    };
    uint8_t b49 = 0;
    if (!flag1 && !flag2) {
        for (int i = 0; i <= 10; i++) clamp(i);
        if (v[5] > 0.0f) b49 = o.r[5] == 0.0f ? 1 : 0;
        keep(11);
        if (v[11] > 0.0f && o.r[11] == 0.0f) b49 = 1;
    } else if (!flag1 && flag2) {
        clamp(0);
        clamp(1);
        clamp(4);
        clamp(5);
        if (v[5] > 0.0f) b49 = o.r[5] == 0.0f ? 1 : 0;
        clamp(6);
        clamp(7);
        clamp(8);
        keep(10);
    } else if (flag1 && !flag2) {
        clamp(1);
        clamp(2);
        clamp(3);
        clamp(8);
        clamp(9);
        clamp(10);
        keep(11);
        if (v[11] > 0.0f) b49 = o.r[11] == 0.0f ? 1 : 0;
    } else {
        clamp(1);
        clamp(8);
        clamp(10);
    }
    if (decline) return o;
    o.answered = true;
    o.b49 = b49;
    o.b48 = active ? 1 : 0;
    o.store48 = (old48 != o.b48) ? 1u : 0u;
    o.ret = o.store48;
    return o;
}

HlB2P16In make_in(const float v[12], float step, uint32_t flag1, uint32_t flag2, uint8_t b48) {
    HlB2P16In in;
    std::memcpy(in.t, v, sizeof in.t);
    in.step = step;
    in.flag1 = flag1;
    in.flag2 = flag2;
    in.b48 = b48;
    return in;
}

// returns the number of mismatches between the kernel and the reference for one call
int compare(const float v[12], float step, uint32_t flag1, uint32_t flag2, uint8_t old48, int* answered, int* declined) {
    const Ref ref = reference(v, step, flag1, flag2, old48);
    const HlB2P16In in = make_in(v, step, flag1, flag2, old48);
    HlB2P16Out out;
    std::memset(&out, 0x5a, sizeof out);
    HlB2P16Out sentinel;
    std::memset(&sentinel, 0x5a, sizeof sentinel);
    const int rc = timers_step(in, out);
    if (!ref.answered) {
        (*declined)++;
        if (rc != kTimersDeclined) {
            std::printf("expected decline: step %a\n", (double)step);
            return 1;
        }
        if (std::memcmp(&out, &sentinel, sizeof out) != 0) {
            std::printf("declined call wrote its output\n");
            return 1;
        }
        return 0;
    }
    (*answered)++;
    if (rc != kTimersAnswered) {
        std::printf("expected answer, got decline (flag1 %u flag2 %u)\n", (unsigned)flag1, (unsigned)flag2);
        return 1;
    }
    int bad = 0;
    for (int i = 0; i < 12; i++)
        if (hl::math::bits(out.t[i]) != hl::math::bits(ref.r[i])) bad++;
    if (out.store != ref.store) bad++;
    if (out.b49 != ref.b49 || out.b48 != ref.b48) bad++;
    if (out.store48 != ref.store48 || out.ret != ref.ret) bad++;
    if (bad) std::printf("mismatch (flag1 %u flag2 %u old48 %u store %x/%x)\n", (unsigned)flag1, (unsigned)flag2, (unsigned)old48, out.store, ref.store);
    return bad ? 1 : 0;
}

}   // namespace

int main() {
    std::mt19937 rng(2026);
    int answered = 0, declined = 0, mism = 0;

    // hand cases
    {
        const float z[12] = {0};
        mism += compare(z, 0.5f, 0, 0, 0, &answered, &declined);
        mism += compare(z, 0.5f, 0, 0, 1, &answered, &declined);   // active 0, old 1: the byte changes to 0
        float v[12] = {1.0f, 0.5f, 0.25f, 0.5f, 2.0f, 0.5f, 2.0f, 2.0f, 0.5f, 0.5f, 0.5f, 0.5f};
        mism += compare(v, 0.5f, 0, 0, 0, &answered, &declined);   // timer 5 and 11 land on zero
        mism += compare(v, 0.5f, 0, 1, 1, &answered, &declined);   // frozen ones kept, active 1 = old
        mism += compare(v, 0.5f, 1, 0, 0, &answered, &declined);   // frozen 0,4..7 kept
        mism += compare(v, 0.5f, 1, 1, 0, &answered, &declined);
        mism += compare(v, 0.5f, 2, 0, 0, &answered, &declined);   // bit 1 only: the same as 0
        mism += compare(v, 0.5f, 0, 2, 0, &answered, &declined);
        mism += compare(v, 0.5f, 3, 1, 1, &answered, &declined);   // bit 0 of both
        float w[12] = {0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f};
        mism += compare(w, 0.5f, 0, 0, 0, &answered, &declined);   // all below the step: clamp to zero
        mism += compare(w, 0.25f, 0, 0, 1, &answered, &declined);  // all exactly the step: zero
        float keep[12] = {0};
        keep[11] = 0.125f;
        mism += compare(keep, 0.5f, 0, 0, 0, &answered, &declined);   // keep: the original value
        mism += compare(keep, 0.5f, 1, 0, 0, &answered, &declined);
        keep[11] = 0.5f;
        mism += compare(keep, 0.5f, 0, 0, 0, &answered, &declined);   // keep landing on zero
        mism += compare(keep, 0.5f, 1, 0, 0, &answered, &declined);
        float nan[12] = {0};
        nan[3] = NAN;
        mism += compare(nan, 0.5f, 0, 0, 0, &answered, &declined);
        float inf[12] = {0};
        inf[7] = INFINITY;
        mism += compare(inf, 0.5f, 0, 0, 0, &answered, &declined);
        float sub[12] = {0};
        sub[2] = 1e-40f;
        mism += compare(sub, 0.5f, 0, 0, 0, &answered, &declined);
        float subdiff[12] = {0};
        subdiff[4] = 1.0f + 1e-7f;
        mism += compare(subdiff, 1.0f, 0, 0, 0, &answered, &declined);   // difference 1.19e-7 is normal: answered
        float tiny[12] = {0};
        tiny[4] = 1.0f;
        mism += compare(tiny, 1.0f - 1e-7f, 0, 0, 0, &answered, &declined);   // a difference 1.2e-7 : answered, normal
        mism += compare(tiny, std::nextafter(1.0f, 2.0f) * 0.0f + 1e-40f, 0, 0, 0, &answered, &declined);   // subnormal step: declined
    }

    // random cases: values from a grid that makes exact hits likely, with some free floats; steps from a few values
    const float steps[] = {0.125f, 0.25f, 0.5f, 1.0f / 60.0f, 2.0f};
    for (int n = 0; n < 300000; n++) {
        float v[12];
        for (int i = 0; i < 12; i++) {
            const int kind = (int)(rng() % 10);
            if (kind < 6) v[i] = (float)((int)(rng() % 25) - 8) * 0.125f;
            else if (kind < 8) v[i] = std::ldexp((float)(rng() % 2000) / 1000.0f - 0.5f, (int)(rng() % 8) - 4);
            else if (kind < 9) v[i] = steps[rng() % 5];
            else v[i] = (rng() % 16 == 0) ? (rng() % 2 ? NAN : INFINITY) : 0.0f;
        }
        const float step = steps[rng() % 5];
        const uint32_t flag1 = (uint32_t)rng(), flag2 = (uint32_t)rng();
        const uint8_t old48 = (uint8_t)((const uint8_t[]){0, 1, 2, 255}[rng() % 4]);
        mism += compare(v, step, flag1, flag2, old48, &answered, &declined);
    }
    std::printf("timer_kernels_test: answered %d declined %d mismatches %d\n", answered, declined, mism);
    if (mism || failures) {
        std::printf("FAILED\n");
        return 1;
    }
    std::printf("PASS\n");
    return 0;
}
