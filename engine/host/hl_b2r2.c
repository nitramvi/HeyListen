// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, RESCUE2 (the hot functions the packet agents left): the gates, switches and counters of the units written
   in this branch. Notes: docs/native-engine/b2-rescue2.md. The register-level bodies are in hl_b2r2_body.h (tested over the lifted text without the engine).

   Units:
     powf  0x85751000  the game's binary32 pow (table log2 / exp2 in binary64): answered for a normal positive x and a finite y whose result is normal and
                       whose scaled exponent is inside the table's range; y == +1.0 returns x at once; the rest declined (the translated function runs).

   HL_B2R2=powf|all   the units named native;  HL_B2R2_POWF=0|1  one unit off / on
   HL_B2R2_LOG=1      count the calls and tell the counters every 10 s and at exit (default: no counting)
   HL_MATH=0          nothing native (hl_math.c's switch, read here too)
   Off by default; the gate hashes are placeholders (00000000b2e6....), TO RETAKE by the integrator from the one check build's lift. The replay check of the
   generic module: HL_REPLAY=0x85751000 (or all) in a RX_STORE_LOG=1 build. Counters every 10 s and at exit (the call counts are plain increments, exact
   to within the races of the threads). */
#include "hl_host.h"
#include "hl/c/hl_b2r2.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "hl_b2r2_body.h"

enum { U_POWF, B2R2_UNITS };
enum { WHY_MAX = 8 };

typedef struct {
    const char *name, *env;
    int on;
    volatile int64_t calls, answered, why[WHY_MAX];
} R2Unit;

static R2Unit units[B2R2_UNITS] = {
    [U_POWF] = {.name = "powf", .env = "HL_B2R2_POWF"},
};
static volatile LONG started;
static int log_on;   /* HL_B2R2_LOG=1: count the calls and tell the counters every 10 s and at exit (off: the gate does no counting) */
static HlB2R2PowfTables powf_tables;
static const char *const why_names[WHY_MAX] = {"none", "x domain", "y domain", "y = -1", "range", "tiny result", "fpcr", "other"};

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

/* ---- powf: 0x85751000 ---- */
static int native_powf(Ctx *c, void *user) {
    (void)user;
    R2Unit *u = &units[U_POWF];
    int why = 0;
    if (!powf_tables.log2) return 0;   /* (tables not set: a replay reaches here before the unit's own switch is on) */
    const int done = b2r2_powf_body(c, &powf_tables, &why);
    if (!done) u->why[why >= 0 && why < WHY_MAX ? why : WHY_MAX - 1]++;
    return done;
}
HL_REPLAY_UNIT(powf_replay, 0x85751000ULL, "powf", native_powf, NULL, HLR_V0, 0, 0, NULL)

static HlReplayUnit *const replays[B2R2_UNITS] = {&powf_replay};

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2R2_UNITS; i++) {
        const R2Unit *u = &units[i];
        if (!u->calls) continue;
        char line[320];
        int n = snprintf(line, sizeof line, "hl b2r2: %s: calls %lld native %lld declined %lld (", u->name, (long long)u->calls, (long long)u->answered,
                         (long long)(u->calls - u->answered));
        for (int k = 1; k < WHY_MAX; k++)
            if (u->why[k]) n += snprintf(line + n, sizeof line - n, "%s %lld, ", why_names[k], (long long)u->why[k]);
        snprintf(line + n, sizeof line - n, ")");
        hos_log("%s", line);
    }
}

extern volatile int hl_gate_on_85751000;
static void raise_gates(void) { hl_gate_on_85751000 = units[U_POWF].on || hl_replay_wanted(&powf_replay); }

static int mode = 1;
__attribute__((constructor)) static void hl_b2r2_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *lg = getenv("HL_B2R2_LOG");
    log_on = lg && lg[0] && atoi(lg) != 0;
    const char *chosen = getenv("HL_B2R2");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2R2_UNITS; i++) {
        R2Unit *u = &units[i];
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
    /* the two tables are read-only data of the game's image: pointers into the guest, checked once */
    /* (the tables lie in the sdk module, 0x84fa0000 + 0x1080000: past hl_game_ok's main range, so the image range is checked here) */
    if (!supported || 0x85c7f808ULL + 0x128 > 0x86020000ULL || 0x85c80a10ULL + 0x148 > 0x86020000ULL) units[U_POWF].on = 0;
    else {
        powf_tables.log2 = (const uint8_t *)A64_PTR(0x85c7f808ULL);
        powf_tables.exp2 = (const uint8_t *)A64_PTR(0x85c80a10ULL);
    }
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2r2:");
    for (int i = 0; i < B2R2_UNITS; i++) n += snprintf(line + n, sizeof line - n, " %s %s;", units[i].name, units[i].on ? "native" : "off");
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    raise_gates();
    if (log_on) atexit(report_at_exit);
    started = 1;
}

static int gate(int which, int (*fn)(Ctx *, void *), Ctx *c) {
    R2Unit *u = &units[which];
    if (started != 1) start();
    if (hl_replay_wanted(replays[which]) && hl_replay_gate(replays[which], c)) return 1;
    if (!u->on) return 0;
    if (__builtin_expect(!log_on, 1)) return fn(c, NULL);   /* (no counting: a clock read a call costs about as much as the unit saves) */
    u->calls++;
    const int done = fn(c, NULL);
    if (done) u->answered++;
    report(0);
    return done;
}

/* placeholder hashes (hex strings starting 00000000b2e6 never match): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash <addr> */
HL_GATE(85751000, "c33ae0c1c132253c") { return gate(U_POWF, native_powf, c); }
