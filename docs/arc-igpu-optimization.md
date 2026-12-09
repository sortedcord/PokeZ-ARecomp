# Optimizing ZA Recomp for an Intel Arc iGPU: findings

These notes cover the measurements, the changes that paid off and the ones that didn't. They also describe the
local-only work that can't be shipped, and what is left to try. The machine was an **Intel Arc 130T** in a Core Ultra 5
225H laptop (4 P-cores, 8 E-cores, 2 LP E-cores, 15 GB RAM), running Arch Linux with Mesa 26.2 (ANV). The game was
Pokémon Legends: Z-A 2.0.2. The README's [fork section](../README.md#what-this-fork-changes) has the summary.

## How it was measured

- **Recorded input, replayed** (`LARECOMP_RECORD_INPUT` / `LARECOMP_INPUT=@file`) on a copy of one save. The route
  covered Lumiose's streets and its wild area, so every run saw the same scenes. Test runs used a scratch data folder,
  never the player's own.
- **Interleaved A/B:** A, B, A, B… (at least two pairs; three where the difference was small), on AC, with the
  charger's state logged.
- **The fps line with `LARECOMP_VK_PROF=1`:** translation ms per frame, GPU busy and idle time, the recorder's busy
  time, packets and descriptor sets.
- **CPU:** `perf stat` (cycles per frame, IPC, top-down, TLB walks), `perf record` (with LBR call stacks), and the
  game's own call chains through `LARECOMP_GUEST_SAMPLE`.
- **GPU:** `LARECOMP_GPUPROF_AT=<frame>` per pass. `LARECOMP_GPUPROF_DRAWS` adds a row per draw and
  `LARECOMP_GPUPROF_DUMP` dumps each row's shaders.
- **Uncapped frame time:** the game paces itself to 60 fps, so "frame time" in normal play always reads 16.7 ms. To
  measure it, `LARECOMP_VSYNC_HZ=240 LARECOMP_PRESENT_INTERVAL=0` (with the constant game speed setting on) lets
  frames run as fast as the slowest stage allows.

