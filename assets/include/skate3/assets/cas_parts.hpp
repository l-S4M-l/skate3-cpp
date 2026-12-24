#pragma once
// ==== Create-A-Skater ==== the skater's parts read straight from the game data (data/content/createacharacter.big), the way
// TU3's CAS character is built from components (CharacterEntity::CreateCopyFromComponents 0x82C25AE0): the cas_db recipe
// (part models, their LOD 0 arenas, material variants and their textures), each part model's RX2 (a bind-space skinned mesh,
// its bones, its dense morph targets) and each material's textures and native shader bank. Assembled in place in C++; this
// replaces the old project's Python worker -> glTF -> tools/glb_to_skater.py path (tools/cas/cas_build.py).
#include "skate3/assets/skate_map.hpp"
#include "skate3/assets/skater_model.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace skate3::assets {

// ------------------------------------------------------------------ recipe (cas_db_*.xml)
// data/content/recipe/createacharacter/cas_db_*.xml: <comp n=slot> <mod id=asset> <lod idx=0 arenaid=...> <matinst>
// <matvar id=material/> (one <matinst> per material loop of the model); <mat id=material type=shader> <sp id=texture chn=channel/>.
struct CasDbModel {
    std::string slot;
    std::uint64_t asset_id{};
    std::uint64_t lod0_arena{};                              // the model RX2: cas_model_path
    std::vector<std::vector<std::uint64_t>> material_loops;  // per <matinst>, the variants it allows
    // ==== saves ==== what the save recipe (save_cac_recipe.hpp) also needs: the <ud n="cas"> attributes (cas.X -> X), and
    // every <lod> in file order: {idx, id, arenaid, per <matinst> its {matvar id, n}}
    std::string name;
    std::unordered_map<std::string, std::string> attributes;
    struct Lod {
        int index = 0;
        std::uint64_t id = 0, arena = 0;
        std::vector<std::vector<std::pair<std::uint64_t, std::string>>> instances;
    };
    std::vector<Lod> lods;
    std::string attribute(std::string_view key) const { const auto a = attributes.find(std::string(key)); return a == attributes.end() ? std::string() : a->second; }
};
struct CasDbMaterial {
    std::string shader;                                       // <mat type=...>, e.g. cac_skinstamp_light
    std::vector<std::pair<std::string, std::uint64_t>> textures; // channel (diffuse, normal, specular, alpha, decal, decal2,
                                                                 // blurmask, ...) -> texture id, in authored order
    std::unordered_map<std::string, std::string> attributes;  // ==== saves ==== <ud n="cas"> (IsUsedInGame, AlternateMaterialName, SockStyle ...)
    std::string attribute(std::string_view key) const { const auto a = attributes.find(std::string(key)); return a == attributes.end() ? std::string() : a->second; }
};
struct CasDb {
    std::unordered_map<std::uint64_t, CasDbModel> models;      // by asset id
    std::unordered_map<std::uint64_t, CasDbMaterial> materials; // by material id
    std::vector<std::uint64_t> model_order;                    // asset ids in file order
};
CasDb parse_cas_db(std::string_view xml);
std::string cas_model_path(const CasDbModel&);  // data/content/createacharacter/model/cas_db/<slot>/0x<arena>.rx2
std::string cas_texture_path(std::uint64_t id); // data/content/createacharacter/texture/0x<id>.rx2

// ------------------------------------------------------------------ geometry (cas_part_geometry.cpp)
// One part model read from its RX2 exactly as the old pipeline exported it (rx2_skeleton.parse_rx2, retail_character
// SkeletonSet.renderable_meshes + decode_dense_morphs, glb_to_skater.py --skinned-character --native-frames): one material
// named "Retail_<slot>" (albedo 0, no textures), vertices in the S3SKTR06 layout (position, authored tangent in `normal`,
// uv, the secondary UV stream in `lightmap_uv`, binormal in decal_uv + tangent_frame), and a skin over this part's own RX2
// bones (names as the RX2 gives them, parents, inverse bind pose).
struct CasMorphTarget {
    std::string name;                               // as the RX2 names it (fat*, thin*, local_*, global_*)
    std::vector<std::array<float, 3>> position;     // per vertex, added to the exported position times its weight
};
struct CasPartGeometry {
    std::string slot;
    SkaterModel model;
    std::vector<CasMorphTarget> morphs;
    std::string shader_variant;                     // the RX2's "character.<variant>" (VLT material_character key)
    // ==== cloth / hair ==== (skate3/assets/ropa.hpp) what TU3's ROPA takes from the part model: its id (RW4 0x00EB000D +0x80,
    // the r2b key), each vertex's particle (the short4 position's w, ClothInit 0x827829B8) and authored normal (the 11:11:10 normal
    // element the skinning job skins for the drivers; empty when the model has none).
    std::uint64_t model_key = 0;
    std::vector<std::int16_t> coord_index;
    std::vector<std::array<float, 3>> authored_normal;
    bool ropa() const { return shader_variant.size() > 5 && shader_variant.ends_with("_ropa"); } // a *_ropa material_character
};
// hair_uv2: a Hair part must carry TEXCOORD_1 (the CAS hair's secondary UVs, glb_to_skater); a marquee character's "Hair" slot may
// be anything (the Deerman's head has none: it gets zero secondary UVs like every other slot without the stream).
// normals_only: a mesh with normals but no tangent frame (Hall of Meat's bones) gets one made from them, for normals alone (T x B = the
// normal, no use for a normal map), one without normals (a pedestrian_low mesh: ai_skater_06's inner shirt) gets those from its
// triangles first; unset: such a mesh is an error.
CasPartGeometry read_cas_part_geometry(std::span<const std::uint8_t> rx2, std::string_view slot, bool hair_uv2 = true, bool normals_only = false);

