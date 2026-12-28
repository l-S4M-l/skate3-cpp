// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/apt.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/crossbar_menu.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/hud_central.hpp"
#include "skate3/assets/hud_dpo.hpp"
#include "skate3/assets/loading_screen.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include <chrono>
#include "skate3/assets/profile_save.hpp"
#include "skate3/assets/retail_frontend_files.hpp"
#include "skate3/assets/stats_backend.hpp"
#include "stats_feed.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "retail_tu3.hpp"

using namespace skate3::assets;

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void test_stats(const StatsDefinitions& definitions) {
    ProfileSave profile;
    // Simulate the older v21 count-based layout while retaining a live HoM
    // record, an opaque suffix tuple and an unrelated component.
    SaveStats old;
    old.statistics.resize(8);
    old.statistics[7] = 125.f;
    old.personal_bests.resize(1);
    old.personal_bests[0] = 4.f;
    old.bail.resize(44);
    old.hom_count = 1;
    for (auto& record : old.hom) record.resize(1408);
    old.hom[0][1132] = 0x9a;
    old.tricks.resize(332);
    old.extra.push_back({0x12, 0x34});
    auto& leaf = profile.ensure_component(save_tag::stats_group, kSaveStatsTag, 21);
    encode_save_stats(old, leaf);
    const auto original = leaf.tuples;
    profile.configure_statistics(definitions);
    auto& stats = profile.statistics();
    check(stats.available(), "counted v21 stats did not load");
    check(!stats.collect(profile) && leaf.tuples == original, "loading changed untouched stats");
    stats.bank(Statistic::distance, 0.75f);
    check(stats.value(Statistic::distance) == 125.f, "fraction banked early");
    stats.bank(Statistic::distance, 0.5f);
    stats.raise(PersonalBest::air_time, 3.f);
    stats.raise(PersonalBest::air_time, 6.f);
    stats.add(Statistic::spread_eagle_time, 1.f);
    stats.trick(definitions.trick_names.at(0), false);
    check(stats.value(Statistic::distance) == 126.f, "distance was not banked");
    check(stats.best(PersonalBest::air_time) == 6.f, "personal best did not increase");
    check(stats.rows(false).size() == 47 && stats.rows(true).size() == 35, "retail row counts changed");
    auto loading = stats.loading_rows(5, 1, 7);
    check(loading.size() == 2, "loading included zero-value rows");
    check(std::ranges::find(loading, std::pair{definitions.statistics[7].title, stats.format(false, 7, 1)}) != loading.end(),
          "loading and pause did not share the formatted distance");
    stats.move_object(7u, definitions.object_movement_cutoff);
    check(stats.data().dmo.empty(), "motion at the cutoff counted as moving");
    stats.move_object(7u, definitions.object_movement_cutoff * 2.f);
    check(stats.data().dmo[0] == definitions.movement_tick_seconds &&
          stats.data().time_moving[7] == definitions.movement_tick_seconds,
          "DMO timer did not write the correct type and total");
    check(stats.format(false, 1, 1) == "1", "objects moved did not count the type");
    check(stats.format(false, 7, 1) == "378.0 ft" && stats.format(false, 7, 0) == "126.0 m" && stats.format(false, 43, 1) == "01.00 s" &&
          stats.format(false, 36, 1) == "0.0 s", "a statistic's distance or time reads differently");
    check(stats.collect(profile), "changed stats did not collect");
    const auto saved = decode_save_stats(*profile.leaf(save_tag::stats_group, kSaveStatsTag));
    check(saved.statistics.size() == 65 && saved.statistics[7] == 126.f && saved.statistics[43] == 1.f, "short save upgrade lost counters");
    check(saved.hom == old.hom && saved.bail == old.bail && saved.extra == old.extra, "opaque save data changed");
    check(saved.tricks[0] == std::array<std::uint32_t, 3>{1, 0, 1}, "trick counter tuple incorrect");

    leaf.version = 22;
    const auto unsupported = leaf.tuples;
    profile.configure_statistics(definitions);
    profile.statistics().add(Statistic::pushes, 1.f);
    check(!profile.statistics().available() && !profile.statistics().collect(profile), "unsupported leaf was writable");
    check(leaf.tuples == unsupported && leaf.version == 22, "unsupported leaf was changed");
}

