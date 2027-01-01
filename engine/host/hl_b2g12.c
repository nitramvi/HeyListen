// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g12: hot game functions answered natively, one unit each, in this file (its own switches
   and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-g12.md.

   Units:
     rot   0x814f6c60  the angular-step integrator (hl/math/RotStep.h): one 0x50-byte entry advanced by a step; a damped call runs the game's
                       powf three times (kept translated, called back)
     wrap  0x814efe40  the animation curve's time wrap (hl/math/AnimCurve.h); the segment locator the game keeps in a table stays translated
     eval  0x814efd20  the curve's evaluation: wrap, then by type a table function (kept translated) or the inline linear interpolation

   HL_B2G12=rot,wrap   the units named (a list, or "all") native; HL_B2G12_ROT / _WRAP / _EVAL = 0|1 the one unit off / on
   HL_MATH=0           nothing native (hl_math.c's switch, read here too)
   Off by default (the hashes are placeholders, TO RETAKE from the integrator's one check build). The write-log replay check of the generic
   module (hl_replay.c): HL_REPLAY=0x814f6c60,0x814efe40,0x814efd20 (or all) in a check build; every store goes through hl_replay_store.
   A call is declined (the translated function runs, nothing written, c as at the entry) for an FPCR with a bit but FZ set, overlapping
   ranges, or any value outside the exact rules. Counters every 10 s and at exit (per-thread tallies: no atomic on the call path). */
#include "hl_host.h"
#include "hl/c/hl_b2g12.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { ROT, WRAP, EVAL, B2G12_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    volatile int on;
} B2Unit;

static B2Unit units[B2G12_UNITS] = {
    [ROT] = {.name = "rot", .env = "HL_B2G12_ROT", .guest = 0x814f6c60ULL},
    [WRAP] = {.name = "wrap", .env = "HL_B2G12_WRAP", .guest = 0x814efe40ULL},
    [EVAL] = {.name = "eval", .env = "HL_B2G12_EVAL", .guest = 0x814efd20ULL},
};

/* the counters: one tally a thread (pushed on a list at its first call), summed by the report */
typedef struct Tally {
    struct Tally *next;
    uint64_t calls[B2G12_UNITS], answered[B2G12_UNITS], d_fpcr[B2G12_UNITS], d_overlap[B2G12_UNITS], d_value[B2G12_UNITS];
} Tally;
static Tally *volatile tally_head;
static _Thread_local Tally *my_tally;
static Tally *tally(void) {
    Tally *t = my_tally;
    if (t) return t;
    t = (Tally *)calloc(1, sizeof *t);
    if (!t) abort();
    for (;;) {
        Tally *h = tally_head;
        t->next = h;
        if (InterlockedCompareExchangePointer((PVOID volatile *)&tally_head, t, h) == h) break;
    }
    my_tally = t;
    return t;
}

static A64Fn t_powf;   /* the game's powf (0x85751000), kept translated */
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
static uint64_t rd64(uint64_t a) { uint64_t v; memcpy(&v, GP(a), 8); return v; }
static uint16_t rd16(uint64_t a) { uint16_t v; memcpy(&v, GP(a), 2); return v; }
static float f32of(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static int overlap(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }
static void set_s0(Ctx *c, float s) {   /* a scalar write: the upper lanes of v0 are zero */
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &s, 4);
}
static void zero_upper_d8(Ctx *c) { memset((char *)c->vreg[8] + 8, 0, 8); }

/* the arguments a decline after a callback must give back to the translated function: x0-x3, v0, the stack pointer, FPSR (the callee
   clobbers scratch registers only; what it leaves in d8-d15's upper halves the translation does again) */
typedef struct { uint64_t x[4], sp, fpsr; uint8_t v0[16]; } Entry;
static void entry_save(Entry *e, const Ctx *c) {
    memcpy(e->x, c->x, sizeof e->x);
    e->sp = c->x[31];
    e->fpsr = c->fpsr;
    memcpy(e->v0, c->vreg[0], 16);
}
static void entry_restore(const Entry *e, Ctx *c) {
    memcpy(c->x, e->x, sizeof e->x);
    c->x[31] = e->sp;
    c->fpsr = e->fpsr;
    memcpy(c->vreg[0], e->v0, 16);
}

/* a call back into a table function of the game: fn = *(*(global) + off), called as fn(obj, state, s0 = s) on a stack frame the translation
   itself would have had (below the entry stack pointer). Returns the callee's s0. */
static float call_table(Ctx *c, uint64_t global, uint32_t off, uint64_t obj, uint64_t state, float s, uint64_t sp, uint64_t sp0) {
    const uint64_t fn = rd64(rd64(global) + off);
    c->x[0] = obj;
    c->x[1] = state;
    set_s0(c, s);
    c->x[31] = sp;
    a64_icall(c, fn);
    c->x[31] = sp0;
    float r;
    memcpy(&r, c->vreg[0], 4);
    return r;
}

/* ---- rot: 0x814f6c60(x0 owner (byte at +0xc, bit 0: damped), x1 array of 0x50-byte entries, x2 parameter record, w3 entry index, s0 step) ----
   Result s0 = the float stored at entry +0x44 (an FADD: the upper lanes zero). Memory: the whole entry [x1 + w3 * 0x50, + 0x48). The guest's
   frame (sp - 0x50 .. sp) is dead data; the three powf calls run on it. The game's globals read: the table's pointer (0x84cb4dc8, 256 entries
   of 16 bytes) and, for a small |entry +0x44|, a 16-byte vector at 0x83e416e0 (read from the guest at each call, nothing of the game is here). */
typedef struct { Ctx *c; uint64_t sp1; } Slow;
static float slow_powf(void *u, float x, float y) {
    Slow *s = (Slow *)u;
    Ctx *c = s->c;
    uint32_t xb, yb, rb;
    memcpy(&xb, &x, 4);
    memcpy(&yb, &y, 4);
    memset(c->vreg[0], 0, 16);
    memset(c->vreg[1], 0, 16);
    memcpy(c->vreg[0], &xb, 4);
    memcpy(c->vreg[1], &yb, 4);
    c->x[31] = s->sp1;
    t_powf(c);
    memcpy(&rb, c->vreg[0], 4);
    return f32of(rb);
}

static int native_rot(Ctx *c, Tally *t) {
    if (c->fpcr & ~FPCR_FZ) { t->d_fpcr[ROT]++; return 0; }
    const uint64_t x0 = c->x[0], x1 = c->x[1], x2 = c->x[2], sp0 = c->x[31];
    const uint64_t rec = x1 + (uint64_t)((int64_t)(int32_t)c->x[3] * 0x50);
    const uint64_t tbl = rd64(0x84cb4dc8ULL), ident = 0x83e416e0ULL;
    if (overlap(rec, 0x48, x2, 0x2c) || overlap(rec, 0x48, x0 + 0xc, 1) || overlap(rec, 0x48, tbl, 0x1000) || overlap(rec, 0x48, ident, 16)) {
        t->d_overlap[ROT]++;
        return 0;
    }
    uint32_t dtb;
    memcpy(&dtb, c->vreg[0], 4);
    const int damped = *(const uint8_t *)GP(x0 + 0xc) & 1;
    Entry e;
    entry_save(&e, c);
    Slow slow = {c, sp0 - 0x50};
    hl_b2g12_rot_args a;
    memset(&a, 0, sizeof a);
    a.rec = (const uint8_t *)GP(rec);
    a.p = (const uint8_t *)GP(x2);
    a.tbl = (const uint8_t *)GP(tbl);
    a.ident = (const uint8_t *)GP(ident);
    a.damped = damped;
    a.dt = f32of(dtb);
    a.fz = (c->fpcr & FPCR_FZ) != 0;
    a.user = &slow;
    a.powf = slow_powf;
    hl_b2g12_rot_out o;
    if (hl_b2g12_rot_step(&a, &o)) {
        if (damped) entry_restore(&e, c);   /* (the callbacks clobbered scratch registers: the translation runs on the entry's) */
        t->d_value[ROT]++;
        return 0;
    }
    if (damped) c->x[31] = sp0;
    uint8_t buf[0x48];
    memcpy(buf, o.v00, 16);
    memcpy(buf + 0x10, o.v10, 16);
    memcpy(buf + 0x20, o.v20, 16);
    memcpy(buf + 0x30, o.v30, 16);
    memcpy(buf + 0x40, &o.w40, 4);
    memcpy(buf + 0x44, &o.s44, 4);
    gstore(rec, buf, 0x48);
    set_s0(c, o.s44);
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* ---- wrap: 0x814efe40(x0 curve object, x1 pointer to the running offset (a float), x2 segment state, s0 time) ----
   Result s0. Memory: the offset (looping-with-offset modes), the state's word at +8, floats at +0 / +4 and byte at +0x1c (a uniform curve's
   new segment). Otherwise, outside the cached segment, the table function (the global at 0x84cb4db0 points at the table; entry
   bit 10 * 0x30 + (bits 0-1) * 16) is called as fn(object, state) with s0 = the time; its stores are the translation's. The function's
   tail saves d8 (the time) and restores it: d8's upper half is zero afterwards. */
static int native_wrap(Ctx *c, Tally *t) {
    if (c->fpcr & ~FPCR_FZ) { t->d_fpcr[WRAP]++; return 0; }
    const uint64_t x0 = c->x[0], x1 = c->x[1], x2 = c->x[2], sp0 = c->x[31];
    if (overlap(x0, 0x30, x2, 0x20) || overlap(x1, 4, x0, 0x30) || overlap(x1, 4, x2, 0x20)) { t->d_overlap[WRAP]++; return 0; }
    uint32_t tb;
    memcpy(&tb, c->vreg[0], 4);
    float acc = f32of(0x7fc00000u);   /* (read by the offset-looping modes only: a NaN makes those decline when the pointer is no memory) */
    if (hl_game_ok(x1, 4)) memcpy(&acc, GP(x1), 4);
    hl_b2g12_wrap_in in = {(const uint8_t *)GP(x0), (const uint8_t *)GP(x2), acc, f32of(tb), (c->fpcr & FPCR_FZ) != 0};
    hl_b2g12_wrap_out o;
    if (hl_b2g12_curve_wrap(&in, &o)) { t->d_value[WRAP]++; return 0; }
    if (o.store_acc) gstore(x1, &o.acc_out, 4);
    if (o.action == HL_B2G12_SET_SEGMENT) {
        const float seg[2] = {o.seg_lo, o.seg_hi};
        const uint8_t zero = 0;
        gstore(x2 + 8, &o.seg_idx, 4);
        gstore(x2 + 0x1c, &zero, 1);
        gstore(x2, seg, 8);
    }
    if (o.s_written) set_s0(c, o.s);
    if (o.action == HL_B2G12_CALL) {
        call_table(c, 0x84cb4db0ULL, o.tbl_off, x0, x2, o.s, sp0 - 0x20, sp0);
        set_s0(c, o.s);
        zero_upper_d8(c);
    }
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* ---- eval: 0x814efd20(x0 curve object, x1 segment state, s0 time) ----
   Result s0 = the curve's value + the running offset the wrap stage accumulated (a local float of the guest's frame: not stored here).
   Type (bits 4-7 of the object's word at +0x10): 0, 1, 3 call a table function after the wrap (globals 0x84cb4da8, 0x84cb4d98, 0x84cb4da0;
   entry bits 2-3 * 16), 2 is inline (hl/math/AnimCurve.h curve_inline), others end in the game's trap (declined). Once a callback has run
   nothing can be declined: the last add is Arm's exact FADD (hl_b2g12_fadd32). The object's word is taken as at the entry (a table
   function does not write the object's word at +0x10: the replay check would show it). */
static int native_eval(Ctx *c, Tally *t) {
    if (c->fpcr & ~FPCR_FZ) { t->d_fpcr[EVAL]++; return 0; }
    const uint64_t x0 = c->x[0], x1 = c->x[1], sp0 = c->x[31];
    if (overlap(x0, 0x30, x1, 0x20)) { t->d_overlap[EVAL]++; return 0; }
    const uint16_t flags = rd16(x0 + 0x10);
    const unsigned type = (flags >> 4) & 15u, k = (flags >> 2) & 3u;
    if (type > 3) { t->d_value[EVAL]++; return 0; }
    const int fz = (c->fpcr & FPCR_FZ) != 0;
    uint32_t tb;
    memcpy(&tb, c->vreg[0], 4);
    hl_b2g12_wrap_in in = {(const uint8_t *)GP(x0), (const uint8_t *)GP(x1), 0.0f, f32of(tb), fz};
    hl_b2g12_wrap_out w;
    if (hl_b2g12_curve_wrap(&in, &w)) { t->d_value[EVAL]++; return 0; }
    const float acc = w.store_acc ? w.acc_out : 0.0f;
    if (type == 2) {
        hl_b2g12_inline_in ii = {(const uint8_t *)GP(x0), (const uint8_t *)GP(x1), (const uint8_t *)GP(rd64(x0 + 8)),
                                 w.action == HL_B2G12_SET_SEGMENT, w.seg_idx, w.seg_lo, w.seg_hi, w.s, acc, fz};
        hl_b2g12_inline_out io;
        if (hl_b2g12_curve_inline(&ii, &io)) { t->d_value[EVAL]++; return 0; }
        if (w.action == HL_B2G12_SET_SEGMENT) {
            const float seg[2] = {w.seg_lo, w.seg_hi};
            gstore(x1 + 8, &w.seg_idx, 4);
            gstore(x1, seg, 8);
        }
        if (w.action == HL_B2G12_SET_SEGMENT || io.d1c) {
            const uint8_t b = io.d1c ? io.b1c : 0;
            gstore(x1 + 0x1c, &b, 1);
        }
        if (io.d3) gstore(x1 + 0xc, &io.st3, 4);
        if (io.d4) gstore(x1 + 0x10, &io.st4, 4);
        set_s0(c, io.result);
        c->fpsr |= FPSR_IXC;
        return 1;
    }
    /* types 0, 1, 3: no decline from here */
    float s = w.s;
    if (w.action == HL_B2G12_CALL) {
        call_table(c, 0x84cb4db0ULL, w.tbl_off, x0, x1, s, sp0 - 0x50, sp0);
        zero_upper_d8(c);
    }
    if (w.s_written || w.action == HL_B2G12_CALL) set_s0(c, s);   /* (else s0 is the argument itself, as the guest's) */
    const uint64_t global = type == 0 ? 0x84cb4da8ULL : type == 1 ? 0x84cb4d98ULL : 0x84cb4da0ULL;
    const float r = call_table(c, global, k * 16, x0, x1, s, sp0 - 0x30, sp0);
    uint32_t fl = 0, rb, ab;
    memcpy(&rb, &r, 4);
    memcpy(&ab, &acc, 4);
    const uint32_t res = hl_b2g12_fadd32(rb, ab, fz, &fl);
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &res, 4);
    c->fpsr |= fl | FPSR_IXC;
    return 1;
}

/* the replay checks (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x814f6c60 / 0x814efe40 / 0x814efd20 in a check build. All
   three return a float in v0 (compared in all 128 bits); no x result */
static int rot_fn(Ctx *c, void *u) { (void)u; return native_rot(c, tally()); }
static int wrap_fn(Ctx *c, void *u) { (void)u; return native_wrap(c, tally()); }
static int eval_fn(Ctx *c, void *u) { (void)u; return native_eval(c, tally()); }
HL_REPLAY_UNIT(rot_replay, 0x814f6c60ULL, "rot", rot_fn, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(wrap_replay, 0x814efe40ULL, "wrap", wrap_fn, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(eval_replay, 0x814efd20ULL, "eval", eval_fn, NULL, 0, HLR_V0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    uint64_t sum[5][B2G12_UNITS];
    memset(sum, 0, sizeof sum);
    for (Tally *t = tally_head; t; t = t->next)
        for (int i = 0; i < B2G12_UNITS; i++) {
            sum[0][i] += t->calls[i];
            sum[1][i] += t->answered[i];
            sum[2][i] += t->d_fpcr[i];
            sum[3][i] += t->d_overlap[i];
            sum[4][i] += t->d_value[i];
        }
    for (int i = 0; i < B2G12_UNITS; i++)
        if (sum[0][i])
            hos_log("hl b2g12: %s: calls %llu native %llu declined %llu (fpcr %llu, overlap %llu, value %llu)", units[i].name, (unsigned long long)sum[0][i],
                    (unsigned long long)sum[1][i], (unsigned long long)(sum[2][i] + sum[3][i] + sum[4][i]), (unsigned long long)sum[2][i],
                    (unsigned long long)sum[3][i], (unsigned long long)sum[4][i]);
}

static int run(int ui, int (*fn)(Ctx *, Tally *), Ctx *c) {
    if (!units[ui].on) return 0;
    if (started != 1) start();
    if (!units[ui].on) return 0;
    Tally *t = tally();
    const uint64_t n = ++t->calls[ui];
    const int done = fn(c, t);
    t->answered[ui] += (uint64_t)done;
    if (!(n & 0x3fff)) report(0);
    return done;
}

/* the gates (placeholder hashes, TO RETAKE: python -I nx2/hl_gates.py <gen> --hash <addr>; the placeholders are hex so that they parse and never match) */
HL_GATE(814f6c60, "97ef6d72b3b1d3f5/fb61b7491ef6c84f") {
    if (hl_replay_wanted(&rot_replay) && hl_replay_gate(&rot_replay, c)) return 1;
    return run(ROT, native_rot, c);
}
HL_GATE(814efe40, "02e11b2ead39bc94/1e3453475daa140d") {
    if (hl_replay_wanted(&wrap_replay) && hl_replay_gate(&wrap_replay, c)) return 1;
    return run(WRAP, native_wrap, c);
}
HL_GATE(814efd20, "7c5558615d5f7a45/da7e961392a30c44") {
    if (hl_replay_wanted(&eval_replay) && hl_replay_gate(&eval_replay, c)) return 1;
    return run(EVAL, native_eval, c);
}

static void raise_gates(void) {
    hl_gate_on_814f6c60 = units[ROT].on || hl_replay_wanted(&rot_replay);
    hl_gate_on_814efe40 = units[WRAP].on || hl_replay_wanted(&wrap_replay);
    hl_gate_on_814efd20 = units[EVAL].on || hl_replay_wanted(&eval_replay);
}

__attribute__((constructor)) static void hl_b2g12_switches(void) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2G12");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2G12_UNITS; i++) {
        B2Unit *u = &units[i];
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
    t_powf = hl_translated(0x85751000ULL);
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2g12:");
    for (int i = 0; i < B2G12_UNITS; i++) {
        B2Unit *u = &units[i];
        if (!supported || !hl_translated(u->guest)) u->on = 0;
        if (i == ROT && !t_powf) u->on = 0;
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}
