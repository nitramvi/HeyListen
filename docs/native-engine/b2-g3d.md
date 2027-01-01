# NATIVE batch 2, g3d (6 Dec 2026): 0x81e69500, the BVH box query (HOT40 rank 25)

Branch `native/b2-g3d` (from origin/native/replay). Code and game-free tests only: nothing was built into the game and no game ran. Guest
addresses are named; no game text and no decompiled text is in the repo (the disassembly lives in `E:\OOT\scratch-b2-g3d`, made with the
capstone script of `scratch-b2-g3`; the decompiler was not needed: every instruction was read). HOT40: 0.12 ms a frame self (Market and
Field), 1,118 instructions, 12 callees, no atomic.

## What the function is (our words)

`f(x0 = the physics system P, x1 = a packed handle h, x2 = the query box Q {lo, hi: two float4}, x3 = a nullable filter object F, x4 unused,
x5 = the output list L {pointer, count (i32), capacity word (low 31 bits)})`. Void. Its parts, in order:

1. **Havok profiler scope.** The thread block is the pointer cached at `tpidr_el0 + 0x20`; `x22 = *(block + 0x3e0)` is the phive timer
   context, the profiler flag is the byte at `**0x84cb83b0`. Flag off: if `x22` is set, a begin call `0x800430a0(x22, name, name + 0x1a)`
   now and an end call `0x800431c8(x22, name2, name2 + 2)` at the end. Flag on: monitor records (the code after `0x81e6a398`), declined.
2. `h == -1` goes straight to the end (only the scope calls and the register restore happen).
3. **Two 1 KB blocks** (the node stack, then the visited table) from the thread arena `X = **(block + 0x3d0 + 0x10)` (when its word at +8 is set,
   `X` counts as null): fast path when `X+0x28 >= 0x400` and `X+0x40 >= X+0x38 + 0x400` (bump `X+0x38`), else the translated
   `0x80ab8e00(X, &size)`; with no arena, the function table behind `*0x84ca78c0` (`{allocate(1, &size, 0x40), free(1, ptr, size)}`). They are
   given back in reverse order at the end: bump back when the block is the last one (and `0x816ae060(X)` when it is also the arena's first
   block `X+0x48`), else `0x816ae208(X, ptr, 0x400)`; no arena: the table's free.
