// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) CLOTH2: the cloth integrate operator 0x8003d320(dt in s0, x0 the operator, x1 the step record, x2 the
   velocity array) as a native unit, and the write-log replay check that proves it. Notes: docs/native-engine/cloth-step.md.

   What the function is (our words): after four early outs (a zero step, a zero time scale, a missing simulation, the operator's
   mode bits) it reads a 3x4 transform of the simulation's owner twice (a table lookup in its object graph: a direct fast path when
   the owner's class has the expected accessor, a virtual call otherwise), builds a step record on its own stack, calls the
   general integrate routine 0x8003dac0 (translated here: 3,000 instructions, no unit yet), and then runs the per-particle loop:
   for each particle with a non-zero inverse mass a damped velocity update from two powf calls, the displacement of the
   particle over the step, and the drag term (hl/physics/Integrate.h). The mode with the "collide" bits 0x60 (a second
   routine, 0x80ab1820) and any virtual accessor are declined: the translation runs.

   HL_INTEGRATE=1        native (default off until the check passes; HL_MATH=0 turns it off too)
   HL_INTEGRATE_REPLAY=1 (a CHECK build: RX_STORE_LOG=1) the replay check of host/hl_replay.c on every call (=2 the control: the translation
                         twice); the same as HL_REPLAY=0x8003d320 (docs/native-engine/replay.md). Other native units answer 0 while it runs.
   HL_INTEGRATE_SAMPLE=n every n-th call runs translated and timed (matched ticks a call in one run); HL_MATH_TIME=1 times the native calls
   Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_integrate.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

static int on, replay_legacy, time_on, sample_n;
static A64Fn t_self, t_dac0, t_powf;
static volatile LONG started;
static _Thread_local int bypass;

/* counters */
static volatile LONG64 n_calls, n_native, n_noop, n_exit, n_slow_powf, n_loop_calls, n_particles;
static volatile LONG64 d_fpcr, d_mode, d_virtual, d_value, d_unsupported;
static volatile LONG64 t_n[2], t_ticks[2]; /* [native, translated sample] */
static volatile LONG64 last_report;
static void report(int force);
static void report_at_exit(void) { report(1); }

