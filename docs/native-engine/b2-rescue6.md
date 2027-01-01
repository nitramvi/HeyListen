# NATIVE batch 2, RESCUE6: 0x8173b340 (EPA) as a native unit, and the first pass of four more

Local branch `native/b2-rescue6` from `native/b2-rescue2` (not pushed). Code + oracle test only: no game build, no game run. Guest addresses are named; no game text is
quoted. Gate hash is a placeholder `00000000b2e60002` (as the rescue2 doc planned), **TO RETAKE** (`python -I nx2/hl_gates.py <gen> --hash 8173b340`).
Files are new (nothing of `hl_b2r2.c` touched): `engine/host/hl_epa_body.h` (the body), `engine/host/hl_b2r6.c` (gate, switches, counters, `HL_REPLAY_UNIT`),
`engine/tests/epa_oracle_test.c` + `test_epa_oracle.py` (the oracle), one line in `tests/oracle_lib.py` (`HL_ORACLE_CFLAGS` for the mutants).
Switches (off by default): `HL_B2R6=epa|all`, `HL_B2R6_EPA=0|1`, `HL_MATH=0`. `docs/SWITCHES.md` / `engine/docs/switches.json` are not regenerated (the integrator runs
`python -I engine/scripts/list_switches.py` once).

## 0x8173b340 EPA: DONE (whole function native, helpers called back), oracle CLEAN
Role, layout and the main-loop decisions are in `b2-rescue2.md` (analysis) and in the header comment of `hl_epa_body.h`. Design decisions this time:
- **The whole function is native**, not a split at the helper calls: the native body calls back through `hl_translated()` the two shape virtuals (slot +8 box, slot 0 support)
  and the four helpers 0x81738fa0 (GJK), 0x8173a220, 0x8173a5c0, 0x8173ae00, with the callees' sp = entry sp - 0x160 (the guest's own frame). The guest's spill and saved-register
  stores are dead stack (the replay skips bytes below the entry sp), so only the buffers the callees read are written (plain stores). All stores to the object, the caller's
  buffer (x1) and the two output arrays (o+0x70 / o+0x78) go through `hl_replay_store`.
- **Declines.** Before the first store (entry checks: FPCR other than FZ, `hl_game_ok` ranges, outputs aliasing the object, the constants block; then the pure prologue with the
  two box virtuals): no trace. After it (GJK and the helpers have written the object): a snapshot of o[0 .. 0x4e40) taken at the first store is put back and the call declines, the
  translated function runs from the start (helpers are deterministic given memory). Reasons of a late decline: an MXCSR invalid / denormal / divide-by-zero / overflow / underflow
  flag anywhere in the call, a NaN reaching a comparison, a zero direction (the guest raises DZC there), a count / index / mode outside the arrays (the guest spins or walks off), a
  missing translated target. Counters per reason and per path (`hl b2r6:` line every 10 s and at exit). **In a replay, a late decline is counted "with a trace"** (the rollback
  stores are logged): that counter is not a bug there, it is the late-decline count (zero in the 100,000 test calls).
- **Exactness.** The host MXCSR follows FPCR.FZ (FTZ|DAZ), flags cleared, read back before every callback and at the end. Single / double operations in the guest's order
  and fused forms (none fused here: the plane cross products and sums are separate double multiplies and adds), `fcvt` roundings, sqrt / divide, the bit-trick square-root
  estimate (`0x1fbb4000 + (bits >>s 1)`), FMAX with +0 above -0. Lane 3 of the rotated vectors is not computed (the guest discards or replaces it).
- **Game quirk kept (read from the asm, not hit by the oracle):** in the edge case (mode 2) the second vertex index byte is read at `o + 0xd60 + next + 2` with `next` NOT scaled
  by 4, while the first is at `o + 0xd60 + idx*4 + 2`. The native does the same.

