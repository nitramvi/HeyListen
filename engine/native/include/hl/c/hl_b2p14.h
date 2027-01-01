// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry points of the NATIVE batch 2 packet P14 kernels (hl/math/RangeKernels.h) for the OS
   layer (engine/host/hl_b2p14.c). The kernels read guest memory only through the callback in HlB2P14Mem and write nothing: the host
   stores the records they return. Results: 0 answered, 2 declined (a value or layout outside the exact rules; nothing to undo). */
#ifndef HL_C_B2P14_H
#define HL_C_B2P14_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* a guest read: 1 when the n bytes at addr were copied to p, 0 when that range is not guest memory */
typedef struct HlB2P14Mem {
    int (*read)(void *ctx, uint64_t addr, void *p, uint64_t n);
    void *ctx;
} HlB2P14Mem;

/* the parameter block of 0x8168d7c0 (x3), the fields it reads */
typedef struct HlB2P14Param {
    float p0, p4, p8;     /* +0, +4, +8 */
    int32_t id;           /* +0x10: a non-negative value selects the items whose id (+0x2c) equals it */
    uint8_t b14, b15, b16, b17, b18, b19, b1a;   /* +0x14, +0x15, +0x16, +0x17, +0x18, +0x19, +0x1a */
} HlB2P14Param;

#define HL_B2P14_REC 0x2a          /* bytes of one record the guest writes (+0x00 .. +0x29) */
#define HL_B2P14_STRIDE 0x30       /* the records' stride in the output array */
#define HL_B2P14_EMIT_MAX 256      /* records one call may return (more: declined) */

typedef struct HlB2P14Emit {
    uint32_t index;                /* the output record's index: the record is stored at out + index * HL_B2P14_STRIDE */
    uint8_t rec[HL_B2P14_REC];
} HlB2P14Emit;

typedef struct HlB2P14Out {
    uint32_t total;                /* the call's result (w0): every match, the ones past the capacity too */
    uint32_t emitted;              /* the records in emit[] (the matches within the capacity) */
    HlB2P14Emit emit[HL_B2P14_EMIT_MAX];
} HlB2P14Out;

/* the cursor of 0x814ef380 (x1): lo and hi are the float bits of the interval's two keys, index the interval's first key, armed
   the flag byte at +0x1c (1: the cursor may be stepped from its interval) */
typedef struct HlB2P14Cursor {
    uint32_t lo, hi;
    int32_t index;
    uint8_t armed;
} HlB2P14Cursor;

/* 0x814ef380: keys = the table (n bytes, the n+1st byte is read too), key = the input float (its floor is the key) */
int hl_b2p14_cursor(const uint8_t *keys, uint32_t n, float key, const HlB2P14Cursor *in, HlB2P14Cursor *out);
/* 0x8168d7c0: items = the array (count items, stride bytes apart), cap = the output capacity (w1) */
int hl_b2p14_range(const HlB2P14Mem *mem, const HlB2P14Param *p, uint64_t items, int32_t count, int32_t stride, int32_t cap, HlB2P14Out *out);

#ifdef __cplusplus
}
#endif
#endif
