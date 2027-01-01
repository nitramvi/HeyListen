// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the view-volume summary of the game's function at 0x8025bcc0 (NATIVE batch 2, rescue 5; docs/native-engine/b2-rescue5.md).
// A camera-like record holds a 3x4 affine block and (after a translated callee has made it) a 4x4 projection block. The function inverts both,
// maps the eight corners of the clip box (x, y = +-1, z one of two depths picked by a global mode and the block's own values) through them
// (perspective divide per corner), and from the eight world corners makes the volume's near and far centres, its midpoint, two radii, and a
// block of packed 8 / 12 / 16-bit fields (float-to-16-bit packs of eight record fields, byte clamps of eight more).
// Pure arithmetic on a copy of the inputs: the host (engine/host/hl_b2e9.c) reads the record and stores what the kernel returns.
#ifndef HL_MATH_VIEWVOLUME_H
#define HL_MATH_VIEWVOLUME_H

#include <cstdint>

namespace hl::math {

struct ViewVolumeIn {
    float a[16];            // the 4x4 block the callee left, row-major (record +0x1a4 on the game's call)
    float b[12];            // the 3x4 affine block (record +0x110, rows of 16 bytes: three rows of x y z translation)
    uint32_t depth_mode;    // the int the pointer at 0x84ca5858 designates: 0, 1 or 2+ choose the two clip depths
    uint32_t flags;         // record +0x5f8 (bit 7: the two byte fields +0x7cc / +0x7d0 are not made)
    float f66c, f678, f6a4, f6a8, f6ac, f6b4, f6b8, f7cc, f7d0, f838, f83c, f840, f848, f84c, f850, f854, f858, f85c;   // record floats by offset
    uint32_t w80c, w810, w860;   // record words (+0x80c, +0x810 are packed to 16 bits as bit patterns)
    uint8_t b844;           // record byte +0x844
    float k;                // the scale the game keeps at 0x83e61010 (a clamped fraction becomes fraction * k + 0.5)
    bool fz;                // FPCR.FZ
};

struct ViewVolumeOut {
    float mid[3];           // x21 +0x10: the midpoint of the near and far centres
    float mid_radius;       // +0x1c: distance from corner 4 to it
    float near_c[3];        // +0x20: the near face's centre (corners 0..3)
    float far_radius;       // +0x2c: distance from corner 4 to the far centre
    float far_c[3];         // +0x30: the far face's centre (corners 4..7)
    uint32_t pack[8];       // x20 +0x40..+0x5f: words 4 and 5 are the zero the game stores as one 64-bit word
};

// The game's float-to-16-bit pack of a binary32 bit pattern: sign, then 5 exponent bits (exponent 113..142 -> 1..30) and the top 10 mantissa bits
// truncated; a zero, a subnormal and anything below 2^-14 is a signed zero; 2^16 and above and infinity is sign | 0x7c00; a NaN is sign | 0x7fff
// (quiet) or sign | 0x7dff (signalling). A pure function.
uint32_t pack16(uint32_t f32bits);

// 1: answered; 2: declined (nothing is decided: out is unspecified). *total is set when the total policy answered
int view_volume(const ViewVolumeIn& in, ViewVolumeOut& out, bool* total = nullptr);

}   // namespace hl::math

#endif
