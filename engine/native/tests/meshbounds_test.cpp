// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the model bounds kernel (hl/math/MeshBounds.h) with no game, over a synthetic model laid out in a flat
// arena. The reference is written from the header's description with plain loops: for each mesh, its box under one matrix or the
// union over its bone matrices (each bone box widens both bounds with both corners), the optional translation, then the widening of
// the output, all with strict compares. A call the kernel answers must give the reference's bytes; a call it declines must leave the
// output untouched and say why. The translated function's replay check (docs/native-engine/b2-g3.md) proves the kernel against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2g3.h"
#include "hl/math/Bounds.h"
#include "hl/math/Exact.h"
#include "hl/math/MeshBounds.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x9e3779b97f4a7c15ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

constexpr uint64_t kBase = 0x10000000ull, kDefGetter = 0x835ba2e0ull, kDefBounds = 0x835b6f90ull;

struct Arena {
    std::vector<uint8_t> mem = std::vector<uint8_t>(1 << 20);
    uint64_t top = kBase + 0x100;
    uint64_t alloc(size_t n, size_t align = 16) {
        top = (top + align - 1) & ~(uint64_t)(align - 1);
        const uint64_t a = top;
        top += n;
        CHECK(top - kBase < mem.size());
        return a;
    }
    uint8_t* p(uint64_t a) { return mem.data() + (a - kBase); }
    template <class T> void put(uint64_t a, T v) { std::memcpy(p(a), &v, sizeof v); }
    template <class T> T get(uint64_t a) { T v; std::memcpy(&v, p(a), sizeof v); return v; }
};

Arena* cur;
const uint8_t* at(void*, uint64_t a) { return cur->p(a); }
int slow_calls;
float slow_result[8];
bool slow_ok = true;
bool slow(void*, uint64_t, uint64_t, float out[8]) {
    slow_calls++;
    std::memcpy(out, slow_result, 32);
    return slow_ok;
}

struct Spec {
    uint64_t model;
    // the reference's view
    struct Mesh {
        bool multi;
        int bones;
        float ce[6];
        float mats[8][16];   // the matrices it uses, in order (one for the single path)
    };
    std::vector<Mesh> meshes;
    bool offset;
    float off[3];
};

// a model of `n` meshes in the arena, random contents
Spec make_model(Arena& A, int n, bool allow_multi, bool offset, bool flags_ok = true) {
    Spec s;
    s.offset = offset;
    A.top = kBase + 0x100;
    const uint64_t vt = A.alloc(0x400);
    A.put<uint64_t>(vt + 0x1f8, kDefGetter);
    A.put<uint64_t>(vt + 0x2f8, kDefBounds);
    const uint64_t model = A.alloc(0x400);
    s.model = model;
    A.put<uint64_t>(model, vt);
    A.put<uint16_t>(model + 0x24, (uint16_t)n);
    const uint64_t mesh_order = A.alloc(2 * (size_t)n), mesh_ptrs = A.alloc(8 * (size_t)n), recs = A.alloc(0x70 * (size_t)n);
    const uint64_t mats_obj = A.alloc(0x40), mats = A.alloc(64 * 64 * (size_t)n);
    A.put<uint64_t>(model + 0x30, mesh_order);
    A.put<uint64_t>(model + 0x158, mesh_ptrs);
    A.put<uint64_t>(model + 0xf8, mats_obj);
    A.put<uint64_t>(model + 0x100, recs);
    A.put<uint64_t>(mats_obj + 0x20, mats);
    A.put<uint16_t>(model + 0x2fc, offset ? 0x100 : 0);
    for (int k = 0; k < 3; k++) {
        s.off[k] = frnd(-5.0f, 5.0f);
        A.put<float>(model + 0x2d0 + 4 * k, s.off[k]);
    }
    for (int i = 0; i < n; i++) {
        // mesh i: meshes are visited in a shuffled order through mesh_order, the record index is its own
        const int mesh_no = (i * 7 + 3) % n;
        A.put<uint16_t>(mesh_order + 2 * i, (uint16_t)mesh_no);
    }
    for (int m = 0; m < n; m++) {
        const uint64_t mesh = A.alloc(0x40);
        A.put<uint64_t>(mesh_ptrs + 8 * m, mesh);
        A.put<uint16_t>(mesh + 0x18, (uint16_t)m);
        const uint64_t geo = A.alloc(0x100), boxes = A.alloc(0x18 * 4), has_idx = A.alloc(0x40), bone_list = A.alloc(32);
        A.put<uint64_t>(recs + 0x70 * m, geo);
        A.put<uint32_t>(geo + 4, flags_ok ? 0x10 : 0);
        const bool multi = allow_multi && (rnd() & 1);
        const bool indexed = rnd() & 1;
        A.put<uint8_t>(geo + 0x5b, indexed);
        A.put<uint8_t>(geo + 0x5a, multi);
        A.put<uint64_t>(geo + 0x38, boxes);
        A.put<uint64_t>(geo + 0x18, has_idx);
        const int pick = (int)(rnd() % 4);
        A.put<uint16_t>(has_idx + 0x34, (uint16_t)pick);
        Spec::Mesh sm{};
        sm.multi = multi;
        for (int b = 0; b < 4; b++) {
            float ce[6];
            for (int k = 0; k < 3; k++) ce[k] = frnd(-3.0f, 3.0f);
            for (int k = 3; k < 6; k++) ce[k] = frnd(0.1f, 2.0f);
            std::memcpy(A.p(boxes + 0x18 * b), ce, 24);
            if (b == (indexed ? pick : 0)) std::memcpy(sm.ce, ce, 24);
        }
        const int nb = multi ? (int)(rnd() % 5) : 1;   // 0 bones: an empty union
        sm.bones = nb;
        A.put<uint16_t>(geo + 0x58, (uint16_t)nb);
        A.put<uint16_t>(geo + 0x54, (uint16_t)(m * 8));
        A.put<uint64_t>(geo + 0x20, bone_list);
        for (int b = 0; b < (multi ? nb : 1); b++) {
            const int idx = m * 8 + b;
            if (multi) A.put<uint16_t>(bone_list + 2 * b, (uint16_t)idx);
            float mat[16];
            for (int k = 0; k < 16; k++) mat[k] = frnd(-2.0f, 2.0f);
            // keep the matrix a plausible affine one: the last row of each column group stays small
            std::memcpy(A.p(mats + 64 * idx), mat, 64);
            std::memcpy(sm.mats[b], mat, 64);
        }
        s.meshes.push_back(sm);
    }
    return s;
}

