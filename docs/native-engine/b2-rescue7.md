# NATIVE batch 2, RESCUE7 (Sonnet): continuing the rescue list

Local branch `native/b2-rescue7` from `native/b2-rescue5` (not pushed). Code and game-free tests only: no game build, no run. Gate hashes are
placeholders (`00000000b2eb....`), TO RETAKE by the integrator (`python -I nx2/hl_gates.py <gen> --hash <addr>`). Everything is off by default. Method as in
`b2-rescue5.md` (shared policies in `hl/math/ArmOps.h`: Fast = Exact.h's Guard, then Total = ArmFma.h; an oracle test against the REAL lifted function, copied
from the local lift at run time, SKIP without it; mutants). Oracle runs need llvm-mingw's clang on PATH (the test executables load its runtime DLLs) and
`TMP`/`TEMP` on E:.

## 1. 0x80733be0 "fit": DONE (the call-free part answered; mode 0 stays translated)

x0 = a record, w2 = an index into a mode table (the global pointer at 0x84ca2d48 designates it; `idx < 3` picks word `idx`, else word 0), x3 -> two ints (a pixel
grid). The guest's mode word 0 goes to a translated callee (0x83c62370, the only call reachable without any other call: "1 frontier"): **the unit declines it before
reading anything it would store.** Modes 1 and 2 are call-free (419 reachable instructions, 198 FP) and are answered natively:
- the vertex source: the record `+0x98 + (sel < 2 ? sel : 0) * 0x18` (sel = word `+0xc8`) holds {limit (u32), pointer array (+8), count (+0x10)}; every pointer designates
  {limit, vertex pointer (+8), count (+0x10)}; a vertex is three floats at `vp + 12 * (k < limit ? k : 0)`. A count below one (signed) skips the level.
- each vertex goes through the affine 3x4 block (`+0x158`, three rows of four floats; y's product first, x fused in, z fused in, the constant added), then the
  4x4 block (`+0x188`, rows P0, P1, P2 and the w row P3): w first, then **each coefficient is divided by w on its own** (twelve `fdiv`s) and the three outputs are the same fused
  chain; the six minima / maxima start at the largest float / its negative and are updated with strict compares.
- no points (min > max on any axis) returns having stored nothing.
- otherwise dx, dy, dz are the ranges (a range at or below zero becomes 1.0 as a divisor); **flag mode** (mode word 2 and byte `+0x614` bit 0) widens x and y to a
  square of side `[+0x12c]` around the range's centre, stores the unit coordinates of the old range in it, and snaps the translation to the pixel grid of the two ints
  (`floor(v) / (size / 2)`, the floor as FCVTZS then minus one for a non-whole negative). The result is a 4x4 "fit" matrix: the projective rows combined with the scale-and-bias
  columns, then with a constant row (four floats: the guest reads `0x83e40490` when the int the pointer at 0x84ca5858 designates is 1, else `0x83e40ba0`); the vector forms
  are `fmul` then `fmla` chains in the guest's order, **including the products with the zero vector** (written, so a sign of zero or a rounding is the guest's).
- stores: `+0x618..+0x627` (four floats: 0, 0, 1, 1 in the plain mode; the margin ratios in flag mode) and `+0x238..+0x2a7` (the first twelve floats of the affine block copied,
  then the four rows). No result register (x0 is the record, untouched); d8-d15 come back with zero upper halves.
- Files: `engine/native/include/hl/math/FrustumFit.h`, `engine/native/src/math/FrustumFit.cpp` (the kernel: reads guest memory only through a callback, returns the plan,
  Fast then Total), `engine/native/include/hl/c/hl_b2eb.h` + `src/c/hl_b2eb.cpp` (C surface), `engine/host/hl_b2eb.c` (gate `00000000b2eb0001`, HL_REPLAY_UNIT `fit`,
  switches `HL_B2EB=fit|all`, `HL_B2EB_FIT=0|1`, counters). Host file syntax-checked with and without `-DA64_STORE_LOG=1`.
- Declines (all before any register or memory change): an FPCR bit but FZ; mode 0; a read outside the guest; a stored range overlapping the global cells the guest reads after
  its stores (the depth pointer, its int, the constant row); more than 65,536 points; any value outside the exact rules (subnormal, NaN, infinity, a division by zero, a
  fused sum on a midpoint that Total does not answer either).
