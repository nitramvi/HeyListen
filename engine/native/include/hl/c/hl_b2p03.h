// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 packet P03 kernels for the OS layer (engine/host/hl_b2p03.c). Pointers are
   host pointers to the guest's memory. */
#ifndef HL_C_B2P03_H
#define HL_C_B2P03_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *vec;        /* the vector (three floats) */
    int rotate;                /* the mode byte is 1 */
    float base_scale, dt;
    const uint8_t *rows;       /* the basis rows (three vectors of four floats, 16 bytes apart) */
    const uint8_t *row_scale;  /* three floats */
    const uint8_t *ang_base, *ang_mul0, *ang_mul1;   /* three floats each */
    const uint8_t *shift;      /* three floats */
    const uint8_t *sin_poly, *cos_poly;              /* a lead float then four coefficients (20 bytes) */
} hl_b2p03_anchor_args;

/* 0x81281850 (hl/math/AnimRows.h anchor_offset): 0 answered (out[3]), 2 a value outside the exact rules. */
int hl_b2p03_anchor_offset(const hl_b2p03_anchor_args *a, float out[3]);

typedef struct {
    const uint8_t *c70, *c270, *c2b0, *c300, *c320, *c330, *o_ea0;   /* the context's blocks and the owner's (hl/math/AnimRows.h RecordArgs) */
    float pe4, pdc, pe0, pd4, pd8;
    const uint8_t *scale, *a_base, *a_mul0, *a_mul1, *b_base, *b_mul0, *b_mul1;   /* three floats each */
    const uint8_t *sin_poly, *cos_poly;
} hl_b2p03_record_args;

/* 0x81260600 (hl/math/AnimRows.h build_record): 0 answered (out is the 0x1d0-byte record), 2 a value outside the exact rules. */
int hl_b2p03_build_record(const hl_b2p03_record_args *a, uint8_t out[0x1d0]);

#ifdef __cplusplus
}
#endif
#endif