static float f32(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static uint32_t u32(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static float ldf(uint64_t a) { float f; memcpy(&f, GP(a), 4); return f; }
static int plain(uint32_t b) { const uint32_t e = b & 0x7f800000u; return e != 0x7f800000u && (e != 0 || !(b & 0x7fffffu)); }
static int plainf(float f) { return plain(u32(f)); }
static uint16_t g16(uint64_t a) { return *(uint16_t *)GP(a); }
static uint8_t g8(uint64_t a) { return *(uint8_t *)GP(a); }


/* a store of the native: logged while it is replayed (hl_replay_store) */
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

typedef struct { Ctx *c; uint64_t sp1; } Slow;
static float slow_powf(void *u, float x, float y) {
    Slow *s = (Slow *)u;
    Ctx *c = s->c;
    Ctx keep = *c;
    uint32_t xb = u32(x), yb = u32(y);
    memset(c->vreg[0], 0, 16);
    memset(c->vreg[1], 0, 16);
    memcpy(c->vreg[0], &xb, 4);
    memcpy(c->vreg[1], &yb, 4);
    c->x[31] = s->sp1;
    t_powf(c);
    uint32_t rb;
    memcpy(&rb, c->vreg[0], 4);
    const uint64_t fps = c->fpsr;
    *c = keep;
    c->fpsr = fps;
    return f32(rb);
}
static void loop_store(void *u, uint8_t *dst, const uint8_t *src16) {
    (void)u;
    gstore((uint64_t)(dst - (uint8_t *)GP(0)), src16, 16);
}

static void zero_upper_d8_d15(Ctx *c) {
    for (int i = 8; i < 16; i++) memset((char *)c->vreg[i] + 8, 0, 8);
}

/* the native call: 0 declined (nothing written, c untouched), 1 answered */
static int native(Ctx *c) {
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&d_fpcr); return 0; }
    const int fz = (c->fpcr & FPCR_FZ) != 0;
    uint32_t dtb;
    memcpy(&dtb, c->vreg[0], 4);
    float dt = f32(dtb);
    if (fz && !(dtb & 0x7f800000u)) dt = 0.0f;
    if (dt == 0.0f) { InterlockedIncrement64(&n_noop); return 1; }   /* the guest returns before its prologue */
    const uint64_t x0 = c->x[0], x1 = c->x[1], x2 = c->x[2];
    const uint64_t x11 = G64(x1 + 0x18);
    float ts = ldf(x11 + 0x150);
    if (fz && !(u32(ts) & 0x7f800000u)) ts = 0.0f;
    if (ts == 0.0f) goto leave;
    const uint64_t x20 = G64(x0 + 0x20), x12 = G64(x20 + 0x50);
    if (!x12) goto leave;
    const unsigned w9 = g16(x20 + 0x18), w21 = w9 & 0x60;
    if (!(w9 & 1) && w21 != 0x60) goto leave;
    if (!(w9 & 1) || w21 == 0x60) { InterlockedIncrement64(&d_mode); return 0; }
    if (!plainf(dt) || !plainf(ts)) { InterlockedIncrement64(&d_value); return 0; }
    const float inv_dt = 1.0f / dt, inv_ts = 1.0f / ts, ydt = dt * 60.0f;
    if (!plainf(inv_dt) || !plainf(inv_ts) || !plainf(ydt) || !(u32(inv_dt) & 0x7f800000u) || !(u32(inv_ts) & 0x7f800000u)) { InterlockedIncrement64(&d_value); return 0; }

    /* the first transform: three columns of four floats (the translation in lane 3) */
    float M[12];
    const uint64_t x14 = G64(x20 + 0x10);
    uint64_t vec22 = 0;
    int subtract = 0;
    if (!x14) {
        memcpy(M, GP(0x83f04fc4ULL), 48);
    } else {
        const uint64_t x15 = G64(x14 + 0x58), x13 = x15 ? G64(x15 + 0x28) : 0;
        if (!x15 || !x13) {
            memcpy(M, GP(0x83e40760ULL), 16);
            memcpy(M + 4, GP(0x83e414a0ULL), 16);
            memcpy(M + 8, GP(0x83e40ba0ULL), 16);
        } else {
            const uint64_t ent = G64(x15 + 0x20), arr = G64(x15 + 0x10);
            unsigned w12 = G32(ent + 0x30);
            if (w12 >= G32(arr)) w12 = 0;
            const uint64_t rec12 = G64(G64(arr + 8) + (uint64_t)w12 * 16 + 8);
            vec22 = (g8(x14 + 0x4a) & 0x10) ? 0x83f04f90ULL : x14 + 0x128;
            const uint32_t w = G32(rec12 + 0x68);
            if (w >= 0xffff0000u || (w & 0xffffu) == 0xffffu) { InterlockedIncrement64(&d_virtual); return 0; }
            const uint64_t obj = G64(G64(G64(x13 + 0x28) + (uint64_t)(int64_t)(int16_t)w * 8));
            if (G64(G64(obj) + 0x78) != 0x803a1360ULL) { InterlockedIncrement64(&d_virtual); return 0; }
            const uint64_t tr = G64(G64(obj + 0xf8) + 0x20) + ((uint64_t)(int64_t)((int32_t)w >> 16) << 6);
            float q[16];
            memcpy(q, GP(tr), 64);   /* rows q1 (0..3), q2 (4..7), q3 (8..11), q0 (12..15) */
            for (int k = 0; k < 3; k++) {
                M[4 * k + 0] = q[k];
                M[4 * k + 1] = q[4 + k];
                M[4 * k + 2] = q[8 + k];
                M[4 * k + 3] = q[12 + k];
            }
            if (g8(obj + 0x2fd) & 1) {
                const float add[3] = {ldf(obj + 0x2d0), ldf(obj + 0x2d4), ldf(obj + 0x2d8)};
                for (int k = 0; k < 3; k++) {
                    const float a = M[4 * k + 3], r = a + add[k];
                    if (!plainf(a) || !plainf(add[k]) || !plainf(r)) { InterlockedIncrement64(&d_value); return 0; }
                    M[4 * k + 3] = r;
                }
            }
            subtract = 1;
        }
    }
    if (subtract) {
        for (int k = 0; k < 3; k++) {
            const float a = M[4 * k + 3], b = ldf(vec22 + 4 * k), r = a - b;
            if (!plainf(a) || !plainf(b) || !plainf(r)) { InterlockedIncrement64(&d_value); return 0; }
            M[4 * k + 3] = r;
        }
    }
    /* the second transform (the guest's frame slot for it is overwritten by the record below; only its virtual paths matter) */
    const uint64_t x11b = G64(x20 + 0x10);
    if (x11b) {
        const uint64_t x13b = G64(x11b + 0x58), x11c = x13b ? G64(x13b + 0x28) : 0;
        if (x13b && x11c) {
            const uint64_t ent = G64(x13b + 0x20), arr = G64(x13b + 0x10);
            const unsigned w14 = G32(ent + 0x30);
            unsigned w12 = G32(ent + 0x34);
            const unsigned i1 = w14 < G32(arr) ? w14 : 0;
            const uint64_t elt = G64(arr + 8) + (uint64_t)i1 * 16;
            if (w12 >= G32(elt)) w12 = 0;
            const uint32_t w = G32(G64(elt + 8) + (uint64_t)w12 * 0xa8 + 0x68);
            if (w >= 0xffff0000u || (w & 0xffffu) == 0xffffu) { InterlockedIncrement64(&d_virtual); return 0; }
            const uint64_t obj = G64(G64(G64(x11c + 0x28) + (uint64_t)(int64_t)(int16_t)w * 8));
            if (G64(G64(obj) + 0x78) != 0x803a1360ULL) { InterlockedIncrement64(&d_virtual); return 0; }
            if (g8(obj + 0x2fd) & 1) {
                const uint64_t tr = G64(G64(obj + 0xf8) + 0x20) + ((uint64_t)(int64_t)((int32_t)w >> 16) << 6);
                const float q0x = ldf(tr + 0x30), q0y = ldf(tr + 0x34), a = ldf(obj + 0x2d0), b = ldf(obj + 0x2d4);
                if (!plainf(q0x) || !plainf(q0y) || !plainf(a) || !plainf(b) || !plainf(q0x + a) || !plainf(q0y + b)) { InterlockedIncrement64(&d_value); return 0; }
            }
        }
    }
    uint64_t gv = 0x83f04f90ULL;
    if (x11b) gv = (g8(x11b + 0x4a) & 0x10) ? G64(0x84c9ddc0ULL) : x11b + 0x128;
    const float gx = ldf(gv), gy = ldf(gv + 4), gz = ldf(gv + 8);
    float rec_t[3];
    {
        const float g3[3] = {gx, gy, gz};
        for (int k = 0; k < 3; k++) {
            rec_t[k] = g3[k] + M[4 * k + 3];
            if (!plainf(g3[k]) || !plainf(M[4 * k + 3]) || !plainf(rec_t[k])) { InterlockedIncrement64(&d_value); return 0; }
        }
    }
    const int32_t n = (int32_t)G32(x1 + 0x28);
    const uint64_t weights = G64(x11 + 0x40), pos = G64(x1 + 0x20), prev = G64(x1 + 0x30);

    /* ---- committed: the first live store of the guest ---- */
    const uint64_t sp0 = c->x[31], sp1 = sp0 - 0x190;
    uint8_t fr[0x60 + 0x40];   /* bytes sp1+0x20 .. sp1+0xc0: the guest's step records, written below the live stack */
    memset(fr, 0, sizeof fr);
    uint8_t *R = fr - 0x20;    /* R[o] is the byte at sp1 + o */
    memcpy(R + 0x60, &M[0], 16);
    memcpy(R + 0x70, &M[4], 16);
    memcpy(R + 0x80, &M[8], 12);
    memcpy(R + 0x6c, &rec_t[0], 4);
    memcpy(R + 0x7c, &rec_t[1], 4);
    memcpy(R + 0x8c, &rec_t[2], 4);
    const uint64_t cap = sp1 + 0x90;
    const uint64_t v1 = 0x84c70d80ULL, v2 = 0x84c70da8ULL;
    memcpy(R + 0x40, &v1, 8); memcpy(R + 0x48, &cap, 8);
    memcpy(R + 0x20, &v2, 8); memcpy(R + 0x28, &cap, 8);
    memcpy(R + 0x90, &weights, 8); memcpy(R + 0x98, &pos, 8); memcpy(R + 0xa0, &x2, 8); memcpy(R + 0xa8, &x20, 8);
    memcpy(R + 0xb0, &gx, 4); memcpy(R + 0xb4, &gy, 4); memcpy(R + 0xb8, &gz, 4); memcpy(R + 0xbc, &inv_ts, 4);
    R[0xc0] = 0;
    memcpy(GP(sp1 + 0x20), fr, sizeof fr);   /* (the guest stack is not marked, and below the entry sp it is dead data) */
    const int32_t n32 = n;
    gstore(x12 + 0xb8, &n32, 4);
    {
        const Ctx keep = *c;
        c->x[0] = G64(x20 + 0x50);
        c->x[1] = sp1 + 0x60;
        c->x[2] = sp1 + 0x40;
        c->x[3] = sp1 + 0x20;
        c->x[29] = sp1 + 0x140;
        c->x[31] = sp1;
        memset(c->vreg[0], 0, 16);
        memcpy(c->vreg[0], &dtb, 4);
        t_dac0(c);
        const uint64_t fps = c->fpsr;
        *c = keep;
        c->fpsr = fps;
    }
    if (n >= 1) {
        Slow slow = {c, sp1};
        hl_integrate_args la;
        memset(&la, 0, sizeof la);
        la.n = (uint32_t)n;
        la.weights = (const uint8_t *)GP(weights);
        la.pos = (const uint8_t *)GP(pos);
        la.prev = (const uint8_t *)GP(prev);
        la.vel = (uint8_t *)GP(x2);
        la.sim = (const uint8_t *)GP(x20);
        la.gx = gx, la.gy = gy, la.gz = gz, la.dt = dt, la.inv_dt = inv_dt, la.ydt = ydt;
        la.fz = fz;
        la.lt = (const uint8_t *)GP(0x85c7f808ULL);
        la.et = (const uint8_t *)GP(0x85c80a10ULL);
        la.powf_slow = slow_powf;
        la.user = &slow;
        la.store = loop_store;
        const uint32_t s = hl_integrate_loop(&la);
        InterlockedAdd64(&n_slow_powf, s);
        InterlockedAdd64(&n_particles, n);
        c->fpsr |= FPSR_IXC;
    }
leave:
    zero_upper_d8_d15(c);
    return 1;
}

