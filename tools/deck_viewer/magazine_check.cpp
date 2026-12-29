// SPDX-License-Identifier: GPL-3.0-only
// skate3_magazine_check: read-only check of the magazine / billboard cover data (magazine_cover.hpp) against the game's
// own archives: which photo_effects records are covers, their page class and layers, and the composite over a test frame.
// Never writes game bytes.
//
//   skate3_magazine_check <data dir>                               every photo_effects collection: page, layers
//   skate3_magazine_check <data dir> --challenge RECORD --out FILE.jpg [--frame FILE.jpg] [--standard]
//                                                                  the composite over a frame (default: a test pattern)
#include "magazine_cover.hpp"

#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/assets/jpeg.hpp"
#include "skate3/assets/rx2_ui_textures.hpp"
#include "skate3/io/long_path.hpp"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace skate3;
using namespace skate3::viewer;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: skate3_magazine_check <data dir> [--challenge ID --out FILE.jpg [--frame FILE.jpg] [--standard]]\n");
        return 2;
    }
    try {
        const std::filesystem::path data = argv[1];
        std::string challenge, out, frame_file;
        bool widescreen = true;
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--challenge" && i + 1 < argc) challenge = argv[++i];
            else if (arg == "--out" && i + 1 < argc) out = argv[++i];
            else if (arg == "--frame" && i + 1 < argc) frame_file = argv[++i];
            else if (arg == "--standard") widescreen = false;
        }
        const assets::ChallengeDb db(data / "big" / "db.big");
        const auto* vault = db.vault("data/db/skatercollections");
        if (!vault) { std::fprintf(stderr, "no skatercollections vault in db.big\n"); return 1; }
        if (challenge.empty()) {
            const auto class_key = assets::attrib_hash64("photo_effects");
            int covers = 0, records = 0;
            for (const auto& collection : vault->collections()) {
                if (collection.class_key != class_key) continue;
                ++records;
                const auto name = vault->name(collection.key);
                const auto cover = magazine::read_cover(*vault, name, widescreen);
                if (!cover) { std::printf("%-40s not a cover\n", name.c_str()); continue; }
                ++covers;
                std::printf("%-40s page %d (%s) %zu layer(s)\n", name.c_str(), cover->page, cover->family.c_str(), cover->layers.size());
                for (const auto& layer : cover->layers)
                    if (layer.type)
                        std::printf("    type %d words %u %u shadow %d rect %.0f %.0f %.0f %.0f colour %.2f %.2f %.2f %.2f rot %.1f %s\n", layer.type, layer.word1,
                                    layer.word2, layer.shadow ? 1 : 0, layer.x, layer.y, layer.w, layer.h, layer.colour[0], layer.colour[1], layer.colour[2],
                                    layer.colour[3], layer.rotation, layer.text.c_str());
            }
            std::printf("photo_effects: %d record(s), %d below magazine / billboard\n", records, covers);
            return 0;
        }
        const auto cover = magazine::read_cover(*vault, challenge, widescreen);
        if (!cover) { std::printf("%s is not a cover\n", challenge.c_str()); return 1; }
        magazine::Picture frame;
        if (!frame_file.empty()) {
            io::ifstream in(frame_file, std::ios::binary);
            const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            auto image = assets::decode_jpeg(bytes);
            frame = {image.width, image.height, std::move(image.rgba)};
        } else { // a test pattern: a colour ramp with a 64-pixel grid
            frame = {1280, 720, std::vector<std::uint8_t>(std::size_t(1280) * 720 * 4)};
            for (std::uint32_t y = 0; y < 720; ++y)
                for (std::uint32_t x = 0; x < 1280; ++x) {
                    auto* p = &frame.rgba[(std::size_t(y) * 1280 + x) * 4];
                    const bool line = x % 64 == 0 || y % 64 == 0;
                    p[0] = line ? 255 : static_cast<std::uint8_t>(x * 255 / 1279);
                    p[1] = line ? 255 : static_cast<std::uint8_t>(y * 255 / 719);
                    p[2] = line ? 255 : 96;
                    p[3] = 255;
                }
        }
        const assets::BigArchive frontend(data / "big" / "fedynamic.big");
        magazine::Sources sources;
        sources.image = [&](std::string_view name) -> std::optional<magazine::Picture> {
            const std::string file = "data/fe/source/images/magazine/" + std::string(name) + ".rx2";
            const auto* entry = frontend.find(file);
            if (!entry) return std::nullopt;
            auto decoded = assets::decode_rx2_ui_textures(frontend.read(*entry), file);
            if (decoded.empty()) return std::nullopt;
            std::printf("picture %s: %u x %u\n", file.c_str(), decoded.front().width, decoded.front().height);
            return magazine::Picture{decoded.front().width, decoded.front().height, std::move(decoded.front().rgba)};
        };
        magazine::Notes notes;
        const auto picture = magazine::compose(*cover, frame, sources, &notes);
        for (const auto& note : notes) std::printf("note: %s\n", note.c_str());
        std::printf("%s: page %d (%s), composite %u x %u\n", challenge.c_str(), cover->page, cover->family.c_str(), picture.width, picture.height);
        if (!out.empty() && !picture.empty()) {
            const auto jpeg = assets::encode_jpeg(assets::JpegImage{picture.width, picture.height, picture.rgba}, 90);
            io::ofstream file(out, std::ios::binary);
            file.write(reinterpret_cast<const char*>(jpeg.data()), static_cast<std::streamsize>(jpeg.size()));
            std::printf("wrote %s (%zu bytes)\n", out.c_str(), jpeg.size());
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "error: %s\n", error.what());
        return 1;
    }
}
