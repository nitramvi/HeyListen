// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P07: hot game functions of the animation step answered natively. Notes:
   docs/native-engine/b2-p07.md.

   Units:
     bind  0x801d7040  the bind-pose builder (hl/math/PoseBind.h): one 28-byte record and a mark byte per bone

   HL_B2P07=bind  the units named (a list, or "all") native; HL_B2P07_BIND=0|1 the one unit off / on; HL_MATH=0 nothing native.
   Off by default; the gate's hash is a placeholder, TO RETAKE by the integrator from the one check build's lift
   (python -I nx2/hl_gates.py <gen> --hash 801d7040). The write-log replay check: HL_REPLAY=0x801d7040 in a check build.
   A call is declined (the translated function runs; nothing written, the Ctx untouched) for an FPCR with a bit but FZ set, a
   virtual target other than the expected, a value outside the exact float rules, or a memory layout the kernel will not take. */
#include "hl_host.h"
#include "hl/c/hl_b2p07.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull
#define BIND_CAP 1025u

static struct {
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_virtual, d_value, d_memory, d_size;
} bind_u;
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

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (bind_u.calls)
        hos_log("hl b2p07: bind: calls %lld native %lld declined (fpcr %lld, virtual %lld, value %lld, memory %lld, size %lld)", (long long)bind_u.calls,
                (long long)bind_u.answered, (long long)bind_u.d_fpcr, (long long)bind_u.d_virtual, (long long)bind_u.d_value,
                (long long)bind_u.d_memory, (long long)bind_u.d_size);
}
static void report_at_exit(void) { report(1); }

/* the guest's cells holding the targets of the three vtable slots the function compares (read at each call by the kernel) */
static const uint64_t bind_cells[3] = {0x84ca30c0ULL, 0x84ca30a0ULL, 0x84ca3078ULL};

static int native_bind(Ctx *c, void *user) {
    (void)user;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&bind_u.d_fpcr); return 0; }
    static _Thread_local hl_b2p07_store stores[BIND_CAP];
    uint32_t n = 0;
    const int why = hl_b2p07_bind((const uint8_t *)GP(0), c->x[0], bind_cells, stores, BIND_CAP, &n);
    if (why) {
        InterlockedIncrement64(why == 1 ? &bind_u.d_virtual : why == 2 ? &bind_u.d_value : why == 3 ? &bind_u.d_memory : &bind_u.d_size);
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) hl_replay_store(stores[i].addr, stores[i].data, stores[i].len);
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* the replay check (host/hl_replay.c): the function is void; x0 is its input and stays */
HL_REPLAY_UNIT(bind_replay, 0x801d7040ULL, "bind", native_bind, NULL, 0, 0, 0, NULL)

extern volatile int hl_gate_on_801d7040;
__attribute__((constructor)) static void hl_b2p07_switches(void) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P07");
    if (chosen && !chosen[0]) chosen = NULL;
    bind_u.on = mode != 0 && chosen && listed(chosen, "bind");
    const char *o = getenv("HL_B2P07_BIND");
    if (o && o[0]) bind_u.on = atoi(o) != 0 && mode != 0;
    hl_gate_on_801d7040 = bind_u.on || hl_replay_wanted(&bind_replay);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    if (!hl_supported_build() || !hl_translated(0x801d7040ULL)) bind_u.on = 0;
    hl_gate_on_801d7040 = bind_u.on || hl_replay_wanted(&bind_replay);
    hos_log("hl b2p07: bind %s", bind_u.on ? "native" : "off");
    atexit(report_at_exit);
    started = 1;
}

/* placeholder hash (hex, parses, never matches): TO RETAKE: python -I nx2/hl_gates.py <gen> --hash 801d7040 */
HL_GATE(801d7040, "22ba6105ec04ccdf/82a9654b277c3b1f") {
    if (hl_replay_wanted(&bind_replay) && hl_replay_gate(&bind_replay, c)) return 1;
    if (!bind_u.on) return 0;
    if (started != 1) start();
    if (!bind_u.on) return 0;
    InterlockedIncrement64(&bind_u.calls);
    const int done = native_bind(c, NULL);
    if (done) InterlockedIncrement64(&bind_u.answered);
    report(0);
    return done;
}
