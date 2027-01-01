// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P02 (TRIAGE1): four small hot game functions answered natively, one unit each, in
   this file (own switches and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-p02.md.

   Units:
     close  0x803be11c  two 3-row boxes agree within a tolerance (hl/math/SmallKernels.h box_within); result w0
     cols   0x803a1360  a 4x4 matrix of a record's table written as three columns, with an optional translation added to the last row
     size   0x8036d9b0  a vector's extent or length folded with a scale under a mode word; result x0 (high half) and v0 (the float)
     table  0x800452b0  one float of a table picked by row and column, with a replacement on some rows; result v0 (the float)

   HL_B2P02=close,cols    the units named (a list, or "all") native; HL_B2P02_<NAME>=0|1 the one unit off / on (CLOSE, COLS, SIZE, TABLE)
   HL_MATH=0              nothing native (hl_math.c's switch, read here too)
   Off by default; every gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift. The replay check of the
   generic module (hl_replay.c): HL_REPLAY=0x803be11c,0x803a1360,0x8036d9b0,0x800452b0 (or all) in a check build.
   A call is declined (the translated function runs, nothing written, the Ctx untouched) for an FPCR with a bit but FZ set, a guest pointer
   outside the guest, an output overlapping what the function reads after its stores, or any value outside the exact rules.
   Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p02.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

enum { U_CLOSE, U_COLS, U_SIZE, U_TABLE, B2P02_UNITS };

typedef struct {
    const char *name, *env;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_overlap, d_value;
} P02Unit;

static P02Unit units[B2P02_UNITS] = {
    [U_CLOSE] = {.name = "close", .env = "HL_B2P02_CLOSE"},
    [U_COLS] = {.name = "cols", .env = "HL_B2P02_COLS"},
    [U_SIZE] = {.name = "size", .env = "HL_B2P02_SIZE"},
    [U_TABLE] = {.name = "table", .env = "HL_B2P02_TABLE"},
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

/* ---- close: 0x803be11c(x0 box a, x1 box b, x2 float* tolerance) -> w0 (1 when every lane 0..2 differs by at most the tolerance) ---- */
static int native_close(Ctx *c, void *user) {
    (void)user;
    P02Unit *u = &units[U_CLOSE];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    uint8_t a[48], b[48];
    float eps;
    if (!rd(c->x[0], a, 48) || !rd(c->x[1], b, 48) || !rd(c->x[2], &eps, 4)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    int within;
    if (hl_b2p02_box_within(a, b, eps, &within)) { InterlockedIncrement64(&u->d_value); return 0; }
    c->x[0] = (uint32_t)within;
    return 1;
}

/* ---- cols: 0x803a1360(x0 record, x1 output (48 bytes), w2 index): the record's table (x0+0xf8 -> +0x20) row `index` of 64 bytes ---- */
static int native_cols(Ctx *c, void *user) {
    (void)user;
    P02Unit *u = &units[U_COLS];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t obj = c->x[0], out = c->x[1], idx = (uint64_t)(int64_t)(int32_t)c->x[2];
    uint64_t p1, p2;
    uint16_t flags;
    uint8_t m[64], t[12];
    if (!rd64(obj + 0xf8, &p1) || !rd64(p1 + 0x20, &p2) || !rd(p2 + (idx << 6), m, 64) || !rd(obj + 0x2fc, &flags, 2) ||
        !hl_game_ok(out, 48)) {
        InterlockedIncrement64(&u->d_ptr);
        return 0;
    }
    const int add = (flags >> 8) & 1;
    /* the guest stores the three columns first and reads the flag word and the translation after: an output over them would change what it reads */
    if (overlaps(out, 48, obj + 0x2fc, 2) || (add && overlaps(out, 48, obj + 0x2d0, 12))) { InterlockedIncrement64(&u->d_overlap); return 0; }
    if (add && !rd(obj + 0x2d0, t, 12)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    float cols[12];
    if (hl_b2p02_transpose(m, add ? t : NULL, cols)) { InterlockedIncrement64(&u->d_value); return 0; }
    gstore(out, cols, 48);
    return 1;
}

/* ---- size: 0x8036d9b0(x0 passed through to the high half of the result, s0 scale, x1 float[3], x2 record) ---- */
static int native_size(Ctx *c, void *user) {
    (void)user;
    P02Unit *u = &units[U_SIZE];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    uint64_t o, cfg;
    uint8_t flag;
    if (!rd64(c->x[2] + 0x58, &o) || !rd(o + 0xbc, &flag, 1)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    int has_flag = flag & 1, has_cfg = 0, need_cfg = 1;
    uint32_t sel = 0;
    int32_t mode = 0;
    if (has_flag) {
        uint16_t h;
        if (!rd(c->x[2] + 0x9c, &h, 2)) { InterlockedIncrement64(&u->d_ptr); return 0; }
        sel = (h >> 1) & 7;
        need_cfg = sel > 1;
    }
    if (need_cfg) {
        if (!rd64(o + 0xc8, &cfg)) { InterlockedIncrement64(&u->d_ptr); return 0; }
        has_cfg = cfg != 0;
        if (has_cfg && !rd(cfg + 0x80, &mode, 4)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    }
    uint8_t v[12];
    float scale;
    memcpy(&scale, c->vreg[0], 4);
    if (!rd(c->x[1], v, 12)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    uint32_t bits;
    const int how = hl_b2p02_size(has_flag, sel, has_cfg, mode, v, scale, &bits);
    if (how == 2) { InterlockedIncrement64(&u->d_value); return 0; }
    if (how == 0) memset(c->vreg[0], 0, 16);   /* (a computed float zeroes the register's other lanes; the pass-through leaves them) */
    memcpy(c->vreg[0], &bits, 4);
    c->x[0] = bits | (c->x[0] << 32);
    return 1;
}

/* ---- table: 0x800452b0(x0 record to match, w1 row, x2 context record) -> s0. Two globals hold the pointers it follows. The guest, when its
   first global's object is neither null nor x0, asks that object's vtable (slot +0x30): the function itself is run once more on it (done
   here as a loop of one level), another function is a virtual call and the unit declines. ---- */
#define TBL_GLOBAL_A 0x84c9df58ULL
#define TBL_GLOBAL_B 0x84ea7ff0ULL
#define TBL_SELF 0x800452b0ULL
static int native_table(Ctx *c, void *user) {
    (void)user;
    P02Unit *u = &units[U_TABLE];
    if (started != 1) start();
    const uint64_t arg0 = c->x[0], ctx = c->x[2];
    const uint32_t row = (uint32_t)c->x[1];
    uint64_t pa, obj, vt, fn;
    if (!rd64(TBL_GLOBAL_A, &pa) || !rd64(pa, &pa) || !rd64(pa + 0x18, &obj)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    int levels = 1;   /* how many times the post step runs: once, or twice through the one nested call on the object */
    if (obj != 0 && obj != arg0) {
        if (!rd64(obj, &vt) || !rd64(vt + 0x30, &fn)) { InterlockedIncrement64(&u->d_ptr); return 0; }
        if (fn != TBL_SELF) { InterlockedIncrement64(&u->d_overlap); return 0; }   /* a virtual call: the translation runs it */
        /* (in the nested call the first global's object is that same object: its test passes, the table path runs) */
        levels = 2;
    }
    uint64_t pb, rec, sel_word, arr;
    uint32_t cnt, stride;
    uint32_t bits;
    if (!rd64(TBL_GLOBAL_B, &pb) || !rd64(pb + 0x18, &rec)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    if (rec == 0) {
        bits = 0x3f800000u;
    } else {
        if (!rd64(ctx + 0x40, &sel_word) || !rd(rec + 0x414, &cnt, 4) || !rd(rec + 0x410, &stride, 4) || !rd64(rec + 0x418, &arr)) {
            InterlockedIncrement64(&u->d_ptr);
            return 0;
        }
        const int64_t idx = hl_b2p02_table_index(cnt, stride, row, sel_word >> 58);
        if (!rd(arr + (uint64_t)idx * 4, &bits, 4)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    }
    uint8_t cflag = 0;
    if (!rd(ctx + 0x40, &cflag, 1)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    for (int i = 0; i < levels; i++) bits = hl_b2p02_table_post(bits, row, (cflag >> 2) & 1, 0x3d75c28fu);
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &bits, 4);
    return 1;
}

HL_REPLAY_UNIT(close_replay, 0x803be11cULL, "close", native_close, NULL, HLR_X0, 0, 0, NULL)
HL_REPLAY_UNIT(cols_replay, 0x803a1360ULL, "cols", native_cols, NULL, 0, 0, 0, NULL)
HL_REPLAY_UNIT(size_replay, 0x8036d9b0ULL, "size", native_size, NULL, HLR_X0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(table_replay, 0x800452b0ULL, "table", native_table, NULL, 0, HLR_V0, 0, NULL)

static HlReplayUnit *const replays[B2P02_UNITS] = {&close_replay, &cols_replay, &size_replay, &table_replay};

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2P02_UNITS; i++) {
        const P02Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2p02: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, overlap/virtual %lld, value %lld)", u->name,
                    (long long)u->calls, (long long)u->answered,
                    (long long)(u->d_fpcr + u->d_ptr + u->d_overlap + u->d_value), (long long)u->d_fpcr, (long long)u->d_ptr,
                    (long long)u->d_overlap, (long long)u->d_value);
    }
}

extern volatile int hl_gate_on_803be11c, hl_gate_on_803a1360, hl_gate_on_8036d9b0, hl_gate_on_800452b0;
static void raise_gates(void) {
    hl_gate_on_803be11c = units[U_CLOSE].on || hl_replay_wanted(&close_replay);
    hl_gate_on_803a1360 = units[U_COLS].on || hl_replay_wanted(&cols_replay);
    hl_gate_on_8036d9b0 = units[U_SIZE].on || hl_replay_wanted(&size_replay);
    hl_gate_on_800452b0 = units[U_TABLE].on || hl_replay_wanted(&table_replay);
}

static int mode = 1;
__attribute__((constructor)) static void hl_b2p02_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P02");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2P02_UNITS; i++) {
        P02Unit *u = &units[i];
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
    int n = snprintf(line, sizeof line, "hl b2p02:");
    for (int i = 0; i < B2P02_UNITS; i++) {
        P02Unit *u = &units[i];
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
    P02Unit *u = &units[which];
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

/* placeholder hashes (hex strings starting 00000000b205 never match): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash <addr> */
HL_GATE(803be11c, "11e7abb9d10267b6/9b7dd39076971d67") { return gate(U_CLOSE, native_close, c); }
HL_GATE(803a1360, "d76d5d64c093248e/e5a8a0d14f2ab687") { return gate(U_COLS, native_cols, c); }
HL_GATE(8036d9b0, "bd8869da2e69b419/f17557bc0a2cd61c") { return gate(U_SIZE, native_size, c); }
HL_GATE(800452b0, "220920081678d096/63741bb6b2f92802") { return gate(U_TABLE, native_table, c); }
