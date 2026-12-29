#pragma once
#include "skate3/assets/skate_map.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
namespace skate3::assets {
// Decode original Xenos DXT5 UI textures (format 20) to RGBA8 mip 0; `only`: just the one of this name (the others may have other formats).
std::vector<SkateTexture> decode_rx2_ui_textures(std::span<const std::uint8_t> rx2,
                                                  std::string source_name = {}, std::string_view only = {});
// Decode mip 0 of the RX2 texture whose reference name is `name` (e.g.
// "board_occlusion.Texture") when it is Xenos k_5_6_5 (format 4). Tiling and
// the 8in16 endian follow the fetch constant; channels use R = bits 11..15
// (rx2_parser.py convention, INFERRED for Xenos). nullopt if no such texture.
std::optional<SkateTexture> decode_rx2_rgb565_texture(std::span<const std::uint8_t> rx2, std::string_view name);
// Mip 0 of the named texture for the formats the visual-indicator textures use (content/textures/vitextures.rx2):
// k_5_6_5 (4), k_8_8_8_8 (6, A in the high byte of the 32-bit word, INFERRED: matches the decoded gradients)
// and DXT5 (20). nullopt if no such texture.
std::optional<SkateTexture> decode_rx2_texture(std::span<const std::uint8_t> rx2, std::string_view name);
}
