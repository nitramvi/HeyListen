// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P12 (TRIAGE1): two hot game functions answered natively, one unit each, in this file
   (own switches and counters). Notes: docs/native-engine/b2-p12.md.

   Units:
     span  0x814ee4a0  the key of a span step: the key folded into [lo, hi] by the record's modes, the table function it selects called
                       back (translated), its result r * scale + addend (result s0). Flags bit 14: the game's eval (0x814efd20) is called
                       back in the tail position, translated.
     rotq  0x814f7080  the rotation step of an entry (two rows from a quaternion or three table angles, the step added, then plain or
                       damped vectors and the flag words); the damped path calls the game's powf three times (translated).

   HL_B2P12=span,rotq|all    the units named native;  HL_B2P12_SPAN=0|1, HL_B2P12_ROT=0|1  one unit off / on
   HL_MATH=0                 nothing native (hl_math.c's switch, read here too)
   Off by default; the gate hashes are placeholders, TO RETAKE by the integrator from the one check build's lift. The replay check of the
   generic module: HL_REPLAY=0x814ee4a0,0x814f7080 (or all) in a RX_STORE_LOG=1 build.
   A call is declined (the translated function runs; the guest's registers as at entry, nothing stored) for an FPCR with a bit but FZ
   set, a guest read outside the guest, an entry that overlaps what the function reads (the guest re-reads them), or a value outside the
   exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p12.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

enum { U_SPAN, U_ROT, B2P12_UNITS };

typedef struct {
    const char *name, *env;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_overlap, d_value, d_after;
} P12Unit;

static P12Unit units[B2P12_UNITS] = {
    [U_SPAN] = {.name = "span", .env = "HL_B2P12_SPAN"},
    [U_ROT] = {.name = "rotq", .env = "HL_B2P12_ROT"},
};
static volatile LONG started;
static A64Fn t_powf;   /* the game's powf (0x85751000), kept translated */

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

/* guest reads that decline instead of faulting: 0 when the range is not guest memory */
static int rd(uint64_t a, void *p, uint64_t n) { return hl_game_read(a, p, n); }
static int rd64(uint64_t a, uint64_t *v) { return rd(a, v, 8); }

static int overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

static float f32of(uint32_t b) {
    float f;
    memcpy(&f, &b, 4);
    return f;
}
static void set_s0(Ctx *c, float s) { /* a scalar write: the upper lanes of v0 are zero */
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &s, 4);
}

/* what a decline after a callback must give back to the translated function: x0-x3, v0, the stack pointer, FPSR */
typedef struct {
    uint64_t x[4], sp, fpsr;
    uint8_t v0[16];
} Entry;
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

/* ---- span: 0x814ee4a0 (x0 record: u16 flags +0x10, lo +0x18, hi +0x1c, addend +0x24, scale +0x20, period +0x28; s0 key) ---- */
static int native_span(Ctx *c, void *user) {
    (void)user;
    P12Unit *u = &units[U_SPAN];
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t rec = c->x[0], sp0 = c->x[31];
    uint8_t rb[0x2c];
    if (!rd(rec, rb, sizeof rb)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    uint16_t flags;
    memcpy(&flags, rb + 0x10, 2);
    if (flags & 0x4000) {   /* the game's tail call to eval (0x814efd20): declined, the translation makes that call and eval's gate answers */
        InterlockedIncrement64(&u->d_value);
        return 0;
    }
    HlB2P12SpanIn in;
    in.flags = flags;
    memcpy(&in.lo, rb + 0x18, 4);
    memcpy(&in.hi, rb + 0x1c, 4);
    memcpy(&in.addend, rb + 0x24, 4);
    memcpy(&in.k, rb + 0x28, 4);
    memcpy(&in.t, c->vreg[0], 4);
    HlB2P12SpanKey key;
    if (hl_b2p12_span_key(&in, &key) != 1) { InterlockedIncrement64(&u->d_value); return 0; }
    uint64_t tbl = 0, fn = 0;
    const unsigned col = (flags >> 2) & 3, row = (flags >> 4) & 0xf;
    if (!rd64(0x84cb4d80ULL, &tbl) || !rd64(tbl + row * 0x30 + col * 16, &fn)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    Entry e;
    entry_save(&e, c);
    if (!key.keep_upper) set_s0(c, key.x);
    c->x[31] = sp0 - 0x20;   /* the guest's frame of this function (str d8 pre-indexed) */
    a64_icall(c, fn);
    c->x[31] = sp0;
    uint32_t rbits, sbits, abits, fpsr_add = 0;
    memcpy(&rbits, c->vreg[0], 4);
    /* the guest loads the scale after the call: the callee may have written the record (a read of the record that now fails is the
       one decline left after the callback: the record was readable a moment ago, it is the guest's own memory, so it cannot happen) */
    if (!rd(rec + 0x20, &sbits, 4)) { entry_restore(&e, c); InterlockedIncrement64(&u->d_after); return 0; }
    memcpy(&abits, &key.addend, 4);
    /* total: any r, scale and addend, FZ as the guest's FPCR has it; the flags go to FPSR as the guest's FMADD would raise them */
    const uint32_t result = hl_b2p12_span_result(rbits, sbits, abits, (c->fpcr & FPCR_FZ) != 0, &fpsr_add);
    c->fpsr |= fpsr_add;
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &result, 4);
    memset((uint8_t *)c->vreg[8] + 8, 0, 8);   /* the guest's epilogue reloads d8 (a scalar load zeroes the upper half) */
    return 1;
}

/* ---- rotq: 0x814f7080 (x0 owner (byte +0xc, bit 0: damped), x1 array of 0x50-byte entries, x2 parameter record, w3 index, s0 step) ---- */
typedef struct {
    Ctx *c;
    uint64_t sp1;
} Slow;
static float slow_powf_cb(void *u, float x, float y) {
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

static int native_rotq(Ctx *c, void *user) {
    (void)user;
    P12Unit *u = &units[U_ROT];
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t owner = c->x[0], arr = c->x[1], prm = c->x[2], sp0 = c->x[31];
    const uint64_t ent = arr + (uint64_t)((int64_t)(int32_t)(uint32_t)c->x[3] * 0x50);
    const uint64_t ident = 0x83e416e0ULL, tbl_global = 0x84cb4dc8ULL;
    uint8_t pb[0x30], eb[0x48], ob;
    if (!rd(prm, pb, sizeof pb) || !rd(ent, eb, sizeof eb) || !rd(owner + 0xc, &ob, 1)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    const int damped = ob & 1;
    const int quaternion = (pb[2] & 0x30) != 0;
    uint64_t tbl = 0;
    if (!quaternion && (!rd64(tbl_global, &tbl) || !hl_game_ok(tbl, 256 * 16))) { InterlockedIncrement64(&u->d_ptr); return 0; }
    uint8_t idb[16];
    if (damped && !rd(ident, idb, 16)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    /* the guest writes the entry and re-reads its parameters, its owner's flag and (angle mode, damped) the table and the constant: an
       entry over any of them would change what it reads */
    if (overlaps(ent, 0x48, prm, 0x30) || overlaps(ent, 0x48, owner + 0xc, 1) || (!quaternion && overlaps(ent, 0x48, tbl, 256 * 16)) ||
        (damped && overlaps(ent, 0x48, ident, 16))) {
        InterlockedIncrement64(&u->d_overlap);
        return 0;
    }
    float h;
    memcpy(&h, c->vreg[0], 4);
    Entry e;
    entry_save(&e, c);
    Slow slow = {c, sp0 - 0x50};   /* the guest's frame (sub sp, #0x50): the callbacks run below it */
    HlB2P12RotIn in;
    in.p = pb;
    in.e = eb;
    in.tbl = quaternion ? NULL : (const uint8_t *)A64_PTR(tbl);
    in.ident = damped ? idb : NULL;
    in.damped = damped;
    in.h = h;
    in.user = &slow;
    in.powf = damped ? slow_powf_cb : NULL;
    HlB2P12RotOut out;
    const int r = hl_b2p12_rot_quat(&in, &out);
    c->x[31] = sp0;   /* the callbacks ran below the guest's frame: back to the function's own stack pointer */
    if (r != 1) {
        entry_restore(&e, c);
        InterlockedIncrement64(damped ? &u->d_after : &u->d_value);
        return 0;
    }
    /* the guest's stores: the four vectors, the flag word and the float (every byte of the entry's 0x48 the function writes) */
    gstore(ent + 0x00, out.e0, 16);
    gstore(ent + 0x10, out.e10, 16);
    gstore(ent + 0x20, out.e20, 16);
    gstore(ent + 0x30, out.e30, 16);
    gstore(ent + 0x40, &out.w40, 4);
    gstore(ent + 0x44, &out.s44, 4);
    set_s0(c, out.s44);
    return 1;
}

HL_REPLAY_UNIT(span_replay, 0x814ee4a0ULL, "span", native_span, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(rot_replay, 0x814f7080ULL, "rotq", native_rotq, NULL, 0, HLR_V0, 0, NULL)

static HlReplayUnit *const replays[B2P12_UNITS] = {&span_replay, &rot_replay};

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2P12_UNITS; i++) {
        const P12Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2p12: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, overlap %lld, value %lld, after a callback %lld)",
                    u->name, (long long)u->calls, (long long)u->answered,
                    (long long)(u->d_fpcr + u->d_ptr + u->d_overlap + u->d_value + u->d_after), (long long)u->d_fpcr,
                    (long long)u->d_ptr, (long long)u->d_overlap, (long long)u->d_value, (long long)u->d_after);
    }
}

extern volatile int hl_gate_on_814ee4a0, hl_gate_on_814f7080;
static void raise_gates(void) {
    hl_gate_on_814ee4a0 = units[U_SPAN].on || hl_replay_wanted(&span_replay);
    hl_gate_on_814f7080 = units[U_ROT].on || hl_replay_wanted(&rot_replay);
}

static int mode = 1;
__attribute__((constructor)) static void hl_b2p12_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P12");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2P12_UNITS; i++) {
        P12Unit *u = &units[i];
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
    t_powf = hl_translated(0x85751000ULL);
    const int supported = hl_supported_build();
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2p12:");
    for (int i = 0; i < B2P12_UNITS; i++) {
        P12Unit *u = &units[i];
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
    P12Unit *u = &units[which];
    if (started != 1) start();   /* the translated callees (t_powf) are looked up here, before a replay can use them */
    if (hl_replay_wanted(replays[which]) && hl_replay_gate(replays[which], c)) return 1;
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* placeholder hashes (hex strings starting 00000000b212 never match): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash <addr> */
HL_GATE(814ee4a0, "d224c0c29db4590c") { return gate(U_SPAN, native_span, c); }
HL_GATE(814f7080, "2faf537016f694c8") { return gate(U_ROT, native_rotq, c); }
