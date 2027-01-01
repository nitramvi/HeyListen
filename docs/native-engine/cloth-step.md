# The Havok cloth world step (0x8016b620) at its boundary (SUBSYS2, 5 Dec 2026)

Brief SUBSYS2: pilot a whole subsystem natively, checked at its boundary. The subsystem chosen by SUBSYS1 is the cloth world step.
This note is steps 1 and 2 of the brief (understand, record the boundary) and what they decide. Guest addresses are named; no game text
is quoted. The decompiled text used to read the code stays local (`E:\OOT\scratch-cloth`), never in the repo.

## 1. What the step is (in our own words)

`0x8016b620(world, out, sims, dt in s0)`: one call advances one cloth world by one time step. `x0` the world (a game object of a
few hundred bytes), `x1` a record on the caller's stack that the call fills, `x2` an array record {pointer, count} of simulation
objects, `s0` the step in seconds (1/60). The two callers are the player's cloth job (`0x8016b320`, through `0x80168320`'s start and
wait) and the parallel worlds' job (`0x80166100`); a call runs on any executor thread, a world is stepped by one thread at a time.

What the 1,340 instructions do, in order:

1. store the step length twice into the world (a pair of float pairs at +0x58 and +0x60; a helper `0x81de0c18` when a second
   object is set at +0x158), then the world's own setup callees (`0x81b0b480`, `0x81b0b720`, `0x81b0d334`);
2. for each simulation that is enabled (a byte at +0x1b4) whose operator set (an index at +0x1b0 into a list at data +0x60) is not
   empty: take one free workspace slot from the world's pool (a lock, a scan of a flag array at +0x120, a slot pointer array at
   +0x110, an unlock: the SDK's mutex functions, which are host code), fill a step-info record on the stack (the step, the world, the
   simulation, the slot, a flag from +0x160), call the preparation `0x81b0e600`, a special path `0x81dddcc0` when the simulation's
   mode byte (+0x180) is 1, then call the simulation's operators in order: each is an object whose virtual function at vtable
   +0x28 is called with the step-info (that is where all the arithmetic is), then the post-processing `0x81b3f470` / `0x81b0fe60`
   (which gives the slot back);
3. a closing helper `0x81b0bd1c`.

Around every one of these a profiler marks the time: when a byte at `0x84d6b478` is set, timestamps and event words go into a ring
the thread's context holds at +0x3e8, and scope names go to a second object at +0x3e0. The byte is 0 in the shipped game, so these
are never taken in the recordings below (a native version declines when it is set).

The operators are the real work: the simulate operator (`0x81b47080`, entered through its thunk `0x81b47078`) runs the solve
(`0x81b56de0`: the constraint sets bend, link, bendlink, range, stretch, then collide and solve `0x81b58720` with its kernels), the integrate
operator (`0x81c66a60` -> `0x8003d320` -> `0x8003dac0`) and, in other operator objects, skinning (`0x81db9a40`, `0x81cdff40`). Seven of
these kernels are native units since PHYS1 to PHYS3 (bend, link, bendlink, range, stretch, clothbox, collide mode 0, capsule); the
rest is translated.

## 2. The boundary recorder (a check build)

