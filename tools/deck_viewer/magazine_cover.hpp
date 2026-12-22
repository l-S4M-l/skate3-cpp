// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== the magazine / billboard picture of a cover photo challenge.
//
// TU3: the photo picker's confirm (sub_82617FE8) asks whether the challenge is a cover (sub_8264EB48 || sub_8264EC18)
// and pushes FE state 69 FrontEndState_MagazinePromo with the cover CLASS of sub_8264ECE8. That state has the render
// thread draw the challenge's "photo effect layers" over the captured 1280 x 720 scene frame (sub_827E1F58 ->
// sub_827E2020), cut the crop rectangle out (sub_827E2C48) and register the result as the picture the movie
// screens/mags_promo/mags_promo loads. Evidence: session notes magazine-cover-report.md, magazine-layers-report.md;
// research/CAREER_STORY.md section 37.
//
// Everything is read from the game at run time: the Attrib class `photo_effects` of db.big's skatercollections vault
// (the collection named like the challenge), its layer array, and the overlay pictures of fedynamic.big
// (data/fe/source/images/magazine/<name>.rx2).
#pragma once
#include "skate3/assets/attrib_vlt.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::viewer::magazine {

// One Sk8::Render::PhotoEffectLayer (64 bytes, big-endian): +0 type, +4 / +8 two words (text: font, alignment),
// +12 shadow byte, +16 x, y, w, h in the 1280 x 720 frame, +32 r, g, b, a, +48 text pointer, +52 rotation (degrees).
// Types (sub_827E2020): 1 crop rectangle, 2 picture by name, 3 colour rectangle, 4 text, 5 a looked-up texture,
// 6 / 7 the two run-time texts, 8 output size, 0 nothing.
struct Layer {
    int type{};
    std::uint32_t word1{}, word2{};
    bool shadow{};
    float x{}, y{}, w{}, h{};
    std::array<float, 4> colour{};
    std::string text;
    float rotation{};
};

// `page` = the movie's SetState: 0 FullPage, 1 Thrasher, 2 SBM, 3 / 4 two page standard / widescreen, 5 / 6 billboard
// standard / widescreen (sub_8264ECE8: the first ancestor found, in that order; the widescreen byte adds 1).
struct Cover {
    int page = -1;
    std::string family; // the ancestor that gave the page ("magazine_twopage" ...)
    std::vector<Layer> layers;
};

inline constexpr std::uint64_t kLayersField = 0x0D381BFD790DB130ull; // photo_effects: the PhotoEffectLayer array

