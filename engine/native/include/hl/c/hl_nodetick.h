// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the node tick (hl/logic/NodeTick.h, host/hl_b2g2.c). `mem` is the host pointer of guest
   address 0 (guest address a is mem + a). */
#ifndef HL_C_NODETICK_H
#define HL_C_NODETICK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct hl_nodetick_env {
    uint8_t *mem;
    void *user;
    /* a guest call fn(a[0..n-1]) on the guest stack at sp (16-aligned, below everything live); returns x0 */
    uint64_t (*call)(void *user, uint64_t fn, uint64_t sp, const uint64_t *a, unsigned n);
    /* a store of n (1..8) bytes of *p to the guest address a that is not on the guest's own stack frame of this call (logged by the replay,
       marked for the GPU mirror as the lifted stores are) */
    void (*store)(void *user, uint64_t a, const void *p, unsigned n);
    uint32_t fpsr;   /* FPSR flags the native arithmetic raised (ORed in by the host when the call ends) */
    int fz;          /* FPCR.FZ */
    uint64_t calls, nodes, vm_nodes, vm_ops, helper_calls, virtual_calls;   /* counters of this run */
} hl_nodetick_env;

/* 0x800e98c0(node, rec) with the guest stack pointer of the caller `sp` (the native frames and the callees' go below it) */
void hl_nodetick_run(hl_nodetick_env *e, uint64_t node, uint64_t rec, uint64_t sp);

#ifdef __cplusplus
}
#endif
#endif
