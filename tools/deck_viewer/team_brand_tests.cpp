// SPDX-License-Identifier: GPL-3.0-only
// The player's team in the world, on the game's own data: a district's surfaces (world_district.cpp) and what they show
// (team_brand.hpp). Usage: skate3_team_brand_tests <data dir> [District ...] [--out DIR]   (--out: the pictures as .ppm, outside the repo)
#include "team_brand.hpp"

#include "skate3/assets/park_models.hpp"
#include "skate3/assets/world_district.hpp"
#include "skate3/io/long_path.hpp"

#include <cstdio>
#include <exception>
#include <fstream>
#include <map>
#include <set>

using namespace skate3;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { std::printf("FAIL %s\n", what.c_str()); ++failures; }
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: skate3_team_brand_tests <data dir> [District ...] [--out DIR]\n"); return 2; }
    try {
        const std::filesystem::path data = argv[1];
        std::vector<std::string> districts;
        std::filesystem::path out;
        for (int i = 2; i < argc; ++i) if (std::string(argv[i]) == "--out" && i + 1 < argc) out = argv[++i]; else districts.emplace_back(argv[i]);
        if (districts.empty()) districts = {"Industrial"};
        const auto key = [](std::string_view name) { return assets::attrib_hash64(name); };

        for (const auto& name : districts) {
            assets::WorldArchive archive(data, name);
            assets::DistrictLoadOptions options;
            options.collision = false;
            const auto map = assets::load_district(archive, options).map;
            std::map<std::uint32_t, const assets::SkateMap::TeamSurface*> slots;
            std::map<std::string, const assets::SkateTexture*> named;
            for (const auto& t : map.textures) named.emplace(t.name, &t);
            for (const auto& s : map.team_surfaces) {
                slots.emplace(s.texture, &s);
                const auto start = named.find(s.start);
                check(s.texture && s.texture <= map.textures.size() && start != named.end() && map.textures[s.texture - 1].original == start->second->original, name + ": a surface starts with its material's own picture");
            }
            std::size_t surfaces = 0;
            std::set<std::uint64_t> brands;
            for (const auto& m : map.materials) {
                std::set<std::uint32_t> used;
                for (const auto t : m.textures) if (slots.contains(t)) used.insert(t);
                if (m.retail) for (const auto& b : m.retail->bindings) if (slots.contains(b.texture)) used.insert(b.texture);
                surfaces += !used.empty();
                check(used.size() <= 1, name + ": one team picture in a material");
                for (const auto t : used) brands.insert(slots[t]->brand);
            }
            std::printf("%s: %zu team surfaces, %zu records, %zu pictures of %zu\n", name.c_str(), surfaces, brands.size(), map.team_surfaces.size(), map.textures.size());
            const auto expect = [&](std::size_t s, std::size_t p) { check(surfaces == s && map.team_surfaces.size() == p, name + ": the counts of the disc"); };
            if (name == "Industrial") expect(660, 56);
            else if (name == "University") expect(897, 62);
            else if (name == "DownTown") expect(1500, 54);
            assets::SkateMap other; // merged behind another map's textures the surfaces still name their own
            other.textures.resize(3);
            assets::merge_skate_object(other, map, {}, 0.f, "test");
            check(other.team_surfaces.size() == map.team_surfaces.size() && other.team_surfaces.back().texture == map.team_surfaces.back().texture + 3, name + ": merged into another map");
        }

        const assets::BigArchive parkassets(data / "content" / "parkassets.big");
        const assets::BigArchive* archives[] = {&parkassets};
        const assets::ParkModelLibrary pieces(archives);
        assets::ParkModelOptions headers;
        headers.decode_textures = false;
        for (const auto id : {0x2c701707000304ebull, 0x2c701707000304eeull, 0x2c701707000304f0ull, 0x2c701707000304f1ull, 0x2c701707000305f3ull, 0x2c701707000305f4ull}) {
            const auto piece = pieces.load(id, headers); // the flag, the tower, the tent and the billboards of a skate park
            check(piece.map.team_surfaces.size() == 1 && piece.map.team_surfaces[0].brand == key("0203_logo_skate_park") && piece.textures.size() == piece.map.textures.size(), "a branded park piece shows the team's logo");
        }

        assets::set_cas_createacharacter(data / "content" / "createacharacter.big");
        const auto photos = std::filesystem::temp_directory_path() / "skate3_team_brand_test";
        std::filesystem::remove_all(photos);
        const assets::ChallengeDb challenges(data / "big" / "db.big");
        assets::ProfileSave profile; // teammate 1 has a photo, the player has none
        const std::vector<std::uint8_t> white(std::size_t(128) * 256 * 4, 255);
        assets::save_hooks::collect_team_slot(2, {128, 256, assets::kSavedDxt1, 8, assets::pack_saved_dxt1(white, 128, 256, 8)}, profile);
        viewer::team_brand::TeamBrand brand(challenges, data / "big", photos, profile);
        std::array<std::uint8_t, 64> bits{};
        const std::string mongo = "0x2c7f38180037006a";
        const auto fresh = brand.update(bits, mongo);
        check(fresh && fresh->size() == 1 && fresh->contains(key("0203_logo_skate_park")), "a new career: only the skate parks' logo");
        check(!brand.update(bits, mongo), "nothing new, nothing to do");
        bits[204 / 8] |= 1 << (204 % 8);
        const auto first = brand.update(bits, mongo);
        check(first && first->contains(key("0204_logo_level_01")) && !first->contains(key("0205_logo_level_02")), "the first tier's logos, not the second's");
        check(first && first->contains(key("0204_poster_tall_level_01")) && first->contains(key("0204_poster_wide_level_01")), "the first tier's posters");
        const auto other = brand.update(bits, "");
        check(other && other->size() == first->size(), "a team without a logo has the default one");
        if (first && other) {
            const auto size = [&](const char* record, std::uint32_t w, std::uint32_t h) {
                const auto at = first->find(key(record));
                if (at == first->end()) return;
                const auto& t = *at->second;
                check(t.width == w && t.height == h && t.levels.size() == 6 && t.levels.back().width == w / 32 && t.rows_flipped, std::string(record) + ": size, levels, rows");
                check(t.data != other->at(key(record))->data, std::string(record) + ": the logo is on it");
            };
            size("0204_poster_tall_level_01", 128, 256);
            size("0204_poster_wide_level_01", 256, 128);
            if (!out.empty())
                for (const auto& [record, name] : {std::pair{"0204_logo_level_01", "logo"}, {"0204_poster_tall_level_01", "tall"}, {"0204_poster_wide_level_01", "wide"}}) {
                    const auto& t = *first->at(key(record));
                    const auto rgba = assets::decode_texture_level(t, 0);
                    io::ofstream file(out / (std::string(name) + ".ppm"), std::ios::binary);
                    file << "P6\n" << t.width << ' ' << t.height << "\n255\n";
                    for (std::uint32_t y = t.height; y-- > 0;) // the rows are bottom up
                        for (std::uint32_t x = 0; x < t.width; ++x) file.write(reinterpret_cast<const char*>(&rgba[(std::size_t(y) * t.width + x) * 4]), 3);
                }
        }
        const auto mate = key("0401_team_photo_teammate_1");
        check(other && !other->contains(mate), "a teammate's photo before the teammate joins");
        bits[401 / 8] |= 1 << (401 % 8);
        const auto joined = brand.update(bits, "");
        check(joined && joined->contains(mate) && joined->at(mate)->levels.size() == 8 && assets::decode_texture_level(*joined->at(mate), 7) == std::vector<std::uint8_t>(2 * 4, 255), "a teammate's photo out of the save");
        check(joined && !joined->contains(key("0400_team_photo_player")), "no photo of the player: the wall keeps its own picture");
        // the player's photo of a billboard challenge: red above blue
        const auto wall = key("0101_challenge_photo_anyw_11");
        viewer::magazine::Picture shot{1280, 648, {}};
        for (std::uint32_t y = 0; y < shot.height; ++y)
            for (std::uint32_t x = 0; x < shot.width; ++x) shot.rgba.insert(shot.rgba.end(), {std::uint8_t(y < 324 ? 200 : 0), 0, std::uint8_t(y < 324 ? 0 : 200), 255});
        brand.save_photo("photo_univ_08", shot);
        check(!brand.update(bits, "") && !std::filesystem::exists(photos), "a photo no wall shows is not kept");
        brand.save_photo("photo_anyw_11", shot);
        const auto locked = brand.update(bits, "");
        check(locked && !locked->contains(wall), "a photo before its billboard is unlocked");
        bits[101 / 8] |= 1 << (101 % 8);
        viewer::team_brand::TeamBrand next_start(challenges, data / "big", photos, profile);
        for (auto* at : {&brand, &next_start}) {
            const auto shown = at->update(bits, "");
            check(shown && shown->contains(wall) && !shown->contains(key("0102_challenge_photo_anyw_21")), "the photo on its billboard, at once and after a restart");
            if (!shown || !shown->contains(wall)) continue;
            const auto& t = *shown->at(wall);
            const auto rgba = assets::decode_texture_level(t, 0);
            check(t.width == 512 && t.height == 256 && t.levels.size() == 6 && t.rows_flipped && rgba[2] > 180 && rgba[rgba.size() - 4] > 180, "a billboard photo: size, levels, bottom up");
        }
        check(assets::ContentFolder::open_or_create(photos, assets::ContentKind::career_photo).ids() == std::vector<std::uint32_t>{32}, "the photo's number in the save");
        std::filesystem::remove_all(photos);
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
    std::printf(failures ? "team_brand_tests: %d failure(s)\n" : "team_brand_tests: all passed\n", failures);
    return failures ? 1 : 0;
}
