// SPDX-License-Identifier: GPL-3.0-only
// C++ port of the SKATE01..14 package reader from skate-3-rust-engine
// (crates/skate-data/src/skate_map.rs, GPL-3.0, (c) its contributors; format by
// dumbad / SK8R15 tooling). Field order and validation follow that reader.
//
// IMPORTANT: a .skate file is a CONVERTED INTERMEDIATE produced by the Rust
// project's setup pipeline from the original disc data. Positions, UVs,
// indices, lightmaps and mip-0 texels are original; normals may be
// face-averaged, mips/BC compression are discarded, and PBR fields/alpha
// classification are inferred (see docs/rendering/VISUAL_ASSETS.md section 2).
// It is used for a basic diagnostic render, not as the parity asset path.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::assets {

// Decoded v12+ retail material block (layout: map_writer.py material writer).
// ORIGINAL (from the disc's RX2 material table): guid, handle, group,
// shader (the AttribulatorMaterialName), role -> texture bindings, raw params.
// INFERRED by the Rust writer's hand rules: family, render_flags, and each
// binding's uv_set / clamp flags. Keep that distinction when using them.
struct RetailTextureBinding {
    std::string role;              // diffuse, lightmap, decal, normal, specular, ... (original)
    std::uint32_t texture{};       // one-based package texture id, 0 = none
    std::uint32_t uv_set{};        // 0 base, 1 lightmap, 2 decal (INFERRED from role)
    bool clamp_u{}, clamp_v{};     // INFERRED from role/shader name
};
struct RetailParameter {
    std::string name;
    std::vector<std::string> values; // raw strings as authored
};
struct RetailMaterial {
    std::uint64_t guid{};
    std::uint32_t handle{};
    std::int32_t group{};
    std::string shader;            // e.g. "environment.default"
    std::uint32_t family{};        // INFERRED classification (Rust retail_material.py)
    std::uint32_t render_flags{};  // INFERRED
    std::vector<RetailTextureBinding> bindings;
    std::vector<RetailParameter> parameters;
    std::string provenance_json;   // {asset_id, mesh_index, source_offsets}

    const RetailTextureBinding* binding(std::string_view role) const;
    const RetailParameter* parameter(std::string_view name) const;
};

struct SkateMaterial {
    std::string name;
    std::uint32_t flags{};
    float friction{}, restitution{};
    std::array<float, 3> colour{};
    float roughness{}, emissive{};
    // Albedo, indirect (lightmap), normal, ORM, emissive. One-based; 0 = none.
    std::array<std::uint32_t, 5> textures{};
    float indirect_strength{};
    std::uint32_t alpha_mode{};        // 0 opaque, 1 mask, 2 blend (inferred by the pipeline)
    float alpha_cutoff = 0.5f;
    std::uint32_t audio = 3, physics = 1, pattern = 0;
    std::optional<std::uint32_t> depth_layer;
    std::vector<std::uint8_t> retail_definition; // raw v12+ retail block, empty if absent
    std::optional<RetailMaterial> retail;        // decoded form of retail_definition
    std::uint32_t native_world_params{}; // HOST bank attachment; not a wire field
    // HOST bank attachment, not a wire field: a material of TU3's `scrollincandescent` effect (incandescent.backlituvscroll) whose
    // scrollincandescent_defaultVS UV scroll map.vert runs. The bank (viewer/src/retail_world.cpp) holds i_uAnimationSpeed /
    // i_vAnimationSpeed in words 28 / 29 (research/UV_SCROLL_TICKER.md).
    std::uint32_t uv_scroll_params{};
    // HOST, not wire fields (research/TREE_ANIMATION.md): the district loader stored this `animated.*` mesh's TEXCOORD1 z / w (TU3's
    // per-vertex sway weights, signed normalized) in the vertices' decal_uv; retail_world.cpp sets tree_animation for a `treeanimate`
    // material whose bank holds m_params[0..2] (words 0, 48, 52), so map.vert runs treeanimate_defaultVS's sway.
    bool host_animation_weights = false;
    bool tree_animation = false;
    // HOST, not a wire field (research/WORLD_MATERIALS_DECAL2.md): an `environment.decal2` mesh's vertices carry both decal coordinates as
    // the stored half floats, packed in decal_uv's bits: [0] = TEXCOORD0.zw (i_decal), [1] = TEXCOORD3 (i_decal2), each u in the low
    // 16 bits and v (not flipped) in the high ones; map.vert unpacks them (visual_material_flags::decal2_uv).
    bool host_decal2_uv = false;
    // HOST (skate.Park piece instance, merge_skate_object): the piece's stored paint tint (park block A r, g, b), TU3's
    // i_tint_colour of the environmentpark programs. Not a wire field; nullopt for everything else.
    std::optional<std::array<float, 3>> park_tint;
    bool host_dynamic_lit = false;       // HOST, not a wire field: draw with the sun + ambient path (object dropper props have no lightmap)
};

