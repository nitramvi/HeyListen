// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P31 (TRIAGE1 group g9): two hot game functions answered natively, one unit each,
   in this file (own switches and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-p31.md.

   Units:
     curve16  0x814ef920  a key's time on a segment of 16-bit (time, value) entries (the cursor kept in the caller's record)
     curve8   0x814efa00  the same on 8-bit entries
     rows     0x81501180  the bone-row loop: 64-byte matrices per index from records, keys and matrices (hl/math/BoneRows.h)
     runs     0x800a8120  the box run iterator (hl/math/BoxRuns.h): w0 and the cursor's three words
   The curves answer the float in s0 and write the cursor's coefficients when they compute a segment (the guest's own stores).

   HL_B2P31=curve16,curve8,rows,runs the units named (a list, or "all") native; HL_B2P31_<NAME>=0|1 the one unit off / on (CURVE16, CURVE8, ROWS, RUNS)
   HL_MATH=0               nothing native (hl_math.c's switch, read here too)
   Off by default; the gate hashes are placeholders, TO RETAKE by the integrator from the one check build's lift. The replay check of
   the generic module (hl_replay.c): HL_REPLAY=0x814ef920,0x814efa00,0x81501180,0x800a8120 (or all) in a check build.
   A call is declined (the translated function runs; nothing written) for an FPCR with a bit but FZ set, a guest read that fails, an
   index outside the table, or any value outside the kernel's exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p31.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

enum { U_CURVE16, U_CURVE8, U_ROWS, U_RUNS, P31_UNITS };

typedef struct {
    const char *name, *env;
    int on, wide;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_range, d_value;
} P31Unit;

static P31Unit units[P31_UNITS] = {
    [U_CURVE16] = {.name = "curve16", .env = "HL_B2P31_CURVE16", .wide = 1},
    [U_CURVE8] = {.name = "curve8", .env = "HL_B2P31_CURVE8", .wide = 0},
    [U_ROWS] = {.name = "rows", .env = "HL_B2P31_ROWS"},
    [U_RUNS] = {.name = "runs", .env = "HL_B2P31_RUNS"},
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

static int overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

/* the stores of the native: logged while it is replayed (host/hl_replay.c), else the plain guest store */
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

/* guest reads that decline instead of faulting: 0 when the range is not guest memory */
static int rd(uint64_t a, void *p, uint32_t n) { return hl_game_read(a, p, n); }

/* ---- the segment evaluator (0x814ef920 / 0x814efa00): x0 the record (table pointer +8, count u16 +0x12, a +0x24, b +0x28),
        x1 the cursor (lo +0, hi +4, index +8, coefficients +0xc..+0x18, armed byte +0x1c), v0 the key; result s0 ---- */
static int native_curve(Ctx *c, void *user) {
    const int wide = *(const int *)user;
    P31Unit *u = &units[wide ? U_CURVE16 : U_CURVE8];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t rec = c->x[0], st = c->x[1];
    float key;
    memcpy(&key, c->vreg[0], 4);
    uint8_t sb[0x1d];
    if (!rd(st, sb, sizeof sb)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    HlB2P31In in;
    memset(&in, 0, sizeof in);
    in.key = key;
    memcpy(&in.lo, sb + 0, 4);
    memcpy(&in.hi, sb + 4, 4);
    memcpy(&in.index, sb + 8, 4);
    in.armed = sb[0x1c];
    memcpy(in.coef, sb + 0xc, 16);
    in.wide = wide;
    /* the table bytes the guest reads when a segment is computed (index and index + 1), or the last entry alone: nothing when armed */
    uint8_t ent[8] = {0};
    if (in.armed == 0) {
        const uint32_t eb = wide ? 2 : 1;           /* bytes per component; an entry is two components */
        uint8_t nb[2], ab[8], hd[8];
        uint64_t tbl;
        if (!rd(rec + 8, &tbl, 8) || !rd(rec + 0x12, nb, 2) || !rd(rec + 0x24, ab, 8)) { InterlockedIncrement64(&u->d_ptr); return 0; }
        in.n = (uint32_t)nb[0] | ((uint32_t)nb[1] << 8);
        memcpy(&in.a, ab, 4);
        memcpy(&in.b, ab + 4, 4);
        if (in.n < 1 || in.index < 0 || in.index > (int32_t)in.n - 1) { InterlockedIncrement64(&u->d_range); return 0; }
        const uint64_t e0 = tbl + 8 + 2 * eb * (uint64_t)in.index;   /* entry index; entry index + 1 is 2 * eb bytes on */
        if (in.index == (int32_t)in.n - 1) {
            if (!rd(e0, ent, 2 * eb)) { InterlockedIncrement64(&u->d_ptr); return 0; }
        } else {
            if (!rd(tbl, hd, 8) || !rd(e0, ent, 4 * eb)) { InterlockedIncrement64(&u->d_ptr); return 0; }
            memcpy(&in.c0, hd, 4);
            memcpy(&in.c1, hd + 4, 4);
        }
        in.entries = ent;
    }
    HlB2P31Out out;
    if (!hl_b2p31_curve(&in, &out)) { InterlockedIncrement64(&u->d_value); return 0; }
    if (out.stores) {
        const uint8_t one = 1;
        gstore(st + 0xc, out.coef, 16);   /* +0xc, +0x10, +0x14, +0x18 */
        gstore(st + 0x1c, &one, 1);        /* the armed byte */
    }
    memset(c->vreg[0], 0, sizeof c->vreg[0]);
    memcpy(c->vreg[0], &out.result, 4);
    return 1;
}

HL_REPLAY_UNIT(curve16_replay, 0x814ef920ULL, "curve16", native_curve, (void *)&units[U_CURVE16].wide, HLR_V0, 0, 0, NULL)
HL_REPLAY_UNIT(curve8_replay, 0x814efa00ULL, "curve8", native_curve, (void *)&units[U_CURVE8].wide, HLR_V0, 0, 0, NULL)

/* ---- rows: 0x81501180(x0 context, w1 first, w2 last): for each index a 64-byte matrix written at mats + 64 i (the kernel is
        hl/math/BoneRows.cpp; this host reads the context, the records, the keys and the matrices, and stores the call's output at the end) ---- */
#define P31_ROWS_CAP (256u * 64u)
static _Thread_local uint8_t rows_buf[P31_ROWS_CAP];

static int rows_read(void *ctx, uint64_t a, void *p, uint64_t n) {
    (void)ctx;
    return hl_game_read(a, p, n);
}

static int native_rows(Ctx *c, void *user) {
    (void)user;
    P31Unit *u = &units[U_ROWS];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t ctx = c->x[0];
    const int32_t first = (int32_t)(uint32_t)c->x[1], last = (int32_t)(uint32_t)c->x[2];
    if (last <= first) return 1;   /* the guest returns before it reads anything */
    if ((int64_t)last - first > 256) { InterlockedIncrement64(&u->d_range); return 0; }
    uint64_t p, tbl, recs, mats;
    if (!rd(ctx, &p, 8) || !rd(p + 0x10, &tbl, 8) || !rd(ctx + 0x18, &recs, 8) || !rd(ctx + 0x20, &mats, 8)) {
        InterlockedIncrement64(&u->d_ptr);
        return 0;
    }
    /* the output range must not hold the context or the table pointer (the guest's stores would change what it reads) */
    const uint64_t o0 = mats + 64ull * (uint64_t)(int64_t)first, o1 = mats + 64ull * (uint64_t)(int64_t)last;
    if (overlaps(ctx, 0x28, o0, o1 - o0) || overlaps(p + 0x10, 8, o0, o1 - o0)) { InterlockedIncrement64(&u->d_range); return 0; }
    HlB2P31Mem mem = {rows_read, NULL};
    const uint32_t bytes = (uint32_t)(last - first) * 64u;
    if (!hl_b2p31_rows(&mem, recs, mats, tbl, first, last, rows_buf, bytes)) { InterlockedIncrement64(&u->d_value); return 0; }
    gstore(o0, rows_buf, bytes);
    return 1;
}

HL_REPLAY_UNIT(rows_replay, 0x81501180ULL, "rows", native_rows, NULL, 0, 0, 0, NULL)

/* ---- runs: 0x800a8120(x0 context, x1 cursor, x2 query block, w3 list index) -> w0; the cursor's three words (idx +0, res +8, cnt +0xc) ---- */
static int native_run(Ctx *c, void *user) {
    (void)user;
    P31Unit *u = &units[U_RUNS];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t ctx = c->x[0], cur = c->x[1], qb = c->x[2];
    const int32_t w3 = (int32_t)(uint32_t)c->x[3];
    HlB2P31Mem mem = {rows_read, NULL};
    HlB2P31Run r;
    if (!hl_b2p31_run(&mem, ctx, cur, qb, w3, &r)) { InterlockedIncrement64(&u->d_value); return 0; }
    c->x[0] = (uint64_t)(uint32_t)r.w0;
    if (r.store) {
        gstore(cur, &r.idx, 4);        /* +0 */
        gstore(cur + 8, &r.res, 4);    /* +8 */
        gstore(cur + 0xc, &r.cnt, 4);  /* +0xc */
    }
    return 1;
}

HL_REPLAY_UNIT(runs_replay, 0x800a8120ULL, "runs", native_run, NULL, HLR_X0, 0, 0, NULL)

static HlReplayUnit *const replays[P31_UNITS] = {&curve16_replay, &curve8_replay, &rows_replay, &runs_replay};

static int gate(int which, Ctx *c) {
    P31Unit *u = &units[which];
    if (hl_replay_wanted(replays[which]) && hl_replay_gate(replays[which], c)) return 1;
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = which == U_ROWS ? native_rows(c, NULL) : which == U_RUNS ? native_run(c, NULL) : native_curve(c, &units[which].wide);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < P31_UNITS; i++) {
        const P31Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2p31: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, index %lld, value %lld)", u->name,
                    (long long)u->calls, (long long)u->answered,
                    (long long)(u->d_fpcr + u->d_ptr + u->d_range + u->d_value), (long long)u->d_fpcr, (long long)u->d_ptr,
                    (long long)u->d_range, (long long)u->d_value);
    }
}