/* ---- the replay check: host/hl_replay.c. x0, x1, x2 and dt are the inputs; the function returns nothing (no result register is compared) ---- */
static int replay_native(Ctx *c, void *user) { (void)user; return t_dac0 && t_powf ? native(c) : 0; }
static void replay_describe(const Ctx *c0, char *buf, size_t n, void *user) {
    (void)user;
    uint32_t dtb;
    memcpy(&dtb, c0->vreg[0], 4);
    const uint64_t x20 = G64(c0->x[0] + 0x20);
    snprintf(buf, n, "dt %08x n %d flags %#x", dtb, (int)G32(c0->x[1] + 0x28), g16(x20 + 0x18));
}
HL_REPLAY_UNIT(replay_unit, 0x8003d320ULL, "integrate", replay_native, NULL, 0, 0, 0, replay_describe)

static void report(int force) {
    const int64_t now = hos_now_ns(), was = last_report;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last_report, now, was) != was)) return;
    if (!n_calls) return;
    hos_log("hl integrate: calls %lld native %lld (no-op %lld) declined: fpcr %lld mode %lld virtual %lld value %lld; particles %lld slow powf %lld",
            (long long)n_calls, (long long)n_native, (long long)n_noop, (long long)d_fpcr, (long long)d_mode, (long long)d_virtual, (long long)d_value,
            (long long)n_particles, (long long)n_slow_powf);
    if (t_n[0] || t_n[1])
        hos_log("hl integrate time: native %lld calls, %.0f ticks a call; translated (sampled) %lld calls, %.0f ticks a call", (long long)t_n[0],
                t_n[0] ? (double)t_ticks[0] / t_n[0] : 0.0, (long long)t_n[1], t_n[1] ? (double)t_ticks[1] / t_n[1] : 0.0);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    t_self = hl_translated(0x8003d320ULL);
    t_dac0 = hl_translated(0x8003dac0ULL);
    t_powf = hl_translated(0x85751000ULL);
    if (!hl_supported_build() || !t_self || !t_dac0 || !t_powf) on = time_on = 0;
    hos_log("hl integrate: %s", hl_replay_wanted(&replay_unit) ? "replay check (host/hl_replay.c)" : on ? "native" : "off");
    if (on) atexit(report_at_exit);
    started = 1;
}