struct GpuTexture; // xenos_texture.hpp

struct SkateTexture {
    std::string name;
    std::uint32_t width{}, height{};
    std::uint32_t colour_space{};
    std::vector<std::uint8_t> rgba; // RGBA8 mip 0, rows as stored (flipped by the writer)
    // HOST (not a wire field): the original texture this entry stands for, read from the game's world streams (stored format and
    // every stored mip, rows flipped like `rgba`; world_texture_stream.hpp). When set the renderer uploads it instead of `rgba`
    // (which may then be empty), so the GPU keeps TU3's BC data and mip chain.
    std::shared_ptr<const GpuTexture> original;
};

// Exactly the 56-byte v12+ wire layout (44 bytes before v12 is widened on read).
struct SkateVertex {
    float position[3];
    float normal[3];
    float uv[2];
    float lightmap_uv[2];
    std::uint32_t material; // one-based
    float decal_uv[2];
    std::int8_t tangent_frame[4];
};
static_assert(sizeof(SkateVertex) == 56);

struct SkateCollision {
    std::array<std::array<float, 3>, 3> points{};
    std::uint32_t surface{}, material{};
    std::optional<std::array<std::uint8_t, 3>> native_edges;
};

struct SkateGeometry {
    std::vector<SkateVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<SkateCollision> collision;
};

struct SkateRail {
    std::string name;
    bool closed{};
    std::vector<std::array<float, 3>> points;
    std::vector<std::uint8_t> native; // representation 1 raw bytes
};

struct SkateDoor {
    std::string name;
    std::array<std::array<float, 3>, 6> frame{};
    std::array<float, 5> motion{};
    std::optional<std::array<float, 3>> response;
    float friction{}, restitution{};
    std::uint32_t surface{};
    SkateGeometry geometry;
};

struct SkateLight {
    std::string name;
    std::uint32_t kind{};
    std::array<float, 3> position{}, direction{}, colour{};
    float intensity{}, range{}, radius{}, inner_cos{}, outer_cos{};
};

struct SkateRoute {
    SkateRail rail;
    std::uint32_t skaters{};
    float speed{}, spacing{};
};

struct SkateExtension {
    std::array<char, 4> tag{};
    std::uint32_t schema{};
    std::vector<std::uint8_t> payload;
};

struct SkateMap {
    std::uint32_t version{};
    std::string name;
    std::array<float, 3> spawn{};
    float heading{};
    std::vector<float> environment; // 12, 14 or 45 floats (pipeline defaults, not authored)
    std::vector<SkateMaterial> materials;
    std::vector<SkateTexture> textures;
    SkateGeometry geometry;
    std::vector<SkateRail> rails;
    std::vector<SkateDoor> doors;
    std::vector<SkateLight> lights;
    std::vector<SkateRoute> routes;
    std::vector<SkateExtension> extensions;
    // HOST (not a wire field): the map's own vertex and index counts before the first merge_skate_object appended an object
    // after them. Sidecars made for the original district (the .s3frames fingerprint) cover only that leading part.
    std::optional<std::array<std::size_t, 2>> unmerged_geometry;
    // HOST (not a wire field): read from the retail world stream with every vertex's RX2 frame already applied
    // (world_district.hpp load_district); the .s3frames sidecar made for the converted package does not apply to it.
    bool frames_applied = false;
    // HOST (not a wire field): the pictures of the player's team in the world (research/CAREER_STORY.md 75). Each has a texture of its
    // own, a copy of the one its material names, so the host can show the team's logo or a poster there.
    struct TeamSurface {
        std::uint32_t texture{}; // one-based
        std::uint64_t brand{};   // the challenge_team_brand record
        std::string start;       // the material's own texture
    };
    std::vector<TeamSurface> team_surfaces;
};

