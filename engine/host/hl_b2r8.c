// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, rescue8: the guest function 0x83647b20 (HOT40 rank 9, the biggest callee under the culling function 0x8009bb80,
   ~0.55 ms a frame in Field; docs/native-engine/b2-rescue8.md). It is in hot_locals_funcs.txt, so a whole-function gate at its entry is fine (never a
   mid-function hook).

   Step 1 (this file today): the RECORDER.
     HL_B2R8_REC=1   every call is observed at the gate (then the translation runs: the gate answers 0 and the Ctx is untouched): the owner object's vtable and the
                     targets of its slots +0x1e8 (element count) and +0x1f0 (element accessor), the element count the +0x1e8 accessor answers (it is RUN, on a saved
                     Ctx, below the entry sp: a getter; a diagnostic switch, not for a normal run), the number of objects, the first instruction words of each
                     target (so that a trivial getter shows), the flags of the call and of the first objects, and whether the guest's default cells match the
                     virtuals the function compares them with. One report line group every 10 s and at exit ("hl b2r8 rec: ..."): the first line says FIXED when a
                     single (vtable, +0x1e8, +0x1f0) key was seen in every call. Works in any build; no check build needed. The pointer cells the function calls
                     through (cache maintenance, profiler scope) and the default cells are logged once at the first call.
     HL_B2R8_REC_OBJ=n  objects scanned per call for the per-object tallies (default 16, 0 = none)
   The gate's hash is a placeholder (TO RETAKE from the integrator's lift: python -I nx2/hl_gates.py <gen> --hash 83647b20; until then the lift leaves the
   function alone and the switch does nothing). */
#include "hl_host.h"
#include "hl_guest.h"
#include "hl_b2r8_rec.h"
#include "hl_replay.h"
#include "hl_b2r8_body.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define B8_GUEST 0x83647b20ULL

static int rec_on, rec_obj = 16;
static volatile LONG started, lock_;
static volatile LONG64 last_report;
static B8Rec rec;
static int cells_logged;

static void lock(void) { while (InterlockedCompareExchange(&lock_, 1, 0)) Sleep(0); }
static void unlock(void) { InterlockedExchange(&lock_, 0); }

static uint64_t g64(uint64_t a) { uint64_t v = 0; return hl_game_read(a, &v, 8) ? v : 0; }
static uint32_t g32(uint64_t a) { uint32_t v = 0; return hl_game_read(a, &v, 4) ? v : 0; }
static uint32_t g16(uint64_t a) { uint16_t v = 0; return hl_game_read(a, &v, 2) ? v : 0; }

static void report(int force) {
    const int64_t now = hos_now_ns(), was = last_report;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last_report, now, was) != was)) return;
    static char buf[16384];
    lock();
    if (rec.calls) b8_format(&rec, buf, (int)sizeof buf);
    else buf[0] = 0;
    unlock();
    /* (hos_log's own buffer is 1 KB: one call a line) */
    for (char *p = buf; *p;) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        hos_log("%s", p);
        if (!e) break;
        p = e + 1;
    }
}
static void report_at_exit(void) { report(1); }

/* one-off: the cells the function calls through (the double dereference is how the guest loads them) and its default cells (the value is the default target) */
static void log_cells(void) {
    static const uint64_t pp[] = {0x84cad820ULL, 0x84cadbd8ULL, 0x84cadbd0ULL, 0x84cad828ULL, 0x84cad808ULL, 0x84cad800ULL, 0x84cad810ULL, 0x84cad818ULL};
    static const uint64_t def[] = {0x84cb5d20ULL, 0x84cb56e0ULL, 0x84cb4fa8ULL, 0x84caa3e8ULL, 0x84caa3e0ULL};
    char line[512];
    int n = snprintf(line, sizeof line, "hl b2r8 rec: pointer cells (cell -> function):");
    for (unsigned i = 0; i < sizeof pp / sizeof *pp; i++) n += snprintf(line + n, sizeof line - n, " %#llx->%#llx", (unsigned long long)pp[i], (unsigned long long)g64(g64(pp[i])));
    hos_log("%s", line);
    n = snprintf(line, sizeof line, "hl b2r8 rec: default cells (cell = value):");
    for (unsigned i = 0; i < sizeof def / sizeof *def; i++) n += snprintf(line + n, sizeof line - n, " %#llx=%#llx", (unsigned long long)def[i], (unsigned long long)g64(def[i]));
    hos_log("%s", line);
}

static void read_words(uint64_t a, uint32_t *w) {
    for (int i = 0; i < 8; i++) w[i] = hl_game_in_main(a) ? g32(a + 4u * (unsigned)i) : 0;
}

