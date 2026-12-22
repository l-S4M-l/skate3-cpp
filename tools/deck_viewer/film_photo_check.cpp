// SPDX-License-Identifier: GPL-3.0-only
// Film and photo challenges: what their objective scripts ask the game for. No file is written.
//
//   skate3_film_photo_check <game data folder> --scripts [challenge id]     print the scripts (the user's own retail text)
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace skate3;

int main(int argc, char** argv) try {
    if (argc < 2) return 2;
    const std::filesystem::path data = argv[1];
    std::string only;
    for (int i = 2; i < argc; ++i)
        if (argv[i][0] != '-') only = argv[i];
    const auto packs = assets::find_dlc_bigs();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);
    challenge::RetailCatalogOptions options;
    options.game_data = data;
    options.dlc_bigs = packs;
    const auto catalog = challenge::build_retail_catalog(db, options);
    for (const auto& m : catalog.missions) {
        if (!only.empty() ? m.id != only : m.family.find("films") == std::string::npos && m.family.find("photos") == std::string::npos) continue;
        std::cout << "==== " << m.id << " family=" << m.family << " district=" << m.district << " title=" << m.title << " flow=" << m.flow_type << "/" << m.flow_count << " type=" << m.challenge_type << '\n';
        const auto group = [&](const char* name, const std::vector<std::uint32_t>& list, std::uint32_t points) {
            std::cout << "  -- " << name << " points=" << points << '\n';
            for (const auto index : list) {
                const auto& o = m.objectives[index];
                std::cout << "  * " << o.name << " | " << o.label_hint << " | mode=" << (o.trigger_activation_mode ? static_cast<int>(*o.trigger_activation_mode) : -1) << " hints_first=" << o.hints_first
                          << " hud=" << (o.display_in_hud ? static_cast<int>(*o.display_in_hud) : -1) << " checkbox=" << o.checkbox_row << " triggers=0x" << std::hex << o.evaluation_triggers << std::dec << '\n' << o.source << '\n';
                for (const auto& e : o.activation_events) std::cout << "    activation event " << e.type << " '" << e.arg1 << "' '" << e.arg2 << "'\n";
                for (const auto& h : o.hints) {
                    std::cout << "    hint " << h.name << '\n' << h.source << '\n';
                    for (const auto& e : h.events) std::cout << "    hint event " << e.type << " '" << e.arg1 << "' '" << e.arg2 << "'\n";
                }
                for (const auto& f : o.failures) std::cout << "    failure " << f.name << " text=" << f.text << '\n' << f.source << '\n';
            }
        };
        group("owned", m.owned_objectives, m.owned_point_requirement);
        for (const auto& g : m.killed_it_groups) group("killed", g.objectives, g.point_requirement);
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FILM_PHOTO error: " << error.what() << '\n';
    return 1;
}
