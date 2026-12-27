// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the pose rebuild loop (hl/math/PoseRebuild.h) over a fake guest memory, with no game. The reference below is
// written from the header's description with plain float operations in the guest's order; a call the kernel answers must leave the
// reference's bytes, a call it declines must leave the memory untouched and call nothing. The translation's replay check
// (HL_REPLAY=0x83b873c0, engine/host/hl_b2g13.c) is the proof against the guest.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2g13.h"
#include "hl/math/Exact.h"
#include "hl/math/PoseRebuild.h"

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

constexpr uint64_t kSize = 1 << 20;
std::vector<uint8_t> mem(kSize);
std::vector<uint8_t> before;
int calls = 0;
int stores = 0;

int ok(uint64_t a, uint64_t n) { return a >= 0x100 && a + n <= kSize && a + n >= a; }
void store(void*, uint64_t a, const void* p, uint32_t n) { std::memcpy(&mem[a], p, n); stores++; }
void call(void*, uint64_t x0) { calls++; CHECK(x0 == 0x5555); }

template <class T> void put(uint64_t a, T v) { std::memcpy(&mem[a], &v, sizeof v); }
template <class T> T get(uint64_t a) { T v; std::memcpy(&v, &mem[a], sizeof v); return v; }

// fixed addresses of the fake object graph
constexpr uint64_t A = 0x1000, B = 0x2000, C = 0x3000, D = 0x4000, ARR = 0x5000, E = 0x6000, H = 0x7000, RECS = 0x7400, FLAGS = 0x7800,
                   T1 = 0x7c00, T2 = 0x7d00, ENTS = 0x7e00, KOBJ = 0x8000, VT = 0x8800, KF8 = 0x8900, X = 0x8a00, TAB = 0x8b00,
                   POSES = 0x9000, QUATS = 0xa000, NODE = 0xb000, ELEM = 0xb100;
const uint64_t dflt[4] = {0x1111, 0x2222, 0x3333, 0x4444};   // 0xa0, 0x68, 0x50, 0x30
constexpr int kBones = 6;

struct Bone { int16_t k0, k1; uint16_t pp; uint16_t flags; uint16_t present; };

// The graph: kBones entries; bone i has records (i, i) except where changed by the test; one object, poses indexed by rec1.
void build(uint32_t mode) {
    std::fill(mem.begin(), mem.end(), 0);
    put<uint64_t>(A + 0x20, B);
    put<uint64_t>(B + 0x180, 0x5555);
    put<uint64_t>(B + 0x1c8, C);
    put<uint32_t>(B + 0x228, mode);
    put<uint64_t>(C + 0x1a8, D);
    put<uint16_t>(C + 0x1f6, 0);
    put<uint64_t>(D + 8, E);
    put<uint32_t>(D + 0x10, kBones);
    put<uint64_t>(D + 0x18, ARR);
    put<uint64_t>(D + 0x40, 0);   // (a list: head at +0x40 / +0x48; an empty list points at itself)
    put<uint64_t>(D + 0x48, D + 0x40);
    put<uint64_t>(E + 8, H);
    put<uint32_t>(E + 0x30, 100);
    put<uint64_t>(E + 0x38, QUATS);
    put<uint32_t>(H + 8, kBones);
    put<uint64_t>(H + 0x10, RECS);
    put<uint32_t>(H + 0x18, kBones);
    put<uint64_t>(H + 0x20, FLAGS);
    put<uint64_t>(H + 0x28, T1);
    put<uint64_t>(T1 + 0x28, T2);
    put<uint64_t>(T2 + 0 * 8, ENTS);
    put<uint64_t>(ENTS, KOBJ);
    put<uint64_t>(KOBJ, VT);
    put<uint64_t>(KOBJ + 0xf8, KF8);
    put<uint64_t>(KOBJ + 0x12, 0);
    put<uint64_t>(VT + 0xa0, dflt[0]);
    put<uint64_t>(VT + 0x68, dflt[1]);
    put<uint64_t>(VT + 0x50, dflt[2]);
    put<uint64_t>(VT + 0x30, dflt[3]);
    put<uint64_t>(KF8, X);
    put<uint64_t>(KF8 + 0x18, POSES);
    put<uint64_t>(X + 0x10, TAB);
    put<uint16_t>(X + 0x38, kBones);
    for (int i = 0; i < kBones; i++) {
        put<uint16_t>(ARR + i * 8 + 2, 1);
        put<int16_t>(RECS + i * 4, 0);                 // rec0: the entry (always 0 here)
        put<int16_t>(RECS + i * 4 + 2, (int16_t)i);    // rec1: the pose index
        put<uint16_t>(FLAGS + i * 4 + 2, (uint16_t)(i & 1));            // bit 0 set: scale one
        put<uint16_t>(TAB + i * 0x58 + 0x22, (uint16_t)(i == 0 ? 7 : i - 1));   // parent index (>= count: no scale)
        float* q = (float*)&mem[QUATS + i * 0x1c];
        const float x = frnd(-1, 1), y = frnd(-1, 1), z = frnd(-1, 1), w = frnd(-1, 1);
        q[0] = x; q[1] = y; q[2] = z; q[3] = w;
        q[4] = frnd(0.5f, 2); q[5] = frnd(0.5f, 2); q[6] = frnd(0.5f, 2);
        float* pose = (float*)&mem[POSES + i * 0x60];
        for (int k = 0; k < 24; k++) pose[k] = frnd(-3, 3);
        pose[4] = frnd(0.25f, 3); pose[5] = frnd(0.25f, 3); pose[6] = frnd(0.25f, 3);   // the scale a child reads
        put<uint32_t>(POSES + i * 0x60, 0xffffffffu);
    }
}

