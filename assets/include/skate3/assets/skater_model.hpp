#pragma once
#include "skate3/assets/skate_map.hpp"
#include <filesystem>

namespace skate3::assets {

struct SkaterMaterial {
    std::string name;
    std::uint32_t albedo{}; // one-based index into textures; 0 means white
    std::uint32_t alpha_mode{};
    float alpha_cutoff = 0.5f;
    // HOST presentation (not stored in bundles): one-based texture ids from
    // attach_material_maps (normal map, native specular mask, parameter strip)
    // and the dynamically lit shading path.
    std::uint32_t normal{}, specular{}, params{};
    std::uint32_t native_params{}; // explicit native PS input bank; source textures addressed from its header
    bool dynamic_lit = false;
    bool hair_passes = false; // original hair coverage: back-facing then front-facing blend
    bool native_frame = false;
    // Last on purpose: materials are brace-initialised positionally (cas_part_geometry.cpp); HOST presentation, not stored.
    bool blend_depth_write = false; // TU3 cac_alpha: alpha blended AND depth written (depth state 8307DDAC), drawn before the other blends
};

// Local renderer bundle produced from owned assets/GLB. It preserves geometry,
// UVs, base-colour textures and alpha mode. V2 adds rigid board skin ownership;
// V3 adds retail bone bind frames and explicit pose settings. V4 is a character
// only bundle at its bind pose with skin joints and up to four weights per vertex.
struct SkaterModel {
    // S3SKTR07 appends a seven-joint V4 skin to V6; marquee boards have
    // authored blended truck/deck vertices. rigid_bodies is compatibility only.
    // S3SKTR06 uses the V3 rigid board layout with the same native T/B wire frame as V5.
    // S3SKTR05 keeps the 56-byte wire vertex: normal stores authored T,
    // decal_uv stores B.xy, final four bytes store full-float B.z (not SNORM).
    // N is cross(T,B) as in the original VS. S3SKTR06 additionally restores the
    // original RX2 joint palette and inverse bind matrices, including the
    // separately animated finger bones. S3SKTR07 is the S3SKTR03 rigid board with
    // this same frame layout (tools/board_native_frames.py). Legacy map/board
    // layouts unchanged.
    bool native_frames = false;
    struct BoardRig {
        std::array<std::array<float, 16>, 7> bind;
        std::array<float, 4> settings; // tilt scalar/max/wobble, displacement max
    };
    std::vector<SkateVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<SkaterMaterial> materials;
    std::vector<SkateTexture> textures;
    // S3SKTR02: one rigid board body (0..6) per vertex. Empty in v1.
    // Cross-body triangles remain intact; each corner follows its own body.
    std::vector<std::uint8_t> rigid_bodies;
    std::optional<BoardRig> board_rig; // S3SKTR03, original RX2 bone binds + owned db values
    struct Skin {
        std::vector<std::string> joint_names;
        std::vector<std::int32_t> joint_parents; // -1 for a root joint
        std::vector<std::array<float, 16>> inverse_bind; // model -> joint bind space; V6
        std::vector<std::array<std::uint8_t, 4>> joints; // per vertex
        std::vector<std::array<float, 4>> weights;       // per vertex, normalized
    };
    std::optional<Skin> skin; // S3SKTR04
    // ==== cloth / hair ==== (skate3/assets/ropa.hpp, research/CLOTH_HAIR.md) a part TU3 simulates with ROPA (a `*_ropa` material):
    // its vertex range in this model, the r2b it reads and what ClothInit / the skinning job take from its vertices. Not stored in
    // the bundle: the run-time builders write it beside the bundle (ropa::save_cloth_parts) and the viewer reads it back.
    struct ClothPart {
        std::uint64_t key{};                          // the part model's id (RW4 0x00EB000D +0x80): data/ropa2/0x<key>.r2b
        std::uint32_t first_vertex{}, vertex_count{};
        std::vector<std::uint16_t> particle;           // per vertex: the position element's w (its particle)
        std::vector<std::array<float, 3>> normal;      // per vertex: the authored normal (the driver normal the skinning job skins)
    };
    std::vector<ClothPart> cloth;
};

SkaterModel load_skater_model(const std::filesystem::path&);

// Private S3MATX01 sidecar (tools/material_maps.py): per bundle material name,
// kind 1 normal map / 2 native specular mask / 3 character parameter strip, raw RGBA8.
// Native PS adapter: 4 input bank, 5 diffuse, 6 raw AG normal, 7 specular,
// 8 alpha, 9 decal, 10 decal2. Bank header carries stable program id/schema
// and required-texture mask; local texture ids are patched on attachment.
struct MaterialMap { std::string material; std::uint32_t kind{}; SkateTexture texture; };
std::vector<MaterialMap> load_material_maps(const std::filesystem::path&);
// Appends matching maps to the model's textures, marks every material
// dynamically lit. Legacy bundles receive UV-derived int8 tangents; V5/V7 keep
// their original full-float tangent/binormal streams.
void attach_material_maps(SkaterModel&, const std::vector<MaterialMap>&);

} // namespace skate3::assets