extern volatile int hl_gate_on_814ef920, hl_gate_on_814efa00, hl_gate_on_81501180, hl_gate_on_800a8120;
static void raise_gates(void) {
    hl_gate_on_814ef920 = units[U_CURVE16].on || hl_replay_wanted(&curve16_replay);
    hl_gate_on_814efa00 = units[U_CURVE8].on || hl_replay_wanted(&curve8_replay);
    hl_gate_on_81501180 = units[U_ROWS].on || hl_replay_wanted(&rows_replay);
    hl_gate_on_800a8120 = units[U_RUNS].on || hl_replay_wanted(&runs_replay);
}

static int mode = 1;
__attribute__((constructor)) static void hl_b2p31_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P31");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < P31_UNITS; i++) {
        P31Unit *u = &units[i];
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
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2p31:");
    for (int i = 0; i < P31_UNITS; i++) {
        P31Unit *u = &units[i];
        if (!supported) u->on = 0;
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}

/* placeholder hashes (00000000b231...: never match): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash <addr> */
HL_GATE(814ef920, "63044b66dbbd9041") { return gate(U_CURVE16, c); }
HL_GATE(814efa00, "747885ac46f820ac") { return gate(U_CURVE8, c); }
HL_GATE(81501180, "64edcc5ef2ec7742") { return gate(U_ROWS, c); }
HL_GATE(800a8120, "908cf7a0d9c4e597") { return gate(U_RUNS, c); }
