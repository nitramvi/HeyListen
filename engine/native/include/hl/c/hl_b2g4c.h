// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g4c kernel for the OS layer (engine/host/hl_b2g4c.c). Pointers are
   host pointers to the guest's memory. */
#ifndef HL_C_B2G4C_H
#define HL_C_B2G4C_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 0x81b56000 (hl/math/SkinPose.h): n elements of 0x40 bytes at in; out receives n * 0x20 bytes (the guest's output elements). 0 answered,
   2 a value outside the exact rules. tbl: the guest's five 16-byte tables; ref 16 bytes; scale 8 bytes. */
int hl_b2g4c_skin_pose(const uint8_t *in, uint32_t n, const uint8_t *ref, const uint8_t *scale, const uint8_t *const tbl[5], int fz,
                       float *out);

#ifdef __cplusplus
}
#endif
#endif
