// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== the player's team in the world: its logo and its posters, in more places with every tier of board sales, the
// photos the player took for the billboards and the photos of the team itself (research/CAREER_STORY.md 75).
//
// TU3's TeamBrandPresentation: a surface of the world (arena object 0x00EB0028, SkateMap::team_surfaces) names a
// challenge_team_brand record. While the record is always visible or its bit is set (TeamBrandManager, Progression::brand_bits)
// the surface shows the picture of the record's type, else its material's own (827C9BE8). Read from the game at run time.
#pragma once
#include "magazine_cover.hpp"

#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_parts.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/assets/content_save.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/jpeg.hpp"
#include "skate3/assets/rx2_ui_textures.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/save_components.hpp"
#include "skate3/assets/save_hooks.hpp"
#include "skate3/assets/save_icon_state.hpp"
#include "skate3/assets/skater_photo.hpp"
#include "skate3/assets/xenos_texture.hpp"

#include <cstdio>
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
    // `photos`: the save's folder of career photos (CFOTO_SKATER). `profile`: the save with the team's photos (new ones are taken in Edit
    // Skater, in a scene of its own: every world finds them here).
    TeamBrand(const assets::ChallengeDb& challenges, const std::filesystem::path& big_dir, std::filesystem::path photos, const assets::ProfileSave& profile)
        : big_dir_(big_dir), photo_dir_(std::move(photos)), db_(assets::shared_attrib_database(big_dir / "db.big")) {
        const auto brands = assets::attrib_hash64("challenge_team_brand");
        for (const auto& c : db_->collections()) {
            if (c.class_key != brands) continue;
            const auto word = [&](std::uint64_t field) { const auto f = db_->resolve_field(c, field); return f && f->value ? f->value->as_u32() : 0u; };
            const auto always = db_->resolve_field(c, 0xF256F51F547BECD6ull);
            const auto type = word(0x5F64C810E0CBABD3ull), bit = word(0x4632B6D0D476D3ABull);
            // 1 the logo, 2 the player's photo of a billboard challenge, 4 the photo of a member of the team, 8 a poster. The pictures of
            // 16 (three challenges' own) are in none of the game's archives: those surfaces never change.
            if ((type != 1 && type != 2 && type != 4 && type != 8) || bit >= 512) continue;
            Record r{c.key, type, bit, always && always->value && !always->value->raw.empty() && always->value->raw[0] != 0, word(0x93E37058C47BFF0Full) != 0};
            if (type == 2) { // 827CA698: the photo's number stands in the challenge's global data
                const auto next = [&](const assets::ChallengeDb::Ref& from, const char* name) {
                    assets::ChallengeDb::Ref owner;
                    const auto* f = challenges.field(from, assets::attrib_hash64(name), &owner);
                    return f ? challenges.follow(owner, f->raw, f->heap) : assets::ChallengeDb::Ref{};
                };
                const auto challenge = next(challenges.find("data/db/skatercollections", c.class_key, c.key), "Challenge");
                const auto* number = challenges.field(next(challenge, "GlobalData"), 0xA4473FA9B19FAEC9ull);
                if (!number) continue;
                r.challenge = challenge.collection->key;
                r.photo = number->as_u32();
            }
            if (type == 4) { // 827C9F00: the member's TeamData slot (128 x 256, 8 levels); an unused one leaves the wall its own picture
                const auto slot = assets::save_hooks::read_team_slot(profile, 2 * word(0x03892E2C3BDAEA39ull));
                if (!slot || slot->format != assets::kSavedDxt1 || slot->bytes.size() != 40960) continue;
                r.own = saved_picture(slot->bytes, 128, 256, 8);
            }
            records_.push_back(std::move(r));
        }
    }
    // The pictures to show from now on; nothing while they stay the same. `logo`: the team's, an asset id as text ("0x2c7f...").
    std::optional<Pictures> update(const std::array<std::uint8_t, 64>& bits, const std::string& logo) {
        if (!new_photo_ && logo_ == logo && bits_ == bits) return std::nullopt;
        const bool other_logo = logo_ != logo;
        logo_ = logo; bits_ = bits; new_photo_ = false;
        if (other_logo) make(logo);
        Pictures out;
        for (const auto& r : records_)
            if (r.always || (bits[r.bit >> 3] >> (r.bit & 7) & 1) != 0)
                if (const auto& picture = r.type == 1 ? logo_picture_ : r.type == 2 ? photo(r.photo) : r.type == 4 ? r.own : posters_[r.wide]) out.emplace(r.key, picture);
        return out;
    }
    // The photo the player goes on with (82618290; none after a Retry): a billboard challenge's stays in the save and is on its billboards
    // from the next update. TU3 keeps the other challenges' photos as well: only skate.Reel shows them, which the port does not have.
    void save_photo(std::string_view challenge, const magazine::Picture& picture) {
        const auto r = std::find_if(records_.begin(), records_.end(), [&, key = assets::attrib_hash64(challenge)](const Record& at) { return at.type == 2 && at.challenge == key; });
        if (r == records_.end() || picture.empty()) return;
        const assets::JpegImage image{picture.width, picture.height, picture.rgba};
        const auto jpeg = [&](std::uint32_t w, std::uint32_t h, std::size_t limit) { return assets::encode_jpeg_under(assets::resize_bilinear(image, w, h), limit); };
        assets::ContentFolder::open_or_create(photo_dir_, assets::ContentKind::career_photo).put(r->photo, assets::build_career_photo_info(r->photo),
            assets::build_content_header(jpeg(160, 90, assets::kJpegThumbnailLimit)),
            assets::build_career_photo_body(jpeg(1152, 640, assets::kJpegScreenshotLimit), assets::pack_saved_dxt1(assets::resize_bilinear(image, 512, 256).rgba, 512, 256, 6)));
        assets::save_icon::notify_write();
        photos_.erase(r->photo);
        new_photo_ = true;
        std::printf("TEAM_BRAND photo of %.*s saved as %u\n", static_cast<int>(challenge.size()), challenge.data(), r->photo);
    }

