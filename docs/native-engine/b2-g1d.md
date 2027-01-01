# Native batch 2, g1d: 0x81779980 (contact Jacobian set-up), as a native unit

Branch native/b2-g1d (from origin/native/replay). No game build, no game run. The gate hash in host/hl_jac.c is a placeholder (TO RETAKE).

## What it is and how it was made
A register machine (`hl/physics/Machine.h`: guest registers as locals, NZCV, a private copy of the stack below the entry sp, a store overlay for
the record and the solver block plus an ordered journal for any other store, written only when the call is answered) and a body GENERATED from the
function's 1,413 instructions by `tools/native/gen_native_body.py` into `engine/native/src/bridge/ContactJacBody.inc` (one statement per guest
instruction, labels at branch targets). Every floating point operation goes through `hl::math::Block` / `Guard` (rules of Exact.h / Vec.h: ordinary
operands and results, FZ aware, else the call is declined). Bridge `src/bridge/ContactJac.cpp`, C surface `hl/c/hl_jac.h`, OS layer
`engine/host/hl_jac.c` (gate, `HL_JAC=1`, `HL_JAC_LOG=1`, replay unit, counters).

**The .inc is NOT committed (git-ignored).** It is a mechanical, register-numbered port of the game's code, the class "lifted / translated gameplay
code" the repository rules keep out. The integrator regenerates it locally before the build:
`python -I tools/native/gen_native_body.py --listing 81779980.s --start 0x81779980 --end 0x8177afa4 > engine/native/src/bridge/ContactJacBody.inc`
where the listing is one line per instruction (`<hex addr>: <mnemonic> <operands>`, capstone text) of the function from the local exefs
(example producer: E:\OOT\scratch-b2-g1\dis.py; a copy of the listing is E:\OOT\scratch-b2-g1\asm\81779980.s; the finished .inc is in
E:\OOT\scratch-b2-g1d\ContactJacBody.inc). Without it ContactJac.cpp does not compile (the owner may prefer to run the generator in the build).

## Inputs / outputs (guest ABI)
x0 bit0 (second-body form), s0 float scale, x1 first object, x2 pair data (+0x58 point count), x3 manifold, x4 scales block (+0x20 = pointer to the
solver block), w5, x6/x7 pointers to body pairs, stack args at entry sp +0..+0x20 and +0x28 the record pointer.
Writes: the output record (flags word, ids, 16-bit quantised position, normal, 32-byte points, deferred-list entries), the solver block
(+0x10, +0x20, +0x30), one flag byte of the object at pair+0xa0. No result; callee-saved registers untouched (d8..d15 upper halves zeroed as the
translation leaves them); FPSR: IXC added, IOC for 0/0 lanes.

## Declined (the translation runs, nothing written)
FPCR with more than FZ; point count outside 0..4 (the function's temporaries hold four); a value outside the exactness rules; deferred-list bit 4
(bounding-box helper 0x81707300 and a jump table: callouts at 0x8177ab8c / 0x8177ac04); a contact modifier whose mask meets the pair's (indirect call
at 0x8177ae24); more than 4096 back edges. Counters say which. Next step if bit 4 or modifiers are frequent: call the translated helper / modifier
from the unit through a scratch frame, as integrate does.

## Float notes / risks
- x/0 lanes: Arm raises DZC, the translation's fast path (a64_fpx_nat_div32) does not; we match the translation (the replay compares FPSR). 0/0: IOC and default NaN.
- No fused op in this function. FCVTZS out of int range, SCVTF above 2^24, subnormals under FZ, NaN, infinity: declined.
- Unknown: the decline rate on real data (synthetic data declined 0-50 % depending on the constant tables). Read the counters.
- The native's cost has not been measured (the Block guards cost about what the translation's speculative FP blocks do; the gain is the register file and store marks).

## Tests
- `engine/native/tests/machine_test.cpp` (game-free, picked up by tests/test_native_engine.py): shuffles, TBL, SHRN, SSRA, pairwise add, masked divide, flags, overlay.
- Differential harness against the lifted function, local only: `tools/native/jac_oracle` (README). 6 Dec: 3 seeds x 8000 random cases, all answered, 0 byte or FPSR
  mismatches; with NaN / subnormal / infinity injection 0 mismatches and every declined call wrote nothing.
- Replay (integrator): `HL_REPLAY=81779980` in the check build on Market + Kakariko; must say CLEAN with compared in the tens of thousands, plus a control run.
