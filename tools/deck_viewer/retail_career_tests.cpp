// SPDX-License-Identifier: GPL-3.0-only
// The career host (viewer/examples/retail_career.hpp) on the retail progression graphs, without the renderer: the order the
// story's scenes and the reward screens come in, leaving Skate School, and the story's own flags in a save.
//
//   skate3_retail_career_tests <game data folder>
#include "retail_career.hpp"
#include <cstdio>
#include <cstdlib>
#include <memory>

using skate3::viewer::host::RetailCareer;

namespace {
void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
}
// The graphs run on; a yes / no question gets `yes`, a Skate 101 note is closed. How many questions there were.
int answer(RetailCareer& career, bool yes) {
    int asked = 0;
    for (int i = 0; i < 2000; ++i) {
        career.update();
        if (const auto popup = career.take_popup()) {
            asked += popup->yes_no;
            career.popup_closed(popup->yes_no, yes);
        } else if (!career.progression().busy()) break;
    }
    check(!career.progression().busy(), "the progression graphs come to an end");
    return asked;
}
// One of the story's own flags; nothing when the career does not have it.
std::optional<bool> flag(RetailCareer& career, std::string_view name) {
    for (const auto& [known, value] : career.progression().shared_vars())
        if (known == name) return value;
    return std::nullopt;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc < 2) return std::fputs("usage: skate3_retail_career_tests <game data folder>\n", stderr), 2;
    const skate3::assets::ChallengeDb db(std::filesystem::path(argv[1]) / "big" / "db.big", {});
    const auto career_of = [&] {
        auto career = std::make_unique<RetailCareer>(db, std::vector<std::filesystem::path>{});
        career->interactive_popups = true;
        return career;
    };

    // ---- deferred scenes come after the reward screens, then what follows them
    auto story = career_of();
    story->begin(std::nullopt);
    answer(*story, false);
    check(!story->tail_pending(), "a new career starts with nothing to show");
    check(!story->object_dropper() && RetailCareer(db, {"unlockall_00000000.big"}).object_dropper(), "without Time is Money it starts without the object dropper");
    check(flag(*story, "CompletedFirstFTL") == false, "a new career's flags are there and off");
    using Panel = std::array<std::int32_t, 5>; // the pause menu's: milestone, how many, from, to, board sales
    check(story->progression().milestone_progress() == Panel{-2, 6, 0, 15000, 0}, "no board sales goal before the DIY film");
    for (const char* id : {"ftl_univ_02", "photo_univ_08", "film_univ_05"}) {
        story->complete(id, false);
        answer(*story, false);
        check(story->tail_pending() && story->rewards_due(), "a completion waits for its reward screens");
        check(!story->take_event_movie() && !story->take_event_teleport(), "nothing is played before them");
        story->shown_rewards_done();
        check(!story->rewards_due(), "the reward screens are over");
    }
    check(story->take_event_movie() == "nis:02_Reda_Passes_Baton", "then Reda passes the baton");
    check(!story->take_event_movie(), "(the teleport is next)");
    check(story->take_event_teleport().has_value() && !story->tail_pending(), "and the player is put at the next start");
    check(story->pending_auto_signup() == "ftl_univ_03", "with its sign-up");
    check(flag(*story, "CompletedFirstFTL") == true && flag(*story, "CompletedFirstFilm") == true && flag(*story, "CompletedSecondFTL") == false, "the finished ones have their flags");

    const auto saved = story->snapshot();
    const auto flags = story->progression().shared_vars();
    check(saved.completed.contains("film_univ_05") && !saved.available.contains("film_univ_05") && saved.available.contains("ftl_univ_03"), "a completed challenge leaves the save's active list");

    // ---- executed scenes come before them: a billboard is unveiled when its photo is done
    const auto skip_scenes = [&] {
        story->shown_rewards_done();
        while (story->take_event_movie() || story->take_event_teleport()) {}
    };
    for (const char* id : {"ftl_univ_03", "film_univ_09", "film_skpk_univ_01", "photo_univ_05", "photo_univ_02"}) {
        story->complete(id, false);
        answer(*story, false);
        if (std::string_view(id) == "film_skpk_univ_01") check(story->progression().milestone_progress() == Panel{-1, 6, 0, 15000, 0}, "nor before the first Thrasher photo");
        if (std::string_view(id) == "photo_univ_05") check(story->progression().milestone_progress() == Panel{0, 6, 0, 15000, 7500}, "the photo starts the first one");
        if (std::string_view(id) == "photo_univ_02") check(story->progression().milestone_progress() == Panel{0, 6, 0, 15000, 15000}, "a reached milestone stays until its page was shown");
        skip_scenes();
    }
    check(story->progression().milestone_progress() == Panel{1, 6, 15000, 50000, 15000}, "then the next one is the goal");
    check(story->object_dropper(), "DIY Skate Park brings the object dropper");
    check(story->pending_auto_signup() == "photo_anyw_11", "the first milestone leads to the billboard photo");
    story->complete("photo_anyw_11", false);
    answer(*story, false);
    check(story->rewards_due() && story->take_event_teleport().has_value() && story->take_event_movie() == "nis:billboard_1", "the billboard comes before the reward screens");

    // ---- a finished Own the Lot is paid with its last activity
    const auto before_lot = story->progression().rewards[0];
    for (const auto& [key, id] : story->names().challenge)
        if (id.starts_with("otl_dwtn_01_")) story->complete(id, false);
    check(story->completed("otl_dwtn_01") && story->progression().rewards[0] == before_lot + 20000, "a finished lot pays its board sales");
    auto poor = career_of(); // a save of a port build that did not write such payments
    poor->begin(story->snapshot());
    check(poor->progression().rewards[0] == before_lot + 20000, "a save that lost payments gets them back");

    // ---- "Yes" to leaving Skate School goes to the first opening challenge that is not done, "No" stays
    const auto school = [&](RetailCareer& career, bool yes) {
        int asked = answer(career, yes);
        for (const char* id : {"tut_sksc_01", "tut_sksc_02", "tut_sksc_06", "tut_sksc_03", "tut_sksc_04"}) {
            career.complete(id, false);
            asked += answer(career, yes);
            career.shown_rewards_done();
        }
        check(asked == 1, "the last basic lesson asks whether to leave Skate School");
    };
    auto leaving = career_of();
    leaving->begin(std::nullopt);
    school(*leaving, true);
    check(leaving->take_event_teleport().has_value() && leaving->pending_auto_signup() == "ftl_univ_02", "Yes leaves for the first story challenge");
    auto staying = career_of();
    staying->begin(std::nullopt);
    school(*staying, false);
    check(!staying->take_event_teleport(), "No stays in Skate School");

    // ---- a challenge's own end place comes before all of it
    auto moved = career_of();
    moved->begin(std::nullopt);
    answer(*moved, false);
    moved->end_at({"vert_skp5_01_end_locator_01", "dist_university", false});
    check(moved->tail_pending() && !moved->take_event_movie(), "the player is moved first");
    const auto place = moved->take_event_teleport();
    check(place && place->locator == "vert_skp5_01_end_locator_01" && !place->on_board && !moved->tail_pending(), "to the challenge's own end place, on foot");

    // ---- the story's flags come back with the save
    auto loaded = career_of();
    for (const auto& [name, value] : flags) loaded->progression().set_shared_var(name, value); // (as career_profile.hpp reads them)
    loaded->begin(saved);
    check(loaded->progression().shared_vars() == flags, "a loaded career has its flags");
    school(*loaded, true);
    check(loaded->take_event_teleport().has_value() && loaded->pending_auto_signup() == "ftl_univ_03", "Yes leaves for the next story challenge");
    check(flag(*loaded, "CompletedBasicSchool") == true, "and the basic lessons are marked done");
    auto older = career_of(); // a save without the flags: from the completed challenges
    older->begin(saved);
    check(flag(*older, "CompletedFirstFTL") == true && flag(*older, "CompletedFirstPhoto") == true && flag(*older, "CompletedSecondFTL") == false, "an older save's flags come from what is completed");

    // ---- an Own the Spot's intro is shown once per career
    auto spots = career_of();
    spots->begin(saved);
    spots->discover("ots_univ_01", 2);
    spots->discover("ots_univ_01");
    auto later = career_of();
    later->load_discovery(true, spots->discovery());
    later->begin(saved);
    check(later->discovery_status("ots_univ_01") == 2 && later->discovery_status("ots_univ_02") == 0, "a spot whose intro was seen stays so, also after a reload");

    std::puts("retail career tests passed");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "ERROR: %s\n", error.what());
    return 1;
}
