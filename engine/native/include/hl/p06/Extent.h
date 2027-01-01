// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine (NATIVE batch 2, packet P06): the support-distance query of a collision shape (guest function 0x803a70c0).
//
// Given a shape, a plane normal (the transform's third row), a query value d and a reference record (its second float is the
// plane offset), the function returns how far the shape's extent along the normal sits from d: it writes `out` (the extent
// beyond d, never negative) and returns `ratio` (the same over the shape's extent length, never negative). Seven shape kinds:
//   box-like kinds ask the shape for its bounding box (a method) and project it on |normal|;
//   the "sphere"-like kinds read their data record (found through method 0 of the shape, with a per-kind static key) and
//   combine its radius with a global clamp;
//   the capsule-like kind builds a segment from two transformed end points and widens it by the same clamp;
//   the compound kind queries each child (a recursive call of this function) and averages the ratios.
// Shape kinds are told apart by a method (slot 2) compared with three cached addresses, else by the integer it returns.
//
// Every float operation is a Guard operation in the guest's order (hl/math/Exact.h): a value the two sides could tell apart (a NaN,
// a subnormal, a division by zero) declines. Methods of the shape are called through Env (translated code), so a decline can come
// after calls: those only read the shape (and the prepare call of the default kind logs a type error at most).
//
// Guard bytes (the first-use initialisation of the function's static keys): a key whose guard byte is clear is not built here; the
// whole call declines and the translation initialises it.
#ifndef HL_P06_EXTENT_H
#define HL_P06_EXTENT_H

#include <cstdint>
#include <cstring>

#include "hl/math/Exact.h"

