// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P33 (TRIAGE1 g10): guest 0x81500200, the palette writer, answered natively in
   this file (own switch and counters). Notes: docs/native-engine/b2-p33.md. The arithmetic is native/include/hl/math/PaletteBlend.h.

   What the native answers, in the guest's own order: a null count returns at once (nothing done, as the guest). Otherwise the
   inputs are read and the arithmetic decided (a decline returns 0 before the guest's first call: the translated body runs).
   Then the two calls the guest makes stay translated and in order: 0x800a8df0 (its result is the output base), the stores of
   the records, 0x800a9510 (count and record re-read after the stores). 0x80021a00 is a bare return and is not called.

   HL_B2P33=palette  the unit named (or "all") native; HL_B2P33_PALETTE=0|1 the unit off / on; HL_MATH=0 nothing native.
   Off by default; the gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift. The replay check:
   HL_REPLAY=0x81500200 (or all) in a RX_STORE_LOG=1 build (HL_REPLAY_CONTROL=1 once).
   Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p33.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define P33_MAX 512           /* joints one call may take (more: declined) */
#define P33_REC_BYTES 0x48    /* the record array's stride, read at idx * 0x48 */

typedef struct {
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_value, d_hazard;
} P33Stats;
static P33Stats st;
static volatile LONG started;
static int on;
static A64Fn t8df0, t9510;

/* one call's inputs and outputs: the object (0x48 bytes at x0), the header it points to (0x40 bytes), and the arrays */
typedef struct {
    uint8_t dv[0x48], hv[0x40];
    uint64_t H, pose_base, rec_base, count, tbl_ptr, bind_ptr;
    uint32_t n1, n2, n;
    int16_t tbl[P33_MAX];
    HlB2P33Bind bind[P33_MAX];
    HlB2P33Matrix pose[P33_MAX];
    HlB2P33Record out[P33_MAX];
} P33Frame;
static _Thread_local P33Frame fr_a, fr_b;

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
static int rd(uint64_t a, void *p, uint64_t n) { return hl_game_read(a, p, n); }
static uint64_t ld64(const uint8_t *b, int off) { uint64_t v; memcpy(&v, b + off, 8); return v; }
static uint16_t ld16(const uint8_t *b, int off) { uint16_t v; memcpy(&v, b + off, 2); return v; }
static int overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

/* the inputs the guest reads, in its order: the object, its header, the table, the bind records, the pose matrices.
   Returns 0 when read, 1 when a pointer is not guest memory, 2 when there are more joints than P33_MAX. */
static int gather(uint64_t D, P33Frame *f) {
    if (!rd(D, f->dv, sizeof f->dv)) return 1;
    f->H = ld64(f->dv, 0);
    f->pose_base = ld64(f->dv, 0x20);
    f->rec_base = ld64(f->dv, 0x38);
    f->count = ld64(f->dv, 0x40);
    if (!rd(f->H, f->hv, sizeof f->hv)) return 1;
    f->tbl_ptr = ld64(f->hv, 0x18);
    f->bind_ptr = ld64(f->hv, 0x20);
    f->n1 = ld16(f->hv, 0x3a);
    f->n2 = ld16(f->hv, 0x3c);
    f->n = f->n1 + f->n2;
    if (f->n > P33_MAX) return 2;
    if (f->n) {
        uint8_t tb[2 * P33_MAX];
        if (!rd(f->tbl_ptr, tb, 2u * f->n)) return 1;
        memcpy(f->tbl, tb, 2u * f->n);
    }
    if (f->n1 && !rd(f->bind_ptr, f->bind, 48u * f->n1)) return 1;
    for (uint32_t j = 0; j < f->n; j++) {
        const uint64_t a = f->pose_base + (uint64_t)((int64_t)f->tbl[j] * 64);
        if (!rd(a, f->pose[j].v, 64)) return 1;
    }
    return 0;
}

/* a translated call the way the guest makes it: the arguments set, the callee run, x0 handed back, the Ctx restored (fpsr kept) */
static uint64_t call_guest(A64Fn f, Ctx *c, uint64_t x0, uint64_t x1, uint64_t x2) {
    const Ctx keep = *c;
    c->x[0] = x0;
    c->x[1] = x1;
    c->x[2] = x2;
    f(c);
    const uint64_t r = c->x[0], fps = c->fpsr;
    *c = keep;
    c->fpsr = fps;
    return r;
}

static int native_palette(Ctx *c, void *user) {
    (void)user;
    if (started != 1) start();
    if (!t8df0 || !t9510) return 0;   /* the translated callees are not there: the translated body runs */
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&st.d_fpcr); return 0; }
    const uint64_t D = c->x[0];
    const int64_t idx = (int32_t)(uint32_t)c->x[1];
    P33Frame *a = &fr_a, *b = &fr_b;
    if (!rd(D, a->dv, sizeof a->dv)) { InterlockedIncrement64(&st.d_ptr); return 0; }
    if (!ld64(a->dv, 0x40)) return 1;   /* the guest returns at its first test: nothing read, nothing called */
    const int g = gather(D, a);
    if (g) { InterlockedIncrement64(g == 2 ? &st.d_value : &st.d_ptr); return 0; }
    if (!hl_b2p33_palette(a->bind, a->pose, a->n1, a->n2, a->out)) { InterlockedIncrement64(&st.d_value); return 0; }
    /* from here on the translated callee runs: no decline past this point */
    /* the guest's call passes its entry x1 and x2 on (0x800a8df0 tail-jumps with them) */
    const uint64_t out = call_guest(t8df0, c, a->rec_base + (uint64_t)(idx * P33_REC_BYTES), c->x[1], c->x[2]);
    const int regathered = gather(D, b) == 0;
    int hazard = !regathered;
    const P33Frame *res = a, *fin = regathered ? b : a;   /* fin: the frame of the guest's last reads (record, count) */
    if (regathered && !hazard && (memcmp(a->dv, b->dv, sizeof a->dv) || memcmp(a->hv, b->hv, sizeof a->hv) ||
                    memcmp(a->tbl, b->tbl, 2u * a->n) || memcmp(a->bind, b->bind, 48u * a->n1) ||
                    memcmp(a->pose, b->pose, 64u * a->n))) {
        /* the callee changed an input: the guest's results use the new values, so this call does too (the kernel decides again) */
        hazard = !hl_b2p33_palette(b->bind, b->pose, b->n1, b->n2, b->out);
        res = b;
    }
    if (!hazard && b->n) {
        const uint64_t on = 48u * b->n;
        /* the output is not range-checked: the mapped pointer the begin-write call returns is not always accepted by hl_game_ok, and
           the guest stores to it unconditionally (a bad one faults in the translation too) */
        if (overlaps(out, on, D, sizeof b->dv) || overlaps(out, on, b->H, sizeof b->hv) ||
            (b->n1 && overlaps(out, on, b->bind_ptr, 48u * b->n1)) || overlaps(out, on, b->tbl_ptr, 2u * b->n)) {
            hazard = 1;
        } else {
            for (uint32_t j = 0; j < b->n && !hazard; j++)
                if (overlaps(out, on, b->pose_base + (uint64_t)((int64_t)b->tbl[j] * 64), 64)) hazard = 1;
        }
        if (!hazard) gstore(out, res->out, (uint32_t)on);
    }
    /* the guest's last call: the record re-read after the stores, the count re-read */
    call_guest(t9510, c, fin->rec_base + (uint64_t)(idx * P33_REC_BYTES), 0, fin->count);
    if (hazard) InterlockedIncrement64(&st.d_hazard);
    return 1;
}

