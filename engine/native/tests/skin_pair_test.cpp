// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the skinning step's pair kernel (hl/math/SkinPair.h, 0x81cdefa0) with no game. Three checks:
//  - known answers: a few matrices of deterministic inputs whose results were computed by running the guest function's instruction
//    sequence (all its paths: groups of 16 and the remainder) in a small instruction-level emulator on the same inputs;
//  - a scalar twin (the header's description one float at a time, with the translation's fast-path rules for a value it does not take);
//  - the buffer rules (in place over either input is exact, any other overlap is declined) and the declines leave nothing computed.
// The replay check of the translated function (host/hl_b2g4b.c under the generic module) is the proof against the guest in the game.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2g4b.h"
#include "hl/math/Exact.h"
#include "hl/math/SkinPair.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x2545f4914f6cdd1dull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }
float f32(uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; }
uint32_t u32(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }

// the twin of skin_twin in math_test.cpp: false when the translation's fast path would not take a value
bool clean(float x, bool fz) {
    const uint32_t m = u32(x) & 0x7fffffffu;
    return m < 0x7f800000u && !(fz && m != 0 && m < 0x00800000u);
}
bool mul(float a, float b, float* r) {
    const float t = a * b;
    const uint32_t m = u32(t) & 0x7fffffffu;
    *r = t;
    return m < 0x7f800000u && (m > 0x00800000u || (m == 0 && (a == 0.0f || b == 0.0f)));
}
bool add(float a, float b, bool fz, float* r) {
    const float t = a + b;
    *r = t;
    const uint32_t m = u32(t) & 0x7fffffffu;
    if (m >= 0x7f800000u) return false;
    return !fz || m == 0 || m > 0x00800000u;
}
// R = A B: the left matrix's lane k of row i multiplies the right matrix's row k (rows 0 .. 2 summed (0 + 1) + 2, row 3 from B's row 3)
bool product(const float A[16], const float B[16], bool fz, float R[16]) {
    for (int i = 0; i < 4; i++)
        for (int lane = 0; lane < 4; lane++) {
            float t[3], acc;
            for (int k = 0; k < 3; k++)
                if (!mul(B[4 * k + lane], A[4 * i + k], &t[k])) return false;
            if (i < 3) {
                if (!add(t[0], t[1], fz, &acc) || !add(acc, t[2], fz, &acc)) return false;
            } else {
                if (!add(B[12 + lane], t[0], fz, &acc) || !add(acc, t[1], fz, &acc) || !add(acc, t[2], fz, &acc)) return false;
            }
            R[4 * i + lane] = acc;
        }
    return true;
}
// one entry of the guest function: the first product has the scalar matrix (x2) on the left and the vector matrix (x1) on the right
bool entry(const float vec[16], const float sca[16], const float post[16], bool fz, float S[16]) {
    for (int k = 0; k < 16; k++)
        if (!clean(vec[k], fz) || !clean(sca[k], fz) || !clean(post[k], fz)) return false;
    float R[16];
    return product(sca, vec, fz, R) && product(R, post, fz, S);
}

// the deterministic inputs of the known answers (the same formula runs in the emulator)
float val(int tag, int k, int j) { return (float)(((tag * 131 + k * 17 + j * 5) % 41) - 20) * 0.1337f; }

struct Known { int n, k; uint32_t w[16]; };
const Known known[] = {
    {3, 0, {0x3e069a8au, 0xbdf4bbdau, 0xbebdab32u, 0xbf1f13b5u, 0x40c7fe54u, 0xc0323269u, 0xc13d185eu, 0xc1a6d211u, 0x3df4bbd4u, 0xbd74bbfcu, 0xbe74bbe8u, 0xbed62468u, 0xc13a1ba6u, 0x401996eeu, 0x4183738eu, 0x41f3b440u}},
    {3, 2, {0xc03dab36u, 0x3fe6f7b8u, 0x40d25176u, 0x41357280u, 0x40ea06dfu, 0xc08d1ab8u, 0xc1810f14u, 0xc1ded779u, 0xc05e8e0du, 0x40075e52u, 0x40f6a55au, 0x4154cdc5u, 0x405a3902u, 0xc0af5743u, 0xc165e580u, 0xc1ba0fb1u}},
    {19, 0, {0x3e069a8au, 0xbdf4bbdau, 0xbebdab32u, 0xbf1f13b5u, 0x40c7fe54u, 0xc0323269u, 0xc13d185eu, 0xc1a6d211u, 0x3df4bbd4u, 0xbd74bbfcu, 0xbe74bbe8u, 0xbed62468u, 0xc13a1ba6u, 0x401996eeu, 0x4183738eu, 0x41f3b440u}},
    {19, 18, {0x407ead1fu, 0xc015227du, 0xc10a3c85u, 0xc16f306cu, 0x3efada2au, 0xbe43c978u, 0xbf5f51d0u, 0xbfc6d8a3u, 0x408b3142u, 0xc01d8c27u, 0xc1145eb4u, 0xc180ad2fu, 0x3e1ba164u, 0xc042cf6eu, 0xc0c7ac78u, 0xc116f89du}},
};

