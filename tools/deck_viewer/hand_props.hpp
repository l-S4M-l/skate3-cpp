// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== peds ==== a pedestrian's hand prop, read from the game's own files at run time (side-session notes bugfix-nov20b-tazrprop.md,
// TU3 dumps research/private/tu3/symbols/bugfix-nov20b/tazrprop). RECOVERED unless marked:
//  * db.big livingworld_handprops (every record a Carry*RH* prop: the RIGHT hand): Hash_3FE10F7B1115B8E6 the grip rotation (Euler
//    degrees), Hash_DC20CCEAB4B92992 the grip offset (metres), Model a dmo_models RefSpec whose AssetID is the model's arena id;
//    `tazr` = (0, 0, -30), (0.02, 0, 0), dmo_models tasergun_lw (0x0001991A03E38707);
//  * the model is one of the 41 DMO models of content/worlddmo.big data/content/world/dmo/DMO_Global (the dmo_banks `filename`):
//    the Pres stream's model asset is one RW4 arena for all of them; its Instance_DMO records (tag 0x06D051D1, 160 bytes) hold +0x68
//    the model id and from +0x80 the directory indices of the model's records: the tRModelData 0x00EB0001 (+0x80 = its 0x00EB0023
//    mesh descriptor) and the grip locator 0x00EB001E ({1, 0x10}, then the X / Y / Z / W rows of a Matrix44Affine);
//  * its textures are the stream's type-0x1000 RX2 assets named "0x<GUID | 1 << 63>.Texture";
//  * Pedestrian::UpdateHandPropTargetTransform 82E3E4F0 -> ReorientHandTransformToHandPropBase 82E3E1B0: the prop's world matrix is
//    the RightHandProp bone's world matrix x Translate(offset) x Euler(rotation) x grip^-1 (column vectors; the multiplication order
//    and the Euler axis order are INFERRED from the dataflow; only Z is set for the taser).
// The model is built once into a one-joint skinned bundle (S3SKTR06, the format of the other run-time builds) in `cache_dir`.
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/cas_parts.hpp"
#include "skate3/assets/park_models.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/io/long_path.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace skate3::viewer::host {

struct HandPropModel {
    std::filesystem::path bundle;
    std::array<float, 16> place{}; // column-major: Translate(offset) x Euler(rotation) x grip^-1 (the model's grip onto the hand bone)
};

namespace hand_props_detail {
inline std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t at) {
    return at + 4 <= b.size() ? (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) | b[at + 3] : 0u;
}
inline std::uint64_t be64(std::span<const std::uint8_t> b, std::size_t at) { return (std::uint64_t(be32(b, at)) << 32) | be32(b, at + 4); }
inline float bef(std::span<const std::uint8_t> b, std::size_t at) { return std::bit_cast<float>(be32(b, at)); }
using M = std::array<float, 16>;
inline M multiply(const M& a, const M& b) {
    M r{};
    for (int c = 0; c < 4; ++c)
        for (int k = 0; k < 4; ++k) {
            float s = 0.f;
            for (int j = 0; j < 4; ++j) s += a[static_cast<std::size_t>(j * 4 + k)] * b[static_cast<std::size_t>(c * 4 + j)];
            r[static_cast<std::size_t>(c * 4 + k)] = s;
        }
    return r;
}
inline M identity() { M m{}; m[0] = m[5] = m[10] = m[15] = 1.f; return m; }
inline M rigid_inverse(const M& m) {
    M r{};
    for (unsigned c = 0; c < 3; ++c) for (unsigned k = 0; k < 3; ++k) r[c * 4 + k] = m[k * 4 + c];
    for (unsigned k = 0; k < 3; ++k) r[12 + k] = -(r[k] * m[12] + r[4 + k] * m[13] + r[8 + k] * m[14]);
    r[15] = 1.f;
    return r;
}
// XMMatrixRotationX / Y / Z (row vectors) in the port's column-major memory: the same layout.
inline M rotation(int axis, float degrees) {
    const float a = degrees * 0.017453292f, c = std::cos(a), s = std::sin(a);
    M m = identity();
    if (axis == 0) { m[5] = c; m[6] = s; m[9] = -s; m[10] = c; }
    else if (axis == 1) { m[0] = c; m[2] = -s; m[8] = s; m[10] = c; }
    else { m[0] = c; m[1] = s; m[4] = -s; m[5] = c; }
    return m;
}
} // namespace hand_props_detail

