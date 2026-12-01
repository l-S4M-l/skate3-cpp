# World streaming and texture GPU memory (running log)

Skate 3 Xbox 360 TU3. Branch `world-streaming` (worktree `..\skate3-world-streaming`, build `.TESTING BUILDS\builds\world-streaming`,
launcher `.TESTING BUILDS\world-streaming.bat`). Labels: RECOVERED (read in TU3 code or data), INFERRED, PROVISIONAL, HOST (port
policy). Base-XEX/TU3 identity warning unchanged (PROJECT_MEMORY.md). IDA work on the copy
`research/private/tu3/symbols/sk83_tu3-stream.i64` (scripts `stream_dump.py`, dumps in `stream/s1..s3`). The detailed decompile
report from 2026-11-10 is in the side-session notes folder (`world-streaming-tu3.md`); the essentials are copied below.

The sibling session `cull-lod` does frustum culling and LOD selection on the draw side; this log covers texture memory and streaming
(loading / upload). Section 6 lists what the draw side needs from here (the proxy world).

## 1. Status (2026-11-10)

Done:
- The district itself is read from the retail world stream at run time (section 8, 2026-11-10 second step): geometry, materials,
  lightmaps, vertex frames, collision, grind rails, the start and the sky come from `content/worldDIST_<map>.big` (or the DLC pack holding
  the world), with no `.skate`, no `.s3frames` and no index cache. A map path `<District>.skate` only names the district; the file
  need not exist. The converted `.skate` is a HOST fallback behind `--skate-package`.
- World textures come from the game's own world streams, not from the converted `.skate`: the stored format (DXT1/3/5, DXN, 565,
  8888, 8) with every stored mip, as Vulkan BC1/2/3/5, R5G6B5, B8G8R8A8, R8 images.
- TU3's texture stream: every district texture's Pres copy is resident; the Tex stream's high-resolution copies (cube maps included)
  stream in for the 4 nearest 100 m Tex cells around the focus (the skater), each cell read whole on a background thread when it is
  requested, uploaded inside the next frames' command buffers (8 MB per frame budget) and swapped per frame-in-flight descriptor set.
- Teleports (the focus jumps over 100 m in a frame) and the first frame do TU3's blocking focus load.

- The world's water model (section 13): Industrial's sea by the docks (the ocean, its building reflections, the ships and boats on
  it), DownTown's and University's far sea planes and tree walls, read from the world row's water fields like the sky.

Not done / next: section 7. What still needs converted or `private/` files: section 9.

## 2. TU3 data (RECOVERED from the University / DownTown archives)

### 2.1 Streams and cells
`data/content/world/stream/DIST_<D>/` in `worldDIST_<D>.big` holds three streams, each `<D>_<S>.xmm/.xsm/.xss/.xst` plus
`c<S>_<x>_<z>_high.xsf` cells (+ `c<S>_Global.xsf` for Pres and Sim):

| stream | type id | role | University cells | grid |
|---|---|---|---|---|
| Pres | 0 | render: models + their textures | 231 + Global (6.6 MB) | 100 m squares, centres 50 + 100k |
| Sim | 1 | collision / simulation | 230 + Global (0.1 MB) | as Pres |
| Tex | 2 | high-resolution textures | 172 | 100 m squares, centres 100k |

Each cell file (SFIL) carries its own copy of every asset it needs (University Pres: 7,736 slots, 2,665 unique assets; Tex: 6,427
slots, 689 unique; 0 conflicting copies), so a cell load is one contiguous read.

### 2.2 Stream map files (RECOVERED layouts, big-endian; `parse_stream_collections`, rx2_world.cpp)
- `.xmm` 24 B: `MMAP`, 3, 0, stream hash, 0, 0.
- `.xsm` (`CMAP` v3): 32-byte header (count at +16), 104-byte entries `{id u64, parent u64, 128, memory size u32, asset count u32,
  name[64]}` (Global first).
- `.xss` (`CSPA` v3): 24-byte header (count at +16), 80-byte entries `{id u64, flag u8 (+7), cell AABB min vec4, max vec4, content
  AABB min vec4, max vec4}`. The cell AABB is the 100 m square; y is degenerate (217.87 in University).

### 2.3 Textures: Pres twins and Tex copies
- Every one of University's 689 Tex textures has a Pres texture of the same name (`0x<16 hex>.Texture`) at 1/4 or 1/8 the width,
  often 565 where the Tex copy is DXT1 (e.g. 32x32 565 vs 256x256 DXT1), with its own mip chain. Width ratio / mip counts
  (Pres levels, Tex levels): (8, 6, 9) 240, (4, 6, 8) 211, (8, 5, 8) 153, (8, 4, 7) 56, (8, 7, 10) 22, (2, 7, 8) 6, (4, 8, 10) 1.
- The converter (`prepare_hawaiian_dream.py`) keeps the larger copy of each name, so the `.skate` holds the Tex copy for those 689.
- Pres: 2,046 textures (1,321 DXT1, 573 565, 140 8888, 12 DXT5), 1,272 with no mips (lightmaps and the like: TU3 samples level 0
  only; the old path generated box mips for all of them). Tex: 689 (540 DXT1, 127 DXT5, 14 565, 8 8888), 7-10 levels each.
  All tiled, all power-of-two, mip_min 0. 11 cube maps (6 Pres, 5 Tex).

### 2.4 Xenos texture layout (`xenos_texture.cpp`; RECOVERED by data where stated)
- Base level at the BaseResource start, slices aligned to 4 KiB, pitch = the fetch pitch aligned to 32 blocks, rows aligned to 32.
- Mips at fetch w5 >> 12 pages from the BaseResource start (RECOVERED: equals the base slices' size for every stored texture), each
  level padded to `next_pow2(base) >> level` and 32 x 32 blocks, slices aligned to 4 KiB, faces consecutive per level.
- Packed tail (`packed_mips`, fetch w5 bit 11): from the first level whose shorter side is <= 16 texels, all levels share one region
  padded to that level's pow2 size and at least 32 x 32 blocks (RECOVERED: a fixed 32 x 32 tile undercounts the non-square 8888
  textures, e.g. 16x64 = 8 KiB); positions as Xenia's GetPackedMipOffset.
- Fetch swizzles (fetch w3 bits 1-12, RECOVERED, all 2,735 University textures): 565 `0xA0A` (R <- bits 11-15, B <- bits 0-4,
  A = 1) = Vulkan R5G6B5_UNORM_PACK16; 8888 `0x60A` (R <- byte 2, B <- byte 0) = B8G8R8A8_UNORM; DXT1 / DXT5 `0x688` (identity) =
  BC1_RGBA / BC3. So the chosen formats sample exactly what Xenos returns; no view swizzle is needed (k_8 is replicated as the
  converter did; none in the world streams).
- Checks (`skate3_xenos_textures`, University): all 2,735 layouts equal their BaseResource sizes; level 0, rows flipped like
  map_writer, decoded with the reference decoder is byte-identical to `University.skate` for 2,045 / 2,046 textures (the other,
  `0x2c70170a00060009` 16x16 Pres, differs in 138 bytes: not investigated); all 2,072 uncompressed tail levels of 16+ texels match
  the 2x2 reduction of the level above best at the computed position; 263 of 363 levels whose mean error exceeds 12 correlate >= 0.9
  with that reduction (an authoring filter other than a box), the rest are 1x1 / 2x2 levels.

