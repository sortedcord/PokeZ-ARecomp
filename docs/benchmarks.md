# Benchmarks: five replayed routes on an Intel Arc 130T

Measured with every optimization in this fork applied, plus a local profile-guided build of the game code (see
[the notes](arc-igpu-optimization.md#local-only-not-committed)). **The PGO library isn't in the repository**, so a build
from the repository alone uses about 11% more CPU cycles than the CPU figures below. The GPU figures don't depend on it
much.

Laptop: Core Ultra 5 225H, Intel Arc Pro 130T iGPU (`8086:7d51`), 15 GB shared memory, Arch Linux, Mesa 26.2, the Wayland
session, on AC with the GPU at 2.0–2.1 GHz. The display is 1920×1080 at 100 Hz. Game version 2.0.2.

## The routes

Each route is a recorded input replayed from a frozen copy of one save, in a scratch data folder, so the same scene is
drawn every time. They stress different work. Recordings and saves aren't distributed.

| Route | Settings | What it covers | Frames |
|---|---|---|---|
| **GDR** (docked) | docked, 1080p, SMAA, AO, water | The original Lumiose baseline, kept so earlier numbers stay comparable | 3,493 |
| **GDR, handheld** | the same, handheld | The same route under the settings used in play, to separate the settings from the route | 3,493 |
| **Centrico Plaza: Mega Shard Blasting Run** | handheld | Running through the city, using moves on Mega Shards | 4,069 |
| **Saison Canalside: Water Reflection test** | handheld, screen-search reflections | A camera pan along the canal | 2,093 |
| **Rogue District: Extended Play, first half** | handheld | A large crowd, then a battle (Pichu against Machop) | 6,880 |

All five use SMAA, ambient occlusion, water reflections and the 60 fps mode, with GPU overlap on. The operation mode is
the only difference between the GDR files, and handheld costs 1.4 ms more GPU a frame on the same scene.

**Why handheld costs more.** In both modes the game draws the same number of pixels: 1920×1080 on screen. Docked, it
draws 1920×1080 viewports into 1920×1080 targets at render scale 1. Handheld, it draws **1280×720 viewports into the
same 1920×1080 targets**, and "Match display" scales by 1.5 (`runtime/nvn/output_scale.c` assumes handheld targets
are 1280×720), so the targets are allocated at 2880×1620 with only their top-left 1920×1080 drawn. (Seen at frame 1500
with `LARECOMP_COPY_TRACE`: 769 draws at 1920×1080 docked, 761 at 1280×720 handheld.) The extra cost comes from work
that covers the whole oversized target rather than the drawn part: the water reflection pass runs over all 2880×1620
(0.30 against 0.16 ms on GDR), and the game's whole-texture copies grow by up to 30%. ZA Recomp's AO and SMAA are
already cropped to the drawn part. The profiled frames of the two modes total about the same (16.5 against 16.3 ms),
so **the rest of the 1.4 ms isn't attributed yet** (likely candidates: clears, and cache and memory traffic of the
larger surfaces). On this laptop docked mode gives the same image for less GPU.

Rogue District is replayed with its game-tick recording and its pacing file. Only the first half is used. A full replay
drifted in the battle, and **the first half hasn't been checked for drift beyond the screenshots**: the replay does reach
the battle (Machop uses Rock Smash and Leer, Pichu Thunder Wave), but I can't say every hit lands as recorded. Treat its
battle numbers as indicative.

## How it was run

- **Order and repeats:** a light run (frame times only) twice for each route, one deep run (everything below at once) and
  two uncapped runs, in an alternating route order, so drift in the laptop's thermal state doesn't favor one route.
- **Validity:** AC state read every second (a run that saw battery would be discarded; none did), the final frame within
  one frame of the recording's end, exit status 0, no other game running, the environment stripped of other
  `LARECOMP_*` variables. Frames 0–299 are left out (shader loading and the first streaming).
- **Frame times:** `LARECOMP_LOG_HITCH_MS=0.01` writes every presented frame's gap in whole milliseconds. FPS comes from the
  timestamps, percentiles from the gaps.
- **The deep run** adds, over the same route: `LARECOMP_VK_PROF=1` (render-thread time, GPU time and idle gap per frame,
  draws), a per-pass GPU profile of 2–3 frames (`LARECOMP_GPUPROF_AT`), `intel_gpu_top` (engine busy, clock, power), a
  per-thread CPU sampler, `perf stat` (instructions, cycles, context switches, cache misses) and `perf record`
  (user-space, 79 Hz). **It costs a few fps:** its frame times aren't used, only its profiles.
- **Uncapped runs** (`LARECOMP_VSYNC_HZ=240`, `LARECOMP_PRESENT_INTERVAL=0`) show how much slack each route has below the
  60 fps cap.

The harness that drives all this stays outside the repository, because it names local saves and recordings.

## Results

### Frame pacing (capped at 60 fps, AC, two runs each)

| Route | FPS | p50 | p95 | p99 | p99.9 | Worst | Frames >20 ms | Frames >33 ms | Frames ≤17 ms |
|---|---|---|---|---|---|---|---|---|---|
| GDR (docked) | 59.9 / 59.9 | 17 | 17 | 17 | 26 / 18 | 48 / 45 | 12 / 3 | 2 / 2 | 99.2 / 99.8% |
| GDR (handheld) | 59.9 / 59.8 | 17 | 17 | 17 | 18 / 30 | 111 / 79 | 2 / 11 | 1 / 1 | 99.7 / 99.4% |
| Mega Shard Blasting Run | 59.4 / 59.5 | 17 | 18 | 19 | 26 / 26 | 61 / 37 | 13 / 14 | 1 / 1 | 87.8 / 88.3% |
| Water Reflection test | 59.0 / 58.8 | 17 | 18 | 19 / 20 | 26 / 33 | 56 / 88 | 7 / 17 | 2 / 2 | 82.9 / 84.9% |
| Rogue District, first half | 59.1 / 59.0 | 17 | 18 | 19 | 31 / 31 | 53 / 100 | 39 / 33 | 3 / 5 | 84.6 / 83.4% |

(Times in whole milliseconds. Pairs are run 1 / run 2.)

**GDR holds 60 fps almost every frame**, on both settings. **The three newer routes run at 59–59.5 fps**: the median
frame is still on time, but 12–17% of frames run past 17 ms (p99 is 19 ms). The GPU explains it (next table), not
stalls: frames over 20 ms are under 1% of each run, and the two runs agree closely.

### Where the time goes (one profiled run each)

| Route | Render thread (ms/frame) | GPU busy (ms/frame) | GPU idle gap (ms) | Draws/frame | CPU (cores busy) | Top 3 threads (% of a core) | GPU render engine busy | GPU clock (MHz) | GPU / package power (W) | IPC | Context switches/s |
|---|---|---|---|---|---|---|---|---|---|---|---|
| GDR (docked) | 6.7 | 11.4 | 3.4 | 1,331 | 2.70 | 44 44 44 | 78% | 2083 | 9.6 / 32.7 | 1.04 | 26.8k |
| GDR (handheld) | 6.6 | 12.8 | 2.6 | 1,329 | 2.67 | 46 43 42 | 86% | 2092 | 10.5 / 33.9 | 1.02 | 27.3k |
| Mega Shard Blasting Run | 8.2 | 13.8 | 1.7 | 1,589 | 3.03 | 53 52 49 | 91% | 2140 | 11.0 / 36.1 | 0.99 | 34.3k |
| Water Reflection test | 7.2 | 13.8 | 2.3 | 1,354 | 2.72 | 49 47 46 | 90% | 2029 | 10.8 / 34.1 | 1.04 | 29.2k |
| Rogue District, first half | 8.3 | 14.4 | 1.5 | 1,519 | 3.00 | 52 51 49 | 94% | 2111 | 11.4 / 35.8 | 1.01 | 28.6k |

- **GPU busy** is the game's passes in a normal frame (without the per-pass profile). A frame has 16.7 ms: the new routes
  leave 2.3–2.9 ms of GPU headroom and a render engine 90–94% busy. That is why some frames run past 17 ms.
- **The render thread** (translating the game's command lists) takes 6.6–8.3 ms of a frame, always below the GPU's
  time, so **the GPU, not the CPU, sets the limit on AC**.
- **CPU:** 2.7–3.0 cores in all, spread over about 3 near-equal threads: the game's job threads each use ~50% of a core.
  IPC is about 1.0.
- **Libraries** (perf, user-space samples): the recompiled game code is 60–72% of the process's CPU time, ZA Recomp's own
  runtime 19–21%, libc 5%, and the Vulkan driver 9–11% where perf attributed it (two runs lost that attribution, so
  don't compare the driver's share between routes). The hottest runtime functions are `exec_list` (the command-list
  translator, 4.5–6.5%), `rt_dispatch`, `draw_` and `stage_set`; in the GDR profile no single game function is above ~1.2%.

### The GPU by pass (per-pass profile, ms, mean of 2–3 profiled frames)

| Route | G-buffer | Lighting | Depth-only passes* | Crowd compute | Shadow maps | Water (SSR) | Copies | Other post | Other | Total |
|---|---|---|---|---|---|---|---|---|---|---|
| GDR (docked) | 2.5 | 2.2 | 2.5 | 1.5 | 0.7 | 0.2 | 1.0 | 4.0 | 2.0 | 16.5 |
| GDR (handheld) | 2.7 | 2.2 | 2.0 | 1.5 | 0.6 | 0.3 | 1.0 | 4.0 | 1.9 | 16.3 |
| Mega Shard Blasting Run | 2.3 | 2.2 | 1.8 | 1.3 | 0.7 | 0.3 | 1.1 | 4.2 | 1.9 | 15.6 |
| Water Reflection test | 2.0 | 3.4 | 2.6 | 1.1 | 0.7 | 1.3 | 1.1 | 4.4 | 1.8 | 18.5 |
| Rogue District, first half | 3.1 | 2.7 | 1.9 | 1.8 | 1.0 | 0.3 | 1.6 | 3.8 | 2.3 | 18.4 |

These are **profiled** frames: the profiler serializes the GPU, so the totals run 2–5 ms above the normal frame's GPU
time, and a profiled frame is a single sample. Compare the columns, not the totals.

\* The depth-only passes' draws cost almost nothing. Their row includes **GPU idle time while the render thread is still
translating the G-buffer's ~830 draws**. It is the same bubble earlier work found; fixing it needs earlier submission,
not faster shaders.

- **The G-buffer is the largest single pass** (2.0–3.1 ms), then lighting (2.2–3.4 ms) and the group of post effects
  (AO, SMAA, scaling, UI: ~4 ms together).
- **The water route's lighting pass and SSR** (3.4 and 1.3 ms) are its extra cost: reflections add about 1 ms over the other routes.
- **The battle (Rogue District) is the heaviest**: the most G-buffer work (3.1 ms), the largest crowd compute (1.8 ms) and
  copies (1.6 ms), and the effects of the moves.

### Uncapped (how much slack there is)

Run at a 240 Hz vsync and no presentation limit, GPU-bound routes show their real frame time:

| Route | FPS (two runs) | Frame time | GPU busy |
|---|---|---|---|
| GDR (docked), whole route | 76.7 / 77.6 | **13.0 ms** | 11.4 ms |
| GDR (docked), seconds 30–56 | 72.5 / 72.7 | 13.8 ms | — |
| GDR (handheld), whole route | 68.8 / 69.1 | **14.5 ms** | 12.9 ms |
| Rogue District, first half | 62.3 / 62.4 | **16.0 ms** | 14.3 ms |

- **Two windows of the same route.** Earlier uncapped numbers were taken in seconds 30–56 of the GDR route, its heavier
  end (the frame rate falls through the route as more of the city is in view). In that window, with AO on, this build
  gives **72.6 fps, against 70.0 fps measured before the last translator changes**; the whole route averages 77 fps. The
  earlier AO-off figure (77 fps in the same window) was not re-measured.
- **Mega Shard and Water Reflection can't be measured uncapped:** they're recorded against presented-frame numbers, and
  the runs stayed at ~100 draws a frame (a load screen or menu, probably because streaming runs on the wall clock and
  falls behind at 125 fps). Their numbers are discarded rather than reported.
- **Rogue District's uncapped rate** (62 fps) uses the pacing recorded at 60 fps, so the game's step lengths are fixed.
  It is a GPU-limited rate, not a free-running one.
- **The 10 ms target** is far off on the heavier routes: the battle needs 14.3 ms of GPU work per frame. Only GDR (docked)
  gets near it (13 ms).

## What this says

1. **On AC the Arc 130T holds 60 fps** on all five routes, with 12–17% of frames past 17 ms in the three newer ones.
2. **The GPU is the bottleneck everywhere** (render engine 78–94% busy; the render thread always faster than it).
3. **The settings cost matters as much as the routes:** docked → handheld is +1.4 ms of GPU on the same scene, for the
   same 1080p image (see [why](#the-routes)). On this laptop, docked mode is the cheaper choice.
4. **The next gains** are in the G-buffer (2–3 ms), lighting (2–3 ms), the GPU idle bubble (1.5–3.4 ms) and the effects
   passes, not in the CPU.

## Limits of these numbers

- One laptop, one Mesa version, AC only. **Untested on battery** (a separate CPU-bound problem: ~25–30 fps), on Intel
  UHD, and on Windows.
- Two timing runs per route, one profiled run, 2–3 profiled frames: the deep-run columns are single measurements.
- The routes are short (35–115 seconds), and the first 300 frames of each are left out.
- Rogue District's battle is the first half only and wasn't verified frame by frame.
- Nothing here compares against upstream: the earlier comparison (41 → 60 fps on the GDR route) hasn't been repeated on
  the three new routes.
- The CPU figures include the local PGO build of the game code.