void known_answers() {
    for (int n : {3, 19}) {
        std::vector<float> vec(16 * (size_t)n), sca(16 * (size_t)n), post(16), out(16 * (size_t)n, 7.0f);
        for (int k = 0; k < n; k++)
            for (int j = 0; j < 16; j++) vec[16 * (size_t)k + j] = val(1, k, j), sca[16 * (size_t)k + j] = val(2, k, j);
        for (int j = 0; j < 16; j++) post[j] = val(3, 0, j);
        const void* res = nullptr;
        CHECK(hl_b2g4b_skin_pair(n, vec.data(), sca.data(), post.data(), out.data(), 0, &res) == 0);
        const float* r = static_cast<const float*>(res);
        for (const Known& kn : known)
            if (kn.n == n)
                for (int j = 0; j < 16; j++) CHECK(u32(r[16 * (size_t)kn.k + j]) == kn.w[j]);
        for (float f : out) CHECK(u32(f) == u32(7.0f));   // the kernel writes nothing at the output: the host stores
    }
}

void random_against_the_twin() {
    int calls = 0, done = 0, declined_value = 0, diff = 0;
    for (int round = 0; round < 8000; round++) {
        const int n = 1 + (int)(rnd() % (round % 7 == 0 ? 130 : 40));
        const bool fz = (rnd() & 1) != 0;
        const int mode = (int)(rnd() % 3);   // 0: separate output, 1: in place over vec, 2: in place over sca
        std::vector<float> vec(16 * (size_t)n), sca(16 * (size_t)n), post(16), out(16 * (size_t)n, 7.0f);
        const int kind = round % 6;   // 0 .. 2 ordinary; 3 one odd value somewhere; 4 exact zeros and 0,0,0,1 fourth columns; 5 some tiny values
        for (float& f : vec) f = frnd(-50.0f, 50.0f);
        for (float& f : sca) f = frnd(-50.0f, 50.0f);
        for (float& f : post) f = frnd(-50.0f, 50.0f);
        if (kind == 5)
            for (auto* v : {&vec, &sca, &post})
                for (float& f : *v)
                    if (rnd() % 6 == 0) f = frnd(-1.0f, 1.0f) * (rnd() % 2 ? 1e-15f : 1e-21f);
        if (kind == 4)
            for (auto* v : {&vec, &sca, &post})
                for (size_t k = 0; k < v->size(); k += 4) (*v)[k + 3] = (k % 16) == 12 ? 1.0f : 0.0f;
        if (kind == 3) {
            static const uint32_t odd[] = {0x7fc00000u, 0x7f800000u, 0xff800000u, 0x00000001u, 0x007fffffu, 0x80000003u, 0x00800000u, 0x0c000000u, 0x7e800000u};
            std::vector<float>& v = (rnd() & 1) ? vec : ((rnd() & 1) ? sca : post);
            v[rnd() % v.size()] = f32(odd[rnd() % 9]);
        }
        std::vector<float> want(16 * (size_t)n);
        bool all = true;
        for (int k = 0; k < n && all; k++) all = entry(&vec[16 * (size_t)k], &sca[16 * (size_t)k], post.data(), fz, &want[16 * (size_t)k]);
        const float* dst = mode == 1 ? vec.data() : mode == 2 ? sca.data() : out.data();
        SkinPairArgs a{n, vec.data(), sca.data(), post.data(), dst, fz};
        const std::vector<float> vec0 = vec, sca0 = sca;
        const float* res = nullptr;
        const int rc = skin_pair_apply(a, &res);
        calls++;
        CHECK(std::memcmp(vec.data(), vec0.data(), 64 * (size_t)n) == 0 && std::memcmp(sca.data(), sca0.data(), 64 * (size_t)n) == 0);   // nothing is written by the kernel
        if (rc == 0) {
            if (!all) { if (++diff < 4) std::printf("skin_pair: native done, twin declines (round %d)\n", round); continue; }
            done++;
            if (std::memcmp(res, want.data(), 64 * (size_t)n) != 0 && ++diff < 4) std::printf("skin_pair differs (round %d, n %d)\n", round, n);
        } else if (rc == 2) {
            declined_value++;
            if (all && kind != 3 && ++diff < 4) std::printf("skin_pair: native declines, twin takes (round %d)\n", round);
        } else {
            diff++;
        }
    }
    std::printf("skin_pair/twin: %d calls, %d done, %d declined for a value, %d differences\n", calls, done, declined_value, diff);
    CHECK(diff == 0 && done > calls / 2 && declined_value > 100);
}

