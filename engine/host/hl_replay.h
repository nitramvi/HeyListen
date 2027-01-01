// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) The generic write-log replay: the exact check of a native unit against the translation of the same guest
   function, whatever the function calls. Notes and the rules: docs/native-engine/replay.md.

   A CHECK build only (RX_STORE_LOG=1 at build time: the lifted code logs its stores). A normal build compiles every call below to
   nothing: hl_replay_wanted is 0, hl_replay_gate is 0, hl_replay_store is a plain guest store.

   One call checked: the translation runs with the thread's store log on; the logged bytes are put back to their old values; the
   native runs on the same registers (it may call translated callees, virtual ones included: their stores are logged by the lift,
   its own go through hl_replay_store); then every byte the translation wrote is compared, no store of the native may land outside
   that set, the callee-saved registers (x19..x30, sp, d8..d15), FPCR, FPSR and the result registers the unit names are compared.
   The game always gets the translation's bytes and registers.

   A unit:

       static int my_native(Ctx *c, void *user) { ...; return 1; }   // 1 answered, 0 declined (nothing stored, c untouched)
       HL_REPLAY_UNIT(my_unit, 0x80123450ULL, "my unit", my_native, NULL, HLR_X0, 0, 0, NULL);
       HL_GATE(80123450, "<hash>") {
           if (hl_replay_gate(&my_unit, c)) return 1;     // the check, when HL_REPLAY names this function
           ...the unit's normal path...
       }
       // and where the unit sets its hl_gate_on_80123450: `|| hl_replay_wanted(&my_unit)`.

   Switches (read once; check builds only): HL_REPLAY=<addresses | all>, HL_REPLAY_CONTROL=1, HL_REPLAY_EVERY=n, HL_REPLAY_LOG=n,
   HL_REPLAY_REPORT_S=n (docs/native-engine/replay.md). */
#ifndef HL_REPLAY_H
#define HL_REPLAY_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef HL_REPLAY_TEST
#include "hl_replay_test_stubs.h"
#else
#include "hl_host.h"
#endif

/* HlReplayUnit.flags */
enum {
    HLR_D_LOW64 = 1,   /* compare only the low 64 bits of v8..v15 (the AAPCS callee-saved part); default: all 128 bits */
};
/* ret_x / ret_v: bit i set when x_i / v_i carries a result of the function (compared after the call) */
enum {
    HLR_X0 = 1u, HLR_X1 = 2u, HLR_V0 = 1u, HLR_V1 = 2u,
};

typedef int (*HlReplayNative)(Ctx *c, void *user);
/* optional: text for the first mismatches' log line, from the registers at the call's entry (the unit's own view of its inputs) */
typedef void (*HlReplayDescribe)(const Ctx *entry, char *buf, size_t n, void *user);

typedef struct HlReplayCounters {
    volatile int64_t calls, skipped, compared, declined, declined_dirty, mismatch_calls, mismatch_bytes, outside_calls, outside_bytes, reg_calls, fpsr_calls,
        overflow, too_big, stores, bytes, logged,
        bd_calls, bd_mismatch_calls, atomic_events, atomic_mismatch_calls, racy, waited, unsupported, unlisted_atomic_calls;   /* (REPLAY2) */
} HlReplayCounters;

/* (REPLAY2) A boundary callee: a guest function the translated run calls for real and records (arguments, results, the stores it made), and
   the native run's call of it is answered from the record, so that it runs once. For the SDK's mutex and event calls, the allocator and
   anything else that cannot be taken twice. A unit lists the ones it uses (HL_REPLAY_UNIT_B); a boundary a unit does not list runs as before. */
