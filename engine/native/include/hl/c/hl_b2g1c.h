// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g1c kernel (the crowd step's probe, 0x820e2520 and 0x820e1ae0:
   hl/math/CrowdProbe.h) for the OS layer (engine/host/hl_b2g1c.c). Every pointer is a host pointer to the guest's memory. */
#ifndef HL_C_B2G1C_H
#define HL_C_B2G1C_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *a, *p, *c, *w, *e, *s, *bytes, *rows, *out, *k, *one, *kk;   /* see hl/math/CrowdProbe.h (ProbeIn) */
    int fz;
} hl_b2g1c_in;

typedef struct {
    int result, rows_written, out_written;
    uint32_t fpsr;   /* the FPSR bits beyond the inexact one that the call raises (DZC) */
    float rows[32][4];
    float out[4];
} hl_b2g1c_out;

/* seg 0: 0x820e2520, seg 1: 0x820e1ae0. 0 answered (the host stores what out says), 1 buffers overlap, 2 a value outside the exact rules
   (nothing is to be stored: the translated function runs) */
int hl_b2g1c_probe(int seg, const hl_b2g1c_in *in, hl_b2g1c_out *out);

#ifdef __cplusplus
}
#endif
#endif
