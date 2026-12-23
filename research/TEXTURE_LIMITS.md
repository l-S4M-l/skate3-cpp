# Texture limits (graphics cards with small descriptor limits)

HOST, not TU3. Skate 3 Community Edition, 2026-12-03; ported here 2026-12-22 (the checks below are Community Edition's).

## The report

A tester's `last_run.log` (playtest 219781, Intel UHD Graphics 620, a 2017 laptop GPU) ended right after the loading screen's renderer
start, with `presented=0` and no reason. Their driver allows 200 sampled images a shader stage (`maxPerStageDescriptorSampledImages`
/ `maxDescriptorSetSampledImages`): the log's "LOADING map pipelines not prepared: the device allows 200 sampled images (the fixed layout
needs 16458)". The renderer keeps the UI's images (the front end's ~1,330 APT textures) and the map's textures (University 4,169,
the fixed layout 16,384 + 64 cubes) in one descriptor array each, so `upload_ui_textures` threw ("too many APT textures") and the map
would have thrown next ("too many map textures").

Nobody heard why: `run_viewer`'s catch writes `ERROR: ...` to `std::cerr`, and the playtest exe is a windowed program
(`/SUBSYSTEM:WINDOWS`), whose stderr has no descriptor, so `redirect_output`'s `_dup2` did nothing and every `std::cerr` line was lost
from `gamedata\last_run.log`. The message box said only "The game closed with an error (code 1)".

User: "make it dynamically work where it knows how much it can handles so a higher end machine doesnt miss out".

## What the renderer does now (renderer/src/vk_renderer.cpp, "==== texture limits ====")

At device creation it reads both sets of limits (`VkPhysicalDeviceLimits` and `VkPhysicalDeviceVulkan12Properties`) and logs
`TEXTURE_LIMITS sampled images a stage: plain P, update-after-bind U: ... texture arrays of up to N`.

- Plain limit at least the map's fixed layout (16,458): plain descriptor sets, exactly as before. NVIDIA / AMD report 1,048,576 or
  more, so a high-end machine takes this path and nothing changes for it.
- Plain limit below that, and the device has `descriptorBindingSampledImageUpdateAfterBind` with a larger update-after-bind limit: the
  two big arrays' sets (the map's set 0, bindings 0 textures and 3 cubes; the UI's `ui_set_layout`, binding 0) are created with
  `VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT` (those bindings `VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT`) from
  pools with `VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT`. The update-after-bind limits apply to such sets (the plain limits count
  only sets without the flag). The feature is enabled only on this path. `maxPerStageUpdateAfterBindResources` counts a stage's every
  descriptor, so 64 are kept for the other bindings.
- Plain limit below that and no update-after-bind room either: the plain limit is used; a map that fits takes its own per-map layout
  as before, and one that does not stops with a readable reason ("This graphics card (NAME) can use N textures at once; the menus
  need M. Update the graphics driver ...").

The map set held the frame block, a `UNIFORM_BUFFER_DYNAMIC` (frame / mark / character offsets), and an update-after-bind set may hold
no dynamic buffer. The frame block is now `map_layout`'s set 1 (`map_frame_set_layout`, one set: the offset picks the frame's block),
for every device; map.frag / map.vert declare `ShadowFrame` at `set = 1, binding = 0`. Every `map_layout` bind binds both sets
(`map_bind_sets()`).

Every limit check that read the plain limits reads `texture_array_limit` / `texture_array_samplers` now (the map's capacity, the fixed
layout's start-up compile, the UI table).

Test aids: `SKATE3_SAMPLED_IMAGE_LIMIT=N` acts as a device whose plain limit is N; `SKATE3_UPDATE_AFTER_BIND=0` never uses
update-after-bind (also a way out if a driver misbehaves with it).

## Errors reach the tester (tools/deck_viewer)

- `playtest_layout::redirect_output`: `std::cerr` writes through `std::cout`'s buffer, so its lines are in `last_run.log`, in order.
- `run_viewer`'s catch keeps the error (`g_exit_error`); the playtest's box reads "The game closed with an error (code 1): <reason>",
  then the build number and the log's path as before. An exception nothing caught is logged ("PLAYTEST closed by an error") and shown
  the same way.

## Checked (2026-12-03, RTX 4070 Ti SUPER, test folder "Skate 3 Community Edition - bug fixes", hidden, muted, `--validation`)

| case | env | path | result |
| --- | --- | --- | --- |
| plain | none | plain, fixed layout 16384 / 64 | University loads, 0 validation messages |
| intel | SAMPLED_IMAGE_LIMIT=200 | update-after-bind, fixed layout | menus (1,333) and University (4,169) load, 0 validation messages |
| mid | SAMPLED_IMAGE_LIMIT=8300, UPDATE_AFTER_BIND=0 | plain, per-map layout 8192 | loads, 0 validation messages |
| nouab | SAMPLED_IMAGE_LIMIT=200, UPDATE_AFTER_BIND=0 | plain 200 | closes at the loading screen; the game's own `last_run.log` (no redirect) now ends with "ERROR: This graphics card (...) can use 200 textures at once; the menus need 1334. Update the graphics driver ..." (the tester's log had nothing) |

The three screenshots match (differences only in the skater's idle pose and camera between real-time runs). The baseline (the folder's
previous build) also gave 0 validation messages. The map shaders changed, so the first start after updating compiles the map pipelines
again (~60 s here once; the next start took them from the pipeline cache in 4.2 s). The message box itself was not seen (hidden runs
show none); its text is the logged reason.

NOT checked: a real low-limit card (no Intel iGPU here). The UHD 620's actual update-after-bind limits were not confirmed (the Vulkan
hardware database's pages load their tables by script); the game reads them at start and logs them in `TEXTURE_LIMITS`, so the
tester's next log says which path it took. Performance on such a card is a separate question.
