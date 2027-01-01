# The generic write-log replay (native/replay)

The exact check of a native unit against the translation of the same guest function, whatever the function calls. Code: `engine/host/hl_replay.h`,
`engine/host/hl_replay.c`; test: `engine/tests/hl_replay_test.c` (`python -I -B tests/test_hl_replay.py --cc clang`, game-free). First user:
the cloth integrate operator (`hl_integrate.c`). Method: `cloth-step.md` (SUBSYS2 / CLOTH2).

A CHECK build only: `RX_STORE_LOG=1` at build time (the lift logs every store). A normal build has no code for it: `hl_replay_gate` is 0,
`hl_replay_wanted` is 0, `hl_replay_store` is a plain store, `HL_GATE` is what it was.

## What one replayed call does

1. The translation runs on the entry registers with the thread's store log on (address, size, old, new of every store).
2. Every logged byte is put back to its first old value (the rewind), the registers to the entry's.
3. The native runs on them with the log on again. Translated callees it calls (virtual ones too) are logged by the lift; its own stores are logged
   by `hl_replay_store`.
4. Compared: every byte the translation wrote (bytes below the entry `sp` and within 32 KB of it are dead stack and skipped); every store of the
   native against the translation's set (a store to a byte the translation never wrote is an "outside" store); x19..x30, sp, d8..d15 (all 128
   bits, or the low 64 with `HLR_D_LOW64`), FPCR, FPSR (the IXC bit apart); and the result registers the unit names (`ret_x`, `ret_v`).
5. The native's stores are undone (newest first), the translation's final bytes and registers put back: the game always gets the translation's.

A native that declines (returns 0: it must not have stored anything nor touched `c`) is counted as declined and the translation's results stay.
If it did store, or changed a register, the call is also counted as "declined with a trace" (a bug: in production the translation would then run on
changed memory) and logged; the report is not CLEAN while that counter is above 0.

## API (what a unit writes)

```c
#include "hl_replay.h"

static int my_native(Ctx *c, void *user) {      /* 1 answered, 0 declined. EVERY store to guest memory goes through hl_replay_store */
    ...
    uint32_t v = ...;
    hl_replay_store(addr, &v, 4);               /* logged while replayed, then memcpy + HOS_WRITTEN */
    ...                                         /* calls into translated callees: as the unit does today (hl_translated(...)(c) on a saved Ctx) */
    return 1;
}
HL_REPLAY_UNIT(my_unit, 0x80123450ULL, "my unit", my_native, NULL /*user*/, HLR_X0 /*result x regs*/, 0 /*result v regs*/, 0 /*flags*/, NULL /*describe*/)

HL_GATE(80123450, "<hash>") {
    if (hl_replay_gate(&my_unit, c)) return 1;  /* the check, when HL_REPLAY names this function: c holds the translation's results */
    ...the unit's normal path (native when its own switch is on, else return 0)...
}
/* where the unit sets hl_gate_on_80123450:  ... || hl_replay_wanted(&my_unit) */
```

- `ret_x` / `ret_v`: bit i for a result register x_i / v_i (void function: 0). v results are compared in all 128 bits.
- `describe(entry, buf, n, user)`: optional, adds the unit's own view of its inputs to the first mismatch's log line.
- `HL_REPLAY_UNIT` registers the unit from a constructor (`hl_replay_register`); `hl_replay_enable(unit, control)` is what `HL_REPLAY=` does,
  for a unit's own legacy switch (integrate's `HL_INTEGRATE_REPLAY=1|2` still works, `=2` is the control).
- `hl_replay_gate` returns 0 when the unit is not wanted, when a replay already runs on the thread, when `HL_REPLAY_EVERY` skips the call,
  or when the function has no translation: the unit's normal path then runs. It returns 1 after a replayed call (compared, declined, or too big / overflowed).
- The gate must run before the unit's other paths and the unit must not have stored anything before it (the replay owns the first run).

## Switches (check builds; all read once at start)