/* observe one call at its entry: x0 the owner, x1 the frame record, w2, x3, w4 flags, w5 class. Nothing is written to the guest; the Ctx is as it came. */
static void observe(Ctx *c) {
    const uint64_t owner = c->x[0];
    const uint64_t vt = g64(owner);
    const uint64_t t_cnt = vt ? g64(vt + 0x1e8) : 0, t_elem = vt ? g64(vt + 0x1f0) : 0;
    int have = 0;
    int32_t ecnt = 0;
    if (t_cnt && hl_game_in_main(t_cnt)) {
        uint64_t arg[1] = {owner}, ret = 0;
        const uint64_t sp = (c->x[31] - 0x800) & ~0xfull;
        if (hl_game_call(c, t_cnt, sp, arg, 1, &ret)) { have = 1; ecnt = (int32_t)(uint32_t)ret; }
    }
    const uint64_t lst = g64(owner + 0x48);
    const uint32_t nobj = lst ? g16(lst + 0x24) : 0;
    const uint64_t arr = lst ? g64(lst + 0x10) : 0;
    const uint32_t w4 = (uint32_t)c->x[4];
    const uint64_t vt90 = g64(owner + 0x90);
    const uint64_t t90 = vt90 ? g64(vt90 + 0x10) : 0;
    const uint64_t d90 = g64(0x84cb5d20ULL), d1 = g64(0x84cb56e0ULL), d2 = g64(0x84cb4fa8ULL);
    int64_t scanned = 0, b6 = 0, b5 = 0, b0 = 0, b3 = 0, b9 = 0, v1 = 0, v2 = 0, vo = 0, vn = 0;
    for (uint32_t i = 0; i < nobj && (int)i < rec_obj && arr; i++) {
        const uint64_t o = g64(arr + 8ull * i);
        if (!o) continue;
        const uint32_t f = g16(o + 0x86);
        scanned++; b6 += f >> 6 & 1; b5 += f >> 5 & 1; b0 += f & 1; b3 += f >> 3 & 1; b9 += f >> 9 & 1;
        const uint64_t p = g64(o + 0x10), pv = p ? g64(p) : 0, t = pv ? g64(pv + 0x28) : 0;
        if (!t) vn++; else if (t == d1) v1++; else if (t == d2) v2++; else vo++;
    }
    lock();
    rec.calls++;
    B8Key *k = b8_key(&rec, vt, t_cnt, t_elem);
    if (k) {
        if (!k->words) { read_words(t_cnt, k->w_cnt); read_words(t_elem, k->w_elem); k->words = 1; }
        b8_note(k, have, ecnt, nobj);
    }
    rec.flag4_set += w4 >> 4 & 1; rec.flag5_set += w4 >> 5 & 1;
    if (t90 && t90 == d90) rec.slot90_default++; else rec.slot90_other++;
    rec.objs_total += nobj; rec.objs_zero_calls += nobj == 0;
    rec.o_scanned += scanned; rec.o_bit6 += b6; rec.o_bit5 += b5; rec.o_bit0 += b0; rec.o_bit3 += b3; rec.o_bit9 += b9;
    rec.o_v28_def1 += v1; rec.o_v28_def2 += v2; rec.o_v28_other += vo; rec.o_v28_none += vn;
    unlock();
    if (!cells_logged) { cells_logged = 1; log_cells(); }
    report(0);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    if (rec_on && (!hl_supported_build() || !hl_translated(B8_GUEST))) rec_on = 0;
    hos_log("hl b2r8: 0x83647b20 recorder %s", rec_on ? "ON (HL_B2R8_REC: the accessor targets and element counts are logged; the translation runs)" : "off");
    if (rec_on) atexit(report_at_exit);
    started = 1;
}

/* the native body (host/hl_b2r8_body.h) exists ONLY for the replay check (HL_REPLAY=0x83647b20 in a check build) until its layers cover every path of the
   function: a decline after a store is a corruption, so there is no production path here (docs/native-engine/b2-rescue8.md, "bail sites") */
static int native_replayed(Ctx *c, void *user) {
    (void)user;
    int why = 0;
    return b2r8_body(c, NULL, &why);
}
HL_REPLAY_UNIT(b8_unit, 0x83647b20ULL, "0x83647b20", native_replayed, NULL, HLR_X0, 0, 0, NULL)

extern volatile int hl_gate_on_83647b20;
__attribute__((constructor)) static void hl_b2r8_switches(void) {
    const char *r = getenv("HL_B2R8_REC");
    rec_on = r && r[0] && atoi(r) != 0;
    const char *o = getenv("HL_B2R8_REC_OBJ");
    if (o && o[0]) rec_obj = atoi(o);
    if (rec_obj < 0) rec_obj = 0;
    hl_gate_on_83647b20 = rec_on || hl_replay_wanted(&b8_unit);
}

/* placeholder hash, TO RETAKE (the lift leaves the function alone until it is the lift's) */
HL_GATE(83647b20, "9b62812dd9ed1b7f/217ebd45cd28ea46") {
    if (__builtin_expect(started != 1, 0)) start();
    if (hl_replay_wanted(&b8_unit) && hl_replay_gate(&b8_unit, c)) return 1;   /* (a check build only) */
    if (rec_on) observe(c);
    return 0;
}