// `data_dir`: the folder that holds content/ and db.big's big/ (the parent of the game's big directory). Returns nullopt (with the
// reason printed) when a piece is missing.
inline std::optional<HandPropModel> build_hand_prop(const assets::AttribDatabase& db, const std::filesystem::path& data_dir, const std::string& handprop,
                                                    const std::filesystem::path& cache_dir) {
    using namespace hand_props_detail;
    const auto* record = db.find_collection("livingworld_handprops", handprop);
    if (!record) { std::cout << "HAND_PROP " << handprop << ": no livingworld_handprops record\n"; return std::nullopt; }
    const auto vec3 = [&](std::uint64_t key) {
        std::array<float, 3> v{};
        if (const auto f = db.resolve_field(*record, key); f && f->value && f->value->raw.size() >= 12)
            for (std::size_t k = 0; k < 3; ++k) v[k] = bef(f->value->raw, 4 * k);
        return v;
    };
    const auto rot = vec3(0x3FE10F7B1115B8E6ull), offset = vec3(0xDC20CCEAB4B92992ull);
    const auto model_ref = db.resolve_field(*record, "Model");
    if (!model_ref || !model_ref->value) { std::cout << "HAND_PROP " << handprop << ": no Model\n"; return std::nullopt; }
    const auto ref = model_ref->value->refspec();
    const auto* dmo_model = db.find_collection(ref.class_key, ref.key);
    const auto asset = dmo_model ? db.resolve_field(*dmo_model, "AssetID") : std::nullopt;
    if (!asset || !asset->value || asset->value->raw.size() < 8) { std::cout << "HAND_PROP " << handprop << ": no dmo_models AssetID\n"; return std::nullopt; }
    const std::uint64_t model_id = be64(asset->value->raw, 0);
    std::string name = handprop;
    if (const auto n = db.resolve_field(*dmo_model, "Name"); n && n->value && n->value->is_text() && !n->value->text().empty()) name = n->value->text();

    HandPropModel out;
    out.bundle = cache_dir / (name + ".handprop.s3skater");
    // the grip, from the pack (also when the bundle is cached: a few kB of a 3 MB cell)
    std::array<float, 16> grip = identity();
    std::vector<std::uint8_t> arena_bytes;
    std::vector<std::uint32_t> descriptors;
    std::vector<std::pair<std::vector<std::uint8_t>, bool>> texture_assets; // RX2 bytes
    try {
        assets::WorldArchive archive(assets::WorldStreamLocation{data_dir / "content" / "worlddmo.big", "data/content/world/dmo/DMO_Global"});
        archive.for_each_asset("Pres", 0, [&](const assets::StreamAsset& a) {
            if (a.asset_type == 0x1000u) { texture_assets.push_back({a.data, false}); return; }
            if (!arena_bytes.empty()) return;
            const std::span<const std::uint8_t> d(a.data);
            for (std::size_t at = 0; at + 0x20 <= d.size(); at += 4) {
                if (be32(d, at) != 0x06D051D1u || be32(d, at + 12) != 0x20u) continue;
                const std::uint32_t count = be32(d, at + 4);
                for (std::uint32_t r = 0; r < count && at + 0x20 + 160 * (std::size_t(r) + 1) <= d.size(); ++r) {
                    const std::size_t rec = at + 0x20 + 160 * std::size_t(r);
                    if (be64(d, rec + 0x68) != model_id) continue;
                    const auto arena = assets::parse_rx2(d, "DMO_Global");
                    const auto type_of = [&](std::uint32_t i) { return i < arena.dictionary.size() ? arena.dictionary[i].type_id : 0u; };
                    std::optional<std::uint32_t> model_record, grip_record;
                    for (std::size_t w = 0; w < 8; ++w) {
                        const std::uint32_t i = be32(d, rec + 0x80 + 4 * w);
                        if (type_of(i) == 0x00EB0001u && !model_record) model_record = i;
                        if (type_of(i) == 0x00EB001Eu && !grip_record) grip_record = i;
                    }
                    if (model_record && !grip_record) // the model's own records follow it (tRModelData, 0xEB001B, the grip, 0xEB000A)
                        for (std::uint32_t i = *model_record; i < *model_record + 6 && !grip_record; ++i) if (type_of(i) == 0x00EB001Eu) grip_record = i;
                    if (!model_record) continue;
                    // the tRModelData's mesh descriptor index: +0x80 of the object (read 2026-11-22: 507 for the taser, the arena's
                    // 0x00EB0023 of its Instance_DMO's position, #27 of 41)
                    descriptors.push_back(be32(d, arena.dictionary[*model_record].ptr + 0x80));
                    if (grip_record) {
                        const std::size_t g = arena.dictionary[*grip_record].ptr, rows = g + be32(d, g + 4);
                        for (std::size_t k = 0; k < 16; ++k) grip[k] = bef(d, rows + 4 * k);
                        grip[3] = grip[7] = grip[11] = 0.f; grip[15] = 1.f;
                    }
                    arena_bytes = a.data;
                    return;
                }
            }
        }, false);
    } catch (const std::exception& e) { std::cout << "HAND_PROP " << name << ": worlddmo.big DMO_Global unreadable (" << e.what() << ")\n"; return std::nullopt; }
    if (arena_bytes.empty() || descriptors.empty()) { std::cout << "HAND_PROP " << name << ": model 0x" << std::hex << model_id << std::dec << " is in no DMO_Global Instance_DMO\n"; return std::nullopt; }
    const M euler = multiply(multiply(rotation(2, rot[2]), rotation(1, rot[1])), rotation(0, rot[0])); // INFERRED order (Z only for tazr)
    M translate = identity();
    translate[12] = offset[0]; translate[13] = offset[1]; translate[14] = offset[2];
    out.place = multiply(multiply(translate, euler), rigid_inverse(grip));
    std::error_code ec;
    if (skate3::io::exists(out.bundle, ec)) return out;

    std::vector<assets::ArenaMesh> meshes;
    std::vector<std::string> why;
    try { meshes = assets::decode_arena_meshes(arena_bytes, descriptors, &why); }
    catch (const std::exception& e) { std::cout << "HAND_PROP " << name << ": mesh not decoded (" << e.what() << ")\n"; return std::nullopt; }
    if (meshes.empty()) {
        for (const auto& w : why) std::cout << "HAND_PROP " << name << " decode: " << w << '\n';
        std::cout << "HAND_PROP " << name << ": no mesh with triangles (descriptor";
        for (const auto d : descriptors) std::cout << ' ' << d;
        try {
            const auto arena = assets::parse_rx2(arena_bytes, "DMO_Global");
            std::cout << "; the arena's " << arena.meshes.size() << " meshes:";
            for (std::size_t m = 0; m < arena.meshes.size() && m < 64; ++m) std::cout << ' ' << arena.meshes[m].descriptor_dict_index;
        } catch (const std::exception& e) { std::cout << "; " << e.what(); }
        std::cout << ")\n";
        return std::nullopt;
    }
    assets::SkaterModel model;
    model.native_frames = true;
    auto& skin = model.skin.emplace();
    skin.joint_names = {"HandProp"};
    skin.joint_parents = {-1};
    skin.inverse_bind = {identity()};
    std::size_t textured = 0;
    for (const auto& mesh : meshes) {
        assets::SkaterMaterial m;
        m.name = name + "_" + std::to_string(model.materials.size());
        m.native_frame = true;
        if (mesh.diffuse) { // "0x<GUID | 1 << 63>.Texture" in one of the stream's textures
            char want[40];
            std::snprintf(want, sizeof want, "0x%016llx.texture", static_cast<unsigned long long>(mesh.diffuse | 0x8000000000000000ull));
            for (const auto& [bytes, used] : texture_assets) {
                std::string lower(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(bytes.size(), 4096)));
                for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const auto at = lower.find(want);
                if (at == std::string::npos) continue;
                std::string error;
                auto t = assets::decode_named_rx2_texture(bytes, std::string(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + std::strlen(want))), nullptr, &error);
                if (!t) t = assets::decode_park_texture(bytes, nullptr, &error);
                if (t && t->width) { t->name = want; model.textures.push_back(std::move(*t)); m.albedo = static_cast<std::uint32_t>(model.textures.size()); ++textured; }
                break;
            }
        }
        model.materials.push_back(std::move(m));
        const auto material = static_cast<std::uint32_t>(model.materials.size());
        const auto base = static_cast<std::uint32_t>(model.vertices.size());
        for (auto v : mesh.vertices) {
            // park layout (normal = N, tangent_frame = B x sign as SNORM8, uv v flipped) -> the native frame layout of the bundles
            // (normal = T, decal_uv = B.xy, the last four bytes B.z as a float; N = cross(T, B); uv as authored)
            const float n[3] = {v.normal[0], v.normal[1], v.normal[2]};
            float b[3] = {v.tangent_frame[0] / 127.f, v.tangent_frame[1] / 127.f, v.tangent_frame[2] / 127.f};
            float t[3] = {b[1] * n[2] - b[2] * n[1], b[2] * n[0] - b[0] * n[2], b[0] * n[1] - b[1] * n[0]}; // cross(B, N)
            float tl = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
            if (!(tl > 1e-4f)) { // no authored frame: any tangent across the normal
                const float a[3] = {std::abs(n[0]) < 0.9f ? 1.f : 0.f, std::abs(n[0]) < 0.9f ? 0.f : 1.f, 0.f};
                t[0] = a[1] * n[2] - a[2] * n[1]; t[1] = a[2] * n[0] - a[0] * n[2]; t[2] = a[0] * n[1] - a[1] * n[0];
                tl = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
            }
            for (auto& c : t) c /= std::max(tl, 1e-6f);
            b[0] = n[1] * t[2] - n[2] * t[1]; b[1] = n[2] * t[0] - n[0] * t[2]; b[2] = n[0] * t[1] - n[1] * t[0]; // cross(N, T)
            for (int k = 0; k < 3; ++k) v.normal[k] = t[k];
            v.decal_uv[0] = b[0]; v.decal_uv[1] = b[1];
            std::memcpy(v.tangent_frame, &b[2], sizeof b[2]);
            v.uv[1] = 1.f - v.uv[1];
            v.lightmap_uv[0] = v.uv[0]; v.lightmap_uv[1] = v.uv[1];
            v.material = material;
            model.vertices.push_back(v);
            skin.joints.push_back({0, 0, 0, 0});
            skin.weights.push_back({1.f, 0.f, 0.f, 0.f});
        }
        for (const auto i : mesh.indices) model.indices.push_back(base + i);
    }
    try {
        skate3::io::create_directories(cache_dir, ec);
        assets::save_skater_model(model, out.bundle);
    } catch (const std::exception& e) { std::cout << "HAND_PROP " << name << ": bundle not written (" << e.what() << ")\n"; return std::nullopt; }
    std::cout << "HAND_PROP " << name << " from worlddmo.big DMO_Global: " << meshes.size() << " mesh(es), " << model.vertices.size() << " vertices, "
              << model.indices.size() / 3 << " triangles, " << textured << " textured -> " << out.bundle.string() << '\n';
    return out;
}

} // namespace skate3::viewer::host
