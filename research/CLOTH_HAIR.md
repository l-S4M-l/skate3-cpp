# Cloth and hair: TU3's ROPA particle cloth

Branch `cloth-hair` (2026-11-12). Game/build: Skate 3 Xbox 360 title update 3 (`sk83_tu3.xex`, the image in
`research/private/tu3/tu3-mapped.bin`). Addresses below are TU3. Evidence labels follow AGENTS.md: RECOVERED (read from TU3
code or data), INFERRED (a reading that the code supports but does not prove), HOST (a choice of the port).

Code: `assets/include/skate3/assets/ropa.hpp`, `assets/src/ropa.cpp`, the part decoder in `assets/src/cas_part_geometry.cpp`,
the builders in `tools/deck_viewer/cas_live_skater.hpp` and `marquee_skater.hpp`, the viewer hook in `viewer/src/debug_viewer.cpp`
(`apply_character_cloth`). Test: `assets/tests/ropa_tests.cpp` (`ctest -R ropa_tests`).

## What TU3 does

TU3 moves loose clothes and long hair with **ROPA** ("ropa" is Spanish for clothes), EA's particle cloth. It is not a spring-bone
or jiggle system and not a vertex-shader effect: every vertex of a cloth part is a simulated particle, tethered to where the
skinned mesh would put it. RECOVERED from the partial-symbol database (`ROPA::Effect`, `ROPA::ConstraintsSet`,
`Sk8::SkaterPresEntity::InitCloth`, ...) and the decoded listings.

| Address | Function | Role |
| --- | --- | --- |
| 82781DE0 | `Sk8::SkaterPresEntity::InitCloth` | up to 4 effects per skater, one per part whose material is a ROPA effect |
| 82C2B930 | (CharacterAssetManager RopaManager) | loads `data\ropa2/0x<key>.r2b`, key = the part model's id |
| 828189C0 | `ROPA::Effect::ParseLoadedFile` | `ROPA2FILE_0.5` and the section loaders 82818B68..8281A478 |
| 82819928 | `ROPA::Effect::LoadDistanceConstraints` | packs particle pairs into conflict-free octets of 8 |
| 827829B8 | `Sk8::SkaterPresEntity::ClothInit` | maps vertices to particles (the position's w) |
| 82783128 | `Sk8::SkaterPresEntity::InitSkinParams` | the skin job's cloth outputs (drivers) |
| 8280B828 | `Sk8::Render::DoSkinMesh_vector` | writes each particle's driver: skinned position + skinned normal, world space |
| 827825B0 / 82782C48 | SkaterPresEntity update | the cloth step (sim frame change / 60) and the reset rule |
| 827828E8 / 82782DE8 | `BeginSkinJob` / its cloth call | skin job, then `PreClothUpdate` 82782AE8 and `ROPA::Effect::Update` |
| 82817DC0 / 82817930 | `ROPA::Effect::Update` + parameters | job "ropa"; per-frame constants and the tuning curves |
| 82817F60 | `ROPA::Effect::DoUpdate` | 30-frame averaged step, integrate, solve, write |
| 828180F8 | `ROPA::Effect::TCVIntegrate_Vectorized` | time-corrected Verlet + sine flutter |
| 828188E0 / 82817200 | `SolveConstraints` / `ConstraintsSet::Solve` | distance sets, then driver sets, once each |
| 8281AE28 (8281AAA0) | `ParticleDistanceSolve_vector` (`_scalar`) | particle pairs within [lo - compression, hi] |
| 8281B8E8 (8281B490) | `DriverSolve_vector` (`_scalar`) | tether to the driver ellipsoid, normal half-space, stiffness blend |
| 82818548 | `ROPA::Effect::WriteDestination` | particle positions back into the skinned vertex buffer |

### Which parts

RECOVERED: `InitCloth` walks the recipe's parts and takes those whose *material* carries the ROPA flag
(`part+128 -> +36 -> [0] -> +36 -> +4 & 1`). In the data that is a material whose `cas_db` shader type is `cac_cloth_ropa`,
`cac_hair_ropa`, `cac_clothstamp_ropa` (createacharacter: 476 + 8 + 5 materials) or `defaulthair_ropa` /
`defaultcharacter_ropa` / `cacstamp_cloth_ropa` (the five `*_ropa` effects, each with its own `*_ropa_*VS/PS` shaders in
`shaders_final.big`). Every one of the 47 cloth models in createacharacter.big also has plain `cac_cloth` / `cac_hair`
materials, so the same model is rigid with those: the builders pass the chosen material's shader to `compose_cas_skater`
(`ropa_material`). INFERRED: the flag bit is the effect's ROPA bit (only *_ropa materials have r2b files and only they map).

A part counts only when its r2b loaded; at most four parts per skater (slots are used even by a part whose file or mapping fails).

### Data: `big/miscload.big` `data/ropa2/0x<key>.r2b`

RECOVERED. 141 files. The key is the part model's own 64-bit id at +0x80 of its RW4 section `0x00EB000D` (printed as lower-case
hex without leading zeros by 82C2B930). 60 keys belong to createacharacter.big models, 53 to marquee.big (pro) models, 28 to
neither (DLC packs). The file is **little-endian** (every loader byte-swaps):

