// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) RESCUE6: the gate, switches and counters of the units written in this branch. Notes: docs/native-engine/b2-rescue6.md.

   Units:
     epa  0x8173b340  the expanding-polytope penetration query over a work object (host/hl_epa_body.h): the whole function is native, the shape virtuals
                      and the helpers 0x81738fa0 / 0x8173a220 / 0x8173a5c0 / 0x8173ae00 stay translated and are called back. A call it cannot answer
                      exactly (a float flag, a NaN at a comparison, a range) declines: before the first store with no trace, after it with the work
                      object put back from a snapshot and the translated function run from the start.

   HL_B2R6=epa|all   the units named native;  HL_B2R6_EPA=0|1  one unit off / on;  HL_MATH=0  nothing native (hl_math.c's switch, read here too)
   Off by default; the gate hash is a placeholder (00000000b2e60002), TO RETAKE by the integrator from the one check build's lift. The replay check of the
   generic module: HL_REPLAY=0x8173b340 in a RX_STORE_LOG=1 build. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define EPA_OK(a, n) hl_game_ok((a), (n))
#include "hl_epa_body.h"

static HlEpaCounters cnt;
static int on, mode = 1;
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

static int native_epa(Ctx *c, void *user) { (void)user; return b2r6_epa_body(c, &cnt); }
HL_REPLAY_UNIT(epa_replay, 0x8173b340ULL, "epa", native_epa, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (!cnt.calls) return;
    static const char *const why[EPA_WHY_N] = {"none", "fpcr", "range", "flags (early)", "flags (late)", "nan (late)", "bad state (late)", "no target"};
    char line[640];
    int n = snprintf(line, sizeof line, "hl b2r6: epa: calls %lld native %lld declined %lld (", (long long)cnt.calls, (long long)cnt.answered, (long long)(cnt.calls - cnt.answered));
    for (int k = 1; k < EPA_WHY_N; k++)
        if (cnt.why[k]) n += snprintf(line + n, sizeof line - n, "%s %lld, ", why[k], (long long)cnt.why[k]);
    snprintf(line + n, sizeof line - n, ") paths: nonoverlap %lld vertex0 %lld face %lld edge %lld refine %lld accept %lld capped %lld", (long long)cnt.path[EPA_P_NONOVERLAP],
             (long long)cnt.path[EPA_P_VERTEX0], (long long)cnt.path[EPA_P_FACE_DONE], (long long)cnt.path[EPA_P_EDGE_DONE], (long long)cnt.path[EPA_P_REFINE],
             (long long)cnt.path[EPA_P_ACCEPT], (long long)cnt.path[EPA_P_CAPPED]);
    hos_log("%s", line);
}
static void report_at_exit(void) { report(1); }

extern volatile int hl_gate_on_8173b340;
static void raise_gates(void) { hl_gate_on_8173b340 = on || hl_replay_wanted(&epa_replay); }

__attribute__((constructor)) static void hl_b2r6_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2R6");
    if (chosen && !chosen[0]) chosen = NULL;
    on = mode != 0 && chosen && listed(chosen, "epa");
    const char *o = getenv("HL_B2R6_EPA");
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
    if (!hl_supported_build()) on = 0;
    hos_log("hl b2r6: epa %s%s", on ? "native" : "off", hl_supported_build() ? "" : " (not the build the native engine's addresses are of)");
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}

/* placeholder hash (a hex string starting 00000000b2e6 never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 8173b340 */
HL_GATE(8173b340, "5e8b18cc777a7658/347ff15932290b0b") {
    if (started != 1) start();
    if (hl_replay_wanted(&epa_replay) && hl_replay_gate(&epa_replay, c)) return 1;
    if (!on) return 0;
    cnt.calls++;
    const int done = b2r6_epa_body(c, &cnt);
    if (done) cnt.answered++;
    report(0);
    return done;
}
