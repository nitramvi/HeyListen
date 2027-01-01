# NATIVE batch 2, RESCUE1 (Sonnet): the units the packet agents left undone

Local branch `native/b2-rescue1` from `native/replay2` (not pushed); it contains `native/b2-p12` by merge. Code and game-free tests only: no game build, no run.
Gate hashes are placeholders (`00000000b2e5....`), TO RETAKE by the integrator (`python -I nx2/hl_gates.py <gen> --hash <addr>`). Everything is off by default.

## 1. 0x814ee4a0 `span` (b2-p12): finished
See `b2-p12.md`. New: `hl/math/ArmFma.h`, a TOTAL Arm FMADD (`arm_fmadd32(addend, n, m, fz, dn, &flags)`: any operands, FZ, DN, the FPSR flags; it is the
first thing `span_result` calls, after the table callback, so the unit never declines there). Test `engine/native/tests/arm_fma_test.cpp`: a NaN / invalid
truth table, 35,152 table cases and 1.3 million random, cancellation and tiny-range cases against the CPU's own FMA3 (MXCSR DAZ/FTZ as FZ), hand cases of
Arm's tininess-before-rounding flush, six mutants all failing. The header is separate from `ArmScalar.h` of `native/b2-g12` (names `kFma*`) so the two merge.
Also checked against the lift runtime's own exact FMADD (`recomp_fpe_fma32` of `a64_suyu.c`): `engine/tests/test_armfma_lift.py`, 4,000,000 triples (specials, NaNs, FZ off/on), same bits and FPSR flags (IXC apart): 0 differences. (So the replay will not report fpsr differences for `span`.)

