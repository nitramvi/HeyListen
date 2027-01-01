<p align="center">
  <img src="arc/img/banner.svg" alt="HeyListen for Arc: the Ocarina of Time (Switch 2) recomp, fixed for Intel Arc" width="100%">
</p>

<p align="center">
  <a href="https://github.com/nitramvi/HeyListen/releases/latest"><img alt="Latest Arc release" src="https://img.shields.io/github/v/release/nitramvi/HeyListen?label=arc%20release&color=00c7fd"></a>
  <img alt="Based on HeyListen v0.4.4" src="https://img.shields.io/badge/based%20on-HeyListen%20v0.4.4-3b82f6">
  <img alt="GPU: Intel Arc" src="https://img.shields.io/badge/GPU-Intel%20Arc-0068b5">
  <img alt="Tested on MSI Claw 8 AI+" src="https://img.shields.io/badge/tested%20on-MSI%20Claw%208%20AI%2B-1c2a44">
  <a href="LICENSE"><img alt="License: GPL-3.0-or-later" src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue"></a>
</p>

<p align="center">
  <a href="#install"><b>Install</b></a> ·
  <a href="#what-it-fixes"><b>What it fixes</b></a> ·
  <a href="#recommended-settings-for-the-claw"><b>Settings</b></a> ·
  <a href="arc/"><b>Downloads</b></a> ·
  <a href="#credits-for-the-arc-work"><b>Credits</b></a>
</p>