// the reference, from the description
bool ref(const Spec& s, float out[6], bool box_slow_never) {
    (void)box_slow_never;
    float acc[6] = {3.40282347e+38f, 3.40282347e+38f, 3.40282347e+38f, -3.40282347e+38f, -3.40282347e+38f, -3.40282347e+38f};
    // (the meshes in the order the test's model visits them: the union is order-independent for ordinary values except through ties, so the
    // reference visits them in the model's order too)
    const int n = (int)s.meshes.size();
    for (int i = 0; i < n; i++) {
        const Spec::Mesh& m = s.meshes[(size_t)((i * 7 + 3) % n)];
        float loc[6] = {3.40282347e+38f, 3.40282347e+38f, 3.40282347e+38f, -3.40282347e+38f, -3.40282347e+38f, -3.40282347e+38f};
        const int nb = m.multi ? m.bones : 1;
        for (int b = 0; b < nb; b++) {
            float mm[4][4];
            std::memcpy(mm, m.mats[b], 64);
            Box bx;
            if (!affine_box(m.ce, mm, bx)) return false;
            if (!m.multi) {
                for (int k = 0; k < 3; k++) loc[k] = bx.min[k], loc[3 + k] = bx.max[k];
                continue;
            }
            for (int k = 0; k < 3; k++) {
                if (loc[k] > bx.min[k]) loc[k] = bx.min[k];
                if (loc[3 + k] < bx.min[k]) loc[3 + k] = bx.min[k];
            }
            for (int k = 0; k < 3; k++) {
                if (loc[k] > bx.max[k]) loc[k] = bx.max[k];
                if (loc[3 + k] < bx.max[k]) loc[3 + k] = bx.max[k];
            }
        }
        if (s.offset)
            for (int k = 0; k < 3; k++) loc[k] = loc[k] + s.off[k], loc[3 + k] = loc[3 + k] + s.off[k];
        for (int k = 0; k < 3; k++) {
            if (acc[k] > loc[k]) acc[k] = loc[k];
            if (acc[3 + k] < loc[3 + k]) acc[3 + k] = loc[3 + k];
        }
    }
    std::memcpy(out, acc, 24);
    return true;
}

MeshBoundsEnv env_of(Arena& A) {
    cur = &A;
    return MeshBoundsEnv{at, slow, nullptr, kDefGetter, kDefBounds};
}

}   // namespace