| Offset | Size | Content | TU3 keeps |
| --- | --- | --- | --- |
| 0 | 16 | `"ROPA2FILE_0.5"` | checked |
| 16 | 40 | 10 x u32 header h0..h9 | yes (Effect +864) |
| 56 | 52 | node block ("RopaEffectNode1", "default", 0.01, 1, 0, 1.0, 0) | dropped |
| 108 | h1 x 116 | plane volumes | dropped |
|  | h2 x 88 | sphere volumes | dropped |
|  | h0 x 88 | particles: xyz @0, int flag @80, mass @84 | pos.w = mass < 1e-5 ? 1 : 1/mass; prev.w = flag==1 ? -1 : 1 |
|  | h9 x 240 | drivers | only their count: driver i tethers particle i |
|  | h4 x 48 | {?, a, type, b, lo, hi, ...} | type != 0: driver b's range [lo, hi] (lo == hi == 0 fixes the particle); type 0: pair (a, b) within [lo, hi] |
|  | h6 x 24 | plane constraints | dropped |
|  | h5 x 24 | sphere constraints | dropped |
|  | h7 x 76, h8 x 120 | forces (a `gforce` of -9.8) | dropped |

The sections add up to the exact file size for all 141 files (`ropa_tests`). Totals: 145,893 particles, 301,439 particle pairs,
64,247 fixed particles.

The effect has exactly two constraint sets: set 0 = distance (ident 1), set 1 = driver (ident 2); one iteration each. The pairs
are packed in octets of eight lanes with no particle twice in an octet (so the VMX solver can do eight at once). The packing
order decides the Gauss-Seidel order and is ported instruction for instruction (0x82819DBC..0x8281A22C): the pair goes into the
first non-full octet k when the octet under test holds neither particle; else it is swapped into the latest octet below k that
holds neither, at a lane that rotates over the whole load, and the displaced pair is retried; after k + 1 tries k becomes the last
octet; with no octet below k, the first octet after k that can take it. TU3 QUIRK: that forward search is unbounded. TU3
allocates `round_up(96 n, 128) + 256` bytes (8281DAB8) and initialises n octets; in 4 files (`0xbbac3a237620e541`,
`0xd50557b717170db6`, `0xf2eb1cff509c4154`, `0xf10235a3fe4c6ea0`) the loop carries an *empty* lane (a swap into a free lane below
the last octet) into that search and walks off the array reading heap memory. HOST: the port stops there (an empty lane is no
constraint); no particle pair is lost.

### Vertices to particles

RECOVERED (`ClothInit` 827829B8 + `InitSkinParams` element switch): the cloth vertex's short4 POSITION element carries its particle
index in **w** (the native decoder used to ignore it). For the `0x00000e8e03e38811` flannel jacket: 1527 vertices, w = 0..1225,
1226 particles, the r2b rest positions within 4.5 mm (mean) of the vertex positions. ClothInit fails (no effect) when a vertex
names a particle past the count or a particle has no vertex; the last vertex naming a particle is the one that drives it. All
47 CAS ropa parts and 44 of 47 marquee ropa parts map (the other three marquee parts have no r2b in miscload.big).

