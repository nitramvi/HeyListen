// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the angular-step kernel (hl/math/RotStep.h) with no game. The reference is written from the function's meaning with
// plain scalar float operations (std::fmaf for the fused ones); the table is random, the powf callback a
// stand-in (the same function on both sides). A call the kernel answers must give the reference's bytes; one it declines must be a call
// whose values the exactness rules exclude. The proof against the guest is the replay check (host/hl_b2g12.c under host/hl_replay.c).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "hl/math/Exact.h"
#include "hl/math/RotStep.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x13198a2e03707344ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }
float ld(const uint8_t* p) { float f; std::memcpy(&f, p, 4); return f; }
void st(uint8_t* p, float f) { std::memcpy(p, &f, 4); }
uint32_t ldw(const uint8_t* p) { uint32_t w; std::memcpy(&w, p, 4); return w; }

int powf_calls = 0;
float powf_fn(void*, float x, float y) {
    powf_calls++;
    return std::pow(std::fabs(x), y);
}

bool ok_flag;
float chk(float v) { if (!ordinary(v)) ok_flag = false; return v; }

struct Ref { float v[16]; uint32_t w40; float s44; };

// the step, written from its meaning: three angles to table positions, interpolated (x, y) pairs, the rotation increment, the additions
bool ref(const uint8_t* rec, const uint8_t* p, const uint8_t* tbl, const uint8_t* ident, bool damped, float dt, Ref& r) {
    ok_flag = true;
    chk(dt);
    const float turn = f32(0x4e22f983u);
    float xs[3], ys[3];
    for (int k = 0; k < 3; k++) {
        const float u = chk(chk(ld(p + 0x20 + 4 * k)) * turn);
        if (!(u >= -9223372036854775808.0f && u < 9223372036854775808.0f)) { ok_flag = false; return false; }
        const uint64_t fixed = (uint64_t)(int64_t)u;
        const float* e = (const float*)(tbl + (((fixed >> 24) & 0xff) * 16));
        const float frac = (float)(uint32_t)(fixed & 0xffffff) / 16777216.0f;
        xs[k] = chk(std::fmaf(chk(e[2]), frac, chk(e[0])));
        ys[k] = chk(std::fmaf(chk(e[3]), frac, chk(e[1])));
    }
    const float ax = xs[0], ay = ys[0], bx = xs[1], by = ys[1], cx = xs[2], cy = ys[2];
    const float t1 = chk(ay * by);
    const float inc[8] = {chk(bx * cx), chk(std::fmaf(t1, cx, -chk(ax * cy))), chk(std::fmaf(chk(ax * cx), by, chk(ay * cy))), 0.0f,
                          chk(bx * cy), chk(std::fmaf(t1, cy, chk(ax * cx))), chk(std::fmaf(chk(ax * cy), by, -chk(cx * ay))), 0.0f};
    for (int l = 0; l < 8; l++) r.v[8 + l] = chk(ld(rec + 0x20 + 4 * l) + chk(inc[l] * dt));
    const uint32_t w40 = ldw(rec + 0x40);
    const float old44 = chk(ld(rec + 0x44));
    const float lin[4] = {ld(p + 0x10), ld(p + 0x14), ld(p + 0x18), 0.0f};
    if (!damped) {
        const float t123[4] = {ld(p + 4), ld(p + 8), ld(p + 0xc), 0.0f};
        for (int l = 0; l < 4; l++) r.v[l] = chk(ld(rec + 4 * l) + chk(t123[l] * dt));
    } else {
        float w[3];
        for (int k = 0; k < 3; k++) w[k] = powf_fn(nullptr, ld(p + 4 + 4 * k), dt);
        const uint8_t* base = std::fabs(old44) < f32(0x3727c5acu) ? ident : rec;
        for (int l = 0; l < 4; l++) r.v[l] = chk((l < 3 ? w[l] : 0.0f) * chk(ld(base + 4 * l)));
    }
    for (int l = 0; l < 4; l++) r.v[4 + l] = chk(ld(rec + 0x10 + 4 * l) + chk(lin[l] * dt));
    r.w40 = w40 | ~ldw(p);
    r.s44 = chk(dt + old44);
    return ok_flag;
}

