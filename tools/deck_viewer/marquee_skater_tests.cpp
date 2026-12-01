// ==== Free Play characters ==== marquee_skater.hpp against the game's own files: every Free Play roster recipe
// (private/menu/freeplay-roster.txt) built from data/content/marquee.big. Each part gets its own native bank (none falls back to the
// default skater's slot maps or the approximate shading), the composed skin covers every vertex, the board is the recipe's own,
// seven bodies with normalised weights. Args: <game data folder (big/, content/)> <repo root (private/character-native-programs.json)>.
#include "marquee_skater.hpp"
#include <cmath>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace host = skate3::viewer::host;
namespace assets = skate3::assets;

namespace {
unsigned checks = 0;
void require(bool ok, const std::string& what) { ++checks; if (!ok) throw std::runtime_error(what); }
}

int main(int argc, char** argv) {
    try {
        if (argc < 3) throw std::runtime_error("usage: skate3_marquee_skater_tests <game data> <repo root>");
        const std::filesystem::path data = argv[1], repo = argv[2];
        const assets::BigArchive marquee(data / "content/marquee.big");
        const auto banks = assets::load_cas_bank_context(data, repo / "private");
        std::vector<std::string> recipes;
        {
            std::ifstream roster(repo / "private/menu/freeplay-roster.txt");
            for (std::string line; std::getline(roster, line);) {
                const auto a = line.find('|'), b = line.find('|', a + 1);
                if (a != std::string::npos && b != std::string::npos) recipes.push_back(line.substr(a + 1, b - a - 1));
            }
        }
        require(recipes.size() >= 41, "the Free Play roster lists every skater (" + std::to_string(recipes.size()) + ")");
        const std::array<float, 4> settings{1.f, 1.f, 1.f, 1.f}; // the board's physics settings are copied through untouched
        std::size_t boards = 0;
        for (const auto& recipe : recipes) {
            const auto built = host::build_marquee_skater(marquee, recipe, *banks);
            std::string notes;
            for (const auto& n : built.notes) notes += " | " + n;
            require(built.notes.empty(), recipe + ": every part read with its own native bank" + notes);
            require(built.parts > 0 && built.model.skin && built.model.skin->joints.size() == built.model.vertices.size(), recipe + ": a skin on every vertex");
            std::set<std::string> banked;
            for (const auto& m : built.maps) if (m.kind == 4) banked.insert(m.material);
            for (const auto& m : built.model.materials) require(banked.contains(m.name), recipe + ": " + m.name + " has its own native bank");
            for (const auto& m : built.model.materials) require(m.albedo > 0, recipe + ": " + m.name + " has a base colour (never white)");
            if (built.board.empty()) continue;
            const auto board = host::marquee_board_model(built.board, built.board_albedo, settings);
            ++boards;
            require(board.skin && board.skin->joint_names.size() == 7 && board.board_rig && board.rigid_bodies.size() == board.vertices.size(),
                    recipe + ": the board on seven bodies");
            for (const auto& w : board.skin->weights) require(std::abs(w[0] + w[1] + w[2] + w[3] - 1.f) < 1e-3f, recipe + ": board weights normalised");
            require(board.board_rig->settings == settings, recipe + ": board physics settings passed through");
            for (const auto& m : board.materials) require(banked.contains(m.name), recipe + ": board " + m.name + " has its own native bank");
            // a written board reads back as the weighted board the viewer loads
            const auto path = std::filesystem::temp_directory_path() / ("skate3_marquee_board_test_" + recipe + ".s3skater");
            host::save_marquee_board(board, path);
            const auto back = assets::load_skater_model(path);
            std::filesystem::remove(path);
            require(back.vertices.size() == board.vertices.size() && back.skin && back.skin->weights.size() == board.vertices.size() && back.board_rig,
                    recipe + ": S3SKTR09 round trip");
        }
        require(boards >= 35, "most roster skaters carry their own board (" + std::to_string(boards) + ")");
        // Benny Fairfax (playtest 654014 report): his own trousers and shoes, his own deck with all seven board bones
        const auto benny = host::build_marquee_skater(marquee, "benny_fairfax", *banks);
        std::set<std::string> slots;
        for (const auto& m : benny.model.materials) slots.insert(m.name);
        for (const char* s : {"Retail_Pants", "Retail_Feet", "Retail_Rostral", "Retail_Hair", "Retail_Torso"}) require(slots.contains(s), std::string("benny: ") + s);
        require(benny.board.size() == 1 && benny.board.front().model.skin && benny.board.front().model.skin->joint_names.size() == 7, "benny: a seven-bone deck");
        std::cout << "PASS " << checks << " marquee skater checks (" << recipes.size() << " recipes, " << boards << " boards)\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
