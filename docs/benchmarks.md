# Benchmarks: four replayed routes on an Intel Arc 130T

Measured with every optimization in this fork applied, plus a local profile-guided build of the game code (see
[the notes](arc-igpu-optimization.md#local-only-not-committed)). **The PGO library isn't in the repository**, so a build
from the repository alone uses about 11% more CPU cycles than the CPU figures below. The GPU figures don't depend on it
much.

Laptop: Core Ultra 5 225H, Intel Arc Pro 130T iGPU (`8086:7d51`), 15 GB shared memory, Arch Linux, Mesa 26.2, the Wayland
session, on AC with the GPU at 2.0–2.1 GHz. The display is 1920×1080 at 100 Hz. Game version 2.0.2.

## Standard test settings

**Every benchmark run uses docked mode, native 1080p at render scale 1, and ambient occlusion off.** Never handheld.

| Setting | Value | Why |
|---|---|---|
| Game mode | Docked | Handheld draws the same 1080p image for more GPU time on this port (see [below](#why-not-handheld)) |
| Internal resolution | Match display, on the 1920×1080 window | Render scale exactly 1.000. ("1x" would be 720 lines here: on an integrated GPU ZA Recomp's 1x means 720p.) |
| Ambient occlusion | Off | ZA Recomp's own GTAO costs about 1.4–1.9 ms of GPU and isn't part of the game's rendering |
| Everything else | As recorded | SMAA, water reflections (screen search), 60 fps mode, GPU overlap on |

The harness rewrites each route's settings to these and **stops if a run's log shows anything else**: `[am] game mode:
docked`, `[scale] … render scale 1.000x1.000`, no `[gtao] on`. That check caught one problem: a game-tick replay
(`LARECOMP_REPLAY`) restores the settings it was recorded with, so Rogue District came back with handheld settings and AO.
It now runs with `LARECOMP_REPLAY_ONLY_FPS=1`, which takes only the recorded fps mode.

## The routes

Each route is a recorded input replayed from a frozen copy of one save, in a scratch data folder, so the same scene is
drawn every time. They stress different work. Recordings and saves aren't distributed.

| Route | What it covers | Frames |
|---|---|---|
| **GDR** | The original Lumiose route (streets, then the wild area), kept so earlier numbers stay comparable | 3,493 |
| **Centrico Plaza: Mega Shard Blasting Run** | Running through the city, using moves on Mega Shards | 4,069 |
| **Saison Canalside: Water Reflection test** | A camera pan along the canal, with water reflections | 2,093 |
| **Rogue District: Extended Play, first half** | A large crowd, a cutscene, then the start of a battle (Pichu against Machop) | 6,880 |

**Drift check.** The three newer routes were recorded in handheld mode and are now replayed docked. Screenshots at fixed
frames match the earlier runs: same position, camera and HUD for GDR (frame 3000), Mega Shard (3000), Water (1800), and
Rogue District at 2000 (the crowd) and 4000 (the cutscene). **Rogue District's battle diverges**: at frame 6000 it's the
same battle, at the same HP, but the battle log shows different moves (the earlier run: Machop's Rock Smash and Leer; this
one: Pichu's Thunder Wave, then Machop's Focus Energy). Its battle numbers are indicative, not a matched comparison.

## How it was run

- **Order and repeats:** a light run (frame times only) twice for each route and one deep run (everything below at once),
  in an alternating route order, so drift in the laptop's thermal state doesn't favor one route.
- **Validity:** AC state read every second (a run that saw battery would be discarded; none did), the final frame within
  one frame of the recording's end, exit status 0, no other game running, the standard settings confirmed from the log,
  the environment stripped of other `LARECOMP_*` variables. Frames 0–299 are left out (shader loading and the first
  streaming).
- **Frame times:** `LARECOMP_LOG_HITCH_MS=0.01` writes every presented frame's gap in whole milliseconds. FPS comes from the
  timestamps, percentiles from the gaps.
- **The deep run** adds, over the same route: `LARECOMP_VK_PROF=1` (render-thread time, GPU time and idle gap per frame,
  draws), a per-pass GPU profile of 2–3 frames (`LARECOMP_GPUPROF_AT`), `intel_gpu_top` (engine busy, clock, power), a
  per-thread CPU sampler, `perf stat` (instructions, cycles, context switches, cache misses) and `perf record`
  (user-space, 79 Hz). **It costs a few fps:** its frame times aren't used, only its profiles.
- **No uncapped runs** this round.

The harness that drives all this stays outside the repository, because it names local saves and recordings.

## Results

### Frame pacing (capped at 60 fps, AC, two runs each)

| Route | FPS | p50 | p95 | p99 | p99.9 | Worst | Frames >20 ms | Frames >33 ms | Frames ≤17 ms |
|---|---|---|---|---|---|---|---|---|---|
| GDR | 59.9 / 59.9 | 17 | 17 | 17 | 27 / 22 | 54 / 50 | 5 / 11 | 2 / 2 | 99.7 / 99.4% |
| Mega Shard Blasting Run | 60.0 / 60.0 | 17 | 17 | 17 | 18 / 20 | 45 / 52 | 2 / 3 | 2 / 1 | 99.6 / 99.4% |
| Water Reflection test | 59.6 / 59.8 | 17 | 17 | 18 / 17 | 27 / 28 | 131 / 55 | 11 / 8 | 2 / 2 | 98.8 / 99.3% |
| Rogue District, first half | 59.9 / 59.9 | 17 | 17 | 17 | 23 / 25 | 133 / 87 | 13 / 28 | 1 / 2 | 99.5 / 99.1% |

(Times in whole milliseconds. Pairs are run 1 / run 2.)

**All four routes hold 60 fps**, with 99–99.7% of frames on time. Frames over 20 ms are under 0.5% of every run; the
worst single frames (55–133 ms) are isolated hitches, one or two a run.

### Where the time goes (one profiled run each)

| Route | Render thread (ms/frame) | GPU busy (ms/frame) | GPU idle gap (ms) | Draws/frame | CPU (cores busy) | Top 3 threads (% of a core) | GPU render engine busy | GPU clock (MHz) | GPU / package power (W) | IPC | Context switches/s |
|---|---|---|---|---|---|---|---|---|---|---|---|
| GDR | 6.6 | 10.0 | 3.9 | 1,325 | 2.54 | 44 43 42 | 69% | 1998 | 7.2 / 29.5 | 1.06 | 26.5k |
| Mega Shard Blasting Run | 7.5 | 10.8 | 3.8 | 1,589 | 2.97 | 52 48 48 | 74% | 2008 | 7.6 / 32.1 | 1.03 | 33.6k |
| Water Reflection test | 6.6 | 10.7 | 4.0 | 1,339 | 2.59 | 47 45 44 | 74% | 2046 | 8.3 / 31.4 | 1.08 | 30.4k |
| Rogue District, first half | 8.0 | 11.2 | 3.5 | 1,511 | 3.03 | 51 50 47 | 76% | 2080 | 8.6 / 32.4 | 1.04 | 28.7k |

- **GPU busy** is the game's passes in a normal frame (without the per-pass profile): **10.0–11.2 ms of a 16.7 ms frame**,
  so 5.5–6.7 ms of headroom, with the render engine 69–76% busy.
- **The render thread** (translating the game's command lists) takes 6.6–8.0 ms of a frame. It is below the GPU's time,
  but not far: at 10 ms a frame, the slowest thread would be the next limit.
- **CPU:** 2.5–3.0 cores in all, spread over about 3 near-equal threads: the game's job threads each use ~45–50% of a core.
  IPC is about 1.05.
- **Libraries** (perf, user-space samples): the recompiled game code is 61–70% of the process's CPU time, ZA Recomp's own
  runtime 18–22%, libc 5%, and the Vulkan driver 9–11% where perf attributed it (the GDR run lost that attribution, so
  don't compare the driver's share between routes). The hottest runtime functions are `exec_list` (the command-list
  translator, 4.4–5.5%), `rt_dispatch`, `draw_` and `stage_set`.

### The GPU by pass (per-pass profile, ms, mean of 2–3 profiled frames)

| Route | G-buffer | Lighting | Depth-only passes* | Crowd compute | Shadow maps | Water (SSR) | Copies | Other post | Other | Total |
|---|---|---|---|---|---|---|---|---|---|---|
| GDR | 2.6 | 2.1 | 3.2 | 1.4 | 0.7 | 0.2 | 1.0 | 2.1 | 2.0 | 15.4 |
| Mega Shard Blasting Run | 2.0 | 2.2 | 1.7 | 1.2 | 0.7 | 0.2 | 1.1 | 2.2 | 2.0 | 13.3 |
| Water Reflection test | 1.7 | 3.3 | 1.9 | 1.3 | 0.7 | 1.2 | 1.1 | 2.2 | 1.9 | 15.4 |
| Rogue District, first half | 2.8 | 2.3 | 1.3 | 1.5 | 0.8 | 0.2 | 1.2 | 1.8 | 2.3 | 14.1 |

These are **profiled** frames: the profiler serializes the GPU, so the totals run 2–5 ms above the normal frame's GPU
time, and a profiled frame is a single sample. Compare the columns, not the totals.

\* The depth-only passes' draws cost almost nothing. Their row includes **GPU idle time while the render thread is still
translating the G-buffer's ~830 draws**. Fixing it needs earlier submission, not faster shaders.

- **The G-buffer and lighting are the largest passes** (1.7–2.8 and 2.1–3.3 ms), then the crowd compute (1.2–1.5 ms).
- **"Other post"** (SMAA, scaling, UI) is now about 2 ms; with AO it was about 4 ms.
- **The water route's lighting and SSR** (3.3 and 1.2 ms) are its extra cost: reflections add about 1 ms over the other
  routes.
- **The battle (Rogue District)** has the most G-buffer work (2.8 ms) and crowd compute (1.5 ms).

## Against the previous round (handheld, AO on)

The previous round ran GDR docked with AO, and the three newer routes in handheld with AO:

| Route | GPU busy before → now | Frames ≤17 ms before → now | Package power before → now |
|---|---|---|---|
| GDR (AO only) | 11.4 → **10.0 ms** | 99.2–99.8% → 99.4–99.7% | 32.7 → 29.5 W |
| Mega Shard Blasting Run | 13.8 → **10.8 ms** | 87.8–88.3% → 99.4–99.6% | 36.1 → 32.1 W |
| Water Reflection test | 13.8 → **10.7 ms** | 82.9–84.9% → 98.8–99.3% | 34.1 → 31.4 W |
| Rogue District, first half | 14.4 → **11.2 ms** | 83.4–84.6% → 99.1–99.5% | 35.8 → 32.4 W |

Turning AO off saves about 1.4 ms on GDR; docked instead of handheld saves the rest, 3.0–3.2 ms in all on the newer
routes. With that headroom, the frames that ran 18–19 ms in the previous round are gone.

### Why not handheld

In both modes the game draws the same number of pixels: 1920×1080 on screen. Docked, it draws 1920×1080 viewports into
1920×1080 targets at render scale 1. Handheld, it draws **1280×720 viewports into the same 1920×1080 targets**, and
"Match display" scales by 1.5 (`runtime/nvn/output_scale.c` assumes handheld targets are 1280×720), so the targets are
allocated at 2880×1620 with only their top-left 1920×1080 drawn. (Seen at frame 1500 with `LARECOMP_COPY_TRACE`: 769
draws at 1920×1080 docked, 761 at 1280×720 handheld.) Work that covers the whole target rather than the drawn part grows:
the water reflection pass runs over all 2880×1620 (0.30 against 0.16 ms), and the game's whole-texture copies grow by up
to 30%. On the same GDR scene with AO on, handheld cost 1.4 ms more GPU (12.8 against 11.4 ms); the rest of that 1.4 ms
isn't attributed yet (likely clears, and the larger surfaces' cache and memory traffic).

### Uncapped numbers (earlier settings only)

Uncapped runs (`LARECOMP_VSYNC_HZ=240`, `LARECOMP_PRESENT_INTERVAL=0`) weren't repeated at the standard settings. The
earlier ones were docked **with AO**: the GDR route 13.0 ms over the whole route (77 fps) and 13.8 ms in seconds 30–56
(72.6 fps, against 70.0 before the last translator changes); Rogue District's first half, in handheld with AO, 16.0 ms.
The Mega Shard and Water routes can't be measured uncapped: they're keyed to presented frames, and at 125 fps the game sat
at a load screen.

## What this says

1. **At the standard settings the Arc 130T holds 60 fps on all four routes**, with 99% or more of frames on time.
2. **The GPU still sets the limit** (10–11 ms a frame), but the render thread is close behind (6.6–8 ms).
3. **Handheld mode and AO cost 3 ms of GPU together** on these routes, for no change in resolution.
4. **The next gains** are the G-buffer (2–3 ms), lighting (2–3 ms), the GPU idle bubble (1.3–3.2 ms in the profile) and,
   for a 10 ms frame, the render thread.

## Limits of these numbers

- One laptop, one Mesa version, AC only. **Untested on battery** (a separate CPU-bound problem: ~25–30 fps), on Intel
  UHD, and on Windows.
- Two timing runs per route, one profiled run, 2–3 profiled frames: the deep-run columns are single measurements.
- The routes are short (35–115 seconds), and the first 300 frames of each are left out.
- Rogue District's battle diverges from the recording; only its first half is replayed.
- Nothing here compares against upstream: the earlier comparison (41 → 60 fps on the GDR route) hasn't been repeated on
  the three new routes.
- The CPU figures include the local PGO build of the game code.
