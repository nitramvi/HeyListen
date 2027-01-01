// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE rescue 3, unit "workloop": the guest function 0x80049280, a job queue's work-claiming loop (TRIAGE1b: class C by
   its counter, 81 instructions, rank 111). Notes: docs/native-engine/b2-rescue3.md. Switch: HL_B2R3=workloop (hl_r3.h).

   What it does (x0 = a task record: +8 object pointer, +16 function, +24 adjustment): the object is pointer + (adjustment >> 1) (arithmetic); when
   the adjustment's bit 0 is set the function is a slot offset into the object's table (the function is read at *object + offset). A function other
   than the runner itself (0x8004aa40) is tail-called with x0 = the object. The runner's loop: the object holds a work list at +24 whose counter
   (+0x30) is claimed one by one with an atomic add; while the claimed number is below the list's count (+0x34, signed compare) it runs the claimed
   item of the list (base at +8, 0x30-byte items, size at +0; a number not below the size picks item 0): the item's table slot +0x10 names its
   function. When that is the "wrapped item" function (a global), the item's second object (item + 16) names, through its table slot 0, the real
   function: two are called directly, this function again is a native recursion here, any other goes through the pointer. The item is the argument
   of an unwrapped function, item + 16 of a wrapped one.

   Declined (before the first claim): a pointer that is not guest memory, a tail target that is not translated. The function's own writes are the
   atomic counter (hl_replay_atomic_rmw) and its callees' stores (they run translated, through the runtime's indirect call: a callee that takes an
   atomic or a lock is taken twice by a replay, so this unit's replay is exact only for the loop; docs: "Boundary callees"). */
#include "hl_r3.h"

#define RUNNER 0x8004aa40ULL
#define SELF 0x80049280ULL
#define FN_B 0x800493e0ULL
#define FN_C 0x80049f10ULL
#define FRAME 80u        /* the translation's own frame (below its entry sp): its callees see this sp and frame pointer */
#define MAX_DEPTH 48u    /* deeper native recursion goes through the runtime (the gate, or the translation) */

#if defined(A64_STORE_LOG)
int a64_slog_icall(Ctx *c, uint64_t t);
#endif

/* an indirect call as the lifted BLR makes it (a check build lets a replay answer a boundary callee first) */
static void wl_call(Ctx *c, uint64_t target) {
#if defined(A64_STORE_LOG)
    if (a64_slog_on && a64_slog_icall(c, target)) return;
#endif
    a64_icall(c, target);
}

typedef struct { uint64_t wrapped, direct_b, direct_c; } WlGlobals;   /* the three globals the translation loads once per call */

static void wl_run(Ctx *c, uint64_t task, uint64_t esp, uint64_t efp, uint64_t elr, uint32_t depth, const WlGlobals *g);

/* the claim loop of one level: `obj` is the work object, esp the level's entry sp */
static void wl_loop(Ctx *c, uint64_t obj, uint64_t esp, uint32_t depth, const WlGlobals *g) {
    const uint64_t fsp = esp - FRAME;
    uint32_t ticket = (uint32_t)hl_replay_atomic_rmw(G64(obj + 24) + 0x30, 4, HLA_ADD, 1);
    for (;;) {
        const uint64_t list = G64(obj + 24);
        if ((int32_t)(ticket - G32(list + 0x34)) >= 0) return;   /* (the signed compare of the two 32-bit numbers) */
        A64_POLL(c);
        const uint32_t size = G32(list);
        const uint64_t item = G64(list + 8) + (uint64_t)((int64_t)(int32_t)(ticket < size ? ticket : 0) * 0x30);
        uint64_t target = G64(G64(item) + 16), arg = item, lr = 0x80049348ULL;
        int again = 0;
        if (target == g->wrapped) {
            arg = item + 16;
            target = G64(G64(arg));
            if (target == g->direct_b) { target = FN_B; lr = 0x80049350ULL; }
            else if (target == g->direct_c) { target = FN_C; lr = 0x80049384ULL; }
            else if (target == SELF) { again = 1; lr = 0x8004938cULL; }
        }
        c->x[8] = target;
        if (again && depth < MAX_DEPTH) {
            wl_run(c, arg, fsp, fsp, lr, depth + 1, g);
        } else {
            c->x[0] = arg; c->x[29] = fsp; c->x[30] = lr; c->x[31] = fsp;
            wl_call(c, target);
        }
        ticket = (uint32_t)hl_replay_atomic_rmw(G64(obj + 24) + 0x30, 4, HLA_ADD, 1);
    }
}

/* one invocation of the function: resolve the task, tail-call a function that is not the runner, else claim and run */
static void wl_run(Ctx *c, uint64_t task, uint64_t esp, uint64_t efp, uint64_t elr, uint32_t depth, const WlGlobals *g) {
    uint64_t fn = G64(task + 16);
    const uint64_t adj = G64(task + 24);
    const uint64_t obj = G64(task + 8) + (uint64_t)((int64_t)adj >> 1);
    A64_POLL(c);
    if (adj & 1) fn = G64(G64(obj) + fn);
    if (fn != RUNNER) {   /* the translation restores its frame and branches: the callee returns to this function's caller */
        c->x[0] = obj; c->x[1] = fn; c->x[29] = efp; c->x[30] = elr; c->x[31] = esp;
        wl_call(c, fn);
        return;
    }
    wl_loop(c, obj, esp, depth, g);
}

static int native_workloop(Ctx *c, void *user) {
    (void)user;
    const uint64_t task = c->x[0];
    WlGlobals g;
    if (!hl_game_ok(task + 8, 24) || !hl_game_ok(0x84cd64d8ULL, 8) || !hl_game_ok(0x84cd7ef0ULL, 16)) return 0;
    g.wrapped = G64(0x84cd64d8ULL); g.direct_b = G64(0x84cd7ef8ULL); g.direct_c = G64(0x84cd7ef0ULL);
    uint64_t fn = G64(task + 16);
    const uint64_t adj = G64(task + 24), obj = G64(task + 8) + (uint64_t)((int64_t)adj >> 1);
    if (adj & 1) {
        uint64_t vt;
        if (!hl_game_ok(obj, 8) || (vt = G64(obj), !hl_game_ok(vt + fn, 8))) return 0;
        fn = G64(vt + fn);
    }
    if (fn == RUNNER) {
        uint64_t list;
        if (!hl_game_ok(obj + 24, 8) || (list = G64(obj + 24), !hl_game_ok(list + 0x30, 8)) || !hl_game_ok(list, 16)) return 0;
    } else if (!a64_lookup(fn)) return 0;
    const uint64_t esp = c->x[31], efp = c->x[29], elr = c->x[30];
    wl_run(c, task, esp, efp, elr, 0, &g);
    c->x[29] = efp; c->x[30] = elr; c->x[31] = esp;
    return 1;
}

HL_REPLAY_UNIT(workloop_replay, SELF, "workloop", native_workloop, NULL, 0, 0, 0, NULL)

static R3Unit unit = {.name = "workloop", .env = "HL_B2R3_WORKLOOP"};
static void at_exit_report(void) { r3_report(&unit); }
extern volatile int hl_gate_on_80049280;
__attribute__((constructor)) static void workloop_switches(void) {
    r3_configure(&unit);
    hl_gate_on_80049280 = unit.on || hl_replay_wanted(&workloop_replay);
}

/* placeholder hash (a string starting 00000000b2e7 never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 80049280 */
HL_GATE(80049280, "9d7c2740d8d5994d") { return r3_gate(&unit, &workloop_replay, native_workloop, at_exit_report, c); }