int hl_integrate_on(void) {
    const char *a = getenv("HL_INTEGRATE"), *r = getenv("HL_INTEGRATE_REPLAY"), *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    (void)r;
    return (a && atoi(a) == 1 && mode != 0) || hl_replay_wanted(&replay_unit);
}

__attribute__((constructor)) static void hl_integrate_switches(void) {
    const char *a = getenv("HL_INTEGRATE"), *r = getenv("HL_INTEGRATE_REPLAY"), *t = getenv("HL_MATH_TIME"), *s = getenv("HL_INTEGRATE_SAMPLE"), *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    on = a && atoi(a) == 1 && mode != 0;
    replay_legacy = r ? atoi(r) : 0;
    if (replay_legacy > 0 && replay_legacy <= 2) hl_replay_enable(&replay_unit, replay_legacy == 2);
    time_on = t && atoi(t) == 1;
    sample_n = s ? atoi(s) : 0;
}

/* the gate of 0x8003d320 (hl_math.c's HL_GATE calls it first): 1 when answered */
int hl_integrate_gate(Ctx *c) {
    if (bypass || !(on || hl_replay_wanted(&replay_unit))) return 0;
    if (started != 1) start();
    if (!(on || hl_replay_wanted(&replay_unit))) return 0;
    InterlockedIncrement64(&n_calls);
    int done = 0;
    if (hl_replay_wanted(&replay_unit) && hl_replay_gate(&replay_unit, c)) { InterlockedIncrement64(&n_native); report(0); return 1; }
    if (!on) return 0;   /* (the replay alone: a call it did not take runs translated) */
    static volatile LONG64 cnt;
    const int sampled = sample_n > 0 && InterlockedIncrement64(&cnt) % sample_n == 0;
    const int timed = time_on || sample_n > 0;
    const uint64_t t0 = timed ? __builtin_ia32_rdtsc() : 0;
    int side = 0;
    if (sampled) {
        bypass = 1;
        t_self(c);
        bypass = 0;
        done = 1;
        side = 1;
    } else {
        done = native(c);
        if (done) InterlockedIncrement64(&n_native);
    }
    if (timed && done) {
        const uint64_t t1 = __builtin_ia32_rdtsc();
        InterlockedIncrement64(&t_n[side]);
        InterlockedAdd64(&t_ticks[side], (LONG64)(t1 - t0));
    }
    report(0);
    return done;
}
