// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the collider frame kernel (hl/math/ColliderFrame.h) with no game. Two parts.
//  1. collider_item_frame against a reference written with std::fmaf and plain float operations in the guest's order (the fused forms
//     spelled out): the simple frame, the aim by the direct form (both signs, the cross-product tail), the post transform, the
//     origin and the owner's offset. A call the kernel answers must equal the reference bit for bit; declines must be rare and must
//     not happen on ordinary rotations. The identity-element aim of the other form must give the aim back.
//  2. collider_frames over a synthetic collider set laid out in a flat arena (the guest's structure as the header describes it): the
//     stores it returns are the item frames at the bone matrices' addresses and the owner's flag halfword with 0x280 or-ed in, in order;
//     every configuration it must decline is declined with its reason and no store.
// The guest's own check is the replay (docs/native-engine/b2-g3c.md); this proves the transcription of the arithmetic and the traversal.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2g3c.h"
#include "hl/math/ColliderFrame.h"
#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x1234567887654321ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

float fma_(float a, float b, float w) { return std::fmaf(a, b, w); }   // w + a * b, once rounded
float len3(float x, float y, float z) {
    float n = y * y;
    n = fma_(x, x, n);
    n = fma_(z, z, n);
    return std::sqrt(n);
}
struct V3 {
    float x, y, z;
};
V3 unit(V3 v) {
    const float inv = 1.0f / len3(v.x, v.y, v.z);
    return {v.x * inv, v.y * inv, v.z * inv};
}

// a random rotation's axes (three unit-ish vectors, slightly perturbed so they are not exact) and a random translation
void random_frame(FrameIn& in) {
    std::memset(&in, 0, sizeof in);
    V3 a = unit({frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)});
    V3 b = unit({frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)});
    V3 c = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    c = unit(c);
    b = {c.y * a.z - c.z * a.y, c.z * a.x - c.x * a.z, c.x * a.y - c.y * a.x};
    const V3 ax[3] = {a, b, c};
    const float s = frnd(0.5f, 2.0f);
    for (int k = 0; k < 3; k++) {
        in.row[k][0] = ax[k].x * s;
        in.row[k][1] = ax[k].y * s;
        in.row[k][2] = ax[k].z * s;
        in.sc[k] = frnd(0.5f, 1.5f);
    }
    for (int j = 0; j < 3; j++) {
        in.t[j] = frnd(-10, 10);
        in.tgt[j] = frnd(-10, 10);
        in.off[j] = frnd(-3, 3);
        in.objoff[j] = frnd(-3, 3);
    }
    for (int j = 0; j < 4; j++) in.e[j] = frnd(-1, 1);
    for (int r = 0; r < 3; r++)
        for (int j = 0; j < 4; j++) in.post[r][j] = frnd(-2, 2);
}

struct Frame {
    V3 A[3];
    float T[3];
};

