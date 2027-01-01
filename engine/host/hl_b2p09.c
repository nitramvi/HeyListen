// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P09 (TRIAGE1): the box frame of 0x8035bf10 answered natively, one unit, in this file
   (own switch and counters). Notes: docs/native-engine/b2-p09.md. The kernel: engine/native/src/math/BoxFrame.cpp (over hl/math/Exact.h).

   Unit:
     frame  0x8035bf10  eight projected corners and four face planes from 16 floats (result: none; 40 words stored at +8 .. +0xa8)

   HL_B2P09=frame        the unit named (a list, or "all") native; HL_B2P09_FRAME=0|1 the unit off / on
   HL_MATH=0             nothing native (hl_math.c's switch, read here too)
   Off by default; the gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift. The replay check of the
   generic module (hl_replay.c): HL_REPLAY=0x8035bf10 (or all) in a check build.
   A call is declined (the translated function runs; nothing written) for an FPCR with a bit but FZ set, a guest pointer outside the
   guest, an output range that overlaps the 16 floats the guest reads (the guest re-reads them after its first stores), or any value the
   exact rules do not cover. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p09.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

typedef struct {
    const char *name, *env;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_overlap, d_value;
} P09Unit;

static P09Unit frame_unit = {.name = "frame", .env = "HL_B2P09_FRAME"};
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

/* ---- frame: 0x8035bf10(x0 output: words at +8 .. +0xa8; x1 the 16 floats (64 bytes); x2 the mode word (low 32 bits)) ---- */
static int native_frame(Ctx *c, void *user) {
    (void)user;
    P09Unit *u = &frame_unit;
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t out = c->x[0] + 8, in = c->x[1];
    const uint32_t mode = (uint32_t)c->x[2];
    float v[16];
    float o[40];
    if (!hl_game_read(in, v, sizeof v) || !hl_game_ok(out, 0xa0)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    /* the guest stores its first corner at +0x48 and reads its input again after that: a store over the input would change its results */
    if (overlaps(out, 0xa0, in, sizeof v)) { InterlockedIncrement64(&u->d_overlap); return 0; }
    if (hl_b2p09_box_frame(v, mode, o)) { InterlockedIncrement64(&u->d_value); return 0; }
    hl_replay_store(out, o, (uint32_t)sizeof o);
    return 1;
}

/* the guest restores d8..d15 from 64-bit slots (its vector registers' upper halves come back zero): compare the low 64 bits only */
HL_REPLAY_UNIT(frame_replay, 0x8035bf10ULL, "frame", native_frame, NULL, 0, 0, HLR_D_LOW64, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    const P09Unit *u = &frame_unit;
    if (u->calls)
        hos_log("hl b2p09: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, overlap %lld, value %lld)", u->name,
                (long long)u->calls, (long long)u->answered,
                (long long)(u->d_fpcr + u->d_ptr + u->d_overlap + u->d_value), (long long)u->d_fpcr, (long long)u->d_ptr,
                (long long)u->d_overlap, (long long)u->d_value);
}

extern volatile int hl_gate_on_8035bf10;
static void raise_gates(void) { hl_gate_on_8035bf10 = frame_unit.on || hl_replay_wanted(&frame_replay); }

static int mode = 1;
__attribute__((constructor)) static void hl_b2p09_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P09");
    if (chosen && !chosen[0]) chosen = NULL;
    frame_unit.on = mode != 0 && chosen && listed(chosen, frame_unit.name);
    const char *o = getenv(frame_unit.env);
    if (o && o[0]) frame_unit.on = atoi(o) != 0 && mode != 0;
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
    if (!supported) frame_unit.on = 0;
    hos_log("hl b2p09: frame %s%s", frame_unit.on ? "native" : "off",
            supported ? "" : " (not the build the native engine's addresses are of)");
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}

static int gate(P09Unit *u, HlReplayUnit *r, int (*fn)(Ctx *, void *), Ctx *c) {
    if (hl_replay_wanted(r) && hl_replay_gate(r, c)) return 1;
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* placeholder hash (the 00000000b209 prefix never matches a lifted function): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash <addr> */
HL_GATE(8035bf10, "01e73a3229472f8d") { return gate(&frame_unit, &frame_replay, native_frame, c); }
