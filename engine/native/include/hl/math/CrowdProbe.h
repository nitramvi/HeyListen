// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the crowd step's probe kernel (the game's functions at 0x820e2520 and its callee 0x820e1ae0, rank 12 of
// the hot list), bit for bit. Both test a capsule (a segment P-C of radius w, in a frame of two axes M0, M1) against a point A and
// fill a table of 32 four-float records from a byte table: each record is replaced by a candidate when a variant-specific test
// accepts it. The kernel reads everything it needs through the pointers of ProbeIn (host pointers to the guest's memory), computes
// the whole answer in registers (hl/math/Vec.h blocks: every value is tested for the translation's own fast-path rules) and writes
// nothing: the caller stores what ProbeOut says. A call that gives up (a value outside the rules) or whose buffers overlap leaves
// ProbeOut unspecified and nothing stored.
//
// The two functions share their second half: 0x820e2520 runs the first half itself and, in one case (the sum of the two squares
// is zero), or when the point is outside the capsule's radius past an end, runs exactly what 0x820e1ae0 runs with the end point
// (lane 3 set to w[0]) and a zero vector as its second point. probe_seg is that shared part (and 0x820e1ae0's whole body).
#ifndef HL_MATH_CROWDPROBE_H
#define HL_MATH_CROWDPROBE_H

#include <cstdint>

namespace hl::math {

struct ProbeIn {
    const uint8_t* a;        // x0: 16 bytes, the point
    const uint8_t* p;        // x1: 16 bytes, the first end (probe_seg: the end, lane 3 is the radius)
    const uint8_t* c;        // x2: 16 bytes, the second end (probe_seg: the second point, a zero vector from 0x820e2520)
    const uint8_t* w;        // x3: 2 floats, the radius pair (0x820e2520 only)
    const uint8_t* e;        // 2 floats: the amplitude pair (0x820e2520: x4; 0x820e1ae0: x3)
    const uint8_t* s;        // the 0x60-byte record (0x820e2520: x5; 0x820e1ae0: x4, a copy of it)
    const uint8_t* bytes;     // the byte table: 32 rows of 8 bytes (the record's pointer at +0 plus 8)
    const uint8_t* rows;     // the 32 records of 16 bytes: read and replaced (the table x6 points at)
    const uint8_t* out;      // x7: 16 bytes, an accumulator read and written (by some variants)
    const uint8_t* k;        // the constants: 16 bytes at global+0x40
    const uint8_t* one;      // 16 bytes at global+0x60
    const uint8_t* kk;       // 8 bytes at global+0x1e0
    bool fz;                 // FPCR.FZ
};

struct ProbeOut {
    int result;              // w0: 0 or 1
    bool rows_written;       // the 32 records are stored (all of them, as the guest stores every record of a loop)
    bool out_written;        // the 16 bytes at out are stored
    uint32_t fpsr;           // the FPSR bits the call raises beyond the inexact one (DZC: 2)
    float rows[32][4];
    float out[4];
};

// 0x820e2520: 0 answered, 1 buffers overlap, 2 a value outside the exact rules
int probe_main(const ProbeIn& in, ProbeOut& o);
// 0x820e1ae0: same codes
int probe_seg(const ProbeIn& in, ProbeOut& o);

}   // namespace hl::math

#endif
