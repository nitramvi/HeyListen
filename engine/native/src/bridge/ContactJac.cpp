// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the contact Jacobian set-up of the narrow phase (guest 0x81779980) as a native unit. The body is the guest
// function's, generated (tools/native/gen_native_body.py, ContactJacBody.inc) onto the register machine of hl/physics/Machine.h:
// the arithmetic in the guest's order under the rules of hl/math/Exact.h, the guest's registers as locals, its stores kept and
// written only when the whole call is answered. Everything that is not the function's own code is declined: the call out of
// the contact-modifier loop (a modifier whose mask meets the pair's), the bounding-box helper's call and its jump table
// (deferred-list bit 4), a point count outside 0..4 (the function's temporary arrays hold four), an FPCR with more than FZ.
// This file is a bridge: it knows the guest's addresses and layouts (docs/native-engine/b2-g1.md).
#include "hl/c/hl_jac.h"

#include <cstring>

#include "hl/physics/Machine.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#pragma clang diagnostic ignored "-Wunused-label"
#endif

namespace {

using hl::physics::Machine;
using hl::physics::Why;

#if defined(__has_include) && !defined(HL_JAC_NO_BODY)
#if __has_include("ContactJacBody.inc")
#define HL_JAC_HAS_BODY 1
#endif
#endif

#ifdef HL_JAC_HAS_BODY
bool body(Machine& m) {
#include "ContactJacBody.inc"
L_dec:
    return false;
L_end:
    return m.ok();
}
#else
// The generated body is a mechanical port of game code and is never committed (git-ignored): without it the unit declines every call.
bool body(Machine& m) {
    m.why = Why::callout;
    m.where = 0;
    return false;
}
#endif

}   // namespace

extern "C" int hl_jac_run(const hl_jac_in* in, hl_jac_out* out) {
    std::memset(out, 0, sizeof *out);
    constexpr uint64_t kFz = 1ull << 24;
    if (in->fpcr & ~kFz) {
        out->why = HL_JAC_STATE;
        out->where = 1;
        return 0;
    }
    Machine m((in->fpcr & kFz) != 0, in->mem, in->sp);
    for (int i = 0; i < 31; i++) m.x[i] = in->x[i];
    m.x[31] = in->sp;
    for (int i = 0; i < 32; i++) m.v[i] = _mm_castsi128_ps(_mm_set_epi64x((long long)in->v[i][1], (long long)in->v[i][0]));
    const int32_t n = (int32_t)m.ld32(m.x[2] + 0x58);
    if (n < 0 || n > 4) {
        out->why = HL_JAC_STATE;
        out->where = 2;
        return 0;
    }
    m.set_rec(m.ld64(in->sp + 0x28));
    m.set_sol(m.ld64(m.x[4] + 0x20));
    hl::math::last_why = hl::math::Why::none;
    const bool done = body(m);
    if (!done) {
        out->why = m.why == Why::none ? HL_JAC_VALUE : (int)m.why - (int)Why::value + HL_JAC_VALUE;
        if (m.why == Why::callout) out->why = HL_JAC_CALLOUT;
        if (m.why == Why::loop) out->why = HL_JAC_LOOP;
        if (m.why == Why::store) out->why = HL_JAC_STORE;
        if (m.why == Why::none) out->why = HL_JAC_VALUE;
        out->where = m.where;
        out->guard = (int)hl::math::last_why;
        std::memcpy(out->guard_values, hl::math::last_why_values, sizeof out->guard_values);
        return 0;
    }
    m.commit([&](uint64_t a, const uint8_t* p, uint32_t len) { in->store(in->user, a, p, len); });
    out->fpsr_or = m.fpsr_or;
    return 1;
}
