// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the bind-pose builder (hl/math/PoseBind.h) with no game, on a synthetic memory image. The reference below
// is written from the header's description (plain float operations, std::fmaf for the fused ones); a call the kernel answers must
// give the reference's bytes exactly, a call it declines must plan nothing. The write-log replay check (host/hl_b2p07.c under the
// generic module) is the proof against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2p07.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rs = 0x9e3779b97f4a7c15ull;
uint32_t rnd() { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }
float frnd() { return (float)((int)(rnd() % 20001) - 10000) / 10000.0f; }

struct Img {
    std::vector<uint8_t> m;
    Img() : m(1 << 20) {}
    template <class T> void put(uint64_t a, T v) { std::memcpy(&m[a], &v, sizeof v); }
    template <class T> T get(uint64_t a) const { T v; std::memcpy(&v, &m[a], sizeof v); return v; }
};

// layout
enum : uint64_t {
    OWNER = 0x10000, SKEL = 0x10200, REFS = 0x10400, HIDE = 0x10800, GROUPS = 0x10c00, GTAB = 0x11000, GENT = 0x11100, MODEL = 0x11200,
    VT = 0x11400, SHARED = 0x11600, HEAD = 0x11700, INFO = 0x12000, POOL = 0x14000, RECS = 0x20000, FLAGS = 0x30000,
    CELL0 = 0x11800, CELL1 = 0x11808, CELL2 = 0x11810, TARGET0 = 0x7001, TARGET1 = 0x7002, TARGET2 = 0x7003,
};

struct Scene {
    Img im;
    int bones = 0;
    std::vector<int> parent, slot, hidden;
};

void quat_ref(const float a[3], const float b[3], const float c[3], float q[4]) {
    const float e_ba = b[1] + a[0], e_cb = c[2] + b[1], e_ca = c[2] + a[0];
    float w2 = c[2] + e_ba;
    w2 = (w2 + 1.0f) * 0.25f;
    const float x2 = std::fmaf(e_cb, -0.5f, w2), y2 = std::fmaf(e_ca, -0.5f, w2), z2 = std::fmaf(e_ba, -0.5f, w2);
    int k;   // the largest square (w 0, x 1, y 2, z 3); on ties the guest's comparison chain decides (a later one must be strictly greater)
    if (w2 > x2) { if (w2 > y2) k = (w2 > z2) ? 0 : 3; else k = (y2 > z2) ? 2 : 3; }
    else { if (x2 > y2) k = (x2 > z2) ? 1 : 3; else k = (y2 > z2) ? 2 : 3; }
    const float mx = k == 0 ? w2 : k == 1 ? x2 : k == 2 ? y2 : z2;
    const float v = std::sqrt(mx), r = 0.25f / v;
    if (k == 0) { q[0] = r * (b[2] - c[1]); q[1] = r * (c[0] - a[2]); q[2] = r * (a[1] - b[0]); q[3] = v; }
    else if (k == 1) { q[0] = v; q[1] = r * (b[0] + a[1]); q[2] = r * (c[0] + a[2]); q[3] = r * (b[2] - c[1]); }
    else if (k == 2) { q[0] = r * (a[1] + b[0]); q[1] = v; q[2] = r * (c[1] + b[2]); q[3] = r * (c[0] - a[2]); }
    else { q[0] = r * (a[2] + c[0]); q[1] = r * (b[2] + c[1]); q[2] = v; q[3] = r * (a[1] - b[0]); }
}

void rot_matrix(float m[3][3]) {   // a random rotation, or a special one
    const uint32_t kind = rnd() % 8;
    float x = frnd(), y = frnd(), z = frnd(), w = frnd();
    if (kind == 0) { x = y = z = 0; w = 1; }
    if (kind == 1) { x = 1; y = z = w = 0; }
    if (kind == 2) { y = 1; x = z = w = 0; }
    if (kind == 3) { z = 1; x = y = w = 0; }
    float n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n < 1e-3f) { x = 0; y = 0; z = 0; w = 1; n = 1; }
    x /= n; y /= n; z /= n; w /= n;
    m[0][0] = 1 - 2 * (y * y + z * z); m[0][1] = 2 * (x * y + z * w); m[0][2] = 2 * (x * z - y * w);
    m[1][0] = 2 * (x * y - z * w); m[1][1] = 1 - 2 * (x * x + z * z); m[1][2] = 2 * (y * z + x * w);
    m[2][0] = 2 * (x * z + y * w); m[2][1] = 2 * (y * z - x * w); m[2][2] = 1 - 2 * (x * x + y * y);
}

