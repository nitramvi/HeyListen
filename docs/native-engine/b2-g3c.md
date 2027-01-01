# NATIVE batch 2, group g3c (6 Dec 2026): 0x80162aa0, the cloth collider frame setup

Branch `native/b2-g3c` (from origin/native/replay). Code and game-free tests only: nothing was built into the game and no game ran. Guest
addresses are named; no game text and no decompiled text is in the repo (the read was of the guest's ARM, disassembled into
`E:\OOT\scratch-b2-g3c\arm.txt`). HOT40: rank 23, 0.21 ms self (Market), 0.04 (Field), 2,464 instructions, 858 floating point.

## What the function is (our words)

`f(x0 = a cloth operator's collider set, x1 = a post transform, x2 = a nullable log context) -> w0 (1, or 0 on a bad value)`.
The set: a count (`u32` at +0x10), 0x78-byte collider records at the pointer at +0x18, a flag word at +0x48, the owner
(a structure at +0x58 whose tables name, per collider / group / item, a 0xa8-byte element record), an origin vector at +0x128.
For each collider `rec` with `(flags & 0xa) == 2` and a non-zero count at +0x24, and flag bit 4 clear, with a non-zero weight at +0x20:
its shape (`rec[0]`: groups at +0x30, count at +0x38; a group: items at +0x18, count at +0x20; an item: a 64-byte matrix whose rows
0..2 are axes and row 3 the translation). For each item with an element record whose flag word (+0x7c) has bit 0 set and whose two
16-bit ids (+0x68 object index, +0x6a matrix index) are not -1 the function builds a frame and writes it as the 64-byte matrix number
+0x6a of the owner object (`*(*(obj + 0xf8) + 0x20) + 64 * index`), after or-ing 0x280 into the object's halfword at +0x12.

