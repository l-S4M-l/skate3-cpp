// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== the player's team in the world: its logo and its posters, in more places with every tier of board sales
// (research/CAREER_STORY.md 75).
//
// TU3's TeamBrandPresentation: a surface of the world (arena object 0x00EB0028, SkateMap::team_surfaces) names a
// challenge_team_brand record. While the record is always visible or its bit is set (TeamBrandManager, Progression::brand_bits)
// the surface shows the picture of the record's type, else its material's own (827C9BE8). Read from the game at run time.
#pragma once
#include "magazine_cover.hpp"

#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_parts.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/rx2_ui_textures.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/skater_photo.hpp"
#include "skate3/assets/xenos_texture.hpp"

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace skate3::viewer::team_brand {

using Texture = std::shared_ptr<const assets::GpuTexture>;
using Pictures = std::unordered_map<std::uint64_t, Texture>; // by challenge_team_brand record

// A picture as the world's textures are kept: every level half the one before, rows bottom up.
inline Texture world_texture(magazine::Picture picture, std::uint32_t mips) {
    auto t = std::make_shared<assets::GpuTexture>();
    t->format = assets::GpuTextureFormat::b8g8r8a8;
    t->width = picture.width; t->height = picture.height;
    for (std::uint32_t level = 0; level < mips; ++level) {
        if (level) picture = magazine::fit(picture, picture.width / 2, picture.height / 2);
        t->levels.push_back({picture.width, picture.height, t->data.size(), picture.rgba.size()});
        for (std::size_t i = 0; i < picture.rgba.size(); i += 4) t->data.insert(t->data.end(), {picture.rgba[i + 2], picture.rgba[i + 1], picture.rgba[i], picture.rgba[i + 3]});
    }
    assets::flip_texture_rows(*t);
    return t;
}

// 827CB598: a poster is a finished picture with the team's logo laid on it (nobody stands in it).
inline Texture poster(const assets::AttribDatabase& db, const assets::BigArchive& frontend, std::string_view record, const magazine::Picture& logo) {
    const auto spec = assets::load_skater_photo(db, record, 0);
    const auto* entry = frontend.find(spec.background_archive_path());
    const auto* effects = db.find_collection("photo_effects", record);
    auto decoded = entry ? assets::decode_rx2_ui_textures(frontend.read(*entry), spec.background) : std::vector<assets::SkateTexture>{};
    if (decoded.empty() || !effects) throw std::runtime_error(std::string(record) + " is not complete");
    const magazine::Picture background{decoded.front().width, decoded.front().height, std::move(decoded.front().rgba)};
    magazine::Picture frame{1280, 720, std::vector<std::uint8_t>(std::size_t(1280) * 720 * 4)};
    magazine::detail::blend_quad(frame, &background, {0.f, 0.f, float(background.width), float(background.height)}, {spec.crop.x, spec.crop.y}, {spec.crop.w, 0.f}, {0.f, spec.crop.h}, {1.f, 1.f, 1.f, 1.f});
    magazine::Cover cover;
    cover.layers = magazine::read_layers(db, *effects);
    magazine::Sources sources;
    sources.looked_up = logo;
    return world_texture(magazine::fit(magazine::compose(cover, frame, sources), spec.width, spec.height), spec.mips);
}

class TeamBrand {
public:
    explicit TeamBrand(const std::filesystem::path& big_dir) : big_dir_(big_dir), db_(assets::shared_attrib_database(big_dir / "db.big")) {
        const auto brands = assets::attrib_hash64("challenge_team_brand");
        for (const auto& c : db_->collections()) {
            if (c.class_key != brands) continue;
            const auto word = [&](std::uint64_t field) { const auto f = db_->resolve_field(c, field); return f && f->value ? f->value->as_u32() : 0u; };
            const auto always = db_->resolve_field(c, 0xF256F51F547BECD6ull);
            const auto type = word(0x5F64C810E0CBABD3ull), bit = word(0x4632B6D0D476D3ABull);
            // 1 the logo, 8 a poster. Not here: 2 the player's photos on the billboards and 4 the team's photos. The pictures of 16 (three
            // challenges' own) are in none of the game's archives: those surfaces never change.
            if ((type == 1 || type == 8) && bit < 512)
                records_.push_back({c.key, type, bit, always && always->value && !always->value->raw.empty() && always->value->raw[0] != 0, word(0x93E37058C47BFF0Full) != 0});
        }
    }
    // The pictures to show from now on; nothing while they stay the same. `logo`: the team's, an asset id as text ("0x2c7f...").
    std::optional<Pictures> update(const std::array<std::uint8_t, 64>& bits, const std::string& logo) {
        if (logo_ == logo && bits_ == bits) return std::nullopt;
        const bool other_logo = logo_ != logo;
        logo_ = logo; bits_ = bits;
        if (other_logo) make(logo);
        Pictures out;
        for (const auto& r : records_)
            if (const auto& picture = r.type == 1 ? logo_picture_ : posters_[r.wide]; picture && (r.always || (bits[r.bit >> 3] >> (r.bit & 7) & 1) != 0)) out.emplace(r.key, picture);
        return out;
    }

private:
    struct Record { std::uint64_t key{}; std::uint32_t type{}, bit{}; bool always{}, wide{}; };
    void make(std::string logo) {
        logo_picture_ = nullptr; posters_ = {};
        if (!logo.starts_with("0x")) // no logo chosen: the class's default (827C8C50 resolves the record the same way)
            if (const auto* c = db_->find_collection("challenge_team_logos", "default"))
                if (const auto f = db_->resolve_field(*c, 0xC25F26D48CEABD7Cull); f && f->value) logo = f->value->text();
        const auto sources = assets::cas_sources();
        const auto bytes = sources ? sources->read(assets::cas_texture_path(std::stoull(logo, nullptr, 16))) : std::nullopt;
        if (!bytes) throw std::runtime_error("no picture for the logo " + logo);
        auto texture = std::make_shared<assets::GpuTexture>(assets::extract_xenos_texture(*bytes, assets::parse_rx2(*bytes).textures.at(0)));
        const magazine::Picture picture{texture->width, texture->height, assets::decode_texture_level(*texture, 0)};
        assets::flip_texture_rows(*texture);
        logo_picture_ = std::move(texture);
        const assets::BigArchive frontend(big_dir_ / "fedynamic.big");
        posters_ = {poster(*db_, frontend, "teambrand_poster_tall", picture), poster(*db_, frontend, "teambrand_poster_wide", picture)};
    }
    std::filesystem::path big_dir_;
    std::shared_ptr<const assets::AttribDatabase> db_;
    std::vector<Record> records_;
    std::optional<std::string> logo_;
    std::array<std::uint8_t, 64> bits_{};
    Texture logo_picture_;
    std::array<Texture, 2> posters_; // tall, wide
};

} // namespace skate3::viewer::team_brand
