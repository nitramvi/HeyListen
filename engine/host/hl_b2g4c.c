// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g4c: the skinning pose step 0x81b56000 answered natively (hl/math/SkinPose.h), in this file
   beside the other units' (its own switches and counters; the shared hl_math.c keeps its timer gate). Notes: docs/native-engine/b2-g4c.md.

     skin  0x81b56000  x0 the pose elements (0x40 bytes each), x1 their end, x3 {output array pointer, count}: the count word set, one output
                       element of 0x20 bytes an input element (a quaternion in the reference's hemisphere, the scaled vector's quaternion
                       product). The quaternion build 0x801c0d7c is the g4 unit's kernel (hl/math/QuatRows.h), inside the same call.

   HL_B2G4C=skin   (or "all")  the unit native; HL_B2G4C_SKIN=0|1 the same, one switch;  HL_MATH=0 nothing native (hl_math.c's switch, read here too)
   Off by default. Declined (the translated function runs, nothing written, the Ctx untouched): an FPCR with a bit but FZ set, no Havok
   context on the thread yet (the function makes it), Havok's profiler on (its monitor records are the guest's), a missing global, a count
   past the cap, buffers that overlap, any value outside the exact rules. The write-log replay check (host/hl_replay.c): HL_REPLAY=0x81b56000
   in a check build; every store goes through hl_replay_store. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2g4c.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

#define SKIN_GUEST 0x81b56000ULL
#define SKIN_OBJ_PTR 0x84ca4680ULL        /* the global object whose +0x60 (a vector) and +0x150 (two floats) the function reads */
#define SKIN_PROFILER_FLAG 0x84cb83b0ULL  /* a pointer to Havok's profiler switch, a byte */
#define SKIN_NAME_IN 0x83d723abULL        /* the phive timer's names: in (+0x18 for the end) ... */
#define SKIN_NAME_OUT 0x83d0a419ULL       /* ... and out (+2) */
#define SKIN_RET_IN 0x81b56120ULL         /* the return addresses after the two timer calls */
#define SKIN_RET_OUT 0x81b56434ULL
#define SKIN_FRAME 0xf0u                  /* the function's frame: sp = entry sp - 0xf0, x29 = entry sp - 0x50 */
#define SKIN_FP 0x50u
#define SKIN_MAX_N 16384u                 /* elements; a count above it is declined */

static const uint64_t skin_tbl[5] = {0x83e405d0ULL, 0x83e41130ULL, 0x83e409d0ULL, 0x83e40020ULL, 0x83e40130ULL};   /* (the guest's constants, read at the call) */

static struct {
    int on;
    A64Fn translated;
    volatile LONG64 calls, answered, d_fpcr, d_setup, d_overlap, d_value, elements;
} skin = {0};
static volatile LONG started;
static _Thread_local float *buf;
static _Thread_local size_t bufcap;   /* floats */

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

/* ---- skin: 0x81b56000(x0 elements, x1 their end, x3 {output pointer, count}) ----
   Results: no register (the function returns what its closing timer call returned, or 0: x0 is set so); memory: the count word at x3 + 8 (written
   only when it differs, as the guest does) and the output array. The guest saves and restores x19-x25, x29, x30; its frame (entry sp - 0xf0 ..
   entry sp) is dead data. Order: the values are computed first from untouched memory (nothing stored), then the phive timer's two calls around
   the stores, as the guest (and hl_math.c's cloth units) call them. */
