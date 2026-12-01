// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== world streaming ==== the game's own texture data for character / board bundles (.s3skater + .s3matx), which store their
// textures as decoded RGBA: each texture is matched to the createacharacter texture it was decoded from and gets that texture's
// stored data (SkateTexture::original: DXT / 565 / 8888 with its mips, xenos_texture.hpp) in place of the RGBA, as the district
// textures do (research/WORLD_STREAMING_TEXTURES.md 10).
//
// Matching (no provenance is stored in the bundles): a material "Retail_<slot>" can only use textures of that cas_db slot, so the
// candidates are the textures the cas_db recipe binds to that slot's model materials (CasDbMaterial::textures) on the matching
// channel (the bundle albedo and map kind 5: diffuse; 6 normal; 7 specular; 8 alpha; 9 decal; the HOST maps' kinds 1-3 are
// derived and not tried). A candidate is taken only when its stored level 0 decodes to exactly the bundle's RGBA (same size, every byte), so a
// texture the bundle changed (composited, tinted, resized, a HOST map) keeps its RGBA. CAS bundles keep their rows top-down: the
// originals are not flipped.
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/skater_model.hpp"

#include <cstddef>
#include <span>
#include <string_view>
#include <string>
#include <vector>

namespace skate3::assets {

struct CasOriginalStats {
    std::size_t textures = 0;      // bundle textures looked at (1 x 1 placeholders and kind 4 / 10 profiles skipped)
    std::size_t matched = 0;       // given their original
    std::size_t candidates = 0;    // candidate RX2 files read
    std::size_t decoded = 0;       // candidates of the right size decoded for the comparison
    std::uint64_t rgba_bytes = 0, original_bytes = 0; // the matched textures' RGBA (level 0) and stored bytes (all levels)
    std::size_t memo = 0;          // HOST (loading times): textures whose result an earlier load of this process had already found
    double ms = 0;
    std::vector<std::string> unmatched; // "<material> <channel> <w>x<h>"
};

// Matches the model's material albedo textures and the maps' textures (either may be null); the RGBA of a matched texture is
// released. Thread-safe for distinct models. Never throws for a texture that does not match (it keeps its RGBA).
CasOriginalStats attach_cas_originals(const CasSources&, SkaterModel* model, std::vector<MaterialMap>* maps);

// The same for bundles from the other character archives (marquee.big: pros and AI skaters; livingworld.big: pedestrians and
// vehicles): a texture whose name carries its id ("Rostral_00001f3303e38818_diffuse", the living-world converters) has that
// data/content/<kind>/texture/0x<id>.rx2 as its candidate; else the candidates are the texture references of the character's own
// part models, data/content/<kind>/model/<character>/<slot>/*.rx2 (`character`: the bundle's name, e.g. chris_cole). Same exact
// level-0 rule.
CasOriginalStats attach_archive_originals(std::span<const BigArchive* const> archives, std::string_view character, SkaterModel* model,
                                          std::vector<MaterialMap>* maps);

} // namespace skate3::assets