### Oracle (real lifted text, mocked shapes)
`python -I -B tests/test_epa_oracle.py [trials] [mutant ids]` from `engine/` (`OOT_EXEFS` = the dump's exefs, `HL_GEN` / `HL_RT`; SKIP without them; llvm-mingw clang first on PATH; TMP/TEMP on E:).
The lifted function and its direct-call closure are copied at run time; the two shape virtuals are made-up functions in the call table: slot +8 accumulates a point cloud's box
into the {min, max} buffer, slot 0 returns the support points (A along the direction, B along the direction rotated back, in B's frame `R (p - t)`). Inputs: grid / unit /
random / round-blob shapes (1 to 91 points), identity / axis / permutation / general-quaternion rotations, near and far translations, six tolerances (0 to 1e-2), a caller's
initial simplex a third of the time, the object pre-filled with garbage a quarter of the time, FPCR.FZ a third of the time.
- **100,000 calls: 100,000 compared, 0 declined, 0 mismatching bytes, 0 outside stores, 0 register differences, 0 FPSR differences** (FZ 33,331). Paths hit: non-overlap exit 29,801,
  vertex-first 21,023, face finish 3,750, edge/refine finish 45,426, refine (the double-precision plane) 686, accepted vertices 349,758, visible-list walk 196,551, new-face branch
  132,183, state 8 first query 143,877 (far branch 24,773), output modes 1: 50,824, 3: 49,176.
- **Not hit by any input (verified by reading only):** the output mode 2 (edge; the GJK sets it for a two-vertex feature, my mock shapes never gave one), the 64-vertex cap (`capped`,
  the cap exits), the path through the cap's face finish. Their native code is the guest's text read once more; the replay counters (`mode2`, `capped`) will show them in the game.
- **Mutants** (`-DEPA_MUTANT=n`, ids 1-11: dot-sum order, estimate constant, the rotation's sum order, the plane's cross sign, the refine key's max, FMAX as min, the face-point sum
  order, `0 - x` as a negation, the visible-list count, the narrowing of the refine sum, the box scale): all found by the replay (3 by the fault the mutated state causes in the translated
  helpers; 4 and 10 needed a stronger form than my first version of them, which was equivalent on this domain).
- **Run caveat:** the live lift folder (`E:\OOT\builder-work\sa\gen`) had no `code_*.c` at the time (a lift run held `gen.lock`), so the test ran on the 1 Dec lift snapshot
  `E:\OOT\gamemap\gen-snapshot` with the 6 Dec `a64.h` of `E:\OOT\scratch-b2-rescue2\gen-snap` (`HL_GEN` / `HL_RT`). The function text does not change between them as far as the
  helpers' semantics go; run it again on the current lift before the integrator relies on it.

### For the integrator
Retake the hash (`00000000b2e60002`); one check build with `HL_REPLAY=0x8173b340` on a scene with real colliders (the only thing the oracle could not give is the real shape virtuals:
the box slot's lane 3, the support slot's w lanes and the constants block 0x84cbe428 -> +0x250 / +0x150 / +0x60 are read from the guest at run time). Watch `declined (...)` in the
`hl b2r6` line: a high "flags" count would mean the real shapes make lane-3 junk (the guest's FPSR would then carry flags the native does not model: decline is the safe answer).
Cost: a 20 KB snapshot copy per call (about a microsecond); the helpers (GJK etc.) stay translated and dominate, so the gain is the function's own 0.14 ms (HOT40 rank 18) less that copy.

## 0x8007e200, 0x800493e0, 0x800453f0: WRITTEN SKIPS (first pass, asm in `E:\OOT\scratch-b2-rescue2\asm`)
Method: callee list, `bl` / `blr`, atomic instructions, FP density, the PLT stubs' targets (3-line stubs to 0x8572f020 / 0x8572f300 libc, 0x85104a80 / 0x85104aa0 and the like SDK sync).
- **0x8007e200** (551 insns): 26 `bl`, 4 `blr`, no FP at all, 12 LSE atomics (`ldadd`, `ldaddal`, `ldset`) and 3 `dmb`. A reference-count / flag glue around calls. SKIP: nothing to compute; native
  would only be glue and the replay's atomic API would have to cover `ldaddal` + fences.
- **0x800493e0** (716): a member-function-pointer thunk (`tbnz w9,#0` selects virtual vs direct), a mutex pair (0x83c62460 / 0x83c62470 stubs), 18 `bl`, 14 `blr`, 14 `ldclr` + 10 `ldset` atomics
  (bit flags), 65 FP instructions in nine short, scattered blocks (lines 223-677) between calls: no pure FP sub-kernel of any size. SKIP (virtual dispatch + atomics + locks).
- **0x800453f0** (864): 32 `bl` (four pairs of the same sync stubs), 8 `blr`, 12 `cas` + 4 `ldadd`, 16 FP instructions in one block (lines 64-85). SKIP: sync and refcount glue.

## 0x805621c0: classified, NOT skipped, deferred with a precise next step
1045 insns, 16 `bl`, no `blr`, no atomics, 147 FP instructions, a 16.5 KB frame. It is a grid traversal: scalar float (scvtf / fcvtzs cell indices, fabs, fmaxnm, fcsel clamps, per-axis
slab arithmetic) around ONE heavy callee, 0x80563240 (919 lifted lines, itself a caller of the libc stub 0x8572f020 = the 8 `bl 0x83c62370` of the caller), the three small helpers
0x839028a0 / 0x83902d80 / 0x83903960 (139-191 lifted lines each, no callees: pure FP kernels, called once each at lines 931-963 of the asm) and a pool of 8 list nodes (lines 1003+).
Next step: (1) oracle-check the three leaf kernels first (they are pure: `oracle_lib.py` closure of each, random inputs, no mocks); (2) the traversal with 0x80563240 as the callback
the way EPA calls 0x81738fa0, the object snapshot being the cell grid it writes; (3) gate HL_GATE(805621c0, "00000000b2ea0001"). The first two items are small, the traversal is the work.