HL_REPLAY_UNIT(palette_replay, 0x81500200ULL, "palette", native_palette, NULL, 0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (st.calls)
        hos_log("hl b2p33: palette: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, value %lld) post-call hazards %lld",
                (long long)st.calls, (long long)st.answered,
                (long long)(st.d_fpcr + st.d_ptr + st.d_value), (long long)st.d_fpcr, (long long)st.d_ptr,
                (long long)st.d_value, (long long)st.d_hazard);
}

extern volatile int hl_gate_on_81500200;
static void raise_gates(void) { hl_gate_on_81500200 = on || hl_replay_wanted(&palette_replay); }

static int mode = 1;
__attribute__((constructor)) static void hl_b2p33_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P33");
    if (chosen && !chosen[0]) chosen = NULL;
    on = mode != 0 && chosen && listed(chosen, "palette");
    const char *o = getenv("HL_B2P33_PALETTE");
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
    t8df0 = hl_translated(0x800a8df0ULL);
    t9510 = hl_translated(0x800a9510ULL);
    const int supported = hl_supported_build();
    if (!supported || !t8df0 || !t9510) on = 0;
    hos_log("hl b2p33: palette %s%s", on ? "native" : "off", supported ? "" : " (not the build the native engine's addresses are of)");
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}

static int gate(Ctx *c) {
    if (hl_replay_wanted(&palette_replay) && hl_replay_gate(&palette_replay, c)) return 1;
    if (!on) return 0;
    if (started != 1) start();
    if (!on) return 0;
    InterlockedIncrement64(&st.calls);
    const int done = native_palette(c, NULL);
    if (done) InterlockedIncrement64(&st.answered);
    report(0);
    return done;
}

/* placeholder hash (hex string starting 00000000b233 never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 81500200 */
HL_GATE(81500200, "f35850ac7b8ad5e8") { return gate(c); }
