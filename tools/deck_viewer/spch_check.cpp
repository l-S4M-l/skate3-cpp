// SPDX-License-Identifier: GPL-3.0-only
// skate3_spch_check: read-only check of the speech projects' event databases and banks (spch_speech.hpp) against the
// game's own archives. Prints counts, and for a mission speech id the sentence drawn and each sample's decode result.
// Never writes game bytes.
//
//   skate3_spch_check <data dir> [--language english] [--mission ID [--parm INDEX:MASK ...] [--draws N]]
#include "spch_speech.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

using namespace skate3::viewer;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: skate3_spch_check <data dir> [--language english] [--mission ID [--parm INDEX:MASK ...] [--draws N]]\n");
        return 2;
    }
    const std::filesystem::path data = argv[1];
    std::string language = "english";
    int mission = -1, draws = 3;
    std::vector<std::uint32_t> parameters(8, 0u);
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--language" && i + 1 < argc) language = argv[++i];
        else if (arg == "--mission" && i + 1 < argc) mission = std::atoi(argv[++i]);
        else if (arg == "--draws" && i + 1 < argc) draws = std::atoi(argv[++i]);
        else if (arg == "--parm" && i + 1 < argc) {
            const std::string spec = argv[++i];
            const auto colon = spec.find(':');
            if (colon == std::string::npos) continue;
            const auto index = static_cast<std::size_t>(std::atoi(spec.substr(0, colon).c_str()));
            if (index < parameters.size()) parameters[index] = static_cast<std::uint32_t>(std::strtoul(spec.substr(colon + 1).c_str(), nullptr, 0));
        }
    }
    int failed = 0;
    std::mt19937 random(12345u);
    for (const char* project : {"cameraman", "announcer", "livingworld", "maincast"}) {
        try {
            const spch_speech::Project p(data / "audio" / language / (std::string(project) + "speech.big"), project);
            std::printf("SPCH %s: %zu events, %zu banks, %zu mission ids\n", project, p.events(), p.banks(), p.missions());
            if (mission < 0) continue;
            const auto events = p.events_of(mission);
            if (events.empty()) continue;
            for (const auto id : events)
                if (const auto* e = p.event(id)) std::printf("  mission %d -> event %u: %zu sentences, %zu row contexts\n", mission, id, e->sentences.size(), e->context_parameters.size());
            for (int d = 0; d < draws; ++d) {
                const auto samples = p.pick(mission, parameters, random);
                if (samples.empty()) { std::printf("  draw %d: no sentence allows these parameters\n", d); continue; }
                for (const auto& sample : samples) {
                    const auto clip = p.decode(sample);
                    if (!clip) { std::printf("  draw %d: %s @%u codec %d: not decodable\n", d, sample.bank.c_str(), sample.offset, spch_speech::Project::codec(sample)); continue; }
                    std::printf("  draw %d: %s @%u codec %d: %u ch %u Hz %.2f s peak %.3f\n", d, sample.bank.c_str(), sample.offset, spch_speech::Project::codec(sample), clip->channels,
                                clip->rate, clip->frames() / static_cast<double>(clip->rate), clip->peak);
                }
            }
        } catch (const std::exception& error) {
            std::printf("SPCH %s: FAILED: %s\n", project, error.what());
            ++failed;
        }
    }
    return failed ? 1 : 0;
}