void test_bail_damage(const std::filesystem::path& db, const StatsDefinitions& definitions) {
    auto damage = BailDamage::load(db, definitions.bail_damage);
    std::array<BailContactForce, 24> contacts{};
    contacts[1].normal = 5.f;
    damage.tick(contacts);
    check(damage.result().levels[0] == BailDamageLevel::scrape && damage.result().levels[23] == BailDamageLevel::none,
          "ordinary head contact did not use the retail neck threshold and part mapping");
    contacts = {};
    contacts[1].specific = 15.f;
    contacts[23].specific = 5.f;
    damage.tick(contacts);
    const auto result = damage.result();
    check(result.levels[0] == BailDamageLevel::break_part && result.levels[23] == BailDamageLevel::break_part &&
          result.levels[24] == BailDamageLevel::sprain && result.score >= 15000,
          "specific-point damage or propagation disagrees with the retail vault");

    ProfileSave profile;
    profile.configure_statistics(definitions);
    auto& stats = profile.statistics();
    stats.finish_bail(result, 2.f, 3.f);
    check(stats.value(Statistic::head_hits) == 1.f && stats.value(Statistic::groin_hits) == 1.f &&
          stats.value(Statistic::bones_broken) >= 2.f && stats.value(Statistic::bail_time) == 2.f &&
          stats.best(PersonalBest::bones) == stats.value(Statistic::bones_broken), "injuries did not reach shared profile stats");
    check(stats.collect(profile), "completed bail did not make the profile dirty");
    const auto saved = decode_save_stats(*profile.leaf(save_tag::stats_group, kSaveStatsTag));
    check(saved.bail[3] == stats.value(Statistic::bones_broken) && saved.bail[36] == 0x40 && saved.bail[37] == 0x40 &&
          saved.bail[43] == 1, "native bail aggregate byte order or offsets changed");
    damage.reset();
    check(damage.result().score == 0, "new bail retained previous damage");

    ProfileSave live;
    live.configure_statistics(definitions);
    auto& live_stats = live.statistics();
    skate3::viewer::graph_skater::StatsFeed feed(live_stats);
    feed.load_bail_damage(db);
    feed.begin_bail();
    feed.bail_contact(contacts, false);
    for (int i = 1; i < 60; ++i) feed.bail_contact({}, false);
    check(!live_stats.pending(), "unsettled bail changed saved statistics");
    feed.bail_contact({}, true);
    check(live_stats.value(Statistic::wipeouts) == 1.f && live_stats.value(Statistic::bail_time) == 1.f &&
          live_stats.value(Statistic::head_hits) == 1.f, "first wipeout-over tick did not publish the injury and time");
    feed.bail_contact({}, true);
    check(live_stats.value(Statistic::wipeouts) == 1.f && live_stats.value(Statistic::head_hits) == 1.f,
          "a settled wipeout was recorded twice");
    const auto settled = feed.bail_result()->score;
    contacts = {};
    contacts[10].normal = 50.f;
    feed.bail_contact(contacts, false);
    check(feed.bail_result()->score > settled && live_stats.value(Statistic::wipeouts) == 1.f, "a bail that rolls on after it settled no longer breaks bones");
}

struct ScratchProfile {
    std::filesystem::path directory;
    ~ScratchProfile() {
        std::error_code ignored;
        std::filesystem::remove(directory / "SKATER.P", ignored);
        std::filesystem::remove(directory, ignored);
    }
};