static int native_skin(Ctx *c, void *user) {
    (void)user;
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&skin.d_fpcr); return 0; }
    const uint64_t x0 = c->x[0], x1 = c->x[1], x3 = c->x[3];
    if (x1 < x0 || ((x1 - x0) >> 6) > SKIN_MAX_N) { InterlockedIncrement64(&skin.d_setup); return 0; }
    const uint32_t w21 = (uint32_t)((x1 - x0) >> 6);
    const uint32_t ne = w21 ? w21 : 1;   /* the guest always does element 0 */
    const uint64_t ctx = G64(c->tpidr_el0 + 0x20);
    const uint64_t obj = G64(SKIN_OBJ_PTR);
    const uint64_t outp = x3 ? G64(x3) : 0;
    if (!ctx || !obj || !outp || *(const uint8_t *)GP(G64(SKIN_PROFILER_FLAG))) { InterlockedIncrement64(&skin.d_setup); return 0; }
    /* the buffers: the written ones (the output array, the count word) against everything the function reads */
    {
        const uint64_t on = (uint64_t)ne * 0x20, in = (uint64_t)ne * 0x40;
        int bad = overlaps(outp, on, x0, in) || overlaps(outp, on, obj + 0x60, 16) || overlaps(outp, on, obj + 0x150, 8) ||
                  overlaps(outp, on, x3, 16) || overlaps(x3 + 8, 4, x0, in) || overlaps(x3 + 8, 4, obj + 0x60, 16) ||
                  overlaps(x3 + 8, 4, obj + 0x150, 8) || overlaps(x3 + 8, 4, outp, on);
        for (int i = 0; i < 5 && !bad; i++) bad = overlaps(outp, on, skin_tbl[i], 16) || overlaps(x3 + 8, 4, skin_tbl[i], 16);
        if (bad) { InterlockedIncrement64(&skin.d_overlap); return 0; }
    }
    if (bufcap < (size_t)ne * 8) {
        free(buf);
        bufcap = (size_t)ne * 8 < 1024 ? 1024 : (size_t)ne * 8;
        buf = (float *)malloc(bufcap * sizeof(float));
        if (!buf) { bufcap = 0; InterlockedIncrement64(&skin.d_setup); return 0; }
    }
    const uint8_t *tp[5];
    for (int i = 0; i < 5; i++) tp[i] = (const uint8_t *)GP(skin_tbl[i]);
    if (hl_b2g4c_skin_pose((const uint8_t *)GP(x0), ne, (const uint8_t *)GP(obj + 0x60), (const uint8_t *)GP(obj + 0x150), tp,
                           (c->fpcr & FPCR_FZ) != 0, buf)) {
        InterlockedIncrement64(&skin.d_value);
        return 0;
    }
    /* committed. The phive timer's begin: the guest's frame, its arguments */
    const uint64_t sp0 = c->x[31], fp0 = c->x[29], lr0 = c->x[30];
    const uint64_t P = G64(ctx + 0x3e0);
    if (P) {
        c->x[31] = sp0 - SKIN_FRAME;
        c->x[29] = sp0 - SKIN_FP;
        c->x[30] = SKIN_RET_IN;
        c->x[0] = P;
        c->x[1] = SKIN_NAME_IN;
        c->x[2] = SKIN_NAME_IN + 0x18;
        a64_icall(c, 0x800430a0ULL);
    }
    if (G32(x3 + 8) != w21) hl_replay_store(x3 + 8, &w21, 4);
    hl_replay_store(outp, buf, ne * 0x20);
    /* the timer's end: read again from the thread's context, as the guest does (no context: nothing, x0 = 0) */
    const uint64_t ctx2 = G64(c->tpidr_el0 + 0x20);
    const uint64_t P2 = ctx2 ? G64(ctx2 + 0x3e0) : 0;
    if (P2) {
        c->x[31] = sp0 - SKIN_FRAME;
        c->x[29] = sp0 - SKIN_FP;
        c->x[30] = SKIN_RET_OUT;
        c->x[0] = P2;
        c->x[1] = SKIN_NAME_OUT;
        c->x[2] = SKIN_NAME_OUT + 2;
        a64_icall(c, 0x800431c8ULL);
    } else
        c->x[0] = 0;
    c->x[31] = sp0;
    c->x[29] = fp0;
    c->x[30] = lr0;
    c->fpsr |= FPSR_IXC;
    InterlockedAdd64(&skin.elements, ne);
    return 1;
}

static void replay_describe(const Ctx *c0, char *buf2, size_t n, void *user) {
    (void)user;
    snprintf(buf2, n, "elements %llu, out %#llx", (unsigned long long)((c0->x[1] - c0->x[0]) >> 6), (unsigned long long)c0->x[3]);
}

/* the replay check (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x81b56000 in a check build. No result register (a function
   whose x0 is its timer call's answer, unused by its 60 callers: they overwrite it at once). */
HL_REPLAY_UNIT(skin_replay, SKIN_GUEST, "skinpose", native_skin, NULL, 0, 0, 0, replay_describe)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (skin.calls)
        hos_log("hl b2g4c: skinpose: calls %lld native %lld (%lld elements) declined %lld (fpcr %lld, setup %lld, overlap %lld, value %lld)", (long long)skin.calls,
                (long long)skin.answered, (long long)skin.elements, (long long)(skin.d_fpcr + skin.d_setup + skin.d_overlap + skin.d_value),
                (long long)skin.d_fpcr, (long long)skin.d_setup, (long long)skin.d_overlap, (long long)skin.d_value);
}

extern volatile int hl_gate_on_81b56000;
static int mode = 1;
__attribute__((constructor)) static void hl_b2g4c_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2G4C");
    skin.on = mode != 0 && chosen && chosen[0] && listed(chosen, "skin");
    const char *o = getenv("HL_B2G4C_SKIN");
    if (o && o[0]) skin.on = atoi(o) != 0 && mode != 0;
    hl_gate_on_81b56000 = skin.on || hl_replay_wanted(&skin_replay);   /* (hl_math.c's gates_extra() sets it again, from hl_b2g4c_on()) */
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    skin.translated = hl_translated(SKIN_GUEST);
    if (!hl_supported_build() || !skin.translated) skin.on = 0;
    hl_gate_on_81b56000 = skin.on || hl_replay_wanted(&skin_replay);
    hos_log("hl b2g4c: skinpose %s%s", skin.on ? "native" : "off", hl_supported_build() ? "" : " (not the build the native engine's addresses are of)");
    atexit(report_at_exit);
    started = 1;
}

/* 0x81b56000 already has its gate in hl_math.c (HL_MATH_TIME's timer: hash dfcd61aa21a2630d, one gate a function): that line calls
   hl_b2g4c_gate first, and hl_math.c's gates_extra() raises hl_gate_on_81b56000 when hl_b2g4c_on() says so. The hash is that file's own
   (TO RETAKE by the integrator with the others from the one check build's lift). */
int hl_b2g4c_on(void) { return skin.on || hl_replay_wanted(&skin_replay); }
int hl_b2g4c_gate(Ctx *c) {
    if (hl_replay_wanted(&skin_replay) && hl_replay_gate(&skin_replay, c)) return 1;
    if (!skin.on) return 0;
    if (started != 1) start();
    if (!skin.on) return 0;
    InterlockedIncrement64(&skin.calls);
    const int done = native_skin(c, NULL);
    if (done) InterlockedIncrement64(&skin.answered);
    report(0);
    return done;
}
