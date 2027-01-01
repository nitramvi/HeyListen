// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) The generic write-log replay (hl_replay.h; docs/native-engine/replay.md). Extracted from CLOTH2's
   hl_integrate.c: any gated unit can be checked exactly, calls into translated callees included.

   One replayed call, in steps:
     1  the translation runs on a copy of the registers with the thread's store log on (the lift logs every store: address, size, old, new);
     2  every logged byte is put back to its first old value (the rewind); the registers go back to the entry's;
     3  the native runs on them with the log on again: the lift logs what the translated callees store, hl_replay_store what the native stores;
     4  compared: every byte the translation wrote (below the entry sp and above it by at most 32 KB is dead stack, skipped), every
        store of the native against the translation's set (outside = a store to a byte the translation did not write), x19..x30,
        sp, d8..d15, FPCR, FPSR (the IXC bit apart), and the result registers the unit names;
     5  the native's stores are undone (newest first), the translation's final bytes and registers are put back: the game sees the translation.
   While it runs, thread-local hl_replay_nest is 1 and every HL_GATE of the thread answers 0 (hl_host.h): a nested native unit would
   store without being logged, so inner units run translated. Not logged, so not checked: atomics, stores of the host's own code (the
   SDK mutex), another thread's concurrent writes (those are clobbered by the rewind: check data the function owns). */
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>

#if defined(A64_STORE_LOG)
extern _Thread_local uint32_t a64_slog_on;
void a64_slog_rec(uint64_t a, uint32_t n, uint64_t v);
void hl_slog_reset(void);
const void *hl_slog_stores(uint32_t *n, uint32_t *over);
typedef struct { uint64_t a, old, nw; uint32_t n; } sl_ent;

#define FPSR_IXC 0x10ull
#define MAX_UNITS 128
#define MAX_BYTES (1u << 22)   /* distinct bytes a call may write and still be replayed (16 bytes of table each) */

_Thread_local int hl_replay_nest;
static _Thread_local int recording;
static HlReplayUnit *units[MAX_UNITS];
static int nunits;
static int parsed, want_all, want_n, control_all, every = 1, max_log = 12;
static uint64_t want[MAX_UNITS];
static int64_t report_ns = 60 * 1000000000LL;
static volatile int64_t last_report;
static volatile int64_t n_nested;   /* gates that answered 0 because a replay was running on the thread */
static volatile int atexit_set;

void hl_replay_nested_note(void) { __atomic_fetch_add(&n_nested, 1, __ATOMIC_RELAXED); }

void a64_slog_rec2(uint64_t a, uint32_t n, uint64_t old, uint64_t nw);   /* (host/hl_storelog.c: a store whose old value is given) */

#define ADD(f) __atomic_fetch_add(&(f), 1, __ATOMIC_RELAXED)
#define ADDN(f, k) __atomic_fetch_add(&(f), (int64_t)(k), __ATOMIC_RELAXED)

/* ---- (REPLAY2) callee records and the atomic log of one replayed call ---- */
typedef struct { const HlBoundary *b; uint64_t x[8], rx[8], rv[2][2]; uint32_t s0, s1; } BRec;
typedef struct { uint8_t kind; uint32_t size, seq; uint64_t a, old, nw; } AEv;   /* kind 0: load-exclusive alone, 1: read-modify-write, 2: one inside a boundary callee (not answered to the native) */
static _Thread_local struct {
    int phase;      /* 0: no replay, 1: the translation runs (recording), 2: the native runs (answering) */
    HlReplayUnit *u;
    int depth;      /* > 0 while a boundary callee runs for real in phase 1 */
    BRec *br; size_t nbr, capbr, bcur;
    sl_ent *rs; size_t nrs, caprs;
    AEv *ae; size_t nae, capae, acur;
    int pend, wait, racy, unsup, over, unlisted, bmis, bargs, amis;
} R;

static void *grow(void *p, size_t *cap, size_t need, size_t esz) {
    if (need <= *cap) return p;
    size_t nc = *cap ? *cap * 2 : 64;
    while (nc < need) nc *= 2;
    void *q = realloc(p, nc * esz);
    if (!q) return NULL;
    *cap = nc;
    return q;
}
static int listed(const HlBoundary *b) {
    if (!R.u) return 0;
    for (const HlBoundary *const *l = R.u->bounds; l && *l; l++) if (*l == b) return 1;
    return 0;
}

