// SPDX-License-Identifier: GPL-3.0-only
// ==== visual indicators ==== one location indicator as TU3 draws it (RECOVERED, research/CHALLENGE_SIGNUP_CHARACTERS.md 6-7 and
// research/PARTY_PLAY.md 8): VDWriter::AddLocationRibbon -> VIPresentation (0x827AEF08) -> SplineIndicator::SetLocalToWorldMatrix
// 0x827B14E0 / Update 0x827B1B70 (the ribbon_indicator's visualindicators settings: i_clipvalues fade, half-width, intensity,
// crossed strips) / Render 0x827B2200, drawn by spline_defaultVS; 0x827AFC80 draws every back (darken) pass, then every front
// (default) pass. Used by the career sign-up emblems, a challenge's markers and Party Play's (tools/deck_viewer/main.cpp).
// Needs park_editor_host.hpp (RibbonSettings, ribbon_depth_stencil) and indicator_spline.hpp before it.
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace location_ribbon {

inline constexpr std::uint64_t kDefault = 0xD7EDBD362D7D2152ull; // attrib_hash64("default")
using Textures = std::pair<std::uint32_t, std::uint32_t>;        // a ribbon_spline_colour's front and back

// The shape and style of one ribbon_indicator collection (class 0x3297556BECB605E2): its ribbon_spline's spline guid (class
// 0xFB5FDAB5DC2BD228 field 0x1AFE1B981FB92727, a record of visual_indicators_sk82.rx2), its visualindicators settings and its
// Offset (along the axes of the place it stands at: VDReader::ReadData 0x827ABA64).
struct Style {
    std::uint64_t spline = 0;
    park_editor::RibbonSettings ribbon;
    std::array<float, 3> offset{};
    bool valid = false;
};
inline Style style_of(const skate3::assets::AttribDatabase& db, std::uint64_t ribbon_indicator) {
    Style s;
    const auto* indicator = db.find_collection(0x3297556BECB605E2ull, ribbon_indicator);
    if (!indicator) return s;
    const auto refspec = [&](const skate3::assets::AttribCollection& c, std::uint64_t field) -> std::uint64_t {
        const auto f = db.resolve_field(c, field);
        return f && f->value && f->value->raw.size() >= 24 ? f->value->refspec().key : 0;
    };
    s.ribbon = park_editor::ribbon_settings_of(db, *indicator);
    if (const auto spline_key = refspec(*indicator, 0x8D090C8B5931547Aull))
        if (const auto* spline = db.find_collection(0xFB5FDAB5DC2BD228ull, spline_key))
            if (const auto f = db.resolve_field(*spline, 0x1AFE1B981FB92727ull); f && f->value && f->value->raw.size() >= 8)
                for (std::size_t b = 0; b < 8; ++b) s.spline = s.spline << 8 | f->value->raw[b];
    if (const auto f = db.resolve_field(*indicator, skate3::assets::attrib_hash64("Offset")); f && f->value && f->value->raw.size() >= 12)
        for (std::size_t k = 0; k < 3; ++k) {
            const auto& raw = f->value->raw;
            s.offset[k] = std::bit_cast<float>(std::uint32_t{raw[4 * k]} << 24 | std::uint32_t{raw[4 * k + 1]} << 16 |
                                               std::uint32_t{raw[4 * k + 2]} << 8 | raw[4 * k + 3]);
        }
    s.valid = s.spline != 0 && s.ribbon.valid;
    return s;
}
// One ribbon_indicator's style and shape, each read once.
struct Look {
    Style style;
    std::optional<skate3::viewer::IndicatorSplineTu3> shape;
};
inline const Look& look_of(const skate3::assets::AttribDatabase& db, const std::filesystem::path& big_dir, std::uint64_t ribbon_indicator) {
    static std::map<std::uint64_t, Look> looks;
    const auto [it, first] = looks.try_emplace(ribbon_indicator);
    auto& look = it->second;
    if (!first) return look;
    look.style = style_of(db, ribbon_indicator);
    try { if (look.style.spline) look.shape = skate3::viewer::load_indicator_spline(big_dir, look.style.spline); } catch (const std::exception&) {}
    std::cout << "MISSION_INDICATOR ribbon_indicator " << std::hex << ribbon_indicator << " spline " << look.style.spline << std::dec << ": "
              << (look.shape ? std::to_string(look.shape->segments) + " segments, flags " + std::to_string(look.shape->flags) : std::string("no shape"))
              << ", style " << (look.style.ribbon.valid ? "valid" : "missing") << std::endl;
    return look;
}

// The frame's location indicators: one SplineBlock each, their back (darken) and front (default) strips.
struct Frame {
    float far_scale = 1.f; // 10 in a skate.Park (0x827B1B70, RenderMan +0x34786)
    std::vector<skate3::render::SplineBlock> blocks;
    std::vector<skate3::render::RibbonVertex> back_v, front_v;
    std::vector<skate3::render::RibbonBatch> back_b, front_b;

    // `axes[i]`: the shape's local axis i in world space; `at`: its world position.
    void add(const skate3::viewer::IndicatorSplineTu3& spline, const park_editor::RibbonSettings& rs, const float axes[3][3],
             const std::array<float, 3>& at, std::uint32_t colour_texture, std::uint32_t background_texture) {
        skate3::render::SplineBlock block;
        for (std::size_t k = 0; k < 3; ++k) {
            block.mat_world[k][0] = axes[0][k]; block.mat_world[k][1] = axes[1][k]; block.mat_world[k][2] = axes[2][k];
            block.mat_world[k][3] = at[k];
        }
        block.intensity[0] = rs.intensity[0]; block.intensity[1] = rs.intensity[1];
        const float clip[4]{rs.graph[0], rs.graph[1] - rs.graph[0], rs.graph[2], rs.graph[3] * far_scale - rs.graph[2]}; // i_clipvalues
        for (std::size_t k = 0; k < 4; ++k) block.clip_values[k] = clip[k];
        const float w = rs.half_width;
        const float offsets[6][3]{{0.f, 0.f, -w}, {0.f, 0.f, w}, {0.f, -w, 0.f}, {0.f, w, 0.f}, {-w, 0.f, 0.f}, {w, 0.f, 0.f}};
        for (std::size_t k = 0; k < 6; ++k) for (std::size_t a = 0; a < 3; ++a) block.pos_offset[k][a] = offsets[k][a];
        for (std::size_t i = 0; i < spline.control_points.size() && i < 71; ++i)
            for (std::size_t a = 0; a < 4; ++a) block.cp[i][a] = block.cp[71 + i][a] = spline.control_points[i][a];
        const auto block_index = static_cast<std::uint32_t>(blocks.size());
        blocks.push_back(block);
        const auto rebuilt = skate3::viewer::indicator_spline_tu3_stream(spline, rs.samples);
        const auto& vertices = rebuilt ? *rebuilt : spline.vertices;
        const auto depth_stencil = park_editor::ribbon_depth_stencil(0, false);
        const std::uint32_t strips = rs.cross ? 3u : 1u;
        const auto stream = [&](std::uint32_t texture, std::vector<skate3::render::RibbonVertex>& out,
                                std::vector<skate3::render::RibbonBatch>& batches, skate3::render::RibbonProgram program) {
            skate3::render::RibbonBatch batch;
            batch.first_vertex = static_cast<std::uint32_t>(out.size());
            for (const auto& v : vertices) {
                skate3::render::RibbonVertex x;
                x.position[0] = v[0]; x.position[1] = v[1]; x.position[2] = v[2]; x.texture = texture;
                out.push_back(x);
            }
            batch.vertex_count = static_cast<std::uint32_t>(out.size()) - batch.first_vertex;
            batch.program = program; batch.depth_stencil = depth_stencil; batch.spline_block = block_index;
            for (int chunk = 0; chunk < rs.chunks; ++chunk)
                for (std::uint32_t s = 0; s < strips; ++s) { batch.strip = s; batches.push_back(batch); }
        };
        stream(background_texture, back_v, back_b, skate3::render::RibbonProgram::spline_darken);
        stream(colour_texture, front_v, front_b, skate3::render::RibbonProgram::spline_default);
    }
    // A location ribbon at a place (its matrix' rows): the shape's centre stands there, moved by the Offset (0x827B14E0: InitFromSplineHeader has
    // taken the centre off); a billboard (flag bit 0) turns to the camera (SplineIndicator::Cull 0x827B1A00). `forward`: the camera's.
    void place(const Look& look, const std::array<float, 16>& m, const std::array<float, 3>& forward, const Textures& textures) {
        if (!look.style.valid || !look.shape || look.shape->control_points.empty()) return;
        float axes[3][3]{{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}};
        std::array<float, 3> at{m[12], m[13], m[14]};
        for (std::size_t i = 0; i < 3; ++i) for (std::size_t k = 0; k < 3; ++k) at[k] += look.style.offset[i] * axes[i][k];
        if (look.shape->flags & 1u) skate3::viewer::billboard_axes(axes, forward[0], forward[1], forward[2]);
        add(*look.shape, look.style.ribbon, axes, at, textures.first, textures.second);
    }
    // A line of a challenge's arena (world axes): always the `default` look, whatever its record names (VDWriter::AddSplineInfo 0x827AA288,
    // UpdateCustomizedSplines 0x827AE9C8).
    void line(const skate3::viewer::IndicatorSplineTu3& spline, const Look& look, const Textures& textures) {
        if (!look.style.ribbon.valid || spline.control_points.empty()) return;
        const float axes[3][3]{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}};
        add(spline, look.style.ribbon, axes, {spline.centre[0], spline.centre[1], spline.centre[2]}, textures.first, textures.second);
    }
    // 0x827AFC80: every back (darken) pass, then every front (default) pass.
    void append_to(std::vector<skate3::render::RibbonVertex>& ribbon, std::vector<skate3::render::RibbonBatch>& batches) const {
        const auto base_back = static_cast<std::uint32_t>(ribbon.size());
        ribbon.insert(ribbon.end(), back_v.begin(), back_v.end());
        for (auto b : back_b) { b.first_vertex += base_back; batches.push_back(b); }
        const auto base_front = static_cast<std::uint32_t>(ribbon.size());
        ribbon.insert(ribbon.end(), front_v.begin(), front_v.end());
        for (auto b : front_b) { b.first_vertex += base_front; batches.push_back(b); }
    }
};

} // namespace location_ribbon
