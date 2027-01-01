// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the frame of the crowd step's capsule probe (hl/math/CrowdFrame.h), written as the geometry it computes.
//
// The steps, in the order the guest computes them (each product and each sum is one rounded float operation; a dot product of three lanes
// is ((x0 y0 + x1 y1) + x2 y2); the fourth lane takes no part in a dot):
//   dP = V.P, dB = V.B, dA = V.A;  P' = P - V dP;  B' = B - V dB;  A' = A - V dA
//   Rc = max(ka + A.w, 0)  (lane 3 of A' and of B' is set to Rc: the guest stores Rc over them)
//   L2 = |B' - A'|^2 over three lanes. L2 == 0: the segment is degenerate (the guest's second callee, zero second point).
//   otherwise: N = (A' - P').(A' - B'), t = clamp(N / L2, 0, 1), Q = (A' - P') - (A' - B') t, D2 = |Q|^2 over three lanes,
//   RR2 = (Rc + k)^2: D2 > RR2 returns 0 at once; else the first kernel is called.
// Exactness: every operation goes through hl::math::Guard (hl/math/Exact.h), which gives up on any value on which x86 and the translated
// code could tell a result apart (NaN, infinity, subnormal, a result that rounds differently under FZ). A give-up returns 1 with nothing
// decided, and the translated function runs. The fmin / fmax are Arm's (hl/math/Exact.h). No contraction: products and sums stay separate.
#include "hl/math/CrowdFrame.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

// the guest's three-lane dot product: (x0 y0 + x1 y1) + x2 y2
float dot3(Guard& g, const float* x, const float* y) {
    const float p0 = g.mul(x[0], y[0]);
    const float p1 = g.mul(x[1], y[1]);
    const float p2 = g.mul(x[2], y[2]);
    return g.add(g.add(p0, p1), p2);
}

// the three-lane squared length: (x0 x0 + x1 x1) + x2 x2
float sqlen3(Guard& g, const float* x) { return dot3(g, x, x); }

}   // namespace

int crowd_frame(const CrowdFrameIn& in, CrowdFrameOut& o) {
    Guard g;
    float P[4], V[4], A[4], B[4];
    std::memcpy(P, in.point, 16);
    std::memcpy(V, in.axis, 16);
    std::memcpy(A, in.a, 16);
    std::memcpy(B, in.b, 16);
    for (int i = 0; i < 4; i++) {
        g.in(P[i]);
        g.in(V[i]);
        g.in(A[i]);
        g.in(B[i]);
    }
    const float ka = g.in(in.k_radius);
    const float k60 = g.in(in.k_limit);

    const float dP = dot3(g, V, P);
    const float dB = dot3(g, V, B);
    const float dA = dot3(g, V, A);

    float Pp[4], Ap[4], Bp[4];
    for (int i = 0; i < 4; i++) Pp[i] = g.sub(P[i], g.mul(V[i], dP));
    // lanes 0..2 of A' and B'; lane 3 is the radius, set below
    for (int i = 0; i < 3; i++) {
        Ap[i] = g.sub(A[i], g.mul(V[i], dA));
        Bp[i] = g.sub(B[i], g.mul(V[i], dB));
    }
    const float Rc = fmax(g.add(ka, A[3]), 0.0f);
    Ap[3] = Rc;
    Bp[3] = Rc;
    if (!g.ok) return 1;

    // the segment's squared length, B' - A'
    float DL[3];
    for (int i = 0; i < 3; i++) DL[i] = g.sub(Bp[i], Ap[i]);
    const float L2 = sqlen3(g, DL);
    if (!g.ok) return 1;

    if (L2 == 0.0f) {   // the guest's degenerate case: its second kernel with a zero second point
        o.kind = CrowdFrameKind::segment;
        std::memcpy(o.point, Pp, 16);
        std::memcpy(o.a, Ap, 16);
        std::memcpy(o.b, Bp, 16);
        o.radius[0] = Rc;
        o.radius[1] = Rc;
        return 0;
    }

    // F = A' - P', E = A' - B' (three lanes), N = F . E, t = clamp(N / L2, 0, 1)
    float F[3], E[3];
    for (int i = 0; i < 3; i++) {
        F[i] = g.sub(Ap[i], Pp[i]);
        E[i] = g.sub(Ap[i], Bp[i]);
    }
    const float RR = g.add(Rc, k60);
    const float RR2 = g.mul(RR, RR);
    const float N = dot3(g, F, E);
    float t = g.div(N, L2);   // L2 is the squared length of A' - B' too (the same three products, the same sums)
    if (!g.ok) return 1;
    t = fmin(t, 1.0f);
    t = fmax(t, 0.0f);

    // Q = F - E t, its three-lane squared length against RR2
    float Q[3];
    for (int i = 0; i < 3; i++) Q[i] = g.sub(F[i], g.mul(E[i], t));
    const float D2 = sqlen3(g, Q);
    if (!g.ok) return 1;

    if (D2 > RR2) {   // the guest returns 0 at once
        o.kind = CrowdFrameKind::none;
        return 0;
    }
    o.kind = CrowdFrameKind::probe;
    std::memcpy(o.point, Pp, 16);
    std::memcpy(o.a, Ap, 16);
    std::memcpy(o.b, Bp, 16);
    o.radius[0] = Rc;
    o.radius[1] = Rc;
    return 0;
}

}   // namespace hl::math
