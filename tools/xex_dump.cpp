// SPDX-License-Identifier: GPL-3.0-only
// skate3_xex_dump GAME_DIRECTORY OUTPUT.bin: maps GAME_DIRECTORY/default.xex with GAME_DIRECTORY/default.xexp (the TU3
// update, when present) through the in-repo XEX2 reader (xex/, research/XEX_READER.md) and writes the image. The build's
// TU3 code generation reads it (tools/setup/generate_tu3_code.py). The guest code is never run.
#include "skate3/io/long_path.hpp"
#include "skate3/xex/xex_image.hpp"
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    skate3::io::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path.string());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "Usage: skate3_xex_dump GAME_DIRECTORY OUTPUT.bin\n");
        return 2;
    }
    try {
        const std::filesystem::path directory = argv[1];
        const auto xex = read_file(directory / "default.xex");
        std::vector<std::uint8_t> patch;
        if (skate3::io::is_regular_file(directory / "default.xexp")) patch = read_file(directory / "default.xexp");
        const auto image = skate3::xex::map_xex(xex, patch);
        skate3::io::ofstream output(std::filesystem::path(argv[2]), std::ios::binary);
        output.write(reinterpret_cast<const char*>(image.bytes.data()), static_cast<std::streamsize>(image.bytes.size()));
        if (!output) throw std::runtime_error(std::string("cannot write ") + argv[2]);
        std::printf("IMAGE_DUMP base=%x size=%zx\n", image.base_address, image.bytes.size());
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "skate3_xex_dump: %s\n", error.what());
        return 1;
    }
}