// The record's morph values (Record::morphs by cac_morph_params name, fat / thin from Body Shape) and the weight a target gets
// (retail_character.morph_weight; HOST: TU3's own CASMorph blend is not traced).
struct CasMorphValues {
    float fat = 0.f, thin = 0.f;
    std::unordered_map<std::string, float> targets; // local_* names
};
float cas_morph_weight(std::string_view target, const CasMorphValues&);

// The skater from its parts (board slots excluded, as glb_to_skater skips Retail_Skate*): parts concatenated in the given
// order with their material ids renumbered, joints merged by upper-case name (first appearance keeps its parent and inverse
// bind), morph targets applied to the positions. ==== cloth / hair ==== `ropa_material` (optional, one per part): nonzero when the
// part's chosen material is a *_ropa effect (TU3 InitCloth 0x82781DE0 tests the part's material, and every cloth model also has
// plain cac_cloth / cac_hair materials); empty: the model's own character.<variant> (ropa()). Those parts are listed in
// SkaterModel::cloth, in part order. `joint_order` (optional): an existing joint table to keep, new joints are
// appended after it, so a live skater's joint indices never move.
SkaterModel compose_cas_skater(std::span<const CasPartGeometry* const> parts, const CasMorphValues&,
                               std::span<const std::string> joint_order = {}, std::span<const std::uint8_t> ropa_material = {});
// The composed skater's positions for new morph values (same parts, same order): what compose_cas_skater would give.
void apply_cas_morphs(SkaterModel& composed, std::span<const CasPartGeometry* const> parts, const CasMorphValues&);
// S3SKTR06 writer (the format load_skater_model reads), for the player's skater outside the set.
void save_skater_model(const SkaterModel&, const std::filesystem::path&);

// ------------------------------------------------------------------ materials (cas_part_material.cpp)
// A material's texture decoded from its RX2 (createacharacter texture arenas), RGBA8 top-down, as the old pipeline's
// extract_default_skater.decode_texture wrote it.
SkateTexture decode_cas_texture(std::span<const std::uint8_t> rx2, std::string name = {});

// What the native bank builder needs that does not come from the part (tools/generate_character_shader.py make_bank inputs:
// the translated program bindings, g_charattributes / SH / sun / fog, VLT material_character effect + m_params).
struct CasBankContext;
struct CasBankContextDeleter { void operator()(CasBankContext*) const; };
using CasBankContextPtr = std::unique_ptr<CasBankContext, CasBankContextDeleter>;
// game_data: the raw game's data folder (db.big etc.); repo_private: the checkout's private/ folder (program metadata).
CasBankContextPtr load_cas_bank_context(const std::filesystem::path& game_data, const std::filesystem::path& repo_private);

// A stamp on this part (CAS graphic / tattoo): the stamp material's decal texture, its placement {Rotate, Scale, TranslateX,
// TranslateY} and its zone (tools/cas/cas_build.py custom_graphic; FrameParams::cas_graphics).
struct CasStamp {
    SkateTexture decal;
    std::array<float, 4> placement{};
    int zone = 0;
};
struct CasPartMaterialInput {
    std::string slot;
    std::string shader_variant;                                    // CasPartGeometry::shader_variant
    std::vector<std::pair<std::string, SkateTexture>> textures;    // decoded, by cas_db channel
    std::optional<std::array<std::array<float, 3>, 2>> tint;       // CorrectColours base / highlight RGB, none = white
    std::optional<CasStamp> stamp;
};
// The part's material maps keyed "Retail_<slot>" as tools/cas/cas_build.py part_profiles wrote them (kind 4 native bank,
// 5..8 diffuse / normal / specular / alpha, 9 decal (stamp sheet or blank), 10 decal2 (blank)), and the albedo texture the
// approximate path samples. Throws when the part's program / inputs cannot be built (caller falls back).
struct CasPartMaterial {
    std::vector<MaterialMap> maps;
    SkateTexture albedo;
};
CasPartMaterial build_cas_part_material(const CasPartMaterialInput&, const CasBankContext&);
// S3MATX01 writer (the format load_material_maps reads).
void save_material_maps(std::span<const MaterialMap>, const std::filesystem::path&);

} // namespace skate3::assets