// The cover of a challenge, or nothing when the challenge has no photo_effects collection below `magazine` or
// `billboard` (then the picker's confirm is the plain continue, sub_826181C8).
// The picker's camera under the sticks. RECOVERED: FrontEndState_PhotoSelect's update 0x82617230 posts cMsgNISPhotoAvatarMove with both
// left stick axes x -0.4 when one is past 0.2, and cMsgNISPhotoAdjustLens with the right stick x -0.2; the photo camera (vtable
// 0x823128F0) adds them up in degrees, the turn held to +-30 (0x8282A250) and the lens to +-10 (0x828378B8). 0x826738FC turns the eye
// about the look-at point (positive: anticlockwise seen from above / downwards), 0x82676E48 adds the lens to the field of view.
struct PickerCamera {
    float turn = 0.f, drop = 0.f, lens = 0.f; // degrees
    void sticks(float left_x, float left_y, float right_y, float ticks) { // axes -1..1, `ticks` = 60 Hz game ticks passed
        const auto past = [](float v) { return v > .2f || v < -.2f; };
        if (past(left_x) || past(left_y)) { turn = std::clamp(turn - .4f * left_x * ticks, -30.f, 30.f); drop = std::clamp(drop - .4f * left_y * ticks, -30.f, 30.f); }
        if (past(right_y)) lens = std::clamp(lens - .2f * right_y * ticks, -10.f, 10.f);
    }
};
// Mission.GetChallengePhotoLayout: which part of the shot the page keeps, so the picker darkens the rest (the movie's wide_singlepage
// frame: the left and right thirds). RECOVERED (0x825C0338 -> 0x826186D8): the challenge's record below `magazine` (0x8264EB48) and its
// page class; +3 on a 4:3 screen (HOST: the port is widescreen). A billboard and a photo without a page keep the whole shot.
inline int picker_layout(int page) { return page < 0 || page > 4 ? 0 : page <= 2 ? 1 : 2; }
inline std::optional<Cover> read_cover(const assets::AttribDatabase& db, std::string_view challenge, bool widescreen) {
    const auto* collection = db.find_collection("photo_effects", challenge);
    if (!collection) return std::nullopt;
    const auto chain = db.inheritance_chain(*collection);
    const auto below = [&](std::string_view ancestor) {
        const auto key = assets::attrib_hash64(ancestor);
        return std::any_of(chain.begin(), chain.end(), [&](const assets::AttribCollection* link) { return link->key == key; });
    };
    if (!below("magazine") && !below("billboard")) return std::nullopt;
    Cover cover;
    static constexpr std::array<std::pair<std::string_view, int>, 5> kClasses{{{"magazine_singlepage_fullpage", 0},
        {"magazine_singlepage_thrasher", 1}, {"magazine_singlepage_sbm", 2}, {"magazine_twopage", 3}, {"billboard", 5}}};
    cover.page = 0; // sub_8264ECE8 falls through to 0
    for (const auto& [name, page] : kClasses)
        if (below(name)) { cover.page = page >= 3 && widescreen ? page + 1 : page; cover.family = std::string(name); break; }
    if (const auto field = db.resolve_field(*collection, kLayersField); field && field->value && field->value->array)
        for (const auto& item : field->value->array->items) {
            if (item.size() < 56) continue;
            const auto word = [&](std::size_t at) { return std::uint32_t(item[at]) << 24 | std::uint32_t(item[at + 1]) << 16 | std::uint32_t(item[at + 2]) << 8 | std::uint32_t(item[at + 3]); };
            const auto real = [&](std::size_t at) { const std::uint32_t bits = word(at); float value; std::memcpy(&value, &bits, 4); return value; };
            Layer layer;
            layer.type = static_cast<int>(word(0));
            layer.word1 = word(4); layer.word2 = word(8);
            layer.shadow = item[12] != 0;
            layer.x = real(16); layer.y = real(20); layer.w = real(24); layer.h = real(28);
            layer.colour = {real(32), real(36), real(40), real(44)};
            if (const auto pointer = word(48)) layer.text = field->value->heap_string(pointer);
            layer.rotation = real(52);
            cover.layers.push_back(std::move(layer));
        }
    return cover;
}

// An RGBA8 picture, rows top down.
struct Picture {
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> rgba;
    bool empty() const { return width == 0 || height == 0 || rgba.size() < std::size_t(width) * height * 4; }
};

// A bitmap font for the text layers: glyph cells of an atlas picture, laid out as the front end lays its text
// (AptRenderer: glyph pixels x text height x the fe_fonts row's ScaleX / ScaleY, the line's baseline one ascent below
// its top, the row's OffsetX / OffsetY added).
struct Glyph { float u{}, v{}, width{}, height{}, advance{}, x_offset{}, y_offset{}; }; // atlas pixels
struct Font {
    const Picture* atlas{};
    float scale_x{}, scale_y{};   // glyph pixel -> frame pixel, per unit of text height
    float offset_x{}, offset_y{}; // in glyph pixels
    float ascent{};               // glyph pixels
    std::function<const Glyph*(char32_t)> glyph;
};

struct Sources {
    std::function<std::optional<Picture>(std::string_view name)> image; // type 2: data/fe/source/images/magazine/<name>.rx2
    std::optional<Picture> looked_up;                                    // type 5's texture (none: the layer draws nothing)
    std::u32string text6, text7;                                         // the run-time texts of types 6 / 7
    std::function<const Font*(std::uint32_t word1)> font;                // the font of a text layer
};

