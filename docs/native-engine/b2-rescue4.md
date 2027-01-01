# NATIVE batch 2, rescue4: the callees of the two costliest translated functions (6 Dec 2026)

Branch `native/b2-rescue4` (local, from `native/replay2`; not pushed). Code and game-free tests only: no build, no game run. Guest addresses and
counts only; no game text in the repo (the guest ARM listing, the unicorn oracle and the sample tables are in `E:\OOT\scratch-b2-rescue4`).
Placeholder gate hash `00000000b2e80001` is TO RETAKE from the integrator's lift (`python -I nx2/hl_gates.py <gen> --hash 80029240`).

## Result in one paragraph

The two parents cannot be touched whole (both are in `hot_locals_funcs.txt`: `f_8009bb80` -7359, `f_801d99a0` -2870; a gate or a probe hook loses
the locals), so the work is on their callees. The samples say the callees are thin: **0x801d99a0 spends 84 % (Market) and 77 % (Field) of its
samples in its own x86 and the whole of its callees is under 0.1 ms**; **0x8009bb80 spends 62 % / 44 % in its own x86**, and its callees are
one big function (0x83647b20, 0.55 ms Field, not a candidate, below) and a handful of small ones. One clean native leaf came out of it,
**0x80029240** (done, tested against the real guest code). The two callees the earlier docs named for the pose evaluator (0x8031ef80 and
**0x80324c60**) are in the profile at 2 to 6 samples of 126k / 968k: they remove nothing, so 0x80324c60 was NOT written (ranking below).

## Ranking by self ms removed (build lo0, `tools/bench/b2r4_callee_attr.py`)

