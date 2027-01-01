// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the cloth integrate operator's arithmetic (hl/physics/Integrate.h). Every operation is the guest's, in
// the guest's order; the fused ones (FMADD, FMSUB) are fused here too. The loop is total: its operations follow Arm's rules for
// NaN (a quiet NaN of the first NaN operand, the default NaN for an invalid operation) and for flush-to-zero.
#include "hl/physics/Integrate.h"

#include <bit>
#include <cmath>
#include <cstring>

#include "hl/c/hl_integrate.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::physics {

namespace {

inline uint32_t B(float f) { return std::bit_cast<uint32_t>(f); }
inline float F(uint32_t b) { return std::bit_cast<float>(b); }
inline uint64_t B(double f) { return std::bit_cast<uint64_t>(f); }
inline double D(uint64_t b) { return std::bit_cast<double>(b); }
inline bool plain(uint32_t b) {   // finite, and not subnormal (a zero is plain)
    const uint32_t e = b & 0x7f800000u;
    return e != 0x7f800000u && (e != 0 || !(b & 0x7fffffu));
}
inline bool is_nan(uint32_t b) { return (b & 0x7fffffffu) > 0x7f800000u; }
inline bool is_snan(uint32_t b) { return is_nan(b) && !(b & 0x400000u); }
inline float neg(float a) { return F(B(a) ^ 0x80000000u); }
inline float ld(const uint8_t* p) { float f; std::memcpy(&f, p, 4); return f; }

struct Fp {
    bool fz;
    float flush(float a) const {
        const uint32_t b = B(a);
        return fz && (b & 0x7f800000u) == 0 ? F(b & 0x80000000u) : a;
    }
    static float quiet(float a) { return F(B(a) | 0x400000u); }
    // Arm's choice among NaN operands: the first signalling one, else the first quiet one (quieted)
    static float nan_of(float a, float b, float c, int n) {
        const float v[3] = {a, b, c};
        for (int i = 0; i < n; i++) if (is_snan(B(v[i]))) return quiet(v[i]);
        for (int i = 0; i < n; i++) if (is_nan(B(v[i]))) return quiet(v[i]);
        return F(0x7fc00000u);
    }
    template <class Op> float bin(float a, float b, Op op) const {
        const float r = op(a, b);
        if (plain(B(a)) && plain(B(b)) && plain(B(r))) return r;
        a = flush(a), b = flush(b);
        if (is_nan(B(a)) || is_nan(B(b))) return nan_of(a, b, 0, 2);
        const float t = op(a, b);
        return is_nan(B(t)) ? F(0x7fc00000u) : flush(t);
    }
    float add(float a, float b) const { return bin(a, b, [](float x, float y) { return x + y; }); }
    float sub(float a, float b) const { return bin(a, b, [](float x, float y) { return x - y; }); }
    float mul(float a, float b) const { return bin(a, b, [](float x, float y) { return x * y; }); }
    // a * b + c, one rounding. Arm's operand order for NaNs: the addend first
    float fma(float a, float b, float c) const {
        const float r = std::fmaf(a, b, c);
        if (plain(B(a)) && plain(B(b)) && plain(B(c)) && plain(B(r))) return r;
        a = flush(a), b = flush(b), c = flush(c);
        const bool prod_invalid = (std::isinf(a) && b == 0.0f) || (std::isinf(b) && a == 0.0f);
        if (is_nan(B(a)) || is_nan(B(b)) || is_nan(B(c))) {
            if (is_nan(B(c)) && !is_snan(B(c)) && prod_invalid && !is_nan(B(a)) && !is_nan(B(b))) return F(0x7fc00000u);
            return nan_of(c, a, b, 3);
        }
        const float t = std::fmaf(a, b, c);
        return is_nan(B(t)) ? F(0x7fc00000u) : flush(t);
    }
};

struct V4 { float l[4]; };

}   // namespace

int powf_fast(const uint8_t* lt, const uint8_t* et, float x, float y, float* out) {
    const uint32_t ix = B(x), iy = B(y);
    if ((iy & 0x7fffffffu) == 0x3f800000u) {
        if (iy >> 31) return 0;   // y = -1: the guest divides
        *out = x;                 // y = 1: the guest returns x as it is
        return 1;
    }
    if (ix - 0x00800000u >= 0x7f800000u - 0x00800000u) return 0;          // x not a positive normal
    if (2u * iy - 1u >= 2u * 0x7f800000u - 1u || (iy & 0x7fffffffu) < 0x00800000u) return 0;   // y zero, infinite, NaN or subnormal
    auto d = [](const uint8_t* p) { double v; std::memcpy(&v, p, 8); return v; };
    const uint32_t tmp = ix - 0x3f330000u, i = (tmp >> 19) & 15u, top = tmp & 0xff800000u, iz = ix - top;
    const int32_t k = (int32_t)top >> 18;
    const double invc = d(lt + 16 * i), logc = d(lt + 16 * i + 8);
    const double A0 = d(lt + 0x100), A1 = d(lt + 0x108), A2 = d(lt + 0x110), A3 = d(lt + 0x118), A4 = d(lt + 0x120);
    const double z = (double)F(iz);
    const double r = std::fma(z, invc, -1.0);
    const double y0 = logc + (double)k;
    const double r2 = r * r;
    const double yy = std::fma(A0, r, A1);
    const double p = std::fma(A2, r, A3);
    double q = std::fma(A4, r, y0);
    const double r4 = r2 * r2;
    q = std::fma(p, r2, q);
    const double ylogx = std::fma(yy, r4, q) * (double)y;
    if ((B(ylogx) & 0x7fff800000000000ull) >= 0x40af800000000000ull) return 0;   // overflow or underflow: the guest's own handling
    const double kd = std::round(ylogx);
    const int64_t ki = (int64_t)kd;
    const double rr = ylogx - kd;
    uint64_t T;
    std::memcpy(&T, et + 8 * (ki & 31), 8);
    const double p2 = std::fma(d(et + 0x130), rr, d(et + 0x138));
    const double rr2 = rr * rr;
    const double q2 = std::fma(d(et + 0x140), rr, 1.0);
    const uint64_t sbits = T + ((uint64_t)(uint32_t)(int32_t)ki << 47);
    const double res = std::fma(p2, rr2, q2) * D(sbits);
    const float f = (float)res;
    const uint32_t fb = B(f);
    if (!plain(fb) || (fb & 0x7f800000u) == 0) return 0;   // a tiny, infinite or NaN answer: the guest's flags and flushing rules
    *out = f;
    return 1;
}

