// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 rescue4 kernels for the OS layer (engine/host/hl_b2r4.c). `mem` is the host
   address of guest address 0. */
#ifndef HL_C_B2R4_H
#define HL_C_B2R4_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct { uint32_t result; uint32_t inexact; uint32_t planes; } hl_b2r4_planebox_out;

/* 0x80029240 (hl/math/PlaneBox.h): 0 answered (x0 = out->result, FPSR.IXC when out->inexact), 1 a value outside the exact rules, 2 a plane count no
   volume has. A call that does not answer has written nothing (the kernel never writes guest memory). */
int hl_b2r4_planebox(const void *mem, uint64_t volume, uint64_t box, hl_b2r4_planebox_out *out);

#ifdef __cplusplus
}
#endif
#endif
