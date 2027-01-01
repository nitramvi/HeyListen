// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 packet P07 kernels for the OS layer (engine/host/hl_b2p07.c). */
#ifndef HL_C_B2P07_H
#define HL_C_B2P07_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t addr;
    uint32_t len;
    uint8_t data[28];
} hl_b2p07_store;

/* 0x801d7040 (hl/math/PoseBind.h). mem = host pointer of guest address 0; cell[3] = guest addresses of the three cells holding the
   expected vtable targets. 0: answered, *n_stores planned stores in `stores` (capacity cap). 1 virtual target, 2 value, 3 memory, 4 size. */
int hl_b2p07_bind(const uint8_t *mem, uint64_t owner, const uint64_t cell[3], hl_b2p07_store *stores, uint32_t cap, uint32_t *n_stores);

#ifdef __cplusplus
}
#endif
#endif