### Per frame

RECOVERED. Order: the skinning job writes the drivers (`DoSkinMesh_vector`: per cloth vertex, the skinned position and the skinned
*authored normal* (the 11:11:10 normal element, usage 3), linear blend without renormalising, through the skater's world matrix),
then the "ropa" job (`DependsOn` the skin job) runs `DoUpdate`:

* **Step**: `82782C48` computes `dt = |(frame - prev frame) + (fraction - prev fraction)| / 60` from the presentation's data-system
  clock. `827825B0` keeps the cloth going only while `dt < 0.1` and the mode / LOD did not change; otherwise (and for a new
  cloth) `82782DE8` resets: every particle takes its driver's position (the drivers the skin job left last frame), the effect's
  reset flag is set and the step is 1/60. A step below 1e-5 (paused) simulates nothing. That is mode 1 (a playing skater); with
  its flag argument set (mode 3, the Create-A-Skater preview `CACPresEntity`) the step is the dt its caller passes, the frame's
  own time, so the preview's cloth runs while the sim is stopped.
* **Cadence**: ROPA runs once per presented frame. INFERRED: the 360 presents at 30 Hz (the Replay Editor records the presentation
  at 30 fps; the CAS stand clips are 30 fps), so retail solves the cloth 30 times a second with steps of ~1/30 s.
* **Average**: `DoUpdate` (the `+152 != 0` path; 82817930 sets +152 = 1 every frame) pushes dt into a 30-slot history and
  integrates once with the mean (summed in three interleaved partial sums, times 0x3D088889 = 1/30).
* **Integrate** (`TCVIntegrate_Vectorized`, decoded from the VMX128 listing): for each mapped particle with prev.w > 0,
  `n = pos + (pos - prev) * dt / dt_prev + g dt^2` with **g = (0, -2, 0)** (Update writes `-[+156]` = -2 over the -9.81 default),
  `prev = pos`; then three sine terms, each from another axis' integrated value: `z += A.z sin(K.y (n.y - 1) + F.y t)`,
  `y += A.y sin(K.x n.x + F.x t)`, `x += A.x sin(K.z n.z + F.z t)`, gated by Effect +241 / +242 / +240. `t` is ONE global float
  (flt_830CFD68) shared by every effect and advanced by every integration; it wraps above 3.3 by 3.14.
* **Tuning** (82817930): constants +164 compression 0.057, +168 vertical scale 0.375, +172 normal scale 1.5, +176 distance
  iterations 1; F (+192), K (+224) and A (+208) evaluate three 8-point curves of the db.big `animation` collection **`ropa`**
  (0xCBD8223581DBAD33, instanced by the SkaterPresEntity constructor 82780D30 at +0x420; `Sk8::PointGraphEval::Evaluate`
  82481E10, clamped linear) at `speed = |SkaterPresEntity+0x370 - +0x380| / dt`. RECOVERED QUIRK: +0x370 is written only by
  `CACPresEntity::Update` 82793B70 (the Create-A-Skater preview) and +0x380 only at a reset, so a playing skater's speed is 0 and
  every curve reads its first point, 0: **in gameplay the flutter terms are zero**. The port evaluates the curves the same way.
* **Distance solve** (vector solver; semantics of the scalar 8281AAA0): `d = a - b`; with `|d| > 1e-5`, stretched past `hi` both
  move together by their inverse-mass share `(|d| - hi) / ((wa + wb) |d|)`; compressed below `lo - 0.057` they move apart; a fixed
  particle (prev.w < 0) does not move but still takes its share.
* **Driver solve** (decoded from the scalar listing 8281B490): a fixed particle sits on its driver. A free one: `r = hi` and the
  driver normal `n` (or `r = lo` and `-n` when lo > 0); `delta = driver - p` with its world-y divided by 0.375; split along n,
  the normal part divided by 1.5; if that length L > r the particle moves by the scaled-back `(L - r)/L` of it; then it is pushed
  out of the half-space behind the driver plane (`dot(driver - p, n) > 0`); then `p = driver + (p - driver) * s` with
  `s = Effect+440 * +436` (+436 = 1 - x/8 for SkaterPresEntity+0x3FC = x > 0, a clamped integer set at 8278C77C; 0 by default).
* **Write** (`WriteDestination`): every vertex of the part takes its particle's position (TU3: through the inverse world matrix into
  the model-space short4 / half4 / float stream; the normals stay the skinned ones).

