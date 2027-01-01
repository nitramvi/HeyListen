# NATIVE batch 2, rescue8 (6 Dec 2026): 0x83647b20 (rank 9, ~0.55 ms a frame in Field, under the culling function 0x8009bb80)

Local branch `native/b2-rescue8` (from local `native/b2-rescue4`), not pushed. Code and game-free / oracle tests only: no game build, no game run. Gate hash
`00000000b2ec0001` is a placeholder, **TO RETAKE** (`python -I nx2/hl_gates.py <gen> --hash 83647b20`); until then the lift leaves the function alone and nothing here
does anything. The function is in `hot_locals_funcs.txt` (-337): a whole-function gate at its entry is fine, a mid-function hook is not.

## Status in one table

| step | state |
|---|---|
| (1) recorder `HL_B2R8_REC=1` | **done**, game-free table test passes; the integrator's next run answers "are the accessor targets fixed" |
| (2) the port as ONE unit | **layer 0 only** (an empty list, or a list whose objects are all skipped): 52,534 calls CLEAN against the real lifted text; the heavy path (an object that is drawn) is NOT ported; the unit exists only for the replay, no production path |
| (3) oracle against the real lifted function, mock accessor vtables, mutants | **harness done**, layer 0 CLEAN, 7 mutants found; accessors are not exercised yet (they are on the heavy path) |

The function cannot be answered natively before the heavy path is complete: the first store is in the prologue (the frame record's slot), and a native cannot
hand a half-done call back to the translation. So **no layer may be switched on outside a replay**; `host/hl_b2r8.c` has no production path on purpose.

## (1) The recorder (host/hl_b2r8.c, host/hl_b2r8_rec.h; test tests/test_b2r8_rec.py, game-free)

`HL_B2R8_REC=1` (any build, no check build needed; `HL_B2R8_REC_OBJ=n` objects scanned a call, default 16). At the gate every call is observed, then the translation runs
(the gate answers 0, the Ctx untouched). Per call: the owner object's vtable and the targets of its slots **+0x1e8 (element count)** and **+0x1f0 (element accessor)**;
the count the +0x1e8 accessor answers (it is RUN on a saved Ctx below the entry sp, through `hl_game_call`: a getter, so a diagnostic switch only); the object count
(u16 at +0x24 of the list record at owner+0x48); the first 8 instruction words of each target (so that a trivial getter shows in the log); `w4` bits 4 / 5; whether
the virtual at +0x10 of the vtable of the sub-object at owner+0x90 equals the guest's default cell (0x84cb5d20); for the first objects, the u16 flags at +0x86 and whether the
virtual at +0x28 of the object's +0x10 equals the default cells 0x84cb56e0 / 0x84cb4fa8. The pointer cells the function calls through (0x84cad820, bd8, bd0, 828, 808, 800,
810, 818: double dereference) and the default cells are logged once.

Output (one `hos_log` per line, every 10 s and at exit): `hl b2r8 rec: N calls, K distinct (vtable, +0x1e8, +0x1f0) keys, accessor targets FIXED (one pair of targets) | NOT fixed`.
FIXED means every call saw ONE pair (count target, element target), whatever the vtable. Then one line per key: vtable, both targets, calls, objects a call, min / max / mean
element count and its histogram, and a second line with the target words. **What the integrator reads**: the first line, and the key lines' target addresses and words.
If FIXED and the words are a getter (a load and a return), the port devirtualises them (see "Accessors" below).

## (3) The oracle (tests/b2r8_oracle_test.c, tests/test_b2r8_oracle.py, tests/oracle_lib.py + hl_oracle_env.h carried from native/b2-rescue2)

