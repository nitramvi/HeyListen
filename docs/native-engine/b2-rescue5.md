# NATIVE batch 2, RESCUE5 (Sonnet): continuing the rescue list

Local branch `native/b2-rescue5` from `native/b2-rescue1` (not pushed). Code and game-free tests only: no game build, no run. Gate hashes are placeholders
(`00000000b2e9....`), TO RETAKE by the integrator (`python -I nx2/hl_gates.py <gen> --hash <addr>`). Everything is off by default. The method is RESCUE1's
(`b2-rescue1.md` section 3): a symbolic pass over the guest's dataflow (local tools, `E:/OOT/scratch-b2-rescue5/tools/tr.py`), the arithmetic written as
nested named formulas, the shared policies in `hl/math/ArmOps.h` (Fast = Exact.h's Guard, Total = ArmFma.h), an oracle test against the REAL lifted
function (copied from the local lift at run time, SKIP without it), mutants.

## 1. 0x8025bcc0 "view" (b2-p08): DONE
x0 = a camera-like record, x1 -> two output pointers (x20, x21). Entry: when record `+0x5f8` bit 2 is clear and byte `+0x5f0` bit 0 is clear the guest returns 0
with no store (the unit answers that without reading more). Otherwise it calls the **translated callee 0x8025b910** (kept translated; it makes the 4x4 block
at `x0 + 12` of its argument `rec + 0x198` and returns that pointer in x0), then:
- inverts the record's 3x4 affine block (`+0x110`, rows of 16 bytes) as a 3x3 inverse (one `fdiv`) with the translation carried through it;
- inverts the 4x4 block (24-term determinant, adjugate scaled by 1 / det) and keeps it as four rows X, Y, Z, W of {x, y, z, const};
- picks two clip depths from the int the pointer at `0x84ca5858` designates (0 / 1 / 2+) and from the block's entries 10, 11, 14;
- maps the eight clip-box corners (x, y = +-1; corners 0..3 at the near depth, 4..7 at the far depth) with a perspective divide (a corner whose |w| is at or below
  2^-23 keeps its coordinates) and then the 3x3 inverse;
- stores at x21: the word 3 (+0), the midpoint of the near and far centres (+0x10), its radius from corner 4 (+0x1c), the near centre (+0x20), the far radius (+0x2c),
  the far centre (+0x30); at x20: a constant 64-bit word (+0), a 48-byte copy of record `+0x248` (+0x10), and eight words (+0x40..+0x5f) of packed fields: four
  byte clamps of fractions, two 12-bit fields, flag bits, and **seven float-to-16-bit packs** (`pack16`, one tested pure function: sign, exponent 113..142 rebiased
  to 1..30, ten mantissa bits truncated, a flush to a signed zero at or below 2^-14, infinity at 2^16, NaN as `sign|0x7fff` quiet or `sign|0x7dff` signalling).
- Files: `engine/native/include/hl/math/ViewVolume.h`, `engine/native/src/math/ViewVolume.cpp` (the kernel), `hl/math/ArmOps.h` (the policies, shared by the next units),
  `hl/c/hl_b2e9.h` + `src/c/hl_b2e9.cpp` (C surface), `engine/host/hl_b2e9.c` (gate `00000000b2e90001`, HL_REPLAY_UNIT `view`, switches `HL_B2E9=view|all`,
  `HL_B2E9_VIEW=0|1`, counters). Host files syntax-checked with and without `-DA64_STORE_LOG=1`.
- Host flow: the unit reads x20 / x21 and peeks bytes `rec+0x1a0` / `rec+0x1a1` (the callee's argument `+8` / `+9`). The callee's lifted text returns `x0 + 12` at once, storing only dead
  stack, unless one of them is 1. **Neither is 1 (answered in the oracle's setting): the unit does not call it**, reads the block at `rec+0x1a4`, runs the kernel (Fast then Total) and
  stores exactly the guest's bytes; every decline there is CLEAN (no register touched: `hl_replay.c` counts a decline as dirty when any `c->x` / `c->vreg` differs from entry).
  **One is 1 (the callee does real work; its text past the first 6,000 characters was not read for idempotence): the unit runs it translated on the guest's stack position
  (`sp - 0x120`), reads the returned block, and after a later decline restores the whole saved `Ctx` and lets the translated function run (the callee then runs a second time);
  that case has its own counter ("after a real callee call") and the replay will show whether the second run is harmless.
- Declines (before any call or register change on the common path): an FPCR bit but FZ; a read outside the guest; an output range overlapping the record window, the other output, the
  depth cell or the constant; **a zero determinant of either matrix** (the guest then continues on stale stack registers: not replicated); any value outside the exact rules
  (subnormal, NaN, infinity, a division by zero, a conversion outside int32).
- Arithmetic: every operation is the game's, in its order and with its fused forms (the 4x4 determinant and adjugate as nested fused sums over products and fused minors of
  rows 1..3; `fcmp / fcsel` clamps as written).
- **Test (the strong one):** `engine/tests/test_viewvolume_oracle.py` (+ `viewvol_oracle_lift.c`, `viewvol_oracle_drv.cpp`): random records go through the kernel and through the
  REAL lifted `f_8025bcc0` with the REAL lifted callee `f_8025b910` linked (the driver sets the record so that the callee answers at once, which leaves the 4x4 block under its
  control; the callee's own paths are not exercised). Both output blocks are compared byte for byte (with a 0xA5 sentinel, so a stray or missing store shows), the record must be
  unchanged, x0, and v8-v15 as the epilogue leaves them. Per FPCR.FZ off / on: 20,000 runs each (a third structured with 0 / +-1 / +-0.5 / 2 entries; pack inputs random bit
  patterns, NaN / infinity payloads and exponent-boundary patterns; fields log-uniform over 2^-20..2^20 half of the time): answered 17,576 (5,134 by the Total policy),
  declined 427, nothing-to-do 1,997, **0 mismatches**, v8-v15 bad 0. 31 mutants (determinant orders, minors, adjugate entries, clip depth choice, corner order, centre sums,
  radius order, every pack edge, packed-word assembly, clamp constants) each fail with 4 to 2,600 mismatches except one equivalent mutant (swapping the sign of the 4x4
  determinant: 1 / -det scales every row by -1 exactly and the divide cancels it).
- `engine/native/tests/view_volume_test.cpp`: pack16 against an independent reference over every sign and exponent, an identity camera, zero determinants and NaN decline.
- **Not covered by the oracle (reading only):** the write SET is checked by the 0xA5 sentinel inside the two blocks only; FPSR flags (all but IXC decline by construction), x19-x30.
  The replay (`HL_REPLAY=0x8025bcc0` in a `RX_STORE_LOG=1` check build) checks those and the callee's interplay; run it before enabling. The unit has not run in the game.
- Risks: the callee's own branches (the wide-ratio hook writes `rec+0xb0`) run translated, so they are as in the game; `docs/SWITCHES.md` is not regenerated (`HL_B2E9`, `HL_B2E9_VIEW`).

## 3. 0x835c1d10 stage 2 (occlusion mode 0) - WRITTEN, NOT ORACLE-VERIFIED

- Files: `engine/native/src/math/MaskKernels.cpp` (`recip_estimate`, `cvtzs`, `Occlusion`, `occlusion_branch`; `mask_update` uses it and fills `store30/word30`),
  `engine/native/include/hl/c/hl_b2p21.h`, `engine/host/hl_b2p21.c` (stores addr30), `engine/native/tests/mask_kernels_test.cpp` (H6 relaxed, random occlusion draws removed).
- Oracle test written and ready: `engine/tests/{mask_oracle_lift.c, mask_oracle_drv.cpp, test_mask_oracle.py}`. It SKIPs because `f_835c1d10` is not in the local lift
  (`E:\OOT\builder-work\sa\gen` is being regenerated; only `a64_table.c` mentions the name). Next step: when the definition exists run
  `python -I -B engine/tests/test_mask_oracle.py --cc <llvm-mingw clang> --cxx <clang++>` (TMP/TEMP=E:/OOT/tmp), then mutate recip, box clamps, level loop, base scan, OR-vs-clear.
- Declines: mode != 0, overlap, read outside guest, value outside the exact rules. The p21 doc's "uninitialised v2 lane" claim was wrong: lane 0 is r-s.
- `mask_kernels_test` passes. Do NOT treat stage 2 as verified; keep it off until the oracle or the replay has run.

## 4. Not done (triage and next steps)

- 0x80210ae0 (p13): 826 call-free insns, 8 frontiers. Stores at 0x80210b3c and 0x80210c0c happen before a re-read of [x20], so the kernel must work on a copy of the 0x4c record
  with a dirty mask. Plan: path-A fast unit (Fast policy, decline otherwise), oracle against the lift like unit 1.
- 0x80833760 (p09): asm folder not found in scratch; start from the b2-p09.md path map.
- 0x81b409e0 (p20): map the path to the mutex first; HL_REPLAY_UNIT_B with hlb_mutex_*.
- 0x80733be0 (p15): best next candidate (1 frontier, 198 FP). 0x807352f0 (p15), 0x8020c8a0 and 0x8020dd20 (p13): untouched.