### Retail shaders

`*_ropa_defaultVS` etc. differ from the skinned variants because the ROPA parts' positions come pre-deformed from the CPU (the
skinning job and WriteDestination write a dynamic stream). The port CPU-skins every character already, so nothing changes in the
renderer: the cloth step rewrites the posed positions before the upload.

## The port

* `assets::ropa::parse_r2b` / `Effect` / `SkaterCloth` / `Store` (`ropa.hpp`): the data, the solver and a skater's effects. The
  `Store` opens `big/miscload.big` once (`find_cas_game_file`) and reads `db.big` for the tuning.
* `read_cas_part_geometry` decodes the model id (0x00EB000D +0x80), the position's w and the authored normal; `compose_cas_skater`
  lists the cloth parts (`SkaterModel::cloth`) for the parts whose material is `*_ropa` (or, without that list, whose model
  variant is).
* The builders (Create-A-Skater live / saved, teammates, Free Play marquee pros) write `<bundle stem>.ropa` (S3ROPA02) beside the
  `.s3skater` they cache: the cloth parts plus the bundle's size and a vertex hash, because `private/` is shared with builds that
  rewrite the bundle without it; a sidecar that does not match is ignored, and the cache checks rebuild a bundle without one.
  The r2b data itself is always read from miscload.big (AGENTS.md: never convert).
* `DebugViewer` runs the cloth after `skin_character_vertices` for the player's character (both upload paths), with the time from
  the host's presentation clock (`set_presentation_clock`; the real frame time when a host gives none), and in the
  character-creator set (Create-A-Skater, the Free Play picker, Call Skater: `live_character`) and the trick guide stage the real
  frame time, as CACPresEntity's mode 3 (fixed 2026-11-12 after the user saw Edit Skater's cloth stand still, detached, while the
  preview animated: the set's sim clock is paused).
* Cadence (HOST, after the user saw the cloth run too fast at 300 fps): `SkaterCloth` gathers the time and steps the effects once
  per whole 1/30 s (`kPresentationStep`) with all of it, so the solve count per second is retail's whatever the frame rate; a frame
  drawn between two steps carries each particle by its driver's move since the step, so the cloth never trails the interpolated
  body. `ropa_tests` checks 60 steps in 2 s at a 300 fps call rate and the same worst offset as at 60 fps.
* Diagnostics (HOST): `SKATE3_NO_ROPA=1` keeps the character rigid; `SKATE3_ROPA_TRACE=1` prints each frame's step and the
  largest cloth offset from the skinned mesh. `--build-skater PROFILE OUT [BIG_DIR]` builds a Create-A-Skater skater (bundle,
  banks and sidecar) from a flat profile without touching the saved skater.

HOST float policy: TU3's `vrefp`/`vrsqrtefp` + Newton steps and `XMVectorSin` are computed with IEEE division, `std::sqrt` and
`std::sin`; the short4 write-back quantisation (2^-14 m) is not reproduced; positions stay in world space.

## Not done / next

* Living-world actors (pedestrians, AI skaters, Cuz / Seb / the pros as ambient skaters) do not run cloth yet: their bundles have
  no sidecar and `extra_actors` skin without the cloth step. The living-world branch builds the ambient pros from marquee.big; it
  can call `SkaterCloth` per instance the same way.
* The default career skater (`private/skater-skinned.s3skater`, an old converted bundle) has no part data, so no cloth.
* LODs: TU3 runs cloth on the current LOD's parts; the port has only LOD 0.
* The CAS preview's flutter speed (CACPresEntity's +0x370) is passed as 0, which is what a static preview gives.
* DLC parts: 28 r2b keys are not in base-game models; the DLC packs' own models and r2b were not checked.
