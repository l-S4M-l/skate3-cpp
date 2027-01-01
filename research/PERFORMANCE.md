# Performance (branch `optimize`, 2026-11-19)

User (2026-11-19): "optimize the fuck out the game ... multithreading / throw anything at it to make it run better without
effecting functionality"; "aim for idle of around 1000fps ... 1440p at 1k fps"; "do all your work in downtown as thats the hardest
area to run". All work here is HOST (port machinery); no TU3 rule changes.

## 1. Rules for every change

- The 60 Hz simulation stays bit-identical: physics / skater, animation graphs, DMOs, living world, scoring, online lockstep.
  `/fp:strict` on `skate3_core` (PUBLIC, so the viewer and renderer compile with it too) is untouched; no FMA contraction, no
  `/fp:fast`, no reordered reductions. SIMD only where each lane runs the scalar code's operations in the same order.
- Rendering identical: the uploaded data byte-identical (checked), or the fixed-camera pixel diff.
- Parallel work: fixed partitions, fixed merge order.

## 2. Machine and method

- i7-14700K (20 cores: 8 P + 12 E, 28 threads), RTX 4070 Ti SUPER (driver 32.0.16.1047), 64 GB. The user games / streams on the
  same PC and runs RTSS (its hooks show in the profiles): timings are noisy, so runs are interleaved A / B pairs.
- Scene: DownTown, `--living-world` (98 actor instances: pedestrians, cars, AI skaters), standing still at the spawn, 2560x1440,
  uncapped (`SKATE3_HIDDEN_UNCAPPED=1 --max-frame-rate 0`, IMMEDIATE present), hidden + muted, `SKATE3_FRAME_PROFILE=1
  SKATE3_GPU_TIMING=1 SKATE3_RENDER_STATS=1 SKATE3_SWAPCHAIN_IMAGES=8`, 4000 frames, FPS lines after a warm-up.
- Profiler: `tools/perf_sampler/perf_sampler.cpp` (target `skate3_perf_sampler`, not built by default). It suspends the game's
  threads ~1000 times a second, walks their stacks with DbgHelp and writes per-thread exclusive / inclusive function tables and
  collapsed stacks. Names need a PDB: configure the measuring build with `CMAKE_CXX_FLAGS_RELEASE="/O2 /Ob2 /DNDEBUG /Zi"` and
  `CMAKE_EXE_LINKER_FLAGS_RELEASE="/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO"` (same code, plus symbols). System DLLs have no
  PDB: `_NLG_Return2` in vcruntime140 is really memcpy / memset, `vkGetInstanceProcAddr` the NVIDIA driver.
- Equivalence check ("golden run"): DownTown, `--living-world --lw-ai-cast darren_navarette,terry_kennedy,colin_mckay,
  benny_fairfax,dennis_busenitz` (the AI cast is otherwise random per run), a `--script-input ... --script-live` ride (launch,
  ollie, kickflip, 360 flip, steer, heelflip, get off, walk three ways, get back on, ollie; 1300 ticks, one tick per frame) with
  `--pos-trace 1 --parts-trace --offboard-trace --anim-trace` and `SKATE3_SKIN_HASH=1` (new diagnostic: a hash of every skinned
  board / character / living-world actor vertex, logged when it changes). Every line kind must match the unmodified game's run
  in order; load timings, `DMO_FADE` camera distances (the camera follows real frame time) and memory lines are masked. Two runs
  of the unmodified game match each other this way. `--script-input` without `--script-live` runs the script headless during
  loading, so it does not test the frame loop.
- `SKATE3_VERIFY_BOARD_UPLOAD=1` (new diagnostic): compares the renderer's dynamic vertex buffer with the host's stream after every
  upload and the shadow fit's highest vertex with the old full scan; logs `BOARD_UPLOAD_MISMATCH` / `CHARACTER_TOP_MISMATCH`.

## 3. Baseline (main 0da3dce)

DownTown idle, 2560x1440: **~150-165 fps (6.0-6.4 ms a frame)**. GPU 1.5-1.7 ms; the CPU main thread is the limit.

