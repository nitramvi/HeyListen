# Copyright (C) 2026 Sacrappy
# Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

"""(CRIT3) HOS_CULL_YIELD: the culling poll's look-again round (host/hl_cull.c hl_cull_jump) keeps the thread's virtual core
through hos_vcore_yield_keep (host/hos_thread.c), the guest yield's rule, instead of giving it up to any waiter.

The whole virtual-core block of hos_thread.c is compiled with test_vcore_escape.py's single-threaded harness (a clock the
waits advance, no-op locks). Checked:
  - a module worker (priority 16) holding core 1 with a background thread (22) queued for it keeps the core, and the
    background thread stays queued (the old away/back gave the core to it: shown too, as the reason for the switch);
  - a waiter as good (16) queued for the core gets it, and the caller then waits for a core as a guest yield does;
  - a starved worse waiter gets it (no starvation: HOS_VCORE_STARVE_US still holds);
  - a pending kick gives the core up;
  - a thread that holds no core gets 0 (nothing done: hl_cull_jump takes its old away/back path);
  - hl_cull_jump calls it only under HOS_CULL_YIELD, before the old away, in the look-again branch;
  - HOS_VC_YIELD_PRIO: a yield (guest YieldThread, the culling round) with only worse waiters queued for its core takes no
    scheduler lock and keeps the core; an as-good or a starved waiter still gets it through the lock; the per-core counts
    return to zero. Off: the lock as before.

python -I -B tests/test_cull_yield.py [--cxx clang++]
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_vcore_escape as E  # noqa: E402

TESTS = r"""
static int bad;
static void check(int ok, const char *what) { if (!ok) { printf("FAIL: %s\n", what); bad = 1; } }
static void thread(HosThread *t, const char *name, int prio, uint64_t mask) {
    memset(t, 0, sizeof *t);
    snprintf(t->name, sizeof t->name, "%s", name);
    t->priority = prio, t->core_mask = mask, t->ideal_core = -2;
}
static void enqueue(HosThread *t) { t->vc_since = now_ns; t->vc_queued = 1; vc_queue[vc_nq++] = t; }
static void reset(void) { memset(vc_owner, 0, sizeof vc_owner), vc_nq = 0, memset(&vc_st, 0, sizeof vc_st), on_sleep = NULL, sleeps = 0; }
static HosThread mw, bg, eq;
static int eq_had, bg_had;
static void bg_runs_then_blocks(void) { if (vc_owner[1] == &bg) { bg_had = 1; vc_release(&bg); } }
static void eq_runs_then_blocks(void) {   /* the as-good waiter runs on the core it was given, then blocks */
    if (vc_owner[1] == &eq) { eq_had = 1; vc_release(&eq); }
}
static int counts_zero(void) {
    for (int k = 0; k < 16; k++)
        for (int q = 0; q < 64; q++)
            if (vc_wq_pri[k][q]) return 0;
    return vc_nstarved == 0;
}
int main(int argc, char **argv) {
    if (argc > 1) {   /* "prio" (HOS_VC_YIELD_PRIO unset or 1: on by default) or "noprio" (=0) */
        const int on = !strcmp(argv[1], "prio");
        thread(&mw, "ModuleSystemWorker1", 16, 2), thread(&bg, "NavMeshCAStepDepWorker1", 22, 2), thread(&eq, "BaseProcExecutor1", 16, 2);
        reset();
        vc_take(&mw, 1);
        /* bg queues for core 1 the real way (vc_acquire), and is let go by the harness after one look: count it then */
        vc_wq_count(&bg, 1), enqueue(&bg);
        cur = &mw;
        unsigned l0 = locks;
        hos_vcore_yield();
        check(mw.vc_held == 2 && bg.vc_queued, "a yield with only a worse waiter keeps the core");
        check(on ? locks == l0 : locks == l0 + 1, on ? "HOS_VC_YIELD_PRIO: no scheduler lock for it" : "off: the scheduler lock as before");
        l0 = locks;
        hos_vcore_yield_keep();
        check(mw.vc_held == 2 && (on ? locks == l0 : locks == l0 + 1), "the same through the culling round");
        /* an as-good waiter: the lock and the hand-over, switch or not */
        vc_wq_count(&eq, 1), enqueue(&eq);
        eq_had = 0, on_sleep = eq_runs_then_blocks;
        l0 = locks;
        hos_vcore_yield();
        check(eq_had && locks > l0 && mw.vc_held == 2, "an as-good waiter queued: the yield takes the lock and hands the core over");
        /* a starved worse waiter: the lock and the hand-over */
        on_sleep = bg_runs_then_blocks, bg_had = 0;
        bg.vc_starved = 1, bg.vc_wstarved = 1, vc_nstarved++;
        l0 = locks;
        hos_vcore_yield();
        check(bg_had && locks > l0, "a starved worse waiter: the yield takes the lock and hands the core over");
        check(counts_zero() && vc_nq == 0, "the per-core counts are back to zero once nobody is queued");
        /* a queued waiter's priority raised by another thread (hos_thread_priority -> hos_vcore_recount): counted anew */
        thread(&bg, "NavMeshCAStepDepWorker1", 22, 2);
        vc_wq_count(&bg, 1), enqueue(&bg);
        bg.priority = 16, hos_vcore_recount(&bg);
        on_sleep = bg_runs_then_blocks, bg_had = 0;
        l0 = locks;
        hos_vcore_yield();
        check(bg_had && locks > l0, "a waiter raised to an as-good priority while queued gets the core at the yield");
        check(counts_zero() && vc_nq == 0, "and the counts are back to zero after it");
        if (!bad) puts("ok");
        return bad;
    }
    thread(&mw, "ModuleSystemWorker1", 16, 2), thread(&bg, "NavMeshCAStepDepWorker1", 22, 2), thread(&eq, "BaseProcExecutor1", 16, 2);

    reset();   /* a worse waiter: the core is kept */
    vc_take(&mw, 1), enqueue(&bg);
    cur = &mw;
    check(hos_vcore_yield_keep() == 1, "yield_keep answers 1 for a thread that holds a core");
    check(vc_owner[1] == &mw && mw.vc_held == 2, "a worse waiter (22) does not take the core of the 16 thread");
    check(vc_nq == 1 && bg.vc_queued && !bg.vc_held, "the worse waiter stays queued");
    check(sleeps == 0, "and the caller did not wait");

    reset();   /* the old look-again path (away/back) for comparison: the worse waiter takes the core */
    vc_take(&mw, 1), enqueue(&bg);
    cur = &mw;
    check(hos_vcore_away() == 1 && vc_owner[1] == &bg, "old path: giving the core up hands it to the worse waiter");
    vc_release(&bg);   /* (it reaches a checkpoint) */
    cur = &mw; hos_vcore_back();
    check(mw.vc_held == 2, "old path: the worker gets it back after the worse one let go");

    reset();   /* an as-good waiter: the core goes to it, the caller waits for a core like a guest yield */
    thread(&bg, "NavMeshCAStepDepWorker1", 22, 2);
    vc_take(&mw, 1), enqueue(&eq);
    cur = &mw, eq_had = 0, on_sleep = eq_runs_then_blocks;
    check(hos_vcore_yield_keep() == 1, "yield_keep with an as-good waiter answers 1");
    check(eq_had && mw.vc_held == 2 && vc_st.yields == 1, "the as-good waiter ran on the core, then the caller took it back");

    reset();   /* a starved worse waiter: the core goes to it (HOS_VCORE_STARVE_US still holds) */
    thread(&bg, "NavMeshCAStepDepWorker1", 22, 2), thread(&eq, "BaseProcExecutor1", 16, 2);
    vc_take(&mw, 1), enqueue(&bg), bg.vc_starved = 1;
    cur = &mw, bg_had = 0, on_sleep = bg_runs_then_blocks;
    hos_vcore_yield_keep();
    check(bg_had && vc_st.yields == 1 && mw.vc_held == 2, "a starved worse waiter gets the core at the round, then the caller");

    reset();   /* a kick pending (a better thread asked): the core is given up */
    thread(&bg, "NavMeshCAStepDepWorker1", 22, 2), thread(&eq, "BaseProcExecutor1", 15, 2);
    vc_take(&mw, 1), enqueue(&eq), mw.vc_kick = 1;
    cur = &mw, eq_had = 0, on_sleep = eq_runs_then_blocks;
    hos_vcore_yield_keep();
    check(eq_had && vc_st.yields == 1, "a better waiter's kick: the core is given up at the round");

    reset();   /* no core held: nothing done */
    thread(&mw, "ModuleSystemWorker1", 16, 2);
    cur = &mw;
    check(hos_vcore_yield_keep() == 0 && !mw.vc_held && vc_nq == 0, "a thread with no core: 0, nothing done");
    if (!bad) puts("ok");
    return bad;
}
"""


def harness_with_tests():
    h = E.HARNESS
    return h[:h.index("static int bad;")] + TESTS


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="clang++")
    args = parser.parse_args()
    src = (ROOT / "host/hos_thread.c").read_text(encoding="utf-8")
    start = src.index("static SRWLOCK vc_lock = SRWLOCK_INIT;")
    end = src.index("\n#else", src.index("int hos_cv_sleep(void *cv, void *lk, unsigned ms) {", start))
    fixture = (harness_with_tests().replace("@STRUCT@", E.block(src, "struct HosThread {") + "\ntypedef struct HosThread HosThread;")
               .replace("@CORE@", E.block(src, "int hos_thread_core(HosThread *t) {"))
               .replace("@VCORES@", E.strip_thread_log(src[start:end])))
    # the hook: called only under HOS_CULL_YIELD, in the look-again branch, before the old away
    cull = (ROOT / "host/hl_cull.c").read_text(encoding="utf-8")
    jump = E.block(cull, "int hl_cull_jump(Ctx *c, unsigned i) {")
    k = jump.index("hos_vcore_yield_keep()")
    if not ('getenv("HOS_CULL_YIELD")' in jump and "keep && hos_vcore_yield_keep()" in jump
            and jump.index("cu_epoch != snap") < k < jump.index("hos_vcore_away()")):
        raise SystemExit("hl_cull_jump: hos_vcore_yield_keep must sit in the look-again branch, under HOS_CULL_YIELD, before the away")
    compiler = shutil.which(args.cxx)
    if not compiler:
        raise SystemExit("C++ compiler not found: " + args.cxx)
    with tempfile.TemporaryDirectory(prefix="cull-yield-") as temporary:
        folder = Path(temporary)
        (folder / "fixture.cpp").write_text(fixture, encoding="utf-8")
        exe = folder / ("fixture.exe" if os.name == "nt" else "fixture")
        subprocess.run([compiler, "-std=c++17", "-O1", "-w", str(folder / "fixture.cpp"), "-o", str(exe)], check=True,
                       timeout=120)
        # (this first set queues its waiters by hand, with no per-core counts: it checks the HOS_CULL_YIELD round against the locked
        # scan, so it runs with HOS_VC_YIELD_PRIO=0; the "prio" and "noprio" runs below cover the switch, on by default)
        result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30, env={**os.environ, "HOS_VC_YIELD_PRIO": "0"})
        print(result.stdout, end="")
        if result.returncode or "ok" not in result.stdout:
            raise SystemExit("HOS_CULL_YIELD: the look-again round must keep the core from worse waiters only")
        for mode, env in (("prio", {"HOS_VC_YIELD_PRIO": "1"}), ("noprio", {"HOS_VC_YIELD_PRIO": "0"})):
            r = subprocess.run([str(exe), mode], capture_output=True, text=True, timeout=30,
                               env={**{k: v for k, v in os.environ.items() if k != "HOS_VC_YIELD_PRIO"}, **env})
            print(mode + ": " + r.stdout, end="")
            if r.returncode or "ok" not in r.stdout:
                raise SystemExit("HOS_VC_YIELD_PRIO (%s): a yield must skip the lock only when no waiter for its core is as good or starved" % mode)


if __name__ == "__main__":
    main()
