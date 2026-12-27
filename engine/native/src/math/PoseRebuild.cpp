// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the pose rebuild loop (hl/math/PoseRebuild.h). Written from the guest function's Arm code
// (every compare, every float operation in its order); docs/native-engine/b2-g13.md has the field map.
#include "hl/math/PoseRebuild.h"

#include <cstring>
#include <vector>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {
namespace {

struct Mem {
    const PoseRebuildEnv& e;
    bool bad = false;
    template <class T> T get(uint64_t a) {
        T v{};
        if (!e.ok(a, sizeof(T))) {
            bad = true;
            return v;
        }
        std::memcpy(&v, e.mem + a, sizeof(T));
        return v;
    }
    uint8_t u8(uint64_t a) { return get<uint8_t>(a); }
    uint16_t u16(uint64_t a) { return get<uint16_t>(a); }
    uint32_t u32(uint64_t a) { return get<uint32_t>(a); }
    uint64_t u64(uint64_t a) { return get<uint64_t>(a); }
    float f(uint64_t a) { return f32(get<uint32_t>(a)); }
};

// one rebuilt bone, to be written after the whole loop passed its tests
struct Rec {
    uint64_t flag_addr;   // the object's u16 at +0x12 (bit 8 set)
    uint64_t pose;        // the pose record (0x60 bytes): word +0, vector +0x10, matrix columns +0x20..+0x60
    float pos[3];
    float cols[4][4];     // the four vectors stored at +0x20, +0x30, +0x40, +0x50 (lane 3 is zero)
};

thread_local std::vector<Rec> recs;

constexpr float kEps = 1.1920928955078125e-07f;   // 2^-23: the guest's tiny-scale threshold

// the bone loop (its tests and arithmetic, nothing stored); returns a PoseRebuildWhy
int bone_loop(Mem& m, const PoseRebuildEnv& env, uint64_t D, uint64_t F, uint32_t n, const uint64_t* dflt) {
    (void)env;
    recs.clear();
    for (uint64_t i = 0; i < n; i++) {
        const uint32_t cnt20 = m.u32(D + 0x10);
        const uint64_t arr = m.u64(D + 0x18);
        const uint64_t ix = i < cnt20 ? i : 0;
        const uint16_t present = m.u16(arr + ix * 8 + 2);
        if (m.bad) return kPrUnreadable;
        if (present == 0) continue;
        if ((int64_t)i >= (int64_t)(int32_t)m.u32(F + 8)) continue;
        if ((i & 0xffffu) == 0xffffu) continue;
        const uint32_t w8 = m.u32(m.u64(F + 0x10) + i * 4);
        if (m.bad) return kPrUnreadable;
        if (w8 >= 0xffff0000u || (w8 & 0xffffu) == 0xffffu) continue;

        const uint64_t E = m.u64(D + 8);
        const uint32_t g30 = m.u32(E + 0x30);
        const uint64_t H = m.u64(E + 8), Q = m.u64(E + 0x38);
        const int32_t sx16 = (int16_t)i;   // sxth
        const uint32_t w3 = (uint32_t)sx16;
        const int64_t x26 = g30 > w3 ? (int64_t)sx16 : 0;
        const uint32_t hcnt = m.u32(H + 8);
        const uint32_t sel = hcnt > w3 ? w3 : 0;
        const uint64_t x24 = m.u64(H + 0x10) + (uint64_t)((int64_t)(int32_t)sel * 4);
        const int16_t rec0 = (int16_t)m.u16(x24), rec1 = (int16_t)m.u16(x24 + 2);
        const uint64_t t2 = m.u64(m.u64(H + 0x28) + 0x28);
        const uint64_t ent = m.u64(t2 + (uint64_t)((int64_t)rec0 * 8));
        const uint64_t K = m.u64(ent);
        const uint64_t vt = m.u64(K);
        if (m.bad) return kPrUnreadable;
        if (m.u64(vt + 0xa0) != dflt[0]) return m.bad ? kPrUnreadable : kPrVirtual;
        const uint64_t Kf8 = m.u64(K + 0xf8);
        const uint64_t T = m.u64(m.u64(Kf8) + 0x10);
        const uint16_t pp = m.u16(T + (uint64_t)((int64_t)(int32_t)rec1 * 0x58) + 0x22);
        const uint32_t c18 = m.u32(H + 0x18);
        const uint32_t csel = c18 > w3 ? w3 : 0;
        const uint16_t flags = m.u16(m.u64(H + 0x20) + (uint64_t)((int64_t)(int32_t)csel * 4) + 2);
        if (m.bad) return kPrUnreadable;
        if (m.u64(vt + 0x68) != dflt[1]) return m.bad ? kPrUnreadable : kPrVirtual;
        if (m.u64(vt + 0x50) != dflt[2]) return m.bad ? kPrUnreadable : kPrVirtual;   // (the store step's slot)
        const uint64_t pose = m.u64(Kf8 + 0x18) + (uint64_t)((int64_t)(int32_t)rec1 * 0x60);
        Rec r;
        r.flag_addr = K + 0x12;
        r.pose = pose;
        for (int k = 0; k < 3; k++) r.pos[k] = m.f(pose + 0x10 + 4 * k);
        if (m.bad || !m.e.ok(pose, 0x60) || !m.e.ok(K + 0x12, 2)) return kPrUnreadable;

        Guard g;
        float sx = 1.0f, sy = 1.0f, sz = 1.0f;   // s5, s4, s3
        if (!(flags & 1u)) {
            if (m.u64(vt + 0x30) != dflt[3]) return m.bad ? kPrUnreadable : kPrVirtual;
            const uint16_t lim = m.u16(m.u64(Kf8) + 0x38);
            if ((int32_t)pp < (int32_t)lim) {
                if (m.u64(vt + 0x68) != dflt[1]) return m.bad ? kPrUnreadable : kPrVirtual;
                const uint64_t pose2 = m.u64(Kf8 + 0x18) + (uint64_t)((int64_t)(int16_t)pp * 0x60);
                const float q0 = m.f(pose2 + 0x10), q1 = m.f(pose2 + 0x14), q2 = m.f(pose2 + 0x18);
                if (m.bad) return kPrUnreadable;
                // (a zero would raise the divide-by-zero flag in the guest's unconditional FDIV: not modelled, declined)
                if (!(ordinary(q0) && ordinary(q1) && ordinary(q2)) || is_zero(q0) || is_zero(q1) || is_zero(q2)) return kPrValue;
                // fdiv, fcmp q, 2^-23, fcsel (less: zero)
                const float d0 = g.div(1.0f, q0), d1 = g.div(1.0f, q1), d2 = g.div(1.0f, q2);
                sx = q0 < kEps ? 0.0f : d0;
                sy = q1 < kEps ? 0.0f : d1;
                sz = q2 < kEps ? 0.0f : d2;
            }
        }
        const uint64_t qa = Q + (uint64_t)(x26 * 0x1c);
        const float r0 = g.in(m.f(qa)), r1 = g.in(m.f(qa + 4)), r2 = g.in(m.f(qa + 8)), r3 = g.in(m.f(qa + 12));
        const float v0 = g.in(m.f(qa + 0x10)), v1 = g.in(m.f(qa + 0x14)), v2 = g.in(m.f(qa + 0x18));
        if (m.bad) return kPrUnreadable;
        // the quaternion's matrix, in the guest's order of operations
        const float a = g.add(r1, r1), b = g.add(r0, r0), c = g.add(r2, r2), d = g.add(r3, r3);
        const float s17 = g.mul(r1, a), s22 = g.mul(r0, b), s20 = g.mul(r2, c), s23 = g.mul(r1, b), s21 = g.mul(r2, b);
        const float s16 = g.mul(a, r2), s18 = g.mul(r2, d), s7 = g.mul(r0, d), s6 = g.mul(r1, d);
        const float t19 = g.sub(1.0f, s17), t22 = g.sub(1.0f, s22);
        const float s24 = g.sub(s23, s18), s25 = g.add(s21, s6), u18 = g.add(s23, s18), u23 = g.sub(s16, s7);
        const float u6 = g.sub(s21, s6), u7 = g.add(s16, s7);
        const float u19 = g.sub(t19, s20), u20 = g.sub(t22, s20), u16 = g.sub(t22, s17);
        const float o5 = g.mul(sx, v0), o4 = g.mul(sy, v1), o3 = g.mul(sz, v2);
        if (!g.ok) return kPrValue;
        // columns as the guest stores them: (u19, u18, u6), (s24, u20, u7), (s25, u23, u16), (o5, o4, o3), lane 3 zero
        const float cols[4][4] = {{u19, u18, u6, 0.0f}, {s24, u20, u7, 0.0f}, {s25, u23, u16, 0.0f}, {o5, o4, o3, 0.0f}};
        std::memcpy(r.cols, cols, sizeof cols);
        recs.push_back(r);
    }
    return m.bad ? kPrUnreadable : kPrAnswered;
}

}   // namespace

