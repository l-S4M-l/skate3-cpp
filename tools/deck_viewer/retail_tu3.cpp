// SPDX-License-Identifier: GPL-3.0-only
// ==== xex reader ==== The TU3 image the game reads its executable-only tables from (stats definitions, crossbar and
// scoring tables, the scorable / music lists, the water colours): the player's own default.xex with the TU3 update
// applied by the in-repo XEX2 reader (xex/, research/XEX_READER.md). Nothing is converted or written.
#include "skate3/io/long_path.hpp"
#include "retail_tu3.hpp"
#include "skate3/assets/stfs_package.hpp"
#include "skate3/xex/xex_image.hpp"
#include <iterator>
#include <stdexcept>
#include <string>

namespace skate3::viewer {
namespace {
std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    skate3::io::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("TU3: cannot open " + path.string());
    return skate3::io::read_rest(input); // 64 KB reads (research/PERFORMANCE.md)
}
}
std::vector<std::uint8_t> load_tu3_image(const std::filesystem::path& xex, const std::filesystem::path& update) {
    if (!skate3::io::is_regular_file(xex)) throw std::runtime_error("TU3: default.xex missing");
    auto patch = read_file(update);
    if (assets::StfsPackage::looks_like(patch)) {
        const assets::StfsPackage package(std::move(patch));
        const auto* entry = package.find("default.xexp");
        if (!entry) throw std::runtime_error("TU3: default.xexp missing from the update package");
        patch = package.read(*entry);
    }
    if (!xex::looks_like_xex2(patch)) throw std::runtime_error("TU3: invalid default.xexp header");
    auto mapped = xex::map_xex(read_file(xex), patch);
    if (mapped.base_address != 0x82000000u || mapped.bytes.size() < 0x1044000u)
        throw std::runtime_error("TU3: unsupported executable layout");
    return std::move(mapped.bytes);
}
}