## 3. TU3 code: how the world streams (RECOVERED unless marked)

- `cGameAssetManager` (Update 82477A68) owns a `cAssetStreamSystem` with one `tStreamFocus` per stream type (sub_824783E8 adds Pres,
  Sim, Tex at the same point). Stream type names: off_82FDF400 -> "Pres", "Sim", "Tex".
- Focus: every frame the local player's controllers call `cGameAssetManager::MoveStreamFocus` 824787E8 with mask 255 (all three):
  `Pres_LocalPlayerStreamerController::UpdateStreamer` 8272AA88 (the local player's presentation entity),
  `Sim_LocalPlayerStreamerController::UpdateStreamer` 8272AB80 (the skater actor). Scene-controlled streaming (ICE / replay,
  `User_ICESceneManager::StreamerControlConnect` 82674560, sub_8272AC10) uses the camera instead.
- `cAssetStreamSystem::MoveStreamFocus` 8247C100 marks the focus dirty on any change (no distance threshold).
- Cell of a point (sub_8247D9B0): S = the cell width from the .xss, O = S/2 - |first min x| % S (cStreamFile::Update 8247CE58);
  `idx = floor((p - (O - S/2)) / S)`, name coordinate `idx * S + O`, name `c%s_%d_%d_high`.
- Neighbour lists, built once per stream (sub_8247CB80): every cell whose AABB (the octree box = the record's first box, the cell
  AABB, sub_8247C888) overlaps the cell centre (record +80) +- (R - 5) m in x / z (+-8000 in y), R = {200, 100, 100} for
  {Pres, Sim, Tex} (image 0x8225185C, read from tu3-mapped.bin). University: Pres 5x5, Sim 3x3, Tex 3x3 for interior cells.
- `cAssetStreamSystem::FindCollections` 8247B3A0: the focus cell's list sorted by distance (sub_82476240 on the float at +12;
  INFERRED: squared XZ focus-to-centre), cut to the nearest 4 for Tex. So the Tex set is the 2 x 2 block of Tex cells around the
  focus (200 x 200 m), changing when the focus crosses a Tex cell's centre line.
- Diff (sub_8247DCF0): ids new to the list -> `AddLoadRequest(distance, streamOrder)` 8247AA88, ids dropped -> `AddUnloadRequest`
  8247AC48; each cancels a pending opposite request. `streamOrder = z / 10 + 10000 x` (record +96, sub_8247C888).
- `UpdateAssetStreamManager` 82479C30: one request per call, only when nothing is in flight; in gameplay unloads first (Pres, Sim,
  Tex; front of the stream-ordered vector) then loads Sim, Pres, Tex, nearest first (`LoadBestCollection` 824798C8).
- Teleport / world load: `StateLoading::DoTeleport` 82706F50 -> the blocking pump sub_828A3708 (MoveStreamFocus, then
  UpdateAssetStreamManager + sub_8247A4B8 with SleepEx(1) until `IsStreamFocusLoaded` 82478970 -> sub_8247C230: every non-Tex
  wanted cell loaded, for Tex at least one).
- Resident: the `_Global` collections (not in any neighbour list). The proxy stream (`content/proxy<District>_100_Proxy.big`,
  `cProxyWorldManager` sub_8247E3D8, tick sub_8247E520): a Pres-only low-detail stream on the same 50-grid, loaded whole (INFERRED:
  resident for the district, the world seen beyond the 5 x 5 Pres cells).
- Collision streams at 3 x 3 (100..150 m reach) while visuals stream at 5 x 5 (200..250 m).
- Memory gate (sub_8247A4B8): when the "StreamerGFX" heap has under 0xA00000 bytes free it re-evaluates every Pres focus
  (meaning INFERRED).
- Open (PROVISIONAL): the buffer[180] scheduling mode's trigger; `sub_82864C40(largeLoadRadius)` (which teleports show a loading
  screen); where `_Global` and the proxy load.

## 4. The port (what is implemented)

Code:
- `assets/xenos_texture.{hpp,cpp}`: `extract_xenos_texture` (untile, byte swap, all stored levels and faces), `flip_texture_rows`
  (block-exact BC row flip), `decode_texture_level` (CPU fallback / tests), `xenos_texture_layout`.
- `assets/rx2_world.{hpp,cpp}`: `WorldArchive::index_slots` (slot headers only, range reads), `read_asset` (one copy, optionally the
  CPU section only), `read_cell`, `read_stream_file`, `parse_stream_collections`; `BigArchive::read_range`.
- `assets/world_district.{hpp,cpp}`: `load_district` (section 8), `resolve_district_start`, `converter_texture_name`.
- `assets/world_texture_stream.{hpp,cpp}`: `WorldTextureStream(archive, resident textures)`: the cells from the Tex `.xss` / `.xsm`
  (1 ms), TU3's selection, one background loader thread that reads a requested Tex cell whole and decodes its textures (those whose
  name is a district texture of the same shape), one request per poll, unloads first, nearest load first; `load_focus_blocking`.
  No slot index and no cache file (the 2026-11-10 first step's `index_slots` + `.s3wsi` cache are gone).
- `renderer/vk_renderer.cpp`: originals uploaded as their own format with their own levels (no blits); `stream_map_texture` /
  `flush_streamed_textures`, cube copies into their environment slot (binding 3); a cube map without an RGBA strip gets a white
  2D stand-in; streamed images sub-allocated from 64 MB device-local blocks; one map descriptor set per frame in flight, written
  after that frame's fence; `textureCompressionBC` enabled when supported (else CPU decode to RGBA8, same mips).
- `viewer/debug_viewer.cpp`: `find_district_stream` (base: `content/worldDIST_<stem>.big` under `--game-data`'s parent,
  `private/game-data`, `../skate 3 data/game/data`, `../data`; else the DLC pack with `DIST_<stem>` / `<stem>`), `map_available`,
  `load_native_district` (the last district kept for a reload / CAS visit), blocking focus load after the upload, per-frame poll
  with the focus at the skater body (`set_stream_focus` overrides), teleport = a jump over 100 m in a frame. The collision tree and
  the decoded district are cached by the archive's path, size and time.
  - The focus is the skater, not the board (branch stream-focus, 2026-11-17). The viewer's default focus, `skater_body_id`, is the
    board's body in the deck viewer. The host now sets the focus every frame to `local_skater` in tools/deck_viewer/main.cpp, the
    rule the living world already used: the board while the skater is on it or within 1.5 m of it, otherwise his COM minus 0.9 m.
    TU3 streams around the local player's presentation entity (8272AA88), and the board is not that entity.
  - The bug it fixes (user's clip, a career race in a long ditch): the board ran off after a bail or runout. The full-detail Pres
    cells and the Tex cells followed the board, so the skater stood in the proxy world: white unlit ground, coarse walls and
    blurred textures. Getting back on snapped the focus back as a teleport.
  - Check: the hidden chord bail (`STREAM_FOCUS` lines) moves the focus to the body 80 ticks after the bail, once the body is
    1.5 m from the board, and back to the board at the respawn.
- `viewer/examples/world_directory.hpp` (`WorldDirectory::map`) and the deck viewer's travel checks (skate.Park, Party Play, the
  Challenge Map) accept a district whose world stream exists and whose `.skate` does not.
- `tools/deck_viewer/main.cpp`: `--skate-package`, `--no-world-textures`, `--no-texture-streaming`, `--stream-path X,Z:X,Z:...`
  (+ `--stream-speed`, `--stream-height`; HOST test: the camera and the focus fly a polyline), the fixed / debug camera as the focus.
- `assets/tools/district_check.cpp` (`skate3_district_check <data> <District> MAP.skate --native | - --start | - --tex-scan`): the
  native district against the package field by field, the start alone, the Tex stream read whole.
- `SKATE3_FRAME_TIMES=<csv>`: per presented frame: frame interval, bytes uploaded by the stream, streamed MB, loaded Tex cells.

HOST decisions (labelled):
- Collision (Sim) stays fully resident: every Sim cell is read at load (University 231 cells) and the physics world is built once;
  TU3 streams Sim at 3 x 3 cells. Streaming it would save little (Sim totals 27 MB for University) and risks the "correct everywhere
  the skater can reach" rule.
- Geometry stays resident: every Pres cell is read at load; dropping far Pres cells without TU3's proxy world would empty the
  horizon; the proxy is LOD work (6). The reading is per cell already (cells are whole contiguous files, `District::sources` keeps
  each mesh's model asset and first cell), so cell residency needs only the draw side and the proxy.
- Resident textures = every district texture's Pres copy (TU3 keeps a cell's Pres textures with its 5 x 5 Pres cells; the port
  keeps all 62 MB because the geometry is all resident).
- Upload budget 8 MB per frame; teleport threshold one cell (100 m) per frame.

## 5. Measurements

Machine: RTX 4070 Ti SUPER, hidden runs at 1600x900, 4x MSAA, other sessions' viewers often running at the same time (hidden runs
presented at ~15-30 fps). "before" = the branch's first build (main 1363d6b), "after" = this branch. Scratch logs:
the session scratchpad `runs/`.