`python -I -B tests/test_b2r8_oracle.py [--no-mutants]` from `engine/` (llvm-mingw clang first on PATH, TMP/TEMP on E:, `OOT_EXEFS` set; SKIP without the lift or the dump).
It copies the lifted `f_83647b20` and its 52 direct-call closure from the lift's work folder (E:\OOT\builder-work\sa\gen, read-only) into a temporary header and loads the
dump's image into the guest window; nothing of the game is kept in the repo. The host functions the closure reaches have no body in the code files: `GetTlsValue` (0x851095f0)
and `GetCurrentCoreNumber` (0x85106270) are mocked; the other six (0x85059010, 0x85104a10, 0x85104a80, 0x85104aa0, 0x851063b0, 0x851063c0: the SDK's mutex / event
functions of the rare paths) are stubs that stop the test if a world reaches them; `recomp_cntpct` is a constant. The world is made up (pass object, list, frame record,
per-class pool, thread records) with random contents over arenas at 0x90000000, built from the real image's global cells (the cells are read at run time).
Layer 0, 60,000 replayed calls: **52,534 compared, 7,466 declined by the body (the sub-object's virtual is not the default; no trace), 0 mismatching bytes, 0 outside
stores, 0 register differences, 0 FPSR differences: CLEAN.** 2,000 worlds with an object the guest WOULD draw: the body declines, stores nothing, leaves the Ctx alone (the
translation cannot run on a made-up world there, so the body is called directly and the arena compared before / after). Mutants (stride, alignment, thread index,
high-water compare, upper lanes of d8..d14, result word, view selection): **all 7 found**.

Things the oracle taught (keep): (a) the translation's epilogue reloads d8..d14 with 64-bit loads, so the **upper 64 bits of v8..v14 are zero after any call**; the native
must zero them (the replay compares 128 bits); (b) the thread record index is `tls - 1`, but with no TLS value it is the **core number as it is, without the -1** (the branch
skips the subtract: found by the first run); (c) the replay's "outside store" check is what caught (b).

## (2) Layer 0, host/hl_b2r8_body.h `b2r8_body`

Our words: x0 = P (a pass / collector object), x1 = R (R[0] = the frame record L; L's u16 at +0 is the **view index**, float at +8, pointer at +0x818 (only with w4 bit 4)),
w2 = per-element multiplier m, x3 = the renderer G (read-only), w4 = flags F, w5 = class cls. P+0x38 object type (u8 +0x22), P+0x40 the view-record base (256 bytes a view),
P+0x48 the **list record LST** (+0x10 the object pointer array, +0x24 u16 object count, +0x30 u32 slot count, +0x38 the slot array, 16 bytes a slot: a count and a pointer),
P+0x88, P+0x90 a sub-object whose vtable's +0x10 virtual is called unless it is the default (cell 0x84cb5d20).
Layer 0 path: slot S = slots[view < nslots ? view : 0]; S = {count 0, pointer = pool[cls].bump (0x18 bytes a class, bump at +0x10 of the table at **(**0x84cb5a10)**)};
if that pointer is non-zero: advance the class's bump by S.count * 0x28 (0 here), align it up to 64, then update the calling thread's record (index = TLS number - 1, or the core
number): `if (rec.w18 + (rec.w08 - rec.w10) < rec.w1c) rec.w1c = that` (a free-space high-water mark); `R+0x10 = 0`; return 0.
Declined before any store: the sub-object's virtual is not the default; an object with bit 6 of its u16 at +0x86 set (it is drawn: the heavy path); a missing TLS / core callee.

## The heavy path (NOT ported): map by guest address range (our reading of the ARM; confidence medium, to be confirmed by each layer's oracle)

- 0x83647c14-0x83647cb8 set-up of the object loop (count > 0): constants s8 = -1.0, s9 = 1.0, s10 = 3.0, d11 = 1.0; slot-bit mask `1 << view` and its complement; G + 0xd88 is
  the per-slot word block the loop ORs into.
- 0x83647dcc per object O: u16 +0x86 bit 6 clear -> next object. Else D = [O+8] + view * 64 (the per-view record); D+8 = 0; frame id = u32 at **(**0x84ca6db8) + 0xc.
- 0x83647e20-0x83648058 **the element loop** (60 % of the Field samples are here: ~24 % + 36 % of the 0x1000-byte x86 buckets): E = [D+0x20]; valid when u32[E+0x2c] + 2 == frame id.
  For j in 0 .. count(): `count()` is vtable +0x1e8 of P, **called again every iteration** (the guest re-calls it; so does a faithful port unless the target is proven pure and fixed),
  element = vtable +0x1f0 (P, j); two bitmap probes (bit 0 of a byte of the table at [E+0x20], index from u16[E+0xc] width, u8[E+0xf] depth, u32[E+0x18] size, with `csel`-clamped
  indices) choose which of the two per-element pairs (x28, x21) = ([E+0x40], [E+0x48]) with a base `[E+0x30] + view * 32` is used; **cache maintenance**: x28 != 0 -> call through the
  cell 0x84cad820 (x0 = x28); bit 2 of the result -> call through 0x84cadbd8 with the 64-byte-aligned range (an indirect call with side effects: a boundary candidate);
  x21 != 0: value = [[[x21+0x10]+0x100] + base] added to a running total; the slot word at G+0xd88+0x28 (first probe) or +0x24 (second) gets the view's bit set when the value is
  non-zero (and the old bit already set -> still set), else cleared (`csel`). After the loop: if u32[E+0x28] != 0: [D+0x30] += total, [D+0x3c] = frame id, [D+0x38] = float(total) / float(E+0x28).
- 0x8364805c refresh of D: [D+0x18] = 0, [D+0x20] = old [D+0x18]; [D+0x28] = -1, [D+0x2c] = old [D+0x28]; then n1 = count(); [D+0x28] = n1 * m; n2 = count(); pieces = (n2 + n1) * m.
  pieces < 1 -> skip the ring and go to 0x836482ec (record pointer 0).
- 0x836480b0-0x83648178 **ring allocation** (lock-free; the pieces' ring is the object at **(**0x84cb5640), size words +0x8 / +0xd8, read / write cursors +0xe8 / +0x18, three counters
  at +0x138 / +0xdc ring): `cas` #1 advances the read cursor (modulo +0xd8) unless it equals the lap marker (then a flag), `cas` #2 advances the write cursor by `pieces` with a
  wrap rule (a full / empty flag); a failed flag does `ldset` (OR 1) into word +0xec. **Atomics: 2 `cas`, 5 `ldadd` (+0xf0, +0x20 (by pieces), +0xd34 twice with -1 / +1, the 0x83648cd8 one
  uses its old value as an index), 1 `ldset` (0x8364945c).** Use `hl_replay_atomic_cas` / `_rmw` (HLA_ADD, HLA_OR) for ALL of them; the first CAS loop's "full" flag is sticky across retries.
- 0x8364817c-0x83648300 **record fill**: a 128-byte record at [R2+0x130] + (read position) * 128 gets: [+0x30] ring pointer (the ring base minus the ring's mapped base + the cursor * 32),
  [+0x38], [+0x40] / [+0x48] the ring's owner pair, [+0x18] pieces, [+0x20] pointer into the bytes at [R2+0x70], [+0x8] pieces * 32, [+0xe] 1, [+0xc] pieces; a 2-piece record stores
  u16 0, a bigger one calls the translated memset-like 0x83c62360 (f_8572f300) with x2 = the size; the first use of a record (byte +0x11 bit 0) runs a **profiler scope**: three calls
  through the cells 0x84cad828 / 0x84cad808 / 0x84cad800 / 0x84cad810 / 0x84cad818 and `ldadd` -1 / +1 on word G2+0xd34 (G2 = **(**0x84ca2d60)); then [+0x2c] = frame id; the two counters
  +0xf0 and +0x20 get `ldadd` (1 and pieces); [D+0x18] = the record.
- 0x83648300-0x83648434 **visibility / depth**: with F bit 0 of u16 [O+0x86] and the view's bit in [O+0x70]: R+0x10 = R+0x24; plane value d = dot(row [V+0xc8..0xd4], the object's centre at [O+0x28]) with the
  view's fused-op order (fmul / fmadd / fmadd / fadd), stored to [D+0x10]; if d >= 0: far = 3.4028235e38 (0x7f7fffff) else far = -(near * s) / d; running min / max in R+0x1c / R+0x28; with a
  list pointer (x19 != 0) the box-against-planes test (4x4 `ld4` and `fmla` lanes, `fmaxv`) decides; a miss -> bits 0-1 of R+0x10 cleared (0x83648440).
- 0x83648450-0x83648564 **per-level occlusion bits**: per view level (count at u32[(frame record table) + 0x250], strides 0x15d0 / 0x628) the mask of levels whose plane sets accept the
  object (loop over up to 0x18 planes of 16 bytes: `fmul` + `fmadd` + `fmadd` + `fsub` + `fcmp`); R+0x10 = (R+0x10 & 0xfffffe1f) | mask << 5; zero -> next object.
- 0x83648568-0x83648c00 **mode / level selection**: a chain of loads from the frame record's owner (virtual at +0x0 / +0x8 of [sp+0x100]'s vtable compared with the cells 0x84caa3e0 / 0x84caa3e8,
  else called), an optional lookup through `dmb ishld` + `ldapr` (acquire loads: the lift's `recomp` helpers) of thread-ownership words with calls to 0x83c61cf0 (the TLS getter); a
  per-level float ladder (`fdiv`, `fcmp`, `fcvtzs`), the mip / lod level -> `strb` at [record+0] and the u32 at [O+0x6c] (a 4-bit field per level, `lsl` by (level * 4 + parity)).
- 0x83648c04-0x83648e18 **commit**: the bit field update of [O+0x6c], the optional 0x20 flag path (0x83648e38: a sub-object at [O+0x10] with virtual +0x28 compared to the cells 0x84cb56e0 /
  0x84cb4fa8, else called; cache maintenance through 0x84cad820 / 0x84cadbd0) and `[O+0x78]` flag updates; then the frame-record write ([x30+8] + count * 0x28: {flags w, u8 +0x26, u32 +0x20 from
  [O+0x80], ptr [O+0x10], u16 +0x24 from the u16s at [O+0x84] / [O+0x88], ptr [D+0x18], u32 +0x18 from [D+0x28]}; S.count++), and `ldadd` at 0x83648cd8 (a per-class u32 queue, with an
  index bounds test) writing {1 byte, ptr O} at its slot.
- rare variants: 0x8364958c (a `bl 0x834bc250` / `0x834bc460` pair: translated callees taking the frame struct at sp+0xdc / x29-0xa0), 0x83649728 (`bl 0x831c2e70` x2 / `0x831c2f60`), 0x836497e8 (the SDK static-guard
  acquire / release 0x83c61ca0 / 0x83c61cb0 around a lazily built singleton and a virtual call), 0x836491e4 / 0x83649130 (a per-slot loop over 0x28-byte entries with `dmb ishld`), the 0x83648e38 sub-object virtual
  calls (0x836496e0, 0x83649838, 0x83649870, 0x83649954).
- exit 0x83647d4c: `R+0x10 = [sp+0x54]` (OR of the per-object results), result w0 = (that != 0).

## Bail sites (a native must reach none after its first store; each is a decline BEFORE the prologue store, or a ported path)

1. sub-object virtual (+0x90 -> vtable +0x10) not the default cell: a call with side effects (0x83647d9c). Declined (layer 0).
2. accessor targets (+0x1e8 / +0x1f0) not devirtualisable (see below): decline.
3. cache-maintenance and profiler cells: 8 indirect calls through pointer cells; list them as `vslot` boundaries (`HlBoundary` with the cell as vslot) so the replay records them.
4. the 6 SDK / mutex functions of the rare paths (stubbed in the oracle): the static guard pair 0x83c61ca0 / 0x83c61cb0 must be boundaries (or the paths declined).
5. every rare variant above: ported or declined **before the first store** (a dry pass over the objects, with the guest's decisions on a shadow of the stores, is the way: see "Next step").
6. FP: the oracle compares FPSR; the heavy path has fused ops, `fdiv`, `frecpe`, `fmaxv` / `fmaxp` / `fminp`, `fcvtzs`, `ucvtf`: **call the runtime's own helpers (a64_fpx.h, as the lift does) or a total Arm helper**; no Guard-style
   decline in the middle (a decline after a store is corruption).

## Accessors (devirtualisation)

The accessors are on the OWNER object P (x0): its vtable +0x1e8 returns the element count (called ~3 times a call and again every inner iteration), +0x1f0 (P, j) returns the
element pointer. 0x83647b20 itself is an entry of a 16-byte (function, 0) table at 0x84c2ff00.., not a slot of P's vtable, so the owner's class is not named by the image: **the
recorder names it**. If the recorder says FIXED and the words are a getter, devirtualise as: at the first call (and again if the vtable changes) decode the target's code with a small
decoder of our own (a field load `ldr{b,h}` / `ldr` of x0 + imm and `ret`; a base load + indexed address + `ret`) and keep the decoded form; each call compares the owner's slots
with the decoded targets (the slots are read from the guest every call; never a hard-coded address in the repo) and declines before any store otherwise. If the recorder says
NOT fixed, the accessors stay translated virtual calls (they are pure getters, but then every one costs a call: gain is the register-file overhead only, ~25-45 % of 0.55 ms).

## Next step (precise)

1. Integrator: retake `00000000b2ec0001`; ONE run in Field with `HL_B2R8_REC=1`: send the `hl b2r8 rec:` lines (verdict, targets, words, element counts, object counts, how often the sub-object virtual and the +0x28 virtuals are the defaults, the cell values).
2. Layer 1 (needs only the layer-0 harness): the element loop as a unit tested on its own: extend `world()` with an element-cache record E, a mock owner vtable (two mock accessors registered at arena addresses plus `a64_icall`), the cache-maintenance cells (mock functions) and the slot-word block; objects with bit 6 set but `pieces < 1`
   (so that the ring is not reached). Then layers 2 (ring + record fill + scope events; boundaries + atomic API), 3 (visibility FP), 4 (levels), 5 (the rare variants or their decline). A dry pass (the same code with the stores going to an overlay) before the live pass keeps every decline before the first store; the live pass asserts (counted) it never leaves the
   supported set. Mutants for each layer: unfused fmadd, a cached count (the guest re-calls count() each iteration), a wrong CAS desired value, a dropped `ldset`, a wrong accessor body.
3. Only when the heavy path is complete and the replay is CLEAN on 10^5 calls (including the control run being not applicable: the function has atomics): add the production path and the switch (`HL_B2R8=1`, default OFF).

## Files

`engine/host/hl_b2r8.c` (gate, recorder, replay unit), `engine/host/hl_b2r8_rec.h` (pure recorder table), `engine/host/hl_b2r8_body.h` (the body, header-only for the oracle),
`engine/tests/hl_b2r8_rec_test.c` + `test_b2r8_rec.py`, `engine/tests/b2r8_oracle_test.c` + `test_b2r8_oracle.py`, `engine/tests/oracle_lib.py` + `hl_oracle_env.h` + `hl_replay_test_stubs.h` (from native/b2-rescue2).
Scratch (local only): E:\OOT\scratch-b2-rescue8 (the guest ARM of the function, `asm/83647b20.s`, made with gdis.py; the lift's text is read from E:\OOT\builder-work\sa\gen).
