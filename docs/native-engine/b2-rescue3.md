# RESCUE3: class C functions that only use atomic counters (branch native/b2-rescue3, local, from native/replay2)

Brief: E:\OOT\scratch-kit\BRIEF-NATIVE-B2.md (+ addenda) and BRIEF-SONNET-RESCUE.md conventions. Function list: TRIAGE1b "cheapest first targets", checkable
since REPLAY2's atomic API (docs/native-engine/replay.md, "Atomics"). Placeholder gate hashes `00000000b2e7NNNN`, **TO RETAKE** by the integrator
(`python -I nx2/hl_gates.py <gen> --hash <addr>`). Code and game-free tests only: no game build, no game run.

| # | function | insns (TRIAGE) | state |
|---|---|---:|---|
| 1 | 0x80049280 "workloop" | 81 | **done**: unit, replay unit, differential test against the real lifted text, 9 mutants |
| 2 | 0x817d0200 | 416 | path map and boundary list below; not written |
| 3-7 | 0x80083960, 0x800fb340, 0x80244b20, 0x819affa0, 0x836698b0 | | static findings below; not started |

Shared files: `engine/host/hl_r3.h` (switches `HL_B2R3=<names|all>`, `HL_B2R3_<NAME>=0|1`, counters, the gate wrapper; units are off by default),
`engine/tests/hl_r3_prelude.h` (the game-free harness: made-up register file and guest window, store log and atomic events as a check build has them,
a table of fake translated callees), `engine/tests/test_b2r3.py` (driver). Test, game-free:

    export TMP=E:/OOT/tmp TEMP=E:/OOT/tmp HL_GEN=<a folder with code_*.c>   # default E:\OOT\builder-work\sa\gen; SKIP when absent
    python -I -B tests/test_b2r3.py [--cc clang] [--unit workloop] [--no-mutants]

The driver copies the unit's guest function(s) out of the lift into a temporary header (nothing of the game stays in the repo), compiles the unit's test
with it as "the translation", replays the native against it with hl_replay.c, and then runs each MUTANT (a temp copy of the unit's source with one
semantic change): the test fails if a mutant is CLEAN (a timeout counts as caught). On this machine the link needs LIB to name the VS 2022 x64 lib folder
(oldnames.lib is missing from VS 18) and the Windows Kit ucrt/um x64 folders. `tests/hl_replay_test_stubs.h` got `HLT_FOLD`: main-image addresses
(0x84cd64d8 ...) fold into a 1 MB window above the first MB so a test can use the game's real global addresses; the old tests only use small ones.

## 1. 0x80049280 "workloop" (host/hl_r3_workloop.c, test tests/b2r3_workloop_test.c)

A job queue's work-claiming loop. The g15 note ("ticket mod size") is wrong: the item is `ticket < size ? ticket : 0` (csel lo), and the compare against
the count at +0x34 is a signed 32-bit one (`b.ge`).

Semantics (x0 = task record: +8 object pointer, +16 function, +24 adjustment): object = pointer + (adjustment >> 1) (arithmetic); adjustment bit 0 set:
function = the word at *object + function (a slot offset). Function != 0x8004aa40 (the runner): tail call, x0 = object, x1 = function, the caller's
lr and sp. Else claim loop on the work list at object+24: `ticket = atomic_add32(list+0x30, 1)`; while `(int32)(ticket - *(u32*)(list+0x34)) < 0`: item =
list.base(+8) + (ticket < list.size(+0) ? ticket : 0) * 0x30; its function = *(*item + 16); if that equals the "wrapped" global (*0x84cd64d8) the argument
is item+16 and the function is **(item+16): equal to *0x84cd7ef8 -> 0x800493e0, to *0x84cd7ef0 -> 0x80049f10, to 0x80049280 -> the function again
(native C recursion here, task = item+16), else called through the pointer; an unwrapped function gets the item. Then claim again. The three globals are
read once per call.

- Everything the function itself writes is the counter (`hl_replay_atomic_rmw`) and its callees' stores; the prologue/epilogue stores are dead stack and
  are not made. Callees run through the runtime's indirect call (`a64_icall`; in a check build `a64_slog_icall` first, as the lifted BLR does), with
  the sp / frame pointer / lr the translation gives them (esp - 80, the lifted return addresses) so a replay compares them byte for byte.
