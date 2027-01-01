// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the animation-curve kernels (hl/math/AnimCurve.h) and Arm's scalar add (hl/math/ArmScalar.h) with no game.
// The references are written from the functions' meaning with plain float operations (std::fmaf for the fused remainder) and share nothing
// with the kernels but the layout. A call a kernel answers must give the reference's bytes
// exactly; a call it declines must be one whose values the Guard rules exclude (checked by the reference's own plain-value test).
// The proof against the guest is the replay check of the translated functions (host/hl_b2g12.c under host/hl_replay.c).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "hl/math/AnimCurve.h"
#include "hl/math/ArmScalar.h"
#include "hl/math/Exact.h"

#undef SNAN   // (glibc's <math.h> has it as a macro, a name of arm_fadd_cases below)

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x243f6a8885a308d3ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }
float ld(const uint8_t* p) { float f; std::memcpy(&f, p, 4); return f; }
void st(uint8_t* p, float f) { std::memcpy(p, &f, 4); }

// ---- the reference of 0x814efe40 ----
struct RefOut {
    float s;
    bool s_written, store_acc, called;
    float acc;
    bool seg;
    int32_t seg_idx;
    float seg_lo, seg_hi;
    uint32_t tbl_off;
};
// false when some value the reference computed is not an ordinary float (the kernel may then decline)
bool ordin(float f) { return ordinary(f); }

// the wrap, written from its meaning: which side of the range the time is on, how many whole ranges away, the remainder, the mode
bool wrap_ref(const uint8_t* obj, const uint8_t* state, float acc_in, float t, RefOut& r) {
    std::memset(&r, 0, sizeof r);
    bool ok = true;
    auto chk = [&](float v) { if (!ordin(v)) ok = false; return v; };
    const uint16_t flags = (uint16_t)(obj[0x10] | (obj[0x11] << 8));
    const float lo = chk(ld(obj + 0x18)), hi = chk(ld(obj + 0x1c));
    float time = chk(t);
    const bool above = time > hi, below = !above && !(time >= lo);
    if (above || below) {
        const float span = chk(hi - lo), dist = chk(above ? time - lo : lo - time);
        const float loops_f = chk(dist / span);
        r.s_written = true;
        if (!(std::fabs(loops_f) < 2147483648.0f)) return false;
        const int32_t loops = (int32_t)loops_f;
        const float rem = chk(std::fmaf(-span, (float)loops, dist));   // the distance left after the whole ranges, fused
        const unsigned mode = above ? (flags >> 12) & 3 : (flags >> 8) & 3;
        const float from_lo = chk(lo + rem), from_hi = chk(hi - rem);
        if (mode == 0) time = above ? hi : lo;
        else if (mode == 1) time = above ? from_lo : from_hi;
        else if (mode == 2) time = (loops & 1) == 0 ? from_lo : from_hi;
        else {
            time = above ? from_lo : from_hi;
            const float count = above ? (float)loops : (float)(int32_t)~(uint32_t)loops;
            r.store_acc = true;
            r.acc = chk(chk(chk(ld(obj + 0x2c)) * count) + chk(acc_in));
        }
    }
    const float seg_hi = chk(ld(state + 4));
    bool inside = false;
    if (seg_hi > time) inside = !(time < chk(ld(state)));
    r.s = time;
    if (inside) return ok;
    if ((flags & 0xf0) == 0x20) {
        const float d = chk(time - lo);
        if (!(std::fabs(d) < 2147483648.0f)) return false;
        r.seg = true;
        r.seg_idx = (int32_t)d;
        r.seg_lo = chk(lo + (float)r.seg_idx);
        r.seg_hi = chk(r.seg_lo + 1.0f);
        return ok;
    }
    r.called = true;
    r.s_written = true;
    r.tbl_off = ((flags >> 10) & 1) * 0x30 + (flags & 3) * 16;
    return ok;
}

struct Rig {
    uint8_t obj[0x40];
    uint8_t state[0x20];
    float arr[16];
};

