# Native batch 2, group g1c: 0x820e2520 and its callee 0x820e1ae0 (the crowd step's probe)

Brief NATIVE-B2, role "group" g1c, branch `native/b2-g1c` (from `origin/native/replay`). Code and game-free test only: nothing was built into the
game and no game run was made. Both gate hashes are placeholders, TO RETAKE by the integrator from the one check build's lift.

| address | rank | status |
|---|---|---|
| 0x820e2520 | 12 (NavMeshCAStepDepWorker, 0.26 ms self on Market) | **done** (native, game-free test against an interpreter of the guest's instructions, replay unit) |
| 0x820e1ae0 | callee | **done** (it is the shared second half of the first; a gate and replay unit of its own) |

Files: `engine/native/include/hl/math/CrowdProbe.h`, `engine/native/src/math/CrowdProbe.cpp` (the kernel), `engine/native/include/hl/c/hl_b2g1c.h`,
`engine/native/src/c/hl_b2g1c.cpp` (the C surface), `engine/host/hl_b2g1c.c` (gates, switches, counters, replay units),
`engine/native/tests/crowd_probe_test.cpp` (the test), the regenerated `docs/SWITCHES.md` and `engine/docs/switches.json` (HL_B2G1C).

## What the function does

A point `A` against a capsule: the segment `P`-`C`, radius `w[0]`, in a frame of two axis vectors `M0`, `M1` (record +0x10, +0x20). It builds
the 32 four-float records of a table (the guest's "rows", 16 bytes each, read and replaced) from a byte table (32 rows of eight bytes, turned into
eight floats `K + kk * byte`, carried to the next row as two vectors) and, in the variants that have the point inside the radius, adds to a 16-byte
accumulator. It returns w0 = 1 or 0.

Arguments of 0x820e2520: x0 `A`, x1 `P`, x2 `C` (16 bytes each), x3 `w` (two floats), x4 `e` (two floats, the amplitude), x5 the 0x60-byte
record (+0 a pointer to the byte table, whose rows start 8 bytes in; +0x10 `M0`, +0x20 `M1`, +0x30 and +0x40 two vectors carried into the loops, +0x50 a
pair `s`), x6 a pointer to the pointer of the rows, and the first stack word (the guest's `[sp]` at entry) the pointer of the accumulator.
Constants: the pointer at guest 0x84ca4680 (adrp 0x84ca4000 + 0x680) leads to a block with `K` at +0x40, `ONE` at +0x60 (the 1.0 vector) and a pair
at +0x1e0 (`kk`, LD1R of 64 bits: the pair twice). 0x820e1ae0: x0 `A`, x1 `P` (lane 3 is the radius), x2 the second point, x3 `e`, x4 the record, x5 the
pointer to the rows' pointer, x7 the accumulator.

Flow of 0x820e2520 (the guest's addresses, for the replay's first mismatch):
1. `s[0] == 0`: return 0 (nothing stored). The kernel declines a non-ordinary `s[0]`.
2. `L = (M0.d)^2 + (M1.d)^2` of `d = C - P` (dot products as `(x + y) + z`, the guest's dup / faddp / fadd). `L == 0` (0x820e2bf8): the guest calls 0x820e1ae0 on
   `P` (lane 3 := `w[0]`) with a zero second point: the kernel runs `seg` directly. A subnormal `L` is declined.
3. `R = 1/sqrt(L)`, `dA`, `dB` the unit direction in the frame, `cr` the cross product of `A - P` with it. `w[0] > |cr|` (0x820e2740) is the capsule's own region:
   - `w[0]^2 > dist^2` (the distance beyond an end included): 0x820e28fc, the accumulator gets `old + (M1 dA - M0 dB) * ((w - cr) * e)` and every record is
     replaced by `kk` when `(dA * v2 - dB * v1) <= 0` of the carried vectors; result 1.
   - else `cr < 0`: return 0; else the guest's repeat of 0x820e1ae0 on the nearer end (a plain `seg` call), result by `seg`.
   - not inside: `cr < 0`: return 0; `w[0] < 1e-4` (0x820e266c, the thin loop): each record takes the crossing parameter `T2` when `0 < T1 < 1`, `0 < T2 < record`;
     otherwise (0x820e29b8) each record takes the smaller root of a quadratic when it is nearer. Result 0 both.
4. `seg` (0x820e1ae0): `c0 = |A - P|^2 - P[3]^2`. Negative: accumulator += unit(A - P) * sqrt(-c0) * e, records := `kk` where the carried value is not positive, result 1.
   Otherwise: records replaced by the quadratic's smaller root when nearer, result 0.

## Native unit

`probe_main` / `probe_seg` (`hl/math/CrowdProbe.h`) compute everything in registers (Vec.h blocks, the translation's own fast-path rules, tested once per call) and
write nothing: `ProbeOut` holds the result, the 32 records (`rows_written`), the accumulator (`out_written`) and the FPSR bits beyond IXC. The host stores
what it says: the accumulator, then all 32 records (the guest stores a record every iteration of every loop it runs, and none on the early returns), through
`hl_replay_store`. A call declines (the translation runs, nothing written) when: FPCR has a bit but FZ; the records or the accumulator overlap anything
the function reads (they are read and written in interleaved order by the guest); any value is outside the rules (NaN, infinity, subnormal where the guest's
results differ, a quotient of a zero divisor that the guest does not mask, `0/0`).

**Callees kept translated: none.** The one callee (0x820e1ae0) is part of this kernel. No indirect call. The function stores nothing else (its frame is dead
stack below sp: the guest's 0x90-byte frame and the copy of the record at sp+0x10 are never read after the call).

Registers: x0 = result (0 or 1, the guest's `and w0, w0, #1`); the others the guest touches are caller-saved (x1-x10, x12, v0-v7, v16-v31); x19-x30, sp, d8-d15 are
untouched by the guest. The replay compares x0 (`HLR_X0`), x19-x30, d8-d15, FPCR and FPSR.

## Float notes

- Every operation is the guest's, in its order and with its lane set: ".2s" instructions compute two lanes (a lane mask of 3) and zero the upper half, ".4s" four
  (a lane in an unused position still counts: its flags and NaNs are real in the guest). `faddp`-based dot products are `(p0 + p1) + p2` in both lanes. No fused
  operation (the function has none). Blocks give up (decline) exactly where Vec.h does: a non-finite result; under FZ a subnormal operand or tiny sum; a product
  or quotient that is neither above the smallest normal nor an exact zero of a zero operand.
- Divisions by a vector whose exponent field is zero are masked by the guest (`and 0x7f800000`, `cmeq 0`, `bic`, in the three loops at 0x820e26c8, 0x820e2a20,
  0x820e2aa4): the lane's result is zero, and the divide raised **DZC** (an exact zero divisor of a finite non-zero dividend). The kernel reproduces that: the lane
  is cleared and `ProbeOut.fpsr` carries DZC (bit 1; IXC is set by the host as the other units do). A subnormal divisor, or a zero or non-finite dividend (invalid), is
  declined. The unmasked divisions (the root quotient of the c0 >= 0 loops, 0x820e2b90 / 0x820e1cd8) decline on a zero divisor (inf / NaN).
- Compares (`fcmgt`, `fcmlt`, `fcmle`, `fcmeq`, `fcmp`) of ordinary values are exact; under FZ a subnormal operand declines (the guest flushes it and sets IDC).
  `fmax` is Arm's (`Block::max`: NaN and signed zeros). `bsl` / `bit` / `bif` selects are bit selects; the masks come from the compares.
- The ucvtf of the table bytes (0..255) is exact; the constants come from the guest's own memory at the call (not baked in).
- The loops' carried vectors of the last row (row 31's bytes are loaded and converted but unused) are computed and tested too: their flags are the guest's.

## Test

`engine/native/tests/crowd_probe_test.cpp` (`python -I -B engine/tests/test_native_engine.py --cxx <llvm-mingw clang++> --only crowd_probe_test.cpp`). The oracle is a small
interpreter of the guest's **instructions** (about sixty AArch64 / NEON forms, written from the architecture's description with plain float operations) that runs the
disassembly text of the two functions from the directory `HL_G1C_ASM` (default `E:/OOT/scratch-b2-g1/asm`: `820e2520.s`, `820e1ae0.s`; the disassembly is not in the
repository and the test says so and runs only the oracle-free checks when it is absent). 60,000 random calls of each function, inputs shaped to reach every variant
(the early return, the degenerate segment, the thin and capsule loops, the cuts of the inside region, zero divisors for DZC); every answered call is compared with
the interpreter byte for byte (result register, the 32 records, the accumulator, DZC) and the kernel must never store. Result of the last run: 0x820e2520 59,673 of 60,000
answered (the 327 declines are values outside the rules), 0x820e1ae0 60,000 of 60,000, no difference; 605 of 609 instructions executed (the four left are the
subnormal-exponent branches, which the kernel declines). The interpreter shares my reading of the NEON semantics (BIT / BIF polarity, zip order, faddp): the replay
check against the real translation is the proof.

## Hand-off to the integrator

1. Take the two hashes from the one check build's lift (`python -I nx2/hl_gates.py <gen> --hash 820e2520` / `820e1ae0`) and put them in `hl_b2g1c.c`.
2. Check build (`RX_STORE_LOG=1`): `HL_REPLAY=0x820e2520` (the callee runs translated inside it: nested rule) and `HL_REPLAY=0x820e1ae0` in a second run (other callers of the
   callee, if any, show only there); Market, Kakariko. Expected CLEAN with `compared` in the tens of thousands; the declined counter of `hl b2g1c` says how often a value rule fires
   (the replay's `declined`). Also `HL_REPLAY_CONTROL=1` once.
3. Normal build: `HL_B2G1C=probe,seg` turns them on (default off); `HL_B2G1C_PROBE=0|1`, `HL_B2G1C_SEG=0|1`, `HL_MATH=0` turns everything off.

## Risks

- The function runs on its own thread (`NavMeshCAStepDepWorker`); it does not touch shared state beyond its arguments, but the rows and the accumulator are read before they are
  written, so a concurrent writer to the same rows (none expected: per-crowd arrays) would differ from the translation's interleaving.
- A subnormal or zero-exponent `L` and non-FZ subnormal paths are declined: a loop of slow calls only if the game's data really contains them (the counters show).
- The stack argument is read from `[sp]` at entry as the guest's `[x29 + 0x10]`; correct only for the entry (the gate runs at entry).
- The `seg` gate answers any other caller of 0x820e1ae0 the same way (its x7 is a register there).
- The decline rate of 0.5 % in the test is the random inputs; the real rate is unknown until the first run.