| switch | meaning |
|---|---|
| `HL_REPLAY=<addrs \| all>` | the functions replayed: hex addresses (0x optional) separated by commas, spaces or semicolons; `all` = every unit that has a `HL_REPLAY_UNIT` |
| `HL_REPLAY_CONTROL=1` | the control: the translation runs twice instead of the native (the method's own noise: shared data, host-side stores, non-determinism) |
| `HL_REPLAY_EVERY=n` | replay one call in n (the others take the unit's normal path); default every call |
| `HL_REPLAY_LOG=n` | the first n mismatching calls of a unit are logged with their inputs (default 12) |
| `HL_REPLAY_REPORT_S=n` | seconds between counter lines (default 60); one more at exit |

Counter line, one per unit that was called (the game log):
`hl replay integrate 0x8003d320 (native against the translation): calls N compared N declined N (with a trace N) skipped N; mismatching calls N (B bytes), outside-store calls N (B bytes), register differences N, fpsr differences N, log overflows N, too big N; S stores, D distinct bytes: CLEAN|DIFFERS|nothing compared`.
A clean unit has `compared > 0` and all four difference counters 0. A mismatch line is `hl replay <name> <addr>: MISMATCH bytes B outside O (first A) regs [x19 v9 ...] fpsr F (translated vs native): inputs x0..x7, sp, v0..v3 (low 64 bits), fpcr, fpsr | <describe text>; [addr: translated XX native YY] ...` (first six bad bytes).
`log overflows` counts calls whose log passed 1 M stores (not compared); `too big` those that wrote more than 4 M distinct bytes (not compared).

## The nested-units rule

While a replay runs on a thread (`hl_replay_nest` > 0, both runs), **every `HL_GATE` of that thread answers 0**: the translation of the function
and of every callee runs, so every store is in the log. The rule is in the `HL_GATE` macro (`hl_host.h`, check builds only), so gated units follow it
without any code. Consequences:

- Only the outermost replayed function is checked in a call; an inner unit that is also in `HL_REPLAY` shows `calls` but stays untouched (the
  report says how many gate calls answered 0 for the nest). To check the inner unit, run with HL_REPLAY naming only it (the outer unit then runs
  translated or native, outside any replay, and the inner is replayed when it is reached), or name it in a second run.
- A native unit being **checked** may call translated callees: they run translated (their gates decline); its own native sub-kernels (plain C) are fine.
- Functions answered through a pointer (`HL_ANSWER`) follow it too: in a check build `a64_lookup_replaced` (hl_host.c) hands the lifted code a
  trampoline per answer that runs the translation (`hl_translated(guest)`) while a replay runs on the thread. Nothing to write in the unit.
- The lift hooks (`hl_math_probe_hit` / `hl_math_probe_jump`: the contact solver's record-loop and row hooks, the culling and occlusion hooks) do nothing
  while nested. Such a unit is replayed from the gate of its function like the others (the hook stays out of the replayed run).
- The blanket bypass also switches off the gates that are not native units (jobs, mainloop, gfx, trace, the cloth-60 hold, the timers of
  `cl_timer`) inside a replayed tree: a function whose tree reaches them is out of scope of this check.
- Native code that is neither a gate, an answer nor a lift hook (step hooks, the GPU side, a unit's own switches read in a callee) is not stopped.

## Callees, locks, allocation and atomics (REPLAY2)

The first version could not take a function whose run changes shared or host state: the native run would take a lock, an allocation or an atomic a
second time. REPLAY2 records them in the translated run and answers the native run from the record.

### Boundary callees (`HlBoundary`, `HL_REPLAY_BOUNDS`, `HL_REPLAY_UNIT_B`)

A boundary is a guest function the translated run calls for real and the replay records: x0..x7 at the call, the result registers (`ret_x`, `ret_v`),
and the slice of the store log it wrote. In the native run the call is **not made**: the replay compares x0..x(nargs-1) with the record, re-applies the
recorded stores (through `a64_slog_rec`, so the undo and the outside-store check hold), puts the results in the registers and returns. The callee ran once.
The native keeps calling it as before (`hl_translated(addr)(c)` or a lifted indirect call); nothing changes in the unit's code.

```c
HL_REPLAY_BOUNDS(my_bds, &hlb_mutex_lock, &hlb_mutex_unlock, &hlb_alloc);          /* the unit's list (check builds; a normal build: nothing) */
HL_REPLAY_UNIT_B(my_unit, 0x80123450ULL, "my unit", my_native, NULL, HLR_X0, 0, 0, NULL, my_bds)
```

A boundary a unit does not list runs as before (translated, in both runs). Calls are matched **in order**: a call the native makes that is not the next
record (another callee, or another argument) and a record the native never asks for are counted as "callee mismatches" (`bd_mismatch_calls`; not CLEAN).
A callee reached inside another callee, or inside a translated callee the native runs, is matched in the same sequence. A boundary reached while another
boundary runs for real belongs to that record (only the outermost is recorded).

Where a boundary is caught (host/hl_replay_bd.c has the table; `hlb_*` are the standard ones, addresses are those the lift resolves the PLT thunks to):

| boundary | guest function | caught by |
|---|---|---|
| `hlb_mutex_lock` / `hlb_mutex_unlock` | 0x851047f0 / 0x851048a0 (the thunks 0x83c62460 / 0x83c62470 tail-call them) | `HLR_BD(...)` at the head of the host HLE in `host/nn_os_sync.c` (no lift change) |
| `hlb_event_set` / `hlb_event_clear` | 0x85101620 / 0x85101710 (0x83c62cd0 / 0x83c62ce0) | the same |
| `hlb_event_wait` (`HLB_WAIT`) | 0x85101740 (0x83c62cb0) | the same; the call is not replayed (below) |
| `hlb_alloc` | 0x80ab8e00, the arena fallback, a lifted function with an `HL_GATE` (hl_math.c) | the `HL_GATE` macro asks `hl_replay_nested_gate` first while a replay runs: no change in the lift or in that gate; the gate's switch is turned on when a wanted unit lists it |
| a virtual call | a `HlBoundary` with `vslot`/`voff`: the target is `*(*vslot + voff)` (the heap function table at `*0x84ca78c0`: +0 allocate, +8 free) | the lifted indirect call hook (`nx2/rtgen.py` `A64_ICALL` / `A64_IJUMP` call `a64_slog_icall` while the store log is on) |

Any other function can be a boundary: add an `HlBoundary` and make sure it is reached through one of the three doors above (a gate that is already in the
lift, an HLE, or an indirect call). A function that needs a new gate needs the lift-text hash like every `HL_GATE`; none was added here.

An **event wait** (`HLB_WAIT`) that the translated run reached cannot be replayed (the native run would wait again or skip a wait the game made): the call is
counted `waited`, nothing is rewound, nothing is compared, the game keeps the translation's results. The same for a call with an unsupported atomic.

### Atomics (`hl_replay_atomic_rmw`, `_cas`, `_load`)

The lifted exclusives (`recomp_ldxr` / `recomp_stxr` in `a64_rt.c`; the lifter emits no LSE instructions) tell the replay what they did while the store log is on
(`nx2/rtgen.py`, `A64_ALOG`, a check build only). A load-exclusive followed by a successful store-exclusive on the same address is one event
(address, size, old, new), and it is also an entry of the **store log** (old = the value the load-exclusive read), so the rewind, the byte compare and the
aftermath cover atomic words like any other store. A load-exclusive with no store is an event of its own.

A native unit uses the API instead of its own atomic operation:

```c
uint64_t old = hl_replay_atomic_rmw(addr, 4, HLA_ADD, 1);                 /* returns the old value */
uint64_t seen; if (hl_replay_atomic_cas(addr, 4, expected, desired, &seen)) ...;   /* 1: swapped */
uint64_t v = hl_replay_atomic_load(addr, 4);                              /* a load-exclusive the guest does not follow with a store */
```

Outside a replayed call (a normal build, or a check build with nothing replayed) they are the real atomic operation (+ `HOS_WRITTEN`). While the native is
replayed they are matched, in order, with the translation's events: same address and size, the memory holding the logged old value, the new value the
native computes equal to the logged one (`atomic_mismatch_calls` otherwise; so is an event the native never asks for), and then the new value is really written
(logged, so it is undone) so that the byte compare sees it. The native must use the API for every atomic of the function's own body (ADD/SUB/AND/OR/XOR/SWAP/CAS).

**Racy calls are skipped, never CLEAN** (counter `racy`, the call is not `compared`): a store-exclusive that failed; two atomics on the same word where the
second's old value is not the first's new value and no plain store of the call lies between (another thread wrote it); a word that another thread changed
after the translation (the rewind and the restore of atomic words are compare-exchanges, not byte writes; if one fails nothing is rewound). The pair
exclusives (ldxp/stxp) and more than 64 distinct atomic words are `unsupported`.

**A translated callee the unit does not list that takes an atomic** is taken a second time in the native run: the lift's hook sees it (phase 2), logs it so
that it is undone, and counts `unlisted_atomic_calls` (not CLEAN): list that callee as a boundary (its atomics are then part of its record).

Report line: `callee records: R recorded, M calls mismatching; atomics: E logged, A calls mismatching, U taken twice by an unlisted callee; not replayed: N racy,
W waited, X unsupported`. CLEAN needs `compared > 0` and every mismatch counter at 0; a unit whose calls were all racy or waited prints "nothing compared".

### The game's LSE atomics (the lift's builtins)

The game's atomics are LSE instructions (LDADD/LDCLR/LDSET/LDEOR, SWP, CAS, their min/max loops), which `nx2/insn.py` lifts as C builtins on `A64_PTR(...)`:
`__atomic_fetch_add/and/or/xor`, `__atomic_exchange_n`, `__atomic_compare_exchange_n` (seq_cst). In a check build (RX_STORE_LOG=1) `nx2/rtgen.py`
(`ALOG_OVERRIDE`, put into the generated a64.h) redefines those six names as macros that, while the thread's store log is on and the pointer is inside the
guest window, report to `a64_slog_atomic`: kind 1 = the read-modify-write (old, new: the same event as a successful store-exclusive, also in the store
log), kind 5 = a compare-exchange that failed (a load event, never paired with a store), kind 3 = wider than 8 bytes (CASP 128: unsupported). The macros
are active only in the lifted chunks (`build.py` gives `code_*.c` `-DA64_LIFT_ATOMIC_LOG`; the runtime and the host never see them). **The lifted text is
unchanged**, so no gate hash, text patch or probe pattern moves and a normal build has no trace of it. A `hl_replay_atomic_cas` that fails answers a kind-5
event; a retry loop in the guest is a sequence of events the native matches call for call.
Tests: `tests/test_lse_replay.py` (emission made by insn.py itself for LDADD/LDSET/LDCLR/SWP/CAS, replayed against natives that use the API: right, wrong
operand, wrong address, failed CAS; and the text runs with no override).

### The proof user: 0x81920000 (host/hl_replay_proof.c)

TRIAGE1b's cheapest atomic-only function (49 instructions, one 64-bit `fetch_add`, a translated callee, no lock, no allocation) as a native unit on the API.
It exists to be replayed (`HL_CHECK_GATE`, check builds only; `HL_REPLAY=0x81920000`). `tests/test_replay_proof.py` replays it against the real lifted text
(copied from the lift work folder at test time, nothing kept in the repo) on 4000 random objects (both branches, the ladder): CLEAN; changing the
native's multiplier or its add operand makes it DIFFERS, so the test does bite. The gate hash in the file is that of the lift when it was written: retake
it with `python -I nx2/hl_gates.py <gen> --hash 81920000`. 0x80083960 (the brief's first choice) needs this API only for its 16 `fetch_add`; it stays next.

### Limits of the new part

- Memory of an atomic word and of a lock word is rewound for the native run (the compare-exchange keeps another thread's concurrent change from being
  overwritten; an operation of another thread on the rewound value, in the microseconds of the native run, is still lost or double-counted: the restore
  counts it in `racy`). Check builds only.
- A boundary callee's host-side effect (the mutex itself) is real once, in the translated run; the native run does not take or release it. The record is
  exact only if the native's calls are the same calls in the same order; the answer to a call the translation did not make is zero.
- A translated callee that locks or allocates and is not listed runs twice (a lock twice can deadlock the check build). The triage's class C-callee
  rows say which callees to list.
- The control run (`HL_REPLAY_CONTROL=1`, the translation twice) is not meaningful for a function with atomics or locks (the second run takes them again).
- The A64_INLINE_RT experiment (inline exclusives in a64.h) is not hooked. The min/max LSE forms (a weak compare-exchange loop) log one kind-5 event per failed try.

## What the method cannot see (so a clean replay does not prove it)

- Stores of host code the guest calls (the SDK mutex, thread functions): not logged, so not rewound or compared (atomic read-modify-writes are logged since REPLAY2: see the section above).
- Another thread writing the same bytes during the call: the rewind overwrites them (check functions whose data the thread owns for the call; the
  control run shows the noise), and a different value read by the second run shows as a mismatch.
- Reads: the replay reads the memory as the translation had it (the rewind), so inputs read from memory are the same; but an input from outside
  (a clock, an I/O result, a host callback) must be deterministic across the two runs.
- A function that spawns work for another thread: that work runs once or twice, unlogged.
- Overflow of the log (1 M stores) and bytes written by the native with `memcpy` straight into `GP()` (not `hl_replay_store`): the second is a bug of the
  unit, it shows as a mismatch or is lost: use `hl_replay_store` for every store.

## Porting a unit (checklist)

1. Make the native body a function `int fn(Ctx *c, void *user)` that leaves `c` untouched and stores nothing when it declines (check every value rule BEFORE the first store).
2. Replace every guest store by `hl_replay_store(a, p, n)` (or a thin local wrapper like integrate's `gstore`).
3. Declare `HL_REPLAY_UNIT`, name the result registers, add the `hl_replay_gate` line at the top of the gate and `hl_replay_wanted` where the gate is switched on.
4. A check build (`RX_STORE_LOG=1`), `HL_REPLAY=0x<addr>` (or `all`), play the scene; the report must say CLEAN with `compared` in the tens of thousands.
   Run `HL_REPLAY_CONTROL=1` once: it must be clean too (otherwise the function is not checkable by this method: shared writes, or non-determinism).
5. Take the hash of the function's lifted text from that same lift (`python -I nx2/hl_gates.py <gen> --hash <addr>`) and put it in `HL_GATE`.

## First user: the integrate operator

`hl_integrate.c` declares `replay_unit` (guest `0x8003d320`, no result register, describe = `dt`, `n`, the mode flags). `HL_INTEGRATE_REPLAY=1` and
`HL_REPLAY=0x8003d320` are the same thing. The earlier advice to run with `HL_MATH_UNITS=none` is no longer needed: the nest rule keeps other units off while
it is replayed.