static int bd_core(const HlBoundary *b, Ctx *c, A64Fn fn) {
    if (R.phase == 1) {
        if (R.depth || !fn) return 0;   /* inside a recorded callee: it runs as part of that record */
        uint32_t n0 = 0, o0 = 0, n1 = 0, o1 = 0;
        hl_slog_stores(&n0, &o0);
        BRec r;
        memset(&r, 0, sizeof r);
        memcpy(r.x, c->x, sizeof r.x);
        R.depth = 1;
        fn(c);
        R.depth = 0;
        const sl_ent *log = (const sl_ent *)hl_slog_stores(&n1, &o1);
        if (o1 || !log) { R.over = 1; return 1; }
        r.b = b;
        for (int i = 0; i < 8; i++) if (b->ret_x >> i & 1) r.rx[i] = c->x[i];
        for (int i = 0; i < 2; i++) if (b->ret_v >> i & 1) memcpy(r.rv[i], c->vreg[i], 16);
        BRec *nb = (BRec *)grow(R.br, &R.capbr, R.nbr + 1, sizeof(BRec));
        sl_ent *ns = (sl_ent *)grow(R.rs, &R.caprs, R.nrs + (n1 - n0) + 1, sizeof(sl_ent));
        if (!nb || !ns) { R.over = 1; return 1; }
        R.br = nb; R.rs = ns;
        r.s0 = (uint32_t)R.nrs;
        for (uint32_t k = n0; k < n1; k++) R.rs[R.nrs++] = log[k];
        r.s1 = (uint32_t)R.nrs;
        R.br[R.nbr++] = r;
        if (b->kind == HLB_WAIT) R.wait = 1;
        ADD(R.u->n.bd_calls);
        return 1;
    }
    /* phase 2: answered from the record, the callee does not run */
    if (R.bcur >= R.nbr || R.br[R.bcur].b != b) {
        R.bmis++;   /* a call the translation did not make here (or in another order): not consumed; the results are zero */
        for (int i = 0; i < 8; i++) if (b->ret_x >> i & 1) c->x[i] = 0;
        return 1;
    }
    const BRec *r = &R.br[R.bcur++];
    for (uint32_t i = 0; i < b->nargs && i < 8; i++) if (c->x[i] != r->x[i]) { R.bargs++; break; }
    for (uint32_t k = r->s0; k < r->s1; k++) {
        const sl_ent *e = &R.rs[k];
        a64_slog_rec(e->a, e->n, e->nw);
        memcpy(GP(e->a), &e->nw, e->n);
        HOS_WRITTEN(GP(e->a), e->n);
    }
    for (int i = 0; i < 8; i++) if (b->ret_x >> i & 1) c->x[i] = r->rx[i];
    for (int i = 0; i < 2; i++) if (b->ret_v >> i & 1) memcpy(c->vreg[i], r->rv[i], 16);
    return 1;
}

int hl_replay_boundary_gate(const HlBoundary *b, Ctx *c) {
    if (!R.phase || !listed(b) || !hl_supported_build()) return 0;
    return bd_core(b, c, R.phase == 1 ? hl_translated(b->guest) : NULL);
}

/* the HL_GATE macro (hl_host.h) asks first, while a replay runs: a gate whose function the unit lists as a boundary is recorded or answered instead of declining */
int hl_replay_nested_gate(uint64_t guest, Ctx *c) {
    if (!R.phase || !R.u) return 0;
    for (const HlBoundary *const *l = R.u->bounds; l && *l; l++)
        if ((*l)->guest == guest && !(*l)->vslot) return hl_replay_boundary_gate(*l, c);
    return 0;
}

/* the lifted indirect calls (nx2/rtgen.py A64_ICALL, a check build): a virtual boundary, or a boundary reached through a pointer */
int a64_slog_icall(Ctx *c, uint64_t t) {
    if (!R.phase || !R.u) return 0;
    for (const HlBoundary *const *l = R.u->bounds; l && *l; l++) {
        const HlBoundary *b = *l;
        uint64_t g = b->guest;
        if (b->vslot) {
            uint64_t tab = 0;
            memcpy(&tab, GP(b->vslot), 8);
            if (!tab || (tab >> 32)) continue;
            memcpy(&g, GP(tab + b->voff), 8);
        }
        if (g == t && hl_supported_build()) return bd_core(b, c, R.phase == 1 ? hl_translated(t) : NULL);
    }
    return 0;
}

