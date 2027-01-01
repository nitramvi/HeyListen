// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry point of the NATIVE batch 2 packet P20 kernel (hl/math/BvhSplit.h) for the OS
   layer (engine/host/hl_b2p20.c). The kernel reads guest memory only through the callback in HlB2P20Mem and writes nothing: it
   returns the plan of the stores (HlB2P20Plan) and the host makes them once every check has passed. Results: 0 answered, 2 declined. */
#ifndef HL_C_B2P20_H
#define HL_C_B2P20_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* a guest read: 1 when the n bytes at addr were copied to p, 0 when that range is not guest memory */
typedef struct HlB2P20Mem {
    int (*read)(void *ctx, uint64_t addr, void *p, uint64_t n);
    void *ctx;
} HlB2P20Mem;

#define HL_B2P20_MAX 4096   /* items one call may split (more: declined) */

/* what the translated function would store, in the order the host stores it */
typedef struct HlB2P20Plan {
    uint64_t ret;                              /* x0 */
    uint32_t left_first, left_count;          /* x5: stored at x5 (8 bytes) */
    uint32_t right_first, right_count;        /* x6: stored at x6 (8 bytes) */
    uint64_t cost_base;                        /* the cost array (guest address read from the cell at x2) */
    uint32_t moved;                            /* items whose 16 bytes change: index (from the first item) and their bytes */
    uint32_t moved_index[HL_B2P20_MAX];
    uint8_t moved_bytes[HL_B2P20_MAX][16];
    uint32_t costs;                            /* cost words stored: index and the float bits */
    uint32_t cost_index[HL_B2P20_MAX];
    uint32_t cost_bits[HL_B2P20_MAX];
} HlB2P20Plan;

/* 0x81a2bba0: boxes (x0), items (x1), the cost cell (x2), the parameter block (x3: first, count), flags (x4), out5 (x5), out6 (x6) */
int hl_b2p20_split(const HlB2P20Mem *mem, uint64_t boxes, uint64_t items, uint64_t cell, uint64_t prm, uint32_t flags, uint64_t out5,
                   uint64_t out6, HlB2P20Plan *plan);

#ifdef __cplusplus
}
#endif
#endif
