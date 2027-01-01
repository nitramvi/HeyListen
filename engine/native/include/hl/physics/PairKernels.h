// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the pure arithmetic stretches inside the collision pair updater at guest 0x819783e0 (NATIVE batch 2,
// packet P05, docs/native-engine/b2-p05.md). The function as a whole is a work-queue driver with allocation, an atomic callee
// and virtual calls between its iterations, so it is NOT a native unit (the notes say why); these four kernels are the pieces of
// it that are plain functions of memory, written by meaning and checked game-free against a reference. They are not wired to a
// gate: a mid-function hook (a lift hook at the first instruction of each stretch) is what would use them.
// All of them follow hl/math/Exact.h: every operand and result must be ordinary (finite, not subnormal, results above the
// smallest normal or an exact zero); otherwise the kernel gives up (returns false) having written nothing.
#ifndef HL_PHYSICS_PAIRKERNELS_H
#define HL_PHYSICS_PAIRKERNELS_H

#include <cstdint>

namespace hl::physics {

// The second body's frame seen from the first's axes. `a` is the first frame: three rows of four floats (a[0..12)), a vector
// at a[12..16), four floats at a[16..20); `b` the second: four rows of four floats (b[0..16)) and four floats at b[16..20).
// out[4][4]: out[i] = A^T b_i for i < 3 (A^T: the columns of the first frame's rows; the fourth lane takes the rows' own
// fourth-lane stand-ins the guest uses: rows 2's y and w, see the .cpp), and out[3] = A^T ((b3 - a3) + shift), shift =
// (b16-a16, b17-a17, b18-a18, b18-a18). Each output lane is (c2*s2) + ((c0*s0) + (c1*s1)).
bool rel_frame(const float* a, const float* b, float out[4][4]);

// The sum of the reach of a quantised box: bytes q[0..4) (each minus 127, as a float) scaled by the pair (tab[0], tab[1]) in
// lane order (t0, t1, t0, t1), then against two axis vectors u and v; abs_tab is the four-float table the
// absolute axis is scaled by. Gives lo = int(sum_xyz(|u| * abs_tab + u * s)) + base0 and hi = int(sum_xyz(v * s)) + base1,
// each sum as ((x + y) + z); `ioc` is set when a conversion saturated (the guest's FPSR.IOC).
bool box_reach(const uint8_t q[4], const float pair[2], const float abs_tab[4], const float u[4], const float v[4], int32_t base0,
               int32_t base1, int32_t& lo, int32_t& hi, bool& ioc);

// A timer clamp: t = t_old - lo; returns whether t > hi and t > 0 (signed); `out` is t then, else 0 (the half-word stored).
bool timer_clamp(uint16_t t_old, int32_t lo, int32_t hi, uint16_t& out);

// A lifetime from two bodies: a half-float-like word is the high half of a binary32 (value = bits << 16). out = saturate_u16(
// int(fmin(e_a * f(ha), e_b * f(hb)) * k0)); the second lane (k1) is computed for its flags only.
bool life_min(uint16_t ha, uint16_t hb, float ea, float eb, float k0, float k1, uint16_t& out, bool& ioc);
// ... and the larger of two such values scaled by k, plus the float of an integer sum: out = saturate_u16(int(fmax(f(ha), f(hb))
// * k0 + float(isum))).
bool life_max(uint16_t ha, uint16_t hb, float k0, float k1, int32_t isum, uint16_t& out, bool& ioc);

}   // namespace hl::physics

#endif