`engine/host/hl_cloth.c` (new), `host/hl_storelog.c` (JOBS13's store log, its buffer enlarged to 1 M stores and with accessors),
`nx2/rtgen.py` (only with `RX_STORE_LOG=1`: every lifted indirect call and indirect tail jump reports its target while the
thread's log flag is set; a normal build's runtime header is byte for byte the same as before). Switches (all in
`docs/SWITCHES.md`):

- `HL_CLOTH_TIME=1`: every call timed (rdtsc around the translated function) and counted; report every 10 s. Any build.
- `HL_CLOTH_REC=1` (world step) or `=2` (the integrate operator `0x8003d320`), a build with `RX_STORE_LOG=1`: each call runs with the store
  log and the call-out log on. Per call: stores, distinct bytes written, bytes whose last value is not their first (net), runs of
  consecutive net bytes, bytes by region (the call's own stack, the arguments' objects, the simulations and their data, the
  thread's context records, the rest by 64 KB block), and the indirect call targets. `HL_CLOTH_DUMP=<file>` writes one line per
  call (and the net runs of the first 200). `HL_CLOTH_EVERY=n` records one call in n.
- Run it with `HL_MATH=0`: the log keeps the stores of the translated code, and a native unit's stores are not in it.
- Not logged: atomic read-modify-writes, bytes the host itself writes (the SDK mutex), and all reads. A replay check does not need
  the reads (the memory is rewound to the old values of the written bytes and the same function is run again); the inputs a native
  version reads are read off its own code.

## 3. What the recordings say

Build cl1 / cl2 (this branch on the shared lift of 5 Dec, `-Block`, check build), main PC, `HL_MATH=0 HL_CLOTH_REC=1`, scene with its
save, 150 s runs (the first 100 s are the boot, so the counts include calls made at 350 fps in the title; the per-call means are
what matter). Market (market-mid / market-spin, map `Market_Child`) and Kakariko (kakariko-village / castle-move, map
`KakarikoVillage_Child`).

| per call | Market | Kakariko |
|---|---:|---:|
| calls recorded | 289,210 | 145,835 (build cl1) |
| log overflowed (1 M stores) | 0 | 0 |
| stores | 4,285 (max 24,882) | 2,575 (max 25,557) |
| bytes stored (with repeats) | 31,493 | 18,803 |
| distinct bytes written | 6,561 (max 26,021) | 4,379 (max 25,237) |
| net-changed bytes | 2,948 (max 18,693) | 1,817 (max 15,584) |
| runs of net bytes | 737 (max 4,177) | 468 (max 4,004) |
| of the net bytes: the call's own stack | 807 | 660 |
| the x1 record on the caller's stack | 188 | (cl1 did not name it) |
| the world object | 1 | 1.5 |
| the thread's context records | 0 | 0 |
| the rest (heap, 160 / 99 distinct 64 KB blocks over the run) | 1,951 | 1,156 |
| indirect calls | 52.5 | 47.9 |
| distinct indirect call targets (all depths) | 38 | 38 |
| simulations a call | 1.00 | 1.00 |
| operators a call | 4.0 | 4.0 |
| ticks a call with the log on (not the game's cost) | 588,514 | 302,654 |

So: **the write set of a call is small (about 3 KB net, 6 KB distinct, 25 KB at the most) and the set of indirect call targets of the whole
step, at every depth, is closed at 38 addresses in both scenes** (`docs`-level: the simulate operator's thunk, the six constraint and
skin / bone operators, integrate, the profiler scope pair `0x8169d3a0` / `0x8169d590`, the library copy `0x8575cdc0`, and a dozen
thunks of one to five instructions). The direct and indirect call closure of those 38 entries and of the step is 454 functions,
107 k instructions (SDK helpers included: an upper bound).

Calls a frame and cost (HL_CLOTH_TIME=1, HL_MATH_TIME=1, cl2, units native as in main; windows of 1,080 presents, in play):

| | Market | Kakariko (castle-move) |
|---|---:|---:|
| world steps a frame | 54 to 60 | 20 to 28 |
| ticks a step, units native | 144 k to 187 k (median 158 k) | 72 k to 134 k |
| ticks a step, `HL_MATH=0` (all translated) | 281 k to 352 k | 173 k to 297 k |
| CPU a frame (ticks x steps, this PC's counter ~4.2 GHz) | ~2.1 ms | ~0.5 ms |

A world has few particles (the net runs of 12 bytes, a position, number 8 to 23 a call in the Market): the per-call cost is dominated by
the framework around them, not by arithmetic. Of a Market step's 158 k ticks (other-worlds root, native units): the simulate driver
0.57 calls a step at 236 k, the solve in it 127 k (collide and solve 42 k), integrate 76 k (`0x8003d320` 66 k, `0x8003dac0` 58 k), skinning
22 k a call (0.9 a step).

## 4. The integrate operator recorded too (`HL_CLOTH_REC=2`, build cl3, `HL_MATH=0`)

`0x8003d320(dt in s0, x0, x1, x2, x3, ...)` is the integrate operator's body (its 3,026-instruction routine `0x8003dac0` is a direct callee).

| per call | Market (198,803 calls) | Kakariko (18,205 calls) |
|---|---:|---:|
| stores | 746 (max 5,480) | 530 (max 5,318) |
| distinct bytes written | 1,098 (max 3,906) | 966 (max 3,810) |
| net-changed bytes | 601 (max 2,907) | 512 (max 2,852) |
| runs of net bytes | 86 (max 288) | 79 (max 275) |
| of the net bytes: x2's object (the particle positions: runs of 12 bytes, the fourth lane untouched) | 198 | 138 |
| the caller's frame above the call (a result struct: runs of 20, 24, 3, 1, 1 bytes at the same offsets) | 98 | 65 |
| its own stack | 304 | 310 |
| the world, the thread's context | 0 | 0 |
| **indirect calls** | **0 in all 198,803 calls** | **0** |

No virtual callee at all in either scene (the 33 indirect calls of the routine's text are in branches these scenes never take), and a
write set of about 600 bytes for a call that costs 41 k to 42 k ticks (26 % of a Market step). That is a compute-heavy, small-boundary
unit: the best candidate of the cloth step for the write-log check.

## 5. What it decides

The step can be checked exactly at its boundary: a write log of 3 to 6 KB a call, no concurrent writer to the world (one thread
steps it), a closed call-out set. The method works. But **the step function itself is not the place to gain**: its own 1,340 instructions
are glue (the profiler is off in the game), and the time is in the operators it reaches through 38 virtual targets, of which the
constraint kernels and collide are native already. A native "world step" that calls back into the translated operators is about 150
instructions of C for no gain; a native step with native operators is the sum of the remaining translated operators:

| remaining translated, by weight in a Market step | closure | state |
|---|---|---|
| integrate `0x8003d320` -> `0x8003dac0` (about 26 % of the step) | 39 functions, 7.2 k insns, 1.2 k FP | recorded above: no virtual callee, ~600 B written |
| the simulate driver's own glue `0x81b47080` (22.7 k insns of closure, 290 indirect calls) | | per-call allocation, transform sets |
| skinning `0x81db9a40` / `0x81cdff40` | 9.9 k insns new | partly native (skin unit) |
| collide mode 1 and the rest of `0x81b5a3c0` | | translated |
| range operator `0x81c67fa0` | 21 k insns closure, 11 k FP | native kernel, translated glue |

Next step: the integrate operator as a native unit (its own files `engine/native/src/physics/`, gate on `0x8003d320`), checked by a
write-log replay: run the translated call with the store log on, rewind the logged bytes to their old values, run the native call
with its stores logged, compare every byte of the first log's addresses and require that the second log has no address outside the
first. The recorder here supplies the log, the sizes (a few hundred stores) and the proof that nothing is called out of it.