void test_frontend(const RetailFrontendFiles& frontend, const std::filesystem::path& db_path, const StatsDefinitions& definitions) {
    const auto progression = ProfileProgression::load(db_path);
    check(frontend.contains("data/fe/source/screens/main/core_menu.apt"), "archive-backed core menu discovery failed");
    ProfileSave payout_profile;
    payout_profile.configure_statistics(definitions);
    const auto payout_id = attrib_hash64("hom_indu_05");
    const auto rewards_for = [&] {
        return decode_save_reward_data(*payout_profile.leaf(save_tag::career_group, kSaveRewardDataTag));
    };
    check(progression.record_offline_result(payout_profile, payout_id, 0), "first completion did not record");
    check(rewards_for().board_sales_first_completion == 7500 && rewards_for().cash == 3750, "first completion payout disagrees with the original vault");
    check(!progression.record_offline_result(payout_profile, payout_id, 0), "repeat completion recorded again");
    check(progression.record_offline_result(payout_profile, payout_id, 1), "tier upgrade did not record");
    check(!progression.record_offline_result(payout_profile, payout_id, 1), "repeat upgrade recorded again");
    const auto paid = rewards_for();
    check(paid.board_sales_first_completion == 7500 && paid.board_sales_tier1_upgrade == 3750 &&
          paid.cash == 4688 && paid.lifetime_cash == 4688 && payout_profile.statistics().value(Statistic::money_earned) == 4688.f,
          "tier upgrade did not preserve first payout and publish cash to stats");
    check(progression.overall_career.target == 1000000, "missing retail career milestone target");
    check(progression.overall_challenges.challenges.size() == 160, "retail allchallenges count changed");
    check(std::ranges::count_if(progression.rows, [](const auto& row) { return row.milestone; }) == 6, "wrong number of career milestones");
    check(progression.overall_career.icon == "boards_career", "Career icon was not resolved to its APT asset");
    const auto selected = std::ranges::find_if(progression.overall_challenges.challenges, [](const auto& row) { return row.killable; });
    check(selected != progression.overall_challenges.challenges.end(), "killed-it eligibility is missing");

    const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto directory = std::filesystem::temp_directory_path() / ("skate3-stats-check-" + suffix);
    check(std::filesystem::create_directory(directory), "could not create scratch profile");
    const ScratchProfile scratch{directory};
    ProfileSave profile;
    profile.open(directory);
    profile.configure_statistics(definitions);
    profile.statistics().add(Statistic::distance, 42.f);
    NativeChallengeStatusChunk status;
    check(status.record_result(selected->id, 1), "test could not store tier 1");
    profile.set_challenge_status(status);
    SaveRewardData rewards;
    rewards.board_sales_first_completion = 15000;
    rewards.board_sales_tier1_upgrade = 2500;
    encode_save_reward_data(rewards, profile.ensure_component(save_tag::career_group, kSaveRewardDataTag, 1));
    check(profile.write(), "profile did not save");
    ProfileSave reloaded;
    reloaded.open(directory);
    reloaded.configure_statistics(definitions);
    check(reloaded.from_file() && reloaded.statistics().value(Statistic::distance) == 42.f, "live stats did not survive disk reload");
    const auto& hom = reloaded.statistics().data().hom[0];
    check(hom.size() == 0x580 && hom[0x10] == 0xff && hom[0x324] == 0xff && hom[0x510] == 0xff && hom[0x522] != 0,
          "fresh HoM record is missing its reset sentinels or local timestamp");

    const auto [category, histogram] = frontend.language("english");
    const auto language = std::make_shared<AptLocalization>(AptLocalization::parse(category, histogram));
    check(language->find("ID_RECORD_STATS_21").has_value(), "retail stats localization missing");
    std::map<std::string, std::shared_ptr<AptMovieContext>> movies;
    const auto load_movie = [&](auto&& self, const std::string& key) -> std::shared_ptr<AptMovieContext> {
        if (const auto existing = movies.find(key); existing != movies.end()) return existing->second;
        auto path = std::filesystem::path("data/fe") / key;
        path.replace_extension(".apt");
        auto constants = path; constants.replace_extension(".const");
        auto geometry = path; geometry.replace_extension(".geo");
        auto context = std::make_shared<AptMovieContext>();
        context->asset = std::make_shared<AptAsset>(parse_apt(frontend.read(path.generic_string()), frontend.read(constants.generic_string()), path.string()));
        context->geometry = frontend.contains(geometry.generic_string())
            ? std::make_shared<AptGeometry>(parse_apt_geo(frontend.read(geometry.generic_string()))) : std::make_shared<AptGeometry>();
        context->localization_owner = language;
        context->localization = language.get();
        movies.emplace(key, context);
        for (const auto& imported : context->asset->imports) {
            const auto child = self(self, std::filesystem::path(imported.file).generic_string());
            const auto symbol = std::ranges::find(child->asset->exports, imported.name, &AptExport::name);
            check(symbol != child->asset->exports.end(), "retail movie import missing");
            context->imports[imported.character_id] = {child, symbol->character_id};
        }
        return context;
    };

    ProfileScreen career(load_movie(load_movie, "source/screens/profile/offline_skateProfile"), reloaded, progression);
    career.statistics = [&](bool bests) { return reloaded.statistics().rows(bests); };
    career.open();
    AptHost& native_career = career;
    const auto get = [&](std::string_view object, std::string_view method) {
        return native_career.invoke(AptValue::path("_global." + std::string(object)), method, {});
    };
    const auto career_row = get("Progression", "GetOverallCareerData");
    check(career_row.object && career_row.object->items[2].to_number() == 17500, "career movie received stale board sales");
    const auto challenge_row = get("Progression", "GetOverallChallengeData");
    check(challenge_row.object && challenge_row.object->items.size() == 6 && challenge_row.object->items[3].to_number() == 1 &&
          challenge_row.object->items[5].to_number() == 1, "career movie received stale challenge tiers");
    const auto stat_rows = get("Stats", "GetStatsChunk");
    check(stat_rows.object && stat_rows.object->items.size() == 47, "Career stats callback has wrong shape");

    LoadingScreen loading(load_movie(load_movie, "source/screens/main/tiploader"));
    loading.set_stats(reloaded.statistics().loading_rows(5, 1, 11));
    loading.restart();
    loading.settle();
    check(loading.intro_complete(), "retail loading movie failed to reach intro callback");
    const AptValue request[] = {AptValue::of(5)};
    const auto loading_rows = loading.invoke(AptValue::path("_global.TipsLoader"), "GetStats", request);
    check(loading_rows.object && loading_rows.object->items.size() == 5, "loading callback did not honor its requested count");
    check(loading_rows.object->items[0].object->items[1].to_string() == reloaded.statistics().format(false, 7, 1),
          "loading movie received a different distance from the profile");

    // Own the Spot's two DPOs (DPOUseSecondDPO): the retail movie shows the target (slot 0) over the personal best (slot 1)
    DpoHudScreen dpo(load_movie(load_movie, "source/screens/hud2/dpo"));
    DpoHudModel model;
    model.two = true;
    model.boxes[0].title = "ID_COMMON_TARGET"; model.boxes[0].first = 600; model.boxes[0].second = 1000;
    model.boxes[1].title = "ID_DPO_PERSONALBEST"; model.boxes[1].first = 600; model.boxes[1].second = 450;
    dpo.set(model);
    const auto clip = [&](const char* path) { auto* c = dpo.player()->root().find(path); check(c != nullptr, "retail DPO movie clip missing"); return c; };
    check(clip("mDPO.mPrimary.mParams.denominator")->text() == u"1,000" && clip("mDPO.mSecondary.mParams.denominator")->text() == u"450",
          "the DPO movie shows the wrong target or personal best");
    check(clip("mDPO.mSecondary")->visible(), "the DPO movie hides the second DPO");
    dpo.set(std::nullopt);
    model.two = false;
    dpo.set(model);
    check(!clip("mDPO.mSecondary")->visible(), "the DPO movie shows a second DPO nobody asked for");

    // The "KILLED IT" stamp's movie shakes the camera while it lands (its frames 73 to 86 of 16 ms); without the stamp nothing shakes
    KilledItScreen stamp(load_movie(load_movie, "source/screens/challenge/killedit"));
    const auto shaken = [&](int ticks) { int count = 0; for (; ticks > 0; --ticks) { stamp.update(1. / 60.); count += stamp.shake; } return count; };
    check(shaken(120) == 0, "the KILLED IT movie shakes the camera before it is shown");
    stamp.show(1);
    const int waiting = shaken(66), landing = shaken(20);
    std::cout << "KILLED IT stamp: " << waiting << " ticks of shake in its first 66, " << landing << " in the next 20\n";
    check(waiting == 0 && landing >= 12 && landing <= 14 && shaken(120) == 0, "the KILLED IT movie does not shake the camera while it lands");
    stamp.show(1);
    while (!stamp.shake) stamp.update(1. / 60.);
    stamp.hide();
    check(shaken(60) == 0, "the camera shakes on after the KILLED IT stamp is gone");
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 3 && argc != 4) throw std::runtime_error("Usage: skate3_retail_stats_tests BIG_DIR MAPPED_IMAGE | BIG_DIR BASE_XEX TU3");
        std::vector<std::uint8_t> image;
        if (argc == 3) {
            std::ifstream in(argv[2], std::ios::binary);
            image.assign(std::istreambuf_iterator<char>(in), {});
        } else {
            image = skate3::viewer::load_tu3_image(argv[2], argv[3]);
        }
        const auto definitions = StatsDefinitions::from_tu3(image);
        test_stats(definitions);
        test_bail_damage(std::filesystem::path(argv[1]) / "db.big", definitions);
        const auto crossbar = CrossbarTables::extract(image, 0x82000000u);
        const auto* career = crossbar.mode("Career");
        check(career != nullptr, "retail Career route missing");
        const auto single = std::ranges::find(career->tabs, "SinglePlayer", &CrossbarTab::category);
        check(single != career->tabs.end(), "retail SinglePlayer tab missing");
        const auto profile = std::ranges::find(single->items, "SkateProfileOffline");
        check(profile != single->items.end(), "retail profile menu row missing");
        const RetailFrontendFiles frontend(argv[1]);
        test_frontend(frontend, std::filesystem::path(argv[1]) / "db.big", definitions);
        std::cout << "Retail stats save, archive, and crossbar checks passed. SinglePlayer profile row "
                  << (profile - single->items.begin()) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
