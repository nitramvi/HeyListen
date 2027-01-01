# LIBM1: native units for the game's libm

Brief LIBM1 (branch `refactor/libm1` from `refactor/rosetta1`, not pushed). The game's math library is the sdk's: float and double functions
at `0x8574xxxx..0x8575cxxx`, reached through import stubs (`0x8580xxxx`, `0x8581xxxx`) whose table entries (read-only data, filled in the image) point at
the functions. Nothing of the game's text is quoted here: the functions are named by what they compute, their constants are the usual ones of
those algorithms, and the notes say how each unit was checked.

## What is in the library and how often it runs

Call counts are the entry counts of the merged PGO profile (`pgo2-lift8031691145.prof`: Market x5, Field x4, Kakariko x3, boot x1, the cold chunks
counted too), so only their order and ratios mean something. Samples are the AMD uProf pipeline run of the Market scene (115 fps, 60 s; `scratch-uprof2`):
each sample is 2.0 M cycles of the thread, listed only for the functions that kept their own symbol (a hot function the compiler inlined into
its callers has no samples of its own).

| rank | guest | function (identified from its code) | calls in the profile | samples | state |
|---|---|---|---|---|---|
| 1 | 0x85751760 | sinf | 76.6 M | in its callers | native, default on (hl_math.c) |
| 2 | 0x8574b240 | cosf | 54.3 M | | `hl_b2p19.c`, off; exhaustive check in this branch |
| 3 | 0x857513e0 | sincosf | 49.7 M | 94 | `hl_b2p19.c`, off; exhaustive check in this branch |
| 4 | 0x85751000 | powf | 34.8 M | | `hl_b2r2.c`, off; 100 M pair check in this branch |
| 5 | 0x8574adb0 | acosf (the angle between two quaternions, `hl_b2g18.c`, calls it translated) | 33.3 M | 39 | **new**, `HL_LIBM_ACOSF` |
| 6 | 0x85755bc0 | atan2f | 31.8 M | 70 | **new**, `HL_LIBM_ATAN2F` |
| 7 | 0x8575c7f0 | tanf | 30.2 M | | **new**, `HL_LIBM_TANF` (|x| up to about 7.1) |
| 8 | 0x85756090 | atanf | 29.6 M | 51 | **new**, `HL_LIBM_ATANF` |
| 9 | 0x8574aad0 | acos (binary64) | 18.3 M | | **new**, `HL_LIBM_ACOS` |
| 10 | 0x8574c1b0 | expf | 12.6 M | | **new**, `HL_LIBM_EXPF` |
| 11 | 0x85758cc0 | fmodf | 2.7 M | | **new**, `HL_LIBM_FMODF` |
| 12 | 0x85759b10 | log10f (the constants are base-10 ones, not the natural logarithm's) | 2.3 M | | **new**, `HL_LIBM_LOG10F` |

Leaves behind the import stubs, not units: round-half-away 0x85754d40 (105.9 M; one `FRINTA`), fabsf 0x85754bf0 (36.6 M), sqrtf 0x85754d70 (22.5 M),
sqrt 0x85754d60 (6.6 M): each is one instruction and goes away with its caller. The double sine / cosine / tangent family (`0x8574de30`,
`0x8574fcc0`, ...), exp / log / pow in binary64, asinf, sinhf, ... have no calls in the profile. The hottest functions of `0x857xxxxx` that are not math:
memcpy 0x8575cdc0 (713 M), memmove 0x8572f020 (713 M), memset 0x8572f300, strlen 0x85747d40, memcmp 0x8575d280, the 64-bit string hash 0x857774e0
(172.9 M; `hl_b2p19.c` `hash`, lengths up to 64), the thread-local-storage getter 0x85786920 (172.7 M).

## The units (`engine/host/hl_libm.c`, kernels `hl/math/Libm.h`)

**All eight are on by default** (the owner's rule: an exact cut that lowers work is on by default; integration branch `feat/libm1-integ`; the gates are lifted
in their plain form whether the unit is on or not, so an off unit only costs). `HL_LIBM=none` turns every unit off, `HL_LIBM=acosf,atanf,...` runs exactly the units named, `HL_LIBM_<NAME>=0|1` one unit
over the rest (`ACOSF ACOS ATANF ATAN2F TANF EXPF LOG10F FMODF`), `HL_NATIVE_DEFAULTS=0` drops the default (the units are then on only when asked for),
`HL_MATH=0` everything off, `HL_LIBM_LOG=1` counts calls / answers per unit (printed every 10 s and at exit; without it a gate does no counting at all),
`HL_REPLAY=0x8574adb0,...|all` in a `RX_STORE_LOG=1` build is the generic write-log check of each unit against the translation.

Each unit is one gate on the lifted function (`HL_GATE(addr, hash)`): the gate reads the arguments from v0 / v1, runs the kernel, and either writes
the registers as the guest leaves them or returns 0 (the translation runs, nothing written). A call is declined for an FPCR with a bit other than FZ, for
NaN and infinity (where the guest takes its error paths), for a subnormal operand or result, and for the cases listed per unit below. Under FZ a call with
a subnormal operand is declined by `fmodf`, `atan2f` and `expf` (the guest's arithmetic raises IDC there).

* `acosf`: |x| < 1. x = +-1 is answered (0, pi); |x| < 2^-26 gives pi/2; |x| < 0.5, a rational in x^2; |x| >= 0.5, a square root and the same rational.
* `acos`: the same in binary64, every path restores d8 / d9.
* `atanf`: |x| >= 2^26 (infinity too) and NaN are answered as the guest answers them; |x| < 2^-12 returns x with v0 untouched; subnormals declined.
* `atan2f` (y in s0, x in s1): the special table (zeros, infinities, x = 0, a ratio beyond 2^26) and the division + atanf path; a quotient that is subnormal, zero or
  the smallest normal (the guest raises UFC there) is declined. `x = 0`'s answer merges the sign into v0 the way the guest's bit-insert does (kind 3 of the kernel).
* `tanf`: |x| up to the guest's fourth reduction range (about 7.1): the shift by 1, 2, 3 or 4 half pi, the binary64 kernel, `-1 / t` for the odd ones. Larger
  arguments (the guest's full reduction), NaN, infinity and |x| < 2^-12 (the guest raises flags by two dead operations) are declined; zero is answered.
* `expf`: |x| < 88. The 32-entry table and the quadratic's constants are read in place from the game's data (pointers checked once, `hl_supported_build`).
  A subnormal, zero, smallest-normal or infinite result is declined.
* `log10f`: positive normal x. 1.0 gives +0 (the guest clears all of v0); infinity and NaN are returned as they are (v0 untouched). Zero, negatives and subnormals declined.
* `fmodf` (x in s0, y in s1): finite x, non-zero non-NaN y; the result is exact by definition (the guest's shift-and-subtract loop computes `(m_x * 2^(e_x - e_y)) mod m_y`;
  the kernel computes the same in 64-bit chunks), so no rounding enters. The flags: none.

Registers as the guest leaves them (what the kernel's answer says): v0 = {result, 0, 0, 0} (every write to s0 clears the rest of the register); v0 untouched on
the paths that return without writing s0; v0 = 0 for log10f(1); d8 and d9 upper halves cleared on the paths where the guest saved and restored them (acosf and
expf: the main path; acos: every path); FPSR.IXC set on every path that does arithmetic.

## How it was checked

**Against the lifted code, game-free**: a local harness (not in the repository: it links the lift) runs the lifted function of a ROSETTA1 mini-lift
(`E:\OOT\scratch-rosetta1\minilift.py` with the shipped switches; the image mapped at 0x80000000) and the very bodies of `hl_libm_body.h` (the code the gate runs)
on the same registers, with sentinels in the upper lanes of v0, v1 and in v8 / v9, and compares v0, v8, v9, the callee-saved registers, sp, the stores and FPSR:
every bit of FPSR but IXC must be equal, and IXC may be set by the native where the guest sets none (a few exact inputs: IXC is sticky and nobody reads it; the counts are
in the table) but never missing. The lift is the one the gates are built against: the gated functions are kept plain (the exact flags), so the harness
lifts them that way. The results are in the last section.

**Through the gate**: the same lift with the gate lines the lift inserts for the hashes below, `hl_libm.c` linked in with stubs for the engine, the switches set
by environment: each unit gate on against gate off, 4 M random calls each, both FPCR modes: 0 differences.

**Game-free in the repository**: `engine/native/tests/libm_test.cpp` (build line in the file): fmodf bit-exact against the host's fmodf (exact by definition,
random and edge operands, subnormals included); the others within one ulp of the host's function over their domains and exact on the special values; the declines.

## The gate hashes

Taken with `python -I nx2/hl_gates.py <gen> --hash <addr>` over a mini-lift of the tree at this commit (the shipped switches, the shipped hot list); the same command gives the
hashes already in the tree for sinf (`336f164ea0805865`), cosf (`91080a6c3f7000da`), sincosf (`697d929ce56d8df0`) and powf (`c33ae0c1c132253c`) unchanged, so the
method reproduces the real lift's. A hash needs retaking only if the lift's text of that function changes. The hot list matters: a function that is not in it is lifted in the cold chunks
(atan2f is), and one that is in it is lifted in its hot form.

| unit | guest | hash |
|---|---|---|
| acosf | 0x8574adb0 | ccc00f53dfd7550e |
| acos | 0x8574aad0 | 9888e91f39707d8f |
| atanf | 0x85756090 | d053951fe49b9777 |
| atan2f | 0x85755bc0 | 5b753e9542f1cf99 |
| tanf | 0x8575c7f0 | 7927927c0610760c |
| expf | 0x8574c1b0 | d39c9d7cb0a92feb |
| log10f | 0x85759b10 | 73083406d164b128 |
| fmodf | 0x85758cc0 | ca5e7d5df6bd2f0a |

**A gate has a cost even while its unit is off**: a function with a gate is lifted plain (exact flags), not in its hot form. See the timing section.

## Ticks a call, and what it saves

Game-free bench of the harness (core pinned, rdtscp, TSC 4.19 GHz, 1,024 in-domain arguments, best of 400 passes, all answered natively): the lifted function against the
native body (`hl_libm_body.h`: the kernel and the register updates, without the gate's call). Two lifted forms exist, because a gated function is lifted plain (exact
flags: the form the gate falls back to, off or declining) unless the lift runs with `A64_GATED_HOT=1` (the function keeps the lift's passes, gate in front):

| function | lifted, with the passes | lifted, plain | native body | saved (passes / plain) |
|---|---|---|---|---|
| acosf | 56.4 | 88.0 | 21.0 | 35 / 67 |
| acos | 101.1 | 163.1 | 40.2 | 61 / 123 |
| atanf | 60.9 | 113.9 | 22.8 | 38 / 91 |
| atan2f (atanf inside) | 123.0 | 173.7 | 36.3 | 87 / 137 |
| tanf | 121.9 | 133.6 | 22.9 | 99 / 111 |
| expf | 142.2 | 170.3 | 24.0 | 118 / 146 |
| log10f | 58.4 | 150.4 | 22.3 | 36 / 128 |
| fmodf | 34.4 | 54.6 | 25.4 | 8 / 29 |
| cosf (hl_b2p19) | 164.9 | 188.5 | 36.3 | 129 / 153 |
| sincosf (hl_b2p19) | 197.2 | 236.3 | 51.1 | 146 / 185 |
| powf (hl_b2r2) | 229.2 | 279.2 | 29.5 | 200 / 250 |

(The loop's own cost, 2.6 ticks, is in every figure. A call in the game is dearer than in this loop, with a cold cache and a mispredicted branch: the ratios are the
safer reading.) **A unit that is off still has its gate**: with the passes off (the default today) a function that gained a gate runs the plain text, 20 to 90 ticks a call slower
than the hot form for acosf, acos, atanf, atan2f, log10f, fmodf and the three older units; so these units should go in switched on, or the gates not be built in. The gate line itself is one load of
`hl_gate_on_<addr>` (zero while the unit is off).

Calls per frame: the profile's counts are weighted over four scenes and cannot be turned into frames directly. Two readings of the Market run's samples (115 fps, 6,930 frames in the window) put one frame at
75 to 240 thousand profile counts, i.e. acosf 140 to 440 calls a frame, atan2f 130 to 420, tanf 125 to 400, acos 75 to 245, expf 50 to 170, log10f and fmodf 10 to 35, cosf 225 to 725, sincosf 205 to 660, powf 145 to 465.
The saving, summed over all threads (a CPU time, not a frame time): the seven new units together **0.01 to 0.03 ms a frame**; cosf, sincosf and powf together 0.02 to 0.07 ms a frame. The whole libm family is
about 0.3 % of the process's samples. These units are exact and cheap to keep, but they are not where the frame time is; `HL_LIBM_LOG=1` prints the real calls a frame (calls per 10 s over fps) on the next run.

## Exactness coverage (the harness, all against the plain lift)

Every one-argument function over **all 2^32 float bit patterns** (every NaN payload, infinity, subnormal; FPCR = 0), 0 differences in v0 (all 128 bits), d8 / d9 (all 128 bits),
FPSR (every bit but IXC; IXC never missing), stores, x19..x30 and sp, over the answered inputs:

| unit | answered | declined (reason) |
|---|---|---|
| acosf | 2,130,706,434 (every |x| < 1, and +-1) | |x| > 1, infinity, NaN |
| atanf | 4,278,190,082 | subnormals (16,777,214) |
| tanf | 247,751,598 (|x| up to the fourth range, zero) | larger, tiny non-zero, NaN, infinity |
| expf | 2,237,574,224 (|x| < 88 with a normal result) | |x| >= 88, subnormal results, NaN, infinity |
| log10f | 2,139,095,040 (positive normals, infinity and NaN passed through) | zero, negatives, subnormals |
| cosf, sincosf (hl_b2p19) | 2,229,272,578 each (|x| <= 120 ...) | the rest; checked after the IXC fix below |

Two-argument and double: atan2f 100 M random and special pairs + 1.1 G pairs with one operand fixed at a special value and the other swept (stride 61 over all patterns); fmodf the same
(100 M + 563 M); powf 100 M pairs (25.3 M answered); acos 300 M random / edge doubles. 0 differences everywhere. FZ (FPCR.FZ): all subnormal operands, 200 M random patterns per
one-argument function and 60 M pairs: 0 differences. The first exhaustive run of cosf found two inputs where the guest raises IXC and the unit did not; `CosSinf.cpp` now sets it on every polynomial path.
IXC set by the native where the guest raised none: acosf 2 inputs, atan2f about 1.3 % of its pairs (exact quotients), powf 0.05 %: harmless.