namespace detail {
inline std::array<float, 4> sample(const Picture& p, float u, float v) { // bilinear, clamped; u, v in pixels
    const float x = std::clamp(u - 0.5f, 0.f, float(p.width - 1)), y = std::clamp(v - 0.5f, 0.f, float(p.height - 1));
    const auto x0 = static_cast<std::uint32_t>(x), y0 = static_cast<std::uint32_t>(y);
    const auto x1 = (std::min)(x0 + 1, p.width - 1), y1 = (std::min)(y0 + 1, p.height - 1);
    const float fx = x - float(x0), fy = y - float(y0);
    std::array<float, 4> out{};
    const auto at = [&](std::uint32_t px, std::uint32_t py, std::size_t c) { return float(p.rgba[(std::size_t(py) * p.width + px) * 4 + c]); };
    for (std::size_t c = 0; c < 4; ++c)
        out[c] = (at(x0, y0, c) * (1 - fx) + at(x1, y0, c) * fx) * (1 - fy) + (at(x0, y1, c) * (1 - fx) + at(x1, y1, c) * fx) * fy;
    return out;
}
// Alpha-blends a quad onto `canvas`: the quad's corner `origin` and its two edge vectors `ax` (along u) and `ay` (along
// v), in canvas pixels; the source cell (u0, v0)-(u1, v1) of `source` in source pixels (no source: the plain `tint`).
inline void blend_quad(Picture& canvas, const Picture* source, std::array<float, 4> cell, std::array<float, 2> origin,
                       std::array<float, 2> ax, std::array<float, 2> ay, std::array<float, 4> tint) {
    const float det = ax[0] * ay[1] - ax[1] * ay[0];
    if (canvas.empty() || std::fabs(det) < 1e-6f || (source && source->empty())) return;
    float min_x = origin[0], max_x = origin[0], min_y = origin[1], max_y = origin[1];
    for (const auto& corner : {std::array<float, 2>{origin[0] + ax[0], origin[1] + ax[1]}, std::array<float, 2>{origin[0] + ay[0], origin[1] + ay[1]},
                               std::array<float, 2>{origin[0] + ax[0] + ay[0], origin[1] + ax[1] + ay[1]}}) {
        min_x = (std::min)(min_x, corner[0]); max_x = (std::max)(max_x, corner[0]);
        min_y = (std::min)(min_y, corner[1]); max_y = (std::max)(max_y, corner[1]);
    }
    const int x0 = (std::max)(0, static_cast<int>(std::floor(min_x))), x1 = (std::min)(static_cast<int>(canvas.width), static_cast<int>(std::ceil(max_x)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor(min_y))), y1 = (std::min)(static_cast<int>(canvas.height), static_cast<int>(std::ceil(max_y)));
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const float dx = float(x) + 0.5f - origin[0], dy = float(y) + 0.5f - origin[1];
            const float s = (dx * ay[1] - dy * ay[0]) / det, t = (dy * ax[0] - dx * ax[1]) / det; // quad coordinates 0..1
            if (s < 0.f || s > 1.f || t < 0.f || t > 1.f) continue;
            std::array<float, 4> colour{255.f, 255.f, 255.f, 255.f};
            if (source) colour = sample(*source, cell[0] + (cell[2] - cell[0]) * s, cell[1] + (cell[3] - cell[1]) * t);
            const float alpha = std::clamp(colour[3] / 255.f * tint[3], 0.f, 1.f);
            if (alpha <= 0.f) continue;
            auto* pixel = &canvas.rgba[(std::size_t(y) * canvas.width + std::size_t(x)) * 4];
            for (std::size_t c = 0; c < 3; ++c)
                pixel[c] = static_cast<std::uint8_t>(std::clamp(float(pixel[c]) * (1.f - alpha) + colour[c] * std::clamp(tint[c], 0.f, 1.f) * alpha + 0.5f, 0.f, 255.f));
            pixel[3] = 255;
        }
}
inline Picture resized(const Picture& p, std::uint32_t width, std::uint32_t height) {
    Picture out{width, height, std::vector<std::uint8_t>(std::size_t(width) * height * 4, 255)};
    if (p.empty() || !width || !height) return out;
    for (std::uint32_t y = 0; y < height; ++y)
        for (std::uint32_t x = 0; x < width; ++x) {
            const auto c = sample(p, (float(x) + 0.5f) * float(p.width) / float(width), (float(y) + 0.5f) * float(p.height) / float(height));
            auto* pixel = &out.rgba[(std::size_t(y) * width + x) * 4];
            for (std::size_t k = 0; k < 4; ++k) pixel[k] = static_cast<std::uint8_t>(std::clamp(c[k] + 0.5f, 0.f, 255.f));
        }
    return out;
}
inline Picture cut(const Picture& p, int x, int y, int width, int height) {
    x = std::clamp(x, 0, static_cast<int>(p.width)); y = std::clamp(y, 0, static_cast<int>(p.height));
    width = std::clamp(width, 0, static_cast<int>(p.width) - x); height = std::clamp(height, 0, static_cast<int>(p.height) - y);
    Picture out{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), {}};
    out.rgba.resize(std::size_t(width) * height * 4);
    for (int row = 0; row < height; ++row)
        std::copy_n(&p.rgba[(std::size_t(y + row) * p.width + std::size_t(x)) * 4], std::size_t(width) * 4, &out.rgba[std::size_t(row) * width * 4]);
    return out;
}
} // namespace detail

