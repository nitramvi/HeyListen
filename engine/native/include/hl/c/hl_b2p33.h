// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 packet P33 kernel (hl/math/PaletteBlend.h) for the OS layer
   (engine/host/hl_b2p33.c). The kernel writes only its out buffer (host scratch) and reads nothing of the guest. */
#ifndef HL_C_B2P33_H
#define HL_C_B2P33_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* the guest layouts: a joint's bind record (48 bytes), a pose matrix (64: four vectors), an output record (48: three rows) */
typedef struct HlB2P33Bind { float v[3][4]; } HlB2P33Bind;
typedef struct HlB2P33Matrix { float v[4][4]; } HlB2P33Matrix;
typedef struct HlB2P33Record { float v[3][4]; } HlB2P33Record;

/* bind: n1 records; pose: n1 + n2 matrices; out: n1 + n2 records. Returns 1 when answered (out holds the records), 0 when a
   value is outside the exact rules (out not meaningful). */
int hl_b2p33_palette(const HlB2P33Bind *bind, const HlB2P33Matrix *pose, uint32_t n1, uint32_t n2, HlB2P33Record *out);

#ifdef __cplusplus
}
#endif
#endif