enum { HLB_CALL = 0, HLB_WAIT = 1 };   /* kind: HLB_WAIT = an event wait: a call that reaches one is not replayed (counter "waited") */
typedef struct HlBoundary {
    uint64_t guest;            /* the function (its lifted head carries the gate: HL_BOUNDARY_GATE in host/hl_replay_bd.c, or an HL_GATE that calls hl_replay_boundary_gate) */
    const char *name;
    uint32_t kind, nargs;      /* x0..x(nargs-1) are compared between the two runs */
    uint32_t ret_x, ret_v;     /* the result registers (bit i: x_i / v_i); the record gives them back */
    uint64_t vslot; uint32_t voff;   /* a virtual boundary: the target of an indirect call is *( *vslot + voff ) (0: none) */
    volatile int *gate_on;     /* the lifted gate's switch, set when a wanted unit lists the boundary (NULL: none) */
} HlBoundary;

typedef struct HlReplayUnit {
    uint64_t guest;
    const char *name;
    HlReplayNative native;
    void *user;
    uint32_t ret_x, ret_v, flags;
    HlReplayDescribe describe;
    const HlBoundary *const *bounds;   /* (REPLAY2) NULL-terminated list of the boundary callees the unit uses, or NULL */
    int wanted, control;    /* set by HL_REPLAY at registration (hl_replay_enable can set them too) */
    void *translated;       /* (the lifted function, found at the first call) */
    HlReplayCounters n;
} HlReplayUnit;

#if defined(A64_STORE_LOG)
extern _Thread_local int hl_replay_nest;   /* > 0 while this thread runs a replay: every HL_GATE answers 0 then (the translation runs) */
void hl_replay_register(HlReplayUnit *u);
void hl_replay_enable(HlReplayUnit *u, int control);   /* what HL_REPLAY=<its address> does (HL_REPLAY_CONTROL: control != 0) */
int hl_replay_gate(HlReplayUnit *u, Ctx *c);           /* 1: the call was replayed, c and memory hold the translation's results */
void hl_replay_store(uint64_t guest, const void *p, uint32_t n);   /* a native store to guest memory: logged while the native is replayed */
void hl_replay_report(int final);
/* the boundary gate of a lifted callee (see HlBoundary): 1 when it answered (recorded and ran it, or answered from the record) */
int hl_replay_boundary_gate(const HlBoundary *b, Ctx *c);
/* atomics (REPLAY2): a native unit's atomic read-modify-writes. Outside a replayed call: the real atomic operation. While the native is replayed:
   answered from the translation's log (same order, address and size; the value the native computes is compared with the logged one) */