Samples whose stack holds the parent, waits removed, grouped by the innermost guest function. 1 Field sample ~ 0.00068 ms a frame, 1 Market
sample ~ 0.006 ms (HOT40's own scale: 1,545 Field leaf samples = 1.05 ms of 0x8009bb80).

| callee (parent) | Market samples (ms) | Field samples (ms) | native verdict |
|---|---:|---:|---|
| 0x83647b20 (8009bb80), rank 9 | 7 (0.04) | 818 (0.55) | NOT done: see "0x83647b20" below |
| 0x80029240 (8009bb80) | 23 (0.14) | 192 (0.13) | **DONE**: pure 42-instruction leaf, `planebox` |
| 0x8009ba60 (8009bb80) | 11 (0.07) | 125 (0.09) | not done: 57-instruction loop that only calls 0x814e7dc0 / 0x814e86b0 (no float work); HOT120 gives it to g9 (laptop) |
| 0x800a8400 (8009bb80) | 11 | 133 | already native (`model_sphere`); its samples are the unit |
| 0x8043d720 | - | 104 | not a direct callee of 0x8009bb80 (the 104 samples have it on the stack through 0x83a741c0); mutex + memset + callbacks, "host-dominated"; skipped |
| 0x836698b0, 0x8366cdc0, 0x82c1d750, 0x836b82e0 | <=2 each | 69, 68, 50, 47 | 2622 / 165 / 998 / 595 instructions of virtual calls and atomics; each under 0.05 ms; skipped |
| 0x80324c60 (801d99a0), 17 sites | 2 | 6 | NOT done: 0.004 ms |
| 0x8031ef80 (801d99a0), 43 sites | 2 | 4 | done by g7 (`model`); worth 0.003 ms: harmless, no gain |
| 0x80021a20, 0x801d9930, 0x8032a780, 0x8052f020, 0x8032d090/150 (801d99a0) | 7+4+2 | 7, 10, 8, 6, 5 | 16 to 2624 instructions, 23-insn guard getters and large callers; all under 0.01 ms |

The g6 doc's other named helpers are negligible (all-sample counts, Field / Market; `b2r4_callee_attr.py self`): 0x83c61cf0 1 / 0, 0x800a8df0 7 / 2, 0x800a9510 4 / 1 (all with no guest parent: called from a host path), 0x800a8120 78 / 18 (parent 0x80084de0, not the culling function), 0x8002a5f0 18 / 1, 0x8008f840 12 / 1, 0x800a8000 7 / 0.

## Unit `planebox` (0x80029240)

Files: `engine/native/include/hl/math/PlaneBox.h`, `engine/native/src/math/PlaneBox.cpp` (kernel), `engine/native/include/hl/c/hl_b2r4.h` +
`engine/native/src/c/hl_b2r4.cpp` (C surface, one entry per unit of this branch), `engine/host/hl_b2r4.c` (gate, switches, counters, replay unit),
test `engine/native/tests/plane_box_test.cpp`.

- What it is: "does this box meet this volume": a volume record (an optional bound at +0x00 / +0x10, a signed count at +0xe0 of planes from +0x20 in
  strides of 0x20) and a box (+0x00 low, +0x10 high). Answer w0 = 0 / 1. Two call sites in the variant bodies of 0x8009bb80. A pure leaf: no store, no
  callee, no frame; only x0, x8-x10, v0-v3 and the flags change in the guest.
- Behaviour kept: all four lanes everywhere (the bound compares and the plane dot product); the plane's value is ((m2 + m0) + (m3 + m1)) + d, every
  step rounded alone, no fused op; the box lane is the LOW one when the normal lane is >= 0 (-0 included); planes are tried in order and the first
  reject ends the test (a NaN in a later plane is never read); the second bound compare is read only when the first rejected nothing; the count is
  signed (a count below 1 answers 1 after the bound).
- Float: `Exact.h` Guard on every plane value; the bound compares accept infinities (exact) and decline NaN / subnormal lanes; FPSR.IXC is set exactly when an
  add or a multiply rounded (two-sum and the exact binary64 product; no other FPSR bit can be set while the guards hold). FPCR with a bit besides FZ declines.
- Declines (counted by reason in the log line every 10 s: fpcr / value / shape): a NaN or subnormal value read, an infinite or tiny plane value, a plane
  count above 256 (no real record: six planes fill the record up to +0xe0). **Expected decline rate**: unknown in the game; the test's wild mix
  declines 12.5 % by construction. If lane 3 is padding garbage in the game the `value` counter shows it in the first log line. The function is NOT in
  `hot_locals_funcs.txt`, so a decline costs only the gate call.
- Switches: `HL_B2R4=<units|all>` and `HL_B2R4_PLANEBOX=0|1` (**OFF by default**, as the batch's other units: ON only after the check build's replay is clean and the unit is
  measured cheaper than the translation; the translated body has an SSE fast path, so cheaper is not a given), `HL_MATH=0` (nothing native). Not added to `docs/switches.json` (a shared file; the integrator regenerates it). The gate answers only when the
  lift carries it (placeholder hash: inert until the integrator retakes it). The check: `HL_REPLAY=0x80029240` in an `RX_STORE_LOG=1` build
  (result register x0; no store, so only x0 / FPSR / callee-saved registers are compared).
- Counters are per thread, summed at a thread's first call and every 4096 calls (no shared cache line on the hot path); a final partial batch per thread is not in the
  exit line (at most 4095 calls a thread).
- Tests. In the repo: `plane_box_test.cpp` (`python -I -B tests/test_native_engine.py --cxx clang++ --only plane_box_test.cpp`, llvm-mingw first on PATH): 400,000
  random scenes against an independent reference (host FE_INEXACT as the flag oracle), the early exits, the lazy second bound compare, infinities,
  counts: `plane_box: ok` (349,720 answered, 67,387 of them inexact, 50,280 declined, each decline a value the reference also refuses).
  Against the real guest ARM (unicorn on the game's own code read at run time, scratch only: `E:\OOT\scratch-b2-rescue4\uc\d_pb.py`, `py -3.11`): 16 runs (seeds 1-3 x FZ on/off at 4,000, then 4 + 6 runs of
  20,000 cases), FPCR.FZ on and off, wild values included: about 224,000 cases, ~195,000 answered, **0 mismatches** of x0 and of the whole
  FPSR byte (so also no IDC / IOC / UFC / OFC difference), and the guest's memory untouched.
- Not run: the replay in a check build and the in-game timing.

## 0x83647b20 (rank 9): why not, with numbers (the decision gate)

1,987 guest instructions, 12 `bl`, 31 `blr` (the per-element virtual accessors +0x1e8 / +0x1f0 and cache-maintenance table entries), 8 `dmb`, 2 `cas`,
5 `ldadd`. Field leaf samples by x86 offset (0x1000 buckets of the 0xe930-byte body): 0x0000 24 %, 0x1000 36 %, 0x2000 7 %, 0x4000 17 %, the rest
under 4 % each: 60 % lies in the first 8 KB of x86. What is there (llvm-objdump of lo0's HeyListen.exe, not only the order): the loads of the accessor
slots `0x1e8(...)` / `0x1f0(...)` at +0x8b, +0x823, +0xa24, +0xa87, +0xe6f, +0x1266, +0x1337 and no direct call of a named guest function before +0x1b00
(the first is f_8572f300 at +0x1b3a), so the front is the per-element accessor loops (guest 0x83647dcc..0x83648110 and the inner per-slot loop), with the per-call prologue in
the first bucket; the bucket at 0x4000 holds the ring tail's calls (f_834bc250 at +0x3bfc). The block-level label mapping stays unproven. So the time is the per-element virtual-call loop around translated callees, the same
verdict as g3's: a native version would save the register-file and mark overhead of that loop only (HOT40: ctx_gpr 24 %, int_alu 21 %, mark 17 %), maybe
a third of 0.55 ms. REPLAY2's atomic API (`hl_replay_atomic_cas` / `_rmw`) now makes the CAS ring allocation checkable, so g3's "no exact check exists"
no longer holds; what remains is size: the whole function must be ported before any store (a native cannot hand back to the translation), ~1,400
instructions of the element loop alone with 105 FP instructions, the frame record fill, profiler scope events, the thread-local bump allocator, a
function in `hot_locals_funcs.txt` (-337: every declined call loses it). Next step if it is wanted: a recording build with the call-out log (as
CLOTH2 did) to measure the accessor virtuals' targets (if they are always one function each, their devirtualised bodies can be inlined in the port),
then port element loop + record fill as one unit with `HL_REPLAY_UNIT_B` for the ring's atomics.

## What the data says about 0x8009bb80 and 0x801d99a0 themselves (next steps for the owner of the whole-body decision)

- 0x8009bb80, Field leaf samples inside its own x86: 55 % in one 52 KB stretch (x86 0x56000..0x63000, peak 11 % in one 2 KB; g6's measure). **Mapped to
  guest code** (llvm-objdump of lo0's HeyListen.exe, anchored on the direct calls in the stretch, in the order they are made: f_800a7f00 x2, f_80029240 x2,
  f_800a8120, f_8051a860, f_8361fde0, f_836225e0, which are the guest calls at 0x800a0cfc / 0x800a12f0, 0x800a0964 / 0x800a0a60, 0x800a1ad8, 0x800a3114,
  0x800a3550, 0x800a36b0): the stretch is the **variant body 1** that g6 had not read, guest about 0x8009fb18..0x800a3700, and the peak bucket is its front, where
  the `0x1f0` accessor tests of 0x8009fcd4 / 0x800a034c sit (x86 loads of `0x1f0(...)` and `0x158(...)` at +0x56e5b..+0x56fb2). Both call sites of 0x80029240
  are inside it. It is the hot variant in the Field scene. This replaces the earlier reading of the hot loops as the preamble's element loops
  (0x8009c224 / 0x8009d528: those run BEFORE the variant selection and are not the peak). A driver, if one is written, starts with variant body 1
  (about 4,000 instructions, helpers 0x80029240 x2, 0x800a7f00 x2, 0x800a8120 x3, 0x8051a860, 0x8361fde0, 0x836225e0 and the `ld3r` box test at 0x8009ff10 to read
  first); a lift hook on it is the other option, and costs the function its hot locals (-7359). Unmeasured: what the locals are worth in ms: one A/B of the
  shipped lift against a lift with a probe hook on 0x8009bb80 and no native code gives it, and decides between hook and driver.
- 0x801d99a0: callees ~0.1 ms in total at best; the bulk is 82 float spans (6,931 instructions, 14+ FP each) and 5 inline combine blocks inside the
  function (g7's ledger). No callee unit can reach them; the options are the same hook-versus-whole-body decision, with the locals at -2870.

## Risks

- A second `HL_GATE(80029240)` from a g8 (3050) bundle would break the merge: HOT120 listed it in g8; no such branch or bundle existed on the main
  PC when this was written. Keep one; this one has the real-guest oracle.
- Gate hash placeholder: until retaken the unit is inert (no behaviour change in a build).
- `HL_B2R4` is OFF by default: the integrator's check-build replay of 0x80029240 and a timing (gate call plus per-lane guards against the translated SSE path) decide whether it goes on.