## 2. 0x80731c40 (b2-p15): the volume-plane builder, DONE (all paths but the stale-register ones)
Not an inverse-matrix leaf in the sense of the triage: x0 = a list (count word +0x490, 24 entries of 16 bytes from +0x494), x1 = a 3x4 block, x2 = a 4x4 block,
x3 = optional reference direction (3 floats), w4 bit 0 = also the edge planes, s0 / s1 the two depths. It inverts the 4x4 (cofactors, one division), inverts
the 3x3 and carries the translation, builds the eight box corners (x, y = +-1; z = s1 for corners 0, 1, 4, 5 and s0 for 2, 3, 6, 7), maps each through both
inverses with a perspective divide per coefficient, then for six faces (a table of corner indices, guest 0x83f498ac, ints) makes a plane (the cross product
of two normalised edges, unit-checked to 2^-20, flipped to face the centre) and merges it into the list; with a reference it also makes six edge planes
(reference x face normal, crossed again) that must have every corner on the inner side. Merge: a stored plane with the same direction (|dot - 1| <= 2^-20)
keeps the larger offset (an offset-lane store), else the plane is appended (count + 1; the list is full at 0x18 and then every index clamps to slot 0, as the
game's `csel` does).
- Files: `engine/native/include/hl/math/PlaneSet.h`, `engine/native/src/math/PlaneSet.cpp` (the kernel on a copy of the list, tells which parts the guest writes),
  `hl/c/hl_b2e5.h` + `src/c/hl_b2e5.cpp` (C surface), `engine/host/hl_b2e5.c` (gate `00000000b2e50001`, HL_REPLAY_UNIT, switches `HL_B2E5=planes|all`,
  `HL_B2E5_PLANES=0|1`, counters). Syntax-checked with and without `-DA64_STORE_LOG=1` against the runtime headers.
- Arithmetic: every operation is the game's in the game's order and fused forms (the planes are compared with tolerances and merged on exact direction match).
  Two policies run the same code: `Fast` (Exact.h's Guard) and, if it declines, `Total` (ArmFma.h: also answers the exact-zero fused sums and binary32
  midpoints Guard gives up on; any flag but inexact still declines). Subnormals, infinities, NaNs and a division by zero decline.
- Declines (before any store; the unit stores at the end): FPCR bits but FZ; a read outside the guest; a count above 0x18; a corner index outside 0..7;
  a reference or the table overlapping the list; a zero determinant of either matrix (the game then continues on stale registers; not replicated); a length
  of infinity (the game's two constant-scaled branches 0x83e60ccc / 0x83e610e0 are not replicated).
- Stack: the game's frame is dead stack; v8-v15 upper halves are zeroed as its epilogue's `ldp d` does.
- **Test (the strong one):** `engine/tests/test_planeset_oracle.py` runs random inputs through the kernel and through the REAL lifted function (the text is
  copied from the lift at run time into a temp header, SKIP without it; the runtime is the kit's `a64.h` with the lift's `a64_fpx.h` / `a64_suyu.c`; run on
  the live `E:/OOT/builder-work/sa/gen` of 6 Dec ~03:00, the function is in `code_006*.c`). Per FPCR.FZ mode (off, then on with MXCSR FTZ|DAZ around the
  lifted call): 20,000 runs (a third with structured 0 / +-1 / +-0.5 / 2 matrices, half with a reference, a quarter with edge planes, lists pre-seeded from a
  first run so directions repeat, counts up to the cap): answered 19,428 (5,656 of them by the `Total` policy: exact-zero fused sums and midpoints), declined
  572, **0 mismatches** in the list bytes, v8-v15 as the epilogue leaves them (low half kept, upper half zero): 0 bad. Seven mutants (dot order, length
  order, offset max, flip, an edge corner, a determinant term, the output order) each fail with 200 to 3,800 mismatches (run on the scratch copy of the test).
  **Not covered by the oracle (verified by reading only):** the write SET (the oracle compares final bytes; the kit's `a64.h` was not built with
  `A64_STORE_LOG` here), FPSR flags, x19-x30. The replay (`HL_REPLAY=0x80731c40` in a `RX_STORE_LOG=1` check build) checks those; run it before enabling.
- `engine/native/tests/plane_set_test.cpp`: game-free hand cases (box, merge, singular, NaN, cap clamp, reference).
- Risks: the host struct is 0x4f0 bytes on the stack; `docs/SWITCHES.md` is not regenerated (`HL_B2E5`, `HL_B2E5_PLANES`); the unit has not run in the game. Stale-register paths (a zero determinant) always decline.

## 3. Not done (precise next steps)
Not started (context): 0x8025bcc0 (b2-p08), 0x80210ae0 FP block (b2-p13), 0x80833760 (b2-p09), 0x835c1d10 stage 2 (b2-p21), 0x81b409e0 (b2-p20),
0x8020c8a0, 0x8020dd20, 0x80733be0, 0x807352f0. The method that worked for 0x80731c40 and is reusable:
1. read the asm into a symbolic trace (scratch tools `E:/OOT/scratch-b2-rescue1/tools/sym.py` and `nest.py`: registers to expressions over the input
   arrays, fused forms kept; they ignore `fcsel`, have no `fabs` / `fsqrt` and no loop handling, so loops and selects are read by hand);
2. write the arithmetic as nested formulas over named minors, with a Fast (Guard) and a Total (ArmFma.h) policy running the same template;
3. check against the lifted function with the generic harness `engine/tests/planeset_oracle_lift.c` + `planeset_oracle_drv.cpp` + `test_planeset_oracle.py`
   as the model: map a guest window at the runtime's host base, copy the function's text into a temp header, run both, compare bytes (change the function
   text, the memory layout and the driver; a lifted callee is linked in the same way and called back by the native through a function pointer);
4. mutate each formula and the order of each fused sum.
For 0x8025bcc0: the only callee is 0x8025b910 (stays translated: link the lifted `f_8025b910` into the harness); read the addendum of `b2-p08.md` on
`native/b2-p08` (the 8-record loop at 0x8025c1e8, the nine float-to-half packs at 0x8025c4c8-0x8025c8a0 as one tested pure function, outputs at x20 / x21);
two determinants decline at 0x8025bd88 and 0x8025befc.
