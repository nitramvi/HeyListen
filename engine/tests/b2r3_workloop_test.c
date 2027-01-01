// Copyright (C) 2026 Sacrappy

/* Unit "workloop" (host/hl_r3_workloop.c, guest 0x80049280) replayed against the REAL lifted text of that function (copied into hl_r3_gen.h by
   tests/test_b2r3.py at run time; nothing of the game stays in the repo). The callees are made up: each records its arguments and the frame it
   was given (x0, x8 or x1, x29, x30, sp) in a log in guest memory, so the replay's byte compare checks the call sequence, and the claim counters
   are the unit's atomics. Random work objects: the four task forms (plain, positive and negative offset, virtual), the tail call, lists of
   0..4 items with a count from -1 to 7, the unwrapped / wrapped / direct / recursive items. */
#include "hl_r3_prelude.h"

enum { LOG = 0x20000, SP = 0xF0000, HEAP = 0x30000 };
#define FW 0x90000100ULL
#define ITEMFN 0x90000200ULL
#define TAILFN 0x90000300ULL
#define RUNNER 0x8004aa40ULL
static uint64_t bump;
static uint64_t alloc(uint32_t n) { const uint64_t a = bump; bump += (n + 15) & ~15u; return a; }

static void logrec(Ctx *c, uint32_t tag, uint64_t a1) {
    const uint32_t k = G32(LOG);
    const uint64_t rec = LOG + 16 + (uint64_t)k * 48;
    uint64_t r[5] = {c->x[0], a1, c->x[29], c->x[30], c->x[31]};
    uint32_t t = tag, kk = k + 1;
    for (int i = 0; i < 5; i++) tstore(rec + 8 * i, &r[i], 8);
    tstore(rec + 40, &t, 4);
    tstore(LOG, &kk, 4);
}
static void f_800493e0(Ctx *c) { logrec(c, 1, c->x[8]); }
static void f_80049f10(Ctx *c) { logrec(c, 2, c->x[8]); }
static void item0(Ctx *c) { logrec(c, 10, c->x[8]); }
static void item1(Ctx *c) { logrec(c, 11, c->x[8]); }
static void item2(Ctx *c) { logrec(c, 12, c->x[8]); }
static void tail0(Ctx *c) { logrec(c, 20, c->x[1]); }
static void tail1(Ctx *c) { logrec(c, 21, c->x[1]); }
#include "hl_r3_gen.h"   /* f_80049280, the lifted text */

#include "../host/hl_r3_workloop.c"

static uint64_t gen_runner(int depth);

/* an item's 0x30 bytes at `item`: +0 its table (slot +0x10 the function), +16 the wrapper object when the function is the wrapped marker */
static void gen_item(uint64_t item, int depth, int *has_self) {
    const int kind = rnd() % (depth < 2 ? 6 : 5);
    const uint64_t vt = alloc(0x40);
    w64(item, vt);
    const uint64_t wt = alloc(16);   /* the wrapper's table: slot 0 the real function */
    w64(item + 16, wt);
    if (kind == 0) { w64(vt + 16, ITEMFN + rnd() % 3); return; }
    w64(vt + 16, FW);
    switch (kind) {
    case 1: w64(wt, 0x800493e0ULL); break;
    case 2: w64(wt, 0x80049f10ULL); break;
    case 3: w64(wt, ITEMFN + rnd() % 3); break;
    case 4: w64(wt, 0x80049f10ULL); break;
    default: {   /* the function again: the wrapper object (item + 16) is a task record: +8 pointer, +16 function, +24 adjustment */
        w64(wt, 0x80049280ULL);
        *has_self = 1;
        const uint64_t obj = gen_runner(depth + 1);
        w64(item + 24, obj - 16); w64(item + 32, RUNNER); w64(item + 40, 32);
    }
    }
}

/* a work object (its list at +24: +0 size, +8 items, +0x30 counter, +0x34 count) */
static uint64_t gen_runner(int depth) {
    const uint64_t obj = alloc(0x40), list = alloc(0x40);
    const uint32_t size = rnd() % 5;
    const uint32_t nitems = size ? size : 1;
    const uint64_t items = alloc(0x30 * nitems);
    int has_self = 0;
    for (uint32_t i = 0; i < nitems; i++) gen_item(items + 0x30 * i, depth, &has_self);
    w64(obj + 24, list);
    w32(list, size); w64(list + 8, items);
    w32(list + 0x30, rnd() % 7);
    w32(list + 0x34, (uint32_t)((int32_t)(rnd() % 10) - 2));
    return obj;
}

static void make_task(uint64_t task, int form) {
    const uint64_t obj = gen_runner(0);
    switch (form) {
    case 0: w64(task + 8, obj); w64(task + 16, RUNNER); w64(task + 24, 0); break;
    case 1: w64(task + 8, obj - 0x20); w64(task + 16, RUNNER); w64(task + 24, 0x40); break;
    case 2: w64(task + 8, obj + 0x40); w64(task + 16, RUNNER); w64(task + 24, (uint64_t)(int64_t)-0x80); break;
    case 3: {   /* a virtual one: the function is a slot offset in the object's table */
        const uint64_t vt = alloc(0x40), off = 0x18;
        w64(obj, vt);   /* (the object's first word is its table; the list pointer is at +24 as ever) */
        w64(vt + off, RUNNER);
        w64(task + 8, obj - 0x10); w64(task + 16, off); w64(task + 24, 0x21);
        break;
    }
    case 4: w64(task + 8, obj); w64(task + 16, TAILFN + rnd() % 2); w64(task + 24, 0); break;   /* a tail call */
    default: {
        const uint64_t vt = alloc(0x40);
        w64(obj, vt); w64(vt + 8, TAILFN + rnd() % 2);
        w64(task + 8, obj + 0x10); w64(task + 16, 8); w64(task + 24, (uint64_t)(int64_t)-0x1f);   /* a negative odd adjustment, virtual, to a tail call */
    }
    }
}