// the reference: the guest's sequence with std::fmaf. returns false when the guest would fail (a short vector)
bool ref_frame(const FrameIn& in, Frame& f) {
    for (int k = 0; k < 3; k++) {
        const float l = len3(in.row[k][0], in.row[k][1], in.row[k][2]);
        if (!(l > f32(0x29cccccdu))) return false;
        const float inv = 1.0f / l;
        f.A[k] = {in.row[k][0] * inv, in.row[k][1] * inv, in.row[k][2] * inv};
    }
    for (int j = 0; j < 3; j++) f.T[j] = in.t[j];
    if (in.has_tgt) {
        const V3 d = {in.tgt[0] - in.t[0], in.tgt[1] - in.t[1], in.tgt[2] - in.t[2]};
        const float l = len3(d.x, d.y, d.z);
        if (l > f32(0x29cccccdu)) {
            const float inv = 1.0f / l;
            const V3 D = {d.x * inv, d.y * inv, d.z * inv};
            // (the tests use raw == 0 with b1 set)
            V3 E = D;
            if (in.f4) E = {-D.x, -D.y, -D.z};
            const V3 a2 = f.A[2];
            float s2 = -(E.z * a2.x), s1 = -(E.y * a2.z), s3 = -(E.x * a2.y);
            s2 = fma_(a2.z, E.x, s2);
            s1 = fma_(a2.y, E.z, s1);
            s3 = fma_(a2.x, E.y, s3);
            float n = s2 * s2;
            n = fma_(s1, s1, n);
            n = fma_(s3, s3, n);
            const float l2 = std::sqrt(n);
            V3 C = {0, 0, 0};
            if (l2 > f32(0x29cccccdu)) {
                const float inv2 = 1.0f / l2;
                C = {s1 * inv2, s2 * inv2, s3 * inv2};
            }
            float p5 = -(C.y * E.z), p6 = -(C.z * E.x);
            p5 = fma_(E.y, C.z, p5);
            const float p7 = -(C.x * E.y);
            p6 = fma_(E.z, C.x, p6);
            const float p16 = fma_(E.x, C.y, p7);
            f.A[0] = E;
            f.A[1] = C;
            f.A[2] = {p5, p6, p16};
        }
    }
    if (in.has_post) {
        const float Rx[4] = {f.A[0].x, f.A[1].x, f.A[2].x, f.T[0]}, Ry[4] = {f.A[0].y, f.A[1].y, f.A[2].y, f.T[1]},
                    Rz[4] = {f.A[0].z, f.A[1].z, f.A[2].z, f.T[2]};
        float V[3][4];
        for (int r = 0; r < 3; r++)
            for (int l = 0; l < 4; l++) {
                float v5 = Rx[l] * in.post[r][0];
                v5 = fma_(Ry[l], in.post[r][1], v5);
                v5 = fma_(Rz[l], in.post[r][2], v5);
                V[r][l] = (l == 3 ? in.post[r][3] : 0.0f) + v5;
            }
        for (int k = 0; k < 3; k++) f.A[k] = {V[0][k], V[1][k], V[2][k]};
        for (int j = 0; j < 3; j++) f.T[j] = V[j][3];
    }
    for (int k = 0; k < 3; k++) f.A[k] = {f.A[k].x * in.sc[k], f.A[k].y * in.sc[k], f.A[k].z * in.sc[k]};
    for (int j = 0; j < 3; j++) f.T[j] = f.T[j] + in.off[j];
    if (in.has_objoff)
        for (int j = 0; j < 3; j++) f.T[j] = f.T[j] - in.objoff[j];
    return true;
}

void expect_frame(const Frame& f, const float out[16]) {
    const float rows[4][4] = {{f.A[0].x, f.A[0].y, f.A[0].z, 0}, {f.A[1].x, f.A[1].y, f.A[1].z, 0}, {f.A[2].x, f.A[2].y, f.A[2].z, 0}, {f.T[0], f.T[1], f.T[2], 0}};
    CHECK(std::memcmp(rows, out, sizeof rows) == 0);
}

