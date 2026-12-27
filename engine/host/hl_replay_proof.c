// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine, REPLAY2) The proof user of the replay's atomic API (docs/native-engine/replay.md, "Atomics"): the guest function 0x81920000
   (TRIAGE1b: class C by its one 64-bit atomic add, 49 instructions, no lock, no allocation), written as a native unit for the write-log replay.

   What the function does (x0 = an object, w1 = an index): takes the table at +368 and the index's entry (+1) there (a signed word at 64 bytes an index),
   which numbers a 64-byte cell of the array at +1472; atomically adds 1 to the cell's 64-bit counter. The counter's low word is the taken count and its
   high word the limit: when taken >= limit it calls the translated 0x81708ea0 (x0 = object + 304, x1 = the index + 1, x2 = 1, x3 = a word on its own
   frame) and returns 0 when that returns 0; then it searches the descending ladder of (limit, value) pairs at the object's +296 record for the first
   limit not above the taken count, and returns value + (taken - limit) * 10.

   A CHECK build only (RX_STORE_LOG=1): the unit exists to be replayed (HL_REPLAY=0x81920000), it is never the game's own path. Its atomic goes through
   hl_replay_atomic_rmw, its callee runs translated (it takes nothing twice: no atomic and no lock in it, TRIAGE1b). The gate hash is that of the lift in
   E:\OOT\builder-work\sa\gen when the unit was written; the integrator retakes it with `python -I nx2/hl_gates.py <gen> --hash 81920000`. */
#include "hl_replay.h"

#if defined(A64_STORE_LOG)
#define CALLEE 0x81708ea0ULL

static int native_81920000(Ctx *c, void *user) {
    (void)user;
    A64Fn cb = hl_translated(CALLEE);
    if (!cb) return 0;   /* (before anything is stored) */
    const uint64_t obj = c->x[0], sp = c->x[31];
    const uint32_t idx = (uint32_t)c->x[1] + 1u;
    const uint64_t table = G64(obj + 368);
    const uint64_t cellno = (uint64_t)(int64_t)(int32_t)G32(table + (uint64_t)((int64_t)(int32_t)idx * 64));
    const uint64_t cell = G64(obj + 1472) + (cellno << 6);
    const uint64_t old = hl_replay_atomic_rmw(cell, 8, HLA_ADD, 1);
    const uint32_t limit = (uint32_t)(old >> 32);
    uint32_t taken = (uint32_t)old;
    if (taken >= limit) {
        Ctx cc = *c;
        const uint64_t frame = sp - 32;   /* the translation's own frame: its 32 bytes below sp, the callee's word at +28 */
        cc.x[0] = obj + 304; cc.x[1] = idx; cc.x[2] = 1; cc.x[3] = frame + 28;
        cc.x[29] = frame; cc.x[31] = frame; cc.x[30] = 0x81920050ULL;
        cb(&cc);
        if ((uint32_t)cc.x[0] == 0) { c->x[0] = 0; return 1; }
        taken = G32(frame + 28);
    }
    const uint64_t rec = (uint64_t)G32(obj + 296) << 4;
    const uint32_t first = G32(obj + rec + 48);
    uint64_t at = obj + rec + (taken >= first ? 0 : ~0ULL << 4) + 56;
    uint32_t step;
    uint32_t lim;
    do {
        lim = G32(at - 8);
        at -= 16;
        step = taken - lim;
    } while (taken < lim);
    c->x[0] = G64(at) + (uint64_t)step * 10;
    return 1;
}
HL_REPLAY_UNIT(proof_unit, 0x81920000ULL, "counted slot", native_81920000, NULL, HLR_X0, 0, 0, NULL)

HL_CHECK_GATE(81920000, "ec682bb15f492e4c") {
    return hl_replay_gate(&proof_unit, c);   /* 1: replayed (the game has the translation's results); 0: the translation runs */
}
__attribute__((constructor)) static void proof_unit_on(void) {   /* (after hl_replay_reg_proof_unit: the same file, in order) */
    hl_gate_on_81920000 = hl_replay_wanted(&proof_unit);
}
#endif
typedef int hl_replay_proof_unit_t;   /* (a normal build: nothing above) */
