// SPDX-License-Identifier: GPL-3.0-only
// ==== saves ==== The port's career in SKATER.P (career_save.hpp). Args: the mission-data folder (missions.csv,
// progression.json) and optionally a real SKATER.P (read only: it is copied to a temporary folder first).
#include "career_save.hpp"
#include <cstdio>
#include <stdexcept>

using namespace skate3;
using Snapshot = missions::CareerProgression::Snapshot;

namespace {
std::filesystem::path temp_profile(const char* name) {
    const auto dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}
Snapshot write_and_read(const Snapshot& s, const std::filesystem::path& dir, const viewer::host::CareerNames& names) {
    assets::ProfileSave save;
    save.open(dir);
    viewer::host::career_to_save(s, save, names);
    save.write();
    assets::ProfileSave again;
    again.open(dir);
    const auto back = viewer::host::career_from_save(again, names);
    if (!back) throw std::runtime_error("the written career was not read back");
    return *back;
}
void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: career_save_tests <mission-data> [SKATER.P]\n"); return 2; }
    try {
        const auto names = viewer::host::load_career_names(argv[1]);
        check(names.challenge.size() > 400 && names.action.size() > 150, "the challenge / action names did not load");
        check(names.challenge.contains(assets::attrib_hash64("ftl_univ_02")), "attrib_hash64 does not give the missions.csv keys");
        // a new career, then a completion: the challenge moves to tier 0 and off the active list, and persists
        const auto dir = temp_profile("skate3_career_save_test");
        Snapshot start;
        start.available = {"ftl_univ_02", "otl_bbx_01", "tut_sksc_01"};
        start.actions = {"skateschool_complete_basic"};
        start.fired = {"starting_action"};
        auto back = write_and_read(start, dir, names);
        check(back.available == start.available && back.completed.empty() && back.actions == start.actions && back.fired == start.fired,
              "a new career did not round trip");
        Snapshot done = start;
        done.available.erase("ftl_univ_02");
        done.completed.insert("ftl_univ_02");
        done.fired.insert("ftl_univ_02_complete");
        back = write_and_read(done, dir, names);
        check(back.completed == done.completed && back.available == done.available && back.fired == done.fired, "a completion did not persist");
        {
            assets::ProfileSave save;
            save.open(dir);
            const auto status = save.challenge_status();
            check(status && status->prior_status(assets::attrib_hash64("ftl_univ_02")) == 0, "the completion is not in tier 0");
            // ids the port has no name for (DLC) survive a merge
            auto edited = *status;
            edited.initial_ids[10] = 0x0123456789ABCDEFull;
            edited.status_ids[1][5] = 0x0FEDCBA987654321ull;
            save.set_challenge_status(edited);
            save.write();
        }
        back = write_and_read(done, dir, names);
        {
            assets::ProfileSave save;
            save.open(dir);
            const auto status = save.challenge_status();
            check(status->prior_status(0x0FEDCBA987654321ull) == 1, "an unknown completed id was dropped");
            check(std::find(status->initial_ids.begin(), status->initial_ids.end(), 0x0123456789ABCDEFull) != status->initial_ids.end(),
                  "an unknown active id was dropped");
        }
        { // the board sales and cash the progression paid; the online part of the save stays
            assets::ProfileSave save;
            save.open(dir);
            check(!viewer::host::rewards_from_save(save), "board sales from nowhere");
            viewer::host::rewards_to_save({15000, 3750, 0, 0, 4688, 5000}, save);
            auto& leaf = save.ensure_component(assets::save_tag::career_group, assets::kSaveRewardDataTag, 1);
            auto data = assets::decode_save_reward_data(leaf);
            data.board_sales_online_profile = 77;
            assets::encode_save_reward_data(data, leaf);
            viewer::host::rewards_to_save({21000, 3750, 0, 0, 4688, 5000}, save);
            save.write();
            assets::ProfileSave again;
            again.open(dir);
            check(viewer::host::rewards_from_save(again) == std::array<std::uint64_t, 6>{21000, 3750, 0, 77, 4688, 5000}, "the board sales did not round trip");
        }
        std::filesystem::remove_all(dir);
        std::printf("career save: new career, completion, unknown ids, board sales: ok\n");
        // a real save: its career loads, and writing the same career back changes nothing
        if (argc > 2 && std::filesystem::exists(argv[2])) {
            const auto real = temp_profile("skate3_career_save_real");
            std::filesystem::copy_file(argv[2], real / "SKATER.P");
            assets::ProfileSave save;
            save.open(real);
            const auto career = viewer::host::career_from_save(save, names);
            check(career && !career->completed.empty(), "the real save's career did not load");
            check(!viewer::host::career_to_save(*career, save, names), "writing an unchanged career changed the save");
            std::printf("career save: real save %zu completed / %zu available / %zu pending / %zu fired, unchanged on write: ok\n",
                        career->completed.size(), career->available.size(), career->actions.size(), career->fired.size());
            std::filesystem::remove_all(real);
        }
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
    return 0;
}