| main-thread section (ms per frame) | baseline |
|---|---|
| frame | 6.0-6.4 |
| sim ticks (amortised; ~3.9 ms per tick, 60 a second) | 1.7-1.8 |
| render (`DebugViewer::frame`) | 3.8-4.0 |
| of it: renderer draw (cull 0.4, record 1.2-1.4) | 1.3-1.5 |
| of it: living-world actor skinning (when posed) | 1.4-1.5 |

Main-thread samples (10 s): physics tick (`DeckLab::tick`, the TU3 solver passes) 26 %; `apply_retail_shadows` 16 % (a max over
all 224k streamed vertices every frame); memcpy of the whole 12.5 MB board / character / actor vertex stream into the frame's
host-visible buffer 11 %; CPU skinning (player + actors) 18 %; `cull_clusters` 8 %; living-world update 5 %; HUD movies 3 %.

## 4. Changes

### 4.1 Vertex stream: skin in place, upload only what changed (renderer / viewer)

- `skin_rigid_vertices_into` / `skin_character_vertices_into` (visual_map.cpp) write into the stream (no per-frame vectors); the
  4x4 transform runs the four matrix rows in SSE lanes, each lane the scalar `transform`'s `((m0*x + m4*y) + m8*z) + m12*w`, and
  the weighted sums the same `p += w * t` per component: bit-identical. The hand search runs only with the HOST hand curl on.
- The viewer skins the board, the character and the changed actors straight into `posed_board` and lists the written ranges
  (`FrameParams::board_vertex_changes`). The renderer notes every draw call's changes into every frame slot and fills a slot with
  the ranges written since it was last filled (merged); a slot with unknown history (first use, resize, buffer re-created, a frame
  without the list) is filled whole. A held presentation keeps the list for the next draw.
- `apply_retail_shadows`' highest vertex: the player's range, then each actor slice's maximum kept from its last skinning (hidden
  slices -1e4), folded in stream order: the same value as the old pass over the whole stream (max with first-wins ties).
- Checks: golden run identical (sim lines + 1300 SKIN_HASH lines), `SKATE3_VERIFY_BOARD_UPLOAD=1`: 0 mismatches.
- Result (two interleaved pairs, ms per frame): frame 6.09 / 5.99 -> 2.36 / 2.43; render 3.83 / 3.77 -> 1.43 / 1.47; actor
  skinning 1.36 -> 0.53; **fps 164.5 / 166.9 -> 425.0 / 412.4**. GPU 1.4-1.5 ms (unchanged work).

### 4.2 Solver passes: the reference VMX lane operations inline (src/joint_solver.cpp, src/contact_solver.cpp)

- The reference backend reached every VMX lane through a function pointer, then the CRT's fmaf (which already uses the FMA3
  instruction: 0.56 ns a call against 0.43 inline; identical bits over 125M cases incl. NaN / inf / denormal operands).
- `SimdOp` (joint and drive passes) runs each vector op's four lanes with SSE + FMA3 doing the reference's own steps (denormal
  flush of operands and result, `-fma(a, b, -c)` for nmsub, `minps` / `maxps` = `(a < b) ? a : b` on flushed words); `FastOps`
  (contact pass) calls the same lane ops inline. A NaN operand takes the backend's functions (NaN payload rules depend on the
  instruction form). Used only when the backend is `reference_*_candidate()` and the CPU has SSE4.1 (FMA3 until section 8)
  (`vmx_reference_fast.cpp`); `SKATE3_SOLVER_FAST=0` / `set_reference_fast_path(false)` for A / B.
- Checks: `skate3_joint_tests` fast_path_identical (18000 random joint / drive / contact passes, 7.2M words); golden run identical.
- Result: physics tick ~3.9 -> ~3.4 ms; fps ~425 -> ~450. The passes stay ~26 % of the main thread (50 Gauss-Seidel iterations
  over every row: inherently sequential).

### 4.3 Culling, player skinning, vertex memory (renderer / viewer)

- `cull_clusters`: 8 fixed contiguous chunks of model groups on the pool, joined in chunk order with keep()'s range rule
  (`SKATE3_VERIFY_CULL=1` compares with one pass, `SKATE3_CULL_THREADS=1` for A / B). cull 0.35 -> 0.15 ms, record 0.59 -> 0.38.
