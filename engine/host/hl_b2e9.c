// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, RESCUE5 (Sonnet): units of the rescue list answered natively. Notes: docs/native-engine/b2-rescue5.md.

   0x8025bcc0  "view"  x0 a camera-like record (flags +0x5f8 bit 2 / byte +0x5f0 bit 0 say whether it does anything), x1 -> two output pointers (x20, x21).
               The translated callee 0x8025b910 makes the 4x4 block (kept translated, called back); the unit then inverts it and the record's 3x4
               block, maps the eight clip-box corners, and fills x21's centres / radii and x20's packed 16-bit and byte fields (hl/math/ViewVolume.h).

   HL_B2E9=view|all    the unit native;  HL_B2E9_VIEW=0|1 on / off;  HL_MATH=0 turns everything off.  Off by default; the gate hash is a placeholder,
   TO RETAKE by the integrator (nx2/hl_gates.py <gen> --hash 0x8025bcc0). Replay: HL_REPLAY=0x8025bcc0 in a RX_STORE_LOG=1 build.
   A call is declined (the translated function runs) for an FPCR with a bit but FZ set, a guest read outside the guest, an output range that overlaps
   the record or the other output, or a value outside the exact rules (including a zero determinant, where the game runs on stale registers).
   The callee is called (translated) only when its argument's bytes +8 / +9 ask for real work (else it just returns x0 + 12); a decline after a real call
   restores the whole Ctx and runs the callee a second time. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2e9.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

static int on_view;
static volatile LONG started;
static A64Fn t_proj;   /* the translated callee 0x8025b910 (the 4x4 block's maker) */
static volatile LONG64 calls, answered, d_fpcr, d_ptr, d_overlap, d_value, d_after, quick;

static void report(int force);
static void report_at_exit(void) { report(1); }

static int rd(uint64_t a, void *p, uint64_t n) { return hl_game_read(a, p, n); }
static int overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

static float f32at(const uint8_t *b, uint32_t off) { float f; memcpy(&f, b + off, 4); return f; }
static uint32_t u32at(const uint8_t *b, uint32_t off) { uint32_t v; memcpy(&v, b + off, 4); return v; }

#define REC_WIN 0x100u   /* the record bytes the function reads: [+0x100, +0x880) */
#define REC_WIN_LEN 0x780u

static int native_view(Ctx *c, void *user) {
    (void)user;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&d_fpcr); return 0; }
    const uint64_t rec = c->x[0], sp0 = c->x[31];
    uint32_t flags5f8;
    uint8_t b5f0;
    if (!rd(rec + 0x5f8, &flags5f8, 4) || !rd(rec + 0x5f0, &b5f0, 1)) { InterlockedIncrement64(&d_ptr); return 0; }
    if (!(flags5f8 & 4u) && !(b5f0 & 1u)) {   /* nothing to do: the guest returns 0 having stored nothing */
        c->x[0] = 0;
        for (int r = 8; r < 16; r++) memset((uint8_t *)c->vreg[r] + 8, 0, 8); /* the epilogue's ldp d: upper halves zero */
        InterlockedIncrement64(&quick);
        return 1;
    }
    uint64_t outs[2];
    if (!rd(c->x[1], outs, 16)) { InterlockedIncrement64(&d_ptr); return 0; }
    const uint64_t o20 = outs[0], o21 = outs[1];
    uint64_t depth_ptr = 0;
    uint32_t mode = 0;
    float k;
    if (!hl_game_ok(o20, 0x60) || !hl_game_ok(o21, 0x40) || !rd(0x84ca5858ULL, &depth_ptr, 8) || !rd(depth_ptr, &mode, 4) || !rd(0x83e61010ULL, &k, 4)) {
        InterlockedIncrement64(&d_ptr);
        return 0;
    }
    /* the guest stores x21's block, then reads the record and stores x20's: any overlap among the record's read window and the two outputs changes what it reads */
    if (overlaps(o20, 0x60, rec + REC_WIN, REC_WIN_LEN) || overlaps(o21, 0x40, rec + REC_WIN, REC_WIN_LEN) || overlaps(o20, 0x60, o21, 0x40) ||
        overlaps(o20, 0x60, depth_ptr, 4) || overlaps(o21, 0x40, depth_ptr, 4) || overlaps(o20, 0x60, 0x83e61010ULL, 4) || overlaps(o21, 0x40, 0x83e61010ULL, 4)) {
        InterlockedIncrement64(&d_overlap);
        return 0;
    }
    /* the callee 0x8025b910 answers at once (returns x0 + 12, stores only dead stack) unless byte +8 or +9 of its argument is 1: then the unit need not call it
       (a decline stays clean: no register touched). Otherwise it runs translated on the guest's own stack position and a later decline restores the whole Ctx. */
    uint8_t kind[2];
    if (!rd(rec + 0x198 + 8, kind, 2)) { InterlockedIncrement64(&d_ptr); return 0; }
    const int real_call = kind[0] == 1 || kind[1] == 1;
    Ctx saved;
    uint64_t blk = rec + 0x198 + 12;
    if (real_call) {
        saved = *c;
        c->x[31] = sp0 - 0x120;
        c->x[0] = rec + 0x198;
        t_proj(c);
        blk = c->x[0];
        c->x[31] = sp0;
    }
    uint8_t win[REC_WIN_LEN];
    float a[16];
    if (!rd(rec + REC_WIN, win, REC_WIN_LEN) || !rd(blk, a, 64) || overlaps(blk, 64, o20, 0x60) || overlaps(blk, 64, o21, 0x40)) {
        if (real_call) { *c = saved; InterlockedIncrement64(&d_after); } else InterlockedIncrement64(&d_ptr);
        return 0;
    }
