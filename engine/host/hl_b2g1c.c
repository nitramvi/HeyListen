// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g1c: the crowd step's probe, two hot game functions answered natively, bit for bit, in
   this file beside hl_b2g4.c's (its own switches and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-g1c.md.

   Units:
     probe  0x820e2520  (rank 12, NavMeshCAStepDepWorker) a point against a capsule: fills a table of 32 four-float records, may add to a
                        16-byte accumulator, returns 0 or 1 in w0 (hl/math/CrowdProbe.h). No callee is left translated: the guest's callee
                        0x820e1ae0 is run natively inside it
     seg    0x820e1ae0  its callee, a gate of its own (the other callers, if any)

   HL_B2G1C=probe,seg  the units named (a list, or "all") native; HL_B2G1C_PROBE=0|1 / HL_B2G1C_SEG=0|1 the one unit off / on
   HL_MATH=0           nothing native (hl_math.c's switch, read here too)
   Off by default (both gate hashes are placeholders, TO RETAKE by the integrator from the one check build's lift). The write-log replay check
   of the generic module (hl_replay.c): HL_REPLAY=0x820e2520 or 0x820e1ae0 (or all) in a check build; every store goes through hl_replay_store.
   A call is declined (the translated function runs, nothing written, the Ctx untouched) for an FPCR with a bit but FZ set, overlapping buffers,
   or any value outside the exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2g1c.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { PROBE, SEG, B2G1C_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    A64Fn translated;
    volatile LONG64 calls, answered, d_fpcr, d_overlap, d_value;
} B2Unit;

static B2Unit units[B2G1C_UNITS] = {
    [PROBE] = {.name = "probe", .env = "HL_B2G1C_PROBE", .guest = 0x820e2520ULL},
    [SEG] = {.name = "seg", .env = "HL_B2G1C_SEG", .guest = 0x820e1ae0ULL},
};
static volatile LONG started;
static _Thread_local int bypass;   /* the translated function runs on this thread: the gate says 0 */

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

static uint64_t rd64(uint64_t guest) {
    uint64_t v;
    memcpy(&v, GP(guest), 8);
    return v;
}

/* the guest's global constants: the pointer at 0x84ca4680 (adrp 0x84ca4000 + 0x680); the vectors at +0x40 and +0x60, a pair at +0x1e0 */
#define G1C_CONSTS_PTR 0x84ca4680ULL

/* ---- probe (0x820e2520) and seg (0x820e1ae0) ----
   probe: x0 the point, x1 and x2 the segment's two ends (16 bytes each), x3 the radius pair, x4 the amplitude pair, x5 a 0x60-byte record (+0 a
   pointer to the byte table, whose rows start 8 bytes in), x6 a pointer to the pointer of the 32 records (16 bytes each), the stack word at sp the
   pointer of a 16-byte accumulator. seg: x0 the point, x1 the end (lane 3 the radius), x2 the second point, x3 the amplitude pair, x4 the record,
   x5 the pointer to the records' pointer, x7 the accumulator. Both return w0 = 0 or 1 and write the 32 records (every record, in every variant that
   writes any: the early returns write none) and, in some variants, the accumulator; all else they touch is a caller-saved register (the
   callee-saved x19-x30 and d8-d15 are not used, the guest's own frame is dead stack below sp). */
static int native_probe_common(Ctx *c, int seg) {
    B2Unit *u = &units[seg ? SEG : PROBE];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t consts = rd64(G1C_CONSTS_PTR);
    const uint64_t rec = seg ? c->x[4] : c->x[5], rowsp = seg ? c->x[5] : c->x[6];
    const uint64_t out_g = seg ? c->x[7] : rd64(c->x[31]);
    const uint64_t rows_g = rd64(rowsp);
    hl_b2g1c_in in;
    memset(&in, 0, sizeof in);
    in.a = (const uint8_t *)GP(c->x[0]);
    in.p = (const uint8_t *)GP(c->x[1]);
    in.c = (const uint8_t *)GP(c->x[2]);
    in.e = (const uint8_t *)GP(seg ? c->x[3] : c->x[4]);
    in.w = seg ? in.e : (const uint8_t *)GP(c->x[3]);
    in.s = (const uint8_t *)GP(rec);
    in.bytes = (const uint8_t *)GP(rd64(rec) + 8);
    in.rows = (const uint8_t *)GP(rows_g);
    in.out = (const uint8_t *)GP(out_g);
    in.k = (const uint8_t *)GP(consts + 0x40);
    in.one = (const uint8_t *)GP(consts + 0x60);
    in.kk = (const uint8_t *)GP(consts + 0x1e0);
    in.fz = (c->fpcr & FPCR_FZ) != 0;
    static _Thread_local hl_b2g1c_out o;
    const int why = hl_b2g1c_probe(seg, &in, &o);
    if (why) {
        InterlockedIncrement64(why == 1 ? &u->d_overlap : &u->d_value);
        return 0;
    }
    /* committed: the guest's stores */
    if (o.out_written) gstore(out_g, o.out, 16);
    if (o.rows_written) gstore(rows_g, o.rows, 512);
    c->x[0] = (uint64_t)(unsigned)o.result;
    c->fpsr |= FPSR_IXC | o.fpsr;
    return 1;
}
static int native_probe(Ctx *c, void *user) { (void)user; return native_probe_common(c, 0); }
static int native_seg(Ctx *c, void *user) { (void)user; return native_probe_common(c, 1); }

/* the replay checks (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x820e2520 / 0x820e1ae0 in a check build; the result is x0 (0 or 1) */
HL_REPLAY_UNIT(probe_replay, 0x820e2520ULL, "probe", native_probe, NULL, HLR_X0, 0, 0, NULL)
HL_REPLAY_UNIT(seg_replay, 0x820e1ae0ULL, "seg", native_seg, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2G1C_UNITS; i++) {
        const B2Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2g1c: %s: calls %lld native %lld declined %lld (fpcr %lld, overlap %lld, value %lld)", u->name, (long long)u->calls,
                    (long long)u->answered, (long long)(u->d_fpcr + u->d_overlap + u->d_value), (long long)u->d_fpcr, (long long)u->d_overlap,
                    (long long)u->d_value);
    }
}