- The player's board and character skin in fixed vertex chunks (`skin_*_vertices_range`); `lround_exact` replaces the CRT
  `lroundf` in the tangent quantisation (x - trunc(x) is exact below 2^22). Skinning 0.52 -> 0.22 ms a frame.
- The dynamic stream sits in DEVICE_LOCAL | HOST_VISIBLE memory when the device has it (`SKATE3_DEVICE_MAPPED=0` = host memory):
  GPU 1.54 -> ~1.46 ms.
- `SKATE3_GPU_PASSES=1`: GPU milliseconds between draw()'s checkpoints. DownTown 2560x1440, 4x MSAA: world opaque 0.91-0.99 ms of
  ~1.45 (pixel-bound: 0.26 ms at 1280x720), shadow cascades + world shadow ~0.2, characters 0.12, post + UI 0.07, present 0.02.
- Result: fps ~450 -> ~495; the frame now waits ~0.5 ms on the GPU fence (OBS capture + Wallpaper Engine share the GPU here).

### 4.4 Load: collision tree, off-board worlds, db.big, TU3 image (DownTown launch -> first frame)

| step | before | after |
|---|---|---|
| collision tree (1545252 triangles) | 1.27 s, one thread | 0.19 s |
| BoardWorld + TrajectoryWorld margin pass | ~1.3 s on the main thread before the first frame | on workers during setup |
| db.big parsed by every loader | ~0.25 s each, many times | once per process, shared |
| TU3 image AES-128 CBC + byte-wise file reads | ~0.4 s before the loading screen | AES-NI, 64 KB reads |
| **launch -> first frame (warm)** | **9.0-9.1 s** (14.4 s cold in the very first baseline) | **6.7 s** |

- Collision tree: each subtree's node count follows from its triangle count, so subtrees build in parallel into their pre-order
  slots, each node running build()'s steps on its own range (nth_element over (centroid, index) with the same total order).
  `SKATE3_COLLISION_BUILD=serial`, `SKATE3_VERIFY_COLLISION_TREE=1` / `static_tree_matches_serial_build()`: DownTown identical
  node for node; collision_contracts checks a 300k-triangle world with tied centroids.
- Off-board worlds: started right after `viewer.collision()` exists; `DebugViewer::hold_collision_changes` makes collision
  changes wait for them, and their sites take them only while `CollisionWorld::generation()` is unchanged (else built in place).
- `assets::shared_attrib_database(path)`: keyed by path, size and write time, parsed by the first caller; AttribDatabase's const
  members keep no caches. The read-only loaders use it (memory unchanged: the audio engines used to keep their own copies).
- `Aes128Decrypt::cbc` uses AES-NI when available (`cbc_portable` = the table code, the fallback and the test reference);
  `skate3::io::read_rest` replaces character-by-character whole-file copies.
- Checks: golden run identical after each; ctest 212 / 212 at fc7f162 (one earlier -j 8 run had `cas_animation_playback`
  fail once: it rewrites one temp file four times; passes alone, in 10 parallel repeats and on main: a pre-existing flake).

### 4.5 Hitches: prop uploads without draining the GPU (renderer)

- A world DMO crossing a fade threshold (opaque <-> `ghost`) or a dropper change re-uploads every prop; the upload did
  vkDeviceWaitIdle, freed and re-allocated GPU memory and waited on the queue twice (a 60 s DownTown ride had 17-45 ms spikes).
  Now `upload_deferred`: the data is staged and the next draw copies it at the start of its command buffer behind a barrier on
  the earlier frames' vertex / index reads; buffers keep their memory while the data fits (1.5x headroom); replaced / staging
  buffers are freed after their frames' fences. The next frame draws the same bytes. `SKATE3_PROP_UPLOAD=sync` = old upload.
- Ride (real time): prop rebuild 3.27 -> 1.13 ms mean, 6.25 -> 3.14 ms max. `--validation` ride: 0 messages.

### 4.6 Render thread (viewer)

- `DebugViewer::Impl::RenderWorker`: a normal frame's `renderer->draw_frame` (cull, record, submit, present) runs on a persistent
  worker while the host computes the next frame. The draw reads `draw_params`, whose lists are copied at launch (UI, ribbons /
  particles, splines, gizmo, labels, debug lines, the stream change list) or change only inside frame(); frame() and every
  DebugViewer call that touches the renderer or those data join the in-flight draw first (process-wide: viewers can share a
  renderer; a viewer that shared its renderer draws synchronously). Capture / screenshot / photo / present-dump / frame-time-log
  frames and the last frame draw on the host thread as before; `presented` counts at launch and is taken back if the draw
  reports no present. `SKATE3_RENDER_THREAD=0` = the old single-thread draw.
