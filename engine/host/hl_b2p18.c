// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group p18: the crowd probe's frame, 0x820e2350, answered natively, bit for bit, in this file (its
   own switches and counters). Notes: docs/native-engine/b2-p18.md. The frame's arithmetic is hl/math/CrowdFrame.h; this file writes the frame
   the guest writes (dead stack below its entry sp), then calls the translated kernel the guest calls: 0x820e2520 (the probe) or 0x820e1ae0
   (the segment, for a degenerate segment). Those kernels stay translated callees here: their own gates, if any, answer as they would.

   Units:
     frame  0x820e2350  the probe's front end: a point projected off an axis, a capsule's two ends, the decision of which kernel runs (or
                        0 at once); returns the kernel's w0 & 1, or 0.

   HL_B2P18=frame|all  the unit named (a list, or "all") native; HL_B2P18_FRAME=0|1 the unit off / on; HL_MATH=0 nothing native (hl_math.c's
   switch, read here too). Off by default (the gate hash is a placeholder, TO RETAKE by the integrator from the check build's lift). The
   write-log replay check of hl_replay.c: HL_REPLAY=0x820e2350 (or all) in a check build; every store goes through hl_replay_store.
   A call is declined (the translated function runs, nothing written) for an FPCR with a bit but FZ set, or a value outside the exact rules.
   Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p18.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

#define PROBE_GUEST 0x820e2520ULL   /* the kernel the frame calls for a non-degenerate segment (x0 = point, x1 = B', x2 = A', x3 = radius pair) */
#define SEG_GUEST 0x820e1ae0ULL     /* the kernel the frame calls for a degenerate one (x0 = point, x1 = B' (lane 3 radius), x2 = zero) */

typedef struct {
    volatile LONG64 calls, answered, n_none, n_probe, n_seg, d_fpcr, d_value;
} Counters;

static Counters cnt;
static A64Fn probe_fn, seg_fn;
static int frame_on;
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

/* a store of the native: logged while it is replayed (host/hl_replay.c), else the plain guest store with its page marks */
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

/* 0x820e2350: x0 the point block (+0x30 P, +0x60 and +0xa0 the floats), x1 the capsule (+0 A, +0x10 B), x2 the axis V, x3..x5 and x7 passed on,
   and the frame is dead stack below the entry sp (0x70 bytes: the guest's own frame: P' at sp+0x40, A' at sp+0x20, B' at sp+0x30, the radius
   pair at sp+0x50, the segment's zero second point at sp+0x50, B' again at sp+0x10 for the segment kernel, and the accumulator pointer at sp
   for the probe kernel). The callee-saved registers and the result are what the guest leaves. */
static int native_frame(Ctx *c, void *user) {
    (void)user;
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) {
        InterlockedIncrement64(&cnt.d_fpcr);
        return 0;
    }
    hl_b2p18_in in;
    memset(&in, 0, sizeof in);
    in.point = (const uint8_t *)GP(c->x[0] + 0x30);
    in.axis = (const uint8_t *)GP(c->x[2]);
    in.a = (const uint8_t *)GP(c->x[1]);
    in.b = (const uint8_t *)GP(c->x[1] + 0x10);
    memcpy(&in.k_radius, GP(c->x[0] + 0xa0), 4);
    memcpy(&in.k_limit, GP(c->x[0] + 0x60), 4);
    hl_b2p18_out o;
    memset(&o, 0, sizeof o);
    if (hl_b2p18_frame(&in, &o)) {
        InterlockedIncrement64(&cnt.d_value);
        return 0;
    }
    if (o.kind == 0) {   /* the guest returns 0 at once: nothing stored */
        InterlockedIncrement64(&cnt.n_none);
        c->x[0] = 0;
        c->fpsr |= FPSR_IXC;
        return 1;
    }
    const uint64_t entry_sp = c->x[31], lr = c->x[30], sp = entry_sp - 0x70;
    const uint64_t e3 = c->x[3], e4 = c->x[4], e5 = c->x[5], e7 = c->x[7];
    const uint64_t p_g = sp + 0x40, a_g = sp + 0x20, b_g = sp + 0x30;
    gstore(p_g, o.point, 16);
    gstore(a_g, o.a, 16);
    gstore(b_g, o.b, 16);
    if (o.kind == 1) {   /* 0x820e2520: x0 P', x1 B', x2 A', x3 the radius pair at sp+0x50, x4 x3, x5 x4, x6 x5, x7 unchanged; [sp] = x7 */
        gstore(sp + 0x50, o.radius, 8);
        gstore(sp, &e7, 8);
        c->x[0] = p_g;
        c->x[1] = b_g;
        c->x[2] = a_g;
        c->x[3] = sp + 0x50;
        c->x[4] = e3;
        c->x[5] = e4;
        c->x[6] = e5;
        c->x[7] = e7;
        c->x[31] = sp;
        probe_fn(c);
        InterlockedIncrement64(&cnt.n_probe);
    } else {             /* 0x820e1ae0: x0 P', x1 B' (sp+0x10), x2 the zero vector (sp+0x50), x3 x3, x4 x4, x5 x5, x7 unchanged */
        const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        gstore(sp + 0x10, o.b, 16);
        gstore(sp + 0x50, zero, 16);
        c->x[0] = p_g;
        c->x[1] = sp + 0x10;
        c->x[2] = sp + 0x50;
        c->x[3] = e3;
        c->x[4] = e4;
        c->x[5] = e5;
        c->x[6] = e5;
        c->x[7] = e7;
        c->x[31] = sp;
        seg_fn(c);
        InterlockedIncrement64(&cnt.n_seg);
    }
    c->x[0] = (uint32_t)c->x[0] & 1u;
    c->x[31] = entry_sp;
    c->x[30] = lr;
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* the replay checks (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x820e2350 in a check build; the result is x0 */
HL_REPLAY_UNIT(frame_replay, 0x820e2350ULL, "frame", native_frame, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (cnt.calls)
        hos_log("hl b2p18: frame: calls %lld native %lld (none %lld, probe %lld, segment %lld) declined %lld (fpcr %lld, value %lld)",
                (long long)cnt.calls, (long long)cnt.answered, (long long)cnt.n_none, (long long)cnt.n_probe, (long long)cnt.n_seg,
                (long long)(cnt.d_fpcr + cnt.d_value), (long long)cnt.d_fpcr, (long long)cnt.d_value);
}

static const char *chosen;
extern volatile int hl_gate_on_820e2350;
static void set_gates(void) { hl_gate_on_820e2350 = frame_on || hl_replay_wanted(&frame_replay); }

__attribute__((constructor)) static void hl_b2p18_switches(void) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_B2P18");
    if (chosen && !chosen[0]) chosen = NULL;
    frame_on = mode != 0 && chosen && listed(chosen, "frame");
    const char *o = getenv("HL_B2P18_FRAME");
    if (o && o[0]) frame_on = atoi(o) != 0 && mode != 0;
    set_gates();
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    probe_fn = hl_translated(PROBE_GUEST);
    seg_fn = hl_translated(SEG_GUEST);
    if (!supported || !probe_fn || !seg_fn) frame_on = 0;
    set_gates();
    hos_log("hl b2p18: frame %s%s", frame_on ? "native" : "off",
            supported ? "" : " (not the build the native engine's addresses are of)");
    atexit(report_at_exit);
    started = 1;
}

static int gate(Ctx *c) {
    if (!frame_on) return 0;
    if (started != 1) start();
    if (!frame_on) return 0;
    InterlockedIncrement64(&cnt.calls);
    const int done = native_frame(c, NULL);
    if (done) InterlockedIncrement64(&cnt.answered);
    report(0);
    return done;
}

/* placeholder hash, TO RETAKE: python -I nx2/hl_gates.py <gen> --hash 820e2350 (until then the lift leaves the function alone) */
HL_GATE(820e2350, "d1b1c5e204f23fbe/c580531071547246") {
    if (hl_replay_wanted(&frame_replay) && hl_replay_gate(&frame_replay, c)) return 1;
    return gate(c);
}
