// SPDX-License-Identifier: GPL-3.0-only
// Checks of the TU3 trick-name display port (trick_display_manager.hpp; research/BODY_TRICKS.md) on synthetic Scoring2
// ticks. The label strings stand in for the localizer (they are the English texts of the keys, as test fixtures).
#include "trick_display_manager.hpp"

#include <cstdio>
#include <map>

using namespace skate3;
using namespace skate3::viewer::graph_skater;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

namespace {
struct Fixture {
    std::map<std::string, scoring::TrickSettings, std::less<>> tricks;
    std::map<int, scoring::ScorableInfo> scorables;
    std::map<std::string, std::string, std::less<>> labels{
        {"ID_TRICK_AIR", "Air"}, {"ID_TRICK_AIR_FS_SPIN", "FS"}, {"ID_TRICK_AIR_BS_SPIN", "BS"},
        {"ID_TRICK_AUTHENTIC_FS_HALFCAB", "FS Half-Cab"}, {"ID_TRICK_AUTHENTIC_BS_HALFCAB", "BS Half-Cab"},
        {"ID_TRICK_AUTHENTIC_FS_CAB", "FS Cab"}, {"ID_TRICK_AUTHENTIC_BS_CAB", "BS Cab"},
        {"ID_TRICK_AIR_METRICS_BACKFLIP", "Backflip"}, {"ID_TRICK_AIR_METRICS_FRONTFLIP", "Frontflip"},
        {"ID_TRICK_GRAB_MIRACLE_WHIP", "Miracle Whip"}};
    std::map<std::string, std::string, std::less<>> names{{"ollie", "Ollie"}, {"bsgrab", "BS Grab"}, {"superman", "Superman"},
                                                          {"tailmanual", "Manual"}, {"nollie_kickflip", "Nollie Kickflip"},
                                                          {"fakie_kickflip", "Fakie Kickflip"}};
    Fixture() {
        auto add = [&](const char* n, int id, scoring::TrickType type, int variant, scoring::Category cat) {
            scoring::TrickSettings s; s.name = n; s.id = static_cast<scoring::ScorableId>(id); s.type = type;
            s.fakie_variant = static_cast<scoring::ScorableId>(variant); tricks[n] = s;
            scorables[id] = {static_cast<scoring::ScorableId>(id), -1, -1, cat, type, n};
        };
        using T = scoring::TrickType; using C = scoring::Category;
        add("ollie", 128, T::air, -1, C::air); add("bsgrab", 54, T::grab, -1, C::grabs); add("superman", 252, T::grab, -1, C::grabs);
        add("tailmanual", 3, T::manual, -1, C::ground);
        add("nollie_kickflip", 300, T::flip, 301, C::flips); add("fakie_kickflip", 301, T::flip, -1, C::flips);
    }
    TrickNameLookup lookup() {
        return {[this](std::string_view c) -> const scoring::TrickSettings* { auto it = tricks.find(c); return it == tricks.end() ? nullptr : &it->second; },
                [this](int id) -> const scoring::ScorableInfo* { auto it = scorables.find(id); return it == scorables.end() ? nullptr : &it->second; },
                [this](std::string_view c) { auto it = names.find(c); return it == names.end() ? std::string(c) : it->second; },
                [this](std::string_view k) { auto it = labels.find(k); return it == labels.end() ? std::string(k) : it->second; }};
    }
};
struct Tick {
    scoring::ScoreState state;
    std::vector<scoring::ScoreEvent> events;
    TrickNameDisplay::Input input(bool sw = false, bool fakie = false, bool regular = true) { return {&state, &events, sw, fakie, regular}; }
};
scoring::ScoreEvent begun(const char* name) { scoring::ScoreEvent e; e.type = scoring::EventType::trick_begun; e.name = name; return e; }
Tick air(int spins, int flips = 0) { Tick t; t.state.hud.air_filled = true; t.state.hud.air_spin_180 = spins; t.state.hud.air_body_flips = flips; return t; }
} // namespace