- Golden run identical; `--validation` ride 1500 frames: 0 messages. Interleaved A/B: +6 to +15 %.
- Only the host thread joins (2026-12-07, the Swap Skater hover's device lost; user: "hovering over a saved skater in swap skater
  after saving another crashes the game", `vkQueueSubmit(upload) failed (VkResult -4)`). `load_character_swap` joined, and it runs on
  the pickers' worker threads (Free Play / Swap Skater / Call Skater reads, Party Play's, an online player's look): the worker took
  the draw in flight (`in_flight()` cleared), the host's next frame found nothing to join and went on (posed vertices, the draw's
  inputs, the next draw queued) while the render thread still drew; `RenderWorker::run` then set `busy` false with that next job
  still to run, so every later join returned at once, `replace_character`'s upload included: two threads on the queue, device lost.
  Needs a host faster than the render thread (uncapped, vsync on, a visible window: the user's config), so hidden paced runs
  never showed it. Fix: no join in `load_character_swap` (load_bundles reads files alone), `join_render` ignores (and logs
  `RENDER_THREAD a join from another thread is ignored`) a call off the thread that launches the draws, and the worker stays busy
  while a job is queued. Old since the render thread (786d1120, 2026-11-19), not the join-freeze change.
- Check (HOST diagnostic `SKATE3_RENDER_THREAD_DELAY_MS=N`: each draw waits N ms first): Swap Skater, 24 hovers 90 frames apart,
  delay 20, `SKATE3_HIDDEN_UNCAPPED=1`, `max_fps 0`. Old code: the worker took the in-flight draw on every hover, 20+ draws were
  launched over a running one, `vkWaitForFences failed (VkResult -4)`, exit 1. Fixed: two runs, 24 previews each, no stolen join, no draw over a running one, exit 0.

### 4.7 Windows power throttling (EcoQoS)

- Windows 11 runs a window that is not in front (alt-tabbed to OBS, covered, hidden) as efficiency work: E-cores, low clocks,
  coarse timers. The hidden test runs were throttled this way, which is also what made the earlier numbers jump around. The game
  now calls SetProcessInformation(ProcessPowerThrottling) at start-up with execution speed and timer resolution under control
  and off (`SKATE3_POWER_THROTTLING=1` keeps the default). Hidden DownTown A/B: 350-400 -> ~622 fps; physics tick ~3.4 -> ~2.4 ms.
- `optimize-unthrottle.ps1` (notes folder) switches it off from outside for exes without the opt-out (the baseline).

### 4.8 GPU: the stand-in's unused inputs skipped for translated world programs (map.frag)

- map.frag sampled six textures, built a derivative normal basis and looked up the CSM atlas for every pixel; a translated world
  program (native_world, not glass, the lit view) reads none of them. They now run inside `if (subgroupAny(needed))`: a subgroup
  with any pixel that needs them runs them exactly as before (derivatives stay in uniform control flow), others skip them. A
  device without fragment-stage subgroup vote gets the `*plain` build of the same source (`SKATE3_SUBGROUP_VOTE=0` forces it).
- Pixel proof: tick-paced fixed-camera screenshots (`--script-live` with an empty script: the presentation clock follows ticks,
  so two runs of one exe differ by 0 px): plaza, street, high city view, skater: 0 px against the old shader; the plain build
  0 px. `--validation`: 0 messages. World opaque pass 0.97 -> 0.89 ms; GPU 1.53 -> ~1.40 ms; 619 -> 662-678 fps.
- MSAA (a look setting, untouched): 4x 632 fps, 2x 678, off 709 (GPU 1.50 / 1.36 / 1.27 ms): not the lever.

### 4.9 Physics: joint / drive rows with every value in a register (src/joint_solver.cpp, e03d876)

- `kernel::joint_row` / `drive_row` keep a row's lanes in SSE registers for the whole row (VMX reference semantics: denormals
  flushed on operands and results, nmsub = -fma(a, b, -c), min / max as compare + blend, negation as a sign-bit xor) with one
  NaN check per row; a row with a NaN falls back to the per-operation path. MSVC folded a literal zero vector (0 + x -> x,
  fma(a, b, 0) -> a * b), which turned -0 into +0 in one drive impulse: the zero is now opaque (`opaque_zero`, a volatile load).