void test_item_frames() {
    int answered = 0, declined = 0;
    for (int variant = 0; variant < 16; variant++) {
        for (int it = 0; it < 4000; it++) {
            FrameIn in;
            random_frame(in);
            in.b1 = true;
            in.raw = 0;
            in.has_tgt = (variant & 1) != 0;
            in.f4 = (variant & 2) != 0;
            in.has_post = (variant & 4) != 0;
            in.has_objoff = (variant & 8) != 0;
            Frame ref;
            CHECK(ref_frame(in, ref));
            float out[16];
            const int why = collider_item_frame(in, out);
            if (why) {
                CHECK(why == CF_VALUE);
                declined++;
                continue;
            }
            answered++;
            expect_frame(ref, out);
        }
    }
    std::printf("item frames: %d answered, %d declined\n", answered, declined);
    CHECK(declined * 20 < answered);   // a decline is the midpoint rule's rare case

    // exact cancellations (a cross product of axis-aligned vectors) are answered, not declined
    {
        FrameIn in;
        std::memset(&in, 0, sizeof in);
        in.row[0][0] = 1; in.row[1][1] = 1; in.row[2][2] = 1;
        for (int k = 0; k < 3; k++) in.sc[k] = 1;
        in.b1 = true; in.has_tgt = true;
        in.t[0] = 0; in.tgt[0] = 0; in.tgt[1] = 3;   // aim along +y
        float out[16];
        CHECK(collider_item_frame(in, out) == CF_OK);
        Frame ref;
        CHECK(ref_frame(in, ref));
        expect_frame(ref, out);
        CHECK(out[0] == 0 && out[1] == 1 && out[2] == 0);   // the first axis is the aim
    }
    // the guest's failure exits and the calls it makes are declined with their reasons
    {
        FrameIn in;
        random_frame(in);
        in.b1 = true;
        float out[16];
        in.row[1][0] = in.row[1][1] = in.row[1][2] = 0.0f;
        CHECK(collider_item_frame(in, out) == CF_FAIL);
        random_frame(in);
        in.row[0][2] = std::nanf("");
        CHECK(collider_item_frame(in, out) == CF_VALUE);
        random_frame(in);
        in.b1 = true; in.has_tgt = true; in.raw = 1;
        CHECK(collider_item_frame(in, out) == CF_CALL);
        in.raw = 2;
        CHECK(collider_item_frame(in, out) == CF_CALL);
        in.raw = 3;   // m == 1
        CHECK(collider_item_frame(in, out) == CF_CALL);
        in.raw = 8;   // m == 4: the guest changes nothing
        Frame ref;
        FrameIn plain = in;
        plain.has_tgt = false;
        CHECK(collider_item_frame(in, out) == CF_OK);
        CHECK(ref_frame(plain, ref));
        expect_frame(ref, out);
    }
    // the other form: identity axes and the identity element turn the aim into itself
    {
        FrameIn in;
        std::memset(&in, 0, sizeof in);
        in.row[0][0] = 1; in.row[1][1] = 1; in.row[2][2] = 1;
        for (int k = 0; k < 3; k++) in.sc[k] = 1;
        in.has_tgt = true; in.b1 = false; in.raw = 0;
        in.e[3] = 1.0f;
        in.tgt[0] = 1; in.tgt[1] = 2; in.tgt[2] = 2;
        float out[16];
        const int why = collider_item_frame(in, out);
        CHECK(why == CF_OK);
        const V3 D = unit({1, 2, 2});
        CHECK(std::fabs(out[0] - D.x) < 2e-7f && std::fabs(out[1] - D.y) < 2e-7f && std::fabs(out[2] - D.z) < 2e-7f);
        // the third axis is the aim crossed with the old third: the three stay orthogonal
        const float dot01 = out[0] * out[4] + out[1] * out[5] + out[2] * out[6];
        const float dot02 = out[0] * out[8] + out[1] * out[9] + out[2] * out[10];
        CHECK(std::fabs(dot01) < 1e-6f && std::fabs(dot02) < 1e-6f);
        // a singular axis set (two equal axes) is the guest's zero-determinant failure
        in.row[1][0] = 1; in.row[1][1] = 0;
        CHECK(collider_item_frame(in, out) == CF_FAIL);
    }
}

// ---- the traversal over a synthetic set -------------------------------------------------------------------------------------------
constexpr uint64_t kBase = 0x10000000ull;
constexpr uint64_t kGetterSlot = 0x84ca30b0ull, kSetterSlot = 0x84ca30a8ull, kZero = 0x83f04f90ull;

struct Arena {
    std::vector<uint8_t> mem = std::vector<uint8_t>(1 << 20, 0);
    uint64_t top = kBase + 0x1000;
    uint8_t* p(uint64_t a) {
        CHECK(a >= kBase && a < kBase + mem.size());
        return mem.data() + (a - kBase);
    }
    uint64_t alloc(size_t n, size_t al = 16) {
        top = (top + al - 1) & ~(uint64_t)(al - 1);
        const uint64_t a = top;
        top += n;
        CHECK(top - kBase < mem.size());
        return a;
    }
    template <class T>
    void put(uint64_t a, T v) { std::memcpy(p(a), &v, sizeof v); }
    template <class T>
    T get(uint64_t a) { T v; std::memcpy(&v, p(a), sizeof v); return v; }
};

// the environment maps the three fixed guest addresses into the arena's head
const uint8_t* arena_at(void* u, uint64_t a) {
    Arena* ar = static_cast<Arena*>(u);
    if (a >= 0x84ca30a0ull && a < 0x84ca30c0ull) return ar->p(kBase + 0x100 + (a - 0x84ca30a0ull));
    if (a >= 0x83f04f90ull && a < 0x83f04fa0ull) return ar->p(kBase + 0x200 + (a - 0x83f04f90ull));
    return ar->p(a);
}