// the reference: the guest's instruction sequence, register names kept (s5 s4 s3 the scale, s6 s7 s16.. the matrix terms)
struct RefOut { float c[4][4]; };
RefOut ref_matrix(float r0, float r1, float r2, float r3, float v0, float v1, float v2, float sx, float sy, float sz) {
    float s7 = r0, s6 = r1, s18 = r2, s19 = r3;
    float s16 = s6 + s6, s21 = s7 + s7, s20 = s18 + s18;
    s19 = s19 + s19;
    float s17 = s6 * s16, s22 = s7 * s21;
    s20 = s18 * s20;
    float s23 = s6 * s21;
    s21 = s18 * s21;
    s16 = s16 * s18;
    s18 = s18 * s19;
    s7 = s7 * s19;
    s6 = s6 * s19;
    s19 = 1.0f - s17;
    s22 = 1.0f - s22;
    const float s24 = s23 - s18;
    const float s25 = s21 + s6;
    s18 = s23 + s18;
    s23 = s16 - s7;
    s6 = s21 - s6;
    s7 = s16 + s7;
    s19 = s19 - s20;
    s20 = s22 - s20;
    s16 = s22 - s17;
    const float s5 = sx * v0, s4 = sy * v1, s3 = sz * v2;
    RefOut o = {{{s19, s18, s6, 0.0f}, {s24, s20, s7, 0.0f}, {s25, s23, s16, 0.0f}, {s5, s4, s3, 0.0f}}};
    return o;
}