// What compose() could not draw (a picture that is not in the archive, a text layer without a font ...).
using Notes = std::vector<std::string>;

// The composite of `frame` (the scene alone, any size) and the cover's layers, cut to the crop rectangle.
// The layers' 1280 x 720 frame is laid over the centred 16:9 part of `frame`; the result keeps the frame's resolution
// (HOST: TU3 composes into its own photo target), unless a type 8 layer gives an output size.
inline Picture compose(const Cover& cover, const Picture& frame, const Sources& sources, Notes* notes = nullptr) {
    using namespace detail;
    const auto note = [&](std::string text) { if (notes) notes->push_back(std::move(text)); };
    if (frame.empty()) return {};
    // the 16:9 part of the frame
    int width = static_cast<int>(frame.width), height = static_cast<int>(frame.height);
    if (width * 9 > height * 16) width = height * 16 / 9; else height = width * 9 / 16;
    Picture canvas = cut(frame, (static_cast<int>(frame.width) - width) / 2, (static_cast<int>(frame.height) - height) / 2, width, height);
    for (std::size_t i = 3; i < canvas.rgba.size(); i += 4) canvas.rgba[i] = 255;
    const float sx = float(canvas.width) / 1280.f, sy = float(canvas.height) / 720.f;
    std::optional<std::array<float, 4>> crop;
    std::optional<std::array<float, 2>> output;
    const auto text_layer = [&](const Layer& layer, const std::u32string& text) {
        if (text.empty()) return;
        const Font* font = sources.font ? sources.font(layer.word1) : nullptr;
        if (!font || !font->atlas || font->atlas->empty() || !font->glyph || font->scale_x <= 0.f || font->scale_y <= 0.f) { note("text layer without a font (word1 " + std::to_string(layer.word1) + ")"); return; }
        // TU3 827E41C0 hands the font (x, y) and the vector (w, h); w = h in every record. INFERRED (the cFont bodies were
        // not read): (w, h) is the glyph size, (x, y) the top left of the line, the rotation turns about (x, y).
        const float scale = (layer.w > 0.f ? layer.w : layer.h) * font->scale_x, scale_y = (layer.h > 0.f ? layer.h : layer.w) * font->scale_y;
        float advance = 0.f;
        for (const char32_t code : text) if (const auto* g = font->glyph(code)) advance += g->advance * scale;
        // word2: 2 RightText, 3 CenterText, else Text (left).
        const float start = layer.word2 == 2 ? -advance : layer.word2 == 3 ? -advance * 0.5f : 0.f;
        const float angle = layer.rotation * 3.14159265358979f / 180.f, cs = std::cos(angle), sn = std::sin(angle);
        const auto place = [&](float px, float py) { // layer space (pixels of the 1280 x 720 frame, origin at x, y) -> canvas
            return std::array<float, 2>{(layer.x + px * cs - py * sn) * sx, (layer.y + px * sn + py * cs) * sy};
        };
        const auto draw = [&](float shift, std::array<float, 4> colour) {
            float pen = start;
            for (const char32_t code : text) {
                const auto* g = font->glyph(code);
                if (!g) continue;
                const float gx = pen + (g->x_offset + font->offset_x) * scale + shift, gy = (font->ascent + g->y_offset + font->offset_y) * scale_y + shift;
                const float gw = g->width * scale, gh = g->height * scale_y;
                const auto o = place(gx, gy), right = place(gx + gw, gy), down = place(gx, gy + gh);
                if (gw > 0.f && gh > 0.f)
                    blend_quad(canvas, font->atlas, {g->u, g->v, g->u + g->width, g->v + g->height}, o, {right[0] - o[0], right[1] - o[1]}, {down[0] - o[0], down[1] - o[1]}, colour);
                pen += g->advance * scale;
            }
        };
        if (layer.shadow) draw(1.f, {0.f, 0.f, 0.f, layer.colour[3]}); // SetDrawShadow(+12): the front end's one-pixel black pass (HOST offset)
        draw(0.f, layer.colour);
    };
    for (const auto& layer : cover.layers) {
        const std::array<float, 2> origin{layer.x * sx, layer.y * sy}, ax{layer.w * sx, 0.f}, ay{0.f, layer.h * sy};
        switch (layer.type) {
        case 1: crop = std::array<float, 4>{layer.x, layer.y, layer.w, layer.h}; break;
        case 2:
            if (const auto picture = sources.image ? sources.image(layer.text) : std::nullopt; picture && !picture->empty())
                blend_quad(canvas, &*picture, {0.f, 0.f, float(picture->width), float(picture->height)}, origin, ax, ay, layer.colour);
            else note("picture not available: " + layer.text);
            break;
        case 3: blend_quad(canvas, nullptr, {}, origin, ax, ay, layer.colour); break;
        case 5:
            if (sources.looked_up && !sources.looked_up->empty())
                blend_quad(canvas, &*sources.looked_up, {0.f, 0.f, float(sources.looked_up->width), float(sources.looked_up->height)}, origin, ax, ay, layer.colour);
            break;
        case 4: {
            std::u32string text;
            for (const char c : layer.text) text.push_back(static_cast<char32_t>(static_cast<unsigned char>(c)));
            text_layer(layer, text);
            break;
        }
        case 6: text_layer(layer, sources.text6); break;
        case 7: text_layer(layer, sources.text7); break;
        case 8: output = std::array<float, 2>{layer.w, layer.h}; break;
        default: break;
        }
    }
    if (crop) canvas = cut(canvas, static_cast<int>(std::lround((*crop)[0] * sx)), static_cast<int>(std::lround((*crop)[1] * sy)),
                           static_cast<int>(std::lround((*crop)[2] * sx)), static_cast<int>(std::lround((*crop)[3] * sy)));
    if (output && (*output)[0] >= 1.f && (*output)[1] >= 1.f)
        canvas = resized(canvas, static_cast<std::uint32_t>((*output)[0]), static_cast<std::uint32_t>((*output)[1]));
    return canvas;
}

inline Picture fit(const Picture& p, std::uint32_t width, std::uint32_t height) { return detail::resized(p, width, height); }

} // namespace skate3::viewer::magazine