/* the lifted exclusives (nx2/rtgen.py A64_ALOG): kind 0 load-exclusive, 1 store-exclusive that succeeded, 2 failed, 3 pair form, 4 clrex */
void a64_slog_atomic(uint32_t kind, uint64_t a, uint32_t n, uint64_t old, uint64_t nw) {
    if (!R.phase) return;
    uint32_t cnt = 0, ov = 0;
    if (kind == 4) { R.pend = -1; return; }
    if (R.phase == 2) {   /* a translated callee the unit did not list takes an atomic a second time */
        if (kind == 1) { a64_slog_rec2(a, n, old, nw); R.unlisted++; }
        else if (kind == 3) R.unlisted++;
        return;
    }
    if (kind == 3) { if (!R.depth) R.unsup = 1; return; }
    if (kind == 2) { if (!R.depth) R.racy = 1; R.pend = -1; return; }
    hl_slog_stores(&cnt, &ov);
    if (kind == 0 || kind == 5) {   /* (5: a failed compare-exchange of an LSE instruction: a load that no store follows, never paired) */
        if (R.depth) return;
        AEv *e = (AEv *)grow(R.ae, &R.capae, R.nae + 1, sizeof(AEv));
        if (!e) { R.over = 1; return; }
        R.ae = e;
        R.ae[R.nae] = (AEv){0, n, cnt, a, old, 0};
        R.pend = kind == 0 ? (int)R.nae : -1;
        R.nae++;
        return;
    }
    /* kind 1: a store in the store log (so that the rewind, the byte compare and the aftermath cover it), and an event */
    AEv *e = (AEv *)grow(R.ae, &R.capae, R.nae + 1, sizeof(AEv));
    if (!e) { R.over = 1; return; }
    R.ae = e;
    a64_slog_rec2(a, n, old, nw);
    if (!R.depth && R.pend >= 0 && R.ae[R.pend].a == a && R.ae[R.pend].size == n && R.ae[R.pend].kind == 0) {
        R.ae[R.pend].kind = 1; R.ae[R.pend].nw = nw; R.ae[R.pend].seq = cnt;
    } else {
        R.ae[R.nae++] = (AEv){(uint8_t)(R.depth ? 2 : 1), n, cnt, a, old, nw};
    }
    R.pend = -1;
}

static uint64_t real_load(uint64_t a, uint32_t size) {
    switch (size) {
    case 1: return __atomic_load_n((uint8_t *)GP(a), __ATOMIC_SEQ_CST);
    case 2: return __atomic_load_n((uint16_t *)GP(a), __ATOMIC_SEQ_CST);
    case 4: return __atomic_load_n((uint32_t *)GP(a), __ATOMIC_SEQ_CST);
    default: return __atomic_load_n((uint64_t *)GP(a), __ATOMIC_SEQ_CST);
    }
}
static int real_cas(uint64_t a, uint32_t size, uint64_t expected, uint64_t desired) {
    int ok;
#define RCAS(T) { T e = (T)expected; ok = __atomic_compare_exchange_n((T *)GP(a), &e, (T)desired, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
    switch (size) { case 1: RCAS(uint8_t) break; case 2: RCAS(uint16_t) break; case 4: RCAS(uint32_t) break; default: RCAS(uint64_t) break; }
#undef RCAS
    if (ok) HOS_WRITTEN(GP(a), size);
    return ok;
}
static uint64_t apply_op(uint64_t o, int op, uint64_t v, uint32_t size) {
    const uint64_t r = op == HLA_ADD ? o + v : op == HLA_SUB ? o - v : op == HLA_AND ? o & v : op == HLA_OR ? o | v : op == HLA_XOR ? o ^ v : v;
    return size >= 8 ? r : r & ((1ull << (8 * size)) - 1);
}
static const AEv *next_ev(void) {
    while (R.acur < R.nae) {
        const AEv *e = &R.ae[R.acur++];
        if (e->kind != 2) return e;
    }
    return NULL;
}
uint64_t hl_replay_atomic_load(uint64_t a, uint32_t size) {
    const uint64_t v = real_load(a, size);
    if (R.phase != 2) return v;
    const AEv *e = next_ev();
    if (!e || e->kind != 0 || e->a != a || e->size != size || e->old != v) R.amis++;
    return v;
}
int hl_replay_atomic_cas(uint64_t a, uint32_t size, uint64_t expected, uint64_t desired, uint64_t *old) {
    if (R.phase != 2) {
        for (;;) {
            const uint64_t o = real_load(a, size);
            if (o != (size >= 8 ? expected : expected & ((1ull << (8 * size)) - 1))) { if (old) *old = o; return 0; }
            if (real_cas(a, size, o, desired)) { if (old) *old = o; return 1; }
        }
    }
    const AEv *e = next_ev();
    const uint64_t o = real_load(a, size);
    const int ok = o == (size >= 8 ? expected : expected & ((1ull << (8 * size)) - 1));
    if (!e || e->a != a || e->size != size || e->old != o) R.amis++;
    else if (ok ? (e->kind != 1 || e->nw != (size >= 8 ? desired : desired & ((1ull << (8 * size)) - 1))) : e->kind != 0) R.amis++;
    if (ok) {
        if (real_cas(a, size, o, desired)) a64_slog_rec2(a, size, o, size >= 8 ? desired : desired & ((1ull << (8 * size)) - 1));
        else R.amis++;
    }
    if (old) *old = o;
    return ok;
}
uint64_t hl_replay_atomic_rmw(uint64_t a, uint32_t size, int op, uint64_t v) {
    if (R.phase != 2) {
        for (;;) {
            const uint64_t o = real_load(a, size);
            if (real_cas(a, size, o, apply_op(o, op, v, size))) return o;
        }
    }
    const AEv *e = next_ev();
    const uint64_t o = real_load(a, size), nw = apply_op(o, op, v, size);
    if (!e || e->kind != 1 || e->a != a || e->size != size || e->old != o || e->nw != nw) R.amis++;
    if (real_cas(a, size, o, nw)) a64_slog_rec2(a, size, o, nw);
    else R.amis++;
    return o;
}