All the new switches are listed in [dev-tools.md](dev-tools.md#debug-switches).

## Replay suite (four routes)

**Standard settings for every run: docked, native 1080p at render scale 1 (Match display on the 1920×1080 window; "1x" is 720 lines on an integrated GPU), AO off.** Never handheld. The harness forces these and checks them in each run's log; game-tick replays (`LARECOMP_REPLAY`) need `LARECOMP_REPLAY_ONLY_FPS=1`, or they restore the settings they were recorded with.

The profile sections below come from the original GDR route, not an average across the suite; [benchmarks.md](benchmarks.md) has the measured results for all of them. For new changes, keep GDR as the baseline and also test the route that exercises the affected work. Saves, recordings and pacing files stay local; this is a test plan, not a bundled benchmark.

| Route | What to measure | Replay check before using the numbers |
|---|---|---|
| **Original GDR / Lumiose baseline** | Streets and wild area; compare translation time, GPU busy time and cycles per frame with earlier runs. | Established A/B route. |
| **Centrico Plaza: Mega Shard Blasting Run** | City traversal with little idle time, Pokémon attacks and shard effects. Last input ends at presented frame 4,069. | Recorded handheld; replayed docked, the frame-3000 screenshot matches the earlier runs. |
| **Saison Canalside: Water Reflection test** | Water reflections during a camera pan, with screen-search reflections enabled. Last input ends at presented frame 2,093. | Player confirmed the same canal landmarks and final view; replayed docked, the frame-1800 screenshot matches. Visual checks only, not pixel comparisons. |
| **Rogue District: Extended Play** | Dense crowd followed by a cutscene and battle. Compare these phases separately, not as a single mean. | The full route drifted in battle, including on the pacing-aware re-recording. A first-half cut keeps 6,880 of 13,761 pacing frames: replayed docked, the crowd (frame 2000) and cutscene (4000) match, but the battle (6000) shows different moves. Do not use the battle for matched A/B results. |

For each A/B pair, start both runs from fresh copies of the **same frozen save**. Keep settings, cache warm-up and power source matched except for the change under test. Log the route, variant and measured frame range with the result. If the camera, target or action diverges, discard the unmatched segment rather than crediting the change for rendering a different scene.

The baseline, Mega Shard and Saison inputs use **presented frame numbers** (`LARECOMP_INPUT=@file`), not simulation ticks. Changing the FPS cap or pacing can move an attack to a different point in the simulation. For Rogue's pacing-aware take, use `LARECOMP_REPLAY` with the matching `.pace` file beside it and the recorded `LARECOMP_CLOCK_START`. This replays the recorded simulation steps but does not guarantee identical battle behavior. The shortened take is a variant of Rogue, not a fifth route.

## Where the time goes (Lumiose, 1080p, 60 fps, on AC)

**CPU**, about 2.9 cores busy in total:

| Thread | Share of a core | What it does |
|---|---|---|
| The game's 3 job threads | ~50% each | The game's own code, about 1,000 small jobs a frame. ~46% of it is one job walking the Trinity scene graph: about 2,090 node updates a frame (models and LOD shapes, collision, NPC and player bases, AI behavior trees, animated grass). |
| Render thread | ~7.5 ms a frame | Translation of NVN command lists to Vulkan, about 1,340 draws a frame |
| Recorder | ~6–7 ms a frame | The Vulkan calls themselves. About 5.5 ms of that is inside ANV, roughly 4 µs per draw. |
| Submit thread | 22% → 9% | Queueing the game's command lists (see the prescan change below) |

Hardware counters for the whole process put about 11% of slots retiring and 47% memory-bound (pointer chasing in the
scene graph: latency, not bandwidth; about 15–20 GB/s of an ~80 GB/s bus). Another 27% is front-end bound: about 74
L1 instruction-cache misses per 1,000 instructions on the E-cores, because the hot code is spread over 117 regions of
2 MB in a 300 MB library.

**GPU**, about 13 ms busy per frame with ZA Recomp's own AO on, about 11 ms with it off:

| Pass | ms per frame |
|---|---|
| G-buffer (5 targets, ~830 draws) | 2.6 |
| Lighting (one uber-shader) | 1.7 |
| ZA Recomp's GTAO (h / blur / apply / down) | 1.8–2.2 |
| Crowd compute (3 dispatches) | 1.6 → 1.1 after the translator change |
| Copies | ~0.9 |
| Shadows (two 1024² cascade passes) | 0.6 |
| Composite | 0.5 |
| 480×270 pass | 0.4 |
| SMAA (ZA Recomp's) | 0.35 |

The "1.7–3.2 ms depth-only pass" in the per-pass profile turned out to be **GPU idle time**. Its draws cost almost
nothing. The GPU was waiting for the render thread to submit the next batch: the start of the 830-draw G-buffer pass.
Uncapped, that idle time almost disappears (~0.8 ms), because the CPU runs ahead of the GPU.

**Uncapped, with every change here** (PGO library), in seconds 30–56 of the GDR route: AO off 77 fps (a **13.0 ms**
frame, GPU-bound, 11.2 ms busy); AO on 70 fps (14.3 ms), re-measured later at **72.6 fps (13.8 ms)**. Before the
translator change it was 75 / 68.7 fps. The whole-route average with AO on is 77 fps. Per-route numbers, and a
same-settings control, are in [benchmarks.md](benchmarks.md).

## What paid off

### Committed (this fork)

The earlier commits are in the README's table. This round added:

| Commit | Change | Measured |
|---|---|---|
| `a3cc9a5` | A command list's fence and call records are chained as they're recorded, so queueing a submission reads only those records instead of walking the whole frame's command stream | Submit thread 22% → 9% of a core; process cycles per frame −5.5%. `LARECOMP_PRESCAN_WALK=1` restores the walk; `=2` runs both and compares them (440,000 lists checked, none differed). |
| `d15e8c1` | Five per-draw lookups remembered: the fragment-shader hash, `stencil_slots`, `ib_overrun`'s index scan, `vk_image_view`, and the vertex-state history | Render-thread translation 7.99 → 7.47 ms a frame (−6.5%) |
| `64b9077` | Shader translator (Intel): the straight-line form for shaders with loops and jump tables. Bounded BRX tables, BRK/SYNC stack unwinding, merged stack states, and run-time join targets. | Shaders kept in the state machine 28 → 4; crowd program `a1259556…` 0.56–0.79 → **0.14 ms**; GPU busy 11.1 / 11.2 → 10.4 / 10.7 ms; same image |
| `d8a2bb3` | The developer tools above | — |
| `c7fc883` | Shader translator: BRK/SYNC unwinding kept the newest stack entries instead of the oldest (a bug in `64b9077`); with it fixed, plus sets of possible join targets, floors where stacks of other depths meet, and run-time joins that loop back, the last two crowd programs flatten | Crowd `07aa…` 0.54–0.67 → **0.12–0.15 ms**, `612b…` 0.44–0.58 → **0.05–0.08 ms**; GPU a frame against the pushed translator: Rogue District 11.06 / 11.17 → **10.27 / 10.30 ms**, GDR 9.83 / 9.81 → 9.65 / 9.71 ms (docked, 1080p, AO off); no change in the other shaders' output |

**How the translator change works.** The translator lifts Maxwell code into a GLSL `switch (pc)` inside a loop and
emulates the SSY/PBK branch stacks. Its flattener rewrites that into straight-line guarded code, where a `tgt`
variable names the label being skipped to. It used to give up on any backward branch. The changes:

1. **Loops.** A backward branch to a label makes the code from that label to the branch a
   `do { … } while (tgt == <label>)` loop, with the old iteration guard kept. The label must have been reached first
   with the same stack depths, and loops must nest.
2. **Bounded jump tables.** A switch's jump table is read for K + 1 entries when the index was clamped by
   `IMNMX … K` (the `LDC ← SHL ← IMNMX` chain). Reading until an entry stopped looking like an instruction had run one
   switch's table into the next one's.
3. **One shared stack.** `BRK` discards the SYNC entries pushed after its PBK, and `SYNC` the PBK entries pushed after
   its SSY. That's how the hardware's single stack behaves: a break out of an `if` inside a loop.
4. **Merged stack states.** Paths that meet with stacks of the same depth but different entries continue with those
   entries marked unknown. A `SYNC` that pops one takes its target at run time (`fs_<depth>`), provided every push at
   that depth names a later label.

Anything else keeps the state machine. `LARECOMP_SHADER_FLAT_LOG=1` says why, with the tokens and both paths' stacks.

### Local only (not committed)

**PGO for the game library: −11% CPU cycles per frame, and a faster GPU too.**

| Build | Cycles per frame | IPC | Total CPU | GPU busy |
|---|---|---|---|---|
| Normal library | 190 M | 0.88 | 293% | 13.4–14.5 ms |
| PGO library | **169 M** | **0.97** | **269%** | **12.9–13.4 ms** |

The CPU and GPU share one power budget on this chip, so the CPU work saved lets the GPU clock higher.

The profile comes from running the game's own code, and it matches only one game version and one generated C. So it
isn't committed, and players would need their own. The recipe:

1. Build an instrumented copy of the game library in its own folder: the experimental build script with
   `GENOPT="-O1 -DGUEST_VOLATILE -fprofile-generate"`, and the same flag at link time. It builds in about 6 minutes
   with 10 jobs.
2. Play the route with `LLVM_PROFILE_FILE=…/za-%p.profraw LARECOMP_PGO_DUMP=74` and
   `LARECOMP_PGO_WRITE_OFF=<nm offset of __llvm_profile_write_file>`. The process is killed rather than exiting, so
   the counters are written on a timer. Instrumented, it still ran at 59 fps.
3. Merge with `llvm-profdata merge -o za.profdata *.profraw`.
4. Rebuild with `-fprofile-use=za.profdata` and link with `-Wl,-z,keep-text-section-prefix`, so lld keeps the
   `.text.hot` (26 MB) / `.text.unlikely` (210 MB) split. Then rebuild the runtime with the same `GENOPT`, so the
   library IDs match.

A natural next step is for the start screen to do this on players' machines: an instrumented build, a few minutes of
play, then a PGO build.

## What didn't pay off (measured)

| Tried | Result |
|---|---|
| Vulkan 1.4-era extensions | `VK_KHR_index_type_uint8`: Z-A never uses 8-bit indices. Push descriptors: writing every descriptor set from scratch costs the same as reusing them, so they can't save anything. Host image copy: there's no steady-state texture uploading to speed up. The 1.4 minimum limits: ANV already offers more on every version. |
| Descriptor-set reuse off on Intel | Looked like −0.5 ms on one pair; three pairs showed no difference |
| Huge pages | Game code on 2 MB pages (relinked with `-z max-page-size=2M`) cut instruction-TLB misses by 40–60%, but those were only about 1–2% of cycles. Guest memory on 2 MB pages gave about 1.5%, limited by memory fragmentation, and background merging made things worse (compaction stalls). |
| Fewer submissions per frame | 13 → 4 submissions a frame didn't lower CPU; the recorder got slower |
| Fewer recorder packets (batched vertex-buffer binds, per-field stencil state, index buffer bound at offset 0) | −21% packets, about −1% cycles (noise). The driver's cost is per draw, not per call. |
| `-O2` + PGO + ThinLTO (with `noinline` dropped) | Worse than PGO at `-O1` (174 M vs 169 M cycles per frame, IPC 0.91 vs 0.97). Bigger code in a front-end-bound program, and cross-file inlining barely happened. |
| Draw distance (the existing `draw_dist.py` scaled down) | No change in draws or CPU in Lumiose; streaming sections decide what loads, not these tables |
| Reducing what the game simulates | It works but costs content, so it isn't used. Lumiose's streaming distances (people, Pokémon and crowd 60/75 and 120/150 m) at ×0.6 gave −3 to −5% CPU with no visible change. Everything at ×0.35 plus halved character joints gave −14% cycles and −17% total CPU, with visibly emptier streets. |
| Naming the game's classes through RTTI | The game's code is built without RTTI; only the SDK's classes have names |
| Hooking the game's path hash | FNV-1a with Game Freak's basis (`0xCBF29CE484222645`) is inlined in about 522 places |

## Local-only analysis tools

These live outside the repository because they read or produce game data. They're described here so the work can be
repeated.

- **Naming the hot code.** `LARECOMP_GUEST_SAMPLE` gives full guest call chains. A script attributes samples to the
  functions on each chain and ranks the outermost frames, which separates the job runner from the jobs and the jobs
  from what they call. `LARECOMP_PROBE_FN` then logs the strings each function's objects point to (model names,
  component types such as `trinity_CollisionComponent`, `ik_ai_behavior/behavior_tree`), which names node types the
  binary has no symbols for.
- **The game's scene settings.** A scan of all 12,409 files in the 466 scene packs listed every settings type
  (`trinity_GridStremingGroup` [sic], `trinity_JointPrioritySetting`, `trinity_ModelLodSetting` and so on). A
  flatbuffer dumper reads their fields: a streaming group's load and unload distances are fields 5 and 6, and a joint
  setting holds the joint counts per LOD.
- **Scene file paths.** The game keeps only path hashes, and loose mod files need real paths. The paths came from
  three sources: the packs' names (slashes re-inserted at folder-word boundaries and checked against the pack's own
  hashes); the relative references scene files make to each other (`../t1_gimmick/…`), followed outward from known
  files; and the game itself. With `LARECOMP_FS_UNLIST` holding the target hashes, the game opens those files by path,
  and `LARECOMP_PROBE_STRFN=70080a9a70,1` (`nn::fs::OpenFile`) logs them.

