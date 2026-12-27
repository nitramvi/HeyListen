// Copyright (C) 2026 Sacrappy

#include "hl/math/PaletteBlend.h"

namespace hl::math {

bool palette_build(const PaletteBind *bind, const PaletteMatrix *pose, uint32_t n1, uint32_t n2, PaletteRecord *out) {
    Guard g;
    for (uint32_t j = 0; j < n1; j++) {
        const float(*B)[4] = bind[j].v;
        const float(*P)[4] = pose[j].v;
        // every input the blend uses: all lanes of the bind record, rows 0..2 of the pose at lanes 0..2, and row 3 at lane 3 of the
        // addend (P[3][r] for r < 3). The pose's lane 3 of rows 0..2 is never read by the blend.
        for (int k = 0; k < 3; k++)
            for (int l = 0; l < 4; l++) g.in(B[k][l]);
        for (int k = 0; k < 4; k++)
            for (int r = 0; r < 3; r++) g.in(P[k][r]);
        for (int r = 0; r < 3; r++) {
            for (int l = 0; l < 4; l++) {
                float t = g.mul(B[0][l], P[0][r]);
                t = g.fma(t, B[1][l], P[1][r]);
                t = g.fma(t, B[2][l], P[2][r]);
                out[j].row[r][l] = l < 3 ? g.add(0.0f, t) : g.add(P[3][r], t);
            }
        }
    }
    for (uint32_t j = n1; j < n1 + n2; j++) {
        const float(*P)[4] = pose[j].v;
        for (int k = 0; k < 3; k++)
            for (int l = 0; l < 4; l++) out[j].row[k][l] = P[l][k];
    }
    return g.ok;
}

}   // namespace hl::math
