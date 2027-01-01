# NATIVE batch 2, RESCUE2: 0x85751000 (powf) and the functions after it

Brief RESCUE1 / NATIVE-B2 (own list: 0x8173b340, 0x85751000, 0x8007e200, 0x805621c0, 0x800493e0, 0x800453f0). Local branch `native/b2-rescue2` from `native/replay2`,
not pushed. Code and game-free-or-oracle tests only: nothing built as a game, no game run. Guest addresses are named; no game text is quoted. Every gate hash is a
placeholder `00000000b2e6....`, **TO RETAKE** by the integrator (`python -I nx2/hl_gates.py <gen> --hash <addr>`). Switches (all off by default) are in
`engine/host/hl_b2r2.c`: `HL_B2R2=<unit list|all>`, `HL_B2R2_<UNIT>=0|1`, `HL_MATH=0`. The generated switch reference (`docs/SWITCHES.md`,
`engine/docs/switches.json`) is not regenerated here (shared files: the integrator runs `python -I engine/scripts/list_switches.py` once).

## The oracle test (new, reusable): a unit replayed against the REAL lifted function

`engine/tests/oracle_lib.py`, `engine/tests/hl_oracle_env.h` (+ a two-line guard in `hl_replay_test_stubs.h`): copies the lifted function and its direct callees from the
lift's work folder (`HL_GEN`, default `E:\OOT\builder-work\sa\gen`; the generated `a64.h` from `HL_RT`, default `<gen>/../build/rt64`) into a temporary header, loads the
whole image of the user's dump into a guest window at `A64_HOST_BASE` (a temporary segments file, ~96 MB, deleted after), compiles the real runtime
(`a64_suyu.c`, `a64_fpx.h`, the generated `a64.h`), host/hl_replay.c and the unit's body, and replays the unit's native against the lifted text for hundreds of
thousands of random and boundary calls: every written byte, x19..x30, sp, d8..d15, FPCR, FPSR (IXC apart), v0. Nothing of the game enters the repo; no lift or no dump:
SKIP (success). Indirect calls go through a call table the lifted header fills (a unit with virtual callees registers made-up targets: `oracle_register`).
`HL_ORACLE_KEEP=<folder>` keeps the built program for a debugger. llvm-mingw clang first on PATH; `python -I -B tests/test_powf_oracle.py`.

## 0x85751000 powf (HOT120 rank 79, 246 insns by the lift's function table 228): DONE (code + oracle test)

Files: `engine/native/include/hl/math/PowfKernel.h`, `engine/native/src/math/PowfKernel.cpp` (kernel), `engine/native/include/hl/c/hl_b2r2.h`,
`engine/native/src/c/hl_b2r2.cpp` (C surface), `engine/host/hl_b2r2_body.h` (register-level body, no engine needed), `engine/host/hl_b2r2.c` (gate, switches, counters,
`HL_REPLAY_UNIT`), tests `engine/native/tests/powf_kernel_test.cpp` (domain decisions), `engine/tests/powf_oracle_test.c` + `test_powf_oracle.py` (the oracle).

What it is (our words): the game's libm binary32 pow, the table-driven kind: log2(x) from a 16-cell table plus a degree-4 polynomial, all in binary64 with fused
multiply-adds, scaled by 32; times y; then 2^(that / 32) from a 32-entry table plus a quadratic, the integer part added to the exponent bits; narrowed to binary32.
Inputs s0 = x, s1 = y, result s0. The tables are the game's read-only data (guest 0x85c7f808 log2 + polynomial, 0x85c80a10 exp2 + polynomial) and are read from the
guest at run time through pointers checked once (`hl_game_ok`); nothing of them is in the repo.

