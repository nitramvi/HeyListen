// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P20 (TRIAGE1): one hot game function answered natively, its unit in this file
   (own switch and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-p20.md.

   Unit:
     split  0x81a2bba0  the BVH split of a range of 16-byte items: axis by the key extents, sort along it, the split with the least
                        cost (x0 = axis | split value bits << 32; x5 and x6 = the two children (first, count))

   HL_B2P20=split (or "all") native; HL_B2P20_SPLIT=0|1 the unit off / on; HL_MATH=0 turns everything off. The replay check of the
   generic module (hl_replay.c): HL_REPLAY=0x81a2bba0 in a RX_STORE_LOG=1 check build (HL_REPLAY_CONTROL=1 once).
   Off by default; the gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p20.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

enum { U_SPLIT, P20_UNITS };

typedef struct {
    const char *name, *env;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_value;
} P20Unit;

static P20Unit units[P20_UNITS] = {
    [U_SPLIT] = {.name = "split", .env = "HL_B2P20_SPLIT"},
};
static volatile LONG started;

static int listed(const char *list, const char *name) {
    if (!strcmp(list, "all")) return 1;
    const size_t n = strlen(name);
    for (const char *p = list; *p;) {
        while (*p == ',' || *p == ' ') p++;
        size_t k = 0;
        while (p[k] && p[k] != ',' && p[k] != ' ') k++;
        if (k == n && !_strnicmp(p, name, n)) return 1;
        p += k;
    }
    return 0;
}

static void start(void);
static void report(int force);
static void report_at_exit(void) { report(1); }

/* a store of the native: logged while it is replayed (host/hl_replay.c), else the plain guest store */
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

/* the kernel's guest reads: 0 when the range is not guest memory (a decline, nothing stored) */
static int hl_b2p20_read(void *ctx, uint64_t a, void *p, uint64_t n) {
    (void)ctx;
    return hl_game_read(a, p, n);
}

/* ---- split: 0x81a2bba0(x0 boxes, x1 items, x2 cost cell, x3 (first, count), x4 flags, x5 out5, x6 out6) -> x0 ---- */
static _Thread_local HlB2P20Plan split_plan;

static int native_split(Ctx *c, void *user) {
    (void)user;
    P20Unit *u = &units[U_SPLIT];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t boxes = c->x[0], items = c->x[1], cell = c->x[2], prm = c->x[3];
    const uint32_t flags = (uint32_t)c->x[4];
    const uint64_t out5 = c->x[5], out6 = c->x[6];
    HlB2P20Mem mem = {hl_b2p20_read, NULL};
    HlB2P20Plan *p = &split_plan;
    if (hl_b2p20_split(&mem, boxes, items, cell, prm, flags, out5, out6, p)) {
        InterlockedIncrement64(&u->d_value);
        return 0;
    }
    /* decline unless every place the plan writes is guest memory (checked before the first store) */
    const uint64_t ia = items + 16ull * p->left_first;   /* the items start at the first item of the range */
    if (!hl_game_ok(out5, 8) || !hl_game_ok(out6, 8)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    if (p->costs && !hl_game_ok(p->cost_base, 4ull * (uint64_t)(p->cost_index[p->costs - 1] + 1))) {
        InterlockedIncrement64(&u->d_ptr);
        return 0;
    }
    if (p->moved && !hl_game_ok(ia, 16ull * (uint64_t)(p->moved_index[p->moved - 1] + 1))) {
        InterlockedIncrement64(&u->d_ptr);
        return 0;
    }
    for (uint32_t i = 0; i < p->moved; i++) gstore(ia + 16ull * p->moved_index[i], p->moved_bytes[i], 16);
    for (uint32_t i = 0; i < p->costs; i++) gstore(p->cost_base + 4ull * p->cost_index[i], &p->cost_bits[i], 4);
    const uint32_t o5[2] = {p->left_first, p->left_count}, o6[2] = {p->right_first, p->right_count};
    gstore(out5, o5, 8);
    gstore(out6, o6, 8);
    c->x[0] = p->ret;
    return 1;
}
HL_REPLAY_UNIT(split_replay, 0x81a2bba0ULL, "split", native_split, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < P20_UNITS; i++) {
        const P20Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2p20: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, value %lld)", u->name,
                    (long long)u->calls, (long long)u->answered, (long long)(u->d_fpcr + u->d_ptr + u->d_value),
                    (long long)u->d_fpcr, (long long)u->d_ptr, (long long)u->d_value);
    }
}

extern volatile int hl_gate_on_81a2bba0;
static void raise_gates(void) { hl_gate_on_81a2bba0 = units[U_SPLIT].on || hl_replay_wanted(&split_replay); }

static int mode = 1;
__attribute__((constructor)) static void hl_b2p20_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P20");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < P20_UNITS; i++) {
        P20Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    raise_gates();
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2p20:");
    for (int i = 0; i < P20_UNITS; i++) {
        P20Unit *u = &units[i];
        if (!supported) u->on = 0;
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}

static int gate(int which, int (*fn)(Ctx *, void *), Ctx *c) {
    P20Unit *u = &units[which];
    if (hl_replay_wanted(&split_replay) && hl_replay_gate(&split_replay, c)) return 1;
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* placeholder hash (a hex string starting 00000000b220 never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 81a2bba0 */
HL_GATE(81a2bba0, "47cf3897a66ddf53") { return gate(U_SPLIT, native_split, c); }
