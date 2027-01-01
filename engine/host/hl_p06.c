// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P06: three hot game functions answered natively, one unit each (notes:
   docs/native-engine/b2-p06.md). Own file beside hl_b2g4.c's: its own switches and counters.

   Units:
     clone    0x80561a20  the copy of a bit-set record (hl/p06/Clone.h): the destination image is built natively, stored by byte runs
     uniform  0x80364ee0  the reset of a uniform-block collection (hl/p06/Uniform.h); its memset callee stays translated
     extent   0x803a70c0  the support-distance query of a collision shape (hl/p06/Extent.h); the shape's methods, the child bounds
                          function 0x803a7b50, the prepare check 0x803a6c80 and the recursion into itself stay translated

   HL_P06=clone,uniform   the units named (a list, or "all") native; HL_P06_<UNIT>=0|1 (CLONE, UNIFORM, EXTENT) the one unit off / on
   HL_MATH=0              nothing native (hl_math.c's switch, read here too)
   Off by default; every hash below is a placeholder (TO RETAKE by the integrator from the one check build's lift:
   python -I nx2/hl_gates.py <gen> --hash <addr>; the placeholders are hex strings starting 00000000b206 so that they never match).
   The write-log replay check of the generic module (host/hl_replay.c): HL_REPLAY=0x80561a20,0x80364ee0,0x803a70c0 (or all) in a check
   build; every guest store of a native goes through hl_replay_store.
   A call is declined (the translated function runs, nothing written, the Ctx as it was) for any value outside the exact rules.
   Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_p06.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPSR_IXC 0x10ull

enum { CLONE, UNIFORM, EXTENT, P06_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    volatile LONG64 calls, answered, declined, d_value;
} P06Unit;

static P06Unit units[P06_UNITS] = {
    [CLONE] = {.name = "clone", .env = "HL_P06_CLONE", .guest = 0x80561a20ULL},
    [UNIFORM] = {.name = "uniform", .env = "HL_P06_UNIFORM", .guest = 0x80364ee0ULL},
    [EXTENT] = {.name = "extent", .env = "HL_P06_EXTENT", .guest = 0x803a70c0ULL},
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

static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }
static uint8_t *gptr(void *u, uint64_t g) { (void)u; return (uint8_t *)GP(g); }
static void gstore_cb(void *u, uint64_t g, const void *p, uint32_t n) { (void)u; gstore(g, p, n); }

/* the translated callee called from a native body: the whole Ctx saved and restored (fpsr included), arguments in x0.., the float
   argument in s0, the stack pointer below everything the caller's frame and scratch use */
typedef struct { Ctx *c; uint64_t sp; int failed; } Call;
static uint64_t call_guest(Call *k, uint64_t fn, const uint64_t *args, unsigned n, float s0, float *s0_out) {
    A64Fn f = hl_game_in_main(fn) ? a64_lookup(fn) : NULL;
    if (!f) { k->failed = 1; return 0; }
    Ctx *c = k->c;
    const Ctx keep = *c;
    c->x[31] = k->sp;
    for (unsigned i = 0; i < n && i < 8; i++) c->x[i] = args[i];
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &s0, 4);
    f(c);
    const uint64_t r = c->x[0];
    if (s0_out) memcpy(s0_out, c->vreg[0], 4);
    *c = keep;
    return r;
}

/* ---- clone: 0x80561a20(x0 destination record, x1 source record) ----
   Void; memory only: the byte runs of hl/p06/Clone.h at x0 (the exact set the guest writes). The guest saves and restores x19-x25, x29,
   x30 only; the registers it leaves in x0..x17 are scratch (the one caller reads none of them). */
#define CLONE_VTABLE 0x849d5118ULL
static int native_clone(Ctx *c, void *user) {
    (void)user;
    if (started != 1) start();
    uint8_t img[HL_P06_CLONE_SIZE];
    if (hl_p06_clone_build(GP(c->x[1]), c->x[1], c->x[0], CLONE_VTABLE, img)) return 0;
    uint32_t off, len;
    for (unsigned i = 0; hl_p06_clone_runs(i, &off, &len); i++) gstore(c->x[0] + off, img + off, len);
    return 1;
}

/* ---- uniform: 0x80364ee0(x0 collection, w1 slot index or -1) ----
   Void. The memset the guest calls (0x83c62360) is called back translated. */
static void zero_cb(void *u, uint64_t g, uint32_t n) {
    Call *k = (Call *)u;
    const uint64_t a[3] = {g, 0, n};
    call_guest(k, 0x83c62360ULL, a, 3, 0.0f, NULL);
}
static int native_uniform(Ctx *c, void *user) {
    (void)user;
    if (started != 1) start();
    Call k = {c, (c->x[31] - 0x400) & ~0xfULL, 0};
    const hl_p06_uniform_env env = {&k, gptr, gstore_cb, zero_cb};
    static const hl_p06_uniform_addrs ad = {0x84ca2d50ULL, 0x83f4bc64ULL, 0x84cb56e0ULL, 0x84c9dee0ULL};
    if (hl_p06_uniform_reset(&env, &ad, c->x[0], (int32_t)c->x[1])) return 0;
    if (k.failed) return 0;   /* (cannot happen once the memset exists: a decline here would come after a store) */
    return 1;
}

