// SPDX-License-Identifier: GPL-3.0-only
// Headless checks of the magazine / billboard cover picture (tools/deck_viewer/magazine_cover.hpp).
// Usage: skate3_magazine_cover_tests [<data dir>]   (with the data dir it also reads the covers of the user's db.big)
#include "magazine_cover.hpp"

#include "skate3/assets/challenge_db.hpp"

#include <cstdio>
#include <filesystem>

namespace mag = skate3::viewer::magazine;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}
mag::Picture solid(std::uint32_t width, std::uint32_t height, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    mag::Picture p{width, height, std::vector<std::uint8_t>(std::size_t(width) * height * 4)};
    for (std::size_t i = 0; i < p.rgba.size(); i += 4) { p.rgba[i] = r; p.rgba[i + 1] = g; p.rgba[i + 2] = b; p.rgba[i + 3] = 255; }
    return p;
}
bool pixel(const mag::Picture& p, std::uint32_t x, std::uint32_t y, int r, int g, int b, int slack = 2) {
    if (x >= p.width || y >= p.height) return false;
    const auto* c = &p.rgba[(std::size_t(y) * p.width + x) * 4];
    return std::abs(int(c[0]) - r) <= slack && std::abs(int(c[1]) - g) <= slack && std::abs(int(c[2]) - b) <= slack;
}
mag::Layer layer(int type, float x, float y, float w, float h, std::array<float, 4> colour = {1.f, 1.f, 1.f, 1.f}, std::string text = {}) {
    mag::Layer l;
    l.type = type; l.x = x; l.y = y; l.w = w; l.h = h; l.colour = colour; l.text = std::move(text);
    return l;
}
} // namespace

