# environment.decal2: the world's two-decal material (decal2environment)

User 2026-12-05: "givers fest shows up as white, it should be blue like the surrounding area" (a screenshot of GiVeR Fest's raised
slab, Industrial, ots_indu_11_ol, drawn pinkish white among the blue-painted concrete). Community Edition; ported here 2026-12-22
(the counts below were read with Community Edition's `skate3_district_check --skate3-near`, which is not here).

## What it was

- The slab's top (x -118.4 .. -88.5, y -3.4, z -45.5 .. -30.6, split over two Pres cells at x = -100) is two meshes of material
  `sur_Concrete_GL_ID_grindtop_01_rsparkstain01tile_GVR`, `AttribulatorMaterialName = environment.decal2` (effect
  `decal2environment`), over an `environment.default` dark-ground base. Its inputs: diffuse grindtop concrete (BC1 512),
  macrooverlay `colour_tint_IDblue` (565 16 x 16, a flat (24, 64, 180)) at opacity 0.5 (the blue of the whole plaza), decal
  `default_decal_0x2c70170a000502b7` (8888 16 x 16, white with alpha 0: no decal), decal2 `decal_Wear_GL_DT_rsparkstain_01_D` (8888
  32 x 32 grey stains, alpha 0 .. 201), lightmap, normal, specular, detail.
- The native world shader set had no `decal2environment` program (tools/generate_world_shader.py PROGRAMS), so retail_world.cpp left
  the material on map.frag's diagnostic shading, which drew it white with blue blotches. The loader also never kept the `decal2`
  texture (world_district.cpp kChannels) nor its coordinate.
- In the base districts: 2 meshes in Industrial (this slab), 2 in Downtown (road markings, decal
  `decal_roadmarkings_sp_dt_signages_01_d`), none in University.

## TU3's program (RECOVERED, shaders_final.big through tools/shader_math.py)

- `decal2environment_defaultPS` = `decalenvironment_defaultPS` plus one sampler: textures tf3 i_lightmap, tf4 i_decal, **tf5
  i_decal2**, tf6 i_detail, tf7 i_diffuse, tf8 i_macrooverlay, tf9 i_normal, tf10 i_specular, tf0 shadowAtlasBlurred; the same
  constants (CSM rows, g_vLightDir, g_vViewPos, g_envattributes[2], m_params). i_decal is fetched at r5.xy, **i_decal2 at r5.wz**.
  `decal2environment_skateparkPS` exists too (the same two fetches).
- `decal2environment_defaultVS` vs `decalenvironment_defaultVS`: one more vertex fetch (`vfetch_full r2.__yx`), then
  `o5 = (TEXCOORD0.z, TEXCOORD0.w, TEXCOORD3.y, TEXCOORD3.x)`; the decal VS writes only o5.xy.
- The meshes' vertex declaration (SKATE3_DECL_DUMP): stride 36, POSITION float3 at 0, TEXCOORD0 FLOAT16_4 at 12 (uv, decal uv),
  TEXCOORD1 16_16_16_16 at 20 (lightmap uv + frame), **TEXCOORD3 FLOAT16_2 at 28** (the second decal's uv), TANGENT at 32 (the decal
  material's stride is 32, without TEXCOORD3).

## The port (HOST carrier, TU3's program)

- `tools/generate_world_shader.py`: `decal2environment_defaultPS` in PROGRAMS, `decal2environment` in SKATEPARK_ENVIRONMENT (its
  `_skateparkPS`), `i_decal2` the 12th ROLE = bank word 43, sampled with the default (wrap) sampler (INFERRED: the stains tile; i_decal
  keeps the decal programs' clamp sampler).
- `assets/src/world_district.cpp`: `decal2` is a texture channel (binding uv_set 3); an `environment.decal2` mesh whose decal coordinate
  is FLOAT16 and that has a FLOAT16 TEXCOORD3 keeps both coordinates as their stored halves in `decal_uv`'s bits ([0] = TEXCOORD0.zw,
  [1] = TEXCOORD3, u low / v high, v not flipped) and marks its material `host_decal2_uv`.
- `renderer`: `visual_material_flags::decal2_uv` (bit 22, world materials without colorize); vertex
  attribute 13 = decal_uv's bytes as R32G32_UINT (vk_renderer.cpp; a float path could flush a half pair with v = 0, a denormal);
  map.vert unpacks them (decal_uv = i_decal's, flipped like every other v; new output `decal2_uv`, location 13); map.frag sets
  `inputs[5].zw = (1 - decal2_uv.y, decal2_uv.x)` (TU3's o5.z = v, o5.w = u).
- `viewer/src/retail_world.cpp`: `decal2environment_defaultPS` is supported; word 43 = the decal2 texture; a material without its
  binding or packed coordinates stays on the diagnostic path.
