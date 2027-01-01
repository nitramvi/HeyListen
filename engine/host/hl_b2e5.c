// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, RESCUE1 (Sonnet): the game's volume-plane builder at 0x80731c40 answered natively. Notes:
   docs/native-engine/b2-rescue1.md.

   0x80731c40  x0 the plane list (count word at +0x490, 24 entries of 16 bytes from +0x494), x1 a 3x4 float block, x2 a 4x4 float block, x3 an optional
               reference direction (3 floats), w4 bit 0 = also build the edge planes, s0 / s1 the two clip depths. The eight corners of the box through
               both inverses, six face planes (and six edge planes with a reference) merged into the list.

   HL_B2E5=planes|all    the unit native;  HL_B2E5_PLANES=0|1 on / off;  HL_MATH=0 turns everything off.  Off by default; the gate hash is a placeholder,
   TO RETAKE by the integrator (nx2/hl_gates.py <gen> --hash 0x80731c40). Replay: HL_REPLAY=0x80731c40 in a RX_STORE_LOG=1 build.
   A call is declined (nothing stored, the registers as at entry) for an FPCR with a bit but FZ set, a guest read outside the guest, a list count above
   the cap, a corner index out of range, a reference or table that overlaps the list (the guest re-reads them as it writes), a zero determinant (the guest
   then runs on stale registers), or any value outside the exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2e5.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define TABLE_ADDR 0x83f498acULL /* the game's table of six faces x four corner indices (ints, 16 bytes a face) */

static int on;
static volatile LONG started;
static volatile LONG64 calls, answered, d_fpcr, d_ptr, d_overlap, d_range, d_value;

static void report(int force);
static void report_at_exit(void) { report(1); }

static int rd(uint64_t a, void *p, uint64_t n) { return hl_game_read(a, p, n); }
static int overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

static int native_planes(Ctx *c, void *user) {
    (void)user;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&d_fpcr); return 0; }
    const uint64_t x0 = c->x[0], x1 = c->x[1], x2 = c->x[2], x3 = c->x[3];
    HlB2E5Planes p;
    memset(&p, 0, sizeof p);
    int32_t tbl[24];
    if (!rd(x2, p.m4, 64) || !rd(x1, p.m3, 48) || !rd(TABLE_ADDR, tbl, 96) || !rd(x0 + 0x490, &p.count, 4) || !rd(x0 + 0x494, p.e, 24 * 16) ||
        (x3 && !rd(x3, p.ref, 12))) {
        InterlockedIncrement64(&d_ptr);
        return 0;
    }
    if (p.count > 0x18u) { InterlockedIncrement64(&d_range); return 0; }
    for (int i = 0; i < 24; i++)
        if ((uint32_t)tbl[i] > 7u) { InterlockedIncrement64(&d_range); return 0; }
    /* the guest writes the list while it still reads the reference and the table */
    if ((x3 && overlaps(x3, 12, x0 + 0x490, 4 + 24 * 16)) || overlaps(TABLE_ADDR, 96, x0 + 0x490, 4 + 24 * 16)) { InterlockedIncrement64(&d_overlap); return 0; }
    memcpy(p.face, tbl, sizeof p.face);
    memcpy(&p.z_a, c->vreg[1], 4); /* s1: the depth of corners 0, 1, 4, 5 */
    memcpy(&p.z_b, c->vreg[0], 4); /* s0: the depth of corners 2, 3, 6, 7 */
    p.has_ref = x3 != 0;
    p.edges = x3 != 0 && (c->x[4] & 1);
    p.fz = (c->fpcr & FPCR_FZ) != 0;
    if (hl_b2e5_planes(&p) != 1) { InterlockedIncrement64(&d_value); return 0; }
    /* the guest's stores: each entry it wrote (whole, or only its offset lane) and the count word */
    for (int i = 0; i < 24; i++) {
        if (p.dirty[i] & 1) gstore(x0 + 0x494 + (uint64_t)i * 16, p.e[i], 16);
        else if (p.dirty[i] & 2) gstore(x0 + 0x494 + (uint64_t)i * 16 + 12, &p.e[i][3], 4);
    }
    if (p.count_dirty) gstore(x0 + 0x490, &p.count, 4);
    for (int r = 8; r < 16; r++) memset((uint8_t *)c->vreg[r] + 8, 0, 8); /* the epilogue reloads d8-d15 with ldp d: their upper halves are zero */
    return 1;
}

HL_REPLAY_UNIT(planes_replay, 0x80731c40ULL, "planes", native_planes, NULL, 0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (calls)
        hos_log("hl b2e5: planes: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, overlap %lld, range %lld, value %lld)", (long long)calls,
                (long long)answered, (long long)(d_fpcr + d_ptr + d_overlap + d_range + d_value), (long long)d_fpcr, (long long)d_ptr, (long long)d_overlap,
                (long long)d_range, (long long)d_value);
}

extern volatile int hl_gate_on_80731c40;
static void raise_gate(void) { hl_gate_on_80731c40 = on || hl_replay_wanted(&planes_replay); }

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

__attribute__((constructor)) static void hl_b2e5_switches(void) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2E5");
    on = mode != 0 && chosen && chosen[0] && listed(chosen, "planes");
    const char *o = getenv("HL_B2E5_PLANES");
    if (o && o[0]) on = atoi(o) != 0 && mode != 0;
    raise_gate();
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    if (!hl_supported_build()) {
        on = 0;
        hos_log("hl b2e5: planes off (not the build the native engine's addresses are of)");
    } else {
        hos_log("hl b2e5: planes %s", on ? "native" : "off");
    }
    raise_gate();
    atexit(report_at_exit);
    started = 1;
}

/* placeholder hash (a hex string starting 00000000b2e5 never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 0x80731c40 */
HL_GATE(80731c40, "b77017f99895c95a") {
    if (started != 1) start();
    if (hl_replay_wanted(&planes_replay) && hl_replay_gate(&planes_replay, c)) return 1;
    if (!on) return 0;
    InterlockedIncrement64(&calls);
    const int done = native_planes(c, NULL);
    if (done) InterlockedIncrement64(&answered);
    report(0);
    return done;
}