int main() {
    Fixture fx;
    { // an ollie, then the sequence's first body spin opens its own entry: "Air" (the Start tick still has the old
      // count), renamed to the spin on the next tick; the count grows in place.
        TrickNameDisplay d(fx.lookup());
        Tick t = air(0); t.state.hud.sequence_begun = true; t.events.push_back(begun("ollie"));
        auto o = d.tick(t.input());
        CHECK(o.new_trick && d.name() == "Ollie ");
        t = air(0); o = d.tick(t.input());
        CHECK(!o.new_trick && !o.modified_trick);
        t = air(1); o = d.tick(t.input());
        CHECK(o.new_trick && d.name() == "Air ");
        o = d.tick(t.input());
        CHECK(o.modified_trick && d.name() == "BS 180 "); // regular, riding normal, positive count -> BS
        t = air(2); o = d.tick(t.input());
        CHECK(o.modified_trick && d.name() == "BS 360 ");
        t = air(2); o = d.tick(t.input());
        CHECK(!o.new_trick && !o.modified_trick);
        // a trick begun later in the same air carries the spin count
        t = air(2); t.events.push_back(begun("bsgrab")); o = d.tick(t.input());
        CHECK(o.new_trick && d.name() == "BS Grab 360 ");
    }
    { // FS / BS by stance and sign (RefreshTrickDisplay 825E53C4..5438)
        auto spin_label = [&](int spins, bool sw, bool regular) {
            TrickNameDisplay d(fx.lookup());
            Tick t = air(spins); t.state.hud.sequence_begun = true;
            d.tick(t.input(sw, false, regular));
            t.state.hud.sequence_begun = false;
            d.tick(t.input(sw, false, regular));
            return d.name();
        };
        CHECK(spin_label(-1, false, true) == "FS 180 "); CHECK(spin_label(1, false, true) == "BS 180 ");
        CHECK(spin_label(-1, false, false) == "BS 180 "); CHECK(spin_label(1, false, false) == "FS 180 ");
        CHECK(spin_label(-1, true, true) == "BS 180 "); CHECK(spin_label(1, true, true) == "FS 180 ");
    }
    { // body flips inside a grab: "BS Grab Backflip"; a front flip; Miracle Whip for a superman with a flip
        TrickNameDisplay d(fx.lookup());
        Tick t = air(0); t.state.hud.sequence_begun = true; t.events.push_back(begun("bsgrab"));
        CHECK(d.tick(t.input()).new_trick && d.name() == "BS Grab ");
        t = air(0, -1); auto o = d.tick(t.input());
        CHECK(o.modified_trick && d.name() == "BS Grab Backflip");
        t = air(-1, -1); d.tick(t.input()); // first spin: its own entry
        o = d.tick(t.input());
        CHECK(o.modified_trick && d.name() == "FS 180 Backflip");
        TrickNameDisplay w(fx.lookup());
        t = air(0, 1); t.state.hud.sequence_begun = true; t.events.push_back(begun("superman"));
        w.tick(t.input()); t = air(0, 1); o = w.tick(t.input());
        CHECK(o.modified_trick && w.name() == "Miracle Whip ");
    }
    { // a manual takes no spin number; the same trick again is a rename, a completed sequence starts over
        TrickNameDisplay d(fx.lookup());
        Tick t; t.state.hud.sequence_begun = true; t.events.push_back(begun("tailmanual"));
        CHECK(d.tick(t.input()).new_trick && d.name() == "Manual ");
        t = Tick{}; t.events.push_back(begun("tailmanual"));
        CHECK(d.tick(t.input()).modified_trick);
        t = Tick{}; t.state.hud.sequence_completed = true; d.tick(t.input());
        t = Tick{}; d.tick(t.input());
        t = Tick{}; t.events.push_back(begun("tailmanual"));
        CHECK(d.tick(t.input()).new_trick);
    }
    { // Cab names: a spin started riding fakie (allow-cab is taken when a trick starts fakie, not switch)
        TrickNameDisplay d(fx.lookup());
        Tick t = air(0); t.state.hud.sequence_begun = true; t.events.push_back(begun("ollie"));
        d.tick(t.input(false, true));
        t = air(1); d.tick(t.input(false, true)); d.tick(t.input(false, true));
        CHECK(d.name() == "FS Half-Cab ");
        t = air(-2); d.tick(t.input(false, true));
        CHECK(d.name() == "BS Cab 360 ");
    }
    { // a nollie trick riding fakie shows its fakie variant
        TrickNameDisplay d(fx.lookup());
        Tick t = air(0); t.state.hud.sequence_begun = true; t.events.push_back(begun("nollie_kickflip"));
        d.tick(t.input(false, true)); // sub_825E4D68 takes the fakie byte after this Start
        t = air(0); t.events.push_back(begun("nollie_kickflip")); d.tick(t.input(false, true));
        CHECK(d.name() == "Fakie Kickflip ");
    }
    { // a wipeout from a sequence closes the entry (status Landed -> None): the same trick next is a new entry
        TrickNameDisplay d(fx.lookup());
        Tick t = air(0); t.state.hud.sequence_begun = true; t.events.push_back(begun("ollie"));
        d.tick(t.input());
        t = Tick{}; t.state.hud.wipeout_in_sequence = true; t.state.hud.just_entered_wipeout = true; d.tick(t.input());
        t = Tick{}; d.tick(t.input());
        t = air(0); t.events.push_back(begun("ollie"));
        CHECK(d.tick(t.input()).new_trick);
    }
    if (failures) std::printf("%d failure(s)\n", failures); else std::printf("trick display name: all checks passed\n");
    return failures ? 1 : 0;
}