void build(Scene& s, int bones, int recs_n, int flags_n) {
    Img& im = s.im;
    s.bones = bones;
    im.put<uint64_t>(OWNER + 8, SKEL);
    im.put<uint32_t>(OWNER + 0x20, recs_n); im.put<uint64_t>(OWNER + 0x28, RECS);
    im.put<uint32_t>(OWNER + 0x60, flags_n); im.put<uint64_t>(OWNER + 0x68, FLAGS);
    im.put<uint32_t>(OWNER + 0x70, 0x01010101);
    im.put<int32_t>(SKEL + 8, bones); im.put<uint64_t>(SKEL + 0x10, REFS);
    im.put<uint32_t>(SKEL + 0x18, bones); im.put<uint64_t>(SKEL + 0x20, HIDE);
    im.put<uint64_t>(SKEL + 0x28, GROUPS);
    im.put<uint64_t>(GROUPS + 0x28, GTAB); im.put<uint64_t>(GTAB + 8, GENT); im.put<uint64_t>(GENT, MODEL);
    im.put<uint64_t>(MODEL, VT); im.put<uint64_t>(MODEL + 0xf8, SHARED);
    im.put<uint64_t>(VT + 0xa0, TARGET0); im.put<uint64_t>(VT + 0x68, TARGET1); im.put<uint64_t>(VT + 0x30, TARGET2);
    im.put<uint64_t>(CELL0, TARGET0); im.put<uint64_t>(CELL1, TARGET1); im.put<uint64_t>(CELL2, TARGET2);
    im.put<uint64_t>(SHARED, HEAD); im.put<uint64_t>(SHARED + 0x18, POOL);
    im.put<uint64_t>(HEAD + 0x10, INFO); im.put<uint16_t>(HEAD + 0x38, (uint16_t)(bones));
    s.parent.assign(bones, 0); s.slot.assign(bones, 0); s.hidden.assign(bones, 0);
    for (int i = 0; i < bones; i++) {
        s.slot[i] = (int)(rnd() % bones);
        im.put<int16_t>(REFS + i * 4, 1); im.put<int16_t>(REFS + i * 4 + 2, (int16_t)s.slot[i]);
        s.hidden[i] = rnd() % 3 == 0;
        im.put<uint16_t>(HIDE + i * 4 + 2, (uint16_t)(s.hidden[i] ? (1 | (rnd() & 0xfe)) : (rnd() & 0xfe)));
    }
    for (int k = 0; k < bones; k++) {
        s.parent[k] = rnd() % 5 == 0 ? 0xffff : (int)(rnd() % bones);
        im.put<uint16_t>(INFO + k * 0x58 + 0x22, (uint16_t)s.parent[k]);
        float m[3][3]; rot_matrix(m);
        for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) im.put<float>(POOL + k * 0x60 + 0x20 + r * 0x10 + c * 4, m[r][c]); im.put<float>(POOL + k * 0x60 + 0x20 + r * 0x10 + 12, 0.0f); }
        for (int c = 0; c < 3; c++) im.put<float>(POOL + k * 0x60 + 0x50 + c * 4, frnd() * 3);
        for (int c = 0; c < 3; c++) im.put<float>(POOL + k * 0x60 + 0x10 + c * 4, 0.5f + (rnd() % 100) / 50.0f);
    }
}

