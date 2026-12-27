# NATIVE batch 2, group g4b: 0x81cdefa0 (the skinning step's pair kernel)

Brief NATIVE-B2, role "group" g4b (one function). Code and game-free tests only: nothing here was built into the game or run in it.
Guest addresses are named; no game text is quoted. The disassembly used to read the code stays local (`E:\OOT\scratch-b2-g4b`).
Branch `native/b2-g4b`, from origin/native/replay (8f629b8ee).

## 0x81cdefa0 "skinpair" (a step of the skinning driver 0x81db9a40; 995 insns): DONE (code + test)

Files: `engine/native/include/hl/math/SkinPair.h`, `engine/native/src/math/SkinPair.cpp` (the kernel), `engine/native/include/hl/c/hl_b2g4b.h`,
`engine/native/src/c/hl_b2g4b.cpp` (the C surface), `engine/host/hl_b2g4b.c` (gate, switches, counters, the replay unit),
`engine/native/tests/skin_pair_test.cpp`, plus two lines in `engine/host/hl_math.c` (see Integrator).

### What it is (own words)
A leaf (no `bl`, no `blr`, no indirect branch; 408 FMUL, 306 FADD, no divide, no FMA, no compare of floats). Signature:
`x0` the post matrix (64 bytes: four rows of four floats), `x1` an array of 64-byte matrices, `x2` a second array of 64-byte matrices,
`w3` the count (bits 4..19 are the groups of 16 the main loop does, bits 0..3 the remainder loop; count = (w3>>4 & 0xffff)*16 + (w3 & 0xf)),
`x4` the output array. For each entry k: `out[k] = ((x2[k] x x1[k]) x x0)`, where `A x B` is the game's affine product also used by the sibling
kernel `skin` (0x81cdff40, hl/math/Skin.h): row i < 3 of the result is `(B0 a_i.x + B1 a_i.y) + B2 a_i.z`, row 3 is
`((B3 + B0 a_3.x) + B1 a_3.y) + B2 a_3.z`, every lane of a row computed, the left matrix's fourth column never read. In the first product the
left matrix (the lane scalars) is `x2[k]` and the right matrix (the vector rows) is `x1[k]`; in the second the left is the first product and
the right is `x0`. (`skin` is the same with the palette index picking its second matrix.) The main loop does 16 entries a round: it reads all
16 entries' inputs, then `x0` once, then stores all 16 outputs; the remainder loop does one entry at a time (read, compute, store).
No return value (void); the caller reads the output matrices. Prefetch instructions are the only other memory effect (no architectural effect).