int main(int argc, char** argv) {
    {
        mag::PickerCamera camera;
        camera.sticks(.19f, -.19f, .19f, 60.f);
        check(camera.turn == 0.f && camera.drop == 0.f && camera.lens == 0.f, "a stick inside the dead zone moves the picker's camera");
        camera.sticks(1.f, 0.f, 1.f, 30.f);
        check(std::abs(camera.turn + 12.f) < 1e-3f && std::abs(camera.lens + 6.f) < 1e-3f, "half a second of full stick: 12 degrees round, 6 degrees narrower");
        camera.sticks(-1.f, 1.f, -1.f, 600.f);
        check(camera.turn == 30.f && camera.drop == -30.f && camera.lens == 10.f, "the picker's camera stops at 30 / 30 / 10 degrees");
    }
    // 1. crop, colour rectangle, picture layer, in the 1280 x 720 frame
    {
        mag::Cover cover;
        cover.layers = {layer(1, 360, 0, 560, 720), layer(3, 360, 600, 560, 120), layer(2, 360, 0, 100, 100, {1.f, 1.f, 1.f, 1.f}, "red"),
                        layer(3, 400, 300, 100, 100, {0.f, 0.f, 1.f, 0.5f})};
        mag::Sources sources;
        const auto red = solid(2, 2, 255, 0, 0);
        sources.image = [&](std::string_view name) -> std::optional<mag::Picture> { return name == "red" ? std::optional<mag::Picture>(red) : std::nullopt; };
        mag::Notes notes;
        const auto out = mag::compose(cover, solid(1280, 720, 10, 20, 30), sources, &notes);
        check(out.width == 560 && out.height == 720, "crop size 560 x 720");
        check(pixel(out, 50, 50, 255, 0, 0), "picture layer stretched to its rectangle");
        check(pixel(out, 300, 200, 10, 20, 30), "the scene shows where no layer is");
        check(pixel(out, 10, 650, 255, 255, 255), "colour rectangle");
        check(pixel(out, 90, 350, 5, 10, 142), "half transparent colour rectangle blends");
        check(notes.empty(), "no notes for a complete cover");
        // a picture that is not there: a note, the rest still drawn
        cover.layers.push_back(layer(2, 0, 0, 10, 10, {1.f, 1.f, 1.f, 1.f}, "missing"));
        notes.clear();
        (void)mag::compose(cover, solid(1280, 720, 10, 20, 30), sources, &notes);
        check(notes.size() == 1, "a missing picture is noted");
        // the looked-up texture (the team logo): drawn when there is one, nothing without
        cover.layers = {layer(1, 360, 0, 560, 720), layer(5, 700, 100, 50, 25)};
        const auto bare = mag::compose(cover, solid(1280, 720, 10, 20, 30), sources);
        check(pixel(bare, 350, 110, 10, 20, 30), "no logo: the logo layer draws nothing");
        sources.looked_up = solid(4, 2, 0, 255, 0);
        const auto with_logo = mag::compose(cover, solid(1280, 720, 10, 20, 30), sources);
        check(pixel(with_logo, 350, 110, 0, 255, 0) && pixel(with_logo, 400, 110, 10, 20, 30), "the logo fills its rectangle");
    }
    // 2. a frame that is not 16:9 and not 720 lines: the centred 16:9 part, at the frame's resolution
    {
        mag::Cover cover;
        cover.layers = {layer(1, 0, 36, 1280, 648)};
        const auto out = mag::compose(cover, solid(1920, 1200, 1, 2, 3), {});
        check(out.width == 1920 && out.height == 972, "billboard crop of a 1920 x 1200 frame is 1920 x 972");
        cover.layers.push_back(layer(8, 0, 0, 640, 324));
        const auto sized = mag::compose(cover, solid(1920, 1200, 1, 2, 3), {});
        check(sized.width == 640 && sized.height == 324, "type 8 gives the output size");
    }
    // 3. text: left, right and centred lines, and the two run-time texts
    {
        const auto atlas = solid(8, 8, 255, 255, 255);
        const mag::Glyph cell{0.f, 0.f, 8.f, 8.f, 8.f, 0.f, -8.f}; // one 8 x 8 cell sitting on the baseline
        mag::Font font;
        font.atlas = &atlas; font.scale_x = font.scale_y = 1.f / 8.f; font.ascent = 8.f;
        font.glyph = [&](char32_t code) -> const mag::Glyph* { return code == U' ' ? nullptr : &cell; };
        mag::Sources sources;
        sources.font = [&](std::uint32_t) { return &font; };
        sources.text6 = U"TEAM";
        sources.text7 = U"ME";
        mag::Cover cover;
        auto left = layer(4, 100, 100, 20, 20, {1.f, 0.f, 0.f, 1.f}, "AB");   // 2 glyphs of 20: x 100..140
        auto right = layer(7, 600, 200, 20, 20, {0.f, 1.f, 0.f, 1.f});         // "ME" right of 600: x 560..600
        right.word2 = 2;
        auto centre = layer(6, 640, 300, 10, 10, {0.f, 0.f, 1.f, 1.f});        // "TEAM" centred on 640: x 620..660
        centre.word2 = 3;
        cover.layers = {left, right, centre};
        const auto out = mag::compose(cover, solid(1280, 720, 0, 0, 0), sources);
        check(pixel(out, 110, 110, 255, 0, 0) && pixel(out, 135, 115, 255, 0, 0) && pixel(out, 145, 110, 0, 0, 0), "left text starts at x");
        check(pixel(out, 570, 210, 0, 255, 0) && pixel(out, 595, 210, 0, 255, 0) && pixel(out, 605, 210, 0, 0, 0), "right text ends at x");
        check(pixel(out, 625, 305, 0, 0, 255) && pixel(out, 655, 305, 0, 0, 255) && pixel(out, 615, 305, 0, 0, 0), "centred text straddles x");
        // 270 degrees: the line runs up from (x, y)
        auto up = layer(4, 300, 500, 20, 20, {1.f, 1.f, 0.f, 1.f}, "AB");
        up.rotation = 270.f;
        cover.layers = {up};
        const auto turned = mag::compose(cover, solid(1280, 720, 0, 0, 0), sources);
        check(pixel(turned, 310, 480, 255, 255, 0) && pixel(turned, 310, 465, 255, 255, 0) && pixel(turned, 310, 510, 0, 0, 0), "270 degree text runs upward");
    }
    // 4. the user's game: the cover classes of sub_8264ECE8 and a challenge's own layers
    if (argc > 1) {
        try {
            const skate3::assets::ChallengeDb db(std::filesystem::path(argv[1]) / "big" / "db.big");
            const auto* vault = db.vault("data/db/skatercollections");
            check(vault != nullptr, "skatercollections vault");
            if (vault) {
                const auto thrasher = mag::read_cover(*vault, "photo_univ_04", true);
                check(thrasher && thrasher->page == 1, "photo_univ_04 is the Thrasher single page (1)");
                check(thrasher && thrasher->layers.size() >= 2 && thrasher->layers[0].type == 1 && thrasher->layers[1].type == 2 &&
                      thrasher->layers[1].text == "magazine_photo_univ_04", "photo_univ_04: crop, then its page picture");
                const auto full = mag::read_cover(*vault, "photo_univ_05", true);
                check(full && mag::picker_layout(full->page) == 1 && mag::picker_layout(mag::read_cover(*vault, "photo_dwtn_01", true)->page) == 2 &&
                          mag::picker_layout(mag::read_cover(*vault, "photo_anyw_01", true)->page) == 0 && mag::picker_layout(-1) == 0,
                      "the picker's layout: a single page darkens the thirds, a spread and a billboard do not");
                check(full && full->page == 0, "photo_univ_05 is a full page (0)");
                const auto sbm = mag::read_cover(*vault, "photo_indu_06", true);
                check(sbm && sbm->page == 2, "photo_indu_06 is the SBM single page (2)");
                const auto wide = mag::read_cover(*vault, "photo_dwtn_01", true), standard = mag::read_cover(*vault, "photo_dwtn_01", false);
                check(wide && wide->page == 4 && standard && standard->page == 3, "photo_dwtn_01 is a two page spread (3 / 4 widescreen)");
                const auto board = mag::read_cover(*vault, "photo_anyw_01", true);
                check(board && board->page == 6 && board->layers.size() == 6, "photo_anyw_01 is a billboard (6 widescreen) with the billboard's six layers");
                check(!mag::read_cover(*vault, "team_profile", true), "team_profile is not a cover");
                check(!mag::read_cover(*vault, "photo_univ_07", true), "photo_univ_07 has no cover record");
            }
        } catch (const std::exception& error) {
            std::printf("FAIL game data: %s\n", error.what());
            ++failures;
        }
    }
    std::printf("magazine cover: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
