#version 450
#extension GL_EXT_nonuniform_qualifier : require
#ifndef SKATE3_NO_SUBGROUP_VOTE
#extension GL_KHR_shader_subgroup_vote : require
#endif
#if defined(SKATE3_NATIVE_CHARACTER) || defined(SKATE3_NATIVE_WORLD)
#extension GL_EXT_spirv_intrinsics : require
#extension GL_GOOGLE_include_directive : require
#endif
// Unsupported world families retain the diagnostic approximation: (albedo over-composited with the
// embedded decal by decal alpha) x lightmap x exposure, in the textures' stored
// (gamma) space, plus a partial family-13/16 glass response from the existing
// retail reference (docs/rendering/GLASS.md). Supported native world programs
// instead execute the original translated normal/detail/specular/reflection ALU.
// Full vertex/runtime input, sampler, target and fog parity remain incomplete.
// Built as two SPIR-V variants (renderer/CMakeLists.txt, SKATE3_MAP_SPLIT): world (SKATE3_NATIVE_WORLD only: the district, merged
// skate.Park objects, dropper props) and character (SKATE3_NATIVE_CHARACTER only: skater, board, living-world actors, hair). Each
// map pipeline compiles the variant its draws need (docs/rendering/WORLD_MATERIALS.md "Map shader variants").
layout(set = 0, binding = 0) uniform texture2D textures[];
// Three uvec4 per material: [albedo, lightmap, alpha mode, cutoff bits],
// [decal, normal, specular, flags], [family, environment cube, reserved, reserved].
layout(set = 0, binding = 1, std430) readonly buffer Materials { uvec4 materials[]; };
// 0 repeat trilinear aniso (base/decal/specular), 1 lightmap clamp bilinear mip 0, 2 environment cube.
layout(set = 0, binding = 2) uniform sampler samplers[4];
layout(set = 0, binding = 3) uniform textureCube environment_maps[]; // [0] = white
// Skate 3 dynamic shadows and deck occlusion (research/SHADOWS.md).
layout(set = 0, binding = 4) uniform texture2D shadow_atlas_depth;   // shadowAtlasDepth: 1536x512 D24 cascade atlas
layout(set = 0, binding = 5) uniform texture2D shadow_atlas_blurred; // shadowAtlasBlurred: k_16_16 (depth, coverage)
layout(set = 0, binding = 6) uniform sampler shadow_point_sampler;   // TU3 8307E02C: point, BORDER, white border (RECOVERED)
layout(set = 0, binding = 7) uniform sampler shadow_border_sampler;  // TU3 8307E024: linear, BORDER, black border (RECOVERED; alpha I)
layout(set = 0, binding = 8) uniform texture2D board_occlusion;      // globaltextures.rx2 board_occlusion.Texture
layout(set = 0, binding = 9) uniform sampler board_sampler;          // bilinear clamp (INFERRED)
layout(set = 1, binding = 0, std140) uniform ShadowFrame { // set 1: the frame block alone (vk_renderer.cpp ==== texture limits ====)
    vec4 csm_row0[3];   // CSM_Mat_Row0[0..2]: cascade-0 x row, cascade 1/2 (scale.xy, offset.xy)
    vec4 csm_row1;      // CSM_Mat_Row1: cascade-0 y row
    vec4 csm_row2;      // CSM_Mat_Row2: height-ramp depth row
    vec4 self_bias;     // g_CSMSelfBias (characters)
    vec4 blur_bias;     // g_CSMBlurBias (environment)
    vec4 deck_row[3];   // f_Deck_Matrix_row1..3, rebased to world space (HOST)
    vec4 deck_params;   // f_DeckAO_Params
    vec4 deck_colour;   // f_DeckAO_Colour
    uvec4 flags;        // x shadows, y deck occlusion
    vec4 view_light; // g_ViewDotLight
    vec4 water_pca[7];
    vec4 water_time;
    // Living world look slots (FrameParams::actor_looks): i_colorize_red, i_colorize_blue, (opacity, 0, 0, 0).
    vec4 actor_look[3 * 128];
    // Create-A-Skater live stamp placement (FrameParams::cas_graphics): per zone (a, b, c, live), (d, e, f, 0).
    vec4 cas_graphic[10];
    // skate.Park item state 1 (`highlight` technique 0xBD398D6F): i_params[1] = skatepark_presentation selection[1] rgb, 0x82869008.
    vec4 park_highlight;
    // x: RenderMan+0x34786 (the world's IsSkatePark, 8279EBA0): DMOs (bank word 26 = 1) use `skatepark` (word 27) and its item
    // techniques; clear, `default` (dynamicobject*_defaultPS, word 24).
    uvec4 park_flags;
    // WorldShadow_MatRow[0..2] (research/SHADOWS.md 8): clip x, clip y and height-ramp depth rows of the static world-shadow map
    // (the WorldShadowView matrix, 827F82F8); zero while its pass is off.
    vec4 world_row[3];
    // Park-world set (research/SHADOWS.md 9): CSM_Mat_Row0_Exp[0..1], CSM_Mat_Row1_Exp, CSM_Mat_Row2_Exp (the far set's rows, zero
    // while it is off), g_CSMExpBias (S+224), g_DynamicShadowColour / g_ExponentialShadowColour / g_SelfShadowColour (S+256..S+288).
    vec4 exp_row0[2];
    vec4 exp_row1;
    vec4 exp_row2;
    vec4 exp_bias;
    vec4 dynamic_shadow_colour;
    vec4 exp_shadow_colour;
    vec4 self_shadow_colour;
    // The characters' `skatepark` programs (research/SHADOWS.md 10): g_skateparkProjectedTransform[0..1] of the world's projected
    // lightmap (TheProjectedLightMapManager 828101C0), its texture id in park_flags.y (0 = none: the white slot).
    vec4 park_projected[2];
    // HOST user exposure (FrameParams::user_exposure, 2^EV; not a TU3 input) for the stand-ins below that do not read the frame
    // exposure (pc.extra.z, which already carries it for every native program): x the linear scale, y its square root. (1, 1) = retail.
    vec4 host_exposure;
} s3_frame;
// shadowWorld 0x8AB5C317: the shadow manager's +36, the 512 x 512 D24 static world-shadow map (read as depth, point sampled).
layout(set = 0, binding = 11) uniform texture2D shadow_world_depth;
// shadowAtlasExponential: the shadow manager's +128 (827F7F90), the park far set's 1024 x 512 G16R16 log-space blurred depth.
layout(set = 0, binding = 12) uniform texture2D shadow_atlas_exp;
// Its sampler state 8307E028 (82CF5A10: linear, D3DTADDRESS_BORDER, white border; research/SHADOWS.md 9). Binding 6 is the depth
// receivers' 8307E02C (point, BORDER, white border) since round 12.
layout(set = 0, binding = 13) uniform sampler shadow_exp_sampler;