struct Rig {
    uint8_t rec[0x50], p[0x30], ident[16];
    float tbl[256 * 4];
};
void random_rig(Rig& g) {
    for (int i = 0; i < 256; i++) {
        const float a = (float)i * 6.2831853f / 256.0f, b = (float)(i + 1) * 6.2831853f / 256.0f;
        g.tbl[i * 4 + 0] = std::cos(a);
        g.tbl[i * 4 + 1] = std::sin(a);
        g.tbl[i * 4 + 2] = std::cos(b) - std::cos(a);
        g.tbl[i * 4 + 3] = std::sin(b) - std::sin(a);
    }
    for (uint8_t& c : g.rec) c = 0;
    for (int i = 0; i < 0x48 / 4; i++) st(g.rec + 4 * i, frnd(-2.0f, 2.0f));
    std::memcpy(g.rec + 0x40, &(const uint32_t&)(rnd()), 4);
    st(g.rec + 0x44, (rnd() & 3) == 0 ? frnd(-0.000005f, 0.000005f) : frnd(-3.0f, 3.0f));
    for (int i = 0; i < 12; i++) st(g.p + 4 * i, frnd(-2.0f, 2.0f));
    const uint32_t w0 = rnd() * 2654435761u;
    std::memcpy(g.p, &w0, 4);
    for (int k = 0; k < 3; k++) st(g.p + 0x20 + 4 * k, frnd(-7.0f, 7.0f));
    st(g.p + 4, frnd(0.2f, 1.0f)); st(g.p + 8, frnd(0.2f, 1.0f)); st(g.p + 0xc, frnd(0.2f, 1.0f));
    for (int l = 0; l < 4; l++) st(g.ident + 4 * l, l < 3 ? 1.0f : 0.0f);
}

void matches_the_reference() {
    int answered = 0, declined = 0, damped_n = 0;
    for (int it = 0; it < 300000; it++) {
        Rig g;
        random_rig(g);
        const bool damped = (it & 1) != 0;
        const float dt = frnd(0.0f, 0.1f);
        Ref r;
        const bool ref_ok = ref(g.rec, g.p, (const uint8_t*)g.tbl, g.ident, damped, dt, r);
        RotStepArgs a{g.rec, g.p, (const uint8_t*)g.tbl, g.ident, damped, dt, (it & 2) != 0, nullptr, powf_fn};
        RotStepOut o;
        if (rot_step(a, o)) { declined++; continue; }
        answered++;
        damped_n += damped;
        CHECK(ref_ok);
        CHECK(std::memcmp(o.v00, r.v + 0, 16) == 0 && std::memcmp(o.v10, r.v + 4, 16) == 0);
        CHECK(std::memcmp(o.v20, r.v + 8, 16) == 0 && std::memcmp(o.v30, r.v + 12, 16) == 0);
        CHECK(o.w40 == r.w40 && bits(o.s44) == bits(r.s44));
    }
    std::printf("rot_step: answered %d declined %d (damped %d), powf calls %d\n", answered, declined, damped_n, powf_calls);
    CHECK(answered > 280000 && damped_n > 100000);
}

void abnormal_values_are_declined() {
    Rig g;
    random_rig(g);
    RotStepOut o;
    RotStepArgs a{g.rec, g.p, (const uint8_t*)g.tbl, g.ident, false, 0.01f, true, nullptr, powf_fn};   // (FZ set: a subnormal lane gives up)
    CHECK(rot_step(a, o) == 0);
    const uint32_t bad[] = {0x7fc00000u, 0x7f800000u, 0xff800000u, 0x00000001u, 0x80400000u, 0x7f800001u};
    for (uint32_t b : bad) {
        a.dt = f32(b);
        CHECK(rot_step(a, o) != 0);
        a.dt = 0.01f;
        for (int off : {0x20, 0x24, 0x28}) {
            const float save = ld(g.p + off);
            st(g.p + off, f32(b));
            CHECK(rot_step(a, o) != 0);
            st(g.p + off, save);
        }
        const float save = ld(g.rec + 0x44);
        st(g.rec + 0x44, f32(b));
        CHECK(rot_step(a, o) != 0);
        st(g.rec + 0x44, save);
        const float s2 = ld(g.rec + 0x20);
        st(g.rec + 0x20, f32(b));
        CHECK(rot_step(a, o) != 0);
        st(g.rec + 0x20, s2);
    }
    st(g.p + 0x20, 1e30f);   // an angle beyond the 64-bit fixed point: FCVTZS saturates in the guest
    CHECK(rot_step(a, o) != 0);
    st(g.p + 0x20, 1.0f);
    CHECK(rot_step(a, o) == 0);
    a.damped = true;
    st(g.p + 8, 0.0f);   // 0 ^ dt = 0: fine (a zero lane)
    CHECK(rot_step(a, o) == 0);
    a.dt = 1.5e-38f;   // a tiny step: its products are subnormal (not a zero from a zero operand): given up
    CHECK(rot_step(a, o) != 0);
}

}   // namespace

int main() {
    matches_the_reference();
    abnormal_values_are_declined();
    std::printf("rot_step_test: ok\n");
    return 0;
}
