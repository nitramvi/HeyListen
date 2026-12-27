// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry points of the RESCUE7 kernels for the OS layer (engine/host/hl_b2eb.c).
   Result of hl_b2eb_fit: 0 answered (out.store says whether anything is stored), else a decline code (HL_B2EB_*). */
#ifndef HL_C_B2EB_H
#define HL_C_B2EB_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define HL_B2EB_ANSWERED 0
#define HL_B2EB_MODE0 1    /* the mode table says 0: the translated callee's path */
#define HL_B2EB_READ 2     /* a guest read outside guest memory */
#define HL_B2EB_OVERLAP 3  /* a store would land on bytes the guest reads after it */
#define HL_B2EB_VALUE 4    /* a value outside the exact rules */
#define HL_B2EB_BIG 5      /* more points than the unit walks */

typedef struct HlB2EBMem {
    int (*read)(void *ctx, uint64_t addr, void *out, uint64_t n);   /* 1 when the range is guest memory */
    void *ctx;
} HlB2EBMem;

/* 0x80733be0: the projected-box fit (hl/math/FrustumFit.h). Stores (when out.store): rect -> record + 0x618 (16 bytes), block -> record + 0x238 (112 bytes). */
typedef struct HlB2EBFitOut {
    int store;
    float rect[4];
    float block[28];
    int total;
} HlB2EBFitOut;

int hl_b2eb_fit(const HlB2EBMem *mem, uint64_t rec, uint32_t idx, uint64_t pair, int fz, HlB2EBFitOut *out);

#ifdef __cplusplus
}
#endif
#endif
