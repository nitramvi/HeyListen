// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the crowd step's frame of the capsule probe (the game's function at 0x820e2350, a front end of hl/math/CrowdProbe.h's
// kernels), bit for bit. The function projects a point P and a capsule's two ends A and B off an axis vector V (each one minus V times the dot
// product of V with it, three lanes), takes the radius Rc from the segment's first end and a float of the caller's record, decides from the
// projected distances which of the two probe kernels the guest calls (or that it returns 0 at once), and passes them the frame: the point,
// the two ends with radius Rc in lane 3, and the radius pair (Rc, Rc). Nothing is stored here: the caller writes the frame and calls the
// translated kernel (0x820e2520, or 0x820e1ae0 for a degenerate segment), so the kernels remain the guest's own callees.
#ifndef HL_MATH_CROWDFRAME_H
#define HL_MATH_CROWDFRAME_H

#include <cstdint>

namespace hl::math {

struct CrowdFrameIn {
    const uint8_t* point;    // guest x0 + 0x30: 16 bytes, P
    const uint8_t* axis;     // guest x2: 16 bytes, V
    const uint8_t* a;        // guest x1 + 0: 16 bytes, the first end A (lane 3 is the radius)
    const uint8_t* b;        // guest x1 + 0x10: 16 bytes, the second end B
    float k_radius;          // guest x0 + 0xa0 (a float), added to A's lane 3
    float k_limit;           // guest x0 + 0x60 (a float), added to the radius before it is squared
};

enum class CrowdFrameKind : uint8_t {
    none = 0,       // the guest returns 0 at once (nothing is called)
    probe = 1,      // the guest calls 0x820e2520 with P, B, A, the radius pair (Rc, Rc)
    segment = 2,    // the guest calls 0x820e1ae0 with P, B (lane 3 = Rc) and the zero vector
};

struct CrowdFrameOut {
    CrowdFrameKind kind;
    float point[4];          // P' (the frame's point)
    float a[4];              // A' (lane 3 = Rc)
    float b[4];              // B' (lane 3 = Rc)
    float radius[2];         // (Rc, Rc): the probe's radius pair
};

// 0: the frame is in out (kind says what the guest calls); 1: a value outside the exact rules (the guest's function runs instead; nothing
// is to be stored)
int crowd_frame(const CrowdFrameIn& in, CrowdFrameOut& out);

}   // namespace hl::math

#endif
