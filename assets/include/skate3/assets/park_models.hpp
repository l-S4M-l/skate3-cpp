// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== skate.Park ==== piece / object models read straight from the user's game data: content/parkassets.big and the DLC packs
// (cas_sources.hpp find_dlc_bigs), models data/content/{static,dynamic}/model/<static|dynamic>/<category>/<arena id>.rx2, textures
// data/content/{static,dynamic}/texture/<id>.rx2. This replaces private/parks/objects/<arena id>.skate (the converted maps
// tools/park/convert_park_objects.py made with the old recomp pipeline: mdl_parser / rx2_parser / map_writer and the material
// binding of prepare_hawaiian_dream). The result is the same render-only SkateMap load_skate_map gives for that file
// (tests/park_models_tests.cpp compares all 795 converted models field by field), built from the RX2 alone:
//
//  - Meshes: every 0x00EB0023 mesh descriptor in arena order (RECOVERED: the descriptor names its declaration, vertex and index
//    buffers; the old parser paired the k-th declaration / vertex / index records instead, the same for every park model).
//    All vertices of the buffer are kept; triangles come from the descriptor's ranges (all D3DPT_TRIANGLELIST in the data).
//    A mesh with no triangle gets no material, as in the writer.
//  - Vertex: position (FLOAT3 / FLOAT16_4), uv = TEXCOORD0.xy with v -> 1 - v (the writer's flip; textures are stored with
//    their rows flipped to match), decal_uv = TEXCOORD0.zw of a 4-component TEXCOORD0 (the decal VS's o5), else uv;
//    lightmap_uv = uv (HOST: the writer's fill for a model without a lightmap stream; park pieces use the projected lightmap).
//    Normal and tangent frame: the HEND3N NORMAL / TANGENT / BINORMAL streams (x, y 11 bits / 1023, z 10 bits / 511) the park
//    VS read (decal layout: N = NORMAL; diffuse / alphatest layouts: N = TANGENT x BINORMAL), frame = (N x T', +1) quantized as
//    the writer does (T' = T made orthogonal to N); without those streams the face-averaged normal and a zero frame (writer).
//    SHORT2N texture coordinates are /32767 (D3DDECLTYPE_SHORT2N; the old parser used /32768, < 3.1e-5 apart; 3 meshes).
//  - Material per mesh (the writer's fields): name "<0x + sha256(model)[:16]>_<mesh>", the retail block from the material the
//    descriptor's handle selects (handle 0x00800000 | k -> subreference k -> material table entry, RECOVERED; else the 0x00EB0066
//    import GUID -> the material whose Name GUID it is, the old binding), shader = AttribulatorMaterialName, bindings = every
//    texture channel whose authored string ends in a 0x id, bound to the record's binary 64-bit GUID (the string suffix is a
//    display name, not the resource id), uv set / clamp / family / render flags / alpha mode by the writer's (INFERRED) rules,
//    parameters as authored in first-occurrence order. Float parameters carry their value (Python repr of the f32): the old
//    parser stored the string at word 6 for every name but five, i.e. "" for embeddedDecal and gamePlayDesignate (the viewer
//    reads only their presence) - kept TU3-correct here.
//  - Textures: one per distinct bound GUID, sorted by name "0x%016x" (the writer's one-based ids), RGBA8 mip 0, rows flipped
//    (2D) or six faces stacked unflipped (cube: the strip layout the world maps and the renderer use; the park converter's
//    texture entries carried no cube_faces, so its writer flipped the one park cube, 0x03f306e05c645d74, used by 3 models;
//    identical after that flip), colour space 1. Xenos tiled / linear k_8, k_5_6_5, k_8_8_8_8, DXT1, DXT2/3, DXT4/5, DXN with
//    the fetch constant's endian swap and pitch; the DXT palette arithmetic is the vendor rx2_parser's (truncating 565
//    expansion, rounded thirds; INFERRED, matches the converted maps exactly; Xenos hardware rounding not traced). A base level
//    in a packed mip tail (packed_mips set, shortest side <= 16) is read at its tail offset (16 texels in x, or in y for a wide
//    texture; Xenia GetPackedMipOffset): the old pipeline did this for k_5_6_5 only and read four 16x16 k_8_8_8_8 textures from
//    the tile origin (padding) - kept TU3-correct here. A texture is looked up in the model's own archive, then parkassets.big,
//    then the other packs (the converter's order; which copy TU3 prefers for the 2 ids two archives hold differently is not
//    traced).
//  - Rails: each tSplineData (0x00EB0004) rail, named "<arena id>_<dictionary index>_<rail>", closed when its last segment ends
//    within 1e-3 of its start, native representation 1 (as object_dropper.cpp).
//  - Not produced: the WMET extension (the converter's manifest JSON; only a district's own WMET is read, merged objects never
//    use it). Collision: the visible triangles (load_skate_map's render_only_collision stand-in) unless disabled; the model's own
//    ClusteredMesh is load_park_model_collision (object_dropper.hpp).
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/object_dropper.hpp"
#include "skate3/assets/skate_map.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::assets {

