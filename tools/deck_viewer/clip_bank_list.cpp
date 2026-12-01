// Console: list a presentation bank's clip names (optionally only those containing FILTER). Never starts the game.
// Usage: skate3_clip_bank_list BANK.abin [FILTER ...] | BANK.abin --bones
#include "living_world.hpp"
#include <bit>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: %s BANK.abin [FILTER ...]\n", argv[0]); return 2; }
    try {
        const auto bank = std::make_shared<skate3::anim::abin::Bank>(skate3::anim::abin::Bank::load(argv[1]));
        const skate3::anim::AnimationBanks banks{{bank}, {std::filesystem::path(argv[1]).filename().string()}};
        const auto frames = skate3::anim::AnimationFrames::from_banks(banks, skate3::anim::PartCoverage::prefix);
        if (argc >= 3 && std::string_view(argv[2]) == "--bones") { for (const auto& b : frames.bone_names) std::printf("%s\n", b.c_str()); return 0; }
        // --pose NAME: the named pose's local rotation (xyzw) and translation per bone.
        if (argc >= 4 && std::string_view(argv[2]) == "--pose") {
            const skate3::viewer::living_world::ClipBank cb(argv[1], argv[3]);
            const auto& rest = cb.rest_locals();
            for (std::size_t b = 0; b < rest.size() && b < cb.bone_names().size(); ++b)
                std::printf("%s q %.4f %.4f %.4f %.4f t %.4f %.4f %.4f\n", cb.bone_names()[b].c_str(), rest[b].rotation[0], rest[b].rotation[1], rest[b].rotation[2],
                            rest[b].rotation[3], rest[b].translation[0], rest[b].translation[1], rest[b].translation[2]);
            return 0;
        }
        // --parts NAME: the hierarchy's parts and the clip's part table (which part of the hierarchy each clip part is for).
        if (argc >= 4 && std::string_view(argv[2]) == "--parts") {
            if (const auto* h = bank->hierarchy())
                for (std::size_t i = 0; i < h->parts.size(); ++i)
                    std::printf("hierarchy part %zu %s bones %u id %u flags %u\n", i, h->parts[i].name.c_str(), h->parts[i].bone_count, unsigned(h->parts[i].encoded_id), unsigned(h->parts[i].flags));
            if (const auto clip = bank->clip(argv[3]))
                for (std::size_t i = 0; i < clip.data->parts.size(); ++i) {
                    const auto& e = clip.data->parts[i];
                    std::printf("clip part %zu table %zu id %u word %08X %s\n", i, e.table_index, unsigned(e.encoded_id), e.raw_word, e.part ? "present" : "absent");
                }
            return 0;
        }
        // --decode NAME: decode every frame of the clip and report what a wrong channel layout would break: the rotations' norms,
        // the scales' range, the second bone's translation on the first and last frame.
        if (argc >= 4 && std::string_view(argv[2]) == "--decode") {
            const auto& full = frames; // prefix coverage: a cutscene clip carries fewer parts than its hierarchy (the twist helpers are procedural)
            const auto& clip = full.clip(argv[3]);
            const auto f = [](std::uint32_t word) { return std::bit_cast<float>(word); };
            float nmin = 1e9f, nmax = -1e9f, smin = 1e9f, smax = -1e9f;
            for (const auto& frame : clip.frames)
                for (const auto& bone : frame) {
                    const float norm = std::sqrt(f(bone[3]) * f(bone[3]) + f(bone[4]) * f(bone[4]) + f(bone[5]) * f(bone[5]) + f(bone[6]) * f(bone[6]));
                    if (norm == 0.f) continue; // a bone the clip does not animate
                    nmin = (std::min)(nmin, norm); nmax = (std::max)(nmax, norm);
                    for (int i = 0; i < 3; ++i) { smin = (std::min)(smin, f(bone[i])); smax = (std::max)(smax, f(bone[i])); }
                }
            std::printf("%s: %zu frames, %zu bones; rotation norm %.5f .. %.5f; scale %.4f .. %.4f\n", argv[3], clip.frame_count(), clip.frames.empty() ? 0 : clip.frames.front().size(), nmin, nmax, smin, smax);
            if (!clip.frames.empty() && clip.frames.front().size() > 1)
                for (const auto* frame : {&clip.frames.front(), &clip.frames.back()})
                    std::printf("  %s t %.4f %.4f %.4f\n", full.bone_names.size() > 1 ? full.bone_names[1].c_str() : "bone 1", f((*frame)[1][7]), f((*frame)[1][8]), f((*frame)[1][9]));
            return 0;
        }
        std::size_t n = 0;
        for (const auto name : frames.clip_names()) {
            bool show = argc < 3;
            for (int a = 2; a < argc && !show; ++a) show = std::string_view(name).find(argv[a]) != std::string_view::npos;
            if (show) { std::printf("%.*s\n", int(name.size()), name.data()); ++n; }
        }
        std::printf("%zu of %zu clips\n", n, frames.clip_names().size());
    } catch (const std::exception& e) { std::printf("FAIL %s\n", e.what()); return 1; }
    return 0;
}
