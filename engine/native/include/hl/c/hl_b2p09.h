// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C entry point of the NATIVE batch 2 packet P09 kernel (hl/math/BoxFrame.h) for the OS layer
   (engine/host/hl_b2p09.c). The kernel reads its inputs from the arrays it is given and writes nothing unless it answers.
   Results: 0 answered (out holds the 40 words the guest stores at +8), 2 declined (nothing written; the translation runs). */
#ifndef HL_C_B2P09_H
#define HL_C_B2P09_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* 0x8035bf10: in = the 16 floats at x1, mode = w2 (low 32 bits of x2), out = 40 words for +8 .. +0xa8 of x0 */
int hl_b2p09_box_frame(const float in[16], uint32_t mode, float out[40]);

#ifdef __cplusplus
}
#endif
#endif