namespace hl::p06 {

struct ExtentEnv {
    void* user;
    uint8_t* (*ptr)(void* user, uint64_t guest);   // host pointer of a guest address (the scratch bytes are written through it)
    // call the translated guest function fn(args..., s0 = float argument); returns x0 and the float result (v0 low) when asked
    uint64_t (*call)(void* user, uint64_t fn, const uint64_t* args, unsigned nargs, float s0, float* s0_out);
};

struct KeyPair { uint64_t guard_slot, key_slot; };   // pointer slots: [guard_slot] -> guard byte, [key_slot] -> the key object

struct ExtentAddrs {
    uint64_t kind_fn_slot[3];   // the three cached kind methods (box A, compound, box B)
    uint64_t kind_a_slot0;      // slot-0 method of the shape kind A's fast path
    KeyPair key_a, key_zero, key_one, key_four, key_compound;
    uint64_t bbox_arg_slot;     // pointer slot: the argument of the bounding-box method
    uint64_t settings_slot;     // pointer slot of a pointer to a settings object (its +0xc0 record's +0x22c is a float floor)
    uint64_t floor_default;     // the default of that floor (float)
    uint64_t tiny_threshold;    // float: a length at or below it gives the zero direction (capsule kind)
    uint64_t prepare_fn, child_fn, self_fn;   // the prepare check, the child's local bounds, and this function
};

enum class ExtentWhy : int { ok = 0, guard_byte, value, kind, count, stale };

struct ExtentResult { float out, ret; };

namespace extent_detail {
using namespace hl::math;

struct R {
    const ExtentEnv& e;
    template <class T> T rd(uint64_t g) const { T v; std::memcpy(&v, e.ptr(e.user, g), sizeof v); return v; }
    float fin(Guard& g, uint64_t a) const { return g.in(rd<float>(a)); }
};
inline float neg(float a) { return f32(bits(a) ^ 0x80000000u); }
// the clamp that follows a radius: not below `floor`, not above 2000, and 1.0 in place of an infinity or NaN
inline float clamp_radius(float h, float floor_) {
    h = h < floor_ ? floor_ : h;
    h = h > 2000.0f ? 2000.0f : h;
    return (bits(h) & 0x7fffffffu) < 0x7f800000u ? h : 1.0f;
}
inline float floor_value(const R& r, const ExtentAddrs& ad, Guard& g) {
    float f = r.fin(g, ad.floor_default);
    const uint64_t slot = r.rd<uint64_t>(ad.settings_slot);
    uint64_t s = slot ? r.rd<uint64_t>(slot) : 0;
    if (s) {
        const uint64_t rec = r.rd<uint64_t>(s + 0xc0);
        if (rec) f = r.fin(g, rec + 0x22c);
    }
    return f;
}
inline uint64_t key_object(const R& r, KeyPair k, bool& ok) {
    const uint64_t guard = r.rd<uint64_t>(k.guard_slot);
    if (!(r.rd<uint8_t>(guard) & 1u)) { ok = false; return 0; }
    return r.rd<uint64_t>(k.key_slot);
}
// the pointer a shape's method 0 gives for a key
inline uint64_t shape_record(const R& r, uint64_t shape, uint64_t key) {
    const uint64_t method = r.rd<uint64_t>(r.rd<uint64_t>(shape));
    const uint64_t args[2] = {shape, key};
    return r.e.call(r.e.user, method, args, 2, 0.0f, nullptr);
}
}   // namespace extent_detail

// scratch: guest address of 0x400 dead bytes (below the caller's stack), sp_calls: where translated callees may put their frames
// (below scratch). d: the query value (s0), plane/ref/xf pointers as the guest's x1..x3 (x0 = out, written by the caller).
inline ExtentWhy extent_query(const ExtentEnv& env, const ExtentAddrs& ad, uint64_t shape, uint64_t ref, uint64_t xf, float d_in,
                              uint64_t scratch, ExtentResult& res) {
    using namespace hl::math;
    using namespace extent_detail;
    const R r{env};
    Guard g;
    const float d = g.in(d_in);
    if (!g.ok) return ExtentWhy::value;
    float out_s9 = 0, ret_s0 = 0;
    enum Path { P_DEFAULT, P_BOX_A, P_ZERO, P_ONE, P_FOUR, P_COMPOUND } path = P_DEFAULT;

    // ---- which kind ----
    {
        const uint64_t kind_fn = r.rd<uint64_t>(r.rd<uint64_t>(shape) + 0x10);
        if (kind_fn == r.rd<uint64_t>(ad.kind_fn_slot[0])) path = P_BOX_A;
        else if (kind_fn == r.rd<uint64_t>(ad.kind_fn_slot[1])) path = P_COMPOUND;
        else if (kind_fn == r.rd<uint64_t>(ad.kind_fn_slot[2])) path = P_DEFAULT;
        else {
            const uint64_t args[1] = {shape};
            const int32_t code = (int32_t)env.call(env.user, kind_fn, args, 1, 0.0f, nullptr);
            if (code == 1) path = P_ONE;
            else if (code == 0) path = P_ZERO;
            else if (code == 3) path = P_BOX_A;
            else if (code == 4) path = P_FOUR;
            else if (code == 7) path = P_COMPOUND;
            else path = P_DEFAULT;
        }
    }
    bool keys_ok = true;
    // the projected box extent shared by the box kinds: |normal| . (size of the shape's bounding box)
    auto box_projection = [&](uint64_t s) -> float {
        float box[6] = {3.4028235e38f, 3.4028235e38f, 3.4028235e38f, -3.4028235e38f, -3.4028235e38f, -3.4028235e38f};
        std::memcpy(env.ptr(env.user, scratch + 0x38), box, sizeof box);
        const uint64_t method = r.rd<uint64_t>(r.rd<uint64_t>(s) + 0x78);
        const uint64_t args[3] = {s, scratch + 0x38, r.rd<uint64_t>(ad.bbox_arg_slot)};
        env.call(env.user, method, args, 3, 0.0f, nullptr);
        std::memcpy(box, env.ptr(env.user, scratch + 0x38), sizeof box);
        const float ey = g.sub(g.in(box[4]), g.in(box[1]));
        const float ez = g.sub(g.in(box[5]), g.in(box[2]));
        const float ex = g.sub(g.in(box[3]), g.in(box[0]));
        const float nx = fabs_bits(r.fin(g, xf + 0x10)), ny = fabs_bits(r.fin(g, xf + 0x14));
        float sum = g.mul(ex, nx);
        sum = g.fma(sum, ny, ey);
        return g.fma(sum, fabs_bits(r.fin(g, xf + 0x18)), ez);
    };
    // the tail shared by the box kinds: the extent beyond d and the plane offset (reference record's second float)
    auto finish_box = [&](float a, bool gate_positive) {
        const float half = g.fma(g.in(r.rd<float>(ref + 4)), a, -0.5f);
        out_s9 = g.sub(d, half);
        const float q = g.div(out_s9, a);
        ret_s0 = gate_positive ? (a > 0.0f ? q : 0.0f) : q;
    };

    switch (path) {
    case P_DEFAULT: {
        const uint64_t args[1] = {shape};
        env.call(env.user, ad.prepare_fn, args, 1, 0.0f, nullptr);
        finish_box(box_projection(shape), true);
        break;
    }
    case P_BOX_A: {
        const uint64_t key = key_object(r, ad.key_a, keys_ok);
        if (!keys_ok) return ExtentWhy::guard_byte;
        uint64_t s = shape;
        if (r.rd<uint64_t>(r.rd<uint64_t>(shape)) != r.rd<uint64_t>(ad.kind_a_slot0)) s = shape_record(r, shape, key);
        finish_box(box_projection(s), false);
        break;
    }
    case P_ZERO: {
        const uint64_t key = key_object(r, ad.key_zero, keys_ok);
        if (!keys_ok) return ExtentWhy::guard_byte;
        const uint64_t rec = shape_record(r, shape, key);
        const float floor_ = floor_value(r, ad, g);
        const float h = clamp_radius(g.mul(r.fin(g, rec + 0x10), r.fin(g, rec + 0xcc)), floor_);
        const float width = g.add(h, h);
        out_s9 = g.add(g.sub(h, g.in(r.rd<float>(ref + 4))), d);
        ret_s0 = g.div(out_s9, width);
        break;
    }
    case P_ONE: {
        const uint64_t key = key_object(r, ad.key_one, keys_ok);
        if (!keys_ok) return ExtentWhy::guard_byte;
        const uint64_t rec = shape_record(r, shape, key);
        const float k = r.fin(g, rec + 0x10);
        float a[4], b[3];
        for (int i = 0; i < 4; i++) a[i] = r.fin(g, rec + 0xc0 + 4 * i);
        for (int i = 0; i < 3; i++) b[i] = r.fin(g, rec + 0xd0 + 4 * i);
        const float n0 = r.fin(g, xf + 0x10), n1 = r.fin(g, xf + 0x14), n2 = r.fin(g, xf + 0x18), n3 = r.fin(g, xf + 0x1c);
        float u = g.mul(n0, a[0]);
        u = g.fma(u, n1, a[1]);
        u = g.fma(u, n2, a[2]);
        const float t0 = g.mul(a[3], n0);
        const float p = g.fma(n3, u, k);
        float v = g.fma(t0, b[0], n1);
        v = g.fma(v, b[1], n2);
        const float q = g.fma(n3, v, k);
        const float depth = g.mul(b[2], k);
        const float floor_ = floor_value(r, ad, g);
        float lo = p < q ? p : q, hi = p > q ? p : q;
        const float w1 = clamp_radius(depth, floor_);
        lo = g.sub(lo, w1);
        const float w2 = clamp_radius(depth, floor_);
        hi = g.sub(hi, lo);
        out_s9 = g.sub(d, lo);
        const float len = g.add(hi, w2);
        const float qq = g.div(out_s9, len);
        ret_s0 = len > 0.0f ? qq : 0.0f;
        break;
    }
    case P_FOUR: {   // a segment between two end points of the record (scaled by its k), widened by the radius clamp
        const uint64_t key = key_object(r, ad.key_four, keys_ok);
        if (!keys_ok) return ExtentWhy::guard_byte;
        const uint64_t rec = shape_record(r, shape, key);
        const float k = r.fin(g, rec + 0x10);
        const float r0 = r.fin(g, rec + 0xc0), r1 = r.fin(g, rec + 0xc4), r2 = r.fin(g, rec + 0xc8), r3 = r.fin(g, rec + 0xcc);
        const float u0 = r.fin(g, rec + 0xd0), u1 = r.fin(g, rec + 0xd4), u2 = r.fin(g, rec + 0xd8);
        float m[12];   // the reference transform: three rows of four
        for (int i = 0; i < 12; i++) m[i] = r.fin(g, xf + 4 * i);
        const float a0 = g.mul(r0, k), a1 = g.mul(r1, k), a2 = g.mul(r2, k), b0 = g.mul(u0, k), b1 = g.mul(u1, k), b2 = g.mul(u2, k);
        // row 1 (m[4..6]) of the two end points A = (a0, a1, a2) and B = (b0, b1, b2)
        const float ya = g.fma(g.fma(g.mul(m[4], a0), m[5], a1), m[6], a2);
        const float yb = g.fma(g.fma(g.mul(b0, m[4]), b1, m[5]), b2, m[6]);
        // row 0 (m[0..2]) and row 2 (m[8..10])
        const float xa = g.fma(g.fma(g.mul(m[0], a0), m[1], a1), m[2], a2);
        const float za = g.fma(g.fma(g.mul(m[8], a0), m[9], a1), m[10], a2);
        const float xd = g.fma(g.fma(g.fma(neg(xa), b0, m[0]), b1, m[1]), b2, m[2]);   // B.x - A.x, the guest's fused form
        const float zb = g.fma(g.fma(g.mul(b0, m[8]), b1, m[9]), b2, m[10]);
        const float yd = g.sub(yb, ya), zd = g.sub(zb, za);
        const float len = g.sqrt(g.fma(g.fma(g.mul(xd, xd), yd, yd), zd, zd));
        float nx = 0, ny = 0, nz = 0;
        if (!(len <= r.fin(g, ad.tiny_threshold))) {
            const float inv = g.div(1.0f, len);
            nz = g.mul(inv, zd); ny = g.mul(inv, yd); nx = g.mul(inv, xd);
        }
        const float s = g.fma(ny, g.add(nx, nz), 0.0f);
        const float c = g.sqrt(g.fma(1.0f, neg(s), s));
        const float m7 = r.fin(g, xf + 0x1c);
        const float p1 = g.add(ya, m7), p2 = g.add(xa, m7);
        const float h = clamp_radius(g.mul(k, r3), floor_value(r, ad, g));
        const float w = g.mul(h, c);
        const float lo = p1 < p2 ? p1 : p2, hi = p1 > p2 ? p1 : p2;
        const float low = g.sub(lo, w);
        const float span = g.sub(g.add(w, hi), low);
        out_s9 = g.sub(d, low);
        const float q = g.div(out_s9, span);
        ret_s0 = span > 0.0f ? q : 0.0f;
        break;
    }
    case P_COMPOUND: {   // children, each a shape with a placement (quaternion + translation); the mean of their ratios
        const uint64_t key = key_object(r, ad.key_compound, keys_ok);
        if (!keys_ok) return ExtentWhy::guard_byte;
        const uint64_t set = shape_record(r, shape, key);
        if (r.rd<int32_t>(set + 0x198) < 1) return ExtentWhy::count;
        // A child without a placement reuses the previous child's (the guest's registers keep it); the first child must have one.
        // rot[] are the nine terms of the rotation in the order the guest produces them (below); tr the translation.
        float rot[9] = {}, tr[3] = {};
        bool have = false;
        float sum_ret = 0.0f, nchild = 0.0f, max_out = 0.0f;
        for (int64_t i = 0;;) {
            const uint64_t table = r.rd<uint64_t>(set + 0x190);
            const uint64_t child_slot = (uint64_t)i < r.rd<uint32_t>(set + 0x80) ? (uint64_t)i : 0;
            const int32_t at = r.rd<int32_t>(r.rd<uint64_t>(table + 8) + 4 * (uint64_t)i);
            if (at != -1) {
                const uint64_t blk = r.rd<uint64_t>(table + 0x18) + 0x38;
                const uint64_t base = blk + r.rd<uint64_t>(blk);
                if (base) {
                    const uint64_t pl = base + (uint64_t)((int64_t)at * 64);
                    float q[4], t[4];
                    for (int j = 0; j < 4; j++) { q[j] = r.fin(g, pl + 4 * j); t[j] = r.fin(g, pl + 0x10 + 4 * j); }
                    const float x2 = g.add(q[0], q[0]), y2 = g.add(q[1], q[1]), z2 = g.add(q[2], q[2]), w2 = g.add(q[3], q[3]);
                    const float yy = g.mul(y2, q[1]), zz = g.mul(z2, q[2]), xy = g.mul(x2, q[1]), wz = g.mul(w2, q[2]);
                    const float xx = g.mul(x2, q[0]), xz = g.mul(x2, q[2]), yz = g.mul(y2, q[2]), wx = g.mul(w2, q[0]), wy = g.mul(w2, q[1]);
                    const float one_yy = g.sub(1.0f, yy);
                    rot[0] = g.sub(one_yy, zz);   // 1 - yy - zz
                    rot[1] = g.sub(xy, wz);
                    rot[2] = g.add(xz, wy);
                    rot[3] = g.sub(yz, wx);
                    rot[4] = g.add(xy, wz);
                    const float one_xx = g.sub(1.0f, xx);
                    rot[5] = g.sub(one_xx, zz);   // 1 - xx - zz
                    rot[6] = g.sub(xz, wy);
                    rot[7] = g.add(yz, wx);
                    rot[8] = g.sub(one_xx, yy);   // 1 - xx - yy
                    tr[0] = t[0]; tr[1] = t[1]; tr[2] = t[2];
                    have = true;
                }
            }
            if (!have) return ExtentWhy::stale;
            const uint64_t child = r.rd<uint64_t>(r.rd<uint64_t>(set + 0x88) + child_slot * 0x48);
            // the child's local centre (three floats in scratch), moved by the placement and by the reference transform
            const uint64_t cargs[4] = {scratch + 0x38, child, 0, 0};
            env.call(env.user, ad.child_fn, cargs, 4, 0.0f, nullptr);
            const float c0 = r.fin(g, scratch + 0x38), c1 = r.fin(g, scratch + 0x3c), c2 = r.fin(g, scratch + 0x40);
            float px = g.fma(tr[0], c0, rot[0]);
            px = g.fma(px, c1, rot[1]);
            px = g.fma(px, c2, rot[2]);
            float py = g.fma(tr[1], c0, rot[4]);
            py = g.fma(py, c1, rot[5]);
            py = g.fma(py, c2, rot[3]);
            float pz = g.fma(tr[2], c0, rot[6]);
            pz = g.fma(pz, c1, rot[7]);
            pz = g.fma(pz, c2, rot[8]);
            float m[12];
            for (int j = 0; j < 12; j++) m[j] = r.fin(g, xf + 4 * j);
            const float x0 = g.fma(m[3], px, m[0]), x1 = g.fma(m[7], m[4], px), x2 = g.fma(m[11], m[8], px);
            const float ox = g.fma(g.fma(x0, py, m[1]), pz, m[2]);
            const float oy = g.fma(g.fma(x1, m[5], py), m[6], pz);
            const float oz = g.fma(g.fma(x2, m[9], py), m[10], pz);
            if (!g.ok) return ExtentWhy::value;
            const float outv[3] = {ox, oy, oz}, zero = 0.0f;
            std::memcpy(env.ptr(env.user, scratch + 0x38), outv, 12);
            std::memcpy(env.ptr(env.user, scratch + 0x34), &zero, 4);
            const uint64_t sargs[4] = {scratch + 0x34, child, scratch + 0x38, xf};
            float ret_child = 0;
            env.call(env.user, ad.self_fn, sargs, 4, d, &ret_child);
            sum_ret = g.add(g.in(ret_child), sum_ret);
            const float out_child = r.fin(g, scratch + 0x34);
            nchild = g.add(nchild, 1.0f);
            max_out = max_out > out_child ? max_out : out_child;
            if (++i >= (int64_t)r.rd<int32_t>(set + 0x198)) break;
        }
        const float q = g.div(sum_ret, nchild);
        out_s9 = max_out;
        ret_s0 = nchild > 0.0f ? q : 0.0f;
        break;
    }
    }
    if (!g.ok) return ExtentWhy::value;
    res.out = out_s9 < 0.0f ? 0.0f : out_s9;
    res.ret = ret_s0 < 0.0f ? 0.0f : ret_s0;
    return ExtentWhy::ok;
}

}   // namespace hl::p06

#endif