> **Contains code from HeyListen by Sacrappy (https://github.com/Sacrappy/HeyListen), licensed under the GNU GPL version 3
> or later.** HeyListen is a fork of [Hookshot](https://github.com/NotRexed/Hookshot) by NotRexed. This fork is not
> affiliated with either project, nor with Nintendo or Intel.

This repository contains **no game code, keys, firmware, ROM or generated files**. The game is still built on your PC
from your own copy, exactly as upstream HeyListen does it. Only source code and pipeline lists are published here.

## Why this fork exists

HeyListen turns your own copy of *Ocarina of Time* (Switch 2) into a native PC game, and on NVIDIA it flies. Its
developers test on NVIDIA only and ask Intel and AMD players for reports, so here is the Intel report, with the fixes
attached.

I ([nitramvi](https://github.com/nitramvi)) play on an **MSI Claw 8 AI+**, a handheld with an Intel **Arc 140V**. On
it, HeyListen v0.4.4 ran fast, but the forest came out burnt white, half the scene was missing and the whole picture
flickered in about four frames out of ten. Not something you can play. After a few long nights of GPU dumps and screen
recordings on the Claw, the cause turned out to be two Intel-specific problems (details below). Fixed, it looks
like the console.

<p align="center">
  <img src="arc/img/before-after.svg" alt="Illustration: on the left the forest burnt white and half drawn (v0.4.4 on the Arc 140V); on the right the same scene with normal colours (this fork)" width="100%">
</p>

*En castellano:* este fork arregla HeyListen en las GPU Intel Arc integradas (probado en la MSI Claw 8 AI+). Sin él la
imagen sale quemada en blanco y parpadea; con él se ve como en la consola, sin parpadeo, y suma XeSS y FSR 4. Las
instrucciones están abajo, y para cualquier problema abrí un issue.

## What it fixes

<p align="center">
  <img src="arc/img/flicker.svg" alt="Frames that flicker: about 40% before, 0% with this fork. Pipeline states ready before you play: about 9,800 before, about 83,000 with this fork" width="100%">
</p>

The branch `arc` is HeyListen v0.4.4 plus these changes, in plain words:

- **The picture is whole again.** On Intel, the depth pre-pass drew with stale data, so the colour pass threw away the
  ground, the trees and the characters. Now every draw gets fresh data.
- **No more flicker.** On an integrated GPU, the GPU was reading the game's memory while the CPU was already writing the
  next frame. A mirror copy fixes it (`RX_VK_MIRROR=1`).
- **Intel XeSS and AMD FSR 4** as upscaler choices in the menu, next to the game's own and FSR 3.1.
- **Far fewer first-visit stutters**, with Longshot's community pipeline lists converted for HeyListen (about 83,000
  pipeline states instead of ~9,800) and pipeline libraries.

<details>
<summary><b>The technical version: each problem, its cause and the fix</b></summary>

| Problem on Intel Arc (v0.4.4) | Cause | Fix in this fork |
|---|---|---|
| Ground, sky, trees and characters half drawn or burnt white | The depth pre-pass drew with stale uniform data: `bind_descriptors` pushed only the changed words, and the snapshot copies Intel uses are shared between draws, so the pre-pass and the colour pass disagreed (`EQUAL` depth test) | Every uniform write re-pushed at every draw on Intel (`RX_VK_UB_REPUSH`, on by default on Intel) |
| The whole picture flickering (about 40% of frames) | On an integrated GPU without a mirror, the GPU reads the game's memory while the CPU is already writing the next frame | `RX_VK_MIRROR=1` in `hookshot_env.txt` (0% flicker in screen recordings). It costs about 6 ms of GPU time, which is real work: without it some full-screen passes read overwritten data and do less, so the extra fps were fake |
| Colours past the target format's range turned into white blooms | Values over the format's largest finite value | Colour outputs clamped per format (after Triforce-arc) |
| Driver fault inside `vkGetPipelineCacheData` ended the game | Intel's Windows driver | Guarded; the cache save fails safely |
| Only the game's own upscaler and FSR 3.1 usable | No XeSS; FSR 4 needed AMD's signed runtime | **Intel XeSS 2** (XMX) added as its own Upscaler choice, and **FSR 4** through a community Vulkan build |
| Shader and pipeline stutter in areas never visited | HeyListen ships ~9,800 pipeline states | Converter for Longshot's community lists (`engine/nx2/longshot_states.py`): about 83,000 states, plus pipeline libraries (`RX_VK_GPL=1`) |
| Hitches of 50-150 ms during play | The driver commits each new 128 MB image block at its first use, and a 2.5 GB texture budget kept retiring and remaking the same textures | Emptied blocks are kept and new ones prepared off the frame (`RX_VK_BLOCK_SPARE`); up to 3.5 GB of textures on a 32 GB PC while it has the RAM |

Also included: Intel translation parity with Eden and Lichii, Longshot's Intel fixes (out-of-range fetches read as 0,
boolean stop in the storage-buffer base search), native -1..1 depth through depth clip control, and an **L3+R3**
controller shortcut that marks the log and saves a screenshot (no keyboard needed on a handheld).

</details>

### Numbers on the MSI Claw 8 AI+

<p align="center">
  <img src="arc/img/upscalers.svg" alt="Frame rate by upscaler in Kokiri Forest: game's own 25.8 fps, Intel XeSS 24.6 fps, AMD FSR 4 21.7 fps, portable profile about 33 fps" width="100%">
</p>

Kokiri Forest, 3 minutes per run, frame generation off:

| | v0.4.4 | This fork |
|---|---|---|
| Picture | Burnt white, half-drawn | Like the console (docked) |
| Flicker | ~40% of frames | 0% |
| Game's own upscaler | — | 25.8 fps |
| Intel XeSS (Quality) | not available | 24.6 fps, looks as good as the original or better |
| AMD FSR 4 (community INT8 build) | not available | 21.7 fps |
| Portable profile (battery saving) | — | ~33 fps (softer, some jagged edges) |

Measured on battery, MSI Center at maximum performance. Frame generation is better left **off** below ~30 real fps:
it makes moving things shimmer. The pipeline list and pipeline libraries are **being tested now**; the table will be
updated with the stutter results.

Hitches after the first minute, ten minutes in Kokiri Forest, plugged in, game's own upscaler (one run each, 30 December 2026 and 1 January 2027; between them the
game's `romfs` folder was also excluded from the antivirus, whose scans made hitches of their own):

| | Before | Now |
|---|---|---|
| Frames of 50 ms or more | 721 | 10 |
| Frames of 80 ms or more | 34 | 4, none in the second half |
| Average | 28.0 fps | 29.8 fps |

The pauses while a save loads and when changing area are still there.

## Install

You need the official HeyListen Builder (it installs v0.4.4 and its build tools) and your own dump of the game, as in
the [upstream guide](docs/USER_GUIDE.md).

1. Install and build **HeyListen v0.4.4** once with the official Builder, so you have its tools folder:
   `%LOCALAPPDATA%\HeyListenBuilder\versions\v0.4.4\HookshotBuilder\tools`.
2. Download [`arc/heylisten-arc-v0.4.4.patch`](arc/heylisten-arc-v0.4.4.patch) (also in the
   [releases](https://github.com/nitramvi/HeyListen/releases)) and apply it in that tools folder: `git apply -p2 heylisten-arc-v0.4.4.patch`.
3. From that folder, build the game with FSR support:
   `python\python.exe -I nx2\make_game.py --update "C:\path\to\your\HeyListen" --fsr`
   (about 25 minutes on the Claw; keep it plugged in).
4. **Do not accept updates from the Builder**: it rebuilds upstream and drops every Arc fix. When upstream releases a
   new version, this fork merges it and publishes a new patch.
5. In the game folder's `hookshot_env.txt`, add:
   ```
   RX_VK_MIRROR=1
   RX_VK_GPL=1
   ```
6. Optional, for fewer first-visit stutters: put [`arc/hookshot_pipeline_states_shipped.bin.xz`](arc/hookshot_pipeline_states_shipped.bin.xz), unpacked,
   in the game folder, in place of the one there. The first start then prepares many more pipelines: it can take
   hours, once. Leave it plugged in and do not close the game halfway; later starts are fast. Updating the Intel
   driver clears its cache, and the preparation runs again.
7. Optional upscalers, files you get yourself and put in the game's `bin` folder:
   - **Intel XeSS**: `libxess.dll` from Intel's [XeSS SDK](https://github.com/intel/xess/releases).
   - **AMD FSR 4**: a community Vulkan build (fsr4-vk) named `amd_fidelityfx_loader_vk.dll`, or a folder given in
     `RX_VK_FSR_DIR`.

   Then pick them in the Insert menu → Graphics → Upscaler: game's own, FSR 3.1, FSR 4, XeSS or Off.

Never set `send_performance_stats` unless you want your stats sent to an outside server.

## Recommended settings for the Claw

| Profile | Upscaler | Output | Cap | Fog | Use |
|---|---|---|---|---|---|
| Maximum | Intel XeSS | 2048x1152 | 60 | on | MSI maximum performance |
| AI mode | Game's own | 2048x1152 | 60 | off | MSI AI mode |
| Battery saving | Game's own, portable profile | 1382x864 | 60 | off | When battery matters more than sharpness |

All profiles use VRR with V-Sync FIFO, frame pacing on, Render resolution Auto, textures High, sharpness 50, Lanczos,
fullscreen, frame generation off and the mirror on. A higher cap with frame generation on the Claw's battery made it
stutter (up to four made frames per real one).

## For other Intel Arc GPUs

Everything that is not Lunar Lake specific is turned on for every Intel GPU, so Arc A and B cards and Meteor Lake
should benefit too, but they are untested. Reports are welcome in the issues, with the GPU, driver and what you saw.

## Credits for the Arc work

- **[nitramvi](https://github.com/nitramvi)**: this fork, the testing on the MSI Claw 8 AI+ and every
  measurement and decision.
- Written with **Claude** (Anthropic), on top of the work below.
- **[HeyListen](https://github.com/Sacrappy/HeyListen)** by Sacrappy and its contributors; **[Hookshot](https://github.com/NotRexed/Hookshot)** by NotRexed and its contributors.
- **[Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot)** (MagicBeanDev; public mirror
  [andrewcsin/longshot](https://github.com/andrewcsin/longshot)): the Intel fixes ported here and the community
  pipeline lists, collected by its players.
- **Eden**, **Eglantine** and **Lichii**: the Intel translation behaviour this fork matches.
- **Intel XeSS SDK** headers (MIT, `engine/third_party/xess`).
- The banner, illustration and charts in [`arc/img/`](arc/img) are drawn for this fork (plain SVG, no game art).

**Sister project:** [Lichii-arc](https://github.com/nitramvi/Lichii-arc), the Lichii emulator tuned for Intel Arc, for the rest of the Switch and Switch 2 library.

Everything below is upstream HeyListen's README, unchanged.

---

<p align="center">
  <img src="engine/assets/heylisten.png" alt="HeyListen: a glowing blue fairy" width="160">
</p>

<h1 align="center">HeyListen</h1>

<p align="center">
  <b>A native Windows and Linux port of <i>The Legend of Zelda: Ocarina of Time</i> (Nintendo Switch 2),<br>
  built on your PC from your own copy of the game.</b>
</p>

<p align="center">
  <a href="https://github.com/Sacrappy/HeyListen/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/Sacrappy/HeyListen?label=release&color=3b82f6"></a>
  <a href="https://github.com/Sacrappy/HeyListen/releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/Sacrappy/HeyListen/total?color=3b82f6"></a>
  <a href="https://github.com/Sacrappy/HeyListen/actions/workflows/linux.yml"><img alt="Linux checks" src="https://github.com/Sacrappy/HeyListen/actions/workflows/linux.yml/badge.svg?branch=main"></a>
  <a href="https://discord.gg/34GV5hdC3Q"><img alt="Discord" src="https://img.shields.io/badge/discord-join-5865F2?logo=discord&logoColor=white"></a>
  <a href="LICENSE"><img alt="License: GPL-3.0-or-later" src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue"></a>
</p>

<p align="center">
  <a href="https://github.com/Sacrappy/HeyListen/releases/latest"><b>Download</b></a> ·
  <a href="docs/USER_GUIDE.md"><b>User guide</b></a> ·
  <a href="https://github.com/Sacrappy/HeyListen/issues"><b>Report a problem</b></a> ·
  <a href="CONTRIBUTING.md"><b>Contributing</b></a> ·
  <a href="https://discord.gg/34GV5hdC3Q"><b>Discord</b></a>
</p>

<p align="center">
  <a href="https://recomplauncher.com/game/heylisten"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>
</p>

HeyListen statically recompiles **your own** copy of the game (title `0400486024DEC000`) into a native program with a
Vulkan back end: no emulator. It is a performance-focused fork of [Hookshot](https://github.com/NotRexed/Hookshot) by
NotRexed.

This repository contains **no game code, keys, ROM or generated files**. Everything derived from the game is built
locally from the user's own copy. HeyListen is not affiliated with or endorsed by Nintendo.

> **Have an AMD or Intel GPU, a Steam Deck or a Linux PC?** Our test machines are NVIDIA only: your reports are the
> most useful thing you can send. See [CONTRIBUTING.md](CONTRIBUTING.md).

- [How to use](#how-to-use)
- [Performance](#performance)
- [HeyListen compared with Hookshot](#heylisten-compared-with-hookshot)
- [Repository layout](#repository-layout)
- [Contributing](#contributing)
- [Credits](#credits)
- [License](#license)

## How to use

Full guide: [docs/USER_GUIDE.md](docs/USER_GUIDE.md).

**You need**
- Windows 10 or 11 (64-bit), or Linux (an AppImage since v0.3.2, new and little tested: [the guide's Linux section](docs/USER_GUIDE.md#linux)); a CPU with AVX2, 16 GB of RAM or more.
- A GPU with Vulkan 1.3 and mesh shaders; 12 GB of VRAM recommended. Tested on NVIDIA RTX (Windows); on Linux a contributor plays on an AMD Radeon RX 9070 XT (Mesa's RADV driver), natively, with no Wine or Proton. AMD on Windows and Intel are untested.
- About 60 GB free while building and a connection for the first download (about 500 MB).
- Your own game, dumped from your Switch 2 as a `.nup` (program `0400486024DEC000`, update v131072, build `e0f3ccfa`). HeyListen does not help with dumping and never asks for keys or firmware.

**Steps**
1. Download `HeyListenBuilder.exe` from the [latest release](https://github.com/Sacrappy/HeyListen/releases/latest) and run it. It fetches its tools (each checked by SHA-256) into `%LOCALAPPDATA%\HeyListenBuilder`.
2. Pick your `.nup` (browse or drop it on the window), choose the game language and an install folder (default `%USERPROFILE%\Games\HeyListen`), then press **Build the game**.
3. Wait for the build (about 10 to 45 minutes) and the first shader preparation (a few minutes). Later starts are quick, and updates rebuild only what changed.
4. Press **Play**, or use the *HeyListen* shortcut. **Insert** opens the in-game menu (graphics, controls, frame rate limit, cheats); **F10** shows the FPS overlay. Frame generation is off by default.

Saves live in `user\save\` inside the game folder (started from RecompLauncher: in its `recompdata\save` folder). The builder can also **import and export Ocarina of Time saves** from and to Lichii, Eden and its forks, NX2navi, or any folder, with a backup first.

Problems: [issues](https://github.com/Sacrappy/HeyListen/issues) (include your GPU, driver and log; never attach game files, keys or saves). For a symptom a maintainer may name a switch for, [docs/SWITCHES.md](docs/SWITCHES.md) lists every environment switch (`hookshot_env.txt` beside `image.bin`) and what it fixes.

## Performance

**v0.4.0 against the other Ocarina of Time ports** (2026-11-16): in-game frame rate only, 2560x1440, 3D scene at
100 %, no upscaler, no frame generation, uncapped, Link idle in each zone loaded from the same saves; PresentMon over
the 40 s after each build's "in play" marker, without its first 3 s; the mean of two runs per zone.

| Machine | Zones | NX2navi 0.11.0-rc4 | Longshot v3.0.0-rc.4 | **HeyListen v0.4.0** |
|---|---:|---:|---:|---:|
| i5-10400F, RTX 3050 8 GB | 17 | 29.7 fps (1% low 22.6) | 35.6 fps (28.1) | **40.8 fps** (24.4) |
| Ryzen 7 7800X3D, RTX 5070 12 GB | 13 | 68.0 fps (35.5) | 86.0 fps (51.4) | **96.2 fps** (43.6) |

- HeyListen has the highest average frame rate in 14 of 17 zones on the RTX 3050 and 10 of 13 on the RTX 5070
  (+15 % and +12 % over Longshot on average, +37 % and +41 % over NX2navi).
- Its 1% lows are still below Longshot's: some frames in steady play take 100-350 ms. That is the next work item.
- Per zone, the method and every caveat (present modes, a main-PC series run while the PC was in use, NVIDIA's shader
  cache at its 1 GB default there): [docs/benchmarks/2026-11-16-v0.4.0-zones.md](docs/benchmarks/2026-11-16-v0.4.0-zones.md).

## HeyListen compared with Hookshot

HeyListen's `engine/` is Hookshot's source imported with its history and kept in sync by subtree merges (last synced to Hookshot v2.0.13, commit `a2e6505`). Against Hookshot's current `main`, HeyListen is **317 commits ahead** (229 of them non-merge) and 643 behind: the newest Hookshot work is on the `sync/hookshot-12` branch and is not merged, because it measured about 29% slower on the same scenes with HeyListen's changes.

**What HeyListen adds**

*Frame rate*
- Parallel Vulkan command recording by default, with the held flush overlapping the game's next frame (+1.9 to +3.8 fps in the three scenes).
- Engine copies cut: write-backs 67.5 to 13.9 MB a frame, mirror syncs as one compute scatter-copy (GPU copies 2.19 to 0.81 ms), the capture copy with streaming stores (+2.4 to +3.3 fps), a wider hazard scan, pre-copy at the end-of-frame wait, barrier trust and parallel de-duplication.
- Game speed correct at 60 to 360 fps (it ran 12% too fast at 120).
- Floating-point code lifted as real SIMD instead of lane by lane, with slow paths cut and an optimization profile recorded on the game's hot code (`profile/`); results are bit-identical.
- Castle Town move and turn drops fixed (31-43 to 51-57 fps at the time).
- Slow-link mode, chosen from the GPU's PCIe link (NVIDIA's NVML; on Linux, for any card, the narrowest link from the card up to the CPU in sysfs): late-page deferral, a capture that also hashes pages, and chunk-diff mirror syncs (+18-21% on PCIe x4 cards).

*Smoothness and memory*
- Fewer stutters: pipelines used once are recorded and precompiled at the next start, a texture descriptor cache, batched ASTC transcodes with a system-RAM BC cache.
- VRAM: a VRAM breakdown in the log, texture budget read from the driver, big images in their own memory, idle mirrors freed (peak about 88% to 81-87%), ASTC textures kept as BC1/BC7 (decoded textures 3.0 to 1.1 GB).
- About 2 GB less RAM (compute pipelines built on first use) and a faster shader start-up.
- Castle Town ground fixed while walking (no more flat mint, white or teal ground), and the teal-ground regression after evictions fixed.

*Picture*
- Native HDR (HDR10), the **HDR tone mapper** row: with HDR on Native, **PsychoV35**, [RenoDX](https://github.com/clshortfuse/renodx)'s
  zelda-oot-oz tone mapper (highlights rolled off into the display's peak, colours kept), with its grading rows, the game's scene
  in 16-bit floats (no banding in the sky and the dark), every Upscaler (DLSS and DLAA, FSR 3.1, FSR 4, the game's own, Off) and
  frame generation at 10 bits, an HDR contrast row, and **DLAA before the bloom** (Graphics tab). Ported by Duck912 (PR #101) from
  Hookshot and Longshot; it replaces the HDR row's earlier fourth value, "Native + our tone mapper" (an options file that had it
  loads as Native with PsychoV35).

*Frame generation*
- **Base frame rate limit** (Graphics tab, off by default; `base_frame_rate_limit` in the options file): caps the game's own frame rate before frame generation, so every generator is fed an even rate and the shown rate is that times the multiplier (base 60 at 2x: 120; base 48 at 3x: 144); with frame generation Off it is the Frame rate limit itself.
- **AMD FSR 4 frame generation**, a fourth choice of **Frame generation by** (2x, through AMD's own runtime, offered only on a Radeon RX 9000 where AMD's runtime says it runs; **not tested on real hardware yet**; `RX_VK_FSR4_FG`; the Builder's AMD FSR 4 tick fetches AMD's frame generation file with the other two); anything it refuses is made by the renderer's own or FSR 3.1.

*Tooling and packaging*
- **HeyListen Builder**: its own releases, updates and work folder, so it never touches a Hookshot install; **emulator save import and export** with backup.
- Game executable `HeyListen.exe`, an original icon (a blue fairy orb), and a Discord status that shows "Playing HeyListen".
- **Output device** row (Gameplay tab, like Microphone): the sound's device chosen in the menu, by name, applied at once; Default follows Windows, a device unplugged while playing falls back to Default.
- Overlay: frame rate limit row and FPS counter (F10); 3D scene size from the Resolution row.
- Measurement tools: a bench harness (`tools/bench/`), frame job tracing and critical-path tools, GPU segment timestamps, a hot-function map and a hash-gated native-replacement framework.
- A large set of measured performance switches (off by default unless adopted), each with its ticket and benchmark in `docs/tickets/` and `docs/benchmarks/`, plus static analyses of the remaining frame time in `docs/research/`.
- Engine tests brought up to date with current code.
- Linux: the engine builds again (the Win32 calls it gained since Hookshot, GCC fixes), and a Linux workflow (`.github/workflows/linux.yml`) runs the game-free checks on Ubuntu 24.04 and makes the AppImage on Ubuntu 22.04 for every pull request. Built from a 1.1.1 dump and played on Linux (CachyOS, Ryzen 5 5500X3D, Radeon RX 9070 XT with RADV): sound, an Xbox controller and the opening village work; a thread the engine lowers on Windows (OptimizeChangeBank) is now lowered on Linux too.

## Repository layout

- `engine/`: the Hookshot-derived recompiler, host layer and Vulkan back end, with HeyListen's changes
- `docs/`: user guide, ADRs, benchmarks, ticket and sprint specs, research
- `tools/`: bench, release and orchestration scripts
- `profile/`: the optimization profile for the lifted code
- `references/`: manifest of the comparison repos and builds (kept in place, not committed)
- `.github/workflows/`: the Linux checks and AppImage (`linux.yml`); `engine/.github/workflows` are Hookshot's and do not run here

Maintainers: `tools/release/make_release.ps1 -Tag vX.Y.Z` makes the release assets (see the script's header); the icon is `engine/assets/heylisten.svg` (original art, drawn by `tools/release/make_icon.py`).

Syncing with upstream:

```
git remote add upstream-hookshot https://github.com/NotRexed/Hookshot.git   # once
git fetch upstream-hookshot
git subtree pull --prefix=engine upstream-hookshot main
```

## Contributing

Bug reports, crash reports, feature ideas and tests on other hardware help the most, above all from **AMD and Intel
GPUs, the Steam Deck and Linux**: [open an issue](https://github.com/Sacrappy/HeyListen/issues/new) with your GPU,
driver and `hookshot_log.txt` (never game files, keys or saves). Fixes are welcome as pull requests.
[CONTRIBUTING.md](CONTRIBUTING.md) has how to report, build, test and send a change.

## Credits

HeyListen is **made by Sacrappy**, with contributions from:

- **[Mooseca](https://github.com/Mooseca)**: Linux (the engine builds again, the CI job, the game tested on a Radeon RX 9070 XT, what the players' guide says about it), the shaders prepared again when the program cache lost them, the checks that build and run again, the title movie's judder (no virtual core held while a picture decodes), the Full overlay's GPU numbers on Linux with AMD cards, RADV's readback wait limited to the light meter (+26% on an RX 9070 XT), the Linux diagnostics (#26), the update offered only for a newer release (#29), Mesa's submit thread on RADV (+10 fps on an RX 9070 XT, #32), the opening movie kept whole above 60 fps (#28, after Hookshot), the replay's per-draw costs (#38, #39, #40, #41), the recordings' copy lock (#42), the game's systems kept at their speed above a 60 cap (#46), no virtual core held while a thread sleeps on a host lock (#56), the Vulkan back end built with a play profile (#54), the upload budget counted per looking-up thread (#58), Linux's short sleeps and sound reopening (#43, #44), storage buffers at the driver's alignment (#45), older game folders starting again (#48, after Hookshot) three Vulkan usage errors the validation layer found (#64), and huge pages asked for on Linux's guest memory window (`HOS_GUEST_HUGE`, off by default: 4 to 5 times fewer page faults on RADV, #148).
- **[azy2](https://github.com/azy2)**: Linux measurements with patches (issues 133 to 136): the capture buffers read with streaming loads where the driver gives only write-combined memory, the texture shadow's copies out of them no longer stalling the replay for 20 to 75 ms (issue 135, `RX_VK_CAP_READ_STREAM`).
- **[Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot)** (MagicBeanDev), a sibling fork of Hookshot whose fixes HeyListen takes: Amateurwizrd (the window filter that averages a larger picture, #307), Yeetbot90 (a slow movie's pictures and Intel's Windows compile fault, #252; weak Intel laptops, #404), Guep (Intel integrated GPUs' uniform updates and pipeline cache, #189 and #190), nyannoying (Arc B-series device loss in Kokiri Forest, #444; a submit's capture missing pages marked again, #1083), Zelda Ootr (Steam Deck Game Mode starts that recompiled every pipeline, #900; read-backs after a timeout, #553 and #554; guest pages under an import, #468 and #469; unrolled software matrix multiplies, #1086, with sheep's matrix code), mooki (the import table scan, #431; shader programs over 1 MiB, #427; samplers past the driver's limit, #442), Yeetbot90 (ASTC decoded on the CPU for AMD's desktop-CPU graphics, #489) and SadTransGirl (per-frame render targets reused, #994).
- **[Hookshot](https://github.com/NotRexed/Hookshot)'s pull requests** taken for performance (batch 1): Joey Magnus (four pages kept for the replay's reads), valonso, with djs5008 (32 submitted pages a thread, a captured page's words read from the capture), Douglas F (MMajor87) (write-backs of large GPU-written bindings skipped), DUDUYG (the log written in batches, the pipeline cache written only when it changed), NotRexed (passes ordered by the game's barriers, the capture's pool list spread over its buckets, a freed region's discard giving its virtual core up, the core-wait escape), Mooki / Michael Schienbein (the virtual-core escape fixes, #1929, #2301, #2302 and #2387), Hugo Claria (texture spans aged once a present) and lucasmazzoni45-del (six background workers from 16 hardware threads).
- **Hookshot fixes** taken after batch 1: NotRexed, with pixl27 (a pipeline drawn only with the program object it was built from, a cause of the device lost near water; Hookshot 65e2cb91, built on pixl27's 8b1e96ad; nyakuoff's A/B on an RX 7800 XT, #65); NotRexed (the textures leave commit free near Windows' limit, Hookshot #2972; windowed mode's inverted clip rects and unbounded menu scale, 2d2ac370); hckrman101 (a full model heap's allocations tried in its parents, Hookshot 1b695334); mooki, with GPT-6 Astra (the Scarecrow's Song recorded and played at its own pace above 60 fps: it no longer stops on its first note, Hookshot 2d8044fb, #2906, #2828); CraftyCorvid (the battle music stops after a fight above 60 fps, and the music manager's clock keeps real time, Hookshot bf802502); PirateKingIsh (Gohma reaches her ceiling position above 60 fps, Hookshot 93a8bff3); pixl27 (two volume-box draws left out: the GPU hang in water on RTX 50 cards and Link white in water, 5aabdfd7; the no-mesh fallback's task programs read the push constant payload address by member index, 87c3c315, #67; a draw past its pipeline left out only where the next frame redraws the target, 41f37acf, #53; block-compressed textures uploaded even where render targets used their storage, b25492c8; the captures' wait for late pages follows the GPU: the cap is four times a running estimate of the waits, at most 250 ms, so a slower card's exposure is not cut short and the picture no longer flashes white, Hookshot 54530a0d, #81 and #34; RX_VK_CAPTURE_WAIT_ADAPT=0 keeps the fixed cap).
- **Longshot fixes** taken since 0.4.2: notquiteog (frame generation takes the multiplier its sets were made for, 1bf4284a), Arkex-ai (texel buffer views tied to the buffer they were made on, a23587f5), the renderer's allocations waiting at the commit limit (#1291); mooki (the Scarecrow's Song above 60 fps, 08771847, #87 and #294); mooki, with the reporters of Hookshot #1117 (the textures and samplers the game registers before the renderer starts are read from the host's copies: at some Windows heap addresses they came through all zero, so Castle Town and Hyrule Castle had no direct sunlight and the halos were blocks, 696d85b0, #80); mooki (a finalized render target goes once the game has written over its storage: the terrain's small tiles were kept for good, ~200 render-target images an hour, 93bc8a7f, Longshot #1443 and #1462, HeyListen #30); dukenheimer (the renderer gives memory back under Linux memory pressure: `/proc/meminfo`'s reserves hold an integrated GPU's texture budget, the spare captures and idle imports are given back, f1b17d59, Longshot #223, issue 88); Tomiss (the driver's compiles run as many at once as the memory holds, with its spilling rate lowered on Mesa's Intel driver, c392df3a, Longshot #426, the start-up pipeline build here too, issue 88), with ThomasMontano and HumanBean; CraftyCorvid (the battle music above 60 fps, eb5ba6e2, #1224; Epona jumps fences above 60 fps, 8e8a06db, #1434; the Shadow Temple's barge carries Link and the enemies above 100 fps, 4f755527, #1528; Link pulls himself up a ledge at the speed of 60 fps above 60 fps, d30b9479, #1740; the ocarina's song notes show one at a time with the melody above 60 fps, 10010630, #1471; NPC speech bubbles stay over their speaker at every picture shape: the anchor the game computes is divided by the HUD projection's scales, a site of the lift in `nx2/oot_wide.py`, Hookshot 89c37d27, Longshot babce856); PirateKingIsh (Gohma above 60 fps, 3ab8cae6, #1098); llun (the HUD laid out for every screen shape at its 16:9 size, anchored to the screen's edges, 53f96d78, #95) and Jeff Aigner (the Graphics HUD layout row, the HUD at the screen's edges or in the middle 16:9, 31f8d8be, #1152, with 172598b8's text box fix; the water's ripples step every frame above 60 fps instead of jumping, 01d0263d, #1498; the translator's stamp hashes a C or C++ file's tokens, so a comment, blank-line or spacing edit no longer makes every player prepare the shaders again, aec1cb81, #1689); HumanBean (the Voice Language saved in option.sav is applied after a restart, c51d4c93, #94); SadTransGirl (the game's yields give up the virtual core only, not the processor, d10b62b3, #1663); dyst (lifted stores mark only pages the GPU can read, by a page bitmap, 35a4a9fc, #1617); HumanBean (the shader caches' stamp leaves vk_api.h out, 26a2eab0, #370); cuecuemoar (the frozen Zoras under the ice of adult Zora's Domain stand still above 60 fps, 6aa5d653, #1444; a game folder at a long path: a voice file's path of 260 characters or more was refused, and under the extended-length prefix the doubled separator in "Voice/Resource//Stream" is no valid name, so the cutscenes' voices were silent; b34daaee, Longshot #1298, Hookshot #2955, #82), on NotRexed's long paths in the file layer (#1468) and monsterlag's UTF-8 check of its conversions (#1592). Taken for 0.4.4 (AMD and GPUs without mesh shaders): jcabarca (the 32-lane subgroup pin only where the workgroup fits maxComputeWorkgroupSubgroups, Longshot c4e8e2ea, #1556; quads with 8-bit indices drawn on GPUs without index_uint8, Longshot f121b9e9), futondestroyer (mesh-only draws take the compute fallback on Windows RDNA 2, Longshot 3228cb5f, #1650, #1239), Guep (no EQUAL depth margin for draws that blend: Death Mountain Trail's khaki veil on Intel, Longshot d9e40483, #1631), pixl27 (RX_VK_LOG_FALLBACK=1, the mesh fallback's draws asked and run, Hookshot 9f8d336d), SadTransGirl (the vegetation's indirect mesh draws keep their passes: their arguments converted at the game's barriers, `RX_VK_MESH_CONV`, Longshot 9027e7374, #1846), SadTransGirl (retired capture buffers destroyed on a thread of their own, `RX_VK_CAP_FREE_ASYNC`, Longshot 8f462db52, #1848), SadTransGirl (frame generation's images let go after 120 presents with it off, the recording streams starting at 1 MB and the descriptor pools at half their size, Longshot 382a3d675, #1158), GrimVisage (ASTC levels of 1024 or less re-encode to BC eight layers a run, through a small scratch, `RX_VK_BC_SMALL_LAYERS=8`: off by default here, upstream warned of grid lines on RX 6600-class GPUs, Longshot 65488813f, #1843), Jer9 (large GPU ASTC uploads in bounded submissions, `RX_VK_ASTC_CHUNK_MPX`, against `VK_ERROR_DEVICE_LOST` at Windows' 2 s limit on integrated AMD GPUs; here only while the replay is not parallel, Longshot d12ddf69b, #1833), SadTransGirl (FSR 3.1 frame generation's images let go when another one makes the frames, Longshot 70d22cf1f, #1869), SadTransGirl (Castle Town's market: the neighbouring map the game preloads is held while its choice only flickers as Link turns, `HOS_OCB_HOLD_MS`, Longshot c88f70440, #1814); SadTransGirl again (below 60 fps at the default 60 cap the game's whole-frame counters keep their fractions: the time of day, the water's ripples and the Scarecrow's Song no longer fall behind, `HOS_FRAME_CARRY`, Longshot 2ae9bffcf, #1828), HumanBean (Longshot #1553, 7daafa7a: events and virtual-core yields without locks when nobody waits, recording log lines and large decodes that give the guest core up, the capture's ranges and buffers kept, the ASTC decoder bounded, the GPU write history bounded; ported by hand with a switch each, listed in engine/docs/development.md); SadTransGirl (a CPU read or write of texels gives the thread's virtual core up while it waits for the GPU, no ~1 s freeze at area changes: its switch `HOS_TEXELS_KEEP_CORE`, Longshot 1780fbe0c, #1827, the give-up itself came earlier with Mooseca's change). Taken in the batch of 26 November 2026: HumanBean (XInput read on a thread of its own, so a keyboard-and-mouse player no longer hitches once a second asking four empty pad slots, Longshot c5e1421d2, #2124); Veix (a handle table, the light table's 64 shadow-map handles, bound only up to the game's own count of records, so the leftovers' slots are no longer uploaded again by the gigabyte after the pause menu, `RX_VK_HANDLE_TABLE_COUNT`, Longshot b9bd74a25, #2258); d4nkn3ss, with HumanBean's review (a thread's stack page refused at the commit limit waits for commit and the thread goes on, instead of a 0xc00000fd crash, Longshot 96caf2f23, #1885); nachochee3e (a mesh shader's vector global load across the reserved register range mapped, no pink and green flashing on Zora's Domain's rocks, Longshot 0e32bc100, #2179); tiktiki (no EQUAL depth margin on Intel Battlemage, Longshot 03a6e8d0e, #1801) and twisted89 (none on Lunar Lake either, so the foliage is cut out again, Longshot 641030ed9, #2299); HumanBean again (past the driver's VRAM allowance the textures' floor gives way, Longshot 8941d01b4, #2082); mage_92 (the VRAM mirrors go to the pools the GPU binds most, so a small card's PCIe reads fall, `RX_VK_MIRROR_HEAT`, Longshot 4b1bf9ff4, #1141).
- **Hookshot fixes** taken for the white flashes (#93, #81, #34): pixl27 (the exposure meter's sums cleared on the GPU before the programs that add to them and its zero reads given the last result again, `RX_VK_METER_ZERO` and `RX_VK_METER_HOLD`, Hookshot 53eb0441; only that part of the commit, not its fast sync); bubblesnout (AMD integrated GPUs: each present waits for its frame's GPU work, Hookshot 737a0975, ROG Xbox Ally X).
- **[ProjectReLink](https://github.com/pixl27/ProjectReLink) and Longshot ports** (GPL-3.0-or-later; hand-ported, each behind a switch): NotRexed (a big all-zero texture storage cleared on the GPU instead of unswizzled, the 12288 x 12288 shadow map's 73 ms at a scene change, Longshot 4d68bc83, #2175, `RX_VK_ZERO_UPLOAD`), with pixl27 (the same in ProjectReLink); dyst (images destroyed on a thread of their own, Longshot afc4d1ad, #792), with pixl27 (ProjectReLink: the views, buffers and memory of a dead texture on that thread too, at most 24 dead textures destroyed a present, `RX_VK_REAP`, `RX_VK_DESTROY_PER_FRAME`); pixl27 (background threads take a virtual core only while fewer than the physical cores the game has are held, `HOS_BG_CAP`; the PCIe link measured at start with 32 MB copies each way, `RX_VK_LINK_PROBE`; ProjectReLink 34efe84); pixl27 (the write-back put off to the frame's end where the link from VRAM is slow: the whole pages of a big written run that nothing reads back are only noted and written back a thirtieth a frame, with the CPU's writes and reads sending a page back at once, and the guard that counts the reads and writes of a page put off, `RX_VK_WB_LAZY`, `RX_VK_WB_GUARD`; ProjectReLink 34efe84, ported by hand: here also where the CPU first reads such a page); pixl27 again, for the translator (lift-time options, off by default: the hot functions' floating point on the host's own instructions, the host's flush-to-zero following the game's, `A64_NATIVE_FP` and `HOS_FPCR_SYNC`; the single-precision sums and products the fast paths give up on computed without the software body, `A64_FPX_EASY`; the vector registers as locals, `A64_LOCAL_VREGS`; ProjectReLink 34efe84, ported for 0.5); neotoxic (the small cards' VRAM port: the layered render targets' layers go at seven eighths and the stale aliases go, each recording's first stream starts at 512 KB, the game's own wide BC textures drop their top levels where decoded ASTC does, small unswizzles go the CPU's way when the pool is not imported, and the all-zero check skips the pages nothing touched, and the ASTC blocks' kinds - which blocks are opaque or gray, read from their endpoints and kept between runs, gray textures kept as BC5 - come from the same change, Longshot de091ae29, Longshot #3259, issues 124 and 118).
- **Longshot lifter ports** (the translator's code, each behind a lift-time switch, ported by hand for 0.5): dyst (a subtraction's V flag as N xor one signed compare, so the game's signed compares fold to one host compare, `A64_SUB_V`, Longshot 4fc9eb65, #1871); Veix (TBL and EXT as one SSSE3 instruction, 128-bit vector loads and DUP by element as single vector instructions, `A64_VBYTES` and `A64_VMOVES`, from Longshot #1576); snaildev99 (SSE fast paths for the lane-by-lane float forms: FDIV, FMAX / FMIN, FCVT S to D and D to S and the forms the kit and the FP blocks leave, `A64_VECFP`, Longshot 89c3d21e, #1782); snaildev99 again (NaN, infinite operands and exact-zero multiply-adds kept off the software float bodies, `A64_FPXKEEP`, Longshot 9dd41326, #1905); Veix again (a function's six most used guest registers and the four flags as C locals, written back to the context only where something else reads them: `A64_LOCAL_REGS`, `A64_LOCAL_FLAGS`, with the lift's dead-flag pass answered at once for a function that writes none, Longshot deb08f36, #1576; the functions HeyListen's text edits and native gates read keep the context; Longshot's list of the functions a play session ran is not shipped).
- **Longshot frame generation HUD ports** (hand-ported by behaviour, each behind a switch, off by default; notes in `docs/research/hud1-hudless-framegen.md`): HumanBean (the picture copied right after the gameplay upscale, before the game draws its HUD into it, for AMD FSR 3.1 frame generation: `RX_VK_FSR_FG_HUDLESS`, Longshot 597c5a4e0, #1464; FSR 3.1 interpolating that HUD-less picture and laying the presented frame over the made one, 310e7c9df, #1487; the picture's linear light encoded as the frame is under the HUD, so the made frames move again, d664e3428, #1538), Jordan (the HUD laid over each made frame by how see-through it is, fitted per pixel from two frames' pictures, so its glows and faint icons show the made frame's own background: `RX_VK_FSR_FG_HUD_LAYER`, Longshot ad9fa48e0, #1755), futondestroyer (that copy also at 100% render resolution, where the gameplay pass writes the scene's own size, Longshot ed96031ac, #1691).
- **[Squadala!](https://github.com/daurosk/oot-remake-multiplayer)** (daurosk and contributors, GPL-3.0): its public documentation told how the game itself moves an actor that has a physics body (the place and rotation written, then the actor's set-matrix call): the experimental local co-op moves the other player's Link that way. None of its code is used.
- **Grass distance** (the Graphics row, ported from Longshot with its authors' copyright lines in `engine/gpu/vk/grass_distance.h`; the game's own reach by default, picture identical): winterelfeas (how far the short decorative blades reach, by changing words of three programs' scene buffer in the copy the GPU reads, Longshot #1382) and erlo68 (the note that leaves the large-scale simulated turf to its own page, Longshot #2093). HeyListen's row also goes below the game's reach (3/4, 1/2, 1/4) for small cards, and applies at once.
- **Sprint with L3** (hand-ported by behaviour, off by default): llun (Longshot #1929, Sprint as the game's own post-roll run, and the stance and camera patch), kendowashere (Longshot #2038, Sprint sets the game's dash input in Link's flags instead of holding A) and thegrandao (Longshot #196, the first Sprint).
- **Button prompts, the keyboard's face**: J, with Needicla (the Keyboard face: the key or mouse button each action is bound to, in the game's texts, hints and menus, and Auto picking it with no controller, Hookshot b2456c66, #2435); jarynclouatre (the movement keys shown as they are bound, Longshot 343078fc and Hookshot 36cd85d2, #529). The Button prompts row and the bindings now show **while the game runs, no restart**: Gabriel Moisan Matte (Longshot #2366, 786b5b03: the ocarina's notes, the Talk ring's letters and the System page's controller written in place in the game's texture pool, the Talk ring's places and the ocarina hint's spacing where the game keeps its layouts, the icons in texts redrawn through codes of their own, found through hooks at the head of the text pane's lifted functions), hand-ported by Claude Sonnet 5.5 for HeyListen with a gamepad-and-keyboard **Auto** of its own (the device that gave input last, with a hysteresis; the keyboard face's ocarina notes are the keys' too, no longer the Switch's). Changes of the row ask for a restart only where a mod's files replace the game's (the row's help says so). The row's id lives in `gpu/vk/vk_opt_ids.h` and the menu is told what is live through the option channel, so `gpu/vk/vk_api.h` (a shader stamp file) is not touched: no program is translated again for it. NotRexed's Hookshot fix for the hint bars (3079ab04, #2756) is taken by behaviour: the menu's hint bars read the face every frame.
- **Hookshot fixes** taken for 0.4.3 (the shader stamp group, which makes every player's programs again once): jarynclouatre (a size query takes the array type its handle is sampled with, 29e2bfff; a draw runs its own queued translation, 8bac8aa6); klimovich008 (texture handles read from the stage constant banks, 46548702); hckrman101 (cached descriptor counts and the formats of noted pipelines, 59f9284e; F2I.S32 and I2F.U32.RZ conversions and the LDSM address copy, ported from Fritchii, 53bc3d4c); Joey Magnus (a program ends at its closing self-branch, 7e1db372; R2UR's source is one register, 597edcb3; an immediate's low byte is not a scratch register, d0f35116; ISBERD.O, 67c048e0; STG and LDG [URn+imm] with the ordering bits, 923a334d and 692a1c0f; TLD.MS lowered to TLDS 2D.LZ.MS, 20dd78bb); Miguel Luna (a subgroup barrier between a warp's shared memory store and its next load, dd2369ee); Kolkka (the mesh index map in whole 32-primitive blocks, f9286c45); yassine milal (8/16-bit global stores written directly, 358e7c3f); mooki (image, image-buffer and texture-buffer arrays are arrays in the SPIR-V, 656b7390); pmwork-personal (NVIDIA DLSS Frame Generation's multiplier stops at its runtime's most + 1, 6x on an RTX 50 and 2x on an RTX 40, where past it the built-in generator made every frame, Hookshot ec76f696, #1486); pmwork-personal, with nullifyshot (DLSS Frame Generation's runtime, nvngx_dlssg.dll, beside DLSS's in the game's ngx folder; without it NGX takes the driver's own, which on an RTX 5080 answered one made frame at most and refused every set at 2x, 0xbad00005; the start line here says the version of the file it found, Hookshot 55b976c0, #2598); pixl27 (emptied memory blocks given back to the driver on a thread of their own instead of the render thread's, Hookshot 8cb5a334; the sync-object table keeping a live byte beside each key so its rehash no longer reads every object under the lock, Hookshot f0fab2a1; the retired pools nothing needs any more set aside instead of walked at every submission, Hookshot 20352f9c; #30, #71; an RX_VK_GPU_* or RX_VK_GPL line in hookshot_env.txt no longer prepares every shader again: the program cache's stamp takes RX_VK_GP_TEST alone, Hookshot 79739445; a cached program's first read goes to the background workers instead of the draw that needs it, `RX_VK_ASYNC_LOAD=0` for the old way, Hookshot 53c8fa5a).
- **Crash and robustness fixes** taken for 0.4.3: pixl27 (a driver fault while the game's shader is read becomes a failed shader, a saved .spv and one message, Hookshot b9b48dfd); jcabarca (every replay command buffer ends with a memory barrier into the host's reads, Longshot 905e36a9); Chad- (an AMD pipeline the driver's compiler rejects is built again with its optimizer off: the Market's and Kakariko's dogs, Hookshot f1eb23c9); jcabarca (vertex divisors only when the device has vertexAttributeInstanceRateDivisor, and at most maxVertexAttribDivisor, Longshot 89447c39 and b46d7732); jcabarca (a host pointer import takes its memory type from its own pointer and the buffer's requirements, Longshot a48592e3 and 26dd54fc); NotRexed (the precompile's stall rule fires whether or not every pipeline was handed out: the start-up hang on an RX 6600 / 6600 XT, Hookshot 4ae22a7a); jcabarca (RGB textures widened to RGBA get their own format's alpha one, Longshot e37e4205); jcabarca (a sparse BC image is made with the usage its residency was checked for, Longshot 8e62ff1f).
- **Frame pacing at a frame rate limit** (`HL_PRESENT_PACE=4`, off by default): the slot line is the pacing of MacNativeGames (nvn_pace.h) and of Rekarina, written again here: a frame's slot given when it is handed over, the phase kept after a small lateness, the game's time step following the frames as they are shown.
- **Crash fixes** taken after 0.4.3: NotRexed, from a finding of Rekarina (an invalid resource handle takes the resource lookup's own null path instead of reading guest address 0x150, Hookshot f4cf40ab8, issue 114).
- **Hookshot and Longshot fixes** taken in the batch of 27 November 2026: Robin (the audio output comes back after its device goes away: a waveOut call failing with no driver, invalid handle or bad device id reopens the default, a closed service is retried every second, and the output follows Windows' default when it changes, while the Output device row's chosen device gives way to the default as before; Hookshot 4a0bf35f, #2190); Erfboom, with erfboom and hckrman101 (a capture's wait for a write-back stamped with a recording's own value waits on the recordings' timeline, where that recording signals, instead of running out its 250 ms behind an older submission stopped at an event wait: `RX_VK_REC_WAIT`, Hookshot 88c304d06, #2458, ported by hand); juliotec (the mesh draws' indirect argument ranges kept from overlapping, with `RX_VK_MESH_ARGS` on: the ring's entries are taken modulo one fixed half of it, Hookshot f6c0f5b8, #2719).
- **Mesh shaders on AMD RDNA 2** (the compute path, taken from Hookshot and Longshot): Robin (the mesh fallback's slots, records, clears, outputs and pipelines built on a worker), Dewey Harry D. bartolo (RADV's mesh shaders off by default on Linux, #51, with hckrman101, Longshot #2881), Mesquita (task and mesh draws through the fallback on RDNA 2 on Windows, #57).
- **Hookshot fixes** taken for 0.4.4 (crash, device loss, input and audio; each with its check): Saul Ojeda (the device fault info read on a device lost with neither NVIDIA checkpoints nor buffer markers, Hookshot ee64a963, #2117; the waveOut ring dropping its oldest queued buffer instead of failing near full on Linux, #2115); jarynclouatre (a driver fault caught by the Windows pipeline guards logged, ac7d4a74; a GPU buffer write into a texture's storage found under a later, smaller write, #3002; the Linux saves' move leaving a linked folder alone, 9030bf86, #2282), with Zelda Ootr (a saves move that fails part way brings back what it moved, 3e9bfdc9); Mesquita (the AMD cloth pipeline's optimizer hang on Windows, bebe51e3); juliotec (texture blits validated before vkCmdBlitImage, a50d29e0, #2691; a sparse texture's queued blocks bound when its upload runs out of staging, bdbe098b, #3031; clears of ASTC-block textures skipped, a6a717dd, #2718); Issai (texture staging slices published before the GPU reads them, a6e2e14e, #1672); hckrman101 (a texture's storage size computed in 64 bits, 81a6da55); klimovich008 (overlapping inline buffer updates ordered, 1837b285, #329); Arkex-ai (capture readbacks invalidated before the CPU reads them, 0c6c0478; Media Foundation buffer locks balanced on rejected frames, 925b63aa, #2859, with Ghost); i-love-computers-dude (aligned uniform-word cache collisions, 1b25b22c, and contiguous words kept in the mixed uniform cache, 70ffaf20); Mooki (no vertex stride required for the mesh fallback's draws, #2796, #2494); Mihawk (task and mesh shader counts asked for only where the driver offers them: the draw statistics' hang on RADV, a3d88ea5); NotRexed (a directory's listing read, counted and closed under one lock, 5a4cdf39, #2539; a stick axis steers once it has been seen at rest: the camera spinning on its own, d8f0513f, #1673, #1677); Itallo Ramon (the window opened on COSMIC's Wayland, e9371683, #992); Tony Malins, with sling86 (a frozen gyroscope's sensors turned off and on again, b76f12d1, #2036); Dylan Martin (a pad's gyro stops with its buttons when the game is behind another window, 0a5ec95e, #2542); timetohitthedopeho (the microphone ocarina hears notes above 60 fps, feat/ocarina-mic, issue 11).
- **Insert menu and input fixes** taken for 0.4.4: Chad- (the Insert menu's Volume row, Hookshot 2c87e357); jarynclouatre (the controller in the background stays out of the game while the Insert menu is open, Hookshot ef13d999; an input still held after the Insert menu no longer blocks the pads' other buttons, Longshot c45be62f, #340); oscarlosu-lab (XInput's pads left out while SDL has a controller open, against the doubled buttons of Steam Input, behind HL_XINPUT_SDL_FIRST=1, Hookshot 731898a2, #1480, #1583).

It stands on the work of many people. Everything below is credit due to Hookshot's own contributors, whose recompiler, builder and renderer do the work:

- **NotRexed**: [Hookshot](https://github.com/NotRexed/Hookshot), BlueShell (Mario Kart World), Skybound (Tears of the Kingdom) and the a64-kit tools.
- **[Eden](https://git.eden-emu.dev/eden-emu/eden)** and **Eglantine**: the shader recompiler and Switch 2 shader work.
- **suyu**: the graphics decoders and the AArch64 translator.
- **[seedds/nxnative](https://github.com/seedds/nxnative)**: reference for how task and mesh shaders work.
- **[EvilBoyce / evilmfkr](https://github.com/evilmfkr/Hookshot)** (EvilOOT): the GPU culling that brings back Kokiri's foliage, the ambient light probes, the pond's water, the game's own fog, the freeze after Load and the exposure flicker fix.
- **[zortos293/Lichii](https://github.com/zortos293/Lichii)**: reference for Ampere shader lowering, and its compare-exchange retry fix, and the clustered lights' shadow maps read through descriptor arrays (the dark blocks on water and ice, #16; by Zortos, taken through Hookshot and Longshot #107).
- **[mstorsjo/llvm-mingw](https://github.com/mstorsjo/llvm-mingw)**: the bundled Windows compiler (no Visual Studio needed).
- **NVIDIA DLSS**: optional builds use NVIDIA DLSS Super Resolution (downloaded by each build, never bundled). NVIDIA and DLSS are trademarks of NVIDIA Corporation.
- **[kinnay/zbic](https://github.com/kinnay/zbic)**, **Opus** and **SDL**: decompression, audio and controllers.
- **[Kenney](https://kenney.nl/assets/input-prompts)** (Input Prompts, CC0): the Xbox, PlayStation and Steam Deck button icons of the Button prompts setting. The builder draws them into the game's icon font on your PC, so nothing of the game is shipped.
- **[sostenesfreitas/ocarina-recomp](https://github.com/sostenesfreitas/ocarina-recomp)**: Hookshot's README layout, and notes that confirmed the mesh stage's control section.
- **[MythosOfs/Orchid](https://github.com/MythosOfs/Orchid)**: the fog and exposure workaround for Ocarina of Time.
- **[clshortfuse/renodx](https://github.com/clshortfuse/renodx)** (RenoDX, by ShortFuse, Carlos Lopez Jr., MIT): the native HDR
  approach (replacing the game's tone-mapping step, not expanding its SDR picture) and **PsychoV35**, its zelda-oot-oz tone mapper,
  whose code is ported here (`engine/gpu/vk/eden/shader_recompiler/ir_opt/psychov35.h`); RenoDX's MIT licence is kept beside it
  (`LICENSE-renodx.md`).
- **PsychoV35, the HDR tone mapper and its routes** (#101): **Duck912** (the port to HeyListen, with every upscaler and 10-bit frame
  generation), from Hookshot's #2481 (Joey Magnus) and Longshot's #400 (futondestroyer), #1393 (LRF17), #2342 (unixman69 and
  j64esatxzdrhfg), #2305 (unixman69), #108 and #608 (futondestroyer), #247 (MustardTiger) and #1652, #1675 and #1678 (pmwork-personal:
  DLAA before the bloom).
- **Mesa (NAK)**: the reference for Ampere's instruction encoding.
- Everyone who sent fixes to Hookshot: SkippySteve (Linux and the AppImage, and many more), monsterlag, klimovich008, hckrman101 (the exposure flicker and fog fixes, build speed, CI), shayderrr, gab9281, Wpaif, nicholasgower, ZurielAtr, Joey-Magnus, Zorkats, d3zessete, chrispository, vzeol, leonidasmark, Segmentree, ShyVortex, hiKareeem and i900gaming, among others.

## License

HeyListen is free software, released under the [GNU General Public License, version 3 or later](LICENSE) (GPL-3.0-or-later). It is a modified version of [Hookshot](https://github.com/NotRexed/Hookshot), which NotRexed published under the same license and which lives in `engine/` with its history. The changes made since the fork belong to HeyListen; the fixes ported from [Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot), a sibling fork, keep their authors (see [Credits](#credits)).

```
Hookshot:  Copyright (C) 2026 NotRexed and the Hookshot contributors
HeyListen: Copyright (C) 2026 Sacrappy and the HeyListen contributors
```

It also contains code from suyu (the lifter, GPL-2.0-or-later) and Eden (the shader recompiler and parts of the Vulkan back end, GPL-3.0). Third-party parts under other GPL-compatible licenses (sirit, Dear ImGui, SDL2, Opus, zstd/ZBIC, stb_truetype, the a64-kit tools, the FidelityFX SDK headers and the Kenney input prompt fonts) keep their own notices in their folders; [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) lists each one with its license, and [docs/adr/0001-license.md](docs/adr/0001-license.md) explains the choice of license.

From v0.4.4 on, the code Sacrappy wrote for HeyListen (including what was written before) carries an additional term allowed by section 7(b) of the GPL:
whoever conveys it, or a work based on it, must keep and show the attribution to HeyListen. It does not apply to the
code of Hookshot or of any other project, nor to code ported from them; see [ADDITIONAL-TERMS.md](ADDITIONAL-TERMS.md).

HeyListen is an unofficial fan project. It is not affiliated with or endorsed by Nintendo, and it ships none of the game's files. The Legend of Zelda and Ocarina of Time are trademarks of Nintendo.
