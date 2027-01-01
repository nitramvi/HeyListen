// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P01: four small physics functions answered natively, one unit each (own switches and
   counters; hl_math.c stays as it is). Notes: docs/native-engine/b2-p01.md. Kernels: hl/math/B2P01.h.

   Units:
     octant 0x81a043b0  the octant (sign pattern) of a vector in a local frame, with a 12-byte table entry as the answer
     box    0x8170a4e0  the box of a point set under an affine map, rounded outward in binary64 then narrowed
     pair   0x81977e78  the set-up of a contact pair record
     pop    0x817269e8  a block popped from a size-class pool (the fast path; an empty class or a big size stays translated)

   HL_B2P01=octant,box   the units named (a list, or "all") native; HL_B2P01_<UNIT>=0|1 the one unit off / on
   HL_MATH=0             nothing native (hl_math.c's switch, read here too)
   Off by default. Every gate hash below is a placeholder (hex, starts 00000000b201, never matches): TO RETAKE by the integrator from the one
   check build's lift (python -I nx2/hl_gates.py <gen> --hash <addr>). The write-log replay check: HL_REPLAY=0x81a043b0,... or all in a check
   build; every store goes through hl_replay_store. A call is declined (the translated function runs, nothing written) for an FPCR with a
   bit but FZ set, an output that overlaps what the function reads, or any value outside the exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p01.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { OCTANT, BOX, PAIR, POP, B2P01_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_overlap, d_value, d_path;
} B2Unit;

static B2Unit units[B2P01_UNITS] = {
    [OCTANT] = {.name = "octant", .env = "HL_B2P01_OCTANT", .guest = 0x81a043b0ULL},
    [BOX] = {.name = "box", .env = "HL_B2P01_BOX", .guest = 0x8170a4e0ULL},
    [PAIR] = {.name = "pair", .env = "HL_B2P01_PAIR", .guest = 0x81977e78ULL},
    [POP] = {.name = "pop", .env = "HL_B2P01_POP", .guest = 0x817269e8ULL},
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
static void gstore64(uint64_t a, uint64_t v) { gstore(a, &v, 8); }
static void gstore32(uint64_t a, uint32_t v) { gstore(a, &v, 4); }
static void gstore8(uint64_t a, uint8_t v) { gstore(a, &v, 1); }
static const uint8_t *map_guest(void *user, uint64_t a) { (void)user; return (const uint8_t *)GP(a); }

/* common entry of every native: counts the declines by kind; 1 when the call must be declined for its FPCR (the float units) */
static int decline(B2Unit *u, int why) {
    InterlockedIncrement64(why == 1 ? &u->d_overlap : why == 3 ? &u->d_path : &u->d_value);
    return 0;
}
static int fpcr_ok(B2Unit *u, const Ctx *c) {
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    return 1;
}

/* ---- octant: 0x81a043b0(x0 object, x1 vector (16 bytes), x2 output (16 bytes)) ----
   Result: x0 = object + 0x38 (the guest moves it); memory: the 16 bytes at x2. Scratch registers x8-x11 and v0-v5 are not reproduced (the
   function is a leaf; no caller is known to read them: the integrator scans the callers, see the notes). */
static int native_octant(Ctx *c, void *user) {
    (void)user;
    B2Unit *u = &units[OCTANT];
    if (started != 1) start();
    if (!fpcr_ok(u, c)) return 0;
    hl_b2p01_octant o;
    const int why = hl_b2p01_octant_lookup(map_guest, NULL, c->x[0], c->x[1], (c->fpcr & FPCR_FZ) != 0, &o);
    if (why) return decline(u, why);
    gstore(c->x[2], o.words, 16);
    c->x[0] = o.x0;
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* ---- box: 0x8170a4e0(x0 points, w1 count, x2 matrix block, x3 output (32 bytes)) ---- no result register; memory: the 32 bytes at x3 */
static int native_box(Ctx *c, void *user) {
    (void)user;
    B2Unit *u = &units[BOX];
    if (started != 1) start();
    if (!fpcr_ok(u, c)) return 0;
    uint32_t out[8];
    const int why = hl_b2p01_affine_box(map_guest, NULL, c->x[0], (int32_t)(uint32_t)c->x[1], c->x[2], 0x83eb0c20ULL, (c->fpcr & FPCR_FZ) != 0, out);
    if (why) return decline(u, why);
    gstore(c->x[3], out, 32);
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* ---- pair: 0x81977e78(x0 record, x1 world, x2 / x3 the two bodies, x4 / x5 point-record pairs, x6 info, x7 owner) ----
   Result: x0 is unchanged; memory: the fields of the record listed in hl/math/B2P01.h (the translated function writes +0x32 twice, the
   second value is final). */
static int native_pair(Ctx *c, void *user) {
    (void)user;
    B2Unit *u = &units[PAIR];
    if (started != 1) start();
    if (!fpcr_ok(u, c)) return 0;
    hl_b2p01_pair_args a = {c->x[0], c->x[1], c->x[2], c->x[3], c->x[4], c->x[5], c->x[6], c->x[7], 0x84cbf138ULL, 0x83e411a0ULL,
                            (c->fpcr & FPCR_FZ) != 0};
    hl_b2p01_pair_out o;
    const int why = hl_b2p01_pair_init(map_guest, NULL, &a, &o);
    if (why) return decline(u, why);
    const uint64_t r = a.rec, zero[2] = {0, 0};
    gstore64(r + 0x00, o.vtbl);
    gstore64(r + 0x08, a.world);
    gstore64(r + 0x10, a.pair_a);
    gstore64(r + 0x18, a.pair_b);
    gstore64(r + 0x20, a.obj_a);
    gstore64(r + 0x28, a.obj_b);
    gstore8(r + 0x31, o.kind);
    gstore8(r + 0x32, o.mode);
    gstore64(r + 0x40, o.damp_raw);
    gstore(r + 0x48, o.scale, 8);
    gstore64(r + 0x98, o.world_word);
    gstore(r + 0xa0, zero, 16);
    gstore64(r + 0xe8, 0);
    gstore64(r + 0xf0, a.owner + 0x60);
    gstore8(r + 0x114, o.flag);
    gstore8(r + 0x117, o.distinct);
    gstore32(r + 0x11c, 0);
    gstore(r + 0x120, o.rows, 32);
    gstore32(r + 0x140, o.count_a);
    gstore32(r + 0x144, o.count_b);
    gstore64(r + 0x158, a.owner);
    gstore32(r + 0x150, o.count_c);
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* ---- pop: 0x817269e8(x0 pool, x1 pointer to the size) ----
   Result: x0 = the block; memory: the size word and the class depth. A callee-saved register is untouched (the guest saves and restores
   x19, x20, x29, x30). The empty-class refill and the big-size forward (both through a virtual call) stay translated: the native declines
   them before any store. */
static int native_pop(Ctx *c, void *user) {
    (void)user;
    B2Unit *u = &units[POP];
    if (started != 1) start();
    hl_b2p01_pool_out o;
    const int why = hl_b2p01_pool_pop(map_guest, NULL, c->x[0], c->x[1], &o);
    if (why) return decline(u, why);
    gstore64(c->x[1], o.new_size);
    gstore32(o.depth_addr, o.depth);
    c->x[0] = o.block;
    return 1;
}

/* the replay checks (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x81a043b0 / 0x8170a4e0 / 0x81977e78 / 0x817269e8 in a check build */
HL_REPLAY_UNIT(octant_replay, 0x81a043b0ULL, "octant", native_octant, NULL, HLR_X0, 0, 0, NULL)
HL_REPLAY_UNIT(box_replay, 0x8170a4e0ULL, "box", native_box, NULL, 0, 0, 0, NULL)
HL_REPLAY_UNIT(pair_replay, 0x81977e78ULL, "pair", native_pair, NULL, HLR_X0, 0, 0, NULL)
HL_REPLAY_UNIT(pop_replay, 0x817269e8ULL, "pop", native_pop, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2P01_UNITS; i++) {
        const B2Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2p01: %s: calls %lld native %lld declined (fpcr %lld, overlap %lld, value %lld, path %lld)", u->name, (long long)u->calls,
                    (long long)u->answered, (long long)u->d_fpcr, (long long)u->d_overlap, (long long)u->d_value, (long long)u->d_path);
    }
}

static int mode = 1;
static const char *chosen;
extern volatile int hl_gate_on_81a043b0, hl_gate_on_8170a4e0, hl_gate_on_81977e78, hl_gate_on_817269e8;
static void raise_gates(int supported) {
    hl_gate_on_81a043b0 = (units[OCTANT].on && supported) || hl_replay_wanted(&octant_replay);
    hl_gate_on_8170a4e0 = (units[BOX].on && supported) || hl_replay_wanted(&box_replay);
    hl_gate_on_81977e78 = (units[PAIR].on && supported) || hl_replay_wanted(&pair_replay);
    hl_gate_on_817269e8 = (units[POP].on && supported) || hl_replay_wanted(&pop_replay);
}
__attribute__((constructor)) static void hl_b2p01_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_B2P01");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2P01_UNITS; i++) {
        B2Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    raise_gates(1);   /* (hl_supported_build() is asked at the first call: start() lowers them for another build) */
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
    int n = snprintf(line, sizeof line, "hl b2p01:");
    for (int i = 0; i < B2P01_UNITS; i++) {
        B2Unit *u = &units[i];
        if (!supported) u->on = 0;
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    raise_gates(supported);
    atexit(report_at_exit);
    started = 1;
}

static int gate(B2Unit *u, int (*fn)(Ctx *, void *), Ctx *c) {
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* none of the four addresses has a gate elsewhere; the hashes are placeholders (TO RETAKE) */
HL_GATE(81a043b0, "62b32994284785d1/cc60414cae08b0ca") {
    if (hl_replay_wanted(&octant_replay) && hl_replay_gate(&octant_replay, c)) return 1;
    return gate(&units[OCTANT], native_octant, c);
}
HL_GATE(8170a4e0, "c73d3e58b04f0e4d/05f2381f3c05d4c6") {
    if (hl_replay_wanted(&box_replay) && hl_replay_gate(&box_replay, c)) return 1;
    return gate(&units[BOX], native_box, c);
}
HL_GATE(81977e78, "da203b0b177e12df/a883fc4a767973f6") {
    if (hl_replay_wanted(&pair_replay) && hl_replay_gate(&pair_replay, c)) return 1;
    return gate(&units[PAIR], native_pair, c);
}
HL_GATE(817269e8, "7d92478ded4e7e00/dff376f7e0ab9784") {
    if (hl_replay_wanted(&pop_replay) && hl_replay_gate(&pop_replay, c)) return 1;
    return gate(&units[POP], native_pop, c);
}