layout(push_constant) uniform Push {
    mat4 view_projection;
    vec4 camera_position;
    uvec4 mode;
    uvec4 extra;
} pc;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 lightmap_uv;
layout(location = 2) flat in uint material;
layout(location = 3) in vec2 decal_uv;
layout(location = 4) in vec3 world_position;
layout(location = 5) in vec3 world_normal;
layout(location = 6) in vec4 world_tangent;
#if !defined(SKATE3_MAP_SPLIT) || defined(SKATE3_NATIVE_CHARACTER)
layout(location = 7) in vec4 native_fog; // the character programs' fog (map.vert); not in the split world variant
#endif
layout(location = 8) in vec3 native_n;
layout(location = 9) in vec3 native_t;
layout(location = 10) in vec3 native_b;
layout(location = 11) in vec2 native_uv2;
layout(location = 12) in vec2 tree_noise_uv; // treeanimate_defaultVS o2 (map.vert; visual_material_flags::tree_animate)
layout(location = 13) in vec2 decal2_uv; // decal2environment_defaultVS o5.zw's coordinate (map.vert; visual_material_flags::decal2_uv)
layout(location = 0) out vec4 out_colour;

const uint VIEW_LIT = 0u, VIEW_ALBEDO = 1u, VIEW_LIGHTMAP = 2u, VIEW_MATERIAL = 3u, VIEW_DECAL = 4u;
const uint FLAG_DECAL_CLAMP = 1u, FLAG_TWO_SIDED = 4u, FLAG_DYNAMIC_LIT = 8u;
const uint FLAG_HAIR_PASSES = 16u;
const uint FLAG_COLORIZE = 512u; // visual_material_flags::colorize; bits 16..23 the actor look slot
const uint FLAG_CULL_BACK = 1024u; // visual_material_flags::culls_back (TU3 effect rasterizer state, research/CULLING.md)

uint hash(uint x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16; return x;
}