void buffer_rules() {
    // one arena: [0, 4) vec, [4, 8) sca (matrices of 16 floats), the post matrix at 8, spare room around
    std::vector<float> arena(16 * 24, 1.0f);
    float* const vec = arena.data() + 16 * 4;
    float* const sca = vec + 16 * 4;
    float* const post = sca + 16 * 4;
    const float* res = nullptr;
    SkinPairArgs a{4, vec, sca, post, arena.data() + 16 * 16, false};   // a separate output
    CHECK(skin_pair_apply(a, &res) == 0);
    // in place over either input: exact
    a.out = vec;
    CHECK(skin_pair_apply(a, &res) == 0);
    a.out = sca;
    CHECK(skin_pair_apply(a, &res) == 0);
    // any other overlap with an input or the post matrix: declined
    a.out = vec + 16;
    CHECK(skin_pair_apply(a, &res) == 1);
    a.out = sca + 16;
    CHECK(skin_pair_apply(a, &res) == 1);
    a.out = vec - 16;
    CHECK(skin_pair_apply(a, &res) == 1);
    a.out = post;
    CHECK(skin_pair_apply(a, &res) == 1);
    a.out = post - 16 * 3;   // reaches the post matrix and the end of sca
    CHECK(skin_pair_apply(a, &res) == 1);
    // one entry's output just past the post matrix, and just before vec, is not an overlap
    a.count = 1;
    a.out = post + 16;
    CHECK(skin_pair_apply(a, &res) == 0);
    a.out = vec - 16;
    CHECK(skin_pair_apply(a, &res) == 0);
    a.count = 0;
    CHECK(skin_pair_apply(a, &res) == 1);
    // the output is vec exactly but sca overlaps it at an offset
    SkinPairArgs b{4, vec, vec + 16, post, vec, false};
    CHECK(skin_pair_apply(b, &res) == 1);
}

void declines_leave_no_result() {
    std::vector<float> vec(16 * 20, 1.25f), sca(16 * 20, 0.75f), post(16, 2.0f), out(16 * 20, 7.0f);
    const float* res = nullptr;
    for (uint32_t bad : {0x7fc00000u, 0x7f800000u, 0x00000123u, 0x80000123u})
        for (int which = 0; which < 3; which++) {
            std::vector<float> v = vec, s = sca, p = post;
            (which == 0 ? v : which == 1 ? s : p)[(which == 2 ? 5 : 16 * 17 + 6)] = f32(bad);
            SkinPairArgs a{20, v.data(), s.data(), p.data(), out.data(), true};
            const int rc = skin_pair_apply(a, &res);
            CHECK(rc == 2);
            if (bad == 0x00000123u || bad == 0x80000123u) {
                a.fz = false;
                // a subnormal times a normal is below the smallest normal: still declined (the translation rounds it differently)
                CHECK(skin_pair_apply(a, &res) == 2);
            }
        }
    for (float f : out) CHECK(u32(f) == u32(7.0f));
    // overflow of a sum: finite inputs, infinite result
    std::vector<float> v(16, 1.0f), s(16, 1.0f), p(16, 3.0e38f), o(16);
    SkinPairArgs a{1, v.data(), s.data(), p.data(), o.data(), false};
    CHECK(skin_pair_apply(a, &res) == 2);
}

}   // namespace

int main() {
    known_answers();
    random_against_the_twin();
    buffer_rules();
    declines_leave_no_result();
    std::printf("skin_pair_test: ok\n");
    return 0;
}