#define ADD(f) __atomic_fetch_add(&(f), 1, __ATOMIC_RELAXED)
#define ADDN(f, k) __atomic_fetch_add(&(f), (int64_t)(k), __ATOMIC_RELAXED)

/* HL_REPLAY=<addresses | all> (a check build, RX_STORE_LOG=1): the guest functions whose native unit is replayed against the translation on every call
   (hex, 0x optional, separated by commas, spaces or semicolons); HL_REPLAY_CONTROL=1 runs the translation twice instead (the method's own noise);
   HL_REPLAY_EVERY=n replays one call in n; HL_REPLAY_LOG=n logs the first n mismatches of a unit (default 12); HL_REPLAY_REPORT_S=n seconds
   between the counter lines (default 60; also at exit). docs/native-engine/replay.md. Idempotent (constructors run in any order). */
static void parse_env(void) {
    if (parsed) return;
    parsed = 1;
    const char *r = getenv("HL_REPLAY"), *ctl = getenv("HL_REPLAY_CONTROL"), *ev = getenv("HL_REPLAY_EVERY"), *lg = getenv("HL_REPLAY_LOG"),
               *rs = getenv("HL_REPLAY_REPORT_S");
    control_all = ctl && atoi(ctl) > 0;
    if (ev && atoi(ev) > 1) every = atoi(ev);
    if (lg && atoi(lg) >= 0 && lg[0]) max_log = atoi(lg);
    if (rs && atoi(rs) > 0) report_ns = (int64_t)atoi(rs) * 1000000000LL;
    if (!r || !r[0]) return;
    if (!strcmp(r, "all") || !strcmp(r, "ALL")) { want_all = 1; return; }
    const char *p = r;
    while (*p) {
        while (*p == ',' || *p == ' ' || *p == ';' || *p == '\t') p++;
        if (!*p) break;
        char *end;
        const unsigned long long v = strtoull(p, &end, 16);   /* (base 16: "0x" is accepted, a bare 8003dac0 too) */
        if (end == p) { p++; continue; }
        if (want_n < MAX_UNITS) want[want_n++] = v;
        p = end;
    }
}

static void at_exit(void) { hl_replay_report(1); }

static void arm_bounds(const HlReplayUnit *u) {
    for (const HlBoundary *const *l = u->bounds; l && *l; l++) if ((*l)->gate_on) *(*l)->gate_on = 1;   /* (the lifted gates of the boundaries it lists) */
}

void hl_replay_register(HlReplayUnit *u) {
    parse_env();
    if (nunits < MAX_UNITS) units[nunits++] = u;   /* (constructors: one thread) */
    int w = want_all;
    for (int i = 0; i < want_n; i++) w |= want[i] == u->guest;
    if (w) { u->wanted = 1; u->control |= control_all; arm_bounds(u); }
    if (u->wanted && !atexit_set) { atexit_set = 1; atexit(at_exit); }
}

void hl_replay_enable(HlReplayUnit *u, int control) {
    parse_env();
    u->wanted = 1;
    u->control |= control != 0;
    arm_bounds(u);
    if (!atexit_set) { atexit_set = 1; atexit(at_exit); }
}

/* a native store: logged (address, size, old, new) while this thread's native is replayed, then done */
void hl_replay_store(uint64_t a, const void *p, uint32_t n) {
    if (recording) {
        const uint8_t *s = (const uint8_t *)p;
        for (uint32_t o = 0; o < n; o += 8) {
            const uint32_t k = n - o < 8 ? n - o : 8;
            uint64_t v = 0;
            memcpy(&v, s + o, k);
            a64_slog_rec(a + o, k, v);
        }
    }
    memcpy(GP(a), p, n);
    HOS_WRITTEN(GP(a), n);
}

typedef struct { uint64_t a; uint32_t seq; uint8_t oldb, newb, fin; } Bt;
static _Thread_local Bt *tb;
static _Thread_local size_t tb_cap;

static int cmp_bt(const void *x, const void *y) {
    const Bt *a = x, *b = y;
    if (a->a != b->a) return a->a < b->a ? -1 : 1;
    return a->seq < b->seq ? -1 : a->seq > b->seq;
}
static int find_addr(const Bt *t, uint32_t n, uint64_t a) {
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        const uint32_t m = (lo + hi) / 2;
        if (t[m].a < a) lo = m + 1; else hi = m;
    }
    return lo < n && t[lo].a == a ? (int)lo : -1;
}
static int dead(uint64_t a, uint64_t sp) { return a < sp && a + 0x8000 >= sp; }
static uint64_t lo64(const void *v16) { uint64_t r; memcpy(&r, v16, 8); return r; }

