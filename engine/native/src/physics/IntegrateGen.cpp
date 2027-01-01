// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine (batch 2, group 1): the cloth integrate operator's general routine (hl/physics/IntegrateGen.h). The
// comments name the guest addresses of the pieces; the notes are in docs/native-engine/b2-g1.md. Every operation is the guest's,
// in the guest's order; the fused ones are fused here too; an operand or a result the guest's rules treat specially is a decline.
#include "hl/physics/IntegrateGen.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <vector>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::physics {

namespace {

inline uint32_t B(float f) { return std::bit_cast<uint32_t>(f); }
inline float Fb(uint32_t b) { return std::bit_cast<float>(b); }
inline bool ordinary(float f) {   // finite, not subnormal (a zero is ordinary)
    const uint32_t b = B(f), e = b & 0x7f800000u;
    return e != 0x7f800000u && (e != 0 || !(b & 0x7fffffu));
}
inline bool big(float f) { return (B(f) & 0x7fffffffu) - 0x00800001u < 0x7effffffu; }   // above the smallest normal, finite
inline bool is_zero(float f) { return (B(f) & 0x7fffffffu) == 0; }

// guest addresses of the slots and constants the routine reads (their values are read from the guest's memory at the call)
constexpr uint64_t SLOT_IDENT = 0x84cd74f8;   // the identity "get" of a weak reference (compared with a vtable entry)
constexpr uint64_t SLOT_P4VT = 0x84cd6c90, SLOT_P5VT = 0x84cd6c98;   // the accessors' default +0x10 entries
constexpr uint64_t SLOT_GUARD_A = 0x84cd6c18, SLOT_GUARD_B = 0x84cd6e30;   // pointers to the guard bytes of two function statics
constexpr uint64_t VT_P4_FAST = 0x839fb4c0, VT_P5_FAST = 0x839fb5f0;   // vtable[0] of the loop's two fast accessors
constexpr uint64_t K_C1170 = 0x83e61170, K_C0338 = 0x83e60338, K_C0B54 = 0x83e60b54;   // the init's direction weights
constexpr uint64_t K_CAAC = 0x83e60aac, K_ANG = 0x83e60254, K_ANGN = 0x83e609a4;
constexpr float EPS_F = 1.1920929e-07f;        // 0x34000000
constexpr float EPS_LEN = 9.094947e-14f;       // 0x29cccccd
constexpr float EPS_SQ = 1e-06f;               // 0x358637bd
constexpr float KEY_MIN = 0.01f;               // 0x3c23d70a

struct Run {
    const GenArgs& a;
    uint8_t* M;
    int why = GEN_OK;
    bool ok = true;            // every float so far was ordinary
    uint8_t O[0xc0];           // the object, as the guest sees it (reads) ...
    uint8_t D[0xc0];           // ... and which bytes the guest has stored (the run to write back)
    float T[4][3];             // the frame builder's four directions (the guest's frame at sp + 0x5c)
    float Q[3];                // the wind in the world, (+0x1c, +0x18, +0x14) of the guest's frame

    explicit Run(const GenArgs& x) : a(x), M(x.mem) { std::memset(D, 0, sizeof D); std::memset(T, 0, sizeof T); std::memset(Q, 0, sizeof Q); }

    // ---- guest memory (every read is remembered: the velocity records must not overlap any of them) ----
    struct Rng { uint64_t a; uint32_t n; };
    Rng rd[1024];
    int nrd = 0;
    bool rd_over = false;
    void touch(uint64_t p, uint32_t n) { if (nrd < 1024) rd[nrd++] = Rng{p, n}; else rd_over = true; }
    uint8_t r8(uint64_t p) { touch(p, 1); return M[p]; }
    uint32_t r32(uint64_t p) { touch(p, 4); uint32_t v; std::memcpy(&v, M + p, 4); return v; }
    uint64_t r64(uint64_t p) { touch(p, 8); uint64_t v; std::memcpy(&v, M + p, 8); return v; }
    float rf(uint64_t p) { touch(p, 4); float v; std::memcpy(&v, M + p, 4); if (!ordinary(v)) ok = false; return v; }
    float rawf(uint64_t p) { float v; std::memcpy(&v, M + p, 4); if (!ordinary(v)) ok = false; return v; }   // (the loop's own arrays: no record)
    // ---- the object ----
    uint8_t o8(unsigned o) const { return O[o]; }
    uint32_t o32(unsigned o) const { uint32_t v; std::memcpy(&v, O + o, 4); return v; }
    uint64_t o64(unsigned o) const { uint64_t v; std::memcpy(&v, O + o, 8); return v; }
    float of(unsigned o) { float v; std::memcpy(&v, O + o, 4); if (!ordinary(v)) ok = false; return v; }
    void s8(unsigned o, uint8_t v) { O[o] = v; D[o] = 1; }
    void s32(unsigned o, uint32_t v) { std::memcpy(O + o, &v, 4); std::memset(D + o, 1, 4); }
    void s64(unsigned o, uint64_t v) { std::memcpy(O + o, &v, 8); std::memset(D + o, 1, 8); }
    void sf(unsigned o, float v) { s32(o, B(v)); }

    int fail(int w) { if (why == GEN_OK) why = w; return why; }