private:
    struct Record { std::uint64_t key{}; std::uint32_t type{}, bit{}; bool always{}, wide{}; std::uint64_t challenge{}; std::uint32_t photo{}; Texture own{}; };
    static Texture saved_picture(std::span<const std::uint8_t> stored, std::uint32_t width, std::uint32_t height, std::uint32_t mips) {
        auto texture = std::make_shared<assets::GpuTexture>(assets::unpack_saved_dxt1(stored, width, height, mips));
        assets::flip_texture_rows(*texture);
        return texture;
    }
    const Texture& photo(std::uint32_t number) { // none saved: the wall keeps its own picture
        const auto [at, fresh] = photos_.try_emplace(number);
        if (fresh) try {
            if (const auto body = assets::ContentFolder::open_or_create(photo_dir_, assets::ContentKind::career_photo).read(number, 'B'); !body.empty())
                at->second = saved_picture(assets::parse_photo_body(assets::ContentKind::career_photo, body).dxt, 512, 256, 6);
        } catch (const std::exception& e) { std::printf("TEAM_BRAND photo %u not read: %s\n", number, e.what()); }
        return at->second;
    }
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
    std::filesystem::path big_dir_, photo_dir_;
    std::shared_ptr<const assets::AttribDatabase> db_;
    std::vector<Record> records_;
    std::optional<std::string> logo_;
    std::array<std::uint8_t, 64> bits_{};
    Texture logo_picture_;
    std::array<Texture, 2> posters_; // tall, wide
    std::unordered_map<std::uint32_t, Texture> photos_; // by number, as far as they were asked for
    bool new_photo_ = false;
};

} // namespace skate3::viewer::team_brand