- `skate3_joint_tests fast_path_identical` (6000 trials x 3 passes, 7.2M words) and the golden run: identical. Physics tick
  2.44 -> 1.05 ms (`SKATE3_SOLVER_FAST=0` for the old path).

### 4.10 Hitches: AI skaters' animation graphs built before they spawn (living_world_system.hpp, e5e54d6)

- An AI skater built its GraphDriver (graph instances, controllers) on the frame it appeared: ~9 ms. The leader graph assets
  load on a worker (`graph_preload_`) and a driver per stance is prebuilt on a worker (`start_prebuild` / `take_driver`); the
  spawn takes a ready one (~0.7 ms) and starts the next. Same driver, same inputs.

### 4.11 Hitches: animation clips prepared on a worker after loading (animation/host, 8cc7c7d)

- `PoseEvaluator::evaluate` decoded (VBR) and copied a clip on the frame the skater first used it: 1.5-3.5 ms spikes on a ride
  (`SKATE3_ANIM_SPIKE_MS=<ms>` prints the steps of every slow `SkaterAnimation::advance`). `StockAnimation::start_warming`
  prepares all 3324 clips on a below-normal worker (~0.5 s, 181 MB); `clip()` decodes outside its lock, so the game never waits
  for another clip. `StockAnimation::shared(root)`: the player's graph and the AI GraphAssets loaded the same banks twice (one
  145 ms load gone), and `AnimationFrames::decode` hands the decode over uncached (each clip was held twice).
- Ride (real time, 60 s): worst frame 20 -> 5.7 ms, frames over 8 ms 2 -> 0; private memory +154 MB. `SKATE3_ANIM_WARM=0`
  keeps the old way; `SKATE3_ANIM_WARM_TRACE=1` prints the warm-up.

### 4.12 Load: BIG lookups, dropper models, world cells, file reads (4155981)

- `BigArchive::find`'s case-blind passes lowered a copy of every entry name per lookup (two thirds of the dropper models' load
  time): compared in place now, same passes and results.
- The 119 dropper catalogue models decode on workers up front; the palette loop takes them in catalogue order (notes, skips and
  failures print as before).
- `WorldArchive::for_each_asset` reads and decompresses cells on workers (8 ahead) and visits them in cell order; the in-game
  callers drop its stats, so `conflict_stats=false` skips hashing every payload. World DMO scan 283 -> 154 ms.
- 20 load-path reads (animation banks, state graphs, audio packs, TU3 image scans, saves) went through `istreambuf_iterator`
  byte by byte: `io::read_rest` (64 KB reads, the same bytes).

### 4.13 Load: the collision chain beside the visual chain (debug_viewer.cpp, 8817eee)

- After the district decode the steps ran one after another: collision tree (~130 ms), collision render mesh (~26 ms),
  fingerprint (~59 ms), then park palette, world materials (~215 ms) and the visual map (~210 ms). The collision steps read only
  the collision asset, the visual steps only the visual map: the collision chain now runs on a worker beside the visual chain and
  is joined before the renderer step (`LOADING collision chain ...` line).

### 4.14 Load + hitches: the off-board BoardWorld built in parallel (offboard_contacts.cpp, 53ee03f)

- After the world loaded the main thread waited ~360 ms for the prebuilt BoardWorld (610 ms on one worker); the dropper world
  copy rebuilds it in the background whenever props change. Per-triangle validity, bounds and centres now fill in fixed chunks;
  the triangle hierarchy's top halves build on their own threads into pre-sized nodes numbered as the serial pre-order build.
  `skate3_board_world_split_tests` builds a 300k-triangle world both ways (`BoardWorld::set_parallel_build`): identical
  `structure_fingerprint()` and line candidates. Build 610 -> 220 ms, wait 360 -> 0 ms (`LOADING board world` lines;
  `SKATE3_BOARD_BUILD=serial` for A/B).

