// SPDX-License-Identifier: GPL-3.0-only
// challenge_reactions.hpp: what the original's code has the camera man and the announcers say about the player's skating and a contest's
// standings; and the gates a line has to pass (spch_speech.hpp Gate). Made-up play, the retail thresholds.
#include "challenge_reactions.hpp"
#include "spch_speech.hpp"

#include <cstdio>

using namespace skate3::viewer;
using namespace skate3::viewer::reactions;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}
constexpr Limits kLimits{200.f, 450.f, 2.f, 1.5f, 0.4f, 1.f, 100.f, 225.f, 400.f, 3.f, 1.96f, 0.88f, 3.f, 9.f, 0.4f, 15.f, 300.f, 480.f, 100000.f, 8533.f,
                         21.f, 18.f, 110.f, 800000.f, 500000.f, 250000.f, 49.f, 51.f, 115.f, 85.f, 25.f, 135.f, 69.f, 71.f, 0.21f, 0.37f, 0.6f, 1.f, 12.f};
constexpr float kStep = 1.f / 60.f;
const Trick kFlip{2, 0x10, 0}, kPlain{}, kLate{4, 0x20, 0x1, 2};

struct Play {
    Reactions reactions{kLimits};
    Skater me;
    Challenge challenge;
    std::mt19937 random{7};
    std::vector<Line> said;
    Play(int type, int host) {
        challenge.id = "test";
        challenge.type = type;
        challenge.host = host;
        challenge.team = true; // (no word a second about the standings)
        me.wheels = 4;
    }
    void run(float seconds) {
        for (int n = static_cast<int>(seconds * 60.f + 0.5f); n > 0; --n) {
            for (auto& line : reactions.update(me, challenge, kStep, random)) said.push_back(line);
            me.landed.reset(); // (these last one tick)
            me.sketchy = false;
            me.hits = {};
            challenge.fallen = 0;
            challenge.since_points += kStep;
            if (challenge.left) *challenge.left = (std::max)(0.f, *challenge.left - kStep);
        }
    }
    int count(int id) const { return static_cast<int>(std::count_if(said.begin(), said.end(), [&](const Line& line) { return line.id == id; })); }
    bool heard(int id, std::array<std::uint32_t, 4> words = {}, int about = 0) const {
        return std::any_of(said.begin(), said.end(), [&](const Line& line) { return line.id == id && line.words == words && line.about == about; });
    }
};
constexpr int kStreet = 8, kFilm = 7, kDemo = 2, kNone = 55, kCameraMan = 40, kCyrus = 36, kNobody = 104;