/* which registers differ, as text: "x19 x23 d9" */
static int reg_diff(const HlReplayUnit *u, const Ctx *a, const Ctx *b, char *out, size_t cap) {
    int bad = 0;
    size_t len = 0;
#define NOTE(...) do { bad = 1; if (len + 12 < cap) len += (size_t)snprintf(out + len, cap - len, __VA_ARGS__); } while (0)
    out[0] = 0;
    for (int i = 19; i <= 31; i++) if (a->x[i] != b->x[i]) NOTE("x%d ", i);
    for (int i = 0; i < 8; i++) if ((u->ret_x >> i & 1) && a->x[i] != b->x[i]) NOTE("x%d ", i);
    for (int i = 8; i < 16; i++) if (memcmp(a->vreg[i], b->vreg[i], (u->flags & HLR_D_LOW64) ? 8 : 16) != 0) NOTE("v%d ", i);
    for (int i = 0; i < 8; i++) if ((u->ret_v >> i & 1) && memcmp(a->vreg[i], b->vreg[i], 16) != 0) NOTE("v%d ", i);
    if (a->fpcr != b->fpcr) NOTE("fpcr ");
#undef NOTE
    return bad;
}

static void log_first(HlReplayUnit *u, const Ctx *c0, const Ctx *tr, const Ctx *na, const char *regs, int fpsrbad, uint32_t bad, uint32_t out,
                      uint64_t first_out, const Bt *t, uint32_t nd, const uint32_t *badidx, uint32_t nbad) {
    char in[256], desc[200] = "";
    snprintf(in, sizeof in, "x0 %#llx x1 %#llx x2 %#llx x3 %#llx x4 %#llx x5 %#llx x6 %#llx x7 %#llx sp %#llx v0 %#llx v1 %#llx v2 %#llx v3 %#llx fpcr %#llx fpsr %#llx",
             (unsigned long long)c0->x[0], (unsigned long long)c0->x[1], (unsigned long long)c0->x[2], (unsigned long long)c0->x[3],
             (unsigned long long)c0->x[4], (unsigned long long)c0->x[5], (unsigned long long)c0->x[6], (unsigned long long)c0->x[7],
             (unsigned long long)c0->x[31], (unsigned long long)lo64(c0->vreg[0]), (unsigned long long)lo64(c0->vreg[1]),
             (unsigned long long)lo64(c0->vreg[2]), (unsigned long long)lo64(c0->vreg[3]), (unsigned long long)c0->fpcr, (unsigned long long)c0->fpsr);
    if (u->describe) u->describe(c0, desc, sizeof desc, u->user);
    char bytes[360] = "";
    size_t len = 0;
    for (uint32_t k = 0; k < nbad && k < 6; k++) {
        const Bt *b = &t[badidx[k]];
        if (len + 40 < sizeof bytes) len += (size_t)snprintf(bytes + len, sizeof bytes - len, " [%#llx: translated %02x native %02x]", (unsigned long long)b->a, b->fin, *(uint8_t *)GP(b->a));
    }
    (void)nd;
    hos_log("hl replay %s %#llx: MISMATCH bytes %u outside %u (first %#llx) regs [%s] fpsr %d (%#llx vs %#llx): inputs %s%s%s;%s",
            u->name, (unsigned long long)u->guest, bad, out, (unsigned long long)first_out, regs, fpsrbad, (unsigned long long)tr->fpsr,
            (unsigned long long)na->fpsr, in, desc[0] ? " | " : "", desc, bytes);
}

/* a word (an atomic's address and size) as the table has it: first old value and the value after the translation */
typedef struct { uint64_t a, old, fin; uint32_t size; } AWord;
static int in_aword(const AWord *w, uint32_t nw, uint64_t a) {
    for (uint32_t i = 0; i < nw; i++) if (a >= w[i].a && a < w[i].a + w[i].size) return 1;
    return 0;
}
/* (compare-exchange on a word of guest memory, whatever its size) */
static int cas_word(uint64_t a, uint32_t size, uint64_t expected, uint64_t desired) {
    int ok;
#define WCAS(T) { T e = (T)expected; ok = __atomic_compare_exchange_n((T *)GP(a), &e, (T)desired, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
    switch (size) { case 1: WCAS(uint8_t) break; case 2: WCAS(uint16_t) break; case 4: WCAS(uint32_t) break; default: WCAS(uint64_t) break; }
#undef WCAS
    if (ok) HOS_WRITTEN(GP(a), size);
    return ok;
}
/* the translation's atomics on one address must chain: an event's old value is the previous one's new value, unless a plain store of the call lies between;
   otherwise another thread wrote the word during the call */