uint32_t integrate_loop(const LoopArgs& a) {
    const Fp fp{a.fz};
    uint32_t slow = 0;
    const float one = 1.0f, thr = F(0x34000000u), s14z = 0.0f, ngz = F(0x80000000u);
    (void)s14z;
    auto pw = [&](float x, float y) {
        float r;
        if (powf_fast(a.lt, a.et, x, y, &r)) return r;
        slow++;
        return a.powf_slow(a.user, x, y);
    };
    const float damp = ld(a.sim + 0x1c), d0 = ld(a.sim + 0x44), d1 = ld(a.sim + 0x48), d2 = ld(a.sim + 0x4c);
    for (uint32_t i = 0; i < a.n; i++) {
        const uint8_t* w16 = a.weights + 16 * (size_t)i;
        const float w = ld(w16);
        if (fp.flush(w) == 0.0f) continue;
        const uint8_t* p = a.pos + 16 * (size_t)i;
        const float s14 = fp.add(a.gx, ld(p)), s10 = fp.add(a.gy, ld(p + 4)), s11 = fp.add(a.gz, ld(p + 8));
        const float s8 = pw(fp.sub(one, damp), a.ydt);
        float s0 = fp.fma(ngz, 0.0f, one);   // sp+0x14 (-0.0) * s12 (0.0) + 1.0, fused
        s0 = pw(s0, a.ydt);
        s0 = fp.fma(neg(s8), s0, one);       // 1.0 - s8 * s0, fused
        if (!(s0 > thr)) continue;           // FCMP / B.LE: also taken when unordered
        const uint8_t* q = a.prev + 16 * (size_t)i;
        float s3 = fp.add(a.gx, ld(q)), s1 = fp.add(a.gy, ld(q + 4)), s2 = fp.add(a.gz, ld(q + 8));
        s3 = fp.sub(s14, s3);
        uint8_t* vp = a.vel + 16 * (size_t)i;
        V4 v4;
        std::memcpy(v4.l, vp, 16);
        const float s5 = neg(s0), inv = a.inv_dt;
        s3 = neg(fp.mul(inv, s3));
        s1 = fp.sub(s10, s1);
        s2 = fp.sub(s11, s2);
        s3 = fp.mul(s0, s3);
        s1 = neg(fp.mul(inv, s1));
        s2 = neg(fp.mul(inv, s2));
        V4 v5;
        for (int k = 0; k < 4; k++) v5.l[k] = fp.mul(v4.l[k], s5);
        s1 = fp.mul(s0, s1);
        s2 = fp.mul(s0, s2);
        for (int k = 0; k < 4; k++) v4.l[k] = fp.add(v4.l[k], v5.l[k]);
        s3 = fp.mul(w, s3);
        s1 = fp.mul(w, s1);
        s2 = fp.mul(w, s2);
        s3 = fp.mul(inv, s3);
        s1 = fp.mul(inv, s1);
        s2 = fp.mul(inv, s2);
        const float add1[4] = {s3, s1, s2, 0.0f};
        V4 v1;
        for (int k = 0; k < 4; k++) v1.l[k] = fp.add(v4.l[k], add1[k]);
        const float e0 = neg(fp.mul(d0, w)), e1 = neg(fp.mul(d1, w)), e2 = neg(fp.mul(d2, w));
        const float add2[4] = {fp.mul(s0, e0), fp.mul(s0, e1), fp.mul(s0, e2), 0.0f};
        V4 v0;
        for (int k = 0; k < 4; k++) v0.l[k] = fp.add(v1.l[k], add2[k]);
        a.store(a.user, vp, reinterpret_cast<const uint8_t*>(v0.l));
    }
    return slow;
}

}   // namespace hl::physics

extern "C" uint32_t hl_integrate_loop(const hl_integrate_args* a) {
    hl::physics::LoopArgs l{};
    l.n = a->n;
    l.weights = a->weights;
    l.pos = a->pos;
    l.prev = a->prev;
    l.vel = a->vel;
    l.sim = a->sim;
    l.gx = a->gx, l.gy = a->gy, l.gz = a->gz;
    l.dt = a->dt, l.inv_dt = a->inv_dt, l.ydt = a->ydt;
    l.fz = a->fz != 0;
    l.lt = a->lt, l.et = a->et;
    l.powf_slow = a->powf_slow;
    l.user = a->user;
    l.store = a->store;
    return hl::physics::integrate_loop(l);
}

extern "C" int hl_integrate_powf(const uint8_t* lt, const uint8_t* et, float x, float y, float* out) {
    return hl::physics::powf_fast(lt, et, x, y, out);
}