enum { HLA_ADD, HLA_SUB, HLA_AND, HLA_OR, HLA_XOR, HLA_SWAP };
uint64_t hl_replay_atomic_rmw(uint64_t addr, uint32_t size, int op, uint64_t operand);   /* returns the old value */
int hl_replay_atomic_cas(uint64_t addr, uint32_t size, uint64_t expected, uint64_t desired, uint64_t *old);   /* 1: swapped */
uint64_t hl_replay_atomic_load(uint64_t addr, uint32_t size);   /* a load-exclusive that the guest does not follow with a store */
static inline int hl_replay_wanted(const HlReplayUnit *u) { return u->wanted; }
#define HL_REPLAY_NESTED() (hl_replay_nest != 0)
#else
static inline void hl_replay_register(HlReplayUnit *u) { (void)u; }
static inline void hl_replay_enable(HlReplayUnit *u, int control) { (void)u; (void)control; }
static inline int hl_replay_gate(HlReplayUnit *u, Ctx *c) { (void)u; (void)c; return 0; }
static inline void hl_replay_store(uint64_t guest, const void *p, uint32_t n) {
    memcpy(GP(guest), p, n);
    HOS_WRITTEN(GP(guest), n);
}
static inline void hl_replay_report(int final) { (void)final; }
enum { HLA_ADD, HLA_SUB, HLA_AND, HLA_OR, HLA_XOR, HLA_SWAP };
static inline uint64_t hl_replay_atomic_apply(uint64_t o, int op, uint64_t v, uint32_t size) {
    uint64_t r = op == 0 ? o + v : op == 1 ? o - v : op == 2 ? o & v : op == 3 ? o | v : op == 4 ? o ^ v : v;
    return size >= 8 ? r : r & ((1ull << (8 * size)) - 1);
}
static inline uint64_t hl_replay_atomic_load(uint64_t a, uint32_t size) {
    switch (size) {
    case 1: return __atomic_load_n((uint8_t *)GP(a), __ATOMIC_SEQ_CST);
    case 2: return __atomic_load_n((uint16_t *)GP(a), __ATOMIC_SEQ_CST);
    case 4: return __atomic_load_n((uint32_t *)GP(a), __ATOMIC_SEQ_CST);
    default: return __atomic_load_n((uint64_t *)GP(a), __ATOMIC_SEQ_CST);
    }
}
static inline int hl_replay_atomic_cas(uint64_t a, uint32_t size, uint64_t expected, uint64_t desired, uint64_t *old) {
    int ok;
    uint64_t e = expected;
#define HLR_CAS(T) { T ee = (T)expected; ok = __atomic_compare_exchange_n((T *)GP(a), &ee, (T)desired, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); e = ee; }
    switch (size) { case 1: HLR_CAS(uint8_t) break; case 2: HLR_CAS(uint16_t) break; case 4: HLR_CAS(uint32_t) break; default: HLR_CAS(uint64_t) break; }
#undef HLR_CAS
    if (ok) HOS_WRITTEN(GP(a), size);
    if (old) *old = ok ? expected : e;
    return ok;
}
static inline uint64_t hl_replay_atomic_rmw(uint64_t a, uint32_t size, int op, uint64_t v) {
    for (;;) {
        const uint64_t o = hl_replay_atomic_load(a, size);
        if (hl_replay_atomic_cas(a, size, o, hl_replay_atomic_apply(o, op, v, size), NULL)) return o;
    }
}
static inline int hl_replay_wanted(const HlReplayUnit *u) { (void)u; return 0; }
#define HL_REPLAY_NESTED() 0
#endif

/* a unit's record, registered at start (a constructor) */
#define HL_REPLAY_UNIT(var, addr, nm, fn, usr, retx, retv, flg, desc) \
    static HlReplayUnit var = {(addr), (nm), (fn), (usr), (retx), (retv), (flg), (desc), NULL, 0, 0, NULL, {0}}; \
    __attribute__((constructor)) static void hl_replay_reg_##var(void) { hl_replay_register(&var); }
/* the same with a list of boundary callees (REPLAY2): HL_REPLAY_BOUNDS(my_bds, &hlb_mutex_lock, &hlb_mutex_unlock); ... HL_REPLAY_UNIT_B(..., my_bds) */
#if defined(A64_STORE_LOG)
#define HL_REPLAY_BOUNDS(name, ...) static const HlBoundary *const name[] = {__VA_ARGS__, NULL}
#define HL_REPLAY_UNIT_B(var, addr, nm, fn, usr, retx, retv, flg, desc, bds) \
    static HlReplayUnit var = {(addr), (nm), (fn), (usr), (retx), (retv), (flg), (desc), (bds), 0, 0, NULL, {0}}; \
    __attribute__((constructor)) static void hl_replay_reg_##var(void) { hl_replay_register(&var); }
/* the standard boundaries (host/hl_replay_bd.c) */
extern const HlBoundary hlb_mutex_lock, hlb_mutex_unlock, hlb_event_wait, hlb_event_set, hlb_event_clear, hlb_alloc;
#else
#define HL_REPLAY_BOUNDS(name, ...) enum { name##_unused }
#define HL_REPLAY_UNIT_B(var, addr, nm, fn, usr, retx, retv, flg, desc, bds) HL_REPLAY_UNIT(var, addr, nm, fn, usr, retx, retv, flg, desc)
#endif

#endif