### 5.1 Texture GPU memory and load time

| | University before | University after | DownTown before | DownTown after |
|---|---|---|---|---|
| `texture_gpu_mb` (VISUAL_MAP, all map + character textures) | 1160 | 242 | 1400 | 257 |
| of which district textures (resident Pres copies + mips) | ~980 (RGBA + box mips) | 62 (+ 8 streamed) | | 82 (+ 14 streamed) |
| GPU texture upload phase | 1997 ms | 451 ms | 2362 ms | 530 ms |
| map pipelines | 478 ms | 206-544 ms | | |
| `load_ms` (viewer load, warm file cache, no validation) | 6049 | 3835 | 7481 | 4502 (cached index; 8469 on the first cold open, 5.4) |
| first focus (4 Tex cells) blocking load | - | 98-111 ms (79 textures, 8 MB) | - | 179 ms (240 textures, 14 MB) |

The remaining ~178 MB in University's 242 were the other 452 textures, RGBA + box mips: mostly the park / dropper palette models
(~355 textures), then the character, board and their material maps (~97); section 10 moves them to the game's originals too
(University texture_gpu_mb 220 -> 96). With `--validation` the map pipelines take ~1.8 s (the layer re-validates the large map shaders) in
both builds: time only without it.

### 5.2 Pixel diffs at fixed cameras (University, `--fixed-camera`, 240 frames; the focus is the camera)

Noise floor: the same build twice at spot A: identical (0 differing pixels). Columns: mean absolute difference (0..255, RGB), pixels
differing by more than 8 / 32 in any channel, PSNR.

| spot | before vs after (streaming) | before vs after with Pres copies only (`--no-texture-streaming`) |
|---|---|---|
| A ground level at the spawn, (285,77,-425) -> (260,73,-405) | 2.23, 7.85% / 0.86%, 32.7 dB | 2.79, 10.95% / 1.45%, 31.1 dB |
| B elevated distance view, (294,160,-432) -> (150,80,-650) | 3.99, 13.45% / 2.30%, 27.6 dB | |
| C hillside 700 m from the spawn, (-380,234,-868) -> (-430,224,-912) | 1.54, 2.97% / 0.62%, 31.3 dB | 2.72, 9.24% / 1.04%, 28.1 dB |

Where they differ: alpha-tested foliage (now the game's own alpha mips instead of box-filtered ones), glass reflections (the
environment cube maps now sample their original mips), and fine grain on surfaces seen at an angle (original mips are sharper than
box mips). Level 0 itself is the same data (byte-identical before GPU decode, 2.4); BC decoding on the GPU differs from the converter's
truncating CPU decode by a level or two. Streaming brings the near textures back to the full-resolution copies: spot A without the
stream (Pres copies only) is visibly blurrier and further from the before image.

### 5.3 Riding (HOST test `--stream-path`, the camera and the focus fly a polyline at 30 m/s, 1/60 s per presented frame)

University `294,-432:400,-200:400,300:100,300:0,-150` (1.55 km, 3,150 frames), DownTown `-254,32:300,32:300,600:-300,600`
(1.7 km, 3,450 frames, 60 m above the spawn). `SKATE3_FRAME_TIMES` CSVs; frame interval statistics after the first 5 frames; a spike =
over twice the median and the median + 20 ms. The hidden runs presented at ~30 fps (34 ms) with other viewers on the GPU.

| run | median / p95 / p99 / max frame (ms) | spikes | stream main-thread ms (mean / max) | upload frames, max per frame, total | texture GPU MB over the run |
|---|---|---|---|---|---|
| University, streaming | 33.8 / 34.9 / 37.4 / 60.7 | 0 | 0.009 / 0.67 | 37, 7.8 MB, 67 MB | 245 .. 263 |
| University, Pres copies only | 33.7 / 34.4 / 34.9 / 61.6 | 0 | 0 / 0.02 | 0 | 241 |
| University, old RGBA path | 33.7 / 34.3 / 34.8 / 52.8 | 0 | - | 0 | 1147 |
| DownTown, streaming | 33.6 / 34.5 / 35.1 / 50.8 | 0 | 0.007 / 0.24 | 48, 6.8 MB, 113 MB | 262 .. 278 |
| DownTown, old RGBA path | 33.7 / 34.7 / 35.4 / 53.2 | 0 | - | 0 | 1394 |