    // ---- arithmetic: ordinary operands, ordinary (or exactly zero) results, else the call is declined ----
    float chk(float r, bool zero_ok) { if (!(big(r) || (zero_ok && is_zero(r)))) ok = false; return r; }
    float add(float x, float y) { if (!ordinary(x) || !ordinary(y)) ok = false; return chk(x + y, true); }
    float sub(float x, float y) { if (!ordinary(x) || !ordinary(y)) ok = false; return chk(x - y, true); }
    float mul(float x, float y) {
        if (!ordinary(x) || !ordinary(y)) ok = false;
        const float r = x * y;
        return chk(r, is_zero(x) || is_zero(y));
    }
    float div(float x, float y) {
        if (!ordinary(x) || !ordinary(y) || is_zero(y)) { ok = false; return 0.0f; }
        const float r = x / y;
        return chk(r, is_zero(x));
    }
    // fused x * y + z, one rounding (FMADD; FMSUB is fma(-x, y, z), FNMSUB fma(x, y, -z), FNMADD fma(-x, y, -z))
    float fma(float x, float y, float z) {
        if (!ordinary(x) || !ordinary(y) || !ordinary(z)) { ok = false; return 0.0f; }
        const float r = std::fmaf(x, y, z);
        const double t = (double)x * (double)y + (double)z;   // (the product is exact in binary64)
        return chk(r, t == 0.0);
    }
    float sqrt_(float x) {
        if (!ordinary(x) || (B(x) >> 31 && !is_zero(x))) { ok = false; return 0.0f; }
        return chk(std::sqrt(x), is_zero(x));
    }
    int32_t ci(float x) {   // FCVTZS w, s: only where it does not saturate
        if (!ordinary(x) || !(x > -2147483000.0f && x < 2147483000.0f)) { ok = false; return 0; }
        return (int32_t)x;
    }
    // (u - floor(u)) * tau, the guest's idiom: fcvtzs / scvtf / fcmp / fccmp against zero (lt) / fsub
    float frac_tau(float u, float tau) {
        const int32_t iu = ci(u);
        const float t = (float)iu;
        const int w = (u != t && u < 0.0f) ? 1 : 0;
        const float fl = (float)(iu - w);
        return mul(sub(u, fl), tau);
    }

    // ---- the object graph ----
    // A weak-reference chain, the guest's loop: x is the object whose flag byte is at fo; while the flag is clear and the link is
    // live the guest calls a virtual function of the target. Only the identity function is followed (the guest inlines it in its
    // first two loops); anything else, or a guard of a function static that is not up, is a decline.
    bool resolve(uint64_t& x, unsigned fo, uint64_t guard_slot) {
        const uint64_t ident = r64(SLOT_IDENT);
        for (int it = 0; it < 32; it++) {
            if (r8(x + fo) & 1) return true;
            if (!r64(x + 0x10)) return true;
            const uint64_t w = r64(x + 0x18);
            if (!w) return true;
            if (r32(w + 0xc) != r32(x + 0x20)) return true;
            const uint64_t t = r64(w);
            if (!t) return true;
            if (!(r8(r64(guard_slot)) & 1)) { fail(GEN_VIRTUAL); return false; }
            if (r64(r64(t)) != ident) { fail(GEN_VIRTUAL); return false; }
            x = t;
        }
        fail(GEN_SHAPE);
        return false;
    }
    // the small pointer getters (0x8003da50, 0x80040a30, 0x80040a90, 0x80040af0, 0x83824bf0, 0x83824c50): the field at +res of the
    // first object whose flag byte at fo is set; the virtual hop of a live link is a decline
    bool getp(uint64_t x, unsigned fo, unsigned res, uint64_t& out) {
        for (int it = 0; it < 32; it++) {
            if (r8(x + fo) & 1) { out = x + res; return true; }
            const uint64_t h = x + 0x10;
            if (!r64(h)) { out = x + res; return true; }
            const uint64_t w = r64(h + 8);
            if (!w) { out = x + res; return true; }
            if (r32(w + 0xc) != r32(h + 0x10)) { out = x + res; return true; }
            if (!r64(w)) { out = x + res; return true; }
            fail(GEN_VIRTUAL);
            return false;
        }
        fail(GEN_SHAPE);
        return false;
    }
    // the chunked list (0x80021a20): the sum of the counts along the chain of +0x18 links
    int32_t count(uint64_t n) {
        int32_t s = 0;
        for (int it = 0; n; it++) {
            if (it > 64) { fail(GEN_SHAPE); return 0; }
            s += (int32_t)r32(n + 8);
            n = r64(n + 0x18);
        }
        return s;
    }
    // the slot of element i: the guest's walk (the tail holds the first elements)
    bool at(uint64_t n, int32_t i, uint64_t& slot) {
        for (int it = 0; it < 64; it++) {
            const uint64_t nx = r64(n + 0x18);
            if (!nx) { slot = r64(n + 0x10) + (uint64_t)(int64_t)i * 8; return true; }
            const int32_t c = count(nx);
            if (!why && i < c) { n = nx; continue; }
            if (why) return false;
            slot = r64(n + 0x10) + (uint64_t)(uint32_t)(i - c) * 8;
            return true;
        }
        fail(GEN_SHAPE);
        return false;
    }

    // normalise (x, y, z) as 0x8002b0a0 and the guest's inline copies: sqrt of fma(z, z, fma(x, x, y * y)); a length of at most
    // 9.09e-14 gives zeros; an infinite length is declined
    bool normalize(float& x, float& y, float& z) {
        float s = mul(y, y);
        s = fma(x, x, s);
        s = fma(z, z, s);
        const float len = sqrt_(s);
        if (!ok) return false;
        if (!(len > EPS_LEN)) { x = y = z = 0.0f; return true; }
        const float inv = div(1.0f, len);
        x = mul(inv, x), y = mul(inv, y), z = mul(inv, z);
        return ok;
    }

    uint64_t jvel = 0;           // the velocity records' address, their number and the journal (set by the loop)
    uint32_t jn = 0;
    const uint8_t *jb_ = nullptr, *jh_ = nullptr;