struct ParkModelOptions {
    bool decode_textures = true;       // false: texture names / sizes only (rgba empty), as SkateLoadOptions::decode_textures
    bool render_only_collision = true; // HOST: geometry.collision = the visible triangles (what the viewer loads the .skate with)
    bool cache_textures = true;        // ParkModelLibrary: keep each decoded texture for later models (clear_texture_cache frees)
    // The game's own texture data instead of RGBA: SkateTexture::original (stored format and mips, rows flipped like the RGBA
    // copy, xenos_texture.hpp) with rgba empty; a texture whose format extract_xenos_texture does not read keeps the RGBA decode.
    bool original_textures = false;
};

// How one texture of a model was decoded (diagnostics; the comparison test uses it to label documented deviations).
struct ParkTextureInfo {
    std::string name;             // "0x%016x", = SkateTexture::name
    std::uint32_t format = 0;     // GPUTEXTUREFORMAT (fetch w1 & 0x3F)
    std::uint32_t endian = 0;     // fetch w1 bits 6..7
    std::uint32_t dimension = 0;  // 1 = 2D, 3 = cube
    bool tiled = false;
    bool packed_tail = false;     // the base level was read at its packed mip tail offset
    std::string archive;          // file name of the archive the texture came from
};

struct ParkModel {
    SkateMap map;                                    // the render-only object map (see above)
    std::string category;                            // the model's folder (index.txt's second column), e.g. "dmo_barriers"
    std::string archive;                             // file name of the archive holding the model
    std::array<float, 3> bounds_min{}, bounds_max{}; // AABB of every mesh vertex (index.txt's bounds)
    std::vector<ParkTextureInfo> textures;           // parallel to map.textures
    std::vector<std::string> notes;                  // non-fatal: missing / undecodable textures, unread rails
};

// The park model files of a set of archives, indexed once; decoded textures are cached by id (and archive copy) across models.
// Pass content/parkassets.big first, then the DLC packs. The archives must outlive the library. Thread-safe.
class ParkModelLibrary {
public:
    explicit ParkModelLibrary(std::span<const BigArchive* const> archives);
    bool has_model(std::uint64_t arena_id) const;
    std::vector<std::uint64_t> model_ids() const;        // every indexed model, ascending
    // Throws std::runtime_error when no archive holds 0x<arena_id>.rx2 or it is not a decodable model.
    ParkModel load(std::uint64_t arena_id, const ParkModelOptions& = {}) const;
    void clear_texture_cache() const;
    std::size_t cached_textures() const;

private:
    struct Located { std::size_t archive = 0; const BigEntry* entry = nullptr; std::string category; };
    struct Cached { std::shared_ptr<const SkateTexture> texture; ParkTextureInfo info; std::string error; };
    std::vector<const BigArchive*> archives_;
    std::unordered_map<std::uint64_t, Located> models_;
    std::unordered_map<std::uint64_t, std::vector<Located>> textures_; // id -> copies, archive order
    mutable std::mutex mutex_;
    mutable std::unordered_map<std::uint64_t, std::unordered_map<std::size_t, std::shared_ptr<const Cached>>> cache_;
    std::shared_ptr<const Cached> texture(std::uint64_t id, std::size_t model_archive, bool decode, bool cache, bool original = false) const;
};

// One model without a library (indexes the archives for this call). `recipe_item.arena_id` names the model file.
SkateMap load_park_model(std::span<const BigArchive* const> archives, const DropperCatalogItem& recipe_item,
                         const ParkModelOptions& = {});
SkateMap load_park_model(std::span<const BigArchive* const> archives, std::uint64_t arena_id, const ParkModelOptions& = {});

// Mip 0 of a park texture RX2 (data/content/{static,dynamic}/texture/<id>.rx2) as RGBA8, rows top-down, cube faces stacked;
// nullopt (with `error` set) for a format this reader does not decode. `info` receives the fetch-constant summary.
std::optional<SkateTexture> decode_park_texture(std::span<const std::uint8_t> rx2, ParkTextureInfo* info = nullptr,
                                                std::string* error = nullptr);
// The same reader for the texture whose reference name is `name` in an RX2 that holds several (e.g. miscboot.big
// globaltextures.rx2 `missingtexture.Texture`, the default projected lightmap of TheProjectedLightMapManager 8280FD18).
std::optional<SkateTexture> decode_named_rx2_texture(std::span<const std::uint8_t> rx2, std::string_view name,
                                                     ParkTextureInfo* info = nullptr, std::string* error = nullptr);

// One model's meshes in an RW4 arena that holds several (a DMO pack's Pres asset, content/worlddmo.big DMO_Global: the
// pedestrians' hand props, research bugfix-nov20b-tazrprop.md): the meshes whose 0x00EB0023 descriptor record is in
// `descriptors`, decoded as a park model's (positions, uv, the vertex frame), with each mesh's bound diffuse texture GUID
// (0: none). Throws on a malformed arena.
struct ArenaMesh { std::vector<SkateVertex> vertices; std::vector<std::uint32_t> indices; std::uint64_t diffuse = 0; };
std::vector<ArenaMesh> decode_arena_meshes(std::span<const std::uint8_t> arena, std::span<const std::uint32_t> descriptors,
                                           std::vector<std::string>* why = nullptr);

} // namespace skate3::assets