/* ---- extent: 0x803a70c0(x0 out float*, x1 shape, x2 reference record, x3 transform, s0 query value) ----
   Results: the float at x0, s0 (the ratio; the other lanes of v0 zero). The guest saves and restores d8-d15 as 64-bit halves: their
   upper halves are zero afterwards. The scratch it needs (0x50 bytes) is dead stack at sp - 0x200, the callees' frames below it. */
static uint64_t extent_call(void *u, uint64_t fn, const uint64_t *args, unsigned n, float s0, float *s0_out) {
    return call_guest((Call *)u, fn, args, n, s0, s0_out);
}
static int native_extent(Ctx *c, void *user) {
    (void)user;
    P06Unit *u = &units[EXTENT];
    if (started != 1) start();
    const uint64_t sp0 = c->x[31], scratch = sp0 - 0x200;
    Call k = {c, scratch & ~0xfULL, 0};
    const hl_p06_extent_env env = {&k, gptr, extent_call};
    static const hl_p06_extent_addrs ad = {
        {0x84cd7640ULL, 0x84cd7688ULL, 0x84cd76d0ULL}, 0x84cd7648ULL,
        {0x84ca1510ULL, 0x84ca1508ULL}, {0x84c9fc00ULL, 0x84c9fbf8ULL}, {0x84c9e420ULL, 0x84c9e418ULL}, {0x84c9f318ULL, 0x84c9f310ULL},
        {0x84c9eab8ULL, 0x84c9eab0ULL},
        0x84c9dee0ULL, 0x84c9df00ULL, 0x83e60ab0ULL, 0x83e604acULL, 0x803a6c80ULL, 0x803a7b50ULL, 0x803a70c0ULL};
    float d, out = 0, ret = 0;
    memcpy(&d, c->vreg[0], 4);
    const int why = hl_p06_extent_query(&env, &ad, c->x[1], c->x[2], c->x[3], d, scratch, &out, &ret);
    if (why || k.failed) { InterlockedIncrement64(&u->d_value); return 0; }
    gstore(c->x[0], &out, 4);
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &ret, 4);
    for (unsigned i = 8; i < 16; i++) memset((char *)c->vreg[i] + 8, 0, 8);
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* the replay checks (host/hl_replay.c, docs/native-engine/replay.md): clone and uniform return no register; extent returns v0 */
HL_REPLAY_UNIT(clone_replay, 0x80561a20ULL, "p06 clone", native_clone, NULL, 0, 0, 0, NULL)
HL_REPLAY_UNIT(uniform_replay, 0x80364ee0ULL, "p06 uniform", native_uniform, NULL, 0, 0, 0, NULL)
HL_REPLAY_UNIT(extent_replay, 0x803a70c0ULL, "p06 extent", native_extent, NULL, 0, HLR_V0, 0, NULL)

static HlReplayUnit *const replays[P06_UNITS] = {&clone_replay, &uniform_replay, &extent_replay};

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < P06_UNITS; i++) {
        const P06Unit *u = &units[i];
        if (u->calls)
            hos_log("hl p06: %s: calls %lld native %lld declined %lld (value %lld)", u->name, (long long)u->calls, (long long)u->answered,
                    (long long)u->declined, (long long)u->d_value);
    }
}

static int mode = 1;
static const char *chosen;
extern volatile int hl_gate_on_80561a20, hl_gate_on_80364ee0, hl_gate_on_803a70c0;
static volatile int *const gate_flag[P06_UNITS] = {&hl_gate_on_80561a20, &hl_gate_on_80364ee0, &hl_gate_on_803a70c0};

__attribute__((constructor)) static void hl_p06_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_P06");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < P06_UNITS; i++) {
        P06Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
        *gate_flag[i] = u->on || hl_replay_wanted(replays[i]);
    }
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
    int n = snprintf(line, sizeof line, "hl p06:");
    for (int i = 0; i < P06_UNITS; i++) {
        P06Unit *u = &units[i];
        if (!supported || !hl_translated(u->guest)) u->on = 0;
        *gate_flag[i] = u->on || hl_replay_wanted(replays[i]);
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    atexit(report_at_exit);
    started = 1;
}

static int gate(int i, int (*fn)(Ctx *, void *), Ctx *c) {
    P06Unit *u = &units[i];
    if (hl_replay_wanted(replays[i]) && hl_replay_gate(replays[i], c)) return 1;
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    else InterlockedIncrement64(&u->declined);
    report(0);
    return done;
}

/* placeholder hashes: TO RETAKE (see the header comment) */
HL_GATE(80561a20, "0ec5599cc09a7364/68cd5bca0d8a99c6") { return gate(CLONE, native_clone, c); }
HL_GATE(80364ee0, "ad304509f2ef49f8/d4259f79115df70b") { return gate(UNIFORM, native_uniform, c); }
HL_GATE(803a70c0, "eb35309d441a437b/0dd57f9404638dcc") { return gate(EXTENT, native_extent, c); }
