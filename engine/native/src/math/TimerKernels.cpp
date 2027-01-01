// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the timer step of hl/math/TimerKernels.h, each float operation guarded by hl/math/Exact.h.
#include "hl/math/TimerKernels.h"

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

// What the step does to a timer that is above zero: nothing but the active flag (frozen), t - step clamped at zero (clamp), or
// t - step, but t itself when that is below zero (keep).
enum class Mode : uint8_t { frozen, clamp, keep };

// The byte at +0x49 after the step, by family.
enum class Expiry : uint8_t {
    none,            // always 0
    fifth,           // 1 when timer 5 was counted down and landed on zero, else 0
    fifth_eleventh,  // as fifth, and 1 as well when timer 11 (kept) landed on zero
    eleventh,        // 1 when timer 11 (kept) landed on zero, else 0
};

struct Family {
    Mode mode[HL_B2P16_TIMERS];
    Expiry expiry;
};

constexpr Mode C = Mode::clamp, K = Mode::keep, F = Mode::frozen;

// The families by the flag bits, index (flag1 << 1) | flag2: (0,0), (0,1), (1,0), (1,1).
constexpr Family kFamily[4] = {
    {{C, C, C, C, C, C, C, C, C, C, C, K}, Expiry::fifth_eleventh},   // (0,0)
    {{C, C, F, F, C, C, C, C, C, F, K, F}, Expiry::fifth},            // (0,1)
    {{F, C, C, C, F, F, F, F, C, C, C, K}, Expiry::eleventh},         // (1,0)
    {{F, C, F, F, F, F, F, F, C, F, C, F}, Expiry::none},             // (1,1)
};

}   // namespace

int timers_step(const HlB2P16In& in, HlB2P16Out& out) {
    Guard g;
    const float step = g.in(in.step);
    float t[HL_B2P16_TIMERS];
    for (int i = 0; i < HL_B2P16_TIMERS; i++) t[i] = g.in(in.t[i]);
    if (!g.ok) return kTimersDeclined;

    const Family& fam = kFamily[((in.flag1 & 1u) << 1) | (in.flag2 & 1u)];

    // the active flag: any timer above zero before the step, frozen ones included
    bool active = false;
    for (int i = 0; i < HL_B2P16_TIMERS; i++)
        if (t[i] > 0.0f) active = true;

    // the new values of the timers that the step writes; everything is decided before the caller stores anything
    float r[HL_B2P16_TIMERS];
    uint32_t store = 0;
    for (int i = 0; i < HL_B2P16_TIMERS; i++) {
        r[i] = t[i];
        if (fam.mode[i] == Mode::frozen || !(t[i] > 0.0f)) continue;
        const float d = g.sub(t[i], step);
        if (fam.mode[i] == Mode::clamp) r[i] = d < 0.0f ? 0.0f : d;
        else r[i] = d < 0.0f ? t[i] : d;
        store |= 1u << i;
    }
    if (!g.ok) return kTimersDeclined;

    // the byte at +0x49: 1 when the expiry test of the family holds
    const bool fifth_hit = t[5] > 0.0f && r[5] == 0.0f;
    const bool eleventh_hit = t[11] > 0.0f && r[11] == 0.0f;
    uint8_t b49 = 0;
    switch (fam.expiry) {
        case Expiry::none: break;
        case Expiry::fifth: b49 = fifth_hit ? 1 : 0; break;
        case Expiry::fifth_eleventh: b49 = (fifth_hit || eleventh_hit) ? 1 : 0; break;
        case Expiry::eleventh: b49 = eleventh_hit ? 1 : 0; break;
    }

    // the byte at +0x48 is written only when it differs from the active flag; the result says whether it did
    const uint8_t now48 = active ? 1 : 0;
    const uint32_t changed = in.b48 != now48 ? 1u : 0u;

    for (int i = 0; i < HL_B2P16_TIMERS; i++) out.t[i] = r[i];
    out.store = store;
    out.b49 = b49;
    out.b48 = now48;
    out.store48 = changed;
    out.ret = changed;
    return kTimersAnswered;
}

}   // namespace hl::math