- Declines (before the first claim, nothing stored, registers untouched): a pointer that is not guest memory (`hl_game_ok`), a tail target that
  `a64_lookup` does not know. Native recursion stops at 48 levels and goes through the runtime after that.
- x0..x18 at the exit are not the translation's (they hold the last callee's results there): the function returns nothing; a caller that read x0 after
  it would be a bug of the game. Callee-saved registers, sp, FPCR/FPSR are compared by the replay and equal.
- The gate: `HL_GATE(80049280, "00000000b2e70001")`, placeholder. Off by default (`HL_B2R3=workloop`). `HL_REPLAY=0x80049280` in a check build.

Test (real lifted f_80049280, fake callees that log x0/x8-or-x1/x29/x30/sp into guest memory, so the byte compare checks the call sequence and frames):
5853 random work objects replayed, **5853 compared, 0 mismatching, 0 outside, 0 register, 0 atomic, 0 callee mismatches, 0 racy**; 6376 callee calls
and 1964 tail-call forms in the translation; the six task forms (plain, positive offset, negative offset, virtual, tail, virtual+negative odd adjustment),
lists of 0-4 items with counts from -2 to 7 and a claim counter from 0 to 6, all four dispatch arms, recursion to depth 3; 147 decline probes (invalid
object pointer, unknown tail target) on the native alone: nothing stored, registers as at entry. Mutants (each must make the replay DIFFER or loop): unsigned
count compare, ticket past the size picks the last item, wrapped argument item+8, claim step 2, logical shift of the adjustment, wrong lr of a direct
call, wrong callee frame, wrong table slot, wrong item size: all caught.

**What the real replay cannot do for this unit (the main risk):** its direct callees 0x800493e0 and 0x80049f10 take 24 atomic ldset/ldclr each, the SDK
mutex and a profiler scope, and any `blr` target is unknown. The replay runs a callee that is not a boundary in both runs: the second run takes the
atomics again (counted `unlisted_atomic_calls`, not CLEAN; the replay undoes them) and the mutex twice. A game replay run with `HL_REPLAY=0x80049280`
therefore proves the loop, the frames and the claim counter only while those callees run translated and quiescent; the report will say unlisted
atomics > 0 and not CLEAN. Making it CLEAN needs those two functions as boundaries, i.e. an HL_GATE in the lift at 0x800493e0 / 0x80049f10 calling
`hl_replay_boundary_gate` with an `HlBoundary` of (guest, nargs 1, no result): a lift change with a new hash, left to the integrator. The native
production path (no replay) is exact regardless. Gain: none expected (the function is glue around calls; 0.031 ms self); the unit exists to take the
function off the "unchecked atomics" list and to be the model for the rest.

## 2. 0x817d0200 (not written): path map and what a unit needs

x0 = object (lifted +0xf28, +0x10c8 flag byte, +0x708 table, +0xb10/+0xb18 an array of pointers and its count, +0x520/+0x528 another, +0x48 an item table,
+0xdb8, +0xbb0, +0xfe8), x1 = key, x2 / x3 = pointers to two 16-byte vectors (a position and a quaternion-like), w4 = flag. In order:
1. A thread-local "scope" counter: slot `*(tpidr_el0 + 0x20)` (a per-thread table, created by 0x816e1700 when null); entry `[table + 0x3f0 + 8*idx]`, idx the
   int at **0x84cc1bc8; the old value is saved at sp+0x18, `old+1` stored; restored at the exit unless it was -1 (the case `[obj+0xf28] == 0`: no scope).
   A plain thread-local read-modify-write, not atomic: the native needs the thread pointer (`c->tpidrro_el0`/`tpidr_el0` of the Ctx).
2. An event record (0x40 bytes at sp+0x40: header 0x0000000900000200_0000000000000040, x1, the two vectors, w4) built when `[obj+0x10c8]` or the scope was
   fresh; a virtual call `(*(*scope_owner)+0x20)(owner, rec)`; then 0x819c5d70(rec, obj) when the flag byte is set.
3. `r = (*(*obj + 0x118))(obj, key)` (virtual); `r->+0x50` bit 1 clear: done (restore the scope, return).
4. A NEON block: `tbl` by the constant at 0x83e41000+0x1a0, `fabd` / `fcmge` against a limit read at `**0x84ca4680 + 0x270` (4 lanes, all-lanes AND), and a quaternion
   transform (about 30 NEON operations: fmul/fadd/fsub/faddp/ext/dup lanes, then a second `fabd` / `fcmge`): when both near-equal tests pass, done.