// the whole function on a copy of the memory
void reference(std::vector<uint8_t>& m, uint32_t flag, int& ref_calls) {
    auto g32 = [&](uint64_t a) { uint32_t v; std::memcpy(&v, &m[a], 4); return v; };
    auto g64 = [&](uint64_t a) { uint64_t v; std::memcpy(&v, &m[a], 8); return v; };
    auto g16 = [&](uint64_t a) { uint16_t v; std::memcpy(&v, &m[a], 2); return v; };
    auto gf = [&](uint64_t a) { float v; std::memcpy(&v, &m[a], 4); return v; };
    auto p32 = [&](uint64_t a, uint32_t v) { std::memcpy(&m[a], &v, 4); };
    const uint64_t b = g64(A + 0x20);
    if (!b) return;
    const uint32_t mode = g32(b + 0x228);
    if (!(flag & 1) && (mode & 0x88) == 8) {
        const uint64_t c = g64(b + 0x1c8);
        const uint64_t d = c ? g64(c + 0x1a8) : 0;
        if (!c || !d || (g16(c + 0x1f6) & 0x800)) {
            p32(b + 0x228, mode & ~0x88u);
        } else {
            const uint64_t e = g64(d + 8), h = g64(e + 8);
            const int32_t n = (int32_t)g32(h + 8);
            for (int64_t i = 0; i < n; i++) {
                const uint32_t cnt = g32(d + 0x10);
                const uint64_t ix = (uint64_t)i < cnt ? (uint64_t)i : 0;
                if (g16(g64(d + 0x18) + ix * 8 + 2) == 0) continue;
                if (i >= (int32_t)g32(h + 8) || (i & 0xffff) == 0xffff) continue;
                const uint32_t rv = g32(g64(h + 0x10) + i * 4);
                if (rv >= 0xffff0000u || (rv & 0xffff) == 0xffff) continue;
                const int16_t rec0 = (int16_t)(rv & 0xffff), rec1 = (int16_t)(rv >> 16);
                const uint64_t kobj = g64(g64(g64(g64(h + 0x28) + 0x28) + (int64_t)rec0 * 8));
                const uint64_t kf8 = g64(kobj + 0xf8);
                const uint64_t pose = g64(kf8 + 0x18) + (int64_t)rec1 * 0x60;
                const uint16_t flags = g16(g64(h + 0x20) + (uint64_t)i * 4 + 2);
                const uint16_t pp = g16(g64(g64(kf8) + 0x10) + (int64_t)rec1 * 0x58 + 0x22);
                float sx = 1, sy = 1, sz = 1;
                if (!(flags & 1) && (int32_t)pp < (int32_t)g16(g64(kf8) + 0x38)) {
                    const uint64_t p2 = g64(kf8 + 0x18) + (int64_t)(int16_t)pp * 0x60;
                    const float q0 = gf(p2 + 0x10), q1 = gf(p2 + 0x14), q2 = gf(p2 + 0x18);
                    sx = q0 < 1.1920929e-7f ? 0.0f : 1.0f / q0;
                    sy = q1 < 1.1920929e-7f ? 0.0f : 1.0f / q1;
                    sz = q2 < 1.1920929e-7f ? 0.0f : 1.0f / q2;
                }
                const uint32_t g30 = g32(e + 0x30);
                const int64_t x26 = g30 > (uint32_t)(int32_t)(int16_t)i ? (int16_t)i : 0;
                const uint64_t qa = g64(e + 0x38) + x26 * 0x1c;
                const RefOut o = ref_matrix(gf(qa), gf(qa + 4), gf(qa + 8), gf(qa + 12), gf(qa + 0x10), gf(qa + 0x14), gf(qa + 0x18), sx, sy, sz);
                const float px = gf(pose + 0x10), py = gf(pose + 0x14), pz = gf(pose + 0x18);
                const uint16_t f = (uint16_t)(g16(kobj + 0x12) | 0x100);
                std::memcpy(&m[kobj + 0x12], &f, 2);
                std::memcpy(&m[pose + 0x20], &o.c[0][0], 64);
                p32(pose, g32(pose) & 0xf0ffffffu);
                const float p[4] = {px, py, pz, 0.0f};
                std::memcpy(&m[pose + 0x10], p, 16);
            }
        }
    }
    if (g64(b + 0x180)) ref_calls++;
    if (g64(b + 0x1c8)) {
        const uint32_t w = g32(b + 0x228);
        if (w & 0x100) p32(b + 0x228, w & ((w & 0x80) ? ~0x188u : ~0x180u));
    }
}

hl_b2g13_env env() {
    hl_b2g13_env e;
    e.mem = mem.data();
    e.ok = ok;
    e.store = store;
    e.call = call;
    e.user = nullptr;
    return e;
}

// run the kernel on the memory as built; returns its answer, and compares with the reference when it answers
int run(uint32_t flag, bool expect_answer) {
    std::vector<uint8_t> want = mem;
    before = mem;
    calls = stores = 0;
    int ref_calls = 0;
    const hl_b2g13_env e = env();
    const int why = hl_b2g13_pose_rebuild(&e, A, flag, dflt);
    if (expect_answer) {
        CHECK(why == 0);
        reference(want, flag, ref_calls);
        CHECK(calls == ref_calls);
        CHECK(std::memcmp(want.data(), mem.data(), kSize) == 0);
    } else {
        CHECK(why != 0);
        CHECK(calls == 0 && stores == 0);
        CHECK(std::memcmp(before.data(), mem.data(), kSize) == 0);
    }
    return why;
}

}   // namespace

