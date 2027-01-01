# NATIVE batch 2, group g4c: 0x81b56000 (the skinning pose step)

Brief NATIVE-B2, role "group", one function. Code and game-free tests only: nothing here was built (as a whole) or run in the game. Guest addresses
are named; no game text is quoted. The disassembly used to read the code stays local (`E:\OOT\scratch-b2-g4c`). The hash of the gate is the one
`hl_math.c` already has for this function (its HL_MATH_TIME timer gate, `dfcd61aa21a2630d`), **TO RETAKE** by the integrator from the one check
build's lift (`python -I nx2/hl_gates.py <gen> --hash 81b56000`). Switches are in `engine/host/hl_b2g4c.c` (off by default): `HL_B2G4C=skin|all`,
`HL_B2G4C_SKIN=0|1`. The generated switch reference (`docs/SWITCHES.md`, `engine/docs/switches.json`) is NOT regenerated on this branch: the
integrator runs `python -I engine/scripts/list_switches.py` once after merging all groups.

Base: origin/native/replay (8f629b8ee), the unit uses its API (`HL_REPLAY_UNIT`, `hl_replay_gate`, `hl_replay_store`).

## 0x81b56000 "skinpose": DONE (code + game-free test), 464 insns, 60 direct callers (the skinning driver 0x81db9a40's six sites among them)

What it does (own words). x0 the first and x1 the end of an array of pose elements of 0x40 bytes each (three 16-byte rows of a rotation, the
fourth lanes unused, then a 16-byte vector at +0x30); x3 a descriptor {output array pointer at +0, count word at +8}; x2 is not used. The count
(x1 - x0) >> 6 goes to the count word (stored only when it differs). The output array gets one 0x20-byte element an input element:
- +0x00: the element's quaternion (the translated leaf 0x801c0d7c: the g4 `quat` kernel here), moved into the reference's hemisphere: negated
  (all four lanes) when its dot product with the reference, ((r0 q0 + r1 q1) + (r2 q2 + r3 q3)), is below zero (a NaN or a zero is not);
- +0x10: the element's vector at +0x30, each lane multiplied by a pair of floats (x, y, x, y) read from the global object, the fourth lane then
  set to zero, then multiplied as a quaternion by the output quaternion: four lane permutations by the guest's byte tables, four products,
  `(p1 p3 - p0 p2)` permuted by the fifth table, minus `(p1 p2 + p0 p3)`, the first three lanes negated, the fourth as it is.
The reference of element 0 is a vector at +0x60 of the global object (the pointer at 0x84ca4680); the reference of every later element is the
output quaternion of element 0 (read back from the output array). The element 0 is processed even for a count of 0 or 1. Around its body it
times itself with the thread's Havok context (`tpidr +0x20` -> `+0x3e0`, the phive timer: 0x800430a0 at entry, 0x800431c8 at exit); with Havok's
profiler on (the byte the pointer at 0x84cb83b0 names) it also writes monitor records.

Files: `engine/native/include/hl/math/SkinPose.h`, `engine/native/src/math/SkinPose.cpp` (the kernel), `engine/native/include/hl/c/hl_b2g4c.h`,
`engine/native/src/c/hl_b2g4c.cpp` (the C surface), `engine/native/tests/skin_pose_test.cpp`, `engine/host/hl_b2g4c.c` (gate, switches, replay unit,
counters, the timer calls), `hl_math.c` (the gate line calls `hl_b2g4c_gate` first, then the timer as before; `gates_extra` raises the switch).
**`QuatRows.h` / `QuatRows.cpp` are copied byte for byte from native/b2-g4 (38537890f)** (the kernel of 0x801c0d7c): both branches add the same
two files with the same content, so merging them gives no conflict; keep them identical.

Inputs read (at each call, no game constant in the repo): the elements, the reference (16 bytes) and the pair of floats (8 bytes) of the global
object, the five 16-byte tables (0x83e405d0, 0x83e41130, 0x83e409d0, 0x83e40020, 0x83e40130), the thread's TLS context, the profiler byte.
Writes (all, in the guest's final state): the count word at x3 + 8 when it differs, the output array (n x 0x20 bytes). Its own frame (entry sp -
0xf0 .. entry sp) is dead data. Callee-saved: x19-x25, x29, x30 as at entry (x29, x30, sp are set to the guest's frame values for the two timer calls
and restored); d8-d15 untouched (the guest touches none).
Result: no register in the guest's sense; x0 is left as the guest leaves it (0 when there is no timer, else what the closing timer call returned);
no caller reads it (the six sites in 0x81db9a40 overwrite x0 at once; the 54 others were not read one by one: the replay does not compare x0).

Callees kept translated: the two phive timer calls 0x800430a0 and 0x800431c8 (a64_icall from the guest's frame values: sp = entry sp - 0xf0, x29 =
entry sp - 0x50, x30 the return address after the guest's own call site, 0x81b56120 / 0x81b56434). The quaternion build is the native `quat`
kernel inside the same call (no callback, no gate: a nested gate would answer 0 under a replay anyway). The profiler's callees (0x816e09e0,
0x816e1700, 0x816e23f0, 0x816e2558, 0x83c61ca0, 0x83c61cb0) are never called natively: that path is declined.

