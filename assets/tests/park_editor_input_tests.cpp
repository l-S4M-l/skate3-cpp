// SPDX-License-Identifier: GPL-3.0-only
// ==== skate.Park editor ==== Duplicate (clone) input tests: TU3's ReceiveInput key handlers of FE state 53 (park editor, 825C8D38)
// and 55 (open-world spawner, 825C61F8) over a fake GodHand. The clone modifier E+554 / S+72 is cInput::GetState(UI, 29) =
// TopLeftShoulderHeld (LB held, input.cfg; research/park_editor/fe.md 2.1, research/SESSION_MARKER.md): LB + A clones the
// highlighted object, LB + A while holding places and keeps holding a copy, LT is only fine tune. No game data needed.
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/assets/park_godhand.hpp"
#include <cstdio>
#include <initializer_list>
#include <vector>

using namespace skate3::assets;

namespace {
int g_failures = 0;
#define CHECK(cond)                                                                                                            \
    do {                                                                                                                       \
        if (!(cond)) {                                                                                                         \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                        \
            ++g_failures;                                                                                                      \
        }                                                                                                                      \
    } while (0)

// TU3 key codes (FeInput): A 2 / 46 released, B 3, X 5, LB 9 / 53 released, LT 10 / 54 released.
constexpr int kA = 2, kX = 5, kAUp = 46, kLB = 9, kLBUp = 53, kLT = 10, kLTUp = 54;

struct Fake {
    bool hover = true, holding = false, place_ok = true;
    int clones = 0, picks = 0, places = 0;
    std::vector<int> states;
};

void wire(ParkEditModel& m, Fake& f, bool spawner) {
    m.world_spawner = spawner;
    m.sim.emplace();
    auto& s = *m.sim;
    s.has_hover = s.has_selection = [&f] { return f.hover; };
    s.holding = [&f] { return f.holding; };
    s.clone_hover = [&f] { ++f.clones; f.holding = true; return true; };
    s.pick_up = [&f] { ++f.picks; f.holding = true; return true; };
    s.place = [&f] { if (!f.place_ok) return false; ++f.places; f.holding = false; return true; };
    s.held_within_budget = [] { return true; };
    m.send_state = [&f](int st) { f.states.push_back(st); };
}

void key(ParkEditModel& m, Fake& f, int k) { m.tu3_key(k, [&f](int st) { f.states.push_back(st); }); }

void free_cam(bool spawner) {
    { // LB held + A on the highlight: a copy becomes the held object (FreeCam_Clone), the duplicate footer on
        ParkEditModel m; Fake f; wire(m, f, spawner);
        m.lb_held = true;
        key(m, f, kLB);
        CHECK(m.duplicate);
        key(m, f, kA);
        if (!spawner) key(m, f, kAUp); // 53 acts on the A release (825CBB18 key 46), 55 on the press (825C70E0 key 2)
        CHECK(f.clones == 1);
        CHECK(f.picks == 0);
        CHECK(m.fe_mode == 3);
        key(m, f, kLBUp);
        m.lb_held = false;
        CHECK(!m.duplicate);
    }
    { // A alone: the highlighted object itself is picked up
        ParkEditModel m; Fake f; wire(m, f, spawner);
        key(m, f, kA);
        if (!spawner) key(m, f, kAUp);
        CHECK(f.picks == 1);
        CHECK(f.clones == 0);
        CHECK(m.fe_mode == 3);
    }
    { // LT + A is not the clone (LT is GodHand_AdvancedModifier / fine tune, not UI action 29)
        ParkEditModel m; Fake f; wire(m, f, spawner);
        key(m, f, kLT);
        key(m, f, kA);
        if (!spawner) key(m, f, kAUp);
        CHECK(f.clones == 0);
        CHECK(f.picks == 1);
    }
    { // LB with nothing highlighted: no duplicate mode (825CDAD8 / S: the hover test)
        ParkEditModel m; Fake f; wire(m, f, spawner);
        f.hover = false;
        m.lb_held = true;
        key(m, f, kLB);
        CHECK(!m.duplicate);
        key(m, f, kA);
        if (!spawner) key(m, f, kAUp);
        CHECK(f.clones == 0);
        CHECK(m.fe_mode == 1);
    }
}

void manipulate(bool spawner) {
    const auto held = [spawner](ParkEditModel& m, Fake& f) {
        f.holding = true;
        if (spawner) m.set_spawner_mode(3); else m.set_fe_mode(3);
        CHECK(m.fe_mode == 3);
    };
    { // LB + A: place, then hold copies of what was placed (place and clone), staying in manipulate
        ParkEditModel m; Fake f; wire(m, f, spawner); held(m, f);
        m.lb_held = true;
        key(m, f, kLB);
        CHECK(m.duplicate);
        key(m, f, kA);
        CHECK(f.places == 1);
        CHECK(f.clones == 1);
        CHECK(m.fe_mode == 3);
        CHECK(f.holding);
    }
    { // A alone: place and back to free cam
        ParkEditModel m; Fake f; wire(m, f, spawner); held(m, f);
        key(m, f, kA);
        CHECK(f.places == 1);
        CHECK(f.clones == 0);
        CHECK(m.fe_mode == 1);
    }
    { // a failed place clones nothing
        ParkEditModel m; Fake f; wire(m, f, spawner); held(m, f);
        f.place_ok = false;
        m.lb_held = true;
        key(m, f, kA);
        CHECK(f.clones == 0);
        CHECK(m.fe_mode == 3);
    }
    if (!spawner) { // 53: LT is fine tune (E+717) and never clones
        ParkEditModel m; Fake f; wire(m, f, spawner); held(m, f);
        key(m, f, kLT);
        CHECK(m.fine_tune);
        key(m, f, kLTUp);
        CHECK(!m.fine_tune);
        key(m, f, kLT);
        key(m, f, kA);
        CHECK(f.clones == 0);
        CHECK(m.fe_mode == 1);
    }
}
void group_select() { // 53 only
    ParkEditModel m; Fake f; wire(m, f, false);
    int begun = 0, ended = 0;
    m.sim->begin_group = [&] { ++begun; };
    m.sim->end_group = [&] { ++ended; };
    m.set_fe_mode(4);
    CHECK(begun == 1);
    m.set_fe_mode(6); // the quick menu, and back: the same group (825CC4F8)
    m.set_fe_mode(m.resume_mode);
    CHECK(m.fe_mode == 4);
    CHECK(begun == 1);
    CHECK(ended == 0);
    m.lb_held = true; // LB + X: copies of the group become the held object
    key(m, f, kX);
    CHECK(f.clones == 1);
    CHECK(m.fe_mode == 3);
    CHECK(ended == 1);
}
// The quick menu over group select (SetMode 825CC4F8): back in mode 4 the group picked so far is still there, not begun again.
void group_through_the_quick_menu() {
    ParkEditModel m; Fake f; wire(m, f, false);
    int begun = 0, ended = 0;
    m.sim->begin_group = [&] { ++begun; };
    m.sim->end_group = [&] { ++ended; };
    m.set_fe_mode(4);
    CHECK(begun == 1);
    m.set_fe_mode(6);
    m.set_fe_mode(m.resume_mode);
    CHECK(m.fe_mode == 4 && begun == 1 && ended == 0);
    m.set_fe_mode(1);
    CHECK(ended == 1);
}
// A challenge's input filter (E+536, a set bit = blocked; the bits' names: pause_submenus.hpp) the way 825C9580 and the key handlers ask it.
void lesson_filter() {
    const auto only = [](ParkEditModel& m, std::initializer_list<int> bits) {
        m.in_challenge = true;
        m.input_filter = ~std::uint64_t{0};
        for (const int b : bits) m.input_filter &= ~(std::uint64_t{1} << b);
    };
    { // the GodHand's locks: the sticks, up / down, RT and LT
        ParkEditModel m;
        CHECK(m.hand_locks() == 0);
        only(m, {19, 20});
        CHECK(m.hand_locks() == (kGodHandLockRotate | kGodHandLockModifier));
        only(m, {5, 19, 20, 34});
        CHECK(m.hand_locks() == 0);
        m.control = 1; // RB held
        only(m, {5, 6, 19, 20, 34});
        CHECK(m.hand_locks() == kGodHandLockForwardBack);
    }
    { // a step that wants the lit row: up / down belong to Catalog_Browse, A does not
        ParkEditModel m; Fake f; wire(m, f, false);
        m.supers.resize(1);
        m.supers[0].subs.resize(2);
        for (auto& sub : m.supers[0].subs) sub.items.resize(1);
        only(m, {11});
        m.fe_mode = 2;
        key(m, f, 13);
        CHECK(m.sub_index == 0);
        key(m, f, kA);
        CHECK(!m.selecting_sub);
    }
    { // A over nothing starts to count for a group, and let go it stops, also where picking up is blocked
        ParkEditModel m; Fake f; wire(m, f, false);
        f.hover = false;
        only(m, {13});
        key(m, f, kA);
        CHECK(m.a_armed);
        key(m, f, kAUp);
        CHECK(!m.a_armed);
        f.hover = true;
        key(m, f, kA);
        key(m, f, kAUp);
        CHECK(!m.a_armed && f.picks == 0 && f.clones == 0 && m.fe_mode == 1);
    }
    { // LB + A where only placing is allowed: placed, no copy. RB shows its hint but does not take hold.
        ParkEditModel m; Fake f; wire(m, f, false);
        f.holding = true;
        m.set_fe_mode(3);
        only(m, {4});
        key(m, f, 6);
        CHECK(m.hint == 1 && m.control == 2);
        key(m, f, 50);
        CHECK(m.hint == 0 && f.states.back() == 2);
        m.lb_held = true;
        key(m, f, kA);
        CHECK(f.places == 1 && f.clones == 0 && m.fe_mode == 1);
    }
    { // Start asks in every mode, whatever is blocked, and stays in the editor
        ParkEditModel m; Fake f; wire(m, f, false);
        only(m, {});
        for (const int mode : {1, 2, 3, 4}) {
            m.fe_mode = mode;
            m.challenge_question = false;
            key(m, f, 0);
            CHECK(m.challenge_question && m.fe_mode == mode);
        }
        m.fe_mode = 1;
        m.in_challenge = m.challenge_question = false;
        m.input_filter = 0;
        key(m, f, 0);
        CHECK(!m.challenge_question && m.fe_mode == 0);
    }
    { // Y let go in the list no longer goes on deleting back in the free camera
        ParkEditModel m; Fake f; wire(m, f, false);
        key(m, f, 4);
        CHECK(m.y_deleting);
        m.set_fe_mode(2);
        m.set_fe_mode(1);
        CHECK(!m.y_deleting);
    }
}
} // namespace

int main() {
    lesson_filter();
    group_through_the_quick_menu();
    free_cam(false);
    free_cam(true);
    manipulate(false);
    manipulate(true);
    group_select();
    if (g_failures) { std::printf("%d failure(s)\n", g_failures); return 1; }
    std::printf("park_editor_input_tests: all passed\n");
    return 0;
}
