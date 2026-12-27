// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the rotation step of 0x814f7080 (NATIVE batch 2, packet P12; docs/native-engine/b2-p12.md).
// One entry (0x50 bytes, its four vectors at +0x00, +0x10, +0x20, +0x30, a word at +0x40 and a float at +0x44) is advanced by a step h
// from a parameter record p. Its two rows of a 3x3 rotation R0 and R1 come from one of two sources, chosen by bits 4-5 of p[2]:
//  - a quaternion (x, y, z, w) = p at +0x20, +0x24, +0x28, +0x2c: R0 = (1-2(y2+z2), 2(xy-zw), 2(xz+yw)), R1 = (2(xy+zw), 1-2(x2+z2), 2(yz-xw));
//  - three angles (p at +0x20, +0x24, +0x28), each turned into fixed point and read as a 256-entry table of four floats with a linear
//    fraction (the table at the game's pointer 0x84cb4dc8), the three interpolated pairs multiplied into the two rows.
// The entry's +0x20 vector gets R0 * h added, its +0x30 vector R1 * h. Then by the owner's flag: plain (bit 0 clear): the +0x00 and +0x10
// vectors get the parameter's (+4, +8, +0x0c) and (+0x10, +0x14, +0x18) triples times h added; damped: the +0x00 vector becomes the three
// powers powf(p[+4], h), powf(p[+8], h), powf(p[+0x0c], h) times the vector itself (or a 16-byte constant of the game when |+0x44| is
// below 1e-5), and the +0x10 vector is as in the plain case. Both: the word at +0x40 becomes its word | ~(p's first word), the float at
// +0x44 becomes h + itself, and that sum is the result.
#ifndef HL_MATH_ROTQUAT_H
#define HL_MATH_ROTQUAT_H

#include <cstdint>

namespace hl::math {

struct RotQuatIn {
    const uint8_t* p;      // the parameter record (0x30 bytes)
    const uint8_t* e;      // the entry (0x48 bytes, read)
    const uint8_t* tbl;    // the 256 x 16-byte table; needed only when p[2] has no bit 4 or 5 (the angle mode)
    const uint8_t* ident;  // the game's 16-byte constant; read only when damped and |+0x44| is below 1e-5
    bool damped;
    float h;
    void* user;
    float (*powf)(void* user, float x, float y);   // the game's powf (translated, a callback); used only when damped
};

struct RotQuatOut {
    float e0[4], e10[4], e20[4], e30[4];
    uint32_t w40;
    float s44;   // also the result
};

// 1: answered (out is the entry's new value); 2: declined. A decline after the powf callbacks is possible: the callbacks write nothing
// the caller must keep, and the caller restores its own registers.
int rot_quat_step(const RotQuatIn& a, RotQuatOut& out);

}   // namespace hl::math

#endif
