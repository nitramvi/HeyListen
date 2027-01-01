// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g7: the pieces of the pose evaluator 0x801d99a0 (Link's skeleton calc, 14.4k guest
   instructions, 421 call sites) that stand on their own, answered natively, one unit each, in this file beside hl_integrate.c's (its own
   switches and counters; the shared hl_math.c stays as it is). Notes, the ledger of every span of the function and the reasons for what
   stays translated: docs/native-engine/b2-g7.md.

   Units:
     model  0x8031ef80  the lazy "model transform of bone i" accessor of a pose record (hl/math/PoseSync.h), 43 of the evaluator's call sites;
                        a leaf: no callee to keep translated

   HL_B2G7=model       the units named (a list, or "all") native; HL_B2G7_MODEL=0|1 the one unit off / on
   HL_MATH=0           nothing native (hl_math.c's switch, read here too)
   Off by default. The gate's hash is a placeholder (TO RETAKE from the integrator's one check build: python -I nx2/hl_gates.py <gen> --hash
   8031ef80; until then the lift leaves the function alone). The write-log replay check of the generic module (hl_replay.c): HL_REPLAY=0x8031ef80
   (or all) in a check build; every store goes through hl_replay_store.
   A call is declined (the translated function runs, nothing written, the Ctx untouched) for an FPCR with a bit but FZ set, overlapping arrays,
   data outside the shape the kernel follows, or any value outside the exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2g7.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { MODEL, B2G7_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    A64Fn translated;
    volatile LONG64 calls, answered, d_fpcr, d_overlap, d_value, d_shape, bones;
} B2Unit;

static B2Unit units[B2G7_UNITS] = {
    [MODEL] = {.name = "model", .env = "HL_B2G7_MODEL", .guest = 0x8031ef80ULL},
};
static volatile LONG started;
static _Thread_local int bypass;   /* (a replay's runs set nothing here: the generic module's nest rule answers 0 for them) */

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

/* a store of the native: logged while it is replayed (host/hl_replay.c), else the plain guest store with its page marks */
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

/* ---- model: 0x8031ef80(x0 pose record, w1 bone) -> x0 the address of the bone's model transform ----
   A leaf with no stack frame: it writes the flags bytes and 28-byte rows of the pose (below), returns in x0 and leaves only caller-saved registers
   changed (x8-x18, v0-v7, v16-v18, the condition flags). The lifted callers reload the registers they know the callee may write from the Ctx, so
   the ones the native leaves alone keep the caller's own values, which the ABI lets them. */
static int native_model(Ctx *c, void *user) {
    (void)user;
    B2Unit *u = &units[MODEL];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    static _Thread_local hl_b2g7_out out;
    const int why = hl_b2g7_model_space(GP(0), c->x[0], (uint32_t)c->x[1], &out);
    if (why) {
        InterlockedIncrement64(why == 1 ? &u->d_overlap : why == 2 ? &u->d_value : &u->d_shape);
        return 0;
    }
    /* committed: the guest's stores */
    for (uint32_t k = 0; k < out.nflags; k++) gstore(out.flag[k].addr, &out.flag[k].value, 1);
    for (uint32_t k = 0; k < out.nrows; k++) {
        const hl_b2g7_row *r = &out.row[k];
        for (uint32_t j = 0; j < 7;) {   /* the words written, in runs */
            if (!(r->words >> j & 1)) { j++; continue; }
            uint32_t e = j;
            while (e < 7 && (r->words >> e & 1)) e++;
            gstore(r->addr + 4 * j, &r->v[j], 4 * (e - j));
            j = e;
        }
    }
    InterlockedAdd64(&u->bones, out.combined);
    c->x[0] = out.ret;
    if (out.combined || out.nrows) c->fpsr |= FPSR_IXC;
    return 1;
}

/* the replay check (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x8031ef80 in a check build; the result register is x0 */
HL_REPLAY_UNIT(model_replay, 0x8031ef80ULL, "model", native_model, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2G7_UNITS; i++) {
        const B2Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2g7: %s: calls %lld native %lld declined %lld (fpcr %lld, overlap %lld, value %lld, shape %lld); bones combined %lld", u->name,
                    (long long)u->calls, (long long)u->answered, (long long)(u->d_fpcr + u->d_overlap + u->d_value + u->d_shape),
                    (long long)u->d_fpcr, (long long)u->d_overlap, (long long)u->d_value, (long long)u->d_shape, (long long)u->bones);
    }
}

static int mode = 1;
static const char *chosen;
extern volatile int hl_gate_on_8031ef80;
__attribute__((constructor)) static void hl_b2g7_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_B2G7");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2G7_UNITS; i++) {
        B2Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    hl_gate_on_8031ef80 = units[MODEL].on || hl_replay_wanted(&model_replay);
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
    int n = snprintf(line, sizeof line, "hl b2g7:");
    for (int i = 0; i < B2G7_UNITS; i++) {
        B2Unit *u = &units[i];
        u->translated = hl_translated(u->guest);
        if (!supported || !u->translated) u->on = 0;
        if (i == MODEL) hl_gate_on_8031ef80 = u->on || hl_replay_wanted(&model_replay);
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    atexit(report_at_exit);
    started = 1;
}

static int gate(B2Unit *u, int (*fn)(Ctx *, void *), Ctx *c) {
    if (bypass || !u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* 0x8031ef80: no gate of its own in any other file (a placeholder hash, TO RETAKE: the lift leaves the function alone until it is the lift's) */
HL_GATE(8031ef80, "ada90a05f95867a0/0041f251a2148e36") {
    if (hl_replay_wanted(&model_replay) && hl_replay_gate(&model_replay, c)) return 1;
    return gate(&units[MODEL], native_model, c);
}