#define W(off) (win + ((off) - REC_WIN))
    HlB2E9View p;
    memset(&p, 0, sizeof p);
    memcpy(p.a, a, 64);
    memcpy(p.b, W(0x110), 48);
    p.depth_mode = mode;
    p.flags = u32at(W(0x5f8), 0);
    p.f66c = f32at(W(0x66c), 0); p.f678 = f32at(W(0x678), 0); p.f6a4 = f32at(W(0x6a4), 0); p.f6a8 = f32at(W(0x6a8), 0); p.f6ac = f32at(W(0x6ac), 0);
    p.f6b4 = f32at(W(0x6b4), 0); p.f6b8 = f32at(W(0x6b8), 0); p.f7cc = f32at(W(0x7cc), 0); p.f7d0 = f32at(W(0x7d0), 0); p.f838 = f32at(W(0x838), 0);
    p.f83c = f32at(W(0x83c), 0); p.f840 = f32at(W(0x840), 0); p.f848 = f32at(W(0x848), 0); p.f84c = f32at(W(0x84c), 0); p.f850 = f32at(W(0x850), 0);
    p.f854 = f32at(W(0x854), 0); p.f858 = f32at(W(0x858), 0); p.f85c = f32at(W(0x85c), 0);
    p.w80c = u32at(W(0x80c), 0); p.w810 = u32at(W(0x810), 0); p.w860 = u32at(W(0x860), 0);
    p.b844 = *W(0x844);
    p.k = k;
    p.fz = (c->fpcr & FPCR_FZ) != 0;
    if (hl_b2e9_view(&p) != 1) {
        if (real_call) { *c = saved; InterlockedIncrement64(&d_after); } else InterlockedIncrement64(&d_value);
        return 0;
    }
    /* the guest's stores: x21 (a word and eleven floats), x20 (a constant, a 48-byte copy of the record, eight words) */
    const uint32_t three = 3;
    float v[11];
    memcpy(v, p.mid, 12); v[3] = p.mid_radius; memcpy(v + 4, p.near_c, 12); v[7] = p.far_radius; memcpy(v + 8, p.far_c, 12);
    gstore(o21, &three, 4);
    gstore(o21 + 0x10, v, 44);
    const uint64_t konst = 0xffffffff000000caULL;
    gstore(o20, &konst, 8);
    gstore(o20 + 0x10, W(0x248), 0x30);
    gstore(o20 + 0x40, p.pack, 32);
#undef W
    c->x[0] = 1;
    for (int r = 8; r < 16; r++) memset((uint8_t *)c->vreg[r] + 8, 0, 8); /* the epilogue reloads d8-d15 with ldp d: their upper halves are zero */
    return 1;
}

HL_REPLAY_UNIT(view_replay, 0x8025bcc0ULL, "view", native_view, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (calls)
        hos_log("hl b2e9: view: calls %lld native %lld (nothing to do %lld) declined %lld (fpcr %lld, pointer %lld, overlap %lld, value %lld, after the callee %lld)",
                (long long)calls, (long long)answered, (long long)quick, (long long)(d_fpcr + d_ptr + d_overlap + d_value + d_after), (long long)d_fpcr,
                (long long)d_ptr, (long long)d_overlap, (long long)d_value, (long long)d_after);
}

extern volatile int hl_gate_on_8025bcc0;
static void raise_gate(void) { hl_gate_on_8025bcc0 = on_view || hl_replay_wanted(&view_replay); }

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

__attribute__((constructor)) static void hl_b2e9_switches(void) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2E9");
    on_view = mode != 0 && chosen && chosen[0] && listed(chosen, "view");
    const char *o = getenv("HL_B2E9_VIEW");
    if (o && o[0]) on_view = atoi(o) != 0 && mode != 0;
    raise_gate();
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    t_proj = hl_translated(0x8025b910ULL);
    if (!hl_supported_build() || !t_proj) {
        on_view = 0;
        hos_log("hl b2e9: view off (not the build the native engine's addresses are of)");
    } else {
        hos_log("hl b2e9: view %s", on_view ? "native" : "off");
    }
    raise_gate();
    atexit(report_at_exit);
    started = 1;
}

/* placeholder hash (a hex string starting 00000000b2e9 never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash 0x8025bcc0 */
HL_GATE(8025bcc0, "146a821464f63f13/3025d9a1faddca04") {
    if (started != 1) start();   /* the translated callee is looked up here, before a replay can use it */
    if (hl_replay_wanted(&view_replay) && hl_replay_gate(&view_replay, c)) return 1;
    if (!on_view) return 0;
    InterlockedIncrement64(&calls);
    const int done = native_view(c, NULL);
    if (done) InterlockedIncrement64(&answered);
    report(0);
    return done;
}
