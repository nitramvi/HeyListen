// Copyright (C) 2026 Sacrappy

// Game-free cases of hl/math/ViewVolume.h (0x8025bcc0's view-volume summary). The exactness of the arithmetic against the game's own lifted function is
// checked by tests/test_viewvolume_oracle.py (it needs the local lift and says SKIP without it); these cases check the meaning and the pure pack:
// the float-to-16-bit pack against an independent bit-by-bit reference over every sign and exponent, an identity camera's centres and radii, the
// two determinants (zero declines), NaN input declines.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "hl/math/ViewVolume.h"

using namespace hl::math;

static int failures = 0;
static void check(bool c, const char* what) {
    if (!c) {
        std::printf("FAIL %s\n", what);
        failures++;
    }
}

// the pack written the other way round: from sign, biased exponent and mantissa as numbers
static uint32_t pack_ref(uint32_t w) {
    const uint32_t s = w >> 31, E = (w >> 23) & 0xff, m = w & 0x7fffff;
    const uint32_t sg = s ? 0x8000u : 0u;
    if (E == 0xff) {
        if (m == 0) return sg + 0x7c00u;
        return (m & 0x400000u) ? sg + 0x7fffu : sg + 0x7dffu;
    }
    if (E >= 143) return sg + 0x7c00u;
    if (E <= 112) return sg;
    return sg + ((E - 112) << 10) + (m >> 13);
}

static ViewVolumeIn identity() {
    ViewVolumeIn in{};
    for (int i = 0; i < 16; i++) in.a[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    for (int i = 0; i < 12; i++) in.b[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    in.k = 15.0f;
    in.f848 = 2.0f;
    in.f84c = 1.0f; in.f850 = 1.0f;
    return in;
}

int main() {
    // the pack: every sign and exponent, mantissas at the edges and random ones
    {
        std::mt19937 rng(7);
        long bad = 0;
        const uint32_t edge[] = {0, 1, 0x1fff, 0x2000, 0x3fffff, 0x400000, 0x400001, 0x7fffff, 0x555555};
        for (uint32_t s = 0; s < 2; s++)
            for (uint32_t E = 0; E < 256; E++) {
                for (uint32_t m : edge) { const uint32_t w = (s << 31) | (E << 23) | m; bad += pack16(w) != pack_ref(w); }
                for (int k = 0; k < 64; k++) { const uint32_t w = (s << 31) | (E << 23) | ((uint32_t)rng() & 0x7fffff); bad += pack16(w) != pack_ref(w); }
            }
        check(bad == 0, "pack16 against the reference");
        check(pack16(0x3f800000u) == 0x3c00u, "pack16 of 1.0");
        check(pack16(0xbf800000u) == 0xbc00u, "pack16 of -1.0");
        check(pack16(0x47000000u) == 0x7800u, "pack16 of 2^15 (the largest exponent kept)");
        check(pack16(0x47800000u) == 0x7c00u, "pack16 of 2^16 saturates to infinity");
        check(pack16(0x38800000u) == 0x0400u, "pack16 of 2^-14 (the smallest exponent kept)");
        check(pack16(0x38000000u) == 0u, "pack16 below 2^-14 flushes to zero");
        check(pack16(0x80000001u) == 0x8000u, "pack16 of a negative subnormal is a negative zero");
        check(pack16(0x7fc00000u) == 0x7fffu && pack16(0x7f800001u) == 0x7dffu && pack16(0xff800000u) == 0xfc00u, "pack16 of NaNs and infinity");
        check(pack16(0x3f80ffffu) == 0x3c07u, "pack16 truncates (no rounding)");
    }
    // an identity camera: the clip box is the volume; depth mode 0: corners 0..3 at z = +1, 4..7 at z = -1 (a[10] = 1 > 0)
    {
        ViewVolumeIn in = identity();
        in.depth_mode = 0;
        in.flags = 0x80;   // no byte fields
        in.w80c = 0x3f800000u; in.w810 = 0xc0000000u;
        in.b844 = 0x21; in.w860 = 0x5;
        ViewVolumeOut out{};
        bool total = false;
        const int r = view_volume(in, out, &total);
        check(r == 1, "identity answered");
        check(out.near_c[0] == 0 && out.near_c[1] == 0 && out.near_c[2] == 1.0f, "near centre (0, 0, 1)");
        check(out.far_c[0] == 0 && out.far_c[1] == 0 && out.far_c[2] == -1.0f, "far centre (0, 0, -1)");
        check(out.mid[0] == 0 && out.mid[1] == 0 && out.mid[2] == 0, "midpoint");
        check(out.far_radius == std::sqrt(2.0f) && out.mid_radius == std::sqrt(3.0f), "radii sqrt 2 and sqrt 3");
        check(out.pack[1] == (0x3c00u | (0xc000u << 16)), "pack word of two record words");
        check(out.pack[4] == 0 && out.pack[5] == 0, "the zero 64-bit word");
        check((out.pack[0] & 0x0fu) == 5u, "flag word: byte +0x844 low bits and the sign nibble of +0x85c");
        // depth mode 2: both depths zero-ish: near / far collapse onto z = 0
        in.depth_mode = 2;
        check(view_volume(in, out) == 1 && out.near_c[2] == 0 && out.far_c[2] == 0 && out.far_radius == std::sqrt(2.0f), "mode 2 makes a flat volume");
    }
    // zero determinants decline (the game continues on stale registers there), as does NaN
    {
        ViewVolumeIn in = identity();
        in.depth_mode = 0; in.flags = 0x80;
        ViewVolumeOut out{};
        in.a[10] = 0.0f; in.a[15] = 0.0f; in.a[5] = 0.0f;
        check(view_volume(in, out) == 2, "zero 4x4 determinant declines");
        in = identity(); in.depth_mode = 0; in.flags = 0x80;
        in.b[0] = in.b[5] = in.b[10] = 0.0f;
        check(view_volume(in, out) == 2, "zero 3x3 determinant declines");
        in = identity(); in.depth_mode = 0; in.flags = 0x80;
        in.a[3] = std::nanf("");
        check(view_volume(in, out) == 2, "NaN input declines");
        in = identity(); in.depth_mode = 0; in.flags = 0x80;
        in.f848 = 0.0f;   // a zero numerator over a non-zero radius is a zero distance: answered
        check(view_volume(in, out) == 1, "a zero scale answers");
    }
    if (failures) std::printf("%d failures\n", failures);
    else std::printf("view_volume_test: ok\n");
    return failures ? 1 : 0;
}