static int mode = 1;
static const char *chosen;
extern volatile int hl_gate_on_820e2520, hl_gate_on_820e1ae0;
static void set_gates(void) {
    hl_gate_on_820e2520 = units[PROBE].on || hl_replay_wanted(&probe_replay);
    hl_gate_on_820e1ae0 = units[SEG].on || hl_replay_wanted(&seg_replay);
}
__attribute__((constructor)) static void hl_b2g1c_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_B2G1C");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2G1C_UNITS; i++) {
        B2Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    set_gates();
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
    int n = snprintf(line, sizeof line, "hl b2g1c:");
    for (int i = 0; i < B2G1C_UNITS; i++) {
        B2Unit *u = &units[i];
        u->translated = hl_translated(u->guest);
        if (!supported || !u->translated) u->on = 0;
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    set_gates();
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    atexit(report_at_exit);
    started = 1;
}

static int gate(B2Unit *u, int (*fn)(Ctx *, void *), Ctx *c) {
    if (bypass || !u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* neither function has a gate in hl_math.c: their own (placeholder hashes, TO RETAKE: python -I nx2/hl_gates.py <gen> --hash 820e2520 /
   820e1ae0; until then the lift leaves the functions alone) */
HL_GATE(820e2520, "f5791823e3e5e53c/e770abccaa70df3b") {
    if (hl_replay_wanted(&probe_replay) && hl_replay_gate(&probe_replay, c)) return 1;
    return gate(&units[PROBE], native_probe, c);
}
HL_GATE(820e1ae0, "05358c502a37454f/3937879c07918a83") {
    if (hl_replay_wanted(&seg_replay) && hl_replay_gate(&seg_replay, c)) return 1;
    return gate(&units[SEG], native_seg, c);
}