Order: the whole array is computed first into a thread-local buffer from untouched memory (nothing stored); then the timer's begin call (when the
context has a timer), then the count store and ONE store of the whole output array, then the timer's end call. The guest does the timer's begin,
then each element's reads and writes in turn, then the end: the two orders give the same bytes as long as the buffers do not overlap, which is
checked (below) and as the timer functions touch none of these data.

Float rules (exact, as the g4 and cloth units): every four-lane operation by `Block` (hl/math/Vec.h) with the guest's FZ: NaN, infinity, a
subnormal operand under FZ, a product or quotient below the smallest normal that is not an exact zero, and a sum that is neither normal nor zero
under FZ give the call up with nothing written. All four lanes of every product are tested, also the lanes the guest discards (the vector's
fourth lane is multiplied then overwritten by zero; its flags are real). No fused operation (the guest's multiplies and adds are separate
instructions). `fcmlt #0` of the dot product: a NaN is false (excluded anyway), a flushed subnormal is zero (excluded by the sum rule). The
negation is a sign-bit flip of every lane (FNEG, then BIT with the compare mask). FPCR other than FZ declines; FPSR gets IXC (the replay
compares with IXC ORed in on both sides); no other flag can be raised on a call that is answered.

Declines (decided before the first store and before the first timer call): FPCR, no Havok context on the thread yet (the function makes it:
0x816e1700), the profiler switch on, a null global object or output pointer, a count above 16384 elements or an end before the start, any
overlap between what is written (the output array, the count word) and what is read (the elements, the global's two read areas, the descriptor,
the tables), any value outside the exact rules. Counters (every 10 s and at exit): calls, answered, elements, declined by cause
(`hl b2g4c: skinpose: ...`).

Test: `skin_pose_test.cpp`: 20,000 random arrays (1 to 12 elements; random rotations, arbitrary rows, the zero-rows path, random FZ, tables with
zero-lane indices) against a scalar reference written in the guest's order: the kernel's answer must be the reference's bytes (all 20,000
answered); NaN / infinity in the vector (the fourth lane too), the rows, the reference or the scale decline; a subnormal under FZ, an overflowing
product, a tiny product decline; the hemisphere flip on a reference opposite to the quaternion. Run:
`python -I -B tests/test_native_engine.py --cxx <llvm-mingw clang++> --only skin_pose_test.cpp` (it passed, with TMP on E: and the llvm-mingw bin
directory on PATH). The host file syntax-checks in both modes (with and without `A64_STORE_LOG`). The reference shares my reading of the ARM: the
replay check is the proof against the guest.

Risks / for the integrator:
- Run `HL_REPLAY=0x81b56000` in a check build, then once with `HL_REPLAY_CONTROL=1`. **Expect noise from the timer record, not from the unit**: the
  phive timer's begin call 0x800430a0 (read in the ARM) calls a thunk to an SDK clock (0x83c61fd0 -> a PLT slot) and stores the reading at +8 of a
  16-byte record in the timer's buffer (`[timer + 0x10]`, when that is not null), whatever the profiler byte says; the end call 0x800431c8 does the
  same (a second reading at its own record). The two runs of a replay read different clocks, so those 8-byte readings differ in the translated run
  and the native run, and in the control run too. The mismatch line gives the first six bad bytes: if they are all at +8 of a record in the timer's
  buffer, the unit is clean; if the timer's context `+0x3e0` is null on the replayed thread there is no noise at all. The count at `[timer + 0x6c]` is
  deterministic. If this noise makes the report unreadable, run the check with the timer context's `+0x3e0` zeroed (a test scene's choice) or ask
  for the clock to be fixed under a replay (host/hl_replay.c's job, not this unit's).
- Lane 3 of each element's vector (+0x3c) is multiplied and tested (its flags are real in the guest even though the product is thrown away): if the
  game leaves junk there (a NaN, or a value that overflows against the scale), the unit declines every such call; the `value` counter shows it.
- It uses the g4 `quat` kernel (0x801c0d7c) inside its body: that kernel is checked on its own by `HL_REPLAY=0x801c0d7c`; a mismatch here with quat clean
  would be in the pose step's own math. (When 0x81b56000 is replayed, the nested rule keeps every other gate off.)
- The array is computed whole before the first store: an array of up to 16384 elements needs 0x20 x n bytes of thread-local buffer (grown, kept).
- Callers other than 0x81db9a40 were not read one by one for x0: if one uses it, give the unit `ret_x = HLR_X0` (and then x0 = 0 for a call without a
  timer must stay what the translated function leaves, which it does here).
- Hash: placeholder = the existing one, TO RETAKE. 0x81cdefa0 (g4b) is the other skinning callee; 0x81b56de0 is a different, already native unit.