int main() {
    Arena A;
    // random models: the answer equals the reference, byte for byte
    int answered = 0;
    slow_ok = false;
    for (int iter = 0; iter < 3000; iter++) {
        const Spec s = make_model(A, 1 + (int)(rnd() % 5), true, (rnd() & 1) != 0);
        MeshBoundsEnv env = env_of(A);
        float want[6], got[6] = {1, 2, 3, 4, 5, 6};
        const bool ok = ref(s, want, true);
        const float keep[6] = {1, 2, 3, 4, 5, 6};
        const int why = mesh_bounds(env, s.model, rnd() & 0xfffffffeu, got);   // (bit 0 clear: the vertex path is never asked)
        if (!ok || why != MB_OK) {
            CHECK(why != MB_OK);
            CHECK(!std::memcmp(got, keep, 24));
            continue;
        }
        CHECK(!std::memcmp(got, want, 24));
        answered++;
    }
    CHECK(answered > 2500);

    // bit 0 of the flags: a mesh whose geometry lacks its box flag takes the vertex path; with the flag it is answered
    {
        Spec s = make_model(A, 3, false, false, false);
        MeshBoundsEnv env = env_of(A);
        float o[6] = {9, 9, 9, 9, 9, 9};
        CHECK(mesh_bounds(env, s.model, 1, o) == MB_VERTEX_PATH);
        CHECK(o[0] == 9 && o[5] == 9);
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_OK);
        Spec t = make_model(A, 3, false, false, true);
        env = env_of(A);
        CHECK(mesh_bounds(env, t.model, 1, o) == MB_OK);
    }
    // an overridden accessor is declined
    {
        Spec s = make_model(A, 2, false, false);
        MeshBoundsEnv env = env_of(A);
        float o[6] = {9, 9, 9, 9, 9, 9};
        A.put<uint64_t>(A.get<uint64_t>(s.model) + 0x1f8, kDefGetter + 4);
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_VIRTUAL);
        A.put<uint64_t>(A.get<uint64_t>(s.model) + 0x1f8, kDefGetter);
        A.put<uint64_t>(A.get<uint64_t>(s.model) + 0x2f8, kDefBounds + 4);
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_VIRTUAL);
        CHECK(o[0] == 9);
    }
    // no meshes: the output is the empty box
    {
        Spec s = make_model(A, 1, false, false);
        A.put<uint16_t>(s.model + 0x24, 0);
        MeshBoundsEnv env = env_of(A);
        float o[6];
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_OK);
        CHECK(o[0] == 3.40282347e+38f && o[3] == -3.40282347e+38f);
    }
    // a matrix the affine kernel declines (a NaN): the translated box answers; its NaN or subnormal lane is declined; no help declines
    {
        Spec s = make_model(A, 1, false, false);
        MeshBoundsEnv env = env_of(A);
        const uint64_t mesh = A.get<uint64_t>(A.get<uint64_t>(s.model + 0x158));
        const uint64_t geo = A.get<uint64_t>(A.get<uint64_t>(s.model + 0x100));
        (void)mesh;
        const uint64_t mats = A.get<uint64_t>(A.get<uint64_t>(s.model + 0xf8) + 0x20);
        A.put<float>(mats + 64 * A.get<uint16_t>(geo + 0x54), std::nanf(""));
        const float good[8] = {-1, -2, -3, 0, 1, 2, 3, 0};
        std::memcpy(slow_result, good, 32);
        slow_calls = 0;
        slow_ok = true;
        float o[6] = {0};
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_OK);
        CHECK(slow_calls == 1);
        CHECK(o[0] == -1 && o[1] == -2 && o[2] == -3 && o[3] == 1 && o[4] == 2 && o[5] == 3);
        slow_result[1] = std::nanf("");
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_VALUE);
        slow_result[1] = f32(0x00000400u);   // a subnormal
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_VALUE);
        slow_ok = false;
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_SLOW_FAILED);
        MeshBoundsEnv none = env;
        none.affine_slow = nullptr;
        CHECK(mesh_bounds(none, s.model, 0, o) == MB_SLOW_FAILED);
    }
    // the translation offset: a subnormal or a NaN offset, or one that overflows the empty union's FLT_MAX, is declined
    {
        Spec s = make_model(A, 2, true, true);
        MeshBoundsEnv env = env_of(A);
        float o[6];
        A.put<float>(s.model + 0x2d4, f32(0x00000010u));
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_VALUE);
        A.put<float>(s.model + 0x2d4, std::nanf(""));
        CHECK(mesh_bounds(env, s.model, 0, o) == MB_VALUE);
    }
    // the C surface agrees with the C++ one
    {
        Spec s = make_model(A, 3, true, true);
        MeshBoundsEnv env = env_of(A);
        float a[6], b[6];
        hl_b2g3_mb_env cenv;
        cenv.at = [](void*, uint64_t g) -> const uint8_t* { return cur->p(g); };
        cenv.affine_slow = nullptr;
        cenv.user = nullptr;
        cenv.default_mesh_getter = kDefGetter;
        cenv.default_bounds_fn = kDefBounds;
        env.affine_slow = nullptr;
        const int x = mesh_bounds(env, s.model, 0, a), y = hl_b2g3_mesh_bounds(&cenv, s.model, 0, b);
        CHECK(x == y);
        if (!x) CHECK(!std::memcmp(a, b, 24));
    }
    std::printf("meshbounds_test: ok (%d random models answered)\n", answered);
    return 0;
}
