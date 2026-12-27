// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g3c kernel (the cloth collider frame setup, guest 0x80162aa0)
   for the OS layer (engine/host/hl_b2g3c.c). Pointers are host pointers to the guest's memory, reached through the callback. The
   function returns 0 when it answered (its writes are in `stores`, nothing has been written) or a reason with nothing written. */
#ifndef HL_C_B2G3C_H
#define HL_C_B2G3C_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *(*at)(void *user, uint64_t guest);
    void *user;
    uint64_t getter_slot, setter_slot, zero_vec;
} hl_b2g3c_env;

typedef struct {
    uint64_t addr;
    uint32_t n;   /* 2 or 64 */
    uint8_t data[64];
} hl_b2g3c_store;

/* Reasons: 1 a configuration not taken, 2 another accessor class, 3 blend weight not 1.0, 4 a value outside the exact rules,
   5 the guest's failure exit, 6 a frame mode that calls a helper, 7 aliasing or too many writes. *ran is 0 when the guest would
   return before its prologue (count below 1): no register state to reproduce. */
int hl_b2g3c_collider(const hl_b2g3c_env *env, uint64_t set, uint64_t post, hl_b2g3c_store *buf, uint32_t cap, uint32_t *nstores,
                      uint64_t *colliders, uint64_t *items, int *ran);

#ifdef __cplusplus
}
#endif
#endif