- **Test:** `engine/tests/test_fit_oracle.py` (+ `fit_oracle_lift.c`, `fit_oracle_drv.cpp`): random scenes (a record, a mode table, up to three vertex slots of up to eight lists of up to six
  points, a pixel grid with 0 / negative sizes, structured scenes of 0 / +-1 / +-0.5 / 2 entries a quarter of the time) go through the kernel and through the REAL lifted `f_80733be0`
  (its eight callees are stubs that fail the test if reached; mode-0 scenes only check the native declines). Compared byte for byte: the whole 1 MB window except the
  guest's stack, plus x0, x19-x30, sp and v8-v15 as the epilogue leaves them. Per FPCR.FZ off / on, 20,000 runs each: answered 17,350 (1,450 by the Total policy; modes 1 / 2:
  8,913 / 8,437; pixel mode 4,154; with stores 14,438, nothing to store 2,912), declined 968 (5 %: the generator includes +-0 entries; the test fails above 10 %), mode-0 scenes 1,682, **0 mismatches**, bad regs 0 (also 40,000 runs at other seeds).
- **Mutants** (local copies, not in the repo): 37 mutants of the kernel (affine / projective chains, division order, min / max rules, empty test, flag-mode centre / half /
  rectangle entries, negation of the maxima, the translation's order, the pixel snap (floor, half sizes, which size divides), every vector chain and the constant-row
  index, the row picked by the depth int, the loop limits, the selector, the mode index, the flag bit); 32 killed with 400 to 4,500 mismatches each (6,000 runs). Survivors: `min >=` for
  `min >` (equal values differ at most by a signed zero the guest's own compare does not tell apart), the last bit of the initial maximum (any real vertex overrides it),
  `dz > 1e-30` for `dz > 0` (equal for ordinary data), `dx >= 0` (a decline-only difference: the driver now fails above 10 % declines), and the zero-vector product's second operand
  (a sign of zero only; killed once the generator got +-0 entries: 12 mismatches in 40,000 runs).
- **Not covered by the oracle (reading only):** FPSR flags (all but IXC decline by construction) and the replay's own checks of the write SET against the store log; run
  `HL_REPLAY=0x80733be0` in a `RX_STORE_LOG=1` check build before enabling. The unit has not run in the game.
- Risk: the first six words of the block copy are the affine block as the guest sees it at the call (no store can alias it, the offsets are fixed); a record whose vertex lists
  point into the record's own `+0x238` / `+0x618` window are read before any store (the guest does the same).

## 2. 0x835c1d10 stage 2 (occlusion mode 0): ORACLE RUN, 0 mismatches

The pending oracle (`engine/tests/test_mask_oracle.py`) ran against the lifted `f_835c1d10` (now in the local lift). Three faults of the test (not of the kernel) had to be fixed first:
- the oracle's stack (`x31 = 0x80000`) lay inside the occlusion grid (`0x60000..0xdffff`): the guest's own frame overwrote grid cells (a spurious mismatch in 9 of 20,000);
  the stack is now above the grid (`0x108000`);
- the lifted text has no bounds guard: a scene whose index or row arithmetic walks off the window crashed the oracle. The native now runs FIRST and the oracle is skipped
  when the native declines for a read outside the guest (the guest would read wild memory too); occlusion modes 1 and 2 (translated fillers, stubbed) are likewise not run on the oracle
  (the stub leaves the scratch unwritten), only checked to be declined; the generator no longer makes mode 3;
- coverage: half of the scenes are now "deep" (every depth below the query, sparse flag bytes with three densities), so the walk reaches its end and `rec + 0x30` is stored.
20,000 runs per FPCR.FZ setting: answered 19,511 (with the occlusion object 10,737; `rec+0x10` stores 14,706, `rec+0x30` stores 98), skipped 489, **0 mismatches**, v8 bad 0.
The driver now fails if the native declines a read outside the window (that count is 0: a kernel address bug can no longer hide as a skip) and counts the filler-mode declines apart (468).
**Mutants** (33, 20,000 runs per FPCR.FZ setting, final driver): 23 killed (every pack / arithmetic order of the box, the recip index and exponent, `mx` choice, the level shift, the slot and cell
strides, the found bits, the grid's stride, row stop, flag byte, accumulator mask and shift, the clear-versus-OR decision, the bit-0 test, `bx1` clamp, the base row). **10 survived**:
six are equality boundaries of float compares (`f4`, the grid's and the level's `d0`, `s8 < f6a0`, `tObj > ...`, `idx < cnt16`: random floats never tie) and four are **not** equivalent and
are therefore **not oracle-verified**: the `by0` and `by1` clamps of the box rows (a box leaving the image at the top / bottom), the level walk's multi-row step (`row_start += stride`), and the
`+ 1` of the reciprocal estimate's rounding. They are the replay's job (`HL_REPLAY=0x835c1d10`) or need directed scenes; the stage-2 unit must stay off until then. The unit stays off by default until the replay has run.

## 3. Not done (triage and next steps)

- **0x80210ae0 (p13): not started beyond the reading below.** 826 call-free instructions (237 FP, early `ret` at 0x80210d1c when the byte `[x2+0x96]` is negative), 8 frontiers (0x80200f10, 0x80211c00, a `blr`, 0x802175d0, 0x80204ee0 twice,
  0x80b51ed0, a `blr`). Read so far (asm `E:/OOT/scratch-b2-p13/asm/80210ae0.s`): entry `[x2+0x96]` signed byte negative returns at once (no store); `rec = [[x1+0x10]+0x188] + 0x4c * (b < [[x1+0x10]+0x180] ? b : 0)`;
  `[x2+0x48] != 0` goes to 0x80211348 (a frontier path); the first store is `[rec+0x18] = 0` at 0x80210b3c; then the record's flag word `[rec]` steers: bits of 0x5d0000 -> 0x802111dc, bit 21 ->
  0x80211888, bit 23 -> 0x8021156c, else the FP block at 0x80210b64.. (round-to-integral `frinta` of `(s3 + s1 * s0) * 0x461c4000`, then a division by the same constant: the exact rule is
  Arm's ties-away, not x86's `roundss`). Not started: the kernel needs the 0x4c record decoded from the callees' reads and a copy with a dirty mask (stores at 0x80210b3c and 0x80210c0c come before
  a re-read of [x20]). Next step as in `b2-rescue5.md`.
- **0x80833760 (p09): not attempted (analysis only; the earlier "skip" wording is withdrawn).** 548 instructions, 5 FP; 473 call-free instructions with a `ret` at 0x808339e0 and five
  frontiers (0x80210510 four times, 0x80834500). An object state machine (an in-place xorshift PRNG step, slot tables walked by loops, a frame record handed to the callees by pointer).
  Which conditions reach the `ret` without a call is not mapped (the p09 path map names the entry tests: `[x0+0xa8]`, the signed byte `[x0+0xc9]`, bit 0 of `w3`); the FP content is
  a single `r - 1`, so the gain would be the integer / memory work only. Not dropped: next step is the path map of the call-free `ret` (the state the stores reach) and, if it is a
  common path, a path-A unit that answers only that path.
- **0x81b409e0 (p20): a call-free path A exists; not written.** Entry: `w26 = [x3+0x40]`; zero, or `s0 <= 0` with w26 in {2, 3}, returns at once with no store. Otherwise the profiler scope:
  `slot = [tpidr_el0 + 0x20]` (the lift has `c->tpidr_el0`); slot null calls 0x816e1700 (the mutex path of the triage: decline); else `x19 = [slot + 0x3e0]`; `x19 == 0` skips every profiler call
  (`cbz x19, 0x81b40b58`, w8 = 1) and falls into the compute with no call at all; `x19 != 0` calls 0x816e09e0 / 0x800430a0 (decline). So **path A = slot non-null and `[slot+0x3e0] == 0`**,
  which is decidable from plain reads before any store, and is the likely production path (the profiler's per-thread record absent). The compute (0x81b40b58..0x81b40de8, 58 FP
  instructions, no call) is a per-vertex loop over 16-byte entries (`[x22+0x28]`, count `[x22+0x30]`) transforming a 4-lane vector by the 4x4 block at `x20 + 0x90` (mode 1) or
  with a distance test and a `fsqrt` / `fdiv` push-out (mode 3: `w26 == 3`, mode 2 similar with a scalar limit), storing through `[x21+0x20]` (mode 3, 1) or `[x23+0x18]` (mode 2).
  Next step: read 0x81b40ce8..0x81b40de8 (mode 2) and the exit at 0x81b40de8..0x81b40e80 (it still tests w8 for the scope exit), write the kernel over a read callback, answer path A, decline the
  rest; oracle through the lifted `f_81b409e0` with the four callees stubbed (reaching one fails the test), the TLS slot made by the driver (`c.tpidr_el0`). The view unit already calls a
  translated callee mid-body, so a later extension that calls the profiler scope translated is possible.
- **0x807352f0 (p15):** 672 instructions, 132 `fmadd`; the call-free prefix is only 46 instructions with 6 FP before the first call (0x802a5b60, the sqrt-slow stub). Not started.
- **0x8020c8a0, 0x8020dd20 (p13):** glue around 6 and 7 callees (1 and 9 FP instructions in their call-free parts): skipped with that reason; 0x8020dd20 needs 0x8020c8a0 and 0x80210ae0 as units first.
