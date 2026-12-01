// SPDX-License-Identifier: GPL-3.0-only
// skate3_retail_cache_build GAME_BIG_DIR OUT_DIR [TU3_IMAGE]: builds the retail cache (skate3/retail_cache.hpp) into OUT_DIR,
// the same files the game builds at startup, plus retail-water.s3water when a mapped TU3 image is given. The build runs it
// to make the tests' inputs from the player's own game files (tools/retail_cache/CMakeLists.txt, research/DEV_SETUP.md).
#include "skate3/retail_cache.hpp"
#include "skate3/io/long_path.hpp"

#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

int main(int argc, char** argv) {
    try {
        if (argc != 3 && argc != 4) {
            std::cerr << "Usage: skate3_retail_cache_build GAME_BIG_DIR OUT_DIR [TU3_IMAGE]\n";
            return 2;
        }
        const auto p = skate3::retail_cache::ensure(argv[1], argv[2], std::cout);
        if (argc == 4) {
            skate3::io::ifstream in(argv[3], std::ios::binary);
            const std::vector<std::uint8_t> image(std::istreambuf_iterator<char>(in), {});
            if (!skate3::retail_cache::write_water(image, p.root / "retail-water.s3water"))
                throw std::runtime_error("the TU3 image has not the recorded water tables");
        }
        std::cout << "RETAIL_CACHE ready: " << p.root.string() << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "RETAIL_CACHE ERROR " << e.what() << '\n';
        return 1;
    }
}
