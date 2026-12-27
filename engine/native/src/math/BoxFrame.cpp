// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the box frame kernel (hl/math/BoxFrame.h). The formulas (docs/native-engine/b2-p09.md):
//   the four rows P0..P3 of the input are four points. For each of eight weightings (the sign pattern T of the first two
//   components, and the coefficient of the third: m for the first four, k for the last four) the value of row r is
//   R(r) = p3 + fma(T(p0, p1), p2, coef) with T one of (-p1) - p0, p1 - p0, p0 + p1, p0 - p1. X, Y, Z, W are R of rows 0..3,
//   and the projected point is (X, Y, Z) * (1 / W), each product rounded.
//   The four faces are cross products of differences of the projected points, normalised (when long enough), and the offset is
//   the normal's dot product with a corner.
// The order of every operation is the guest's (that is what makes the bits match), and each one is a Guard call.
#include "hl/math/BoxFrame.h"

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {
namespace {

// the epsilon below which a cross product is not normalised: bits 0x29cccccd (the guest's constant)
const float kEps = f32(0x29cccccdu);

struct Vec {
    float x, y, z;
};

// one row's value under weighting (sign pattern t in 1..4, coefficient coef): p3 + fma(T(p0, p1), p2, coef)
float row_value(Guard& g, int t, const float* p, float coef) {
    float a;
    switch (t) {
        case 1: a = g.sub(-p[1], p[0]); break;
        case 2: a = g.sub(p[1], p[0]); break;
        case 3: a = g.add(p[0], p[1]); break;
        default: a = g.sub(p[0], p[1]); break;
    }
    return g.add(p[3], g.fma(a, p[2], coef));
}

// the projected point of rows 0..3 under weighting (t, coef)
Vec project(Guard& g, const float* in, int t, float coef) {
    const float X = row_value(g, t, in + 0, coef);
    const float Y = row_value(g, t, in + 4, coef);
    const float Z = row_value(g, t, in + 8, coef);
    const float W = row_value(g, t, in + 12, coef);
    const float inv = g.div(1.0f, W);
    return {g.mul(X, inv), g.mul(Y, inv), g.mul(Z, inv)};
}

Vec sub(Guard& g, const Vec& a, const Vec& b) { return {g.sub(a.x, b.x), g.sub(a.y, b.y), g.sub(a.z, b.z)}; }

// a x b, the guest's order: each component is fma(-(b_j a_k), a_i, b_l) with (i, j, k, l) cyclic
Vec cross(Guard& g, const Vec& a, const Vec& b) {
    const float x = g.fma(-g.mul(b.y, a.z), a.y, b.z);
    const float y = g.fma(-g.mul(b.z, a.x), a.z, b.x);
    const float z = g.fma(-g.mul(b.x, a.y), a.x, b.y);
    return {x, y, z};
}

// the dot product in the guest's order: ((y0 * y1) + x0 * x1) + z0 * z1 with each sum fused
float dot(Guard& g, const Vec& p, const Vec& n) { return g.fma(g.fma(g.mul(p.y, n.y), p.x, n.x), p.z, n.z); }

// the unit normal of c, or the zero vector when c is too short to normalise (the guest's skip). A failed Guard is seen by the caller.
void normalise(Guard& g, const Vec& c, Vec& n) {
    const float len2 = g.fma(g.fma(g.mul(c.y, c.y), c.x, c.x), c.z, c.z);
    const float len = g.sqrt(len2);
    if (len <= kEps) {
        n = {0.0f, 0.0f, 0.0f};
        return;
    }
    const float inv = g.div(1.0f, len);
    n = {g.mul(c.x, inv), g.mul(c.y, inv), g.mul(c.z, inv)};
}

}  // namespace

int box_frame(const float in[16], uint32_t mode, float out[kBoxFrameWords]) {
    Guard g;
    float v[16];
    for (int i = 0; i < 16; i++) v[i] = g.in(in[i]);

    // the two coefficients of the guest: m is -1 for mode 0 and 0 otherwise; k is 0 from mode 2 on and 1 below
    const float m = mode == 0 ? -1.0f : 0.0f;
    const float k = mode >= 2 ? 0.0f : 1.0f;

    const Vec A = project(g, v, 1, m), B = project(g, v, 2, m), C = project(g, v, 3, m), D = project(g, v, 4, m);
    const Vec E = project(g, v, 1, k), F = project(g, v, 2, k), G = project(g, v, 3, k), H = project(g, v, 4, k);
    if (!g.ok) return kBoxFrameDeclined;

    Vec n1, n2, n3, n4;
    normalise(g, cross(g, sub(g, A, E), sub(g, B, E)), n1);
    normalise(g, cross(g, sub(g, C, G), sub(g, D, G)), n2);
    normalise(g, cross(g, sub(g, B, F), sub(g, C, F)), n3);
    normalise(g, cross(g, sub(g, D, H), sub(g, A, H)), n4);
    if (!g.ok) return kBoxFrameDeclined;

    const float d1 = dot(g, A, n1), d2 = dot(g, C, n2), d3 = dot(g, B, n3), d4 = dot(g, D, n4);
    if (!g.ok) return kBoxFrameDeclined;

    const Vec corners[8] = {A, B, C, D, E, F, G, H};
    const Vec normals[4] = {n1, n2, n3, n4};
    const float offsets[4] = {d1, d2, d3, d4};
    for (int f = 0; f < 4; f++) {
        out[4 * f] = normals[f].x;
        out[4 * f + 1] = normals[f].y;
        out[4 * f + 2] = normals[f].z;
        out[4 * f + 3] = offsets[f];
    }
    for (int c = 0; c < 8; c++) {
        out[16 + 3 * c] = corners[c].x;
        out[16 + 3 * c + 1] = corners[c].y;
        out[16 + 3 * c + 2] = corners[c].z;
    }
    return kBoxFrameAnswered;
}

}  // namespace hl::math
