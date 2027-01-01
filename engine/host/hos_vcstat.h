// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

/* (HeyListen, CRIT3) HOS_VC_STAT=1 (measurement, off by default): counters of the host's scheduling machinery per thread,
   folded by class every 5 s into "vcstat:" log lines (hos_thread.c, hos_vcstat_report):
     M  sead::MainThread and the ModuleSystemWorkers (the module job group that closes the Market frame)
     E  the BaseProcExecutors
     O  every other guest thread
   What is counted: vc_lock (takes, contended takes, time waiting for it, time holding it), waits for a virtual core (by the
   holder's priority: worse or as good), the condition-variable sleeps inside them (kernel waits), yields (and those that took
   the lock or gave the core up), guest sleeps (sleep_away: count, time, SwitchToThread calls), the culling poll's hook
   (hl_cull.c: look-again rounds, those that kept the core under HOS_CULL_YIELD, blocking waits and their time), the spin
   before a blocking nn::os wait (nn_os_sync.c spin_until_set: spins, signalled within it, timed out, skipped by the adaptive
   rule, time) and, per class, the threads' context switches (NtQuerySystemInformation, the kernel's per-thread count).
   Off: one predictable branch at each counted place and nothing else. On: a clock read at the timed places; use it in its
   own runs, not in an fps A/B. */
#pragma once

#include <stdint.h>

enum {
    VS_LOCK, VS_LOCK_CONT, VS_LOCK_WAIT_NS, VS_LOCK_HOLD_NS,
    VS_ACQ, VS_ACQ_WAIT, VS_ACQ_WAIT_NS, VS_ACQ_LOW, VS_ACQ_LOW_NS, VS_ACQ_EQ, VS_ACQ_EQ_NS, VS_ACQ_CV,
    VS_YIELD, VS_YIELD_LOCKED, VS_YIELD_GAVE,
    VS_SLEEP, VS_SLEEP_NS, VS_SWITCH,
    VS_CULL_AGAIN, VS_CULL_KEPT, VS_CULL_WAIT, VS_CULL_WAIT_NS,
    VS_SPIN, VS_SPIN_OK, VS_SPIN_MISS, VS_SPIN_SKIP, VS_SPIN_NS,
    VS_N
};
typedef struct HosVcStat {
    int64_t v[VS_N];
    int64_t hold_t0;   /* (when this thread took vc_lock) */
    unsigned tid;
    char cls;
} HosVcStat;
extern int hos_vs_on;                       /* (HOS_VC_STAT, read once at start) */
extern _Thread_local HosVcStat *hos_vs_me;
HosVcStat *hos_vs_register(void);           /* the calling thread's counters (NULL when the table is full) */
static inline HosVcStat *hos_vs(void) { return hos_vs_me ? hos_vs_me : hos_vs_register(); }
static inline void hos_vs_add(int k, int64_t n) {
    if (__builtin_expect(hos_vs_on, 0)) {
        HosVcStat *s = hos_vs();
        if (s) s->v[k] += n;
    }
}