University: frames that record an upload average 34.3 ms against 33.9 ms for the rest (worst 36.8 ms, under the run's own p99);
71 cell changes, background cell loads median 37 ms, max 98 ms (off the main thread). DownTown: 97 cell changes.

Validation (`--validation`, 900 frames riding the same paths with streaming): 0 validation messages on University (19 stream
changes) and DownTown (18). ctest 163 / 163 (162 + `xenos_textures`).

### 5.4 Load with the stream index cache (DownTown) - superseded

Cold first open: index 3,550 ms (13,700 slot headers scattered over the 843 MB archive). Warm file cache: 150 ms. From
`private/world-streaming/DIST_DownTown.s3wsi`: 61 ms (names 0.9 ms). `load_ms` 4,502 (before: 7,481).
Second step: the index and its `.s3wsi` cache are removed. The resident textures come with the district read (whole cells,
sequential: section 8), and a Tex cell is read whole when it is requested; nothing but the `.xss` / `.xsm` is read up front
(University 1 ms). The old cache files were moved out of `private/world-streaming/` (session scratchpad `old-s3wsi/`) and nothing
reads or writes that folder any more.

### 5.5 Teleport

Go To Marker 800 m south (`--marker-preset 400.2,6.6,363.0,0 --marker-test 999999,300`): Actor::Teleport, the focus jumps, the
blocking focus load loads the 4 new Tex cells (+200 textures, -79) in 155 ms (TU3 shows its loading state here), then play continues.

Challenge Map travel University -> Downtown > Aletown (hidden, `--mission-entry-input 100:pause,130:select,170:tab_next,190:tab_next,
220:select,260:select,300:select --frames 700`): MISSION_MAP loading DIST_DownTown, the district reload opens DownTown's stream
(cached index 60 ms, 2,792 / 2,792 textures replaced, resident 82 MB), first focus at the map spawn (4 cells, 131 ms), then the
Aletown placement is a focus jump: blocking load of the Aletown cells (+278 / -240 textures) in 246 ms; exit 0; the same run with
`--validation`: 0 messages in all three viewers (University, the loading viewer, DownTown). Arrival screenshot in the scratchpad
`travel/d.png`. HOST inefficiency: the spawn-cell load is wasted when a location teleport follows (the host could pass the
destination as `stream_focus`).

Retire clock check (after the switch to counting submissions): a 900-frame `--validation` ride at 40 m/s with 26 stream changes:
0 messages.

### 5.6 Native district vs the package (second step; the same exe, `--skate-package` for the package; no .skate file for native)

- Physics: the 37-script harness (tools/deck_viewer/scripts, hidden, University, Easy, `--frames 5`, `--advance-ticks 60` where the
  header says) plus 2 more (offboard_gestures_roll, the Easy ledge grind trick_matrix/ledge1504_cases x_n_70_0): 40 / 40 identical tick
  lines up to SCRIPT_DONE (39 identical to the end; spin180_22 adds one RESPAWN checkpoint line at tick 348 after SCRIPT_DONE at 330
  in the package run, a post-script tick count that depends on presented frames). Grinds were entered in 4 scripts (boneless,
  x_n_70_0, handplant, wipeout_bad_landing), identically. All exit 0, 0 validation messages.
- Collision: `decoded_fnv64` identical (University b55b2ddd9b1c96d1, DownTown 5ab72934e15f16ab, Industrial 44c325565c66b193).
- Pixel diffs (fixed camera, 240 frames; mean / max / pixels > 8): University A 0.005 / 9 / 0.00 %, B 0.083 / 34 / 0.14 %, C2
  0.007 / 64 / 0.00 %: the environmentsimple frames (8.2). Industrial at a fixed camera (-95,3,-132 -> -80,1,-146) 0.031 / 65 /
  0.00 %; DownTown (-262,44,40 -> -240,40,25) 0.014 / 40 / 0.00 %. Spawn views (follow camera, 200 frames): DownTown 0.078 (the skater's outline only: idle phase), Industrial 0.805 (foliage
  and ground: the follow camera moves with the skater's wall-clock idle, which the fixed camera rules out).
- Memory after the load (`LOAD_MEMORY`, two runs each): University private 1956 MB native vs 2031 package, peak working set
  1565 vs 1690 MB; DownTown 2258 vs 2286, peak 1811..1827 vs 1950..1959 MB (both paths keep one decoded district for reloads).
- Load (`load_ms`, warm file cache): University 3304-3744 native vs 4013-5023 package; DownTown 3908-4455 vs 4644-5248;
  Industrial 3622 vs 3424-3534 (its 1,216 Sim cells are many small reads; the first native run also paid a one-off 13.9 s
  map-pipeline compile: Industrial's single environment cube is a new descriptor layout for the pipeline cache). District read: University 236 MB in 334 ms, DownTown 307 MB in 415 ms, Industrial 171 MB in 842 ms (1,216
  Sim cells).
- Texture memory: University `texture_gpu_mb` 223 native vs 241 package (the package uploads its cube maps' RGBA strips in the 2D
  pass too); DownTown 247 vs 256.
- Rides (as 5.3, native): University median 33.6 ms, p99 34.7, max 53.8, 0 spikes, stream main-thread max 0.25 ms, 38 upload frames
  (max 7.8 MB), texture memory 228..245 MB; DownTown 33.9 / 35.4 / 52.1, 0 spikes, max 0.34 ms, 48 upload frames, 254..269 MB.
- Validation rides (900 frames, native): University and DownTown 0 messages.
- Teleport (Go To Marker 800 m, native): blocking focus load 120 ms (+200 / -81 textures).
- Challenge Map travel University -> Downtown > Aletown with no .skate file anywhere (`--validation`): DownTown read from its stream
  (307 MB in 415 ms, the same collision fingerprint), first focus 145 ms, the Aletown placement's blocking load 218 ms (+279 / -241);
  exit 0, 0 validation messages in all three viewers.
- Every other district, native vs package (150 frames at the spawn, exit 0 for all native runs): the collision fingerprint is
  identical for all 8 other base districts and all 7 DLC worlds; spawn screenshots differ by mean 0.04-0.35 (the skater's idle and
  the follow camera). Reads: AGPark 93 MB / 280 ms, SanitariumDLC 64 MB / 174 ms, DLC_DW_MegaCompund 43 MB / 121 ms, parks
  2.5-20 MB / 3-70 ms. Skies: from the game data for every district (DLC_DW_MegaCompund's 6-mesh sky model: its sky.* dome,
  identical to the sidecar, section 8.3). Starts: the base districts as their packages; BackLotParkDLC, DLC_DW_MegaCompund,
  MaloofMoneyCupDLC, SanitariumDLC now at their authored locators (their packages had geometric spawns); AGPark's geometric spawn
  equals its package's; Zen and DownTownSkateParkNightDLC's land within 3-15 m of their packages' (a HOST heuristic; the deck viewer
  starts DLC worlds at the world list's start, so the screenshots match). One package run (Zen) lost the device on its first submit
  (VK_ERROR_DEVICE_LOST, the GPU shared with another session's viewer); two reruns, one with `--validation`, were clean.
- Load times of the first run of a district with a new environment-cube count include a one-off map-pipeline compile (~14 s:
  MaloofMoneyCup, DownTownSkatePark, Industrial, DLC_DW_MegaCompund, DownTownSkateParkNightDLC, Zen), cached afterwards.
- ctest 163 / 163.

## 6. For the draw side (cull-lod)

- TU3 shows full-detail geometry for the 5 x 5 Pres cells around the skater (200..250 m) and the district's proxy stream
  (`proxy<District>_100_Proxy.big`, 230 cells for University, 12 MB) as the low-detail world beyond (section 3).

- For the cull data (cull-lod's `read_world_cull_data`, which indexes the slot headers again): `DistrictLoadOptions::on_asset`
  hands every unique Pres / Sim asset's decoded bytes to a callback on the decode threads, so tRModelData / tROptiMeshData /
  tAntiFrustumData can be parsed from the district read; `District::sources` gives each material's (model asset, mesh, first cell).
  Sent to the cull-lod session on 2026-11-10.

## 7. Next

- Draw the proxy world beyond the 5 x 5 full-detail Pres cells (the data is read: section 12; the per-frame choice and a
  `proxyworld_defaultPS` native program are the draw side's, cull-lod), then Pres / Sim cell residency.
- The Create-A-Skater set (`private/cas/CreateSkater.skate`, pack_createskater.py) is the model + texture set
  `world/models/DIST_CreateSakter` in miscload.big, readable like the sky scenery; parity needs the packer's HOST placement
  (moved to the origin, turned 90 degrees about Y) and its environment.* frames, which map_writer took from the unturned vertex data.
- The water PCA table (section 9): its source is the TU3 executable image, which needs the XEX loader (ReXGlue SDK); not a data file.
- The live Create-A-Skater build (cas_live_skater.hpp, decode_cas_texture) keeps RGBA in the set: attach originals where it uses a
  texture unchanged.
- The one texture whose level 0 differs from the package (`0x2c70170a00060009`, 16x16 8888 Pres).
- Measure at an uncapped, unshared frame rate (the hidden runs here sat at ~30 fps with other viewers on the GPU).
- Done since the list was written: the first stream focus of a Challenge Map arrival is its destination (commit 82e218e: one
  236 ms load of the destination's cells instead of the spawn's and a double jump).

## 8. Native district: the district read from the retail world stream (2026-11-10, second step)

User request (relayed): the world streaming must read Skate 3's own `.big` files directly, not converted files; the game must run
from retail game files. `assets/world_district.cpp` `load_district(WorldArchive&)` builds the `SkateMap` the viewer already used,
from the Pres and Sim streams, by the rules of the reference converter that made the `.skate` packages (install.py convert_map ->
prepare_hawaiian_dream.prepare -> map_writer.write; read only), so the native world shaders, collision, grinds and every other
consumer behave as with the package. Rules that are the converter's own choices, not TU3 behaviour, are kept for parity (HOST).

### 8.1 Reading
- Cells: every Pres cell, then every Sim cell, in case-folded name order (the converter's `sorted(Path.glob)` on Windows), each
  read whole (`WorldArchive::read_cell_file`: one contiguous read, no slot index); the first copy of each asset is decoded (the data
  has no conflicting copies, 2.1). Decoding runs on 4 threads while the next cell is read. Assets: models (ATOC type 4) and
  textures from Pres, ClusteredMesh collision (section 0x00080006) and tSplineData rails (0x00EB0004) from Sim.
- Geometry: models in ATOC record order; per mesh (0x00EB0023 order) one material, its vertices and its whole index buffer as a
  triangle list (count at IB +0x20 clamped to the buffer and floored to a multiple of 3; triangles with an index past the vertex
  count dropped, empty meshes skipped). Positions: formats 57 (float3), 32 / 26 (half). Texture coordinates sorted by (usage index,
  declaration index); kinds 31 / 32 / 37 / 25 (signed / 32768, else / 65535); v = 1 - v. Lightmap UV = the second set (int16 /
  32767 in float32; absolute value unless the shader is `ocean.default`; 1 - v). Decal UV = the first set's zw when it is half4 /
  float4.
- Vertex frames: `environment.default` / decal / reflective shaders: the retail frame (short4 normal: x, y = components 2, 3 /
  32767, z = sqrt(1 - x^2 - y^2) with the sign of component 1; HEND3N tangent; Gram-Schmidt in float32; binormal = n x t * the
  handedness; rint to int8 x 127). `environmentsimple.*` / `water.flowing`: the stored RX2 frame (the `world_frames` formula,
  lround). Else face-averaged normals (corner-major summation order), no frame.
- Materials: flags 1, friction 0.82, colour (0.8, 0.8, 0.8) or (0, 0, 0) for material 0x0000119903e3870a, roughness 0.68, texture 0
  = albedo, 1 = lightmap (when there is one and the shader is not `water.` / `ocean.`), indirect 0.25, 2 = normal map (except the
  converter's excluded list); the retail block (guid, handle, group, shader, family, render flags, role bindings sorted with
  uv set / clamp, parameters per group, provenance JSON) as the package writes it.
- Texture names: the last `0x<16 hex>.Texture` in the asset (lower case); `layerpage_` / `chromo_` symbolic names ->
  `retail_symbolic_<sha256[:24]>`; else `asset_<id>`; later textures of one asset `_<index>`; sorted; one-based ids. Natively each
  name is its Pres copy (the package kept the larger Tex copy for the 689 Tex names; natively those stream, section 4).
- Collision: `RWCMSET1` + count + per mesh {name `<first cell>.xsf#<i>`, size, the raw 0x00080006 section}, meshes sorted by
  (case-folded first cell file, asset id): the archive `decode_rwcmset` reads.
- Rails: Sim tSplineData in ATOC order, named `0x<asset>_<section>_<rail>`, with the WMET provenance JSON grind_world checks
  (`grind_coordinate_policy` world_space, one `grind_splines` record per rail).
- Start (`resolve_district_start`, map_starts.prepare): the stream's `world` row start locator (field 3735C5C12E8E7AE1; parks with
  several rows take the one named `dist_<stream>`), else the converter's DEFAULT_LOCATIONS fe_locations row (University gamestart,
  Industrial dist_industrial_reclaimed, DownTown dist_downtown_skatepark, MaloofMoneyCup dist_maloof_street), else the stream's only
  fe_locations location (the `World` reference's first 8 bytes resolve the world row); the locator's matrix from
  `content/global_locators/**/<stream>/*.rx2` (and for a DLC world from its pack, with the packs' vaults in the database), a unique
  match; position = row 3, heading = atan2(row2.x, row2.z). Without a match the viewer takes map_writer's geometric SpawnSelector
  rule on the collision (ground_spawn for districts at most 500 m across, else the upward triangle nearest the origin; HOST, the
  rule the packages used).
- `SkateMap::frames_applied`: `retail_world` skips the `.s3frames` sidecar for a map read this way.

### 8.2 Parity with the converted packages (`skate3_district_check <data> <D> <D>.skate --native`; the package with its `.s3frames`)

Every base district: materials (all fields, the retail block's bytes included), indices, rails (4201 University ... 0 parks), the
RWCM collision archive (byte-identical) and the start are identical. Vertices are bit-identical except the normals and frames of
`environmentsimple.default` vertices: natively every such vertex takes its stored RX2 frame, while the package's `.s3frames`
sidecar covered only the vertices its fingerprint matched (University 561,308 patched) and the rest kept face-averaged normals (a
difference up to a full flip). Texture sizes differ only where the package kept the Tex copy.

| district | read (MB / ms) | total ms | materials | vertices | normals differing (environmentsimple) | RWCM | start |
|---|---|---|---|---|---|---|---|
| University | 237 / 343 | 482 | 8546 | 2,075,425 | 68,667 | identical | ftl_univ_02_challengelocator_01 |
| DownTown | 308 / 979 | 1183 | 13734 | 2,626,756 | 41,712 | identical | Z_DT_SkatePark |
| Industrial | 172 / 1290 (cold) | 1393 | 7575 | 1,071,418 | 8,745 | identical | Z_Ind_ReclaimedHastings |
| MaloofMoneyCup | 14 / 37 | 63 | 341 | 64,725 | 273 | identical | A_Maloof_Street |
| SkateSchool | 17 / 66 | 89 | 1105 | 157,783 | 0 | identical | tele_world_to_school_dest_locator_01 |
| StartPark | 2.5 / 9 | 15 | 55 | 15,957 | 3,721 | identical | Z_SP_SkateParkStart2 |
| MegaPark | 3.4 / 10 | 18 | 102 | 20,469 | 20 | identical | Z_MegaPark_SkatePark |
| BlackBoxPark | 4.6 / 17 | 24 | 132 | 15,670 | 16 | identical | A_BlackBoxPark |
| DownTownSkatePark | 10.5 / 29 | 52 | 362 | 78,873 | 142 | identical | Z_SP_DT_Start |
| IndustrialSkatePark | 5.6 / 17 | 29 | 136 | 33,798 | 224 | identical | Z_SP_Ind_SP_Start |

DLC worlds (`--start`, the packs' vaults and locators): BackLotParkDLC Z_SP_SkateParkStart, DLC_DW_MegaCompund
Z_DWMegaCompound_Start, MaloofMoneyCupDLC Z_MaloofMCNYC_Start, SanitariumDLC Z_Sanitarium_Start resolve to their authored
locators; the converted DLC packages had geometric spawns (the converter never saw the packs' locators), so those four now start
where TU3 does instead of where the package did. AGPark, DownTownSkateParkNightDLC and Zen resolve nothing and take the geometric
rule as their packages did.

### 8.3 The sky (`load_world_sky`)

TU3 sub_828A1460 reads the `world` row's sky model and texture set (fields C7A0A84F018E87BA / 2A0BF629355AFB15, e.g.
`world/models/DIST_skybox` + `world/models/DIST_skybox_Textures`; DownTown / Industrial have their own, the DLC night worlds
`DIST_skyboxnightdlc` in the player1p pack). The port reads `data/content/<name>.rx2` from the world's DLC pack, else
`miscload.big`: the one mesh (positions, uv with v = 1 - v), the material's `diffuse` and `specular` (16-row sun gradient) textures
by GUID (the texture set's reference GUIDs), rows flipped, kept in their stored format. Checked against the converted sidecars
(`skate3_district_check <data> <D> - --sky`): University, DownTown, Industrial, SkateSchool, MegaPark, SanitariumDLC (night) and Zen
are identical in vertices, uvs, indices and both textures' level 0 (0 bytes differ). The viewer uses it for native districts in
place of `private/retail-sky/<map>.s3skater` (the sidecar stays the fallback). The sidecar's RGBA got generated box mips; the native
textures keep their stored mips: spot B (sky in view) native sky vs sidecar sky, mean 0.138, max 4, no pixel over 8.
DLC_DW_MegaCompund's sky model has six meshes: the dome (`sky.default`, a Maloof NYC skybox shader; identical to its sidecar) and
five background-scenery meshes with world materials (trees, mist, mountains: environmentsimple.diffuse / environment.transparent
with lightmaps). The reader takes the dome, and (with the texture-reference GUID rule of section 12) builds the five scenery meshes as
world geometry with the texture set's 11 textures (`WorldSky::scenery`, 2,161 triangles); the viewer merges them into the district
before the native world step, so they draw with the native world programs (not solid). The old package path had an empty horizon
there; a fixed view over the compound (66,40,-20 -> 300,60,300) now shows the mountains, mist and background trees (mean pixel
difference 14.7, all of it the backdrop).

## 9. What still needs converted or private files (blockers to running from retail files only)

The district world (geometry, materials, lightmaps, frames, collision, rails, start, textures) needs none any more. Inventory of
everything else the deck viewer reads that is not a retail file (2026-11-10, read from the code; producers from the scripts):

| area | file(s) | read at | without it | producer / retail source |
|---|---|---|---|---|
| sky | ~~`private/retail-sky/<map>.s3skater`~~ RESOLVED for native districts | retail_world.cpp | - | read from the game data now (8.3); the sidecar is used by the `--skate-package` path and for DLC_DW_MegaCompund (a 6-mesh sky model, 5.6) |
| water | `private/retail-water.s3water` (30 PCA frames: the wave normals' animation table of water_defaultPS / ocean_defaultPS) | retail_world.cpp | water and the Industrial sea keep the diagnostic path | prepare_retail_water.py from the TU3 image (tu3-mapped.bin, title update). The water *model* (Industrial's sea) is read from the game data (section 13) |
| world list | ~~`private/missions/worlds.tsv`~~ RESOLVED | world_directory.hpp | - | read from the game data now (section 11); the tsv is the fallback when that fails |
| missions | `private/missions/<D>.s3mission`, `private/mission-data/*` | missions catalog, mission_host.hpp, career | Challenge Map / career off | mission_data/export.py, prepare_district.py (retail vaults, missions.big) |
| props | DMOs: retail (worlddmo.big, read natively by the world spawner) | - | - | - |
| park pieces | `private/parks/objects/<arena>.skate` | deck viewer park session | only a fallback: models come from parkassets.big / the packs first | convert_park_objects.py |
| CAS set | `private/cas/CreateSkater.skate` | debug_viewer (CreateSkater map) | no Create-A-Skater scene | pack_createskater.py (old project); retail DIST_CreateSakter stream |
| characters | `private/skater-*.s3skater`, `retail-board/*.s3skater`, `npcs/*`, `livingworld/*` bundles, `*.s3matx` | deck viewer | no rider / board / pros / pedestrians | old-project converters (glb_to_skater, convert_fingers / pros / peds / vehicles / aiskaters); their geometry still comes from these files, their textures now from the game's originals where they match (sections 10-11) |
| animation | `private/stock/data/{anim,state,joystick}` | graph_skater.cpp | static bind pose, no tricks | copied from miscload.big (retail files; only OnBoard / OffBoard are scripted) |
| physics seeds | `.s3deck`, `skater-drives.s3skel`, `phys_tpose.txt`, `skater-rig.s3rig`, `camera.s3cam` | deck viewer | will not start / approximations | prepare_physics_profiles.py, prepare_animation_assets.py (db.big, miscload.big); `deck.s3deck` seed has no generator |
| UI | `work/retail-ui/*`, `private/menu/*`, `private/hud-data/tricks.csv` | pause_menu_host.hpp, pause_submenus.cpp | no pause menu / HUD / submenus | prepare_pause_menu.py, export_menu_data.py (needs the TU3 image and an old-project root) |
| TU3 image | `private/menu/tu3-mapped.bin` | pause menu, scoring, FTL | pause crossbar and scoring off | prepare_tu3.py from default.xex + the TU3 title update (not on the disc) |
| audio | `private/game-audio/*` (decoded WAVs), `.s3argn` regions (3 cities) | audio hosts | that layer silent | prepare_*_audio.py with vgmstream; regions from an old-project extract |
| DLC worlds | the packs' world streams | find_district_stream | - | retail (read natively now); their maps' `.skate` are no longer needed |
| unused | `<map>.irradiance`, `<map>.triggers`, `private/maps/<map>.json` | nothing reads them | - | old converter by-products |

Full inventory with every file:line: the session scratchpad `converted-deps.md` (copied to the side-session notes folder as
`world-streaming-converted-deps.md`). The district's `.s3frames` sidecar, the `.skate` map and the `.s3wsi` cache are no longer
needed by the default path; the water table is the remaining world-rendering blocker.

## 10. Character, board and palette textures from the game's originals (2026-11-10, third step)

The non-district textures were the next 124 MB of University's texture memory (452 textures as RGBA + box mips). Now:

- Park / dropper palette models (the DMO models the world spawner and the object dropper draw; ParkModelLibrary, parkassets.big):
  `ParkModelOptions::original_textures` keeps each texture's stored data (rows flipped like the RGBA, cubes not) instead of the RGBA
  decode; the viewer's palette sharing hashes the stored data. Check (`skate3_district_check <data> - - --palette`): all 652 park
  models, 4,295 textures, level 0 decoded from the original is identical to the old RGBA decode (1.95 GB of RGBA with mips ->
  267 MB stored). The dropper objects' diffuse (`load_dropper_object(..., original_textures)`): 114 of 119 as originals, equal to
  their old decode within 1 per channel (the dropper's own DXT decoders round the interpolated colours differently).
- Character and board bundles (`.s3skater` + `.s3matx`: the board, the default skater, a Create-A-Skater save, their native maps)
  store decoded RGBA with no provenance. `assets/cas_originals.cpp` `attach_cas_originals` matches each texture to the
  createacharacter.big texture it was decoded from: the candidates are the textures the cas_db recipe binds to that slot's models
  (material `Retail_<slot>`) on the same channel (albedo / kind 5 diffuse, 6 normal, 7 specular, 8 alpha, 9 decal), a two-block
  probe straight from the tiled data rejects almost all of them, and a candidate is taken only when its whole level 0 decodes
  byte-identically to the bundle's RGBA (CAS bundles are top-down: no flip). The rest keep their RGBA: the skin / hair tinted
  albedos (Arm, Hair, Rostral) and the HOST normal / specular / params maps (skater-materials.s3matx, derived).
  Results: board 3 / 3 (13 candidates, 11 ms); default skater + its maps 27 / 30 (852 candidates, ~400 ms on 8 threads);
  a Create-A-Skater save 6 / 9 + 27 / 27. The viewer reads and matches the bundles on a worker that starts with the load, so it
  overlaps the district read.
- `SKATE3_MODEL_TEXTURES_RGBA=1` (HOST test switch) keeps the old RGBA path for these textures, for A/B runs.

Measured (same build, originals vs `SKATE3_MODEL_TEXTURES_RGBA=1`, hidden, University unless noted):

| | originals | RGBA |
|---|---|---|
| `texture_gpu_mb` University / DownTown | 96 / 121 | 220 / 245 |
| peak working set after load (MB) University / DownTown | 1558 / 1709 | 1746 / 1938 |
| `load_ms` (warm, two runs) | 3427-3444 | 3688-3689 |
| close view of the static skater, pixel diff (mean / > 8) | 0.086 / 0.35 % (noise floor: the same build twice 0.053 / 0.16 %) | |
| Create-A-Skater save, close view | 0.084 / 0.35 % | |
| spawn view (follow camera) University / DownTown | 0.136 / 0.147 | |
| spots A and B (fixed cameras) | identical | |

`--validation` 300 frames: 0 messages. ctest 163 / 163.

## 11. The world list, every start, and pro / living-world textures from the game data (2026-11-10, fourth step)

- World list: `assets/world_list` `load_world_rows` reads what `private/missions/worlds.tsv` held (prepare_district.py's rules,
  `world_list.hpp`): the `world` collections of db.big + the DLC packs' vaults (a row's package = the pack that added it first; the
  packs' own `data/db/*summaryreport.txt` name the render locations they add: sanitarium, backlotpark, downtownpark_night), the
  title through the game's English string tables (`*/languages/english/*_global_*` in fedata / fedynamic / miscboot.big, then the
  packs'), the start locator's matrix from global_locators (0x00EB0009 records, then the packs' `.loc` XML tables). Check
  (`skate3_district_check <data> - - --worlds`): 47 / 47 rows identical to worlds.tsv, 90 ms. The deck viewer builds its world
  directory from it (`WorldDirectory::from_game_data`); the tsv is read only when the game data fails. Challenge Map travel
  University -> Downtown > Aletown on it: exit 0, 0 validation messages.
- District starts: the packs' `.loc` tables are a locator source too (Zen starts at Fn_Start_Zen, DownTown Night at Z_SP_DT_Start),
  and the world row's start locator is used for skate parks only (a DLC world that is no park starts at its fe_locations row:
  AGPark at freeskate_artgallery_locator, not the 0,0,0 z_ArtGallery dummy), as the world list does. All 17 districts now start at
  an authored locator (`--start`); the geometric rule is no longer needed for any of them.
- Pro / AI skater / pedestrian / vehicle textures: `attach_archive_originals` (cas_originals.hpp). A texture whose name carries its
  id (the living-world converters: `Rostral_00001f3303e38818_diffuse`) is checked against `data/content/<kind>/texture/0x<id>.rx2`;
  a `Retail_<slot>` texture of a pro / AI skater against the texture references of its own part models
  (`data/content/marquee/model/<name>/<slot>/*.rx2`). Same exact level-0 rule; an AI skater's board falls back to
  createacharacter. Chris Cole 8 / 10 (hair and misc are tinted), AI skater 7 / 7, pedestrians and vehicles 1-2 / 1-2 each, 3-9 ms
  per bundle. The viewer reads every distinct actor bundle in one parallel offload (one loading-screen wait instead of one per
  bundle: a 2 ms+ offload costs a loading frame, ~30 ms in the hidden runs).

Measured (University, `--living-world`: 48 actors, 46 bundles; originals vs `SKATE3_MODEL_TEXTURES_RGBA=1`):

| | originals | RGBA |
|---|---|---|
| `texture_gpu_mb` | 159 | 368 |
| peak working set after load (MB) | 1645 | 2013-2025 |
| `load_ms` (two runs) | 3642-3701 | 3967-4006 |
| Chris Cole as the player, close view (mean / > 8) | 0.096 / 0.35 % (noise floor 0.053 / 0.16 %) | |

`--living-world --validation`: 0 messages. ctest 163 / 163.

## 12. The proxy world (TU3's far LOD) read from the game data (2026-11-10)

`load_proxy_district(data, stem, full)` (world_district.hpp) reads `content/proxy<D>_100_Proxy.big` (stream directory
`<D>_100_Proxy`, Pres only, one low-detail model per 100 m cell `cPres_<x>_<z>_high_proxy.xsf`) with the district reader. Its
materials (`proxyworld.default`, plus `tree.default` / `environmentsimple.alphatest` / `animated.tree` / `environment.default`
models) name their textures by reference GUID only (the channel strings carry ids no texture is named by), so the reader now falls
back from the converter's name rule to the material's `texture_refs` GUID -> the texture's reference GUID (`Rx2Texture::guid`); the
district's own materials all resolve by name as before (University parity unchanged). `District::sources` gives each proxy mesh
its cell, for drawing the proxy beyond the 5 x 5 full-detail cells.

| proxy | cells | models / meshes | triangles (vs the district) | textures | read |
|---|---|---|---|---|---|
| University | 231 | 230 / 882 | 147,879 (9 % of 1,645,617) | 458 | 11.4 MB, 38 ms |
| Downtown | 237 | 236 / 825 | 105,367 (5.6 % of 1,888,894) | 558 | 9.7 MB, 32 ms |
| Industrial | 285 | 284 / 550 | 59,837 (7 % of 833,328) | 384 | 10.6 MB, 29 ms |

All their textures resolve (0 notes). Not drawn yet: the draw side (cull-lod) decides per frame which cells show full detail and
which their proxy, and `proxyworld_defaultPS` is not among the native world programs yet. Check: `skate3_district_check <data>
<D> - --proxy`.

## 13. The world's water model (2026-11-10; user: "add the water to the industrial district ... by the pier near 2nd and navy")

The Industrial district stream has no water mesh at all (`skate3_district_check <data> Industrial - --shaders`: no `water.*` /
`ocean.*` material), so the bay by 2nd & Navy (locator `Z_Ind_2nd_N_Navy`, -189.6, -2.2, 75.3) showed the sky colour. TU3 takes the
sea from the `world` row instead: fields `951898F6C0FA6856` (model) and `CA5A157A65E75934` (texture set), which the world-info
builder `sub_82476608` keeps at +1644 / +1900 (RECOVERED, maps TU3 notes 5.2). Only three rows name one:

| world | model + texture set (miscload.big `data/content/world/models/`) | meshes / triangles / textures | contents |
|---|---|---|---|
| dist_industrial | `DIST_Water` + `DIST_Water_Textures` | 27 / 7,768 / 63 | the `ocean.default` sea (-8166..8004 x -4980..8528, y -7.7..-3.3), 13 `ocean.reflection` waterline cards along the quays, the container ships / sailboats / barge (`environment.*`), a sign, a `tree.default` tree band on the hills round the district |
| dist_downtown | `DIST_Water_DownTown` + `_Textures` | 4 / 860 / 20 | a far `environment.reflective_simple` sea plane at y -61.8 (20 km), signs |
| dist_university | `DIST_Water_University` + `_Textures` | 2 / 1,587 / 15 | a far sea plane at y -62.1, a tree wall |

`load_world_water(db, big_dir, stream, packs)` (world_district.hpp) reads them like the sky (the packs, then miscload.big), the whole
model as world geometry (the sky scenery's reader, now `world_model_map`: world space, retail materials, textures from the texture
set by name else by reference GUID; 0 unresolved for all three, 23 ms for Industrial). The viewer merges it into the district
(`WORLD_DISTRICT water ...`), drawn, not solid. That TU3 draws it as part of the world is INFERRED (the use of +1644 after
sub_82476608 is not traced).

The two ocean effects run their original programs (`ocean_defaultPS`, `oceanreflection_defaultPS`: tools/generate_world_shader.py,
44 exact roundtrips, the 42 existing bodies unchanged; viewer/src/retail_world.cpp `NATIVE_OCEAN`):
- `ocean_defaultVS` (map.frag layout 6): o0 = (uv, the second uv set: the lightmap's, not abs'd by the VS, as the reader keeps it),
  o1 position, o2 fog, o3 = (i_macroOverlayUVScale, 0, 0, 0). The PS samples i_normal / i_normal2 at uv * m_params[1].w (44), mixes
  them through the water PCA tables (as water_defaultPS: g_fPcaMean / g_fPcaWeights*, so it needs `private/retail-water.s3water`),
  i_macrooverlay at uv * 0.3, the lightmap at its uv nudged by the normal, the `reflection_water_IND` cube, and adds m_params[0] =
  (0.25, 0.195, 0.0875) (murky harbour water) times the lightmap; m_params (Attrib material_ocean.default) (0.25 0.19475 0.0875 1)
  (0.4 0.2 0.22 44) (14 9 1.5 0). Pass `default`, culls CW (research/CULLING.md).
- `oceanreflection_defaultVS` (layout 7): o0 = (uv, position.y), o1 fog. The PS: colour = diffuse^2 * m_params.x (0.07), alpha =
  sat((y - m_params.z) / (m_params.y - m_params.z)) with (0.07, -5.8, -7.6): 0 at and below the sea (-7.71 next to every card),
  rising over the 1.2 m of card above it. So the 13 cards are dark waterline bands on the quay walls (their part under the water is
  transparent, whatever TU3's depth state). Pass `alpha`: blended (SRC_ALPHA / ONE_MINUS_SRC_ALPHA INFERRED, as water.alpha).
- Layout 5 is the frustum-cull branch's `proxyworld_defaultVS`, so the ocean takes 6 / 7.

Check (hidden, fixed cameras, the same exe with `--skate-package` for the old view): `NATIVE_OCEAN materials: 1 ocean_defaultPS,
13 oceanreflection_defaultPS (blended), 0 unsupported`, validation 0. From 2nd & Navy the bay is now water (ripples, sun glint, the
ships and boats out in it) where the package showed the sky colour.
- University's own stream has 25 `ocean.default` materials (the dam reservoir): they had no native program and drew the flat white
  diagnostic fill; they run ocean_defaultPS now (water, reflecting). University's water model adds the tree wall on the back hills
  (it stands on the district's terrain there). Fixed-camera diffs against the earlier native captures: spot B 6.2 % / C2 14.1 % of
  pixels > 32 (the reservoir and the tree wall), DownTown's first frame 0.06 % (its signs and far sea).
- 6 harness scripts (grind_ledge, grind_x_n_70_0, surface_water, ride_ollie_kickflip, trick_tour, offboard_walk_remount) identical
  to the earlier native runs up to SCRIPT_DONE (the water is not solid); ctest 163 / 163. One-off ~13 s pipeline compile on the
  first run with the two new programs (cache).

Not the same as TU3 yet:
- The tree band stands on the 59 proxy-only cells (Industrial's backdrop hills: proxy cells with no full-detail Pres cell, 477
  triangles, x -2316..819, z -994..-612; `--proxy --cells`). This branch does not draw the proxy world, so the band floats above the
  ridge; with the frustum-cull branch's proxy drawing it stands on the hills (checked with a throwaway local merge of those cells).
  University's tree wall is the same.
- Fog is off for every world program (the frame producer is not wired), so the far sea and the tree band are sharper and the sea
  brighter at the horizon than TU3's hazed distance.
- Not compared with a retail capture: the DRK clips are all University.
- Check: `skate3_district_check <data> <D> - --water` (materials, bindings, the ocean / reflection Attrib rows, the sea height at
  each card), `--world-row [needle]` (a world row's text fields).