static int chain_broken(const sl_ent *log, uint32_t ns) {
    if (R.nae > 4096) return 1;
    for (size_t i = 1; i < R.nae; i++) {
        const AEv *e = &R.ae[i];
        for (size_t j = i; j-- > 0;) {
            const AEv *p = &R.ae[j];
            if (p->a != e->a || p->size != e->size) continue;
            const uint64_t exp = p->kind == 0 ? p->old : p->nw;
            if (e->old != exp) {
                int stored = 0;
                for (uint32_t k = p->kind == 0 ? p->seq : p->seq + 1; k < e->seq && k < ns; k++)
                    if (log[k].a < e->a + e->size && e->a < log[k].a + log[k].n) stored = 1;
                if (!stored) return 1;
            }
            break;
        }
    }
    return 0;
}

/* one call, replayed. Returns 1 (c and memory hold the translation's results). */
static int run(HlReplayUnit *u, Ctx *c) {
    A64Fn tr = (A64Fn)u->translated;
    const Ctx c0 = *c;
    const uint64_t sp0 = c0.x[31];
    hl_replay_nest++;
    hl_slog_reset();
    R.nbr = R.nrs = R.nae = 0;
    R.bcur = R.acur = 0;
    R.depth = 0; R.pend = -1;
    R.wait = R.racy = R.unsup = R.over = R.unlisted = R.bmis = R.bargs = R.amis = 0;
    R.u = u;
    R.phase = 1;
    a64_slog_on = 1;
    tr(c);
    a64_slog_on = 0;
    R.phase = 0;
    const Ctx c1 = *c;
    uint32_t ns = 0, over = 0;
    const sl_ent *log = (const sl_ent *)hl_slog_stores(&ns, &over);
    uint64_t total = 0;
    for (uint32_t i = 0; log && i < ns; i++) total += log[i].n;
    if (over || R.over || (!log && ns)) { ADD(u->n.overflow); hl_replay_nest--; return 1; }
    if (total > MAX_BYTES) { ADD(u->n.too_big); hl_replay_nest--; return 1; }
    if (R.wait) { ADD(u->n.waited); hl_replay_nest--; return 1; }          /* an event wait ran for real: not replayed (the translation's results stand) */
    if (R.unsup) { ADD(u->n.unsupported); hl_replay_nest--; return 1; }     /* a pair exclusive */
    if (R.racy || chain_broken(log, ns)) { ADD(u->n.racy); hl_replay_nest--; return 1; }   /* another thread worked on a word the call used atomically */
    ADDN(u->n.atomic_events, R.nae);
    if (tb_cap < total + 1) {
        free(tb);
        tb_cap = (size_t)(total + 1) * 2;
        tb = (Bt *)malloc(sizeof(Bt) * tb_cap);
        if (!tb) { tb_cap = 0; ADD(u->n.too_big); hl_replay_nest--; return 1; }
    }
    Bt *t = tb;
    uint32_t nb = 0;
    for (uint32_t i = 0; i < ns; i++)
        for (uint32_t j = 0; j < log[i].n; j++) {
            t[nb].a = log[i].a + j;
            t[nb].seq = nb;
            t[nb].oldb = (uint8_t)(log[i].old >> (8 * j));
            t[nb].newb = (uint8_t)(log[i].nw >> (8 * j));
            nb++;
        }
    qsort(t, nb, sizeof(Bt), cmp_bt);
    uint32_t nd = 0;   /* distinct bytes: the first old value, the last logged new value, the byte as memory holds it now */
    for (uint32_t i = 0; i < nb;) {
        uint32_t k = i;
        while (k + 1 < nb && t[k + 1].a == t[i].a) k++;
        t[nd] = t[i];
        t[nd].newb = t[k].newb;
        t[nd].fin = *(uint8_t *)GP(t[i].a);
        nd++;
        i = k + 1;
    }
    ADDN(u->n.stores, ns);
    ADDN(u->n.bytes, nd);
    /* the atomic words first, by compare-exchange: a word another thread changed since the translation left it is a race, and nothing is rewound */
    AWord aw[64];
    uint32_t naw = 0;
    int word_bad = 0;
    for (size_t i = 0; i < R.nae && !word_bad; i++) {
        if (R.ae[i].kind == 0) continue;
        int have = 0;
        for (uint32_t k = 0; k < naw; k++) have |= aw[k].a == R.ae[i].a && aw[k].size == R.ae[i].size;
        if (have) continue;
        if (naw >= 64 || R.ae[i].size > 8) { word_bad = 1; break; }
        AWord w = {R.ae[i].a, 0, 0, R.ae[i].size};
        for (uint32_t j = 0; j < w.size; j++) {
            const int ix = find_addr(t, nd, w.a + j);
            if (ix < 0) { word_bad = 1; break; }
            w.old |= (uint64_t)t[ix].oldb << (8 * j);
            w.fin |= (uint64_t)t[ix].fin << (8 * j);
        }
        aw[naw++] = w;
    }
    if (word_bad) { ADD(u->n.unsupported); hl_replay_nest--; return 1; }
    uint32_t done = 0;
    for (; done < naw; done++)
        if (!cas_word(aw[done].a, aw[done].size, aw[done].fin, aw[done].old)) break;
    if (done < naw) {
        while (done-- > 0) cas_word(aw[done].a, aw[done].size, aw[done].old, aw[done].fin);
        ADD(u->n.racy);
        hl_replay_nest--;
        return 1;
    }
    for (uint32_t i = 0; i < nd; i++) if (!in_aword(aw, naw, t[i].a)) *(uint8_t *)GP(t[i].a) = t[i].oldb;   /* the rewind */
    *c = c0;
    hl_slog_reset();
    R.phase = 2;
    a64_slog_on = 1;
    int answered;
    if (u->control) {
        tr(c);   /* the control: the translation twice (the method's own noise) */
        answered = 1;
    } else {
        recording = 1;
        answered = u->native(c, u->user);
        recording = 0;
    }
    a64_slog_on = 0;
    R.phase = 0;
    uint32_t ns2 = 0, over2 = 0;
    const sl_ent *log2 = (const sl_ent *)hl_slog_stores(&ns2, &over2);
#define AFTERMATH() do { \
        for (uint32_t i_ = ns2; log2 && i_-- > 0;) memcpy(GP(log2[i_].a), &log2[i_].old, log2[i_].n); \
        for (uint32_t i_ = 0; i_ < nd; i_++) if (!in_aword(aw, naw, t[i_].a)) *(uint8_t *)GP(t[i_].a) = t[i_].fin; \
        for (uint32_t i_ = 0; i_ < naw; i_++) { \
            if (!cas_word(aw[i_].a, aw[i_].size, aw[i_].old, aw[i_].fin)) { \
                ADD(u->n.racy); \
                memcpy(GP(aw[i_].a), &aw[i_].fin, aw[i_].size); HOS_WRITTEN(GP(aw[i_].a), aw[i_].size); } } } while (0)
    if (!answered) {
        /* a decline must leave no trace: nothing stored (the log is empty) and the registers as they were */
        ADD(u->n.declined);
        const int dirty = ns2 || over2 || memcmp(c->x, c0.x, sizeof c->x) || memcmp(c->vreg, c0.vreg, sizeof c->vreg) || c->fpcr != c0.fpcr || c->fpsr != c0.fpsr;
        if (dirty) {
            ADD(u->n.declined_dirty);
            if ((int)__atomic_add_fetch(&u->n.logged, 1, __ATOMIC_RELAXED) <= max_log)
                hos_log("hl replay %s %#llx: a DECLINE LEFT A TRACE: %u stores logged (first %#llx), registers %s: x0 %#llx x1 %#llx x2 %#llx x3 %#llx sp %#llx",
                        u->name, (unsigned long long)u->guest, ns2, ns2 ? (unsigned long long)log2[0].a : 0ULL,
                        memcmp(c->x, c0.x, sizeof c->x) || memcmp(c->vreg, c0.vreg, sizeof c->vreg) ? "changed" : "as at entry",
                        (unsigned long long)c0.x[0], (unsigned long long)c0.x[1], (unsigned long long)c0.x[2], (unsigned long long)c0.x[3], (unsigned long long)c0.x[31]);
        }
        AFTERMATH();
        *c = c1;
        hl_replay_nest--;
        return 1;
    }
    ADD(u->n.compared);
    if (over2) ADD(u->n.overflow);
    uint32_t bad = 0, out = 0;
    uint32_t badidx[6];
    for (uint32_t i = 0; i < nd; i++) {
        if (dead(t[i].a, sp0)) continue;
        if (*(uint8_t *)GP(t[i].a) != t[i].fin) { if (bad < 6) badidx[bad] = i; bad++; }
    }
    uint64_t first_out = 0;
    for (uint32_t i = 0; log2 && i < ns2; i++)
        for (uint32_t j = 0; j < log2[i].n; j++) {
            const uint64_t a = log2[i].a + j;
            if (dead(a, sp0) || find_addr(t, nd, a) >= 0) continue;
            if (!out) first_out = a;
            out++;
        }
    char regs[96];
    const int regbad = reg_diff(u, c, &c1, regs, sizeof regs);
    const int fpsrbad = (c->fpsr | FPSR_IXC) != (c1.fpsr | FPSR_IXC);
    /* what the native left of the records: callee calls not made, atomics not asked */
    if (!u->control) {
        if (R.bcur < R.nbr) R.bmis += (int)(R.nbr - R.bcur);
        for (const AEv *e; (e = next_ev()) != NULL;) R.amis++;
    }
    if (bad) { ADD(u->n.mismatch_calls); ADDN(u->n.mismatch_bytes, bad); }
    if (out) { ADD(u->n.outside_calls); ADDN(u->n.outside_bytes, out); }
    if (regbad) ADD(u->n.reg_calls);
    if (fpsrbad) ADD(u->n.fpsr_calls);
    if (R.bmis || R.bargs) ADD(u->n.bd_mismatch_calls);
    if (R.amis) ADD(u->n.atomic_mismatch_calls);
    if (R.unlisted) ADD(u->n.unlisted_atomic_calls);
    const int extra = R.bmis || R.bargs || R.amis || R.unlisted;
    if ((bad || out || regbad || fpsrbad || extra) && (int)(__atomic_add_fetch(&u->n.logged, 1, __ATOMIC_RELAXED)) <= max_log) {
        log_first(u, &c0, &c1, c, regs, fpsrbad, bad, out, first_out, t, nd, badidx, bad < 6 ? bad : 6);
        if (extra)
            hos_log("hl replay %s %#llx: callee records: %d calls out of order or not made, %d with other arguments; atomics: %d not as logged; "
                    "%d taken a second time by a translated callee (list it as a boundary)",
                    u->name, (unsigned long long)u->guest, R.bmis, R.bargs, R.amis, R.unlisted);
    }
    /* the aftermath: undo what the second run stored (newest first), then put the translation's final bytes back */
    AFTERMATH();
    *c = c1;
    hl_replay_nest--;
    return 1;
}

