// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and the entry point of the NATIVE batch 2 packet P10 kernel for 0x8027ce80 (the candidate
   scan that appends a score record per matching item), for the OS layer (engine/host/hl_b2p10.c).

   The kernel makes no guest access and no translated call of its own: it reads guest memory through HlB2P10Io::read, makes its
   guest stores through HlB2P10Io::store, and calls the three translated callees through the io's hooks (the host runs them on the
   Ctx). Two passes: pass A reads everything, decides everything and may decline (nothing stored, nothing called but the pure
   getter); pass B makes the guest's effects in the guest's order. Results: HLB2P10_ANSWER, HLB2P10_DECLINE (nothing done), or
   HLB2P10_LOST (a read failed in pass B, where the guest would have faulted: the host counts it and answers). */
#ifndef HL_C_B2P10_H
#define HL_C_B2P10_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { HLB2P10_DECLINE = 0, HLB2P10_ANSWER = 1, HLB2P10_LOST = 2 };

/* the vector registers the guest's callees see: v0 (lane 0: the float c), v1 (whole), v9, v10, v11 (scalar floats, zero above) */
typedef struct HlB2P10Regs {
    uint32_t v0;
    uint64_t v1[2];
    uint32_t v9, v10, v11;
} HlB2P10Regs;

typedef struct HlB2P10Io {
    void *ctx;
    /* a guest read: 1 when the n bytes at addr were copied to p, 0 when that range is not guest memory */
    int (*read)(void *ctx, uint64_t addr, void *p, uint64_t n);
    /* a guest store of n bytes (logged while replayed): 1 when the range is guest memory and was stored, 0 when it is not */
    int (*store)(void *ctx, uint64_t addr, const void *p, uint32_t n);
    /* 0x81271130 through the translation: returns the 64-bit value it returns (the candidate's check is -1) */
    int64_t (*getter)(void *ctx, uint64_t obj);
    /* 1 when a translated function is at fn (the callback target) */
    int (*callable)(void *ctx, uint64_t fn);
    /* 0x812b9c10 through the translation: x0 = list, x1 = sp + 0x48 (16 zero bytes stored before the call), the regs */
    void (*emit)(void *ctx, uint64_t list, uint64_t sp, const HlB2P10Regs *r);
    /* the callback (blr) through the translation: x0 = obj, x1 = sp + 0x48 (the record stored before the call); returns s0's bits */
    uint32_t (*virt)(void *ctx, uint64_t fn, uint64_t obj, uint64_t sp, const HlB2P10Regs *r);
} HlB2P10Io;

typedef struct HlB2P10In {
    uint64_t self;             /* x0: the context record */
    int32_t item;              /* w1: the record index (sign-extended as the guest does) */
    uint64_t mask_a;           /* x2 (kept in x21): tested against the candidate's +0x38 */
    uint64_t mask_b;           /* x3 (kept in x20): tested against the candidate's +0x30 */
    uint64_t blk;              /* x4: a pointer to the parameter block (its pointer to the float struct at +0, +8 is the record) */
    int32_t slot;              /* w5: the index into the context's table of 0x18-byte entries */
    uint64_t sp;               /* the guest's FRAME sp: the entry sp minus 0xe0 (its `sub sp, sp, #0xe0`); the callees' record is at sp + 0x48 */
} HlB2P10In;

typedef struct HlB2P10Stat {
    uint32_t elements;         /* the candidates of pass A (items that passed every test) */
    uint32_t inline_n;         /* of them, the dot product computed here (no callback) */
    uint32_t virt_n;           /* of them, the callback */
    uint32_t reason;           /* on a decline: 1 read, 2 callback target, 3 value (Guard), 4 too many candidates */
} HlB2P10Stat;

/* returns HLB2P10_ANSWER, HLB2P10_DECLINE or HLB2P10_LOST (see above) */
int hl_b2p10_scan(const HlB2P10Io *io, const HlB2P10In *in, HlB2P10Stat *st);

#ifdef __cplusplus
}
#endif
#endif
