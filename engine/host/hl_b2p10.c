// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P10 (TRIAGE1): the candidate scan 0x8027ce80 answered natively, one unit, in this file.
   Notes: docs/native-engine/b2-p10.md. The kernel is engine/native/src/math/ScanKernel.cpp (game-free test: scan_kernel_test.cpp).

   The unit reads and writes guest memory only through hl_game_read / hl_game_ok / hl_replay_store, and calls the three translated
   callees (0x81271130 the getter, 0x812b9c10 the emit, and the callback the context holds at +0x930) on the calling thread's Ctx,
   with the registers the guest's calls see. A decline restores the Ctx; an answer restores x30 and d8..d11 as the guest's epilogue does.

   HL_B2P10=scan|all        the unit native (a list, or "all")
   HL_B2P10_SCAN=0|1        the unit off / on
   HL_MATH=0                nothing native (hl_math.c's switch, read here too)
   Off by default. The gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift
   (nx2/hl_gates.py <gen> --hash 8027ce80). The replay check: HL_REPLAY=0x8027ce80 (or all) in a RX_STORE_LOG=1 build
   (HL_REPLAY_CONTROL=1 once). Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p10.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define GETTER 0x81271130ULL
#define EMIT 0x812b9c10ULL
#define SCAN 0x8027ce80ULL
#define SCAN_FRAME 0xe0ULL   /* the guest's `sub sp, sp, #0xe0` */
/* the return addresses the guest's calls leave: bl 0x81271130 at 8027cf8c, bl 0x812b9c10 at 8027cfe0, blr at 8027d00c */
#define RET_GETTER 0x8027cf90ULL
#define RET_EMIT 0x8027cfe4ULL
#define RET_VIRT 0x8027d010ULL

static volatile LONG64 n_calls, n_answered, n_lost, d_fpcr, d_read, d_target, d_value, d_many, d_unsupported;
static volatile LONG64 n_elements, n_inline, n_virt;
static volatile LONG started;
static int on;
static A64Fn t_getter, t_emit;

static void start(void);
static void report(int force);
static void report_at_exit(void) { report(1); }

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

/* ---- the io of the kernel, on the Ctx of the call ---- */
static int io_read(void *ctx, uint64_t a, void *p, uint64_t n) {
    (void)ctx;
    return hl_game_read(a, p, n);
}
static int io_store(void *ctx, uint64_t a, const void *p, uint32_t n) {
    (void)ctx;
    if (!hl_game_ok(a, n)) return 0;
    hl_replay_store(a, p, n);
    return 1;
}
static int64_t io_getter(void *ctx, uint64_t obj) {
    Ctx *c = (Ctx *)ctx;
    c->x[0] = obj;
    c->x[30] = RET_GETTER;
    t_getter(c);
    return (int64_t)c->x[0];
}
static int io_callable(void *ctx, uint64_t fn) {
    (void)ctx;
    return hl_translated(fn) != NULL;
}
static void set_regs(Ctx *c, const HlB2P10Regs *r) {
    c->vreg[0][0] = r->v0;
    c->vreg[0][1] = 0;
    c->vreg[1][0] = r->v1[0];
    c->vreg[1][1] = r->v1[1];
    c->vreg[9][0] = r->v9;
    c->vreg[9][1] = 0;
    c->vreg[10][0] = r->v10;
    c->vreg[10][1] = 0;
    c->vreg[11][0] = r->v11;
    c->vreg[11][1] = 0;
}
static void io_emit(void *ctx, uint64_t list, uint64_t sp, const HlB2P10Regs *r) {
    Ctx *c = (Ctx *)ctx;
    c->x[0] = list;
    c->x[1] = sp + 0x48;
    c->x[30] = RET_EMIT;
    set_regs(c, r);
    t_emit(c);
}
static uint32_t io_virt(void *ctx, uint64_t fn, uint64_t obj, uint64_t sp, const HlB2P10Regs *r) {
    Ctx *c = (Ctx *)ctx;
    A64Fn f = hl_translated(fn);
    c->x[0] = obj;
    c->x[1] = sp + 0x48;
    c->x[30] = RET_VIRT;
    set_regs(c, r);
    f(c);
    return (uint32_t)c->vreg[0][0];
}

/* ---- the unit ---- */
static int native_scan(Ctx *c, void *user) {
    (void)user;
    if (started != 1) start();
    if (!t_getter || !t_emit) { InterlockedIncrement64(&d_unsupported); return 0; }
    InterlockedIncrement64(&n_calls);
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&d_fpcr); return 0; }
    const Ctx saved = *c;
    HlB2P10Io io = {c, io_read, io_store, io_getter, io_callable, io_emit, io_virt};
    HlB2P10In in;
    in.self = c->x[0];
    in.item = (int32_t)(uint32_t)c->x[1];
    in.mask_a = c->x[2];
    in.mask_b = c->x[3];
    in.blk = c->x[4];
    in.slot = (int32_t)(uint32_t)c->x[5];
    /* the guest's frame: it does `sub sp, sp, #0xe0` and keeps x29 = sp + 0x80; the 24-byte record it passes to the emit and the callback is
       at x29 - 0x38 = (the frame's sp) + 0x48, i.e. 0x98 BELOW the entry sp (inside this frame, not above it in the caller's: the first
       version stored it at the entry sp + 0x48, 480 bytes of outside stores in the replay). The callees also run with the frame's sp and x29,
       or their own frames would overwrite the record before they read it. */
    in.sp = c->x[31] - SCAN_FRAME;
    c->x[31] = in.sp;
    c->x[29] = in.sp + 0x80;
    HlB2P10Stat st;
    const int rc = hl_b2p10_scan(&io, &in, &st);
    if (rc == HLB2P10_DECLINE) {
        *c = saved;
        switch (st.reason) {
        case 1: InterlockedIncrement64(&d_read); break;
        case 2: InterlockedIncrement64(&d_target); break;
        case 3: InterlockedIncrement64(&d_value); break;
        default: InterlockedIncrement64(&d_many); break;
        }
        return 0;
    }
    /* the guest's epilogue: sp, x29, x30 and d8..d11 (their low 64 bits, the upper half zero) are the entry's */
    c->x[31] = saved.x[31];
    c->x[29] = saved.x[29];
    c->x[30] = saved.x[30];
    for (int r = 8; r <= 11; r++) {
        c->vreg[r][0] = saved.vreg[r][0];
        c->vreg[r][1] = 0;
    }
    InterlockedExchangeAdd64(&n_elements, st.elements);
    InterlockedExchangeAdd64(&n_inline, st.inline_n);
    InterlockedExchangeAdd64(&n_virt, st.virt_n);
    if (rc == HLB2P10_LOST) { InterlockedIncrement64(&n_lost); return 1; }
    InterlockedIncrement64(&n_answered);
    return 1;
}

