// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 packet P05 kernels for the OS layer (engine/host/hl_p05.c).
   Guest memory is addressed through `mem` (the host pointer of guest address 0). */
#ifndef HL_C_P05_H
#define HL_C_P05_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *mem;
    void *user;
    void (*store)(void *user, uint64_t addr, const void *p, uint32_t n);
    void (*refresh)(void *user, uint64_t walker, uint64_t cursor);
    int (*accepts)(void *user, uint64_t fn, uint64_t node, uint64_t state);
    void (*descend)(void *user, uint64_t fn, uint64_t node, uint64_t cursor, uint64_t source);
    uint32_t (*next_key)(void *user, uint64_t fn, uint64_t source);
} hl_p05_walk_io;

/* 0x81855ca0 (hl/physics/KeyWalk.h): the whole function; it cannot decline */
void hl_p05_key_walk(const hl_p05_walk_io *io, uint64_t table_cell, uint64_t walker, uint64_t cursor, uint64_t source);

#ifdef __cplusplus
}
#endif
#endif
