// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g12 kernels for the OS layer (engine/host/hl_b2g12.c). Pointers
   are host pointers to the guest's memory. */
#ifndef HL_C_B2G12_H
#define HL_C_B2G12_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 0x814f6c60 (hl/math/RotStep.h): 0 answered (the host stores the 0x48 bytes of out at the entry), 2 outside the exact rules */
typedef struct {
    const uint8_t *rec, *p, *tbl, *ident;
    int damped;
    float dt;
    int fz;
    void *user;
    float (*powf)(void *user, float x, float y);
} hl_b2g12_rot_args;
typedef struct {
    float v00[4], v10[4], v20[4], v30[4];
    uint32_t w40;
    float s44;
} hl_b2g12_rot_out;
int hl_b2g12_rot_step(const hl_b2g12_rot_args *a, hl_b2g12_rot_out *o);

/* 0x814efe40 / 0x814efd20 (hl/math/AnimCurve.h) */
typedef struct {
    const uint8_t *obj, *st;
    float acc, t;
    int fz;
} hl_b2g12_wrap_in;
enum { HL_B2G12_NONE = 0, HL_B2G12_SET_SEGMENT = 1, HL_B2G12_CALL = 2 };
typedef struct {
    float s;
    int s_written, store_acc;
    float acc_out;
    int action;
    int32_t seg_idx;
    float seg_lo, seg_hi;
    uint32_t tbl_off;
} hl_b2g12_wrap_out;
int hl_b2g12_curve_wrap(const hl_b2g12_wrap_in *a, hl_b2g12_wrap_out *o);

typedef struct {
    const uint8_t *obj, *st, *arr;
    int seg_set;
    int32_t seg_idx;
    float seg_lo, seg_hi, t, acc;
    int fz;
} hl_b2g12_inline_in;
typedef struct {
    float result;
    int d3, d4, d1c;
    float st3, st4;
    uint8_t b1c;
} hl_b2g12_inline_out;
int hl_b2g12_curve_inline(const hl_b2g12_inline_in *a, hl_b2g12_inline_out *o);

/* Arm's FADD of any two binary32 (hl/math/ArmScalar.h): the result bits, the FPSR flags to OR in */
uint32_t hl_b2g12_fadd32(uint32_t a, uint32_t b, int fz, uint32_t *flags);

#ifdef __cplusplus
}
#endif
#endif