void hl_replay_report(int final) {
    const int64_t now = hos_now_ns();
    int64_t was = last_report;
    if (!final && !was) { __atomic_compare_exchange_n(&last_report, (int64_t *)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (!final && (now - was < report_ns || !__atomic_compare_exchange_n(&last_report, (int64_t *)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED))) return;
    if (final) last_report = now;
    int any = 0;
    for (int i = 0; i < nunits; i++) {
        const HlReplayUnit *u = units[i];
        const HlReplayCounters *n = &u->n;
        if (!u->wanted || !n->calls) continue;
        any = 1;
        const int clean = n->compared && !n->declined_dirty && !n->mismatch_calls && !n->outside_calls && !n->reg_calls && !n->fpsr_calls &&
                           !n->bd_mismatch_calls && !n->atomic_mismatch_calls && !n->unlisted_atomic_calls;
        hos_log("hl replay %s %#llx (%s): calls %lld compared %lld declined %lld (with a trace %lld) skipped %lld; mismatching calls %lld (%lld bytes), outside-store calls %lld (%lld bytes), "
                "register differences %lld, fpsr differences %lld, log overflows %lld, too big %lld; %lld stores, %lld distinct bytes; "
                "callee records: %lld recorded, %lld calls mismatching; atomics: %lld logged, %lld calls mismatching, %lld taken twice by an unlisted callee; "
                "not replayed: %lld racy (another thread), %lld waited (an event wait), %lld unsupported (pair exclusive, too many atomic words): %s",
                u->name, (unsigned long long)u->guest, u->control ? "control: translation twice" : "native against the translation", (long long)n->calls,
                (long long)n->compared, (long long)n->declined, (long long)n->declined_dirty, (long long)n->skipped, (long long)n->mismatch_calls, (long long)n->mismatch_bytes,
                (long long)n->outside_calls, (long long)n->outside_bytes, (long long)n->reg_calls, (long long)n->fpsr_calls, (long long)n->overflow,
                (long long)n->too_big, (long long)n->stores, (long long)n->bytes, (long long)n->bd_calls, (long long)n->bd_mismatch_calls, (long long)n->atomic_events,
                (long long)n->atomic_mismatch_calls, (long long)n->unlisted_atomic_calls, (long long)n->racy, (long long)n->waited, (long long)n->unsupported, clean ? "CLEAN" : n->compared ? "DIFFERS" : "nothing compared");
    }
    if (any && n_nested) hos_log("hl replay: %lld gate calls answered 0 because a replay was running on the thread (inner units run translated)", (long long)n_nested);
}

int hl_replay_gate(HlReplayUnit *u, Ctx *c) {
    if (!u->wanted || hl_replay_nest) return 0;
    const int64_t k = __atomic_add_fetch(&u->n.calls, 1, __ATOMIC_RELAXED);
    if (!u->translated) u->translated = (void *)hl_translated(u->guest);
    if (!u->translated || !hl_supported_build()) return 0;
    if (every > 1 && k % every) { ADD(u->n.skipped); return 0; }
    const int r = run(u, c);
    hl_replay_report(0);
    return r;
}
#endif
typedef int hl_replay_unit_t;   /* (a normal build: nothing above) */
