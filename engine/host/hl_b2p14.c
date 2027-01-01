// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P14 (TRIAGE1): two hot game functions answered natively, one unit each, in this
   file (own switches and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-p14.md.

   Units:
     cursor  0x814ef380  a key's interval in a byte table, with the caller's cursor kept in the record (result: none, the cursor is written)
     range   0x8168d7c0  the matching records of a two-level item table under a parameter block, written as 0x2a-byte records; result x0

   HL_B2P14=cursor,range  the units named (a list, or "all") native; HL_B2P14_<NAME>=0|1 the one unit off / on (CURSOR, RANGE)
   HL_MATH=0              nothing native (hl_math.c's switch, read here too)
   Off by default; every gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift. The replay check of the
   generic module (hl_replay.c): HL_REPLAY=0x814ef380,0x8168d7c0 (or all) in a check build.
   A call is declined (the translated function runs; nothing written) for an FPCR with a bit but FZ set, a guest pointer outside the
   guest, an output that overlaps what the function reads (the guest re-reads it after its stores), or any value outside the exact rules.
   Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p14.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

enum { U_CURSOR, U_RANGE, B2P14_UNITS };

typedef struct {
    const char *name, *env;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_overlap, d_value;
} P14Unit;

static P14Unit units[B2P14_UNITS] = {
    [U_CURSOR] = {.name = "cursor", .env = "HL_B2P14_CURSOR"},
    [U_RANGE] = {.name = "range", .env = "HL_B2P14_RANGE"},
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

/* a store of the native: logged while it is replayed (host/hl_replay.c), else the plain guest store with its page marks */
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

/* guest reads that decline instead of faulting: 0 when the range is not guest memory */
static int rd(uint64_t a, void *p, uint32_t n) { return hl_game_read(a, p, n); }
static int rd64(uint64_t a, uint64_t *v) { return rd(a, v, 8); }

static int overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

static uint32_t ld32(const uint8_t *b, int off) {
    uint32_t v;
    memcpy(&v, b + off, 4);
    return v;
}
static float ldf(const uint8_t *b, int off) {
    float f;
    memcpy(&f, b + off, 4);
    return f;
}

/* ---- cursor: 0x814ef380(x0 record: table pointer +0, count u16 +0x12; x1 cursor: lo +0, hi +4, index +8, flag byte +0x1c; v0 key) ---- */
static int native_cursor(Ctx *c, void *user) {
    (void)user;
    P14Unit *u = &units[U_CURSOR];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t rec = c->x[0], st = c->x[1];
    float key;
    memcpy(&key, c->vreg[0], 4);
    uint64_t tbl;
    uint16_t n;
    uint8_t sb[0x1d];
    if (!rd64(rec, &tbl) || !rd(rec + 0x12, &n, 2) || !rd(st, sb, sizeof sb)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    if (n < 2 || !hl_game_ok(tbl, (uint64_t)n + 1)) { InterlockedIncrement64(&u->d_value); return 0; }
    /* the guest stores the cursor, then reads the count and the table: a cursor over either would change what it reads */
    if (overlaps(st, sizeof sb, rec, 0x20) || overlaps(st, sizeof sb, tbl, (uint64_t)n + 1)) { InterlockedIncrement64(&u->d_overlap); return 0; }
    HlB2P14Cursor in, out;
    in.lo = ld32(sb, 0);
    in.hi = ld32(sb, 4);
    in.index = (int32_t)ld32(sb, 8);
    in.armed = sb[0x1c];
    const uint8_t *keys = (const uint8_t *)A64_PTR(tbl);
    if (hl_b2p14_cursor(keys, n, key, &in, &out)) { InterlockedIncrement64(&u->d_value); return 0; }
    uint8_t w[12];
    memcpy(w, &out.lo, 4);
    memcpy(w + 4, &out.hi, 4);
    memcpy(w + 8, &out.index, 4);
    const uint8_t zero = 0;
    gstore(st, w, 12);   /* bytes 0..11 */
    gstore(st + 0x1c, &zero, 1);   /* the flag byte: the guest clears it on every path */
    return 1;
}

/* ---- range: 0x8168d7c0(x0 output (0x30-byte stride), w1 capacity, x2 list record (items +0, count +8, stride +0xc), x3 parameter block) -> w0 ---- */
typedef struct {
    uint64_t lo, hi;   /* the span of guest memory read so far */
    int any, failed;
} P14Track;

static int track_read(void *ctx, uint64_t a, void *p, uint64_t n) {
    P14Track *t = (P14Track *)ctx;
    if (!hl_game_read(a, p, n)) {
        t->failed = 1;
        return 0;
    }
    if (!t->any || a < t->lo) t->lo = a;
    if (!t->any || a + n > t->hi) t->hi = a + n;
    t->any = 1;
    return 1;
}

static _Thread_local HlB2P14Out range_scratch;

static int native_range(Ctx *c, void *user) {
    (void)user;
    P14Unit *u = &units[U_RANGE];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t out = c->x[0], list = c->x[2], prm = c->x[3];
    const int32_t cap = (int32_t)(uint32_t)c->x[1];
    P14Track tr;
    memset(&tr, 0, sizeof tr);
    HlB2P14Mem mem = {track_read, &tr};
    uint8_t lr[0x10], pb[0x1b];
    if (!track_read(&tr, list, lr, sizeof lr) || !track_read(&tr, prm, pb, sizeof pb)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    HlB2P14Param p;
    p.p0 = ldf(pb, 0);
    p.p4 = ldf(pb, 4);
    p.p8 = ldf(pb, 8);
    p.id = (int32_t)ld32(pb, 0x10);
    p.b14 = pb[0x14];
    p.b15 = pb[0x15];
    p.b16 = pb[0x16];
    p.b17 = pb[0x17];
    p.b18 = pb[0x18];
    p.b19 = pb[0x19];
    p.b1a = pb[0x1a];
    uint64_t items;
    int32_t count, stride;
    memcpy(&items, lr, 8);
    count = (int32_t)ld32(lr, 8);
    stride = (int32_t)ld32(lr, 0xc);
    HlB2P14Out *o = &range_scratch;
    if (hl_b2p14_range(&mem, &p, items, count, stride, cap, o)) {
        InterlockedIncrement64(tr.failed ? &u->d_ptr : &u->d_value);
        return 0;
    }
    /* every record's place: decline unless the whole output is guest memory, and unless it does not overlap what the function read
       (the guest re-reads its items after each store, so a store over them would change its results) */
    if (o->emitted) {
        uint32_t lo_i = o->emit[0].index, hi_i = o->emit[0].index;
        for (uint32_t i = 1; i < o->emitted; i++) {
            if (o->emit[i].index < lo_i) lo_i = o->emit[i].index;
            if (o->emit[i].index > hi_i) hi_i = o->emit[i].index;
        }
        const uint64_t ostart = out + (uint64_t)lo_i * 0x30, oend = out + (uint64_t)hi_i * 0x30 + 0x2a;
        if (!hl_game_ok(ostart, oend - ostart)) { InterlockedIncrement64(&u->d_ptr); return 0; }
        if (overlaps(out, (uint64_t)(hi_i + 1) * 0x30, tr.lo, tr.hi - tr.lo)) { InterlockedIncrement64(&u->d_overlap); return 0; }
    }
    for (uint32_t i = 0; i < o->emitted; i++) gstore(out + (uint64_t)o->emit[i].index * 0x30, o->emit[i].rec, HL_B2P14_REC);
    c->x[0] = o->total;
    return 1;
}

HL_REPLAY_UNIT(cursor_replay, 0x814ef380ULL, "cursor", native_cursor, NULL, 0, 0, 0, NULL)
HL_REPLAY_UNIT(range_replay, 0x8168d7c0ULL, "range", native_range, NULL, HLR_X0, 0, 0, NULL)

static HlReplayUnit *const replays[B2P14_UNITS] = {&cursor_replay, &range_replay};

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2P14_UNITS; i++) {
        const P14Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2p14: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, overlap %lld, value %lld)", u->name,
                    (long long)u->calls, (long long)u->answered,
                    (long long)(u->d_fpcr + u->d_ptr + u->d_overlap + u->d_value), (long long)u->d_fpcr, (long long)u->d_ptr,
                    (long long)u->d_overlap, (long long)u->d_value);
    }
}

extern volatile int hl_gate_on_814ef380, hl_gate_on_8168d7c0;
static void raise_gates(void) {
    hl_gate_on_814ef380 = units[U_CURSOR].on || hl_replay_wanted(&cursor_replay);
    hl_gate_on_8168d7c0 = units[U_RANGE].on || hl_replay_wanted(&range_replay);
}

static int mode = 1;
__attribute__((constructor)) static void hl_b2p14_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P14");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2P14_UNITS; i++) {
        P14Unit *u = &units[i];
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
    int n = snprintf(line, sizeof line, "hl b2p14:");
    for (int i = 0; i < B2P14_UNITS; i++) {
        P14Unit *u = &units[i];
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
    P14Unit *u = &units[which];
    if (hl_replay_wanted(replays[which]) && hl_replay_gate(replays[which], c)) return 1;
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* placeholder hashes (hex strings starting 00000000b214 never match): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash <addr> */
HL_GATE(814ef380, "c758256aecea5656/f47cafc415e3eac7") { return gate(U_CURSOR, native_cursor, c); }
HL_GATE(8168d7c0, "dcba8b1033e37095/9c583d650178c31e") { return gate(U_RANGE, native_range, c); }
