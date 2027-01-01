// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the contact Jacobian set-up unit (guest 0x81779980) for the OS layer
   (engine/host/hl_jac.c). Pointers are host pointers to the guest's memory; addresses are guest addresses. */
#ifndef HL_C_JAC_H
#define HL_C_JAC_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef void (*hl_jac_store_fn)(void *user, uint64_t addr, const uint8_t *bytes, uint32_t n);

typedef struct {
    uint8_t *mem;            /* the host address of guest address 0 */
    const uint64_t *x;       /* x0 .. x30 as the call enters */
    uint64_t sp;             /* the entry sp (the stack arguments are at sp + 0 .. sp + 0x28) */
    const uint64_t (*v)[2];  /* v0 .. v31 as the call enters (v0 lane 0 is the float argument) */
    uint64_t fpcr;
    hl_jac_store_fn store;   /* called for each run of bytes the function writes, once the call is answered */
    void *user;
} hl_jac_in;

enum { HL_JAC_OK = 0, HL_JAC_VALUE = 1, HL_JAC_CALLOUT = 2, HL_JAC_LOOP = 3, HL_JAC_STORE = 4, HL_JAC_STATE = 5 };

typedef struct {
    uint32_t fpsr_or;        /* FPSR flags the call raises (DZC, IOC; the inexact flag the host adds itself) */
    int why;                 /* HL_JAC_*: 0 answered, else the reason it was declined (nothing stored) */
    uint64_t where;          /* HL_JAC_CALLOUT: the guest address of the call out; HL_JAC_STATE: 1 fpcr, 2 point count */
    int guard;               /* HL_JAC_VALUE: hl::math::Why of the first value outside the exactness rules */
    uint64_t guard_values[3];
} hl_jac_out;

/* 1: answered (the stores were made through in->store, out->fpsr_or says what to add to FPSR), 0: declined, nothing stored */
int hl_jac_run(const hl_jac_in *in, hl_jac_out *out);

#ifdef __cplusplus
}
#endif
#endif