int main(void) {
    rt_mem = (uint8_t *)calloc(1, GUEST_TEST_SIZE);
    reg_fn(0x80049280ULL, f_80049280); reg_fn(0x800493e0ULL, f_800493e0); reg_fn(0x80049f10ULL, f_80049f10);
    reg_fn(ITEMFN, item0); reg_fn(ITEMFN + 1, item1); reg_fn(ITEMFN + 2, item2); reg_fn(TAILFN, tail0); reg_fn(TAILFN + 1, tail1);
    hl_replay_enable(&workloop_replay, 0);
    long calls_seen = 0, tails = 0, declines_seen = 0;
    for (int trial = 0; trial < 6000; trial++) {
        memset(rt_mem, 0, GUEST_TEST_SIZE);
        bump = HEAP;
        w64(0x84cd64d8ULL, FW); w64(0x84cd7ef8ULL, 0x800493e0ULL); w64(0x84cd7ef0ULL, 0x80049f10ULL);
        const int form = rnd() % 6, bad = rnd() % 40 == 0;
        const uint64_t task = alloc(0x40);
        make_task(task, form);
        Ctx c;
        memset(&c, 0, sizeof c);
        c.x[0] = task; c.x[1] = rnd(); c.x[8] = rnd();
        for (int i = 19; i < 29; i++) c.x[i] = 0x1900 + i;
        c.x[29] = 0x2929; c.x[30] = 0x3030; c.x[31] = SP;
        if (bad) {   /* the decline paths (the translation would fault on these: only the native is asked): the object outside the guest, an unknown tail target */
            if (form == 4) w64(task + 16, 0x90000999ULL); else w64(task + 8, 0x40000000ULL);
            hl_slog_reset();
            const Ctx before = c;
            const int answered = native_workloop(&c, NULL);
            if (answered || memcmp(&before, &c, sizeof c) || G32(LOG) || sl_n) { printf("FAILED: a decline left a trace or answered (form %d)\n", form); failed = 1; }
            declines_seen++;
            continue;
        }
        if (getenv("R3DBG") && trial < atoi(getenv("R3DBG"))) {   /* a look at both runs, outside the replay */
            uint8_t *snap = (uint8_t *)malloc(GUEST_TEST_SIZE);
            memcpy(snap, rt_mem, GUEST_TEST_SIZE);
            Ctx t = c, nn = c;
            f_80049280(&t);
            printf("trial %d form %d bad %d: translation %u calls", trial, form, bad, G32(LOG));
            for (uint32_t k = 0; k < G32(LOG) && k < 6; k++) printf(" [%llx %llx %llx %llx %llx]", (unsigned long long)G64(LOG + 16 + 48 * k), (unsigned long long)G64(LOG + 24 + 48 * k), (unsigned long long)G64(LOG + 32 + 48 * k), (unsigned long long)G64(LOG + 40 + 48 * k), (unsigned long long)G64(LOG + 48 + 48 * k));
            memcpy(rt_mem, snap, GUEST_TEST_SIZE);
            const int done = native_workloop(&nn, NULL);
            printf("\n   native %d: %u calls", done, G32(LOG));
            for (uint32_t k = 0; k < G32(LOG) && k < 6; k++) printf(" [%llx %llx %llx %llx %llx]", (unsigned long long)G64(LOG + 16 + 48 * k), (unsigned long long)G64(LOG + 24 + 48 * k), (unsigned long long)G64(LOG + 32 + 48 * k), (unsigned long long)G64(LOG + 40 + 48 * k), (unsigned long long)G64(LOG + 48 + 48 * k));
            printf("\n");
            memcpy(rt_mem, snap, GUEST_TEST_SIZE);
            free(snap);
        }
        hl_replay_gate(&workloop_replay, &c);
        if (getenv("R3DBG") && trial < atoi(getenv("R3DBG")))
            printf("   replayed: compared %lld declined %lld outside %lld mism %lld amis %lld\n", (long long)workloop_replay.n.compared, (long long)workloop_replay.n.declined,
                   (long long)workloop_replay.n.outside_bytes, (long long)workloop_replay.n.mismatch_bytes, (long long)workloop_replay.n.atomic_mismatch_calls);
        calls_seen += G32(LOG);
        tails += form >= 4;
    }
    const HlReplayCounters n = workloop_replay.n;
    report_counters("workloop", &n);
    printf("%ld guest calls made in the translation, %ld tail forms, %ld declines checked on the native alone\n", calls_seen, tails, declines_seen);
    if (n.compared + declines_seen != 6000 || n.declined || declines_seen < 50 || n.compared < 5700 || !counters_clean(&n) || calls_seen < 5000) failed = 1;
    printf(failed ? "FAILED\n" : "OK: workloop is CLEAN against the lifted text\n");
    return failed;
}