    int run();
    void commit();
};

int Run::run() {
    // ---- 0x8003dac0: entry ----
    std::memcpy(O, M + a.obj, sizeof O);
    const int32_t n = (int32_t)o32(0xb8);
    if (n < 1) return GEN_OK;
    if (r64(r64(a.p4) + 0x10) != r64(SLOT_P4VT)) return fail(GEN_VTABLE);
    if (r64(r64(a.p5) + 0x10) != r64(SLOT_P5VT)) return fail(GEN_VTABLE);
    const uint64_t h0 = o64(8);
    uint8_t fl = o8(0xbc);
    if (!(fl & 0x10) && !h0) return GEN_OK;
    if (!h0) return fail(GEN_SHAPE);
    const float dt = a.dt;
    if (!ordinary(dt)) return fail(GEN_VALUE);

    // two resolutions of the owner (flags +0x9b then +0x98) copy two flag bits into +0xbc
    uint64_t x = h0;
    if (!resolve(x, 0x9b, SLOT_GUARD_A)) return why;
    uint8_t F1 = (uint8_t)((fl & 0xfd) | (r8(x + 0x94) << 1));
    s8(0xbc, F1);
    x = o64(8);
    if (!resolve(x, 0x98, SLOT_GUARD_A)) return why;
    uint8_t F = (uint8_t)((F1 & 0xf7) | (r8(x + 0x95) << 3));
    s8(0xbc, F);
    if (!(dt > EPS_F)) return fail(GEN_TINY_DT);

    const uint64_t mat = a.mat;
    const float m3 = rf(mat + 0xc), m7 = rf(mat + 0x1c), m11 = rf(mat + 0x2c);
    if (!ok) return fail(GEN_VALUE);
    if (!(F1 & 1)) {   // first call of this object: the position and the phase seed (0x8003e90c)
        F |= 1;
        s8(0xbc, F);
        sf(0x78, m3), sf(0x7c, m7), sf(0x80, m11);
        float s0 = mul(m7, rf(K_C1170));
        s0 = fma(m3, rf(K_C0338), s0);
        s0 = fma(m11, rf(K_C0B54), s0);
        if (!ok) return fail(GEN_VALUE);
        const int32_t iu = ci(s0);
        const int w = (s0 != (float)iu && s0 < 0.0f) ? 1 : 0;
        sf(0x90, sub(s0, (float)(iu - w)));
    }

    // ---- the wind estimate from the mover's displacement (bit 2 clear: 0x8003e3d4) ----
    if (!(F & 4)) {
        s32(0x74, 0), s64(0x6c, 0);
        if (F & 1) {
            const float dx = sub(of(0x78), m3), dy = sub(of(0x7c), m7), dz = sub(of(0x80), m11);
            const float inv = div(1.0f, dt);
            const float s10 = mul(inv, dy), s11 = mul(inv, dz), s9 = mul(inv, dx);
            float t2 = sub(0.0f, s10), t1 = sub(0.0f, s9), t0 = sub(0.0f, s11);
            t2 = mul(t2, t2);
            t1 = fma(t1, t1, t2);
            t0 = fma(t0, t0, t1);
            if (!ok) return fail(GEN_VALUE);
            if (t0 > EPS_SQ) {
                uint64_t x19 = o64(8);
                if (x19) {
                    if (!resolve(x19, 0x9c, SLOT_GUARD_A)) return why;
                    float prod = mul(rf(x19 + 0x88), of(0x94));
                    if (prod < 0.0f) prod = 0.0f;
                    sf(0x6c, mul(s9, prod)), sf(0x70, mul(s10, prod)), sf(0x74, mul(s11, prod));
                }
            }
        }
    }
    if (!ok) return fail(GEN_VALUE);

    // ---- 0x8003dbc8: remember the translation, the wind of this step ----
    sf(0x78, m3), sf(0x7c, m7), sf(0x80, m11);
    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
    if (F & 2) {
        wx = of(0x6c), wy = of(0x70), wz = of(0x74);
    } else {
        s64(0x6c, 0), s32(0x74, 0);
    }
    const float kk = of(0x40);
    const float vx = add(wx, mul(kk, of(0x34))), vy = add(wy, mul(kk, of(0x38))), vz = add(wz, mul(kk, of(0x3c)));
    float lsq = mul(vy, vy);
    lsq = fma(vx, vx, lsq);
    lsq = fma(vz, vz, lsq);
    const float vlen = sqrt_(lsq);
    if (!ok) return fail(GEN_VALUE);
    float nx = 0.0f, ny = 0.0f, nz = 0.0f;   // s15, s11 and [sp + 0x3c]
    if (vlen > EPS_LEN) {
        const float inv = div(1.0f, vlen);
        nx = mul(vx, inv), ny = mul(vy, inv), nz = mul(vz, inv);
    }
    if (!ok) return fail(GEN_VALUE);

    {   // did the wind change enough (0x8003dc60)?
        const float ex = sub(vx, of(0x84)), ey = sub(vy, of(0x88)), ez = sub(vz, of(0x8c));
        float s0 = mul(ey, ey);
        s0 = fma(ex, ex, s0);
        s0 = fma(ez, ez, s0);
        if (!ok) return fail(GEN_VALUE);
        if (s0 > EPS_SQ) {
            if (fl = o8(0xbc), (F & 0x10)) {   // bit 4: the parameters are the object's own (0x8003eb80)
                s32(0x48, o32(0x18));
                s64(0x4c, o64(0x1c));
                s32(0x68, o32(0x30));
                s64(0x58, 0x3f8000003f000000ull);
                s64(0x60, o64(0x28));
                s32(0x54, o32(0x24));
            } else {
                uint64_t x19 = o64(8);
                if (x19) {
                    // ---- the parameter set from the key list (0x8003dca4) ----
                    if (!resolve(x19, 0x96, SLOT_GUARD_A)) return why;
                    const uint64_t L0 = x19 + 0x60;
                    const int32_t cnt = count(L0);
                    if (why) return why;
                    float s1 = mul(of(0x70), of(0x70));
                    float s0b = fma(of(0x6c), of(0x6c), s1);
                    s0b = fma(of(0x74), of(0x74), s0b);
                    const float total = add(of(0x40), sqrt_(s0b));   // s12
                    if (!ok) return fail(GEN_VALUE);
                    sf(0x50, total);
                    if (cnt <= 0) {
                        s32(0x68, 0), s64(0x60, 0);
                        s32(0x48, 0x3f800000u), s32(0x5c, 0x3f800000u);
                        s64(0x54, 0x3f0000003e800000ull);
                        sf(0x4c, mul(total, 0.5f));
                    } else if (!(total > EPS_F)) {
                        s32(0x68, 0);
                        s64(0x58, 0), s64(0x60, 0);
                        s64(0x48, 0), s64(0x50, 0);
                    } else {
                        const uint8_t fl27 = o8(0xbc);
                        auto R = [&](uint64_t e, unsigned fo, uint64_t& out) { out = e; return resolve(out, fo, SLOT_GUARD_B); };
                        float lo_key = 0.0f, hi_key = 0.0f;   // s9 (the largest key not above the total), s10 (the smallest above)
                        int32_t w28 = -1, w19 = -1;
                        for (int32_t i = 0; i < cnt; i++) {
                            uint64_t slot;
                            if (!at(L0, i, slot)) return why;
                            uint64_t e = r64(slot);
                            if (!R(e, 0x6b, e)) return why;
                            float key = rf(e + 0x44);
                            if (key < 0.0f) key = 0.0f;
                            if (!ok) return fail(GEN_VALUE);
                            if (total >= key) {
                                if (!(lo_key >= key && w28 >= 0)) { lo_key = key; w28 = i; }
                            } else {
                                if (hi_key > key || w19 < 0) { hi_key = key; w19 = i; }
                            }
                        }
                        if (w28 >= 0 || w19 >= 0) {
                            auto elem = [&](int32_t i, uint64_t& e) { uint64_t sl; if (!at(L0, i, sl)) return false; e = r64(sl); return true; };
                            auto clamp01 = [&](float v) { float r = v > 1.0f ? 1.0f : v; if (v < 0.0f) r = 0.0f; return r; };
                            const bool bit3 = (fl27 >> 3) & 1;
                            if (w28 < 0) {   // only a key above the total: the set scaled by total / key (0x8003f960)
                                uint64_t up;
                                if (!elem(w19, up)) return why;
                                uint64_t u = up;
                                if (!R(up, 0x6b, u)) return why;
                                float key = rf(u + 0x44);
                                if (key <= KEY_MIN) key = rf(K_CAAC);
                                const float s13 = div(total, key);
                                uint64_t u67 = up;
                                if (!R(up, 0x67, u67)) return why;
                                const float c67 = clamp01(rf(u67 + 0x60));
                                uint64_t u68 = up;
                                if (!R(up, 0x68, u68)) return why;
                                sf(0x60, mul(s13, rf(u68 + 0x4c))), sf(0x64, mul(s13, rf(u68 + 0x50))), sf(0x68, mul(s13, rf(u68 + 0x54)));
                                uint64_t u65 = up;
                                if (!R(up, 0x65, u65)) return why;
                                float v40 = rf(u65 + 0x40);
                                if (v40 < 0.0f) v40 = 0.0f;
                                sf(0x48, mul(s13, v40));
                                uint64_t p;
                                if (!getp(up, 0x66, 0x48, p)) return why;
                                float v54 = rf(p);
                                if (v54 < 0.0f) v54 = 0.0f;
                                sf(0x54, mul(s13, v54));
                                const float s0c = fma(mul(c67, s13), -2.0f, 1.0f);
                                sf(0x4c, mul(total, s0c));
                                if (bit3) {
                                    if (!getp(up, 0x69, 0x5c, p)) return why;
                                    float v = rf(p);
                                    float r = v > 1.0f ? 1.0f : v;
                                    if (v < 0.0f) r = 0.0f;
                                    sf(0x58, mul(s13, r));
                                    if (!getp(up, 0x6a, 0x58, p)) return why;
                                    float v5c = rf(p);
                                    if (v5c < 0.0f) v5c = 0.0f;
                                    sf(0x5c, mul(s13, v5c));
                                }
                            } else if (w19 < 0) {   // only a key not above the total: that set (0x8003e5f8)
                                uint64_t lo;
                                if (!elem(w28, lo)) return why;
                                uint64_t l68 = lo;
                                if (!R(lo, 0x68, l68)) return why;
                                s64(0x60, r64(l68 + 0x4c));
                                s32(0x68, r32(l68 + 0x54));
                                uint64_t l65 = lo;
                                if (!R(lo, 0x65, l65)) return why;
                                float v40 = rf(l65 + 0x40);
                                if (v40 < 0.0f) v40 = 0.0f;
                                sf(0x48, v40);
                                uint64_t p;
                                if (!getp(lo, 0x66, 0x48, p)) return why;
                                float v54 = rf(p);
                                if (v54 < 0.0f) v54 = 0.0f;
                                sf(0x54, v54);
                                uint64_t l67 = lo;
                                if (!R(lo, 0x67, l67)) return why;
                                const float s0v = rf(l67 + 0x60);
                                float s2v = fma(s0v, -2.0f, 1.0f);
                                if (s0v > 1.0f) s2v = -1.0f;
                                if (s0v < 0.0f) s2v = 1.0f;
                                sf(0x4c, mul(total, s2v));
                                if (bit3) {
                                    if (!getp(lo, 0x69, 0x5c, p)) return why;
                                    float v = rf(p);
                                    float r = v > 1.0f ? 1.0f : v;
                                    if (v < 0.0f) r = 0.0f;
                                    sf(0x58, r);
                                    if (!getp(lo, 0x6a, 0x58, p)) return why;
                                    float v5c = rf(p);
                                    if (v5c < 0.0f) v5c = 0.0f;
                                    sf(0x5c, v5c);
                                }
                            } else {   // both: the sets interpolated by (total - key_lo) / (key_hi - key_lo) (0x8003dd90)
                                uint64_t lo, up;
                                if (!elem(w28, lo) || !elem(w19, up)) return why;
                                uint64_t t;
                                if (!R(lo, 0x6b, t)) return why;
                                float s14 = rf(t + 0x44);
                                if (s14 < 0.0f) s14 = 0.0f;
                                if (!R(up, 0x6b, t)) return why;
                                float s9 = rf(t + 0x44);
                                if (s9 < KEY_MIN) s9 = KEY_MIN;
                                if (!R(lo, 0x6b, t)) return why;
                                float s10 = rf(t + 0x44);
                                if (s10 < KEY_MIN) s10 = KEY_MIN;
                                if (!R(lo, 0x67, t)) return why;
                                float v = rf(t + 0x60);
                                float s13 = v > 1.0f ? 1.0f : v;
                                if (v < 0.0f) s13 = 0.0f;
                                if (!R(up, 0x67, t)) return why;
                                v = rf(t + 0x60);
                                float s15 = v > 1.0f ? 1.0f : v;
                                if (v < 0.0f) s15 = 0.0f;
                                s14 = sub(total, s14);
                                s9 = sub(s9, s10);
                                const float tt = div(s14, s9);
                                uint64_t l68, u68;
                                if (!R(lo, 0x68, l68) || !R(up, 0x68, u68)) return why;
                                {
                                    float p0 = rf(l68 + 0x4c), p1 = rf(u68 + 0x4c);
                                    sf(0x60, fma(sub(p1, p0), tt, p0));
                                    p0 = rf(l68 + 0x50), p1 = rf(u68 + 0x50);
                                    sf(0x64, fma(sub(p1, p0), tt, p0));
                                    p0 = rf(l68 + 0x54), p1 = rf(u68 + 0x54);
                                    sf(0x68, fma(sub(p1, p0), tt, p0));
                                }
                                uint64_t l65, u65;
                                if (!R(lo, 0x65, l65)) return why;
                                float c9 = rf(l65 + 0x40);
                                if (c9 < 0.0f) c9 = 0.0f;
                                if (!R(up, 0x65, u65)) return why;
                                float c0 = rf(u65 + 0x40);
                                float c1 = 0.0f;
                                if (!(c0 < 0.0f)) c1 = c0;
                                s15 = sub(s15, s13);
                                sf(0x48, fma(sub(c1, c9), tt, c9));
                                uint64_t p;
                                if (!getp(lo, 0x66, 0x48, p)) return why;
                                float pv = rf(p);
                                float lo54 = 0.0f;
                                if (!(pv < 0.0f)) lo54 = pv;
                                s13 = fma(s15, tt, s13);
                                if (!getp(up, 0x66, 0x48, p)) return why;
                                pv = rf(p);
                                if (pv < 0.0f) pv = 0.0f;
                                sf(0x54, fma(sub(pv, lo54), tt, lo54));
                                sf(0x4c, mul(total, fma(s13, -2.0f, 1.0f)));
                                if (bit3) {
                                    if (!getp(lo, 0x69, 0x5c, p)) return why;
                                    float q = rf(p);
                                    float r = q > 1.0f ? 1.0f : q;
                                    if (q < 0.0f) r = 0.0f;
                                    const float s12v = r;
                                    if (!getp(up, 0x69, 0x5c, p)) return why;
                                    q = rf(p);
                                    r = q > 1.0f ? 1.0f : q;
                                    if (q < 0.0f) r = 0.0f;
                                    sf(0x58, fma(sub(r, s12v), tt, s12v));
                                    if (!getp(lo, 0x6a, 0x58, p)) return why;
                                    q = rf(p);
                                    float lo5c = q < 0.0f ? 0.0f : q;
                                    if (!getp(up, 0x6a, 0x58, p)) return why;
                                    q = rf(p);
                                    float up5c = q < 0.0f ? 0.0f : q;
                                    sf(0x5c, fma(sub(up5c, lo5c), tt, lo5c));
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if (!ok) return fail(GEN_VALUE);

    // ---- 0x8003df94: the step ----
    s32(0x84, B(vx)), s32(0x88, B(vy)), s32(0x8c, B(vz));
    {
        float s0 = fma(of(0x48), dt, of(0x44));
        if (s0 > 1000.0f) {
            const float t = (float)ci(s0);
            s0 = sub(s0, t);
        }
        sf(0x44, s0);
    }
    if (!ok) return fail(GEN_VALUE);
    fl = o8(0xbc);

    // ---- the frame of up to four wave directions (0x8003e000) ----
    uint64_t L1 = 0;
    int32_t cnt1 = 0;
    const bool bit4 = (fl & 0x10) != 0;
    if (bit4) {
        // 0x83824650(obj, buf, +0x10, mat): the translated builder writes the four directions at the guest's scratch
        // (it reads the object, so the stores above are not visible to it: the host passes the guest's object; only a call
        // whose object the guest has not changed since entry can use it: refuse when the object's bytes differ)
        return fail(GEN_SHAPE);
    } else {
        uint64_t x19 = o64(8);
        if (x19) {
            if (!resolve(x19, 0x97, SLOT_GUARD_A)) return why;
            L1 = x19 + 0x38;
            cnt1 = count(L1);
            if (why) return why;
            if (cnt1 >= 1) {
                const float kv = of(0x40);
                const float ax = add(mul(kv, of(0x34)), of(0x6c)), ay = add(mul(kv, of(0x38)), of(0x70)), az = add(mul(kv, of(0x3c)), of(0x74));
                float s0 = mul(ay, ay);
                s0 = fma(ax, ax, s0);
                s0 = fma(az, az, s0);
                const float len = sqrt_(s0);
                if (!ok) return fail(GEN_VALUE);
                float wx_ = 0.0f, wy_ = 0.0f, wz_ = 0.0f;
                if (len > EPS_LEN) {
                    const float inv = div(1.0f, len);
                    wx_ = mul(ax, inv), wy_ = mul(ay, inv), wz_ = mul(az, inv);
                }
                const float mx = rf(mat + 8), my = rf(mat + 0x18), mz = rf(mat + 0x28);
                if (!ok) return fail(GEN_VALUE);
                for (int32_t k = 0; k < cnt1 && k < 4; k++) {
                    uint64_t slot, e, P;
                    if (!at(L1, k, slot)) return why;
                    e = r64(slot);
                    if (!getp(e, 0x40, 0x3c, P)) return why;
                    const uint32_t type = r32(P);
                    float X, Y, Z;
                    if (type - 6u < 6u) X = mx, Y = my, Z = mz; else X = wx_, Y = wy_, Z = wz_;
                    if (type > 11) {
                        X = 0.0f, Y = 0.0f, Z = 1.0f;
                    } else {
                        const uint32_t c = type % 6;
                        // the tangent of (X, Y, Z) the cases 2 to 5 share (0x8003e1a0 .. 0x8003e354)
                        auto tangent = [&](float& tx, float& ty, float& tz) {
                            const bool special = (Y == 1.0f && X == 0.0f && Z == 0.0f);
                            if (special) {
                                tx = std::bit_cast<float>(B(Z) & 0x80000000u);   // +- 0 with Z's sign
                                ty = fma(X, 0.0f, -Z);
                                tz = add(Fb(B(-X) & 0x80000000u), 1.0f);
                            } else {
                                tx = add(Z, mul(Y, -0.0f));
                                ty = fma(X, 0.0f, mul(Z, -0.0f));
                                tz = fma(Y, 0.0f, -X);
                            }
                        };
                        if (c == 0) {
                        } else if (c == 1) {
                            X = -X, Y = -Y, Z = -Z;
                        } else if (c == 2) {
                            float tx, ty, tz;
                            tangent(tx, ty, tz);
                            X = tx, Y = ty, Z = tz;
                        } else if (c == 3) {
                            float tx, ty, tz;
                            tangent(tx, ty, tz);
                            X = -tx, Y = -ty, Z = -tz;
                        } else if (c == 5) {   // t x v (0x8003e258)
                            float tx, ty, tz;
                            tangent(tx, ty, tz);
                            const float p1 = mul(ty, Z), p2 = mul(tz, X), p3 = mul(tx, Y);
                            const float rx = fma(-Y, tz, p1), ry = fma(-Z, tx, p2), rz = fma(-X, ty, p3);
                            X = rx, Y = ry, Z = rz;
                        } else {               // c == 4: v x t (0x8003e2dc)
                            float tx, ty, tz;
                            tangent(tx, ty, tz);
                            const float p1 = mul(ty, Z), p2 = mul(tz, X), p3 = mul(tx, Y);
                            const float rx = fma(Y, tz, -p1), ry = fma(Z, tx, -p2), rz = fma(X, ty, -p3);
                            X = rx, Y = ry, Z = rz;
                        }
                    }
                    float tvec[3] = {X, Y, Z};
                    if (!ok) return fail(GEN_VALUE);
                    if (!normalize(tvec[0], tvec[1], tvec[2])) return fail(GEN_VALUE);
                    T[k][0] = tvec[0], T[k][1] = tvec[1], T[k][2] = tvec[2];
                }
            }
        }
    }
    if (!ok) return fail(GEN_VALUE);

    // ---- 0x8003ea0c: the wind direction vector rotated into the world (Q) ----
    {
        const float a0 = of(0x60), b0 = of(0x64), c0 = of(0x68);
        float s1 = mul(b0, b0);
        float s0 = fma(a0, a0, s1);
        s0 = fma(c0, c0, s0);
        if (!ok) return fail(GEN_VALUE);
        if (s0 > EPS_F) {
            uint64_t x19 = o64(8);
            if (!resolve(x19, 0x9a, SLOT_GUARD_A)) return why;
            float s9 = of(0x60), s10 = of(0x64), s8 = of(0x68);
            const uint32_t mode = r32(x19 + 0x90);
            if (!ok) return fail(GEN_VALUE);
            if (mode == 0) {
                const float r0 = rf(mat), r1 = rf(mat + 4), r2 = rf(mat + 8), r4 = rf(mat + 0x10), r5 = rf(mat + 0x14), r6 = rf(mat + 0x18);
                const float r8 = rf(mat + 0x20), r9 = rf(mat + 0x24), r10 = rf(mat + 0x28);
                float t0 = fma(r0, s9, mul(s10, r1));
                float t1 = fma(r4, s9, mul(s10, r5));
                float t2 = fma(r8, s9, mul(s10, r9));
                const float nx9 = fma(r2, s8, t0), ny10 = fma(r6, s8, t1), nz8 = fma(r10, s8, t2);
                s9 = nx9, s10 = ny10, s8 = nz8;
            } else if (mode == 1) {
                float u1 = mul(s10, s10);
                u1 = fma(s9, s9, u1);
                const float u0 = fma(s8 + -1.0f, s8 + -1.0f, u1);
                if (!(ordinary(s8 + -1.0f))) ok = false;
                if (!ok) return fail(GEN_VALUE);
                if (!(u0 > EPS_F)) {
                    s32(0x60, B(nx)), s32(0x64, B(ny)), s32(0x68, B(nz));
                } else {
                    float v0, v1, v2;
                    const bool a_ = (nx == 0.0f && ny == 1.0f && nz == 0.0f) || (nx == 0.0f && ny == -1.0f && nz == 0.0f);
                    if (a_) {
                        const bool w8 = (nz != -1.0f && nz != 1.0f);
                        if (nx != 0.0f || ny != 0.0f || w8) {   // 0x8003f6bc
                            v0 = fma(nz, 0.0f, mul(ny, -0.0f));
                            v1 = fma(nx, 0.0f, -nz);
                            v2 = add(ny, mul(nx, -0.0f));
                        } else {                                // 0x8003f2c8
                            const float s3 = Fb(B(-nx) & 0x80000000u);
                            v0 = fma(nz, 0.0f, -ny);
                            const float p = mul(nz, 0.0f);
                            v2 = fma(ny, 0.0f, s3);
                            v1 = sub(nx, p);
                        }
                    } else {                                    // 0x8003f698
                        v0 = add(nz, mul(ny, -0.0f));
                        v1 = fma(nx, 0.0f, mul(nz, -0.0f));
                        v2 = fma(ny, 0.0f, -nx);
                    }
                    if (!ok) return fail(GEN_VALUE);
                    if (!normalize(v0, v1, v2)) return fail(GEN_VALUE);
                    const float pa = of(0x60), pb = of(0x64);
                    const float c3 = fma(ny, v2, -mul(v1, nz));   // fnmul / fmadd pairs of 0x8003f6ec
                    const float c4 = fma(nz, v0, -mul(v2, nx));
                    const float c5 = fma(nx, v1, -mul(v0, ny));
                    const float e0 = add(mul(v0, pa), mul(c3, pb));
                    const float e1 = add(mul(v1, pa), mul(c4, pb));
                    const float e2 = add(mul(v2, pa), mul(c5, pb));
                    const float pc = of(0x68);
                    s9 = add(e0, mul(nx, pc)), s10 = add(e1, mul(ny, pc)), s8 = add(e2, mul(nz, pc));
                }
            }
            // the strength of the wind by the owner's kind (0x8003eb2c)
            float s13 = 1.0f;
            uint64_t P;
            if (!getp(o64(8), 0x99, 0x8c, P)) return why;
            const uint32_t kind = r32(P);
            if (kind == 2) return fail(GEN_VIRTUAL);
            if (kind == 1) {
                s13 = 0.0f;
                const float t0 = fma(nx, 0.0f, ny);
                const float t3 = mul(nx, -0.0f), t2a = mul(ny, -0.0f);
                const float t1 = fma(nz, 0.0f, t0);
                const float u0n = fma(ny, 0.0f, -nz);
                const float t3b = fma(nz, 0.0f, t3);
                const float t2b = add(nx, t2a);
                float sq = mul(t3b, t3b);
                sq = fma(u0n, u0n, sq);
                sq = fma(t2b, t2b, sq);
                const float ln = sqrt_(sq);
                if (!ok) return fail(GEN_VALUE);
                float ang;
                if (!a.cb.atan2_(a.cb.user, ln, t1, t2b, &ang)) return fail(GEN_VALUE);
                if (!ordinary(ang)) return fail(GEN_VALUE);
                if (ang < rf(K_ANG)) {
                    float s0v = add(div(ang, rf(K_ANGN)), 1.0f);
                    float m = s0v > 1.0f ? 1.0f : s0v;
                    s13 = (s0v < 0.0f) ? 0.0f : m;
                }
            }
            const bool mi = s13 < 1.0f;
            const float qx = mi ? fma(s9, s13, 0.0f) : s9, qy = mi ? fma(s10, s13, 0.0f) : s10, qz = mi ? fma(s8, s13, 0.0f) : s8;
            Q[0] = qx, Q[1] = qy, Q[2] = qz;   // (+0x1c, +0x18, +0x14)
        }
    }
    if (!ok) return fail(GEN_VALUE);

    // ---- 0x8003ea40..0x80040400: the particles ----
    // Everything the guest recomputes per particle that does not depend on the particle is computed once, at the first particle
    // that has a non-zero weight (the guest reads none of it before: a call with no such particle reads nothing of it). The memory
    // the loop reads is not changed by it: the only stores are the velocity records, which the alias checks keep apart from every
    // byte read (the tracked reads below).
    const uint64_t cap4 = r64(a.p4 + 8), cap5 = r64(a.p5 + 8);
    if (r64(r64(a.p4)) != VT_P4_FAST || r64(r64(a.p5)) != VT_P5_FAST) return fail(GEN_VTABLE);
    if (r8(cap4 + 0x30) & 1) return fail(GEN_VTABLE);
    if (r8(cap5 + 0x30) == 1) return fail(GEN_VTABLE);
    const uint64_t weights = r64(cap4), pos = r64(cap4 + 8), vel = r64(cap5 + 0x10);
    const uint64_t weights5 = r64(cap5);
    const uint64_t bytes = 16ull * (uint32_t)n;
    auto overlap = [&](uint64_t p, uint64_t pn, uint64_t q, uint64_t qn) { return p < q + qn && q < p + pn; };
    if (overlap(vel, bytes, weights, bytes) || overlap(vel, bytes, pos, bytes) || overlap(vel, bytes, weights5, bytes) ||
        overlap(vel, bytes, a.obj, 0xc0) || overlap(vel, bytes, a.mat, 0x30))
        return fail(GEN_ALIAS);

    // the 16-byte records the loop produces, journalled (nothing is stored before the whole loop has been computed)
    static thread_local std::vector<uint8_t> jb, jh;
    jb.resize((size_t)bytes);
    jh.assign((size_t)(uint32_t)n, 0);
    jvel = vel;
    jn = (uint32_t)n;

    const bool bit3 = ((fl >> 3) & 1) != 0;
    const int D = cnt1 < 1 ? 0 : (cnt1 > 4 ? 4 : (int)cnt1);   // the wave directions the loop sums (the frame holds as many)
    bool prepped = false;
    bool w28 = false;                                          // a second phase is summed (bit 3 of the flags)
    float s14 = 0.0f, spd[4] = {0, 0, 0, 0}, kE4 = 0.0f;
    float offx = 0, offy = 0, offz = 0, scale5 = 0, obj90 = 0, phase = 0, mscale = 0, s2m = 0, s4p = 0, s6p = 0, amp0 = 0;
    const float TAU_IMM = Fb(0x40c90fdbu);                      // the guest's immediate (w25)
    const float zero = 0.0f;

    for (int32_t i = 0; i < n; i++) {
        const uint64_t wp = weights + 16ull * (uint32_t)i;
        const float w = rawf(wp);
        if (!ok) return fail(GEN_VALUE);
        if (w == 0.0f) continue;                               // 0x8003fec0: fcmp s0, #0.0 / b.eq
        if (!prepped) {
            prepped = true;
            offx = rf(cap4 + 0x20), offy = rf(cap4 + 0x24), offz = rf(cap4 + 0x28);
            scale5 = rf(cap5 + 0x2c);
            obj90 = of(0x90), phase = of(0x44), mscale = of(0x54);
            amp0 = of(0x4c);
            const float amp1 = of(0x50), mixk = of(0x58);
            kE4 = rf(0x83e600e4ull);
            if (!ok) return fail(GEN_VALUE);
            s2m = sub(amp1, amp0);                             // 0x80040200
            s4p = fma(mixk, -2.0f, 1.0f);                      // 0x800401fc
            s6p = sub(1.0f, s4p);                              // 0x80040208
            s14 = phase;
            if (bit3) {                                        // 0x80040504: the second phase and its scale
                const float k48 = of(0x48);
                if (!ok) return fail(GEN_VALUE);
                if (!(k48 > EPS_F)) {
                    w28 = true;
                } else {
                    const float ratio = div(of(0x5c), k48);
                    if (!ok) return fail(GEN_VALUE);
                    w28 = ratio != 1.0f;
                    if (w28) s14 = mul(phase, ratio);
                }
            }
            for (int k = 0; k < D; k++) {                      // the speeds of the directions (0x80040a30: flag +0x41, field +0x38)
                uint64_t slot, P;
                if (!at(L1, k, slot)) return why;
                const uint64_t e = r64(slot);
                if (!getp(e, 0x41, 0x38, P)) return why;
                spd[k] = rf(P);
            }
            if (!ok) return fail(GEN_VALUE);
        }
        const uint64_t qp = pos + 16ull * (uint32_t)i;
        const float px = add(rawf(qp), offx), py = add(rawf(qp + 4), offy), pz = add(rawf(qp + 8), offz);
        const float dx = sub(px, m3), dy = sub(py, m7), dz = sub(pz, m11);
        float b1, b2;
        auto sine_blend = [&](float x, float& out) -> bool {   // sinf, then s * 0.5 + 0.5 (the guest's FMADD)
            float sv;
            if (!a.cb.sinf_(a.cb.user, x, &sv)) return false;
            out = fma(sv, 0.5f, 0.5f);
            return true;
        };
        if (D == 0) {                                          // 0x80040338: one direction, the wind's
            const float dot = fma(nz, dz, fma(nx, dx, mul(dy, ny)));
            const float t = sub(obj90, dot);
            const float u = add(phase, t);
            const float S1 = add(frac_tau(u, TAU_IMM), zero);
            if (!ok) return fail(GEN_VALUE);
            if (!sine_blend(S1, b1)) return fail(GEN_VALUE);
            if (w28) {                                         // 0x80040888
                const float u2 = add(s14, t);
                const float S2 = add(frac_tau(u2, kE4), zero);
                if (!ok) return fail(GEN_VALUE);
                if (!sine_blend(S2, b2)) return fail(GEN_VALUE);
            } else {
                b2 = b1;
            }
        } else {                                               // 0x80040010..0x800401c4: the frame's directions
            float S1 = 0.0f, S2 = 0.0f;
            for (int k = 0; k < D; k++) {
                float t = sub(obj90, fma(T[k][2], dz, fma(T[k][0], dx, mul(dy, T[k][1]))));
                if (spd[k] > EPS_F) t = div(t, spd[k]);
                const float term = frac_tau(add(phase, t), k == 3 ? kE4 : TAU_IMM);
                S1 = k == 0 ? add(term, zero) : add(S1, term);
                if (w28) {
                    const float term2 = frac_tau(add(s14, t), kE4);
                    S2 = k == 0 ? add(term2, zero) : add(S2, term2);
                }
            }
            if (!ok) return fail(GEN_VALUE);
            if (!sine_blend(S1, b1)) return fail(GEN_VALUE);
            if (w28) {
                if (!sine_blend(S2, b2)) return fail(GEN_VALUE);
            } else {
                b2 = b1;
            }
        }
        // 0x800401e4: the blend and the record
        const float amp = fma(s2m, b1, amp0);
        const float mix = fma(s6p, b2, s4p);
        const float ax = add(mul(nx, amp), zero), ay = add(mul(ny, amp), zero), az = add(mul(nz, amp), zero);
        const float sx = add(ax, mul(Q[0], mix)), sy = add(ay, mul(Q[1], mix)), sz = add(az, mul(Q[2], mix));
        const float vx_ = mul(mscale, sx), vy_ = mul(mscale, sy), vz_ = mul(mscale, sz);
        const float m = mul(rawf(weights5 + 16ull * (uint32_t)i), scale5);   // (the guest's further * 1.0 is the identity)
        const uint64_t vp = vel + 16ull * (uint32_t)i;
        const float o0 = rawf(vp), o1 = rawf(vp + 4), o2 = rawf(vp + 8), o3 = rawf(vp + 12);
        const float r0 = add(o0, mul(vx_, m)), r1 = add(o1, mul(vy_, m)), r2 = add(o2, mul(vz_, m));
        const float r3 = add(o3, mul(0.0f, m));
        if (!ok) return fail(GEN_VALUE);
        float rec[4] = {r0, r1, r2, r3};
        std::memcpy(jb.data() + 16ull * (uint32_t)i, rec, 16);
        jh[(size_t)i] = 1;
    }
    if (rd_over) return fail(GEN_SHAPE);
    for (int q = 0; q < nrd; q++)
        if (overlap(vel, bytes, rd[q].a, rd[q].n)) return fail(GEN_ALIAS);
    jb_ = jb.data(), jh_ = jh.data();
    return GEN_OK;
}

// the stores of an answered call: the runs of the object's bytes the guest stored, then the velocity records (contiguous runs in one store)
void Run::commit() {
    for (unsigned o = 0; o < sizeof D;) {
        if (!D[o]) { o++; continue; }
        unsigned e = o;
        while (e < sizeof D && D[e]) e++;
        a.cb.store(a.cb.user, a.obj + o, O + o, e - o);
        o = e;
    }
    if (!jb_) return;
    for (uint32_t i = 0; i < jn;) {
        if (!jh_[i]) { i++; continue; }
        uint32_t e = i;
        while (e < jn && jh_[e]) e++;
        a.cb.store(a.cb.user, jvel + 16ull * i, jb_ + 16ull * i, 16u * (e - i));
        i = e;
    }
}

}   // namespace

int integrate_gen(const GenArgs& a) {
    Run r(a);
    const int why = r.run();
    if (why != GEN_OK) return why;
    r.commit();
    return GEN_OK;
}

float gen_frac_tau(float u, float tau, bool* ok) {
    Run r(GenArgs{});
    const float v = r.frac_tau(u, tau);
    if (ok) *ok = r.ok;
    return v;
}

}   // namespace hl::physics