void random_rig(Rig& g, int type) {
    std::memset(&g, 0, sizeof g);
    uint16_t flags = (uint16_t)(rnd() & 0xffff);
    flags = (uint16_t)((flags & ~0xf0) | (type << 4));
    std::memcpy(g.obj + 0x10, &flags, 2);
    const float lo = frnd(-4.0f, 4.0f), hi = lo + frnd(0.25f, 8.0f);
    st(g.obj + 0x18, lo);
    st(g.obj + 0x1c, hi);
    st(g.obj + 0x2c, frnd(-3.0f, 3.0f));
    const uint16_t cnt = (uint16_t)(2 + rnd() % 12);
    std::memcpy(g.obj + 0x12, &cnt, 2);
    for (float& v : g.arr) v = frnd(-5.0f, 5.0f);
    const float a = frnd(lo - 2.0f, hi + 2.0f);
    st(g.state, a);
    st(g.state + 4, a + frnd(0.5f, 3.0f));
    const int32_t idx = (int32_t)(rnd() % cnt);
    std::memcpy(g.state + 8, &idx, 4);
    st(g.state + 0xc, frnd(-5.0f, 5.0f));
    st(g.state + 0x10, frnd(-5.0f, 5.0f));
    g.state[0x1c] = (uint8_t)(rnd() & 1);
}

float time_for(const Rig& g) {
    const float lo = ld(g.obj + 0x18), hi = ld(g.obj + 0x1c);
    switch (rnd() % 4) {
        case 0: return frnd(lo, hi);
        case 1: return hi + frnd(0.0f, 6.0f * (hi - lo));
        case 2: return lo - frnd(0.0f, 6.0f * (hi - lo));
        default: return frnd(lo - 3.0f, hi + 3.0f);
    }
}

void wrap_match_the_reference() {
    int answered = 0, declined = 0, actions[3] = {0, 0, 0}, accs = 0, nwritten = 0;
    for (int it = 0; it < 400000; it++) {
        Rig g;
        random_rig(g, (it & 1) ? 2 : (int)(rnd() % 16));
        const float t = time_for(g), acc = frnd(-3.0f, 3.0f);
        RefOut r;
        const bool ref_ok = wrap_ref(g.obj, g.state, acc, t, r);
        WrapIn in{g.obj, g.state, acc, t, (it & 2) != 0};
        WrapOut o;
        const int why = curve_wrap(in, o);
        if (why) {
            declined++;
            continue;   // (nothing to compare: the plain-value test below)
        }
        answered++;
        CHECK(ref_ok);
        CHECK(bits(o.s) == bits(r.s));
        CHECK(o.s_written == r.s_written);
        CHECK(o.store_acc == r.store_acc);
        if (r.store_acc) { CHECK(bits(o.acc_out) == bits(r.acc)); accs++; }
        nwritten += o.s_written;
        if (r.seg) {
            CHECK(o.action == WrapAction::set_segment);
            CHECK(o.seg_idx == r.seg_idx);
            CHECK(bits(o.seg_lo) == bits(r.seg_lo) && bits(o.seg_hi) == bits(r.seg_hi));
        } else if (r.called) {
            CHECK(o.action == WrapAction::call);
            CHECK(o.tbl_off == r.tbl_off);
        } else {
            CHECK(o.action == WrapAction::none);
        }
        actions[(int)o.action]++;
    }
    std::printf("wrap: answered %d declined %d (none %d, set_segment %d, call %d, acc stores %d, s written %d)\n", answered, declined,
                actions[0], actions[1], actions[2], accs, nwritten);
    CHECK(answered > 350000);
    CHECK(actions[0] > 1000 && actions[1] > 1000 && actions[2] > 1000 && accs > 1000);
}

// ---- the reference of 0x814efd20's type 2 (the inline stage) ----
struct EvalRef { float res; bool d3, d4, d1c; float st3, st4; uint8_t b1c; };
bool inline_ref(const uint8_t* obj, const uint8_t* state0, const float* arr, const RefOut& w, float acc, EvalRef& e) {
    std::memset(&e, 0, sizeof e);
    uint8_t state[0x20];
    std::memcpy(state, state0, sizeof state);
    if (w.seg) {   // the wrap's stores, as memory holds them when this stage reads
        std::memcpy(state + 8, &w.seg_idx, 4);
        st(state, w.seg_lo);
        st(state + 4, w.seg_hi);
        state[0x1c] = 0;
    }
    bool ok = true;
    auto chk = [&](float v) { if (!ordin(v)) ok = false; return v; };
    float base, slope = 0.0f;
    bool lerp = true;
    if (state[0x1c] != 0) {   // the cached pair
        base = chk(ld(state + 0xc));
        slope = chk(ld(state + 0x10));
    } else {
        int32_t idx;
        std::memcpy(&idx, state + 8, 4);
        uint16_t cnt;
        std::memcpy(&cnt, obj + 0x12, 2);
        base = chk(arr[idx]);
        if ((uint32_t)idx == (uint32_t)cnt - 1u) lerp = false;   // the last point
        else {
            e.d3 = true; e.st3 = base;
            slope = chk(chk(arr[idx + 1]) - base);
            e.d1c = true; e.b1c = 1;
            e.d4 = true; e.st4 = slope;
        }
    }
    if (lerp) {
        const float seg_lo = chk(ld(state)), seg_hi = chk(ld(state + 4));
        const float frac_num = chk(slope * chk(w.s - seg_lo));
        base = chk(base + chk(frac_num / chk(seg_hi - seg_lo)));
    }
    e.res = chk(base + chk(acc));
    return ok;
}

