// Console: which indicator spline GUIDs exist in the user's visual_indicators_sk82.rx2 (miscload.big). Never starts the game.
// Usage: skate3_indicator_spline_check BIG_DIR GUID_HEX ...
#include "indicator_spline.hpp"
#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage: %s BIG_DIR GUID_HEX ...\n", argv[0]); return 2; }
    for (int a = 2; a < argc; ++a) {
        const auto guid = std::stoull(argv[a], nullptr, 16);
        try {
            const auto s = skate3::viewer::load_indicator_spline(argv[1], guid);
            std::printf("%016llX %s\n", static_cast<unsigned long long>(guid), s ? (std::to_string(s->segments) + " segments, flags " + std::to_string(s->flags)).c_str() : "not found");
        } catch (const std::exception& e) { std::printf("%016llX FAIL %s\n", static_cast<unsigned long long>(guid), e.what()); }
    }
    return 0;
}