Load timeline now (golden DownTown run, warm, `LOAD_TIMING`): loading screen ~1.3 s, world loaded ~3.95 s, first frame
~4.55-4.65 s (interleaved A/B; it was ~5.5 s before 4.12, 7.2 s on main).

### 4.15 GPU: the static world shadow map kept while its inputs are unchanged (vk_renderer.cpp, 03e7183)

- From the Skate 2 Rust port (section 7). `record_world_shadow_pass` draws depth only from the map vertices with one caster
  transform and the fitted draw ranges; the fit (827FCC60 / 827FB200) is texel-snapped, so an idle camera gives the same inputs bit
  for bit. A pass whose caster transform, ranges, map geometry generation, pipeline and image equal the last recorded pass's keeps
  the image (still in DEPTH_STENCIL_READ_ONLY_OPTIMAL); map uploads / releases and the image's creation / destruction invalidate it.
- Idle DownTown: 1966 of 1999 passes kept (`WORLD_SHADOW reuse:` line), pass ~0.08 -> 0 ms, GPU 1.40-1.45 -> 1.39 ms, ~686 -> ~698 fps.
  Fixed-camera tick-paced stills (plaza, street, high view, skater): 0 px against `SKATE3_WORLD_SHADOW_REUSE=0`.

## 7. The Skate 2 Rust port's optimizations, compared (user request 2026-11-19)

Three read-only passes over `Native build\skate 2 rust rewrite` (renderer, frame loop / sim threading, loading / streaming; its own
evidence docs `docs/evidence/performance-*.md`). What it does, and where this port stands:

| Rust port | this port |
|---|---|
| World shadow: caster selection, a recorded bundle and the resolved image kept while the light rows are unchanged | adopted (4.15) |
| Sim on its own thread, strictly lock-step with the window; presentation interpolation (`DoSimRestore`) | render thread overlapping the next frame (4.6); pose interpolation already |
| Map encode split into runs on rayon workers; selection cached per view matrix; island run merging; state elision | cull over 8 threads on the render thread (4.3, 4.6); the frame is GPU-bound, so CPU-side recording savings do not raise fps |
| GPU skinning (bone palette per character) | CPU skinning in place into mapped memory (4.1, 4.3): ~0.11 ms of actor skinning per frame now |
| mimalloc as the global allocator (-11..-14 % tick) | allocator ~0.06 ms per frame here, spread over many sites (largest ~3 us per tick): not worth a new dependency and the pointer-order risk to the golden run |
| `target-cpu=x86-64-v3` so `mul_add` is an instruction | CRT `fmaf` ~2-3 % of the main thread's busy time; the solver kernels already use FMA3 intrinsics (4.2, 4.9); a global /arch:AVX2 would drop pre-AVX2 CPUs |
| XInput: an empty slot is not polled again for 1 s | already (pad_manager.cpp `empty_slot_retry`) |
| Async loads delivered at a fixed later tick; resident collections prefetched on workers | AI graphs / clip banks / board worlds prebuilt on workers (4.10, 4.11, 4.14) |
| Unchanged-frame skipping and present pacing (show each new tick once, evenly spaced) | not adopted: every frame here is a new interpolated pose; it is frame pacing, not throughput |
| Loading: one rayon pool for stream loads, textures kept as BC, uploads from the loader worker, append-only mesh arena | stream reads / decode on their own threads (4.4, 4.12); character textures keep the game's stored formats already (`CHARACTER_TEXTURES ... stored with mips`); uploads stay with the renderer (texture upload ~0.42 s of the load is the next candidate) |
| No mmap, no on-disk caches, no memory budget | the same (and converted caches are not allowed here) |

Not about speed but worth noting: its wgpu-hal patches treat a lost full-screen-exclusive mode and an acquire-fence timeout (covered or
minimised window) as "reconfigure" instead of device loss.

## 5. Result (DownTown, 2560x1440, living world, idle; both exes with power throttling off, interleaved)

| | unmodified (main 0da3dce) | optimize |
|---|---|---|
| fps | 326.9 / 326.5 | **668.7 / 670.0** |
| frame (main thread) | 3.05 ms | 1.49 ms |
| launch -> first frame (warm) | 7.2 s (10.1 s on a colder run) | **5.6-5.7 s** |
| **final (after 4.9-4.15), fps** | 324-328 / 324-327 | **689-693 / 712-719** |
| **final, launch -> first frame** | 7.34 s / 7.34 s | **4.70 s / 4.61 s** |