## Roads not yet taken

1. ~~**The last state-machine crowd shaders.**~~ Done in `c7fc883`: a stack-unwinding bug was what held them back
   (`LARECOMP_SHADER_FLAT_LOG=2` and `tools/za/flat_replay.py` found it offline). −0.8 ms of GPU in the crowd route.
2. **The uncapped 10 ms frame.** At 1080p with AO off the GPU is the limit. The biggest remaining passes are the
   G-buffer (2.6 ms) and lighting (1.7 ms). Both are already in the straight-line form; the next step is per-shader
   compiler statistics (instructions, spills, SIMD width) against hand-optimised versions, with rewrites kept local.
   ZA Recomp's own GTAO costs 1.8–2.2 ms and could have a cheaper mode.
3. **In-frame GPU idle time** (about 3 ms a frame at 60 fps): submit the first draws of a large pass sooner, or start
   translating a frame's lists before the game hands them all over.
4. **The render thread:** translation of independent command lists on more than one thread, each into its own command
   buffer.
5. **PGO for players:** in the start screen, as described above.
6. **Battery:** at battery clocks the game's three job threads alone need more than a core each for 60 fps. Without
   less content, the game's own code has to get faster: PGO, guest stacks kept out of volatile memory, and
   devirtualising the scene graph's hot virtual calls.