HL_REPLAY_UNIT(scan_replay, 0x8027ce80ULL, "scan", native_scan, NULL, 0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (!n_calls) return;
    hos_log("hl b2p10 scan: calls %lld native %lld lost %lld declined %lld (fpcr %lld, read %lld, callback %lld, value %lld, many %lld, "
            "no callee %lld); candidates %lld (dot products %lld, callbacks %lld)",
            (long long)n_calls, (long long)n_answered, (long long)n_lost,
            (long long)(d_fpcr + d_read + d_target + d_value + d_many + d_unsupported), (long long)d_fpcr, (long long)d_read,
            (long long)d_target, (long long)d_value, (long long)d_many, (long long)d_unsupported, (long long)n_elements,
            (long long)n_inline, (long long)n_virt);
}

extern volatile int hl_gate_on_8027ce80;
static void raise_gates(void) { hl_gate_on_8027ce80 = on || hl_replay_wanted(&scan_replay); }

static int mode = 1;
__attribute__((constructor)) static void hl_b2p10_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P10");
    if (chosen && !chosen[0]) chosen = NULL;
    on = mode != 0 && chosen && listed(chosen, "scan");
    const char *o = getenv("HL_B2P10_SCAN");
    if (o && o[0]) on = atoi(o) != 0 && mode != 0;
    raise_gates();
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    t_getter = hl_translated(GETTER);
    t_emit = hl_translated(EMIT);
    if (!hl_supported_build() || !t_getter || !t_emit) on = 0;
    hos_log("hl b2p10: scan %s", on ? "native" : "off");
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}

/* the gate of 0x8027ce80 (called by the job 0x80083960 in the triage): the replay check first, then the native when on */
static int gate(Ctx *c) {
    if (hl_replay_wanted(&scan_replay) && hl_replay_gate(&scan_replay, c)) return 1;
    if (!on) return 0;
    if (started != 1) start();
    if (!on) return 0;
    const int done = native_scan(c, NULL);
    report(0);
    return done;
}

/* placeholder hash (hex starting 00000000b21 never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 8027ce80 */
HL_GATE(8027ce80, "f062ab3562609943") { return gate(c); }