4. **The query.** Prelude: from the box a centre `c = (hi + lo) * s` and `r2 = ((hi - lo) s)^2` summed (`s` = the two floats at `G + 0x150`
   repeated, `G = *0x84ca4680`); `v7` = the float4 at `+0xc0` of the root handle's set. The visited table is 128 slots of -1 (64-bit node ids,
   open addressing, the multiplicative hash `bvh_hash`), the stack 64 pairs `(node id, "came from" leaf id)` starting with `(h, -1)`.
   Loop: pop; skip when already in the table; **stop altogether when 2 * used >= capacity** (so at most 64 nodes are ever visited; the
   grow routine `0x81e6bfc0` the code also contains is therefore unreachable, see below); the node's record from its set's tree (an id is
   `index | set << 31`; the tree has a first range, a second range and an optional remap table for nodes, leaves and points); the node
   filter `F->vtable[0x20](F, P, id, record)` when `F` is set: rejected => the "came from" leaf (if any) is appended whole (its ends
   transformed by its set's 3x4), else the id is inserted and each of the node's leaf segments is taken in turn: skip the leaf that
   points back to where we came from; transform both ends by the set's matrix (`m3 + (m2 z + (m0 x + m1 y))`); the **orientation test**
   (sign of `v7 . (a x d)` in the guest's lane order); the **sphere test** (closest point of the segment to `c`, squared distance against `r2`);
   a leaf with a link (`R+0xc != -1` and flag bit 0x20 clear) follows it when `F` is null or `F->vtable[0x28](F, P, leafid)` says so (a push of
   `(next node id, leaf id)` while the stack holds fewer than 64), otherwise the segment is **clipped to the box** (inside tests on both
   ends with `fcmge`, then a slab test from the end that is out, entry parameter from `max(.., G50)` and exit from `min(.., G60)`) and, when
   anything is left, appended to L; a full list (count == capacity) ends everything.
5. Epilogue: blocks given back, the scope's end call, d8..d12 reloaded (their upper halves become zero).

## Unit "bvhq": files

- `engine/native/include/hl/math/ArmFp.h`: **exact Arm binary32 for every operand**, with the FPSR flags (NaN rules with DN clear, default NaN,
  FZ flushing of operands and tiny results, FMIN/FMAX/FMINNM, signalling compares, IOC / DZC / OFC / UFC / IDC; IXC is approximate and
  ignored by the replay). Why not `Exact.h`'s Guard: once the query has called the filter (translated code with effects) or stored
  into the table / list, it cannot give up. An ordinary operand and result take one host instruction, everything else an explicit rule.
- `engine/native/include/hl/math/BvhQuery.h`, `engine/native/src/math/BvhQuery.cpp`: the kernel `bvh_query` (the loop, the table, the stack, the
  list) and the pure leaf pieces `bvh_front`, `bvh_xform`, `bvh_leaf_front`, `bvh_leaf_clip`, `bvh_hash`.
- `engine/native/include/hl/c/hl_b2g3d.h`, `engine/native/src/c/hl_b2g3d.cpp`: the C surface.
- `engine/host/hl_b2g3d.c`: switches, counters, the scope calls, the block allocation and release, the filter callbacks, the gate, the replay unit.
- `engine/native/tests/bvhquery_test.cpp`: see "Tests".

Gate: `HL_GATE(81e69500, "00000000b2e30d01")`, **hash TO RETAKE** (a placeholder). Switch `HL_B2G3D_BVHQ=1` (default OFF), `HL_B2G3D_LOG=1`
(counters every 10 s and at exit: calls, native, declines by reason, nodes popped / visited, leaves, appended, links, rejected,
calls with an FPSR flag besides IXC and their union, FZ calls, calls with no filter).

## Callees kept translated

`0x800430a0` and `0x800431c8` (scope begin / end, only when `x22` is set), `0x80ab8e00`, `0x816ae208`, `0x816ae060` (arena slow paths), the
allocator table's two entries (no arena), the filter's two virtual methods (`a64_lookup` of the vtable entry, called on a saved Ctx at the
entry sp less 0x190 as the guest's own frame would sit). Native: the arena fast path (its one 8-byte bump store through `hl_replay_store`),
the table and stack stores, the list stores, everything float. The hash-set growth `0x81e6bfc0` is not called anywhere (below).

Declined before anything is done (nothing stored, `c` untouched): an FPCR with a bit besides FZ (counter `fpcr`), no thread block yet
(`thread block`), no arena object or an unresolved allocator table (`arena`, `function`), the profiler flag on (`profiler`).

## Float notes

Every operation is the guest's instruction in the guest's order and operand order (matters only for which NaN payload survives):
`fsub`, `fadd`, `fmul` (by element too), `fdiv`, `fsqrt`, `fmin` / `fmax` / `fminnm`, the pairwise `faddp` / `fmaxp` / `fminp` (lane 0 and the
duplicate), `fcmge` (vector, signals on any NaN), `fcmp s, #0` (IOC on a signalling NaN only), and the integer lane work (`ext`, `bic`,
`cmeq`, `bit`, `dup`) as plain bit operations. **No fused operation anywhere** (the function has no `fmadd`/`fmla`: every multiply-add is two
instructions). Both lanes of the two-lane operations are computed (their flags count), including the always-identical duplicate lanes
and the unused lane 3 of the four-lane ones: with the real data the flags the translation raises are mostly DZC (the zero direction
components of an axis-aligned segment divide `G60 / 0`, the guest replaces those lanes afterwards) and IXC. FPCR: FZ is honoured, any
other bit declines. The host's MXCSR must follow the guest's FZ (the lift's `hos_fpcr_follow`): the slow paths compute a tiny result in
binary64 and decide flushing from that, but return the binary32 operation's result for a not-FZ subnormal.

## Why the tables never grow (the translation's guard)

The insert path of the translation tests `2 * used >= capacity` and calls the grow routine; the same test, with the same two loaded values,
has already exited the whole loop a few instructions earlier (`0x81e699ac`). Nothing between them changes either value, so the grow call is
dead code, and the capacity stays 128. The native does the exit test and has no grow call; a hit counter is not needed.

## Tests (game free)

`python -I -B tests/test_native_engine.py --cxx clang++ --only bvhquery_test.cpp` from `engine/` (llvm-mingw's clang++ first on PATH; the harness
makes its temporary folder under `%TEMP%`: point TEMP at E: or compile by hand: `clang++ -std=c++20 -O1 -march=x86-64-v3 -ffp-contract=off
-Wall -Wextra -Werror -I engine/native/include engine/native/tests/bvhquery_test.cpp engine/native/src/math/BvhQuery.cpp`). It passes:

1. `ArmFp`: the Arm rules as table cases (quiet / signalling NaN precedence, default NaN of inf - inf, 0 * inf, 0 / 0, DZC, overflow, FZ
   flushing of operands and results with IDC / UFC, signed zeros of min / max, FMINNM, FCMGE / FCMP signalling), and 200,000 random
   ordinary operand sets against binary64 references.
2. The leaf pieces on hand-made geometry (inside, one end out, both out, within the sphere but missing the box, far, the orientation sign),
   the transform against its expression, the overflow of an infinite-extent box, the hash by hand.
3. The traversal: 6,000 random logical trees (1-3 sets, up to 14 nodes of 1-3 leaves, symmetric cross-set links, axis-aligned segments)
   laid out in four ways in a fake guest memory (second range, first range, remapped with raw misses, mixed), a random box, a filter or
   none (random denials of nodes and links), lists of 4096 or of 2-8 entries (the "full" exit), against a reference traversal on the logical
   tree (std containers; the meaning, not the index arithmetic), output compared byte for byte and the FPSR flags too; every store of the
   kernel must lie in the table, stack or list.

What these do not prove: that my reading of the ARM is the guest's (the leaf math in both the kernel and the reference is the same code).
That is the replay's job.

## Replay wiring (done)

`HL_REPLAY_UNIT(bvhq_unit, 0x81e69500, ..., 0, 0, 0)`: no result register; **all 128 bits of d8..d15 are compared** (the native zeroes the
upper halves of v8..v12 as the guest's epilogue does). Run a check build with `HL_REPLAY=81e69500` (the unit's own switch is not needed)
and read `hl replay bvhq 0x81e69500` beside `hl b2g3d: bvhq`. Inner gates answer 0 during the replay (the nest rule), so `0x80ab8e00`,
the scope calls and the filter run translated either way. Syntax-checked with clang against the lift's `a64.h` (normal and
`-DA64_STORE_LOG`).

Why no separate recorder (as hl_cloth.c's): the replay already reports the first mismatch with its inputs (`describe` adds the handle,
the filter and the list), and the unit's counters give the shape of the calls (nodes, leaves, links, appended, flags).

## Risks

1. **FPSR bits.** The replay compares FPSR except IXC. My flag model (IOC, DZC, OFC, UFC, IDC) is written from the Architecture Reference's rules;
   if the check shows differences (`fpsr differences`), the first suspect is a flag of a rare operation (an infinite box: OFC; a flushed
   input: IDC; underflow without FZ).
2. **x0 on return** is not reproduced (the translation leaves the last callee's x0; the last callee here is the scope end, else a block
   release or nothing). The caller family is unknown; if the check names x0, declare `HLR_X0` and track it.
3. **The profiler flag toggled during a call** (another thread): the guest's epilogue would then write monitor records; counted
   (`profiler flag toggled in a call`), not reproduced.
4. **Arena object read twice**: the guest reads the arena pointer again for the second block; so does the native (after the first block's
   callee), as the guest does.
5. **Unlogged scratch**: the two size variables of the allocation are plain stores below the entry sp (dead data, in the replay's exempt
   window); every other store goes through `hl_replay_store`.
6. **Filter purity**: both virtual methods are called exactly as often and in the same order as the guest (same arguments, same state at
   the call), so an impure filter behaves the same; their stack frames sit where the guest's callee frames would.
7. Gain: HOT40 says ctx_gpr 17 %, ctx_vreg 9 %, branch 19 %, int_alu 18 %: the register-file and mark overhead of the lift, 114
   stores, and the NEON lane shuffles as per-lane code; the native loop keeps vectors in registers. The expected gain is the translated
   share outside the callees (the filter's virtual calls and the scope calls remain); measure with the counters and `HL_MATH_TIME`-style
   sampling only after the replay is clean.

## Hand-off to the integrator

- Placeholder hash to retake from the check-build lift: `81e69500` -> `00000000b2e30d01` in `engine/host/hl_b2g3d.c`.
- Run `HL_REPLAY=81e69500` first (the report line says CLEAN or DIFFERS and how many calls were compared and declined); then
  `HL_REPLAY_CONTROL=1` once; then turn the unit on (`HL_B2G3D_BVHQ=1`) only when the replay shows 0 mismatches.
- `docs/SWITCHES.md` and `engine/docs/switches.json` were regenerated by `engine/scripts/list_switches.py` (two new switches); on a merge
  conflict with another group's regeneration, run the script again rather than merging by hand.

## Fix 1 (branch native/b2-fix1, from the integrator's replay: a null read at guest 0 in `bvh_query` +0x9e, the unit crashing alone)
`native_bvhq` read the physics system pointer from `c->x[0]` AFTER the scope-begin call: `gcall` leaves the callee's result in x0 (as the
translation does), so the query got the scope's return value as its system and dereferenced 0 at once. The arguments (x0, x2, x3, x5) are now read
once at entry (`in_sys`, ...) before any translated call. Not checked beyond that (the kernel's own test passes; no oracle exists for it: the
replay is the check): the next replay should show whether anything else differs.