bool reference(const Scene& s, Img& out) {   // the expected final image, false if the reference itself sees a value to decline
    out = s.im;
    const Img& im = s.im;
    const uint32_t recs_n = im.get<uint32_t>(OWNER + 0x20), flags_n = im.get<uint32_t>(OWNER + 0x60);
    for (int i = 0; i < s.bones; i++) {
        const int k = s.slot[i];
        float rows[4][3];
        for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) rows[r][c] = im.get<float>(POOL + k * 0x60 + 0x20 + r * 0x10 + c * 4);
        float q[4];
        quat_ref(rows[0], rows[1], rows[2], q);
        float t[3] = {rows[3][0], rows[3][1], rows[3][2]};
        const int p = s.parent[k];
        if (!s.hidden[i] && p < s.bones)
            for (int c = 0; c < 3; c++) t[c] *= im.get<float>(POOL + p * 0x60 + 0x10 + c * 4);
        const uint64_t ra = RECS + (uint64_t)((uint32_t)i < recs_n ? i : 0) * 0x1c;
        std::memcpy(&out.m[ra], q, 16); std::memcpy(&out.m[ra + 16], t, 12);
        out.m[FLAGS + ((uint32_t)i < flags_n ? i : 0)] = 2;
    }
    out.m[OWNER + 0x70] = 0;
    return true;
}

const uint64_t cells[3] = {CELL0, CELL1, CELL2};

int run(Scene& s, Img* result) {
    static hl_b2p07_store st[1025];
    uint32_t n = 0;
    const int why = hl_b2p07_bind(s.im.m.data(), OWNER, cells, st, 1025, &n);
    if (why) return why;
    *result = s.im;
    for (uint32_t i = 0; i < n; i++) std::memcpy(&result->m[st[i].addr], st[i].data, st[i].len);
    return 0;
}

}   // namespace

int main() {
    int answered = 0, declined = 0;
    for (int iter = 0; iter < 4000; iter++) {
        Scene s;
        const int bones = 1 + (int)(rnd() % 40);
        build(s, bones, bones + (int)(rnd() % 3) - (rnd() % 4 == 0 ? 2 : 0) > 0 ? bones : 1, bones);
        Img want, got;
        reference(s, want);
        const int why = run(s, &got);
        if (why == 0) { CHECK(got.m == want.m); answered++; }
        else { declined++; }   // the reference's exact-rule declines (a tiny value, a zero square root): nothing to compare
    }
    CHECK(answered > 3000);
    // zero bones: only the mark byte at +0x70
    { Scene s; build(s, 1, 1, 1); s.im.put<int32_t>(SKEL + 8, 0); Img got; CHECK(run(s, &got) == 0); CHECK(got.m[OWNER + 0x70] == 0 && got.m[OWNER + 0x71] == 1); }
    // an unexpected vtable target declines
    { Scene s; build(s, 3, 3, 3); s.im.put<uint64_t>(VT + 0xa0, 5); Img got; CHECK(run(s, &got) == 1); }
    { Scene s; build(s, 3, 3, 3); s.im.put<uint64_t>(VT + 0x68, 5); Img got; CHECK(run(s, &got) == 1); }
    // NaN and subnormal inputs decline
    { Scene s; build(s, 2, 2, 2); for (int k = 0; k < 2; k++) s.im.put<uint32_t>(POOL + k * 0x60 + 0x20, 0x7fc00000); Img got; CHECK(run(s, &got) != 0); }
    { Scene s; build(s, 2, 2, 2); for (int k = 0; k < 2; k++) s.im.put<uint32_t>(POOL + k * 0x60 + 0x50, 0x00000400); Img got; CHECK(run(s, &got) != 0); }
    // an output record overlapping an input the next bone reads declines
    { Scene s; build(s, 3, 3, 3); s.im.put<uint64_t>(OWNER + 0x28, POOL); Img got; CHECK(run(s, &got) == 3); }
    { Scene s; build(s, 3, 3, 3); s.im.put<uint64_t>(OWNER + 0x68, OWNER + 0x20); Img got; CHECK(run(s, &got) == 3); }
    // a null pointer declines
    { Scene s; build(s, 3, 3, 3); s.im.put<uint64_t>(SKEL + 0x10, 0); Img got; CHECK(run(s, &got) == 3); }
    std::printf("pose_bind_test: ok (answered %d, declined %d)\n", answered, declined);
    return 0;
}
