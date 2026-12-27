// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P19 (TRIAGE1): three guest library functions answered natively, one unit each,
   in this file (own switches and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-p19.md.

   Units:
     cos     0x8574b240  the single-precision cosine (the game's libm, the sinf's reduction and polynomials); result v0
     sincos  0x857513e0  the single-precision sine and cosine, both stored through the two pointers; no result
     hash    0x857774e0  a 64-bit string hash of the bytes at x1 (length x2 up to 64); result x0

   HL_B2P19=cos,sincos,hash  the units named (a list, or "all") native; HL_B2P19_<NAME>=0|1 the one unit off / on (COS, SINCOS, HASH)
   HL_B2P19_LOG=1            count the calls per unit and tell the counters every 10 s and at exit (default: no counting)
   HL_MATH=0                 nothing native (hl_math.c's switch, read here too)
   Off by default; every gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift. The replay check:
   HL_REPLAY=0x8574b240,0x857513e0,0x857774e0 (or all) in a RX_STORE_LOG=1 build.
   A call is declined (the translated function runs; nothing written) for an FPCR with a bit but FZ set, a guest pointer outside the
   guest, two store targets that overlap, or any value outside the exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p19.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull
#define SINCOS_TAB 0x85c7f930ULL   /* the 232-byte coefficient table of the module (read per call: no pointer kept) */
#define SINCOS_TAB_LEN 232
#define HASH_MAX 64

enum { U_COS, U_SINCOS, U_HASH, B2P19_UNITS };

typedef struct {
    const char *name, *env;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_overlap, d_value;
} P19Unit;

static P19Unit units[B2P19_UNITS] = {
    [U_COS] = {.name = "cos", .env = "HL_B2P19_COS"},
    [U_SINCOS] = {.name = "sincos", .env = "HL_B2P19_SINCOS"},
    [U_HASH] = {.name = "hash", .env = "HL_B2P19_HASH"},
};
static volatile LONG started;
static int log_on;   /* HL_B2P19_LOG=1: count the calls and tell the counters every 10 s and at exit (off: the gate does no counting) */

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

static int overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

/* the coefficient table: 0 when it is not readable (it always is in the game; the decline is the safe default) */
static int read_table(uint8_t *t) { return hl_game_read(SINCOS_TAB, t, SINCOS_TAB_LEN); }

/* ---- cos: 0x8574b240(s0 the argument) -> s0 ---- */
static int native_cos(Ctx *c, void *user) {
    (void)user;
    P19Unit *u = &units[U_COS];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    uint8_t tab[SINCOS_TAB_LEN];
    if (!read_table(tab)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    float x;
    memcpy(&x, &c->vreg[0][0], 4);
    float r = 0;
    int32_t inexact = 0;
    if (!hl_b2p19_cosf(tab, x, &r, &inexact)) { InterlockedIncrement64(&u->d_value); return 0; }
    uint32_t rb;
    memcpy(&rb, &r, 4);
    /* the guest restores d8 and d9 (their upper halves come back zero) and leaves v0 = {answer, 0, 0, 0} */
    c->vreg[0][0] = rb;
    c->vreg[0][1] = 0;
    c->vreg[8][1] = 0;
    c->vreg[9][1] = 0;
    if (inexact) c->fpsr |= FPSR_IXC;
    return 1;
}

/* ---- sincos: 0x857513e0(s0 the argument, x0 the sine's address, x1 the cosine's) -> nothing ---- */
static int native_sincos(Ctx *c, void *user) {
    (void)user;
    P19Unit *u = &units[U_SINCOS];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t sp = c->x[0], cp = c->x[1];
    if (!hl_game_ok(sp, 4) || !hl_game_ok(cp, 4)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    if (overlaps(sp, 4, cp, 4)) { InterlockedIncrement64(&u->d_overlap); return 0; }
    uint8_t tab[SINCOS_TAB_LEN];
    if (!read_table(tab)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    float x;
    memcpy(&x, &c->vreg[0][0], 4);
    HlB2P19SinCos o;
    if (!hl_b2p19_sincosf(tab, x, &o)) { InterlockedIncrement64(&u->d_value); return 0; }
    /* the store order is the guest's: the cosine first on an odd quadrant, else the sine first */
    if (o.cos_first) {
        gstore(cp, &o.cos, 4);
        gstore(sp, &o.sin, 4);
    } else {
        gstore(sp, &o.sin, 4);
        gstore(cp, &o.cos, 4);
    }
    c->vreg[8][1] = 0;
    c->vreg[9][1] = 0;
    if (o.inexact) c->fpsr |= FPSR_IXC;
    return 1;
}

/* ---- hash: 0x857774e0(x1 the bytes, x2 the length) -> x0 ---- */
static int native_hash(Ctx *c, void *user) {
    (void)user;
    P19Unit *u = &units[U_HASH];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t p = c->x[1], len = c->x[2];
    if (len > HASH_MAX) { InterlockedIncrement64(&u->d_value); return 0; }
    uint8_t buf[HASH_MAX];
    if (len && !hl_game_read(p, buf, len)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    uint64_t h = 0;
    if (!hl_b2p19_cityhash(buf, (size_t)len, &h)) { InterlockedIncrement64(&u->d_value); return 0; }
    c->x[0] = h;
    return 1;
}

HL_REPLAY_UNIT(cos_replay, 0x8574b240ULL, "cos", native_cos, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(sincos_replay, 0x857513e0ULL, "sincos", native_sincos, NULL, 0, 0, 0, NULL)
HL_REPLAY_UNIT(hash_replay, 0x857774e0ULL, "hash", native_hash, NULL, HLR_X0, 0, 0, NULL)

static HlReplayUnit *const replays[B2P19_UNITS] = {&cos_replay, &sincos_replay, &hash_replay};

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2P19_UNITS; i++) {
        const P19Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2p19: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, overlap %lld, value %lld)", u->name,
                    (long long)u->calls, (long long)u->answered,
                    (long long)(u->d_fpcr + u->d_ptr + u->d_overlap + u->d_value), (long long)u->d_fpcr, (long long)u->d_ptr,
                    (long long)u->d_overlap, (long long)u->d_value);
    }
}

extern volatile int hl_gate_on_8574b240, hl_gate_on_857513e0, hl_gate_on_857774e0;
static void raise_gates(void) {
    hl_gate_on_8574b240 = units[U_COS].on || hl_replay_wanted(&cos_replay);
    hl_gate_on_857513e0 = units[U_SINCOS].on || hl_replay_wanted(&sincos_replay);
    hl_gate_on_857774e0 = units[U_HASH].on || hl_replay_wanted(&hash_replay);
}

static int mode = 1;
__attribute__((constructor)) static void hl_b2p19_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *lg = getenv("HL_B2P19_LOG");
    log_on = lg && lg[0] && atoi(lg) != 0;
    const char *chosen = getenv("HL_B2P19");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2P19_UNITS; i++) {
        P19Unit *u = &units[i];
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
    int n = snprintf(line, sizeof line, "hl b2p19:");
    for (int i = 0; i < B2P19_UNITS; i++) {
        P19Unit *u = &units[i];
        if (!supported) u->on = 0;
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    raise_gates();
    if (log_on) atexit(report_at_exit);
    started = 1;
}

static int gate(int which, int (*fn)(Ctx *, void *), Ctx *c) {
    P19Unit *u = &units[which];
    if (hl_replay_wanted(replays[which]) && hl_replay_gate(replays[which], c)) return 1;
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    if (__builtin_expect(!log_on, 1)) return fn(c, NULL);   /* (no counting: two locked increments and a clock read a call cost about as much as the unit saves) */
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* placeholder hashes (hex strings starting 00000000b219 never match): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash <addr> */
HL_GATE(8574b240, "91080a6c3f7000da") { return gate(U_COS, native_cos, c); }
HL_GATE(857513e0, "697d929ce56d8df0") { return gate(U_SINCOS, native_sincos, c); }
HL_GATE(857774e0, "6168036bcaeae089") { return gate(U_HASH, native_hash, c); }
