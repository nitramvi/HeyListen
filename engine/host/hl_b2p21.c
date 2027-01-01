// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P21 (TRIAGE1): the query-mask function 0x835c1d10 answered natively, stage 1 (the
   plain path and the bit-3 path; the occlusion branch declines to the translation). Notes: docs/native-engine/b2-p21.md.

   Unit:
     mask  0x835c1d10  the record's index bit (and bit 3) of its mask word, from the object's planes and boxes (no result register)

   HL_B2P21=mask       the unit named native (a list, or "all"); HL_B2P21_MASK=0|1 the unit off / on
   HL_MATH=0           nothing native (hl_math.c's switch, read here too)
   Off by default; the gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift. The replay check of the
   generic module (hl_replay.c): HL_REPLAY=0x835c1d10 (or all) in a RX_STORE_LOG=1 build (HL_REPLAY_CONTROL=1 once).
   Declines (the translation runs; nothing written): FPCR with a bit but FZ set; a guest read outside guest memory; the occlusion branch;
   a store onto a span the guest reads after its store; any value Exact.h gives up on. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p21.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

typedef struct {
    const char *name, *env;
    int on;
    volatile LONG64 calls, answered, stored, d_fpcr, d_occ, d_read, d_overlap, d_value;
} P21Unit;

static P21Unit units[1] = {
    [0] = {.name = "mask", .env = "HL_B2P21_MASK"},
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

/* the guest reads of the kernel: 1 when the range is guest memory */
static int host_read(void *ctx, uint64_t a, void *p, uint64_t n) {
    (void)ctx;
    return hl_game_read(a, p, n);
}

/* ---- mask: 0x835c1d10(x0 record, x1 query vector, w2 flags, s0 scalar) ---- */
static int native_mask(Ctx *c, void *user) {
    (void)user;
    P21Unit *u = &units[0];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    float s;
    memcpy(&s, c->vreg[0], 4);
    HlB2P21Mem mem = {host_read, NULL};
    HlB2P21Out out;
    const int r = hl_b2p21_mask(&mem, c->x[0], c->x[1], s, (uint32_t)c->x[2], &out);
    switch (r) {
    case HL_B2P21_ANSWERED: break;
    case HL_B2P21_OCCLUSION: InterlockedIncrement64(&u->d_occ); return 0;
    case HL_B2P21_READ: InterlockedIncrement64(&u->d_read); return 0;
    case HL_B2P21_OVERLAP: InterlockedIncrement64(&u->d_overlap); return 0;
    default: InterlockedIncrement64(&u->d_value); return 0;
    }
    /* the one store: 4 bytes at the record's mask word, only when the translation stores it on this path */
    if (out.store) {
        const uint32_t w = out.word;
        hl_replay_store(out.addr, &w, 4);
        InterlockedIncrement64(&u->stored);
    }
    if (out.store30) {   /* stage 2: the occlusion walk's OR into rec + 0x30 (the guest makes it before the bit-3 store) */
        const uint32_t w = out.word30;
        hl_replay_store(out.addr30, &w, 4);
        InterlockedIncrement64(&u->stored);
    }
    return 1;
}

HL_REPLAY_UNIT(mask_replay, 0x835c1d10ULL, "mask", native_mask, NULL, 0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    const P21Unit *u = &units[0];
    if (u->calls)
        hos_log("hl b2p21: %s: calls %lld native %lld stored %lld declined %lld (fpcr %lld, occlusion %lld, read %lld, overlap %lld, "
                "value %lld)",
                u->name, (long long)u->calls, (long long)u->answered, (long long)u->stored,
                (long long)(u->d_fpcr + u->d_occ + u->d_read + u->d_overlap + u->d_value), (long long)u->d_fpcr, (long long)u->d_occ,
                (long long)u->d_read, (long long)u->d_overlap, (long long)u->d_value);
}

extern volatile int hl_gate_on_835c1d10;
static void raise_gates(void) { hl_gate_on_835c1d10 = units[0].on || hl_replay_wanted(&mask_replay); }

static int mode = 1;
__attribute__((constructor)) static void hl_b2p21_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P21");
    if (chosen && !chosen[0]) chosen = NULL;
    P21Unit *u = &units[0];
    u->on = mode != 0 && chosen && listed(chosen, u->name);
    const char *o = getenv(u->env);
    if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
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
    if (!supported) units[0].on = 0;
    hos_log("hl b2p21: %s %s%s", units[0].name, units[0].on ? "native" : "off",
            supported ? "" : " (not the build the native engine's addresses are of)");
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}

static int gate(int (*fn)(Ctx *, void *), Ctx *c) {
    P21Unit *u = &units[0];
    if (hl_replay_wanted(&mask_replay) && hl_replay_gate(&mask_replay, c)) return 1;
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* placeholder hash (never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 835c1d10 */
HL_GATE(835c1d10, "9fd23022fbf6b48e") { return gate(native_mask, c); }