The frame, in the guest's order: the three item axes, each normalised (`len` from y*y, then x*x, then z*z, fused; a length not above
9.09e-14 is the failure exit; 1 / len, three multiplies); then, when the collider flag bit 6 is set and the element's link (+0x70)
is non-negative, the aim: the unit vector to the translation of the shape's item with that index (a length not above the bound leaves
the axes alone), turned into the first axis (the "direct" element form, flag bit 1 of +0x7c; flag bit 2 negates the aim), after
which the third axis is crossed with it, normalised (a short result gives zeros, not a failure) for the second, and the third is
recomputed as aim x second; the other element form (flag bit 1 clear) puts the aim through the inverse of the axes (cofactors; a zero determinant is
a failure), a four-float product with the element's floats at +0x80..+0x8c (two sign variants by flag bit 2), and back; then the post transform when the set's flag bit 10 is set (three rows of four floats at x1: each of the
frame's three rows of four, lane 3 the translation, goes through them); then the per-axis scales at element +0x30 / +0x34 / +0x38;
then the translation plus the origin (the set's +0x128, or the zero vector at 0x83f04f90 when set flag bit 20 is set);
the owner object's own offset (+0x2d0, when bit 8 of its halfword at +0x2fc is set) is subtracted from the translation on output.
The four stored rows are (axis0, 0), (axis1, 0), (axis2, 0), (translation, 0).

## The unit

Files: `engine/native/include/hl/math/ColliderFrame.h`, `engine/native/src/math/ColliderFrame.cpp` (the kernel: `collider_item_frame`,
the pure float part, and `collider_frames`, the traversal that returns the writes as a list), `engine/native/include/hl/c/hl_b2g3c.h` +
`engine/native/src/c/hl_b2g3c.cpp` (the C surface), `engine/host/hl_b2g3c.c` (switches, counters, replay unit, the gate), test
`engine/native/tests/colliderframe_test.cpp`; `engine/host/hl_math.c`: the `HL_GATE(80162aa0, ...)` line calls `hl_b2g3c_gate` first, and
`hl_gate_on_80162aa0` includes `hl_b2g3c_on()` (two small edits). Gate hash: the **existing** one is kept (`1da772215b3ca0c3`); it is the
integrator's job to retake it with every other hash from the check-build lift (TO RETAKE, no placeholder was needed).

Switches: `HL_B2G3C_COLLIDER=1` (default OFF), `HL_B2G3C_LOG=1`, `HL_MATH=0` (off); a replay check needs `HL_REPLAY=80162aa0` only.
Replay wiring: `HL_REPLAY_UNIT(replay_unit, 0x80162aa0, "collider frames", ..., HLR_X0, 0, 0, NULL)`; the result register is x0 (the 1);
every guest store goes through `hl_replay_store`.

**How a call is answered.** Everything is read through a callback, the whole answer is computed first (the writes collect in a list:
at most one halfword and one matrix per item, 4,096 in all), and only then are they stored in the guest's order. A decline therefore
writes nothing, as the replay requires. Reads that overlap a pending write (the item rows, the element, the owner's fields) decline
(reason "alias") so that no read can see what the guest would have seen only after its own store.
The registers: callee-saved registers are untouched; x0 = 1; the upper halves of d8..d15 are zeroed (the guest's epilogue `ldp d, d`
does, and a count below 1 returns before the prologue and changes nothing); IXC is set when an item was done.

**What is declined** (counter names in the log line `hl b2g3c: collider frames`):

| reason | when | guest path left to the translation |
|---|---|---|
| mode | set flag bit 21 or bit 15; collider flag bit 13, 15 or 17 | virtual transform accessors, the lookup `0x8016ae60`, the frame taken from the owner's matrix |
| accessor | an owner object whose vtable has other +0x78 / +0x70 entries than the defaults the guest compares against (`*0x84ca30b0`, `*0x84ca30a8`) | the virtual call |
| blend | collider weight x element weight (+0xa4) not exactly 1.0 | the second path: the blend with the previous frame stored at element +0x90..+0x9c, three calls of the sin / cos helper `0x83c61d70` |
| value | NaN, infinity, subnormal, a result the Guard rules do not take | (the guest handles them; the translation answers) |
| guest fail | a zero-length axis, a NaN, a zero determinant, a null owner / shape / object | the guest's own exit (it logs through `0x802ea820` / `0x80062b70` and returns 0) |
| helper call | frame mode word (+0x34 of the record) halved is 1 or 2, or is 0 with an odd word (normalise in place `0x8002b0a0`); collider flag bit 7 (`0x839f93e0` per collider) | the call |
| alias | see above | |
| fpcr | an FPCR with a bit other than FZ | |

Mode words (the record's +0x34) other than 0, 1, 2 (halved) make the guest change nothing after the aim is computed: answered.

**Float notes.** Fused multiply-adds go through `Guard::fma`'s method (binary64 product, one rounding), through the local `fz` which
also takes a sum that cancels to an exact zero (the guest's cross products of axis-aligned vectors do: `Guard::fma` declines every
zero not tied to a zero operand, and would have declined the commonest frames). Multiply-subtract is `fz(w, -a, b)`, a negated product
is `-g.mul(a, b)` (exact sign flips), every length is y*y, x*x, z*z in that order, 1 / len then three multiplies. Compares are plain
(no NaN reaches them: the inputs go through `Guard::in` first). The post transform's lane additions are `0 + x` as the guest's
`fadd v.4s` (a minus zero becomes a plus zero); all four lanes of each product are guarded since lane 3 is the translation.

## Tests

`engine/native/tests/colliderframe_test.cpp` (passes: `python -I -B tests/test_native_engine.py --cxx clang++ --only colliderframe_test.cpp`
from `engine/`, llvm-mingw first on PATH): (1) 64,000 random frames in sixteen variants (aim on / off, both signs, post transform, the owner's
offset) against a reference written with `std::fmaf` and plain operations in the same order: equal bit for bit, no decline; the exact-cancellation
case; the failure and call reasons; the other element form with the identity element gives the aim back and keeps the axes orthogonal;
(2) a synthetic collider set in a flat arena: the returned writes are the item frames at the right addresses and the halfword with 0x280,
in order; empty, disabled and zero-weight colliders answer with no write; each decline reason is produced; the C surface agrees.
The reference is the transcription's own arithmetic written a second way: it proves the exact-float helpers and the traversal, **not**
that the transcription matches the guest. That is the replay's job (below).

## Risks and what the integrator checks

1. **The transcription is from the ARM by hand** (2,464 instructions, many paths): the replay is the proof. Run a check build with
   `HL_REPLAY=80162aa0` (and, once, `HL_REPLAY_CONTROL=1`), on Market and Kakariko; the counter line `hl replay collider frames 0x80162aa0`
   must say CLEAN with `compared` in the tens of thousands; the unit's own line `hl b2g3c: collider frames` says how many calls were
   answered and why the others were not.
2. **Which paths the game really takes is unknown** (no game ran): if "blend" dominates the declines, the next step is the second path
   (the previous-frame blend: element +0x90..+0x9c, three sin / cos calls whose helper `0x83c61d70` can stay translated: but its results
   are calls between stores, so the list-of-writes design needs the helper run natively or a commit before each call). If "mode" (set flag 21 / 15, collider
   flag 13 / 15 / 17) dominates, those paths each call the owner's virtual `+0x78` transform accessor: a virtual call per item that the
   translation must keep.
3. The aim's rescale branch (a length of infinity: the guest rescales by a constant read from the guest and retries) is not taken here; the Guard
   declines any infinite input first.
4. Order of declines versus guest failure: a call that the guest would answer 0 (failure exit) is declined, so the translation runs and logs.
5. The guest re-reads the set's fields per collider; the native reads them once. Nothing the function stores can change them (the writes
   are matrices and a halfword of the owner object; overlaps with the item rows or the element decline), so the same values result.
6. Gain: unknown until the counters are read. The function's fp is 45 % of its HOT40 time and the native removes the register-file and
   spill overhead (ctx_gpr 8 %, spill 6 %): expect at best the 0.21 ms (Market) less the native's cost, only for the calls it answers.

## Hand-off to the integrator

- Retake the gate hash of `80162aa0` with the others from the check-build lift (the line in `hl_math.c`; the hash there is the old one).
- Check build: `HL_REPLAY=80162aa0` then `HL_REPLAY_CONTROL=1`; read both lines; then `HL_B2G3C_COLLIDER=1 HL_B2G3C_LOG=1` for the native.
- The unit is OFF by default; turn it ON only when the replay reports 0 mismatches and the counters show it answers most calls.