struct Scene {
    Arena ar;
    uint64_t S, rec, shape, grp, items, owner, objp, obj, matrices, el[2];
    uint64_t vt;
    float rows[2][16];
    int n_items = 2;
};

// one collider, one shape, one group of two items, an owner of one model with two bones; everything the default configuration needs
void build(Scene& sc, uint64_t set_flags, uint64_t rec_flags, float weight, int32_t raw, uint32_t elem_flags) {
    Arena& ar = sc.ar;
    ar.mem.assign(ar.mem.size(), 0);
    ar.top = kBase + 0x1000;
    sc.vt = ar.alloc(0x100);
    ar.put<uint64_t>(sc.vt + 0x78, 0x1111);
    ar.put<uint64_t>(sc.vt + 0x70, 0x2222);
    ar.put<uint64_t>(kBase + 0x100 + 0x10, 0x1111);   // 0x84ca30b0
    ar.put<uint64_t>(kBase + 0x100 + 0x08, 0x2222);   // 0x84ca30a8
    sc.obj = ar.alloc(0x400);
    ar.put<uint64_t>(sc.obj, sc.vt);
    sc.matrices = ar.alloc(64 * 8);
    const uint64_t m = ar.alloc(0x40);
    ar.put<uint64_t>(m + 0x20, sc.matrices);
    ar.put<uint64_t>(sc.obj + 0xf8, m);
    ar.put<uint16_t>(sc.obj + 0x12, 0x0005);
    ar.put<uint16_t>(sc.obj + 0x2fc, 0x0100);
    for (int j = 0; j < 3; j++) ar.put<float>(sc.obj + 0x2d0 + 4 * j, 0.25f * (j + 1));
    sc.objp = ar.alloc(8);
    ar.put<uint64_t>(sc.objp, sc.obj);
    const uint64_t slots = ar.alloc(8 * 4);
    ar.put<uint64_t>(slots + 8, sc.objp);   // model index 1
    const uint64_t o28b = ar.alloc(0x40);
    ar.put<uint64_t>(o28b + 0x28, slots);
    sc.owner = ar.alloc(0x80);
    ar.put<uint64_t>(sc.owner + 0x28, o28b);
    // elements: [owner+0x10] -> {count, ptr} -> {count, ptr} -> 0xa8-byte records
    const uint64_t arr1 = ar.alloc(16), arr2 = ar.alloc(16), arr3 = ar.alloc(0xa8 * 2);
    ar.put<uint32_t>(sc.owner + 8, 1);
    ar.put<uint64_t>(sc.owner + 0x10, arr1);
    ar.put<uint32_t>(arr1, 1);
    ar.put<uint64_t>(arr1 + 8, arr2);
    ar.put<uint32_t>(arr2, 2);
    ar.put<uint64_t>(arr2 + 8, arr3);
    for (int k = 0; k < 2; k++) {
        sc.el[k] = arr3 + 0xa8 * k;
        ar.put<int16_t>(sc.el[k] + 0x68, 1);
        ar.put<int16_t>(sc.el[k] + 0x6a, (int16_t)(2 + k));
        ar.put<uint32_t>(sc.el[k] + 0x7c, elem_flags);
        ar.put<float>(sc.el[k] + 0xa4, 1.0f);
        for (int j = 0; j < 3; j++) ar.put<float>(sc.el[k] + 0x30 + 4 * j, 1.0f + 0.25f * j);
        ar.put<int32_t>(sc.el[k] + 0x70, k == 0 ? 1 : -1);
        ar.put<float>(sc.el[k] + 0x8c, 1.0f);
    }
    // the shape: one group of two items
    sc.items = ar.alloc(64 * 2);
    for (int k = 0; k < 2; k++) {
        FrameIn in;
        random_frame(in);
        for (int r = 0; r < 3; r++)
            for (int j = 0; j < 3; j++) sc.rows[k][4 * r + j] = in.row[r][j];
        for (int j = 0; j < 3; j++) sc.rows[k][12 + j] = in.t[j];
        sc.rows[k][3] = sc.rows[k][7] = sc.rows[k][11] = 0.0f;
        sc.rows[k][15] = 1.0f;
        std::memcpy(ar.p(sc.items + 64 * k), sc.rows[k], 64);
    }
    sc.grp = ar.alloc(0x40);
    ar.put<uint64_t>(sc.grp + 0x18, sc.items);
    ar.put<int32_t>(sc.grp + 0x20, 2);
    const uint64_t garr = ar.alloc(8);
    ar.put<uint64_t>(garr, sc.grp);
    sc.shape = ar.alloc(0x40);
    ar.put<uint64_t>(sc.shape + 0x30, garr);
    ar.put<int32_t>(sc.shape + 0x38, 1);
    sc.rec = ar.alloc(0x78);
    ar.put<uint64_t>(sc.rec, sc.shape);
    ar.put<uint64_t>(sc.rec + 0x18, rec_flags);
    ar.put<float>(sc.rec + 0x20, weight);
    ar.put<uint32_t>(sc.rec + 0x24, 1);
    ar.put<int32_t>(sc.rec + 0x34, raw);
    sc.S = ar.alloc(0x200);
    ar.put<uint32_t>(sc.S + 0x10, 1);
    ar.put<uint64_t>(sc.S + 0x18, sc.rec);
    ar.put<uint64_t>(sc.S + 0x48, set_flags);
    ar.put<uint64_t>(sc.S + 0x58, sc.owner);
    for (int j = 0; j < 3; j++) ar.put<float>(sc.S + 0x128 + 4 * j, 0.5f * (j + 1));
}