With Windows' throttling on (another window in front, or the hidden test runs) the unmodified game ran ~150-165 fps there.
A real ride (60 s, real time) on the optimize build: median frame 1.6 ms; the frames that run a physics tick ~2.4 ms longer.

## 6. Where the time is now, and what is left

- GPU ~1.35-1.4 ms (world opaque ~0.89): the limit. Cheaper further without changing a pixel is hard: the world pass is one
  uber-shader holding all 73k lines of translated TU3 world programs; a depth pre-pass or front-to-back order would change which of
  two exactly equal depths wins (coplanar overlaps), and per-program pipelines can change the driver's FMA contraction.
- Physics tick ~1.05 ms since 4.9 (was ~2.4 ms).
- Load: Vulkan instance + swapchain ~0.4 s (driver and overlay layers), district read + decode ~0.8 s (~300 MB read), texture
  upload ~0.42 s, world materials ~0.2 s and the visual map ~0.2 s (now beside the collision chain), before the loading screen:
  TU3 image LZX ~0.15 s, the pedestrian clip bank, the crossbar tables scan, UI textures. Muted runs also load the FE sounds from
  the decoded WAV folder; with sound on the audio engine path is used, so that is a test-run cost only.
- Loading-screen smoothness: one gap of ~360 ms without a loading frame (`LOADING presentation max_gap_ms`).
- Harness: `optimize-run.ps1` restores `-Env` values after each run (before, a value leaked into later runs of the same call).
  The render thread's one-off `WORLD_SHADOW` line can splice into a `TRACE` line (stdout from two threads): gcmp then reports
  TRACE + WORLD_SHADOW; de-interleaved the values are equal.

## 8. Processors without FMA3 (2026-12-23, branch `old-cpu-fma`, from the Community Edition)

Every fast solver path (4.2, 4.9) asked for FMA3; without it the passes went back to the per-lane backend calls, and the C library's `fmaf` is software on
such a processor (Intel Core before 2013's 4th generation, AMD before Piledriver). `SKATE3_TEST_NO_FMA3=1` gives the same on any PC: the solver's own flag
off and `_set_FMA3_enable(0)`, so the C library's sin, cos, pow and the rest take their older forms as well.

One tick at University's spawn, hidden, Easy, 640x360, `SKATE3_FRAME_PROFILE=1` (`ticks` over the ticks in it), i7-14700K, ms:

| | preset `game` | playtest exe |
|---|---|---|
| no FMA3, before (`SKATE3_SOLVER_FAST=0` too) | 12.5 | |
| no FMA3 | 3.2 | 2.3 |
| FMA3 | | 1.5 |

- `once_rounded`: the product of two floats is exact in double. The sum is not, and rounding it to double and then to float gives another float than one
  rounding only if the double lies exactly half way between two floats, or below the smallest normal float. Those cases (rare) go through `sum_to_odd`:
  what the sum lost is worked out exactly, and an inexact sum with an even last bit moves one step towards it.
- Same bits: `once_rounded_identical` (tests/joint_solver_tests.cpp) holds it against the instruction, `fast_path_identical` runs both ways.
- `fmaf` can only be replaced in the playtest exe (the C library built in); the preset `game` (shared C library) keeps the slow one, which is not
  exact either (sign of a zero after an underflow): there a ride without FMA3 can drift in the last digits, in the playtest exe it does not.

## 9. Objects that touch (2027-01-01, by Daytryan, from the Community Edition)

Objects that rest on or press against each other stay awake, and every step solves their contact rows 50 times. A row now runs on four lanes with every value in
a register (`contact_row`); with FMA3 under the processor's own flush to zero (`QuickRow`). The results are the same bit for bit: a row with an underflow or a
NaN is done again the old way. `quick_rows_identical` (tests/contact_solver_tests.cpp) holds 60,000 made-up passes against the reference.
Daytryan's numbers in the Community Edition: 126 to 24 ns a row, a pile of 12 objects 7 to 116 FPS. Not measured here.