// Character parameter strip (tools/material_maps.py): one float per RGBA8 texel.
float strip(uint id, int i) {
    return uintBitsToFloat(packUnorm4x8(texelFetch(sampler2D(textures[nonuniformEXT(id)], samplers[0]), ivec2(i, 0), 0)));
}
vec4 strip4(uint id, int i) { return vec4(strip(id, i), strip(id, i + 1), strip(id, i + 2), strip(id, i + 3)); }
#if defined(SKATE3_NATIVE_CHARACTER) || defined(SKATE3_NATIVE_WORLD)
uint s3_native_word(uint id,int index){return packUnorm4x8(texelFetch(sampler2D(textures[nonuniformEXT(id)],samplers[0]),ivec2(index,0),0));}
uint s3_native_texture(uint id,int role){uint local=s3_native_word(id,role);return local==0u?0u:id-s3_native_word(id,6)+local;}
vec4 s3_native_constant(uint id,int guest){return strip4(id,32+4*guest);}
// Decoded single-layer 2D assets share the existing texture descriptors. Only
// the array layer (always0 for these shader fetches) is removed, not PS math.
#define s3_texture_grad(image,p,dx,dy) textureGrad(image,(p).xy,dx,dy)
#define s3_texture_lod(image,p,lod) textureLod(image,(p).xy,lod)
#define SPIRV_CROSS_BRANCH
#define SPIRV_CROSS_LOOP
#define SPIRV_CROSS_FLATTEN
#define SPIRV_CROSS_UNROLL
#ifdef SKATE3_NATIVE_CHARACTER
// The world's projected lightmap is stored with its rows flipped like the package textures (viewer/src/retail_world.cpp): the
// characters' `skatepark` programs fetch it through this V flip (the world programs' s3_world_grad / _lod bridge).
#define s3_projected_grad(image,p,dx,dy) textureGrad(image,vec2((p).x,1.0-(p).y),vec2((dx).x,-(dx).y),vec2((dy).x,-(dy).y))
#define s3_projected_lod(image,p,lod) textureLod(image,vec2((p).x,1.0-(p).y),lod)
#include "character_native.glsl"
#endif
#endif
#ifdef SKATE3_NATIVE_WORLD
#define s3_world_grad(image,p,dx,dy) textureGrad(image,vec2((p).x,1.0-(p).y),vec2((dx).x,-(dx).y),vec2((dy).x,-(dy).y))
#define s3_world_lod(image,p,lod) textureLod(image,vec2((p).x,1.0-(p).y),lod)
#define s3_world_atlas_grad(image,p,dx,dy) textureGrad(image,(p).xy,dx,dy)
#define s3_world_atlas_lod(image,p,lod) textureLod(image,(p).xy,lod)
#define s3_world_cube_grad(image,p,dx,dy) textureGrad(image,p,dx,dy)
#define s3_world_cube_lod(image,p,lod) textureLod(image,p,lod)
uint s3_world_word(uint profile,uint material,int word){uint index=(material-1u)*96u+uint(word);return packUnorm4x8(texelFetch(sampler2D(textures[nonuniformEXT(profile)],samplers[0]),ivec2(index%256u,index/256u),0));}
vec4 s3_world_four(uint profile,uint material,int word){return uintBitsToFloat(uvec4(s3_world_word(profile,material,word),s3_world_word(profile,material,word+1),s3_world_word(profile,material,word+2),s3_world_word(profile,material,word+3)));}
// i_params of dynamicobject_ghostPS: the DMO presentation entity's +0x210 vector, (1, 0, 0, 0) from the ctor 827C0FD0 with x = the
// opacity 0x827C1188 writes (research/park_editor/remaining.md 6.2.5); set in main() from the vertex before the program runs.
vec4 s3_dmo_params=vec4(1.0,0.0,0.0,0.0);
#include "world_native.glsl"
#endif
// World receiver: the shadow term of defaultenvironment_defaultPS, ucode 10..22
// (finest covering cascade by max(|x|,|y|) < 0.99), 28-33 and 51-54
// (s = saturate(1 - coverage + [blurred depth >= saturate(d - g_CSMBlurBias.x)])).
float s3_environment_csm(vec3 p) {
    const vec4 P = vec4(p, 1.0);
    const float x0 = dot(s3_frame.csm_row0[0], P), y0 = dot(s3_frame.csm_row1, P), d = dot(s3_frame.csm_row2, P);
    const vec2 c1 = vec2(x0, y0) * s3_frame.csm_row0[1].xy + s3_frame.csm_row0[1].zw;
    const vec2 c2 = vec2(x0, y0) * s3_frame.csm_row0[2].xy + s3_frame.csm_row0[2].zw;
    vec2 tc = vec2(-1.0);
    if (max(abs(c2.x), abs(c2.y)) - 0.99 < 0.0) tc = vec2(c2.x * (1.0 / 6.0) + (5.0 / 6.0), c2.y * -0.5 + 0.5);
    if (max(abs(c1.x), abs(c1.y)) - 0.99 < 0.0) tc = vec2(c1.x * (1.0 / 6.0) + 0.5, c1.y * -0.5 + 0.5);
    if (max(abs(x0), abs(y0)) - 0.99 < 0.0) tc = vec2(x0 * (1.0 / 6.0) + (1.0 / 6.0), y0 * -0.5 + 0.5);
    const vec2 blurred = textureLod(sampler2D(shadow_atlas_blurred, shadow_border_sampler), tc, 0.0).xy;
    const float infront = blurred.x >= clamp(d - s3_frame.blur_bias.x, 0.0, 1.0) ? 1.0 : 0.0;
    return clamp(1.0 - blurred.y + infront, 0.0, 1.0);
}
// postfx_deck_AO: saturate(board(uv) + |h| * params.z + colour.w); uv from the
// board-space x/z, h = board-space y. The stencil mask of characters is the
// caller's world-only condition.
vec3 s3_deck_occlusion(vec3 p) {
    const vec4 P = vec4(p, 1.0);
    const vec3 local = vec3(dot(s3_frame.deck_row[0], P), dot(s3_frame.deck_row[1], P), dot(s3_frame.deck_row[2], P));
    const vec2 tc = vec2(local.x, local.z) * s3_frame.deck_params.xy + 0.5;
    const vec3 board = textureLod(sampler2D(board_occlusion, board_sampler), tc, 0.0).xyz;
    return clamp(board + abs(local.y) * s3_frame.deck_params.z + s3_frame.deck_colour.w, 0.0, 1.0);
}
// The game's scene tone chain applied after exposure to every lit material
// (reference recomp scene_common.hlsli ToneOut, ported from the retail pixel
// shaders): input is post-exposure linear (squared-space) light.
vec3 tone_out(vec3 xe) {
    vec3 t1 = clamp(1.0 - xe, 0.0, 1.0);
    vec3 tm = max(xe * 0.25 + 0.75, vec3(1.0)) - t1 * t1;
    return clamp(sqrt(max(tm * 0.5, vec3(0.0))) * 1.41, 0.0, 1.0);
}

