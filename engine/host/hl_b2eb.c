// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, RESCUE7 (Sonnet): units of the rescue list answered natively. Notes: docs/native-engine/b2-rescue7.md.

   0x80733be0  "fit"  x0 a record (an affine 3x4 block at +0x158, a projective 4x4 block at +0x188, vertex sources at +0x98), w2 an index into a mode table
               (a global pointer at 0x84ca2d48), x3 -> two ints (a pixel grid). The unit walks the vertex lists, moves each point through both blocks, keeps the
               range of the results, and stores a rectangle at +0x618 (four floats) and a fit matrix at +0x238 (112 bytes); no result register (hl/math/FrustumFit.h).
               The mode table's word 0 sends the function to a translated callee (0x83c62370): that mode stays translated (declined before any store).

   HL_B2EB=fit|all    the unit native;  HL_B2EB_FIT=0|1 on / off;  HL_MATH=0 turns everything off.  Off by default; the gate hash is a placeholder,
   TO RETAKE by the integrator (nx2/hl_gates.py <gen> --hash 0x80733be0). Replay: HL_REPLAY=0x80733be0 in a RX_STORE_LOG=1 build.
   A call is declined (the translated function runs; nothing written, no register touched) for an FPCR with a bit but FZ set, mode 0, a guest read outside the
   guest, a store onto bytes the guest reads after it, more points than the unit walks, or a value outside the exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2eb.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

static int on_fit;
static volatile LONG started;
static volatile LONG64 calls, answered, stored, d_fpcr, d_mode0, d_read, d_overlap, d_value, d_big, n_total;

static void report(int force);
static void report_at_exit(void) { report(1); }

static int host_read(void *ctx, uint64_t a, void *p, uint64_t n) {
    (void)ctx;
    return hl_game_read(a, p, n);
}

static int native_fit(Ctx *c, void *user) {
    (void)user;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&d_fpcr); return 0; }
    HlB2EBMem mem = {host_read, NULL};
    HlB2EBFitOut out;
    memset(&out, 0, sizeof out);
    const int r = hl_b2eb_fit(&mem, c->x[0], (uint32_t)c->x[2], c->x[3], (c->fpcr & FPCR_FZ) != 0, &out);
    switch (r) {
    case HL_B2EB_ANSWERED: break;
    case HL_B2EB_MODE0: InterlockedIncrement64(&d_mode0); return 0;
    case HL_B2EB_READ: InterlockedIncrement64(&d_read); return 0;
    case HL_B2EB_OVERLAP: InterlockedIncrement64(&d_overlap); return 0;
    case HL_B2EB_BIG: InterlockedIncrement64(&d_big); return 0;
    default: InterlockedIncrement64(&d_value); return 0;
    }
    if (out.store && (!hl_game_ok(c->x[0] + 0x618, 16) || !hl_game_ok(c->x[0] + 0x238, 112))) { InterlockedIncrement64(&d_read); return 0; }   /* a store the guest could not make: it runs */
    if (out.total) InterlockedIncrement64(&n_total);
    if (out.store) {
        const uint64_t rec = c->x[0];
        hl_replay_store(rec + 0x618, out.rect, 16);
        hl_replay_store(rec + 0x238, out.block, 112);
        InterlockedIncrement64(&stored);
    }
    /* the epilogue reloads d8-d15 with ldp d: their upper halves are zero; x0 is the record still, nothing else is a result */
    for (int k = 8; k < 16; k++) memset((uint8_t *)c->vreg[k] + 8, 0, 8);
    return 1;
}

HL_REPLAY_UNIT(fit_replay, 0x80733be0ULL, "fit", native_fit, NULL, 0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (calls)
        hos_log("hl b2eb: fit: calls %lld native %lld (stored %lld, total policy %lld) declined %lld (fpcr %lld, mode0 %lld, read %lld, overlap %lld, big %lld, value %lld)",
                (long long)calls, (long long)answered, (long long)stored, (long long)n_total,
                (long long)(d_fpcr + d_mode0 + d_read + d_overlap + d_big + d_value), (long long)d_fpcr, (long long)d_mode0, (long long)d_read,
                (long long)d_overlap, (long long)d_big, (long long)d_value);
}

extern volatile int hl_gate_on_80733be0;
static void raise_gate(void) { hl_gate_on_80733be0 = on_fit || hl_replay_wanted(&fit_replay); }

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

__attribute__((constructor)) static void hl_b2eb_switches(void) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2EB");
    on_fit = mode != 0 && chosen && chosen[0] && listed(chosen, "fit");
    const char *o = getenv("HL_B2EB_FIT");
    if (o && o[0]) on_fit = atoi(o) != 0 && mode != 0;
    raise_gate();
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    if (!hl_supported_build()) {
        on_fit = 0;
        hos_log("hl b2eb: fit off (not the build the native engine's addresses are of)");
    } else {
        hos_log("hl b2eb: fit %s", on_fit ? "native" : "off");
    }
    raise_gate();
    atexit(report_at_exit);
    started = 1;
}

/* placeholder hash (a hex string starting 00000000b2eb never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 0x80733be0 */
HL_GATE(80733be0, "03bb69b8f731af38/ad9df84f4621663b") {
    if (started != 1) start();
    if (hl_replay_wanted(&fit_replay) && hl_replay_gate(&fit_replay, c)) return 1;
    if (!on_fit) return 0;
    InterlockedIncrement64(&calls);
    const int done = native_fit(c, NULL);
    if (done) InterlockedIncrement64(&answered);
    report(0);
    return done;
}
