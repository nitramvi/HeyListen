// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry points of the RESCUE5 kernels for the OS layer (engine/host/hl_b2e9.c).
   Result: 1 answered, 2 declined. */
#ifndef HL_C_B2E9_H
#define HL_C_B2E9_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 0x8025bcc0: the view-volume summary (hl/math/ViewVolume.h) */
typedef struct HlB2E9View {
    float a[16], b[12];
    uint32_t depth_mode, flags;
    float f66c, f678, f6a4, f6a8, f6ac, f6b4, f6b8, f7cc, f7d0, f838, f83c, f840, f848, f84c, f850, f854, f858, f85c;
    uint32_t w80c, w810, w860;
    uint32_t b844;
    float k;
    int fz;
    /* out */
    float mid[3], mid_radius, near_c[3], far_radius, far_c[3];
    uint32_t pack[8];
} HlB2E9View;

int hl_b2e9_view(HlB2E9View *p);

#ifdef __cplusplus
}
#endif
#endif
