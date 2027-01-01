// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry points of the NATIVE batch 2 packet P12 kernels (hl/math/SpanWrap.h, hl/math/RotQuat.h)
   for the OS layer (engine/host/hl_b2p12.c). Results: 1 answered, 2 declined (nothing written by the kernel). */
#ifndef HL_C_B2P12_H
#define HL_C_B2P12_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct HlB2P12SpanIn {
    uint16_t flags;   /* +0x10 */
    float lo, hi;    /* +0x18, +0x1c */
    float k;         /* +0x28 */
    float addend;    /* +0x24 */
    float t;         /* the input key */
} HlB2P12SpanIn;

typedef struct HlB2P12SpanKey {
    float x;
    float addend;
    int keep_upper;
} HlB2P12SpanKey;

int hl_b2p12_span_key(const HlB2P12SpanIn *in, HlB2P12SpanKey *out);
/* total (hl/math/ArmFma.h): the bits of addend + r * scale (all operands as bits); *fpsr_flags gets the FPSR flags to OR in */
uint32_t hl_b2p12_span_result(uint32_t r, uint32_t scale, uint32_t addend, int fz, uint32_t *fpsr_flags);

typedef float (*HlB2P12Powf)(void *user, float x, float y);

typedef struct HlB2P12RotIn {
    const uint8_t *p, *e, *tbl, *ident;
    int damped;
    float h;
    void *user;
    HlB2P12Powf powf;
} HlB2P12RotIn;

typedef struct HlB2P12RotOut {
    float e0[4], e10[4], e20[4], e30[4];
    uint32_t w40;
    float s44;
} HlB2P12RotOut;

int hl_b2p12_rot_quat(const HlB2P12RotIn *in, HlB2P12RotOut *out);

#ifdef __cplusplus
}
#endif
#endif