int pose_rebuild(const PoseRebuildEnv& env, uint64_t obj, uint32_t flag, const uint64_t defaults[4]) {
    Mem m{env};
    const uint64_t B0 = m.u64(obj + 0x20);
    if (m.bad) return kPrUnreadable;
    if (B0 == 0) return kPrAnswered;
    // the tail's fields and the mode word are read below; the whole range at once
    if (!env.ok(B0 + 0x180, 0xb0)) return kPrUnreadable;

    bool tail_only = true, clear_bits = false;
    uint64_t D = 0, F = 0;
    uint32_t n = 0;
    const uint32_t mode = m.u32(B0 + 0x228);
    if (!(flag & 1u) && (mode & 0x88u) == 8u) {
        const uint64_t C = m.u64(B0 + 0x1c8);
        D = C ? m.u64(C + 0x1a8) : 0;
        if (m.bad) return kPrUnreadable;
        if (!C || !D || (m.u16(C + 0x1f6) & 0x800u)) {
            clear_bits = true;   // mode &= ~0x88, then the tail
        } else {
            // the removal scan: an element flagged 1 would run the guest's removal (virtual calls and stores): translated
            uint64_t node = m.u64(D + 0x48);
            const uint64_t sentinel = D + 0x40;
            for (uint32_t guard = 0; node != sentinel; guard++) {
                if (guard > (1u << 20) || m.bad) return kPrUnreadable;
                const uint64_t el = m.u64(node - 8);
                if (m.u8(el + 8) == 1) return m.bad ? kPrUnreadable : kPrRemoval;
                node = m.u64(node + 8);
            }
            F = m.u64(m.u64(D + 8) + 8);
            n = m.u32(F + 8);
            if (m.bad) return kPrUnreadable;
            if ((int32_t)n >= 1) {
                tail_only = false;
                const int why = bone_loop(m, env, D, F, n, defaults);
                if (why) return why;
            }
        }
    }

    // ---- committed: nothing below declines ----
    if (clear_bits) {
        const uint32_t v = mode & ~0x88u;
        env.store(env.user, B0 + 0x228, &v, 4);
    }
    if (!tail_only) {
        for (const Rec& r : recs) {
            const uint16_t fl = (uint16_t)(m.u16(r.flag_addr) | 0x100u);
            env.store(env.user, r.flag_addr, &fl, 2);
            env.store(env.user, r.pose + 0x20, &r.cols[0][0], 32);   // stp q7, q5
            env.store(env.user, r.pose + 0x40, &r.cols[2][0], 32);   // stp q6, q3
            const uint32_t w0 = m.u32(r.pose) & 0xf0ffffffu;
            env.store(env.user, r.pose, &w0, 4);
            const float p[4] = {r.pos[0], r.pos[1], r.pos[2], 0.0f};
            env.store(env.user, r.pose + 0x10, p, 16);
        }
    }
    // the tail: the sub-object call and the flag word
    const uint64_t B = m.u64(obj + 0x20);
    if (m.bad) return kPrAnswered;
    const uint64_t sub = m.u64(B + 0x180);
    if (sub) env.call(env.user, sub);
    if (m.u64(B + 0x1c8)) {
        const uint32_t w = m.u32(B + 0x228);
        if (w & 0x100u) {
            const uint32_t v = w & ((w & 0x80u) ? ~0x188u : ~0x180u);
            env.store(env.user, B + 0x228, &v, 4);
        }
    }
    return kPrAnswered;
}

}   // namespace hl::math
