// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: four small hot leaf kernels of the game (NATIVE batch 2, packet P02), written from what they compute:
//   box_within       two 3-row boxes (three 16-byte rows each) agree within a tolerance: every |a - b| per lane, the largest of the three
//                    rows, tested against one threshold (lanes 0..2)
//   transpose_rows   a 4x4 float matrix (four row vectors) stored as its first three columns, optionally with a translation added to
//                    the last row's three lanes first
//   size_by_mode     a vector's extent / length and a scale folded into one float under a mode, a pair result (x0 / v0) the caller packs
//   table_value      one float of a table picked by row / column, with a fixed replacement for a positive value on some rows
// Every kernel answers 0 or declines with 2 (a value the exact rules of hl/math/Exact.h do not cover: NaN, infinity, subnormal, a
// result near the smallest normal) and writes nothing then.
#ifndef HL_MATH_SMALLKERNELS_H
#define HL_MATH_SMALLKERNELS_H

#include <cstdint>

namespace hl::math {

// a, b: three rows of four floats each (48 bytes). within = 1 when, for lanes 0..2, the largest |a - b| over the rows is <= eps.
int box_within(const uint8_t* a, const uint8_t* b, float eps, int* within);

// m: four rows of four floats (64 bytes). out: twelve floats, the columns 0..2 of m as rows. translation (3 floats, or null) is added to
// m's last row lanes 0..2 before they are taken (the columns' fourth lane).
int transpose_rows(const uint8_t* m, const uint8_t* translation, float out[12]);

struct SizeSel {
    bool has_flag;      // the owner record's flag byte bit 0
    uint32_t sel;       // when has_flag: the 3-bit selector field
    bool has_cfg;       // the configuration record exists
    int32_t mode;       // its mode word
};
// v: three floats. scale: the incoming float. Result: the float's bits. Returns 1 (not 0) when the result is `scale` itself, untouched: the
// guest then leaves its vector register as it was; 0 when it was computed (the register's other lanes are zeroed).
int size_by_mode(const SizeSel& s, const uint8_t* v, float scale, uint32_t* result_bits);

// the table position: count / stride / row from the table header, sel6 the top six bits of the selector word
int64_t table_index(uint32_t count, uint32_t stride, uint32_t row, uint64_t sel6);
// the value after the table: bits is returned unchanged for a negative or infinite one; a positive / zero / NaN one is replaced by
// `fallback_bits` when row is 6..8 and `replace` is set
uint32_t table_post(uint32_t bits, uint32_t row, bool replace, uint32_t fallback_bits);

}   // namespace hl::math

#endif