void lines_of_tricks() {
    Play film(kFilm, kCameraMan);
    film.me.landed = {400.f, {&kFlip}};
    film.run(0.1f);
    check(film.said.empty(), "the camera man says nothing about a small line");
    film.me.landed = {500.f, {&kPlain, nullptr, &kFlip}};
    film.run(0.1f);
    check(film.count(101) == 1 && film.heard(101, {2}), "the camera man praises the line's good trick");

    Play contest(kStreet, kCyrus);
    contest.me.landed = {500.f, {&kFlip}};
    contest.run(0.5f);
    check(contest.said.empty(), "the announcers wait for the contest to count the line");
    contest.me.landed = {500.f, {&kFlip}};
    contest.run(0.05f);
    contest.challenge.since_points = 0.f; // (its script says so a moment after)
    contest.run(0.5f);
    check(contest.count(443) == 1 && contest.heard(443, {0x10, 0}) && contest.heard(417, {2}) && contest.heard(419, {0}) && !contest.count(101), "the announcers name the trick, once");
}
void bails() {
    for (const int host : {kCameraMan, kCyrus}) {
        Play play(host == kCyrus ? kStreet : kFilm, host);
        play.me.trick = &kFlip;
        play.me.in_air = true;
        play.run(0.1f);
        play.me.trick = nullptr;
        play.me.in_air = false;
        play.me.bailing = play.me.groin = play.me.vehicle = true;
        play.me.head = 2.f;
        play.me.hits = {0, 0, 2};
        play.run(1.f);
        check(play.said.empty(), "nothing is said before the bail is over");
        play.me.bail_over = true;
        play.run(1.f);
        play.me = {};
        play.run(1.f);
        if (host == kCameraMan) check(play.count(818) == 1 && play.count(817) == 1 && play.count(716) == 1 && play.heard(104, {4}) && play.said.size() == 4, "the camera man after a bail");
        else check(play.count(432) == 1 && play.count(431) == 1 && play.heard(471, {0x10, 0}) && play.heard(422, {4}) && play.said.size() == 4, "the announcers after a bail");
    }
    Play rail(kStreet, kCyrus);
    rail.me.grinding = true;
    rail.run(0.2f);
    rail.me.grinding = false;
    rail.me.bailing = true;
    rail.run(0.5f);
    rail.me.bailing = false;
    rail.run(0.1f);
    check(rail.heard(347, {1}) && !rail.count(422), "a bail off a rail");
    Play late(kStreet, kCyrus);
    late.me.trick = &kLate;
    late.me.in_air = true;
    late.run(0.2f);
    check(late.count(452) == 1 && late.heard(452, {2}), "a late flip");
    late.me.bailing = true;
    late.run(0.2f);
    check(late.count(472) == 1, "a late flip that was not landed");
}
void rails() {
    Play play(kStreet, kCyrus);
    const auto grind = [&](float seconds) { play.me.grinding = true; play.me.wheels = 0; play.run(seconds); play.me.grinding = false; };
    play.me.points = 100.f;
    play.me.rail_side = 2;
    grind(0.3f);
    check(play.said.empty(), "a short grind");
    grind(1.f);
    check(play.heard(313, {2}) && play.heard(314, {2}) && play.count(313) == 1, "a grind, and a longer one");
    play.run(0.2f);
    grind(0.2f);
    check(!play.count(348), "two rails are no bounce");
    play.run(0.2f);
    grind(0.2f);
    check(play.count(348) == 1, "the third rail in a row");
    play.me.wheels = 4;
    play.run(0.1f);
    check(!play.count(315), "the grind waits for its points");
    play.me.points = 400.f;
    play.run(0.5f);
    check(play.count(315) == 1 && play.heard(315, {2}), "what the grind was worth");
}
void airs_and_feet() {
    for (const bool spoken : {false, true}) {
        Play play(kStreet, kCyrus);
        play.me.in_air = true;
        play.me.air_height = 1.5f;
        play.run(0.3f);
        check(play.said.empty(), "a small jump");
        play.me.air_height = 2.5f;
        play.me.landing_up = 0.5f;
        play.run(0.3f);
        check(play.count(475) == 1, "a big air, once");
        if (spoken) play.reactions.spoken(475);
        play.me.in_air = false;
        play.me.air_height = 0.f;
        play.me.sketchy = true;
        play.run(0.5f);
        check(spoken ? play.heard(476, {2}) : !play.count(476), "its landing, when the air itself was spoken of");
        check(play.count(427) == 1, "a sketchy landing");
    }
    Play walk(kStreet, kCyrus);
    walk.me.on_foot = true;
    walk.run(2.9f);
    check(walk.said.empty(), "just stepped off");
    walk.run(7.f);
    check(walk.count(320) == 1 && walk.count(321) == 1, "off the board for a while");
    Play thrown(kStreet, kCyrus);
    thrown.me.on_foot = thrown.me.running_out = true;
    thrown.run(0.5f);
    thrown.me.running_out = false;
    thrown.run(10.f);
    check(thrown.count(479) == 1 && !thrown.count(320) && thrown.count(321) == 1, "ran a fall out");
}
void banter() {
    Play play(kStreet, kCyrus);
    auto& c = play.challenge;
    c.team = false;
    c.left = 90.f;
    c.standings = {{3, 1200.f}, {0, 1000.f}, {1, 500.f}};
    play.run(19.f);
    check(play.count(489) == 1 && play.heard(489, {}, 3) && play.count(414) > 16, "a pro has led for a while");
    play.run(28.f);
    check(play.heard(496, {8u | 4u}), "half time, behind");
    c.standings = {{0, 1500.f}, {3, 1200.f}, {1, 500.f}};
    play.run(0.1f);
    check(!play.count(487) && !play.count(490), "from second to first");
    c.standings = {{3, 1900.f}, {1, 1800.f}, {0, 1500.f}};
    play.run(0.1f);
    c.standings = {{3, 1900.f}, {0, 1850.f}, {1, 1800.f}};
    play.run(0.1f);
    check(play.count(490) == 1, "a place gained");
    c.standings = {{3, 1900.f}, {1, 1800.f}, {0, 1500.f}};
    play.run(0.1f);
    c.standings = {{0, 2000.f}, {3, 1900.f}, {1, 1800.f}};
    play.run(0.1f);
    check(play.count(487) == 1 && play.count(490) == 1, "from third to first");
    c.fallen = 3;
    c.fallen_at = 20.f;
    play.run(0.1f);
    check(!play.count(480), "a fall far away");
    c.fallen = 3;
    c.fallen_at = 5.f;
    play.run(0.1f);
    check(play.heard(480, {}, 3), "a pro falls near the player");

    c.leader = 3;
    c.part = 2;
    int again = 0, first = 0;
    for (int n = 0; n < 400; ++n)
        for (const auto& line : play.reactions.overall(c, play.random)) {
            if (line.id == 426 && line.about == 3 && line.words == std::array<std::uint32_t, 4>{0, 0, 0, 2}) ++first;
            else if (line.id == 445 && n > 0) ++again;
        }
    check(first + again == 400 && again > 30 && again < 100, "who leads the overall standings");
    c.leader = -1;
    check(play.reactions.overall(c, play.random).empty(), "no overall standings");

    Play demo(kDemo, kCyrus);
    demo.challenge.team = false;
    demo.challenge.left = 100.f;
    demo.challenge.target = 5000.f;
    demo.challenge.standings = {{0, 2000.f}};
    demo.run(68.f);
    check(!demo.count(440), "too early to tell");
    demo.run(4.f);
    check(demo.heard(440, {2}) && !demo.count(441), "on the way to a demo's points");

    Play team(kStreet, kCyrus);
    auto& t = team.challenge;
    t.team_bits = {1, 0x100};
    t.left = 90.f;
    t.standings = {{0, 300.f, 0}, {2, 200.f, 1}, {1, 100.f, 0, true}};
    team.run(1.1f);
    check(team.heard(499, {1}) && !team.count(414), "which team leads");
    t.standings = {{2, 900.f, 1}, {0, 300.f, 0}, {1, 100.f, 0, true}};
    team.run(0.1f);
    check(!team.count(450), "the lead has just changed");
    t.standings[0].points = 1000.f;
    team.run(0.1f);
    check(team.heard(450, {0, 0, 0x100}, 2), "the leading team's best");
    check(leading_team(t) == 0x100, "the other team's bit");
    t.fallen = 1;
    team.run(0.1f);
    check(team.heard(480, {0, 4}), "a team mate falls");
}
void clocks() {
    Play film(kFilm, kCameraMan);
    film.run(16.f);
    check(film.count(713) == 1, "the camera man on the time");
    Play roam(kNone, kNobody);
    roam.challenge.id.clear();
    roam.challenge.career = roam.challenge.reda_reminds = true;
    roam.me.touched = false;
    roam.run(301.f);
    check(roam.count(835) == 1, "nobody at the pad");
    roam.reactions.spoken(835);
    roam.me.touched = true;
    roam.run(1.f);
    check(roam.count(837) == 1, "somebody is back");
    roam.run(180.f);
    check(roam.count(8533) == 1, "Reda reminds the player of the story");
    roam.challenge.sales = 100000.f;
    roam.run(500.f);
    check(roam.count(8533) == 1, "not a skater who sells boards");
}
void gates() {
    using namespace spch_speech;
    std::mt19937 random(3);
    Gate gate;
    Tuning tune;
    Scene scene;
    tune.repeat = 20.f;
    tune.reda_repeat = 5.f;
    tune.speaker_gap = 4.f;
    tune.not_after = {{77u, 30.f}};
    check(gate.open(2, 40, 7, tune, scene, 0., random), "a first line");
    gate.said(2, 40, 7, 0.);
    check(!gate.open(2, 40, 7, tune, scene, 19., random) && gate.open(2, 40, 7, tune, scene, 20., random), "the same line again");
    check(!gate.open(2, 40, 8, tune, scene, 3., random) && gate.open(2, 40, 8, tune, scene, 4., random) && gate.open(3, 40, 8, tune, scene, 3., random), "the speaker's pause");
    gate.said(2, 30, 7, 0.);
    check(gate.open(2, 30, 7, tune, scene, 6., random), "Reda may repeat a line sooner");
    gate.said(2, 40, 77, 30.);
    check(!gate.open(2, 40, 7, tune, scene, 59., random) && gate.open(2, 40, 7, tune, scene, 61., random), "not soon after that one");
    const auto passes = [&](const Tuning& t, const Scene& s) { return Gate{}.open(3, 36, 1, t, s, 100., random); };
    Tuning clock;
    clock.clock_min = 9.f;
    clock.left_min = 15.f;
    clock.speed_min = 10.f;
    check(passes(clock, {55, 9.f, 15.f, 10.f}) && !passes(clock, {55, 8.f, 15.f, 10.f}) && !passes(clock, {55, 9.f, 14.f, 10.f}) && !passes(clock, {55, 9.f, 15.f, 9.f}), "the clock and the speed");
    Tuning blocked;
    blocked.blocked_types = {55u, 9u};
    blocked.not_in_team = blocked.not_solo = blocked.not_with_target = true;
    Scene film{7};
    check(passes(blocked, film) && !passes(blocked, {55}) && !passes(blocked, {9}), "the kinds of challenge");
    for (bool Scene::* what : {&Scene::team, &Scene::solo_run, &Scene::target, &Scene::replay}) {
        auto other = film;
        other.*what = true;
        check(!passes(blocked, other) && (what == &Scene::replay || passes({}, other)), "a team contest, a solo round, a target, a replay");
    }
    Tuning replay;
    replay.in_replay = true;
    film.replay = true;
    check(passes(replay, film), "the lines of a replay");
    Tuning half;
    half.probability = 50.f;
    int heard = 0;
    for (int n = 0; n < 1000; ++n) heard += passes(half, {});
    check(heard > 420 && heard < 580, "one time in two");
}
} // namespace

int main() {
    lines_of_tricks();
    bails();
    rails();
    airs_and_feet();
    banter();
    clocks();
    gates();
    if (!failures) std::printf("challenge reactions: ok\n");
    return failures ? 1 : 0;
}
