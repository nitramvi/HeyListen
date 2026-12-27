// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

/* (HeyListen native engine) LIBM1: the game's libm functions that are plain arithmetic, answered natively, one unit each.
   Notes: docs/native-engine/libm1.md. The kernels are hl/math/Libm.h (through hl/c/hl_libm.h), the register-level bodies are in
   hl_libm_body.h (run over the lifted text, without the engine, by the exhaustive harness described in the notes).

   Units:
     acosf   0x8574adb0  binary32 arc cosine (rational approximation, a square root for |x| >= 0.5)
     acos    0x8574aad0  the binary64 arc cosine, the same method
     atanf   0x85756090  binary32 arc tangent
     atan2f  0x85755bc0  binary32 two-argument arc tangent (y in s0, x in s1); runs atanf inline
     tanf    0x8575c7f0  binary32 tangent for |x| up to about 7.1 (a shift by multiples of pi/2 and a binary64 kernel); larger arguments declined
     expf    0x8574c1b0  binary32 exponential (the 32-entry table, a quadratic, in binary64); the game's table is read in place
     log10f  0x85759b10  binary32 base-10 logarithm
     fmodf   0x85758cc0  binary32 remainder (x in s0, y in s1)
   Cosine (0x8574b240), sine-cosine (0x857513e0) and pow (0x85751000) are the units of hl_b2p19.c and hl_b2r2.c.

   All eight units are ON by default (an exact cut: each was checked against the translated function over every binary32 pattern, or the
   coverage in the notes for the binary64 and two-argument ones). HL_LIBM unset = all on.
   HL_LIBM=acosf,atanf,...|all   exactly the units named native (the others off);  HL_LIBM=none  every unit off
   HL_LIBM_<NAME>=0|1            the one unit off / on, over the rest (ACOSF, ACOS, ATANF, ATAN2F, TANF, EXPF, LOG10F, FMODF)
   HL_NATIVE_DEFAULTS=0          no default: the units are on only when HL_LIBM / HL_LIBM_<NAME> say so
   HL_LIBM_LOG=1                 count calls / answers / declines per unit (plain increments) and tell them every 10 s and at exit
   HL_MATH=0                     nothing native (hl_math.c's switch, read here too)
   A call is declined (the translation runs, nothing written) for an FPCR with a bit other than FZ, and for any
   argument outside the exactly-reproduced set (NaN, infinity, a subnormal operand or result, the guest's error paths). The replay
   check: HL_REPLAY=0x8574adb0,... (or all) in a RX_STORE_LOG=1 build. */
#include "hl_host.h"
#include "hl/c/hl_libm.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "hl_libm_body.h"

enum { U_ACOSF, U_ACOS, U_ATANF, U_ATAN2F, U_TANF, U_EXPF, U_LOG10F, U_FMODF, LIBM_UNITS };

typedef struct {
    const char *name, *env;
    int on;
    volatile int64_t calls, answered;
} LibmUnit;

static LibmUnit units[LIBM_UNITS] = {
    [U_ACOSF] = {.name = "acosf", .env = "HL_LIBM_ACOSF"},   [U_ACOS] = {.name = "acos", .env = "HL_LIBM_ACOS"},
    [U_ATANF] = {.name = "atanf", .env = "HL_LIBM_ATANF"},   [U_ATAN2F] = {.name = "atan2f", .env = "HL_LIBM_ATAN2F"},
    [U_TANF] = {.name = "tanf", .env = "HL_LIBM_TANF"},
    [U_EXPF] = {.name = "expf", .env = "HL_LIBM_EXPF"},      [U_LOG10F] = {.name = "log10f", .env = "HL_LIBM_LOG10F"},
    [U_FMODF] = {.name = "fmodf", .env = "HL_LIBM_FMODF"},
};
static volatile LONG started;
static int log_on;
static const uint64_t *exp_tab;   /* the guest's exp table (host pointers into the guest's read-only data, set once the build is known to be the supported one) */
static const double *exp_k;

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

/* the natives, in the shape the replay check wants */
static int native_acosf(Ctx *c, void *u) { (void)u; return hl_libm_acosf_body(c); }
static int native_acos(Ctx *c, void *u) { (void)u; return hl_libm_acos_body(c); }
static int native_atanf(Ctx *c, void *u) { (void)u; return hl_libm_atanf_body(c); }
static int native_atan2f(Ctx *c, void *u) { (void)u; return hl_libm_atan2f_body(c); }
static int native_tanf(Ctx *c, void *u) { (void)u; return hl_libm_tanf_body(c); }
static int native_expf(Ctx *c, void *u) { (void)u; return exp_tab ? hl_libm_expf_body(c, exp_tab, exp_k) : 0; }
static int native_log10f(Ctx *c, void *u) { (void)u; return hl_libm_log10f_body(c); }
static int native_fmodf(Ctx *c, void *u) { (void)u; return hl_libm_fmodf_body(c); }

