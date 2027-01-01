// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the 3x3 row-basis kernels of the animated-object module's update functions (NATIVE batch 2, packet P03):
// the inverse of a matrix given as three rows of four floats (with the zero translation row the guest's own code derives), the
// sine / cosine of three angles by the game's even polynomial, and the rotation rows built from the three sines and cosines.
// Every operation is one rounded binary32 operation or one fused multiply-add, in the order of the guest's code (fused ones through
// Guard::fma, hl/math/Exact.h); a value outside the rules of Guard gives the call up with nothing written (the caller declines and the
// translated function runs). The polynomial coefficients are the game's data and are passed in by the caller (read from the guest at
// each call): no constant table of the game is in this tree.
#ifndef HL_MATH_ANIMROWS_H
#define HL_MATH_ANIMROWS_H

#include <cstdint>

#include "hl/math/Exact.h"

namespace hl::math {

struct V4 {
    float v[4];
};

// FRECPE of a positive or negative normal binary32 whose exponent leaves the estimate normal (biased exponent 1..252): false outside.
bool recip_estimate(float x, float& out);

// The inverse of the row matrix r[0..2] (four lanes each; the fourth lane is carried as the guest's vector arithmetic carries it),
// as three rows. Returns false when the determinant is zero (the guest then masks every lane to zero: not handled) or a value is
// outside Guard's rules.
bool inverse_rows(Guard& g, const V4 r[3], V4 inv[3]);
// The translation row that goes with an inverse of a matrix with no translation: (inv0 * -0) - (inv1 * +0) - (inv2 * +0), a vector of
// zeros whose signs the guest's fused operations produce.
bool zero_translation_row(Guard& g, const V4 inv[3], V4& t);
// The translation row of an inverse for the translation vector k: -(inv0 * k0) - inv1 * k1 - inv2 * k2.
bool shifted_translation_row(Guard& g, const V4 inv[3], const float k[3], V4& t);

// One polynomial of the game's sin / cos pair: lead (the multiplier of the first fused step) and four coefficients.
struct EvenPoly {
    float lead;
    float c[4];
};

// sin and cos of a[0..2] (radians, any range the reduction handles): reduction by the nearest multiple of two pi, folding into
// [-pi/2, pi/2] with the sign carried to the cosine, then s = x * P_sin(x * x) and c = +-P_cos(x * x).
bool sincos3(Guard& g, const float a[3], const EvenPoly& sin_poly, const EvenPoly& cos_poly, float s[3], float c[3]);

// The rotation rows of the three angles (sines s, cosines c), each row scaled by scale[i] (the fourth lane of each row comes out zero
// or a signed zero as the guest's lane arithmetic gives it).
bool rotation_rows(Guard& g, const float s[3], const float c[3], const float scale[3], V4 rows[3]);

// -------- the anchor offset of 0x81281850: the vector v seen through the inverse of a posed basis --------
struct AnchorArgs {
    float v[3];          // the vector (raw, first three lanes)
    int rotate;          // the mode byte equals 1: do the whole transform, else the result is v
    float base_scale;    // multiplier of the output (second factor)
    float dt;            // multiplier of the output (first factor)
    V4 basis[3];         // the object's basis rows (read from the guest)
    float scale[3];      // the row scales of the pose
    float ang_base[3], ang_mul0[3], ang_mul1[3];   // the angle in degrees = base + mul0 * mul1 (fused), then times pi / 180
    float shift[3];      // the vector the second inverse's translation row is contracted with (read from the guest)
    EvenPoly sin_poly, cos_poly;
};
// 0 answered (out[3]); 2 a value outside the exact rules
int anchor_offset(const AnchorArgs& a, float out[3]);

// -------- the draw record of 0x81260600: one 0x1d0-byte record of a posed object's basis products and copied parameters --------
// Raw blocks are pointers to the guest's bytes (read at the call); the record is made whole in out[] and the caller stores it once.
struct RecordArgs {
    const uint8_t* c70;     // 64 bytes: three basis rows and a vector (the context's +0x70)
    const uint8_t* c270;    // 64 bytes: four vectors (+0x270)
    const uint8_t* c2b0;    // 12 bytes
    const uint8_t* c300;    // 12 bytes
    const uint8_t* c320;    // 16 bytes
    const uint8_t* c330;    // 12 bytes
    const uint8_t* o_ea0;   // 12 bytes (the owner's)
    float pe4, pdc, pe0, pd4, pd8;                       // five floats of the object copied into the record
    float scale[3];                                      // the row scales of the pose
    float a_base[3], a_mul0[3], a_mul1[3];               // angle set 1 (degrees = base + mul0 * mul1, fused; then times pi / 180)
    float b_base[3], b_mul0[3], b_mul1[3];               // angle set 2 (raw, copied into the record)
    EvenPoly sin_poly, cos_poly;
};
// 0 answered (out[0x1d0]); 2 a value outside the exact rules (out untouched)
int build_record(const RecordArgs& a, uint8_t out[0x1d0]);

}   // namespace hl::math

#endif