struct SkateLoadOptions {
    unsigned decode_workers = 0;  // 0 = hardware concurrency (capped at 8)
    bool decode_textures = true;  // false: keep texture headers only (fast inspection)
    bool render_only_collision = false; // HOST: a map without collision (character-creator set) uses its visible triangles instead of failing
    // HOST: textures (by name) left undecoded (rgba empty) because the game's original replaces them (world_texture_stream.hpp).
    std::function<bool(std::string_view name)> skip_texture_decode;
};

// Throws std::runtime_error ("SKATE: ...") on malformed or unsupported input.
// Supports SKATE01..14 with storage methods 0 (raw) and 1 (zlib). SKATE15
// (zstd and storage transforms) is rejected explicitly.
SkateMap parse_skate_map(std::span<const std::uint8_t> bytes, const SkateLoadOptions& = {});
SkateMap load_skate_map(const std::filesystem::path&, const SkateLoadOptions& = {});
// A material that shows a picture of the player's team: every use of the texture `start` (one-based, 0 = none) gets a team surface
// instead, one per record and start (827CA188 replaces the texture in every parameter that holds it).
void use_team_surface(SkateMap& map, SkateMaterial& material, std::uint64_t brand, std::uint32_t start);

// HOST (skate.Park editor): appends a render-only object map (tools/park/convert_park_objects.py) to `map`, rotated by `yaw`
// radians about +Y and moved to `position`: its textures, materials, vertices, indices and collision triangles, with the
// one-based texture / material ids shifted, and its native grind rails (renamed "object:<instance>/<name>"). Returns the object's
// collision triangles in world space. `tint` (a park template piece's stored r, g, b) is set as park_tint on this instance's copies
// of the object's materials (each instance has its own), for the park programs' i_tint_colour (viewer/src/retail_world.cpp).
std::vector<SkateCollision> merge_skate_object(SkateMap& map, const SkateMap& object, std::array<float, 3> position, float yaw,
                                               std::string_view instance = {}, std::optional<std::array<float, 3>> tint = std::nullopt);
// The same with a full rotation (skate.Park templates tilt and roll pieces): `rotation` holds three rows, the object's local
// +X, +Y and +Z axes in world space (RenderWare Matrix44Affine order), so a local point v goes to v.x row0 + v.y row1 + v.z row2
// + position. The yaw overload is this one with rows (cos, 0, -sin), (0, 1, 0), (sin, 0, cos).
std::vector<SkateCollision> merge_skate_object(SkateMap& map, const SkateMap& object, std::array<float, 3> position,
                                               const std::array<std::array<float, 3>, 3>& rotation, std::string_view instance = {},
                                               std::optional<std::array<float, 3>> tint = std::nullopt);
// The rows TU3 builds from a park piece's stored unit quaternion (x, y, z, w) (terrain reader sub_82868318, RECOVERED from its
// VMX128 code; research/PARK_TEMPLATES.md): row0 = (1-2(y2+z2), 2(xy+wz), 2(xz-wy)), row1 = (2(xy-wz), 1-2(x2+z2), 2(yz+wx)),
// row2 = (2(xz+wy), 2(yz-wx), 1-2(x2+y2)).
std::array<std::array<float, 3>, 3> park_piece_rotation(std::array<float, 4> quaternion);

} // namespace skate3::assets