### Native design
- `skin_pair_apply` (SkinPair.cpp): per entry, load the 8 rows, test them clean once (`Block::chk`: finite and, under FZ, not subnormal), run
  the two products with `Block::mulc / addc` (the translation's fast-path rules: a product must be above the smallest normal or an exact zero of
  a zero operand, a sum must be finite and, under FZ, normal or zero), the whole call tested once at the end; the results are built in a
  thread-local plan buffer and returned as a pointer; the HOST stores them (through `hl_replay_store`), so a decline writes nothing. Same helper
  structure as Skin.cpp (the `product` helper is repeated here, in this unit's own file).
- Overlap rules (decline code 1): an output that overlaps `x1`, `x2` or `x0` is declined, except an output EXACTLY equal to `x1` or to `x2`
  (in place), which is exact because the guest reads each matrix of a 16-block (and each entry of the remainder loop) before it stores that
  matrix's output, and an entry's output only overlaps its own input. A count of zero is declined (the translation runs; the guest would only
  zero d8..d15's upper halves).
- Host gate (`hl_b2g4b.c`): declines for an FPCR with a bit but FZ, for count 0; stores `64*count` bytes at `x4` with `hl_replay_store`; ORs IXC
  into FPSR (the replay ORs it into both sides; the guest raises it on any inexact operation); zeroes the upper halves of v8..v15 (the guest
  saves d8..d15 in its prologue and restores them with LDP of D registers: low halves as at entry, upper halves zero); leaves x29 and every other
  callee-saved register as at entry; the registers it uses as scratch (x8..x12, v0..v7, v16..v31) are caller-saved and not set. The guest's frame
  (0x2b0 + 0x50 bytes below the entry sp) is dead data.
- Callees kept translated: none (a leaf).
- Float notes: no FMA anywhere (the code is compiled with `fp contract(off)`), every operation a binary32 multiply or add with round to nearest
  (FPCR other than FZ declines); FZ handled by the Block rules; NaN / infinity / subnormal-under-FZ inputs and any result outside the rules
  decline (nothing is written: the translation runs, as with `skin`). SIMD lanes are the guest's: all four lanes of every row are computed and stored.
  The additions of one row are in the guest's order (they are commutative in value, so this only matters for NaN payloads and flags, both declined).

### How it was checked, without the game
1. An instruction-level emulator of the function's ARM (13 mnemonics: LDP/LDR/STP/STR of Q registers, FMUL / FADD by vector and by element,
   the loop's integer and branch instructions) was run on random inputs of 1, 3, 15, 16, 17, 20, 31, 32, 33, 37 entries (every path: the groups
   of 16, the remainder loop, both) and in place over `x1` and over `x2`, against `out = product(product(x2, x1), x0)` as written above: 0
   differences in all outputs (bit exact). The emulator is local (`E:\OOT\scratch-b2-g4b\emu.py`, `chk.py`) and reads the local disassembly.
2. `skin_pair_test.cpp` (game-free; `python -I -B tests/test_native_engine.py --cxx <llvm-mingw clang++> --only skin_pair_test.cpp`, with
   llvm-mingw's `bin` on PATH to run the programs; it compiled and passed here, TMP on E:): four known answers (entries 0 and 2 of a 3-entry call,
   0 and 18 of a 19-entry call, on deterministic inputs) whose expected bits came out of the emulator of point 1; 8000 random calls against a scalar
   twin of the arithmetic with the translation's rules for a value it does not take (6 kinds of input: ordinary, one odd value (NaN, infinity,
   subnormal, the smallest normal, ...), exact zeros with 0,0,0,1 fourth columns, tiny values whose products underflow; FZ on and off; separate
   output, in place over either input): 5803 done, 2197 declined for a value, 0 differences, and the kernel never writes an input; the buffer rules
   (in place accepted, every other overlap with an input or the post matrix declined, adjacent buffers not an overlap, count 0 declined); declines
   leave no result; an overflowing sum is declined.
3. The proof against the guest is the replay: `HL_REPLAY=0x81cdefa0` (check build).

### Risks
- The native answers only the clean cases; in the shipped game's skinning inputs a decline is expected rarely (like `skin`: see `HL_B2G4B` counters
  `value` and `overlap`). If the skinned data of some scene is full of subnormals under FZ or non-finite values the unit simply declines.
- The plan buffer is thread-local and grows to the largest count seen (64 bytes an entry).
- A count in the millions would store up to 64 MB through one `hl_replay_store` call (u32 length: fits, count < 2^20).
- Under a replay the translated function runs first and the native after the rewind; the native's single store is compared byte for byte.
- The gain: 995 insns of vector code through the lift (each Q register through the context file) become ~16 SSE operations an entry; measured
  `skin` (0x81cdff40) is the same shape. No fps claim here (no measure was run).

## For the integrator
- `engine/host/hl_math.c` gets four lines: the declarations `hl_b2g4b_skin_pair_gate` / `hl_b2g4b_on`, the gate line of 0x81cdefa0 (`return
  hl_b2g4b_skin_pair_gate(c) || cl_timer(18, c);`, hash unchanged: `9d6b409a64d3ea63` is the existing gate's own, re-take it from the one check
  build's lift with the others: `python -I nx2/hl_gates.py <gen> --hash 81cdefa0`) and, in `gates_extra()`, `hl_gate_on_81cdefa0 = time_on ||
  hl_b2g4b_on();` (note: before this change nothing raised `hl_gate_on_81cdefa0`, so HL_MATH_TIME did not actually time it; it does now).
- Switches (off by default): `HL_B2G4B=skinpair|all`, `HL_B2G4B_SKINPAIR=0|1`; `HL_MATH=0` turns it off. Regenerate the switch reference once
  (`python -I engine/scripts/list_switches.py`): not done on this branch (shared files).
- Check: `HL_REPLAY=0x81cdefa0` in a check build (`RX_STORE_LOG=1`), then once with `HL_REPLAY_CONTROL=1`. Neither a result register: `ret_x` and
  `ret_v` are 0. The function sits under 0x81db9a40 (its caller, the skinning driver) in the cloth / character skinning of Market: name only this
  function (or run it first, since an outer replayed unit runs this one translated by the nest rule).
- Counters: `hl b2g4b: skinpair: calls N native N (M matrices) declined N (fpcr or count, overlap, value)` every 10 s and at exit.
- Sibling still to do by other agents: 0x81b56000 (g4c).
