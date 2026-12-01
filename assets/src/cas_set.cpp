// SPDX-License-Identifier: GPL-3.0-only
// ==== Create-A-Skater ==== the character-creator set read from miscload.big at run time (cas_set.hpp).
#include "skate3/assets/cas_set.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/world_district.hpp"
#include "skate3/assets/xenos_texture.hpp"

#include <array>
#include <map>
#include <stdexcept>

namespace skate3::assets {
namespace {
// map_writer's fixed environment block (not authored; world_district.cpp kEnvironment, the same 45 floats every package carries)
constexpr float kEnvironment[45] = {.10f, .36f, .75f, .64f, .82f, 1.f, .18f, .24f, .30f, 0.f, 11.f, 0.f, 18.f, 0.f,
                                    .045f, .10f, .26f, 1.f, .32f, .10f, .05f, .035f, .06f, .007f, .015f, .045f, .045f, .085f, .17f, .008f, .014f, .032f,
                                    1.f, .96f, .86f, .42f, .56f, .92f, 1.f, .18f, .34f, .10f, 1.f, 1.f, 1.f};
// HOST (pack_createskater.py place / turn): the set's authored origin and the quarter turn about +Y
constexpr std::array<float, 3> kSetOrigin{-3.5f, 200.f, -7.f};

std::vector<std::uint8_t> read(const BigArchive& a, const std::string& path) {
    const auto* e = a.find(path);
    if (!e) throw std::runtime_error("CAS set: " + path + " is not in " + a.path().string());
    return a.read(*e);
}

std::string parameter(const RetailMaterial& r, std::string_view name) {
    const auto* p = r.parameter(name);
    return p && !p->values.empty() ? p->values.front() : std::string();
}

// HOST (the packer's naming, kept so the map is the packed one field for field; TU3 has no such names): a texture is named by the
// display id its material channel's string ends in (converter_material_texture: "0x%016x", not the resource id: the texels come by
// the binding's GUID), the first binding of a name supplies its texels, the list is the bound names sorted (map_writer's one-based
// ids); a material is "0x<sha256(model)[:16]>_<mesh>" (backdrop.py asset_id). Unbound textures of the set are dropped as the
// packer exported only bound ones.
void packer_names(SkateMap& map, const std::string& asset, std::vector<std::string>& notes) {
    std::map<std::string, std::uint32_t> chosen; // name -> id in the read map
    for (const auto& m : map.materials) {
        if (!m.retail) continue;
        for (const auto& b : m.retail->bindings) {
            const auto name = converter_material_texture(parameter(*m.retail, b.role));
            if (name.empty() || !b.texture) continue;
            const auto [at, added] = chosen.try_emplace(name, b.texture);
            if (!added && at->second != b.texture) notes.push_back("texture name " + name + " names two textures: the first one's texels are used (packer)");
        }
    }
    std::vector<SkateTexture> textures;
    std::map<std::string, std::uint32_t> id;
    for (const auto& [name, read_id] : chosen) {
        textures.push_back(map.textures.at(read_id - 1));
        textures.back().name = name;
        id[name] = static_cast<std::uint32_t>(textures.size());
    }
    const auto id_of = [&](const std::string& name) -> std::uint32_t { const auto it = id.find(name); return it == id.end() ? 0u : it->second; };
    for (std::size_t i = 0; i < map.materials.size(); ++i) {
        auto& m = map.materials[i];
        const std::string mesh = m.name.substr(m.name.rfind('_') + 1);
        m.name = "0x" + asset + "_" + mesh;
        if (!m.retail) { m.textures = {}; continue; }
        auto& r = *m.retail;
        const auto name_of = [&](std::string_view role) { return converter_material_texture(parameter(r, role)); };
        for (auto& b : r.bindings) b.texture = b.texture ? id_of(name_of(b.role)) : 0u;
        const auto albedo = name_of(r.parameter("diffuse") && !parameter(r, "diffuse").empty() ? "diffuse" : "transparent");
        if (m.textures[0]) m.textures[0] = id_of(albedo);
        if (m.textures[1]) m.textures[1] = id_of(name_of("lightmap"));
        if (m.textures[2]) m.textures[2] = id_of(name_of("normal"));
        if (const auto at = r.provenance_json.find("\"asset_id\": \"0x"); at != std::string::npos) r.provenance_json.replace(at + 15, 16, asset);
        m.retail_definition = retail_material_bytes(r);
    }
    map.textures = std::move(textures);
}
} // namespace

bool cas_set_available(const std::filesystem::path& big_dir) {
    std::error_code ec;
    if (!skate3::io::is_regular_file(big_dir / "miscload.big", ec)) return false;
    try {
        const BigArchive misc(big_dir / "miscload.big");
        return misc.find(std::string("data/content/") + kCasSetModel + ".rx2") && misc.find(std::string("data/content/") + kCasSetTextures + ".rx2");
    } catch (const std::exception&) {
        return false;
    }
}

CasSet load_cas_set(const std::filesystem::path& big_dir, const CasSetOptions& options) {
    const BigArchive misc(big_dir / "miscload.big");
    const auto model = read(misc, std::string("data/content/") + kCasSetModel + ".rx2");
    const auto textures = read(misc, std::string("data/content/") + kCasSetTextures + ".rx2");
    CasSet set;
    set.map = load_world_model_map(model, textures, "CreateSkater", options.retail_frames, &set.unresolved, &set.notes);
    auto& map = set.map;
    packer_names(map, world_sha256_hex(model).substr(0, 16), set.notes);
    map.name = "CreateSkater";
    map.spawn = {0.f, 0.f, 0.f};
    map.heading = 0.f;
    map.environment.assign(std::begin(kEnvironment), std::end(kEnvironment));
    // HOST: placed as the packer placed it (cas_set.hpp)
    for (auto& v : map.geometry.vertices) {
        const std::array<float, 3> p{v.position[0] - kSetOrigin[0], v.position[1] - kSetOrigin[1], v.position[2] - kSetOrigin[2]};
        v.position[0] = p[2]; v.position[1] = p[1]; v.position[2] = -p[0];
        const std::array<float, 3> n{v.normal[0], v.normal[1], v.normal[2]};
        v.normal[0] = n[2]; v.normal[1] = n[1]; v.normal[2] = -n[0];
        const std::array<std::int8_t, 3> b{v.tangent_frame[0], v.tangent_frame[1], v.tangent_frame[2]};
        v.tangent_frame[0] = b[2]; v.tangent_frame[1] = b[1]; v.tangent_frame[2] = static_cast<std::int8_t>(b[0] == -128 ? 127 : -b[0]);
    }
    // the frames this map carries are the RX2's own only when they were read
    map.frames_applied = options.retail_frames;
    // HOST (render_only_collision): the visible triangles stand in for collision
    const auto& g = map.geometry;
    for (std::size_t i = 0; i + 2 < g.indices.size(); i += 3) {
        SkateCollision c;
        for (std::size_t k = 0; k < 3; ++k) {
            const auto& v = g.vertices.at(g.indices[i + k]);
            c.points[k] = {v.position[0], v.position[1], v.position[2]};
        }
        map.geometry.collision.push_back(c);
    }
    if (options.rgba)
        for (auto& t : map.textures) {
            if (!t.original) continue;
            const auto& o = *t.original;
            t.rgba.clear();
            for (std::uint32_t f = 0; f < o.faces; ++f) { // cube: the six faces stacked (the strip layout), as the package held them
                const auto face = decode_texture_level(o, 0, f);
                t.rgba.insert(t.rgba.end(), face.begin(), face.end());
            }
            t.original.reset();
        }
    return set;
}

} // namespace skate3::assets