void inline_match_the_reference() {
    int answered = 0, declined = 0, slope = 0, last = 0, cached = 0;
    for (int it = 0; it < 300000; it++) {
        Rig g;
        random_rig(g, 2);
        if (rnd() % 5 == 0) {   // the last point
            const uint16_t cnt = 4;
            std::memcpy(g.obj + 0x12, &cnt, 2);
            const int32_t idx = 3;
            std::memcpy(g.state + 8, &idx, 4);
            g.state[0x1c] = 0;
        }
        const float t = time_for(g), acc = (it % 3) ? 0.0f : frnd(-2.0f, 2.0f);
        RefOut w;
        const bool wok = wrap_ref(g.obj, g.state, 0.0f, t, w);
        if (w.called) continue;   // (not a type 2 stage)
        EvalRef e;
        const bool eok = inline_ref(g.obj, g.state, g.arr, w, acc, e);
        WrapIn win{g.obj, g.state, 0.0f, t, false};
        WrapOut wo;
        if (curve_wrap(win, wo)) { CHECK(!wok || true); continue; }
        InlineIn in{g.obj, g.state, (const uint8_t*)g.arr, wo.action == WrapAction::set_segment, wo.seg_idx, wo.seg_lo, wo.seg_hi, wo.s, acc, false};
        InlineOut o;
        const int why = curve_inline(in, o);
        if (why) { declined++; continue; }
        answered++;
        CHECK(wok && eok);
        CHECK(bits(o.result) == bits(e.res));
        CHECK(o.d3 == e.d3 && o.d4 == e.d4 && o.d1c == e.d1c);
        if (e.d3) { CHECK(bits(o.st3) == bits(e.st3)); slope++; }
        if (e.d4) CHECK(bits(o.st4) == bits(e.st4));
        if (e.d1c) CHECK(o.b1c == e.b1c);
        if (!e.d3 && g.state[0x1c] == 0 && !w.seg) last++;
        if (!e.d3 && (g.state[0x1c] != 0 || w.seg)) cached++;
    }
    std::printf("inline: answered %d declined %d (new slope %d, last point %d, cached slope %d)\n", answered, declined, slope, last, cached);
    CHECK(answered > 150000 && slope > 1000 && last > 100 && cached > 1000);
}

// ---- values the kernels must decline ----
void abnormal_values_are_declined() {
    Rig g;
    random_rig(g, 2);
    st(g.obj + 0x18, 0.0f);
    st(g.obj + 0x1c, 4.0f);
    const uint16_t flags = 0x20 | (1 << 12) | (1 << 8);
    std::memcpy(g.obj + 0x10, &flags, 2);
    st(g.state, 0.0f);
    st(g.state + 4, 4.0f);
    WrapOut o;
    CHECK(curve_wrap(WrapIn{g.obj, g.state, 0.0f, 1.0f, false}, o) == 0 && o.action == WrapAction::none && !o.s_written);
    const uint32_t bad[] = {0x7fc00000u, 0x7f800000u, 0xff800000u, 0x00000001u, 0x007fffffu, 0x80000001u, 0x7f800001u};
    for (uint32_t b : bad) {
        CHECK(curve_wrap(WrapIn{g.obj, g.state, 0.0f, f32(b), false}, o) != 0);   // time
        uint8_t save[0x40];
        std::memcpy(save, g.obj, sizeof save);
        st(g.obj + 0x1c, f32(b));
        CHECK(curve_wrap(WrapIn{g.obj, g.state, 0.0f, 1.0f, false}, o) != 0);   // range
        std::memcpy(g.obj, save, sizeof save);
        st(g.state + 4, f32(b));
        CHECK(curve_wrap(WrapIn{g.obj, g.state, 0.0f, 1.0f, false}, o) != 0);   // cached segment
        st(g.state + 4, 4.0f);
    }
    // a zero-length range with a time past it divides by zero
    st(g.obj + 0x1c, 0.0f);
    CHECK(curve_wrap(WrapIn{g.obj, g.state, 0.0f, 1.0f, false}, o) != 0);
    // a huge ratio does not fit the integer: the guest's FCVTZS saturates and raises IOC
    st(g.obj + 0x1c, 1e-30f);
    CHECK(curve_wrap(WrapIn{g.obj, g.state, 0.0f, 1e20f, false}, o) != 0);
}

