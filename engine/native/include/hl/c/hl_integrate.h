// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the cloth integrate operator's kernels for the OS layer (engine/host/hl_integrate.c).
   Pointers are host pointers to the guest's memory. */
#ifndef HL_C_INTEGRATE_H
#define HL_C_INTEGRATE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef float (*hl_integrate_powf_fn)(void *user, float x, float y);
typedef void (*hl_integrate_store_fn)(void *user, uint8_t *dst, const uint8_t *src16);

typedef struct {
    uint32_t n;
    const uint8_t *weights, *pos, *prev;
    uint8_t *vel;
    const uint8_t *sim;
    float gx, gy, gz, dt, inv_dt, ydt;
    int fz;
    const uint8_t *lt, *et;
    hl_integrate_powf_fn powf_slow;
    void *user;
    hl_integrate_store_fn store;
} hl_integrate_args;

/* the per-particle loop of 0x8003d320; returns how many powf calls were answered by the powf_slow callback */
uint32_t hl_integrate_loop(const hl_integrate_args *a);
/* 1 and *out, or 0 (declined) */
int hl_integrate_powf(const uint8_t *lt, const uint8_t *et, float x, float y, float *out);

#ifdef __cplusplus
}
#endif
#endif