HL_REPLAY_UNIT(acosf_replay, 0x8574adb0ULL, "acosf", native_acosf, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(acos_replay, 0x8574aad0ULL, "acos", native_acos, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(atanf_replay, 0x85756090ULL, "atanf", native_atanf, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(atan2f_replay, 0x85755bc0ULL, "atan2f", native_atan2f, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(tanf_replay, 0x8575c7f0ULL, "tanf", native_tanf, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(expf_replay, 0x8574c1b0ULL, "expf", native_expf, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(log10f_replay, 0x85759b10ULL, "log10f", native_log10f, NULL, 0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(fmodf_replay, 0x85758cc0ULL, "fmodf", native_fmodf, NULL, 0, HLR_V0, 0, NULL)
static HlReplayUnit *const replays[LIBM_UNITS] = {&acosf_replay, &acos_replay, &atanf_replay, &atan2f_replay, &tanf_replay, &expf_replay, &log10f_replay, &fmodf_replay};

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < LIBM_UNITS; i++) {
        const LibmUnit *u = &units[i];
        if (u->calls)
            hos_log("hl libm: %s: calls %lld native %lld declined %lld", u->name, (long long)u->calls, (long long)u->answered,
                    (long long)(u->calls - u->answered));
    }
}

extern volatile int hl_gate_on_8574adb0, hl_gate_on_8574aad0, hl_gate_on_85756090, hl_gate_on_85755bc0, hl_gate_on_8575c7f0, hl_gate_on_8574c1b0,
    hl_gate_on_85759b10, hl_gate_on_85758cc0;
static void raise_gates(void) {
    hl_gate_on_8574adb0 = units[U_ACOSF].on || hl_replay_wanted(&acosf_replay);
    hl_gate_on_8574aad0 = units[U_ACOS].on || hl_replay_wanted(&acos_replay);
    hl_gate_on_85756090 = units[U_ATANF].on || hl_replay_wanted(&atanf_replay);
    hl_gate_on_85755bc0 = units[U_ATAN2F].on || hl_replay_wanted(&atan2f_replay);
    hl_gate_on_8575c7f0 = units[U_TANF].on || hl_replay_wanted(&tanf_replay);
    hl_gate_on_8574c1b0 = units[U_EXPF].on || hl_replay_wanted(&expf_replay);
    hl_gate_on_85759b10 = units[U_LOG10F].on || hl_replay_wanted(&log10f_replay);
    hl_gate_on_85758cc0 = units[U_FMODF].on || hl_replay_wanted(&fmodf_replay);
}

__attribute__((constructor)) static void hl_libm_switches(void) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_LIBM");
    if (chosen && !chosen[0]) chosen = NULL;
    const char *nd = getenv("HL_NATIVE_DEFAULTS");
    const int by_default = !(nd && nd[0] == '0');   /* (the same switch as hl_native_defaults.c: no default list at all) */
    for (int i = 0; i < LIBM_UNITS; i++) {
        LibmUnit *u = &units[i];
        u->on = mode != 0 && (chosen ? listed(chosen, u->name) : by_default);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    const char *l = getenv("HL_LIBM_LOG");
    log_on = l && l[0] && atoi(l) != 0;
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
    /* (the table lies in the sdk module, past hl_game_ok's main range: the image range is checked here, as hl_b2r2.c does for the pow tables) */
    if (supported && HL_LIBM_EXP_TAB + 0x148 <= 0x86020000ULL) {
        exp_tab = (const uint64_t *)A64_PTR(HL_LIBM_EXP_TAB);
        exp_k = (const double *)A64_PTR(HL_LIBM_EXP_K);
    } else {
        units[U_EXPF].on = 0;
    }
    char line[256];
    int n = snprintf(line, sizeof line, "hl libm:");
    for (int i = 0; i < LIBM_UNITS; i++) {
        LibmUnit *u = &units[i];
        if (!supported) u->on = 0;
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    raise_gates();
    if (log_on) atexit(report_at_exit);
    started = 1;
}

/* one gate's work: the replay check when asked for, then the unit when it is on; a plain call costs the load of `started`, the
   body and (under HL_LIBM_LOG only) two increments */
#define LIBM_GATE(which, body)                                                    \
    do {                                                                          \
        if (hl_replay_wanted(replays[which]) && hl_replay_gate(replays[which], c)) return 1; \
        if (__builtin_expect(started != 1, 0)) start();                           \
        if (!units[which].on) return 0;                                           \
        const int done = (body);                                                  \
        if (__builtin_expect(log_on, 0)) {                                        \
            units[which].calls++;                                                 \
            units[which].answered += done;                                        \
            report(0);                                                            \
        }                                                                         \
        return done;                                                              \
    } while (0)

/* the gate hashes: python -I nx2/hl_gates.py <gen> --hash <addr> over a lift of the tree at the commit that added this file (the same
   command gives the hashes of the cosine, sine-cosine, sine and pow gates as they stand); a changed lift of one of these functions
   needs its hash taken again, or its gate stays out */
HL_GATE(8574adb0, "ccc00f53dfd7550e") { LIBM_GATE(U_ACOSF, hl_libm_acosf_body(c)); }
HL_GATE(8574aad0, "9888e91f39707d8f") { LIBM_GATE(U_ACOS, hl_libm_acos_body(c)); }
HL_GATE(85756090, "d053951fe49b9777") { LIBM_GATE(U_ATANF, hl_libm_atanf_body(c)); }
HL_GATE(85755bc0, "5b753e9542f1cf99") { LIBM_GATE(U_ATAN2F, hl_libm_atan2f_body(c)); }
HL_GATE(8575c7f0, "7927927c0610760c") { LIBM_GATE(U_TANF, hl_libm_tanf_body(c)); }
HL_GATE(8574c1b0, "d39c9d7cb0a92feb") { LIBM_GATE(U_EXPF, native_expf(c, NULL)); }
HL_GATE(85759b10, "73083406d164b128") { LIBM_GATE(U_LOG10F, hl_libm_log10f_body(c)); }
HL_GATE(85758cc0, "ca5e7d5df6bd2f0a") { LIBM_GATE(U_FMODF, hl_libm_fmodf_body(c)); }