int run(Scene& sc, std::vector<ColliderStore>& out, ColliderStats& st) {
    ColliderEnv env{arena_at, &sc.ar, kGetterSlot, kSetterSlot, kZero};
    return collider_frames(env, sc.S, sc.S + 0x180, out, st);
}

void test_traversal() {
    Scene sc;
    std::vector<ColliderStore> out;
    ColliderStats st;
    // the default configuration: enabled collider (flags & 0xa == 2), aim on (bit 6), direct element form (bit 1), weight 1.0
    build(sc, 0, 2 | (1u << 6), 1.0f, 0, 3);
    { const int why = run(sc, out, st); if (why) std::fprintf(stderr, "why %d\n", why); CHECK(why == CF_OK); }
    CHECK(out.size() == 4 && st.items == 2 && st.colliders == 1);
    for (int k = 0; k < 2; k++) {
        const ColliderStore& fl = out[2 * k];
        const ColliderStore& ms = out[2 * k + 1];
        CHECK(fl.n == 2 && fl.addr == sc.obj + 0x12);
        uint16_t h;
        std::memcpy(&h, fl.data, 2);
        CHECK(h == (0x0005 | 0x280));
        CHECK(ms.n == 64 && ms.addr == sc.matrices + 64 * (2 + k));
        FrameIn in;
        std::memset(&in, 0, sizeof in);
        for (int r = 0; r < 3; r++)
            for (int j = 0; j < 3; j++) in.row[r][j] = sc.rows[k][4 * r + j];
        for (int j = 0; j < 3; j++) in.t[j] = sc.rows[k][12 + j];
        in.b1 = true;
        in.f4 = false;
        in.raw = 0;
        in.has_tgt = (k == 0);   // the element's link: item 1 for the first, none (negative) for the second
        if (k == 0)
            for (int j = 0; j < 3; j++) in.tgt[j] = sc.rows[1][12 + j];
        for (int j = 0; j < 3; j++) in.sc[j] = 1.0f + 0.25f * j;
        for (int j = 0; j < 3; j++) in.off[j] = 0.5f * (j + 1);
        in.has_objoff = true;
        for (int j = 0; j < 3; j++) in.objoff[j] = 0.25f * (j + 1);
        float want[16];
        CHECK(collider_item_frame(in, want) == CF_OK);
        CHECK(std::memcmp(want, ms.data, 64) == 0);
    }
    // nothing was written to the arena by the call
    CHECK(sc.ar.get<uint16_t>(sc.obj + 0x12) == 0x0005);

    // the C surface gives the same list
    {
        hl_b2g3c_env env{arena_at, &sc.ar, kGetterSlot, kSetterSlot, kZero};
        static hl_b2g3c_store buf[64];
        uint32_t n = 0;
        uint64_t colliders = 0, items = 0;
        int ran = 0;
        CHECK(hl_b2g3c_collider(&env, sc.S, sc.S + 0x180, buf, 64, &n, &colliders, &items, &ran) == 0);
        CHECK(n == 4 && items == 2 && ran == 1);
        CHECK(std::memcmp(buf[1].data, out[1].data, 64) == 0 && buf[1].addr == out[1].addr);
    }

    // a disabled collider, a collider with no items and an empty set: answered with no store
    build(sc, 0, 0, 1.0f, 0, 3);
    CHECK(run(sc, out, st) == CF_OK && out.empty());
    build(sc, 0, 2 | 0x10, 1.0f, 0, 3);
    CHECK(run(sc, out, st) == CF_OK && out.empty());
    build(sc, 0, 2, 0.0f, 0, 3);
    CHECK(run(sc, out, st) == CF_OK && out.empty());
    build(sc, 0, 2, 1.0f, 0, 3);
    sc.ar.put<uint32_t>(sc.S + 0x10, 0);
    CHECK(run(sc, out, st) == CF_OK && out.empty());
    {
        hl_b2g3c_env env{arena_at, &sc.ar, kGetterSlot, kSetterSlot, kZero};
        static hl_b2g3c_store buf[8];
        uint32_t n = 7;
        uint64_t colliders = 0, items = 0;
        int ran = 1;
        CHECK(hl_b2g3c_collider(&env, sc.S, 0, buf, 8, &n, &colliders, &items, &ran) == 0 && n == 0 && ran == 0);
    }

    // declines: a set flag with another path, a record flag, a blend weight, another accessor, the helper-calling modes, a NaN
    build(sc, 1u << 21, 2, 1.0f, 0, 3);
    CHECK(run(sc, out, st) == CF_MODE);
    build(sc, 0, 2 | (1u << 17), 1.0f, 0, 3);
    CHECK(run(sc, out, st) == CF_MODE);
    build(sc, 0, 2 | (1u << 13), 1.0f, 0, 3);
    CHECK(run(sc, out, st) == CF_MODE);
    build(sc, 0, 2 | (1u << 7), 1.0f, 0, 3);
    CHECK(run(sc, out, st) == CF_CALL);
    build(sc, 0, 2, 0.5f, 0, 3);
    CHECK(run(sc, out, st) == CF_BLEND);
    build(sc, 0, 2, 1.0f, 0, 3);
    sc.ar.put<uint64_t>(sc.vt + 0x78, 0x9999);
    CHECK(run(sc, out, st) == CF_VIRTUAL);
    build(sc, 0, 2 | (1u << 6), 1.0f, 1, 3);
    CHECK(run(sc, out, st) == CF_CALL);
    build(sc, 0, 2, 1.0f, 0, 3);
    sc.ar.put<float>(sc.items + 4, std::nanf(""));
    CHECK(run(sc, out, st) == CF_VALUE);
    // an element that is not enabled (bit 0 clear) or has an unattached bone (-1) is skipped
    build(sc, 0, 2, 1.0f, 0, 0);
    CHECK(run(sc, out, st) == CF_OK && out.empty());
    build(sc, 0, 2, 1.0f, 0, 3);
    sc.ar.put<int16_t>(sc.el[0] + 0x6a, -1);
    CHECK(run(sc, out, st) == CF_OK && out.size() == 2);
    // an item matrix that overlaps a pending write is declined (the second item's rows are the first item's bone matrix)
    build(sc, 0, 2, 1.0f, 0, 3);
    sc.ar.put<uint64_t>(sc.grp + 0x18, sc.matrices + 64 * 2 - 64);   // items at the matrix table: item 1 = matrix 2 (written by item 0)
    {
        // make the rows valid so the first item is answered: three unit axes
        float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1};
        std::memcpy(sc.ar.p(sc.matrices + 64 * 1), id, 64);
        std::memcpy(sc.ar.p(sc.matrices + 64 * 2), id, 64);
    }
    CHECK(run(sc, out, st) == CF_ALIAS);
}

}   // namespace

int main() {
    test_item_frames();
    test_traversal();
    std::puts("colliderframe_test: ok");
    return 0;
}
