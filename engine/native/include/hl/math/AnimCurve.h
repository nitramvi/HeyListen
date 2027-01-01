// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the game's animation-curve time handling and evaluation (NATIVE batch 2, group g12; docs/native-engine/b2-g12.md).
// Two guest functions, as pure kernels (the calls back into translated code are the host's, host/hl_b2g12.c):
//  - 0x814efe40 "wrap": a time s0 against a curve object's range [lo, hi] (floats at +0x18, +0x1c). Outside it, by the object's mode (two
//    bit fields of its word at +0x10: bits 12-13 above the range, bits 8-9 below): clamp, loop, ping-pong, or loop with a running offset
//    (a float at +0x2c times the number of loops added to the float the caller keeps at [x1]). Inside the range the cached segment of the
//    caller's state record (two floats at +0, +4) is tested; when the time is outside it the segment is rebuilt: for a curve of type 2
//    (bits 4-7 of the word) a uniform one (the integer part of time - lo in the state's word at +8, the two floats at +0 / +4, the byte
//    at +0x1c cleared), else by a function the game keeps in a table (called back, the table entry from bit 10 and bits 0-1 of the word).
//  - 0x814efd20 "eval": wrap, then the value by the type: 0, 1, 3 by a table function (called back), 2 inline: linear interpolation
//    between two consecutive floats of the array at +8 (the segment slope cached in the state at +0xc / +0x10, byte +0x1c); plus the
//    offset the wrap accumulated.
#ifndef HL_MATH_ANIMCURVE_H
#define HL_MATH_ANIMCURVE_H

#include <cstdint>

namespace hl::math {

enum class WrapAction : uint8_t {
    none,          // nothing more: the result is s
    set_segment,   // the state's word at +8 = seg_idx, floats at +0 / +4 = seg_lo / seg_hi, byte at +0x1c = 0
    call,          // the function in the table entry tbl_off is called with (object, state, s); the result is s
};

struct WrapIn {
    const uint8_t* obj;   // the curve object (x0)
    const uint8_t* st;    // the state record (x2): floats at +0 and +4 are read
    float acc;            // the float at [x1] (read only by the offset-looping modes)
    float t;              // s0
    bool fz;
};
struct WrapOut {
    float s;               // s0 after the function (the argument itself when s_written is false)
    bool s_written;        // false: s0 was never written (its upper lanes stay as they were)
    bool store_acc;        // [x1] = acc_out
    float acc_out;
    WrapAction action;
    int32_t seg_idx;
    float seg_lo, seg_hi;
    uint32_t tbl_off;      // call: (bit 10 of the word) * 0x30 + (bits 0-1) * 16, from the table the guest keeps at 0x84cb4db0
};
// 0 answered, 2 a value outside the exact rules (nothing is written by this function either way)
int curve_wrap(const WrapIn& a, WrapOut& o);

struct InlineIn {
    const uint8_t* obj;        // x20
    const uint8_t* st;         // x19 (memory as it is before the wrap's set_segment, if any)
    const uint8_t* arr;        // the float array at the pointer of +8, as a host pointer
    bool seg_set;              // the wrap stage's set_segment (below) is to be taken as already stored
    int32_t seg_idx;
    float seg_lo, seg_hi;
    float t;                   // the wrapped time
    float acc;                 // the offset the wrap accumulated
    bool fz;
};
struct InlineOut {
    float result;              // s0 = value + acc
    bool d3, d4, d1c;          // stores: float at +0xc, float at +0x10, byte at +0x1c
    float st3, st4;
    uint8_t b1c;
};
// type 2's evaluation: 0 answered, 2 outside the exact rules
int curve_inline(const InlineIn& a, InlineOut& o);

}   // namespace hl::math

#endif