Answered (bit-exact, proven by the oracle): y == +1.0 for any x (the guest returns at once, v0 untouched); x a normal positive float below 2^127 and a finite y with a
non-zero exponent field, when |y * log2(x) * 32| < 4032 and the result float is normal. Declined (the translated function runs): everything else, i.e. x zero /
subnormal / negative / >= 2^127 / infinity / NaN (the guest's special-case ladder), y zero / subnormal / infinity / NaN, y == -1.0 (the guest tail-calls its reciprocal),
the overflow / underflow / near-limit exponents (the guest's three tail calls), a result under the smallest normal, FPCR with a bit but FZ. The one callee in the
fast path, 0x85754d40 (reached through the PLT stub 0x8581d6f0, called twice by the guest on the same operand), is a single FRINTA: the kernel does it inline
(`std::round`, half away from zero), so **no callee is called back and the unit never declines after a store** (it stores nothing but registers).
Float rules: the double operations are the hardware's FMA (`_mm_fmadd_sd`, one rounding = the guest's FMADD), plain double add / multiply, one narrowing conversion
of a result inside the binary32 normal range; no double operand or result is subnormal on this domain, so FZ is irrelevant (both settings are in the test).
Registers as the guest leaves them: v0 = {result, 0 upper lanes}; the guest's STP / LDP of d9, d8 zero the upper halves of v8 and v9 on every path; FPSR gets IXC.

Test numbers (the lift as of 6 Dec 02:5x, the dump's real tables): 500,000 replayed calls (400,000 random and boundary operands, half under FZ, plus 100,000 "usual"
operands x in 1e-3..1e3, y in 0.05..8): 219,664 compared, 0 mismatching bytes, 0 outside stores, 0 register differences, 0 FPSR differences; 280,336 declined by the
body (x domain 87,665, y domain 101,707, y = -1 24,927, range 66,036, tiny result 1: the random mix is weighted to the special classes on purpose); on the usual
operands 100,000 of 100,000 answered natively. The mutation (one bit of a polynomial coefficient changed in the native's table copy) is found by the replay. Run:
`python -I -B tests/test_powf_oracle.py` from `engine/` (SKIP without the lift or the dump) and `python -I -B tests/test_native_engine.py --cxx clang++ --only powf_kernel_test.cpp`.
Risks: (1) the hardware FMA must be real (the tree builds with -march=host; Vec.h has the same dependence); (2) the table addresses are those of this build (the unit turns itself off
unless `hl_supported_build()` and the two ranges are guest memory); (3) the counters' call counts are plain increments (exact to within thread races).
Integrator: retake the hash `00000000b2e60001`; `HL_REPLAY=0x85751000` in the check build for the real-game confirmation; the callers are 0x800b3ce0 (36 %) and 0x80166100 (27 %).

## 0x8173b340 EPA (penetration depth over a work object): NOT DONE, analysis and a precise next step

No code is committed for this unit (a partial port was started and removed rather than leave a declining stub). What was established (our words):
- Role: expanding-polytope penetration query over a work object `o`. Shapes A and B at o+8 / o+0x10 are asked through two virtuals (slot +8: bounding box accumulate into a
  frame buffer pair initialised to {+K, -K}; slot +0: support point for a direction). Helper callees, all taking x0 = o: 0x81738fa0 (GJK, bool), 0x8173a220, 0x8173a5c0,
  0x8173ae00 (also w1). All four stay translated and are reached through callbacks.
- Prologue: tolerances from the two boxes' sizes and the centre distance, through the sqrt-by-bit-trick estimate (add 0x1fbb4000 to the arithmetic-shifted bits); stores the
  margin splats (+0x90, +0xa0), the unit float (+0xb0), the cube pair (+0xb8) and the squared tolerance pair (+0x60/+0x68); then GJK; false means the non-overlap exit.
- Layout: vertex arrays PA +0xd0, PB +0x4d0, PW +0x8d0 (16 B each), count +0xc0; face records +0xd60 (16 B), face points +0x1560, normals +0x1d60, keys +0x2760, flags +0x2b60,
  double planes +0x2be0 / +0x3be0, links +0x4be4, state words +0x4de4..+0x4e30 (state, mode, feature, normal, depth, barycentric weights, edge parameter).
- Epilogue: mode 1 vertex, 2 edge, 3 face selects the closest feature; writes the negated normal and depth to the caller's buffer (x21) and copies the PA/PB points to the
  two output pointers at o+0x70 / o+0x78; result is 3 when the vertex count exceeds 0x3f, else the state word. A mode outside 1..3 spins for ever in the guest: decline.
- Why not finished: the main loop (argmax over keys, support callback, dot / distance decisions, accept a vertex, visible-face walk, double-precision cross products quantised
  through the margin vector) is a long fused-op sequence whose exactness can only be trusted with the oracle, and the oracle needs a mock shape vtable (random point clouds,
  slot 0 = argmax of dot, slot +8 = box accumulate) over a closure of nine lifted functions. The oracle infrastructure for that exists (below); the port itself did not fit.
- Next step: (1) port the prologue + epilogue + the non-overlap exit natively around the GJK callback (the prologue alone is a pure FP block, testable first through the oracle by
  stopping after GJK), (2) port the main loop in pieces split at the calls to 0x8173a220 / 0x8173a5c0, with a snapshot of o[0..0x4e40) before the first store and rollback on any
  Guard failure, FPCR other than FZ, or bad mode. Gate HL_GATE(8173b340, "00000000b2e60002"), frame at entry sp - 0x160.

## 0x8007e200, 0x805621c0, 0x800493e0, 0x800453f0: NOT ANALYSED (out of budget)

Order of work put powf (to build the oracle) and 0x8173b340 first, and the 0x8173b340 analysis consumed the budget; none of these four was ported or classified.
Only 0x805621c0 was disassembled (asm in the scratch, trimmed to its 1045 instructions) with no conclusion drawn. They need the same first pass: callee list, virtual-call
count, atomics (the store log does not record them: such a function is skipped unless the atomic API of replay2 covers it), and whether a pure FP sub-kernel exists. No
skip reason is claimed; this is a deferral, not a decision.

## Reusable oracle infrastructure (from the powf unit)
`engine/tests/oracle_lib.py` (lift index, call closure, image segments, build and run), `hl_oracle_env.h` (guest window, mock store log, call table), `hl_replay_test_stubs.h`.
Any leaf or near-leaf unit can be checked against the real lifted function with them; a function with virtual callees needs mock vtable entries added to the call table.