void main() {
#if defined(SKATE3_NATIVE_CHARACTER) || defined(SKATE3_NATIVE_WORLD)
    // The translated programs declare SampleMask. Initialize it on every path,
    // including world and approximate materials which never call those programs.
    gl_SampleMask[0] = -1;
#endif
    uvec4 m = materials[3u * material];
    uvec4 m2 = materials[3u * material + 1u];
    uvec4 m3 = materials[3u * material + 2u];
    // HOST: a live skate.Park prop carries its item-state technique in the vertex (native_uv2.y = b8 + 256 technique,
    // park_session::append_geometry; 0 default, 1 highlight, 2 0x14D5E4F4 selectededges, 3 foreground, 4 0x1202B885). Lightmap and
    // character UVs stay far below 256, so every other vertex reads 0.
    const uint park_technique = native_uv2.y > 255.5 ? uint(floor((native_uv2.y + 0.5) / 256.0)) : 0u;
    // 5 = `ghost` (0xEFCD14BE), an open-world DMO fading with distance (0x827C1188; research/park_editor/remaining.md 6.2.5): HOST, its
    // opacity (+0x210.x, i_params.x of dynamicobject_ghostPS) rides in the b8 byte (main.cpp dropper_live, 1/255 steps; the target's
    // alpha precision). Drawn by the renderer's ghost passes (depth only, then SrcAlpha / InvSrcAlpha over the scene).
    const bool dmo_ghost = park_technique == 5u;
    const float dmo_opacity = dmo_ghost ? mod(floor(native_uv2.y + 0.5), 256.0) / 255.0 : 1.0;
#ifdef SKATE3_NATIVE_WORLD
    s3_dmo_params = vec4(dmo_opacity, 0.0, 0.0, 0.0);
#endif
    bool dmo_ghost_program = false; // the material's effect has `ghost` (dynamicobject); alphatestdynamicobject keeps its technique
    bool native_character=false;
    bool native_world=false;
#ifdef SKATE3_NATIVE_WORLD
    native_world=(m2.w&64u)!=0u&&m3.w!=0u;
    // A DMO (dynamicobject / alphatestdynamicobject, bank word 26 = 1): its state-0 technique by RenderMan+0x34786 (0x827C1188; the
    // world's IsSkatePark, 8279EBA0): set `skatepark` (word 27), clear `default` (word 24). A program the material lacks inputs for
    // (word 0) keeps the diagnostic path.
    uint dmo_program=0u;
    if(native_world&&s3_world_word(m3.w,material,26)==1u){
        dmo_program=s3_world_word(m3.w,material,s3_frame.park_flags.x!=0u?27:24);
        if(dmo_program==0u)native_world=false;
    }
    // A static world material (word 26 = 2): WorldPresEntity::Update 0x82791CC0 sets `skatepark` while RenderMan+0x34786 is set
    // (research/SHADOWS.md 10, RECOVERED): its effect's `skatepark` program (word 27; 0 = the effect has none, the `default` pass
    // stays, INFERRED), which adds the park far set (shadowAtlasExponential) and g_DynamicShadowColour to the `default` program.
    else if(native_world&&s3_frame.park_flags.x!=0u&&s3_world_word(m3.w,material,26)==2u)
        dmo_program=s3_world_word(m3.w,material,27);
#endif
    bool park_highlight_in_program=false; // the DMO `highlight` programs add i_params[1] themselves
#if defined(SKATE3_NATIVE_CHARACTER) || (defined(SKATE3_MAP_SPLIT) && defined(SKATE3_NATIVE_WORLD))
    // HOST (docs/rendering/WORLD_MATERIALS.md "Map shader variants"): the split world variant keeps this flag for the gates below
    // (the DMO props carry dynamic_lit with their world bank); its draws (map, props) never reach the character branch, which only
    // the character variant (skater, board, actors) compiles.
    native_character=(m2.w & FLAG_DYNAMIC_LIT)!=0u&&m3.w!=0u;
#endif
    // HOST performance (research/PERFORMANCE.md): a translated world program (native_world, not glass, the lit view) reads none of the
    // stand-in's inputs below (the six samples, the derivative normal basis, the CSM term of the lightmap): a subgroup none of whose
    // pixels needs them skips them. Any pixel that needs them runs them with its whole subgroup, exactly as before (the implicit
    // derivatives stay in uniform control flow: a quad never spans two subgroups).
    const bool stand_in_inputs = !(native_world && !(pc.extra.w != 0u && (m3.x == 13u || m3.x == 16u)) && pc.mode.x == VIEW_LIT);
    vec4 albedo = vec4(0.0), decal = vec4(0.0);
    vec3 lightmap = vec3(0.0), masks = vec3(0.0), normal_texel = vec3(0.0), char_n = vec3(0.0), cube = vec3(0.0);
    vec3 n = normalize(world_normal);
    vec3 to_camera = normalize(pc.camera_position.xyz - world_position);
#ifdef SKATE3_NO_SUBGROUP_VOTE
    if (true) { // a device without fragment-stage subgroup vote (VkPhysicalDeviceSubgroupProperties): every pixel, as before
#else
    if (subgroupAny(stand_in_inputs)) {
#endif
    // Sample before any discard so implicit derivatives stay in uniform control flow.
    albedo = texture(sampler2D(textures[nonuniformEXT(m.x)], samplers[0]), uv); // id 0 = white
    // Lightmap atlas cells must not wrap or blend with neighbouring cells through
    // generated/anisotropic mips: the existing recomp's scene.hlsl records this
    // fetch as clamped, bilinear, mip 0 (canopy/awning brightness mismatch).
    lightmap = textureLod(sampler2D(textures[nonuniformEXT(m.y)], samplers[1]), lightmap_uv, 0.0).rgb;
    vec2 duv = (m2.w & FLAG_DECAL_CLAMP) != 0u ? clamp(decal_uv, 0.0, 1.0) : decal_uv;
    decal = texture(sampler2D(textures[nonuniformEXT(m2.x)], samplers[0]), duv);
    masks = texture(sampler2D(textures[nonuniformEXT(m2.z)], samplers[0]), uv).rgb;
    // Skater/board maps (dynamic path): slot 0 is white, so absence is handled by the ids.
    normal_texel = texture(sampler2D(textures[nonuniformEXT(m2.y)], samplers[0]), uv).rgb;
    // Derivative normal basis of the existing retail character port
    // (retail_character_common.wgsl character_normal), evaluated in uniform flow.
    {
        vec3 n0 = normalize(world_normal);
        vec3 rpos = world_position - pc.camera_position.xyz;
        vec3 dp1 = dFdx(rpos), dp2 = dFdy(rpos);
        vec2 du1 = dFdx(uv), du2 = dFdy(uv);
        vec3 tt = cross(dp2, n0) * du1.x + cross(n0, dp1) * du2.x;
        vec3 bb = cross(dp2, n0) * du1.y + cross(n0, dp1) * du2.y;
        tt *= -inversesqrt(max(dot(tt, tt), 1e-12));
        bb *= inversesqrt(max(dot(bb, bb), 1e-12));
        vec2 nm = normal_texel.xy * 2.0 - 1.0;
        char_n = normalize(nm.x * tt + nm.y * bb + n0 * sqrt(clamp(1.0 - dot(nm, nm), 0.0, 1.0)));
    }
    // Reference cube lookup negates x and y of the reflection (retail_world.wgsl);
    // mip bias follows the reference's resolution-dependent log2(width / 640).
    vec3 reflected = reflect(to_camera, n);
    cube = texture(samplerCube(environment_maps[nonuniformEXT(m3.y)], samplers[2]),
                   vec3(-reflected.x, -reflected.y, reflected.z), log2(float(pc.extra.x) / 640.0)).rgb;
    }
    // Defer alpha rejection until native texture gradients have been evaluated.
    // Terminating lanes here makes subsequent native derivatives undefined.
    bool glass = pc.extra.w != 0u && (m3.x == 13u || m3.x == 16u);
    // Back faces of materials TU3 culls (glass included). The opaque pipeline culls them in the rasterizer; the sorted blend draw is
    // unculled and drops them here, the same image. One primitive covers a whole quad, so this never splits a derivative quad.
    if ((m2.w & FLAG_CULL_BACK) != 0u && !gl_FrontFacing) discard;

    float exposure = uintBitsToFloat(pc.extra.y);
    if (m.y == 0u) lightmap = vec3(1.0 / max(exposure, 1e-3)); // no lightmap: show albedo as-is
    const bool world_receiver = (m2.w & FLAG_DYNAMIC_LIT) == 0u;
    // defaultenvironment_defaultPS ucode 62-64: lightmap^2 = min(lightmap^2, s + (0.05, 0.09, 0.13)).
    if (stand_in_inputs && world_receiver && m.y != 0u && s3_frame.flags.x != 0u)
        lightmap = sqrt(min(lightmap * lightmap, vec3(s3_environment_csm(world_position)) + vec3(0.05, 0.09, 0.13)));
    bool has_decal = m2.x != 0u;
    // RECOVERED from the original decalenvironment_defaultPS (translated disassembly):
    // base = lerp(diffuse.rgb^2, decal.rgb^2, decal.a), i.e. the blend happens in
    // squared ("linear") space with the decal's own alpha. The rest of this shader is
    // still the basic stand-in, so convert back with sqrt for the gamma-space product below.
    vec3 base = has_decal ? sqrt(mix(albedo.rgb * albedo.rgb, decal.rgb * decal.rgb, decal.a)) : albedo.rgb;
    const uint look_slot = (m2.w >> 16) & 255u;
    if (look_slot != 0u && (m2.w & FLAG_COLORIZE) != 0u) {
        // RECOVERED from livingworld_stamp_defaultPS ucode 10-21 / vehicle_defaultPS 33-39 (translated disassembly): the
        // squared diffuse; a texel with G^2 under 0.001225 is mask and becomes R^2 i_colorize_red + B^2 i_colorize_blue.
        // The rest of the pedestrian / vehicle program is not ported (the dynamic-lit stand-in below shades it).
        const vec3 d2 = base * base;
        if (0.001225 > d2.g) base = sqrt(d2.r * s3_frame.actor_look[3u * look_slot - 3u].rgb + d2.b * s3_frame.actor_look[3u * look_slot - 2u].rgb);
    }
    vec3 lit = base * lightmap * exposure;
    bool character = false;
    float native_alpha=1.0;
#ifdef SKATE3_NATIVE_WORLD
    if(native_world){
        vec4 inputs[16];for(int i=0;i<16;++i)inputs[i]=vec4(0);
        inputs[0]=vec4(uv.x,1.0-uv.y,lightmap_uv.x,1.0-lightmap_uv.y);
        inputs[1]=vec4(native_n,uintBitsToFloat(s3_world_word(m3.w,material,20)));
        inputs[2]=vec4(native_t,uintBitsToFloat(s3_world_word(m3.w,material,22)));
        inputs[3]=vec4(native_b,uintBitsToFloat(s3_world_word(m3.w,material,21)));
        inputs[4]=vec4(world_position,uintBitsToFloat(s3_world_word(m3.w,material,23)));inputs[5]=vec4(0,0,0,1);inputs[6]=vec4(0,0,0,1);
        if((m2.w&2u)!=0u)inputs[5]=vec4(decal_uv.x,1.0-decal_uv.y,0,0);
        // decal2environment_defaultVS (RECOVERED, translated listing): o5 = (TEXCOORD0.zw, TEXCOORD3.y, TEXCOORD3.x), the PS samples
        // i_decal2 at r5.wz (research/WORLD_MATERIALS_DECAL2.md); visual_material_flags::decal2_uv without colorize
        if((m2.w&(4194304u|512u))==4194304u)inputs[5].zw=vec2(1.0-decal2_uv.y,decal2_uv.x);
        if((m2.w&128u)!=0u)inputs[1]=vec4(world_position,0);
        // Tree families: fog off; treeanimate o2 (the noise uv) from map.vert's sway when the material has its inputs (flag 4096,
        // research/TREE_ANIMATION.md), else the frozen bridge (o2 = uv: the sway at time 0).
        if((m2.w&256u)!=0u){inputs[1]=vec4(0,0,0,1);inputs[2]=(m2.w&4096u)!=0u?vec4(tree_noise_uv,inputs[0].zw):inputs[0];}
        if(s3_world_word(m3.w,material,25)==1u){inputs[1]=vec4(world_position,1);inputs[2]=vec4(0,0,0,1);} // simple/alphatest/water VS: o1=position, o2=fog
        const uint park_vs=s3_world_word(m3.w,material,25);
        // The proxy world (proxyworld_defaultVS, RECOVERED from its translated listing): o0.xy = uv, o1 = fog (fog factor x
        // g_FogColour.xyz, 1 + g_FogColour.w x factor); fog off (0, 0, 0, 1) as for the world programs. Layout 5.
        if(park_vs==5u)inputs[1]=vec4(0,0,0,1);
        // ocean_defaultVS (6; 5 is the frustum-cull branch's proxyworld layout): o0 (uv, the second uv set: the lightmap's, kept signed by the reader), o1 position, o2 fog, o3
        // (i_macroOverlayUVScale, 0, 0, 0). oceanreflection_defaultVS (7): o0 (uv, position.y), o1 fog. RECOVERED from the translated
        // VS listings (ocean_defaultVS 11..14, oceanreflection_defaultVS 9..11); fog off (0, 0, 0, 1) as for the other world programs.
        if(park_vs==6u){inputs[1]=vec4(world_position,1);inputs[2]=vec4(0,0,0,1);inputs[3]=vec4(uintBitsToFloat(s3_world_word(m3.w,material,20)),0,0,0);}
        if(park_vs==7u){inputs[0]=vec4(uv.x,1.0-uv.y,world_position.y,0);inputs[1]=vec4(0,0,0,1);for(int i=2;i<7;++i)inputs[i]=vec4(0);}
        // baseincandescent_defaultVS / scrollincandescent_defaultVS (8; RECOVERED from the translated listings): o0 = (uv, the second uv
        // set), the scroll VS adding g_fAnimationTime x (i_uAnimationSpeed, i_vAnimationSpeed) (bank words 20 / 21, 0 for the base effect)
        // to o0.xy; o1 fog, off (0, 0, 0, 1) as for the other world programs. g_fAnimationTime: INFERRED as the elapsed seconds (its
        // writer is not located; RenderMan+0x443D0, registered by hash 0xE5A76988 at 826DD818), here the frame clock water_time.x.
        if(park_vs==8u){inputs[0].xy+=s3_frame.water_time.x*vec2(uintBitsToFloat(s3_world_word(m3.w,material,20)),uintBitsToFloat(s3_world_word(m3.w,material,21)));inputs[1]=vec4(0,0,0,1);}
        if(park_vs>=2u&&park_vs<=4u){
            // skate.Park pieces: environmentpark{decal (2), diffuse (3), alphatest (4)}_defaultVS interpolators, RECOVERED from the
            // translated VS listings: decal o0 (uv, projected uv) o1 N o2 T o3 (B, i_detailNormalUVScale) o4 (position, i_embeddedDecal)
            // o5 decal uv o6 fog o7 i_tint_colour; diffuse o0 (uv, projected uv) o1 N o2 T o3 B o4 (position, 1) o5 fog o6 i_tint_colour;
            // alphatest o0 uv o1 N o2 T o3 B o4 (position, 1) o5 fog o6 (0, i_detailNormalUVScale, 0, 0) o7 i_tint_colour (its PS
            // projects the lightmap itself); the DMOs' dynamicobject_defaultVS is the alphatest one without o7 (layout 4, the DMO
            // programs do not read o7). The projected uv is the VS's dp4 of g_skateparkProjectedTransform (bank 64..71) with
            // (position, 1): affine, so evaluated here per fragment. Fog off (0, 0, 0, 1) as for the world programs. HOST: N/T/B are
            // the converted object's frame (map.vert bridge), not the VS's part-matrix rotation of the original streams.
            const vec4 P=vec4(world_position,1);
            const vec2 projected=vec2(dot(s3_world_four(m3.w,material,64),P),dot(s3_world_four(m3.w,material,68),P));
            vec4 tint=s3_world_four(m3.w,material,84);
            // HOST: a live skate.Park piece (park palette material, tint sentinel -1) carries its block A tint in the vertex
            // (native_uv2 = (r8 + 256 g8, b8); DebugViewer::park_tint_uv). The value is the same i_tint_colour (r, g, b, 1).
            if(tint.x<0.0){const float rg=floor(native_uv2.x+0.5);tint=vec4(mod(rg,256.0)/255.0,floor(rg/256.0)/255.0,mod(floor(native_uv2.y+0.5),256.0)/255.0,1.0);}
            const float detail=uintBitsToFloat(s3_world_word(m3.w,material,21));
            inputs[0]=vec4(uv.x,1.0-uv.y,park_vs==4u?vec2(0):projected);
            inputs[1]=vec4(native_n,0);inputs[2]=vec4(native_t,0);inputs[3]=vec4(native_b,park_vs==2u?detail:0.0);
            inputs[4]=vec4(world_position,park_vs==2u?uintBitsToFloat(s3_world_word(m3.w,material,23)):1.0);
            if(park_vs==2u){inputs[5]=vec4(decal_uv.x,1.0-decal_uv.y,0,0);inputs[6]=vec4(0,0,0,1);inputs[7]=tint;}
            else if(park_vs==3u){inputs[5]=vec4(0,0,0,1);inputs[6]=tint;}
            else{inputs[5]=vec4(0,0,0,1);inputs[6]=vec4(0,detail,0,0);inputs[7]=tint;}
        }
        // skate.Park item techniques (0x82869008 / 0x827C1188): the program the effect's SetTechnique binds for the item's
        // technique (RECOVERED bindings, loader 82CF89C0): the park effects' environmentpark*_foregroundPS for 3 / 4 (no CSM, no
        // projected lightmap); the DMO effects' *_highlightPS (1, i_params[1] added in the program) and *_foregroundPS (3 / 4).
        const uint material_program=dmo_program!=0u?dmo_program:s3_world_word(m3.w,material,24);
        const uint program=park_technique!=0u?s3_world_technique_program(material_program,park_technique):material_program;
        park_highlight_in_program=park_technique==1u&&program!=material_program;
        dmo_ghost_program=dmo_ghost&&program!=material_program; // dynamicobject_ghostPS (5 -> 83084A30); alphatest: none (I: keeps `default`)
        vec4 result=s3_native_world_program(program,m3.w,material,inputs);lit=result.rgb;native_alpha=result.a;character=true;
    }else
#endif
#ifdef SKATE3_NATIVE_CHARACTER
    if(native_character){
        vec4 inputs[16];for(int i=0;i<16;++i)inputs[i]=vec4(0);
        inputs[0]=vec4(uv,native_uv2);inputs[1]=vec4(native_n,0);inputs[2]=vec4(native_t,0);inputs[3]=vec4(native_b,0);
        inputs[4]=vec4(world_position,1);inputs[5]=native_fog;
        // A stamped part (bank word 12 = zone slot + 1): the cacstamp vertex programs pass i_customGraphic (c190 / c191) x the
        // second UV as the i_decal coordinate (o0.zw), research/CREATE_A_SKATER.md "Stamps". The live zone map comes from the
        // frame (the set's adjust screens), else the bank's own (words 20..25, the placement it was built with). Outside the
        // stamp the sheet's edge texels repeat (I: a clamped decal sampler).
        const uint stamp_zone=s3_native_word(m3.w,12);
        if(stamp_zone!=0u&&stamp_zone<=5u){
            const uint z=2u*(stamp_zone-1u);
            vec3 r0=s3_frame.cas_graphic[z].xyz,r1=s3_frame.cas_graphic[z+1u].xyz;
            if(s3_frame.cas_graphic[z].w==0.0){
                r0=uintBitsToFloat(uvec3(s3_native_word(m3.w,20),s3_native_word(m3.w,21),s3_native_word(m3.w,22)));
                r1=uintBitsToFloat(uvec3(s3_native_word(m3.w,23),s3_native_word(m3.w,24),s3_native_word(m3.w,25)));
            }
            const vec2 mapped=vec2(dot(r0,vec3(native_uv2,1.0)),dot(r1,vec3(native_uv2,1.0)));
            const vec2 edge=0.5/vec2(textureSize(sampler2D(textures[nonuniformEXT(s3_native_texture(m3.w,4))],samplers[0]),0));
            inputs[0].zw=clamp(mapped,edge,1.0-edge);
        }
        // SkaterPresEntity / CACPresEntity::Update 0x827823D8: `skatepark` while RenderMan+0x34786 (the world's IsSkatePark, the
        // frame's park_flags.x), else `default` (research/SHADOWS.md 10, RECOVERED); an effect without one keeps its program.
        vec4 result=s3_frame.park_flags.x!=0u?s3_native_character_program(s3_native_character_skatepark(s3_native_word(m3.w,7)),m3.w,inputs)
                                             :s3_native_character(m3.w,inputs);
        lit=result.rgb;native_alpha=result.a;character=true;
        // Hair's alpha is continuous strand coverage, composited by its two
        // opposite-cull passes. The GLB's inferred MASK cutoff must not clip it.
        if((m2.w & FLAG_HAIR_PASSES)==0u&&m.z==1u&&native_alpha<uintBitsToFloat(m.w))discard;
    }else
#endif
    if ((m2.w & FLAG_DYNAMIC_LIT) != 0u && m3.z != 0u) {
        // Port of the existing retail character shading (retail_character_common.wgsl
        // shade_character): native per-material rows, default SH, authored map sun and
        // retail scene exposure 2.5 from the parameter strip. No dynamic shadow term.
        uint id = m3.z;
        vec4 r0 = strip4(id, 0), r1 = strip4(id, 4), r2 = strip4(id, 8), r3 = strip4(id, 12);
        vec4 r5 = strip4(id, 20), r6 = strip4(id, 24), r7 = strip4(id, 28);
        vec4 light = strip4(id, 37);
        vec3 vn = m2.y != 0u ? char_n : n;
        if (!gl_FrontFacing) vn = -vn;
        vec3 d = base * base;
        vec3 vd = to_camera;
        float smask = m2.z != 0u ? masks.r : albedo.a;
        vec3 shaded;
        if (strip(id, 36) > 0.0) {
            float ndl = clamp(dot(vn, light.xyz), 0.0, 1.0);
            float fres = pow(1.0 - clamp(dot(vn, vd), 0.0, 1.0), max(r2.w, 1.0));
            vec3 hl = r1.rgb * (clamp(ndl * 0.75 + 0.25, 0.0, 1.0) + r5.w * 0.25) + r6.rgb * fres * clamp(ndl * 1.75 + 0.25, 0.0, 1.0);
            shaded = d * hl * light.w;
        } else {
            vec3 v = vn * r7.y;
            vec3 irr = clamp(strip4(id, 41).rgb + v.x * vec3(strip(id, 44), strip(id, 45), strip(id, 46))
                + v.y * vec3(strip(id, 47), strip(id, 48), strip(id, 49)) + v.z * vec3(strip(id, 50), strip(id, 51), strip(id, 52))
                + v.x * v.z * vec3(strip(id, 53), strip(id, 54), strip(id, 55)) + v.z * v.y * vec3(strip(id, 56), strip(id, 57), strip(id, 58))
                + v.y * v.x * vec3(strip(id, 59), strip(id, 60), strip(id, 61)) + (3.0 * v.z * v.z - 1.0) * vec3(strip(id, 62), strip(id, 63), strip(id, 64))
                + (v.x * v.x - v.y * v.y) * vec3(strip(id, 65), strip(id, 66), strip(id, 67)), 0.0, 1.0);
            float ndl = dot(vn, light.xyz);
            vec3 lit_c = r1.rgb * clamp(ndl, 0.0, 1.0) + irr * r5.w;
            float fb = 1.0 - clamp(dot(vn, vd), 0.0, 1.0);
            float kfres = pow(max(fb, 1e-6), r1.w), rfres = pow(max(fb, 1e-6), r0.z);
            vec3 rd = normalize(light.xyz * vec3(-1.0, 0.2, -1.0) - vd);
            lit_c += clamp(rfres * clamp(dot(vn, rd), 0.0, 1.0), 0.0, 1.0) * r6.rgb;
            vec3 kr = light.xyz - 2.0 * ndl * vn;
            float ks = pow(clamp(dot(vd, -kr), 0.0, 1.0), r2.w) * (ndl >= 0.0 ? 1.0 : 0.0);
            vec3 rr = rd - 2.0 * dot(vn, rd) * vn;
            float rs = pow(clamp(dot(vd, -rr), 0.0, 1.0), r3.w) * rfres;
            vec3 spec = clamp((ks * r2.rgb * kfres + rs * r3.rgb) * smask * smask, 0.0, 1.0);
            shaded = (d * lit_c + spec) * r0.y * light.w;
        }
        lit = tone_out(shaded * exposure * s3_frame.host_exposure.x); // HOST user exposure before the tone chain, as the native programs
        character = true;
    } else if ((m2.w & FLAG_DYNAMIC_LIT) != 0u) {
        // HOST presentation stand-in for the unrecovered Xenos character shader:
        // tangent-space normal map, hemisphere sky/ground ambient, one sun and a
        // roughness-scaled Blinn highlight. Constants are display choices, not retail data.
        vec3 nn = n;
        if (m2.y != 0u && dot(world_tangent.xyz, world_tangent.xyz) > 1e-4) {
            vec3 t = normalize(world_tangent.xyz - nn * dot(nn, world_tangent.xyz));
            vec3 b = cross(nn, t) * (world_tangent.w < 0.0 ? -1.0 : 1.0);
            vec3 tn = normal_texel * 2.0 - 1.0;
            nn = normalize(t * tn.x + b * tn.y + nn * tn.z);
        }
        if (!gl_FrontFacing) nn = -nn;
        const vec3 sun_dir = normalize(vec3(0.35, 0.85, 0.40));
        const vec3 sun = vec3(1.0, 0.96, 0.88) * 0.72;
        vec3 ambient = mix(vec3(0.30, 0.27, 0.22), vec3(0.52, 0.58, 0.68), nn.y * 0.5 + 0.5);
        float ndl = max(dot(nn, sun_dir), 0.0);
        float roughness = m2.z != 0u ? masks.r : 0.75;
        vec3 h = normalize(sun_dir + to_camera);
        float gloss = mix(12.0, 96.0, 1.0 - roughness);
        float spec = pow(max(dot(nn, h), 0.0), gloss) * 0.35 * (1.0 - roughness) * (1.0 - roughness) * ndl;
        lit = (base * (ambient + sun * ndl) + sun * spec) * exposure * s3_frame.host_exposure.y; // gamma-space output: sqrt of the HOST scale
    }
    if (!native_character && m.z == 1u && (native_world ? native_alpha : albedo.a) < uintBitsToFloat(m.w)) discard;
    if (look_slot != 0u) {
        // The instance opacity (i_params.x, cLivingWorldPresEntity::Update's distance fade). HOST: a 4x4 ordered dither in
        // the opaque pass instead of the game's transparent technique (no sorting).
        const float opacity = s3_frame.actor_look[3u * look_slot - 1u].x;
        const uvec2 q = uvec2(gl_FragCoord.xy) & 3u;
        const uint bayer[16] = uint[16](0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u);
        if (opacity <= (float(bayer[q.y * 4u + q.x]) + 0.5) / 16.0) discard;
    }
    float alpha = (native_character || native_world) ? native_alpha : m.z == 2u ? albedo.a : 1.0;
    if (dmo_ghost) {
        // `ghost` pass 1 blend 8307DE9C: SrcAlpha / InvSrcAlpha on RGB with alpha test GREATEREQUAL 1 (of 255); pass 0 (8307DE88) writes
        // depth only, untested (renderer: pc.mode.w = 1 in pass 1). HOST: the discard stands for the fixed alpha test. dynamicobject_ghostPS
        // outputs the opacity as alpha (R); a material whose effect has no `ghost` (alphatestdynamicobject, I: keeps its state-0
        // technique) stays opaque after its own cutoff above; the diagnostic path (no native program) takes the opacity (HOST).
        alpha = dmo_ghost_program ? native_alpha : native_world ? 1.0 : dmo_opacity;
        // HOST: a prop at opacity 0 leaves out pass 0 too, its depth would hide what is drawn later behind it (the map's glass and water)
        if ((pc.mode.w == 1u || dmo_opacity == 0.0) && alpha < 1.0 / 255.0) discard;
    }
    if (glass) {
        // Partial family 13/16 response from the existing retail reference:
        // alpha-scaled lightmapped diffuse in squared space, alpha-squared output.
        // Family 13 adds the environment reflection, gated by the specular B mask
        // and lightmap green. Not the complete Xenos shader.
        vec3 linear_light = base * base * lightmap * lightmap * albedo.a;
        if (m3.x == 13u && m3.y != 0u && m2.z != 0u) {
            float rl = 0.3 * clamp(4.0 * masks.z - 2.6, 0.0, 1.0);
            float lum = lightmap.g * lightmap.g + rl * (1.0 - lightmap.g * lightmap.g);
            linear_light += cube * lum * masks.z * 1.5;
        }
        lit = sqrt(max(linear_light, vec3(0.0))) * exposure * s3_frame.host_exposure.y; // = sqrt(linear x the HOST user exposure)
        if (m.z == 2u) alpha = albedo.a * albedo.a;
    }
    vec3 colour;
    if (pc.mode.x == VIEW_ALBEDO) colour = albedo.rgb;
    else if (pc.mode.x == VIEW_LIGHTMAP) colour = m.y != 0u ? lightmap : vec3(1.0, 0.0, 1.0);
    else if (pc.mode.x == VIEW_MATERIAL) {
        uint h = hash(material * 0x9e3779b9u);
        colour = vec3(h & 255u, (h >> 8) & 255u, (h >> 16) & 255u) / 255.0;
    } else if (pc.mode.x == VIEW_DECAL)
        colour = has_decal ? mix(vec3(0.15), decal.rgb, decal.a) : vec3(0.15);
    else {
        // World (lightmapped, non-glass): feed the stand-in's result to the game's tone
        // chain in squared space. The exact per-family world constants are not ported,
        // so the input scale is approximate; characters already feed it directly.
        colour = (character || glass || (m2.w & FLAG_DYNAMIC_LIT) != 0u) ? lit : tone_out(lit * lit * uintBitsToFloat(pc.extra.z));
    }
    // skate.Park item state 1 (`highlight` 0xBD398D6F, environmentpark*_highlightPS): the default program's output plus
    // i_params[1] (`add oC0, r0, c20` after the sqrt), RECOVERED; the w lane (+528.w, never written by 0x82869008) is not added.
    if (park_technique == 1u && !park_highlight_in_program && pc.mode.x == VIEW_LIT) colour += s3_frame.park_highlight.rgb;
    if (world_receiver && (m2.w&128u)==0u && s3_frame.flags.y != 0u && pc.mode.x == VIEW_LIT) colour *= s3_deck_occlusion(world_position);
    out_colour = vec4(min(colour, vec3(1.0)), alpha);
}
