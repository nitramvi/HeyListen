// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g4b kernels for the OS layer (engine/host/hl_b2g4b.c). Pointers
   are host pointers to the guest's memory. */
#ifndef HL_C_B2G4B_H
#define HL_C_B2G4B_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 0x81cdefa0 (hl/math/SkinPair.h): count matrices; out[k] = ((sca[k] x vec[k]) x post). Returns 0 done (*result: count x 64 bytes for the
   host to store at the output, valid until the next call on the thread), 1 the output overlaps an input otherwise (nothing computed),
   2 a value outside the exact rules. */
int hl_b2g4b_skin_pair(int32_t count, const void *vec, const void *sca, const void *post, const void *out, int fz, const void **result);

#ifdef __cplusplus
}
#endif
#endif