int main() {
    int answered = 0;
    // 1. random graphs: mode 8 (loop), other modes (tail only), flag bit 0, a null state, missing sub-objects, a bone with the scale bit
    for (int iter = 0; iter < 20000; iter++) {
        const uint32_t modes[] = {8, 8, 8, 8, 0x108, 0x88, 0x100, 0x180, 0x188, 0x8, 0};
        build(modes[rnd() % 11]);
        const uint32_t flag = (rnd() % 8) == 0 ? 1u : 0u;
        switch (rnd() % 12) {
            case 0: put<uint64_t>(B + 0x180, 0); break;                       // no sub-object call
            case 1: put<uint64_t>(B + 0x1c8, 0); break;                       // no C
            case 2: put<uint64_t>(C + 0x1a8, 0); break;                       // no D
            case 3: put<uint16_t>(C + 0x1f6, 0x800); break;                   // bit 11: no loop
            case 4: put<uint64_t>(A + 0x20, 0); break;                        // null state
            case 5: for (int i = 0; i < kBones; i++) if (rnd() & 1) put<uint16_t>(ARR + i * 8 + 2, 0); break;   // absent bones
            case 6: put<uint32_t>(RECS + (rnd() % kBones) * 4, 0xffffu); break;   // an invalid record (rec0 = -1)
            case 7: put<uint32_t>(E + 0x30, (uint32_t)(rnd() % 8)); break;         // few quaternions: index falls back to 0
            case 8: put<uint32_t>(H + 8, (uint32_t)(rnd() % 4)); break;            // fewer records than bones
            case 9: put<uint32_t>(D + 0x10, (uint32_t)(rnd() % 4)); break;         // a short entry table
            case 10: { const int i = (int)(rnd() % kBones); float s = (rnd() & 1) ? 1e-8f : -1.0f; std::memcpy(&mem[POSES + i * 0x60 + 0x10], &s, 4); break; }   // a tiny or negative scale: zero
            default: break;
        }
        // a harmless list: one element not flagged 1 (the scan walks it)
        if (rnd() & 1) {
            put<uint64_t>(D + 0x48, NODE);
            put<uint64_t>(NODE - 8, ELEM);
            put<uint64_t>(NODE + 8, D + 0x40);
            put<uint8_t>(ELEM + 8, 2);
        }
        answered += run(flag, true) == 0;
    }
    CHECK(answered == 20000);

    // 2. declines leave the memory untouched
    { build(8); put<uint64_t>(VT + 0xa0, 0x9999); run(0, false); }
    { build(8); put<uint64_t>(VT + 0x68, 0x9999); run(0, false); }
    { build(8); put<uint64_t>(VT + 0x50, 0x9999); run(0, false); }
    { build(8); for (int i = 0; i < kBones; i++) put<uint16_t>(FLAGS + i * 4 + 2, 0); put<uint64_t>(VT + 0x30, 0x9999); run(0, false); }
    { build(8); put<uint64_t>(D + 0x48, NODE); put<uint64_t>(NODE - 8, ELEM); put<uint64_t>(NODE + 8, D + 0x40); put<uint8_t>(ELEM + 8, 1); run(0, false); }
    { build(8); put<uint64_t>(D + 0x48, NODE); put<uint64_t>(NODE - 8, ELEM); put<uint64_t>(NODE + 8, NODE); run(0, false); }   // a cyclic list
    { build(8); put<uint64_t>(D + 0x18, kSize + 8); run(0, false); }                                   // unreadable memory
    { build(8); put<uint32_t>(QUATS, 0x7fc00000u); run(0, false); }                                    // NaN quaternion component
    { build(8); put<uint32_t>(QUATS + 4, 0x7f800000u); run(0, false); }                                // infinite
    { build(8); put<uint32_t>(QUATS + 8, 0x00000400u); run(0, false); }                                // subnormal
    { build(8); put<uint32_t>(QUATS + 0x10, 0x00000400u); run(0, false); }                             // subnormal scale vector
    { build(8); for (int i = 0; i < kBones; i++) put<uint16_t>(FLAGS + i * 4 + 2, 0); put<uint32_t>(POSES + 0x10, 0); run(0, false); }   // a zero scale read by a child
    // the declined cases of part 1's kind run when the flag bit 0 is set (the loop is skipped)
    { build(8); put<uint64_t>(VT + 0xa0, 0x9999); run(1, true); }
    // a mode word's other bits survive; the clear step
    { build(0x1ff); run(0, true); CHECK(get<uint32_t>(B + 0x228) == (0x1ffu & ~0x188u)); }
    std::printf("pose_rebuild_test: ok\n");
    return 0;
}