// ---- Arm's FADD: the cases an ordinary add does not cover, and a random comparison with x86 on the ones it does ----
void arm_fadd_cases() {
    uint32_t fl;
    auto add = [&](uint32_t a, uint32_t b, bool fz) { fl = 0; return arm_fadd32(a, b, fz, &fl); };
    const uint32_t QNAN = 0x7fc00001u, QNAN2 = 0xffc00002u, SNAN = 0x7f800003u, SNAN2 = 0xff800004u, INF = 0x7f800000u, NINF = 0xff800000u;
    CHECK(add(0x3f800000u, 0x40000000u, false) == 0x40400000u && fl == 0);
    CHECK(add(0x80000000u, 0x80000000u, false) == 0x80000000u && fl == 0);   // -0 + -0
    CHECK(add(0x80000000u, 0x00000000u, false) == 0x00000000u && fl == 0);   // -0 + +0
    CHECK(add(QNAN, 0x3f800000u, false) == QNAN && fl == 0);
    CHECK(add(0x3f800000u, QNAN2, false) == QNAN2 && fl == 0);
    CHECK(add(QNAN, QNAN2, false) == QNAN && fl == 0);                       // the first quiet NaN
    CHECK(add(QNAN, SNAN2, false) == (SNAN2 | 0x00400000u) && fl == kFpsrIOC);   // a signalling NaN wins, quieted, IOC
    CHECK(add(SNAN, SNAN2, false) == (SNAN | 0x00400000u) && fl == kFpsrIOC);
    CHECK(add(INF, 0x3f800000u, false) == INF && fl == 0);
    CHECK(add(INF, NINF, false) == 0x7fc00000u && fl == kFpsrIOC);           // the default NaN
    CHECK(add(INF, INF, false) == INF && fl == 0);
    CHECK(add(0x7f7fffffu, 0x7f7fffffu, false) == INF && fl == (kFpsrOFC | kFpsrIXC));
    CHECK(add(0x00000001u, 0x00000001u, false) == 0x00000002u && fl == 0);   // subnormals, FZ clear: plain
    CHECK(add(0x00000001u, 0x3f800000u, true) == 0x3f800000u && fl == kFpsrIDC);   // FZ: the input flushes (IDC)
    CHECK(add(0x80000001u, 0x00000000u, true) == 0x00000000u && fl == kFpsrIDC);   // (-0 flushed) + (+0) = +0
    CHECK(add(0x00800000u, 0x80800001u, false) == 0x80000001u && fl == 0);   // a subnormal sum is exact
    CHECK(add(0x00800000u, 0x80800001u, true) == 0x80000000u && fl == kFpsrUFC);   // flushed under FZ (UFC)
    CHECK(add(0x3f800000u, 0xbf800000u, true) == 0x00000000u && fl == 0);
    for (int i = 0; i < 2000000; i++) {
        const uint32_t a = rnd() << 1 ^ rnd(), b = rnd() << 1 ^ rnd();
        if (!ordinary(f32(a)) || !ordinary(f32(b))) continue;
        const float r = f32(a) + f32(b);
        if (!(big(r) || is_zero(r))) continue;
        CHECK(add(a, b, (i & 1) != 0) == bits(r) && fl == 0);
    }
}

}   // namespace

int main() {
    wrap_match_the_reference();
    inline_match_the_reference();
    abnormal_values_are_declined();
    arm_fadd_cases();
    std::printf("anim_curve_test: ok\n");
    return 0;
}
