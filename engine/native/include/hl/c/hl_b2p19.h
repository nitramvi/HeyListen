// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C entry points of the NATIVE batch 2 packet P19 kernels (hl/math/CosSinf.h, hl/math/CityHash.h) for
   the OS layer (engine/host/hl_b2p19.c). The kernels read no guest memory: the host passes the coefficients and the bytes.
   Results: 1 answered, 0 declined (nothing to undo). */
#ifndef HL_C_B2P19_H
#define HL_C_B2P19_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct HlB2P19SinCos {
    float sin, cos;
    int32_t cos_first;   /* 1: the guest stores the cosine first (the sine second); 0: the sine first */
    int32_t inexact;     /* 1: a narrowing lost a bit (the guest raises IXC) */
} HlB2P19SinCos;

/* 0x8574b240: tab = the 232-byte coefficient table at 0x85c7f930; x = the argument; out = the answer */
int hl_b2p19_cosf(const uint8_t *tab, float x, float *out, int32_t *inexact);
/* 0x857513e0: as above, both answers */
int hl_b2p19_sincosf(const uint8_t *tab, float x, HlB2P19SinCos *out);
/* 0x857774e0: the hash of the len bytes at p (len 0 reads nothing); 0 for len above 64 */
int hl_b2p19_cityhash(const uint8_t *p, size_t len, uint64_t *out);

#ifdef __cplusplus
}
#endif
#endif