5. Else (r->+0x50 & 9 == 0 and r->+0x8c bit 0): 0x817e0860(obj, r->+0x58) then 0x81913da0(obj->+0xdb8, r->+0x58, 0), or 0x804f2ea0(obj, r, 0).
6. `ldset` loops (4x and 8x unrolled): for each pointer p of the arrays at +0xb10 (count +0xb18) and +0x520 (count +0x528): `atomic_or64(**p-slot + (bit>>6)*8, 1 << bit)`.
   **This is the unit's own atomic work: 14 lifted ldset sites, which are really two loops (one with an entry remainder of count & 3 / & 7, one unrolled).**
   A native needs them as `hl_replay_atomic_rmw(..., HLA_OR, ...)` called once per element IN THE ORDER OF THE TRANSLATION (remainder first, then blocks).
7. The quaternion multiply again (0x818090a4 before, 0x81809174 after), stores the result at sp+0x40, a loop over a bitmap of records with 0x817da900 (an
   allocating callee, 0x68-byte entries at +0xfe8 table) and a virtual call `(**(obj+0xbb0)+0x48)`, then 0x817cd200.
Boundaries a replay of this function needs: `hlb_mutex_lock/unlock` (0x816e1700 and 0x81913da0 reach the mutex), `hlb_alloc` (0x817da900, 0x817e0860, 0x81913da0
allocate), and the callees with their own RMW: 0x804f2ea0 (5), 0x817e0860 (9), 0x81913da0 (9) and, at depth 2, 0x817e99c0 (14): each needs a gate in the lift
(see section 1). The scalar FP of the NEON block must follow hl/math/Exact.h lane by lane (FZ/DN rules of fabd/fcmge and the fused order of the transform).
Next step: write the unit as a function of (tls, obj, vectors) with the NEON block in a kernel file under engine/native (`QuatXform`, 4-lane exact), the ldset
loops through the atomic API, and the rest as translated calls; decline when the thread-local table pointer is null (the allocation path 0x816e1700) before
the first store.

## 3-7. Static findings for the rest (no code)

From TRIAGE1b and a read of the lifts (scratch E:\OOT\scratch-b2-rescue3, local):
- 0x80083960 (1286 insns): 16 `fetch_add` on work-claiming counters at offsets of x19/x21/x22 (one at +104 of x19 compared with 16384, retry loop with
  YieldThread 0x85106210), TLS and core getters are plain host stubs. Callees 0x8006cd60 (8 RMW + mutex), 0x800738e0 (15 RMW + sleep), 0x800766e0 (2 RMW +
  mutex), 0x8007ad40 (5 RMW + mutex) and, at depth 2, 0x8005ed00, 0x8006ec60, 0x80074b60, 0x8007b3c0, 0x8008fc00 (atomics, mutexes): each is "taken twice" by a
  replay unless it is a boundary. 13 `blr`. A replay of this unit would not be CLEAN without those boundaries; the native body for the claim counters alone
  is mechanical with the atomic API.
- 0x800fb340 (1173 insns, 176 FP): one RMW in the callee 0x800faf10 (the function's own body shows `rmw_lifted` 1), 5 memcpy, 9 `blr`, 2 `br`; the FP part is
  the gain (rank 233, 0.015 ms).
- 0x80244b20 (1949 insns, 112 FP, 42 `blr`): 13 own RMW, 8 static-guard calls (0x83c61ca0/cb0: host side effect that a replay does not rewind: decline when
  a guard the path needs is not set), callees 0x8023d8c0 (mutex), 0x80f7fc70 (2 RMW), 0x8387cc00 (4 RMW).
- 0x819affa0 (2413 insns, 0 FP, 105 `bl`): 2 own RMW, 36 static-guard calls, callees 0x816e1700 (mutex), 0x819212c0 and 0x81921420 (2 RMW each); depth 2 reaches
  four allocating functions.
- 0x836698b0: TRIAGE says 2622 insns / 5 atomics but its lifted text is 735 lines with 1 RMW: the extent is overcounted past its `ret` (find the real end first);
  callee 0x8366d570 has 7 RMW.
