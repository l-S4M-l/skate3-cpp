// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== career story ==== What the original's CODE makes the camera man (or Reda) and a contest's two announcers say, beside the lines a
// challenge's script asks for: the player's landed lines, bails, grinds, big airs and special tricks, leaving the board, the clock and the
// standings. RECOVERED from TU3, the functions at each rule; research/CAREER_STORY.md section 68. Here is WHAT may be said and when; whether
// it is said is up to the event's own tuning (spch_speech.hpp Gate), who says it to the caller (main.cpp speak_challenge_lines).
#include "skate3/assets/attrib_vlt.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::viewer::reactions {

// A line by its mission speech number. `words`: the event's parameters 2 to 5 (of the camera man's 101 and 104 the first is parameter 1).
// `about`: the contestant whose name the sentence says, 0 none. A number from 5000 on is a stream of Reda's.
struct Line { int id = 0; bool announcer = false; std::array<std::uint32_t, 4> words{}; int about = 0; };

// The thresholds: aud_speech/default of data/db/skatercollections, read at run time (the numbers behind the keys: what is there).
enum Limit : std::size_t {
    line_announcer, line_camera, points_age, head_knock, rail_lock, rail_mid, rail_small, rail_medium, rail_large, rail_bounces, air_height, air_flat,
    foot_seconds, foot_long, run_out_seconds, warn_every, idle_seconds, remind_seconds, remind_sales, remind_line, sponsor_after, lead_seconds, lead_percent,
    fame_high, fame_middle, fame_low, half_from, half_to, ahead_percent, level_percent, early_seconds, early_percent, target_from, target_to,
    target_low, target_middle, target_high, team_points, fall_distance, limit_count
};
using Limits = std::array<float, limit_count>;
inline constexpr std::array<std::uint64_t, limit_count> kLimitKeys{
    0x07C110D8988D8B49ull, 0x1E514906FDD7520Eull, 0xF90DBEB059BEBA3Dull, 0xFC2CACAA802A674Full, 0xA1C441E16307FE2Bull, // 200, 450, 2 s, 1.5, 0.4 s
    0xCAF506C5AE525B60ull, 0xBEF1F62E0D740754ull, 0x0206F3717969CC28ull, 0x2BC9F9356CC0A364ull, 0x51821A98CB33F6EFull, // 1 s, 100, 225, 400, 3
    0x078F94DA96A3C554ull, 0xFCF749D029619398ull, 0x29DB8C8B1B5BBE2Cull, 0x4DB20129598DB1FFull, 0x9D354410513459ACull, // 1.96 m, 0.88, 3 s, 9 s, 0.4 s
    0x5EDA2B57FB10C4DEull, 0x3CE3CCD2E79B1466ull, 0x90B3E08907B7C8D3ull, 0xD007A73CFD4AC3E9ull, 0x8C47AA2EAD95EAA4ull, // 15 s, 300 s, 480 s, 100,000, 8533
    0xD5072276AA3DA1AFull, 0x268A8B55C7363B5Full, 0xFA8A8923414B5A32ull, 0x0847ADF5B0A91F69ull, 0xE20B6E9686A0204Cull, // 21 s, 18 s, 110 %, 800,000, 500,000
    0x31F0C1E00943DB10ull, 0x25C8AF7B410BAE06ull, 0xA788F30B02D5CE6Full, 0x30D49E8B50B336CEull, 0x1A0C0FAA9AAAB12Aull, // 250,000, 49 %, 51 %, 115 %, 85 %
    0xF465DCCD0B1ACD6Cull, 0xCEE5DA5AD43AE7A1ull, 0xF91BA2CD9A7FFD30ull, 0x00B7D7A895AA639Dull, 0xE7E2EFF0951DD12Cull, // 25 s, 135 %, 69 %, 71 %, 0.21
    0x4484FFB6F294924Cull, 0x1C9C8B684FED9659ull, 0x84C1FEC50E2D396Eull, 0x887C1D3324B12C4Aull};                       // 0.37, 0.6, 1, 12 m
inline std::optional<Limits> read_limits(const assets::AttribDatabase& db) {
    const auto* record = db.find_collection(0xB29C3B2C13D96482ull, 0xD7EDBD362D7D2152ull);
    if (!record) return std::nullopt;
    Limits out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto found = db.resolve_field(*record, kLimitKeys[i]);
        if (!found || !found->value || found->value->raw.size() < 4) return std::nullopt;
        out[i] = found->value->type == assets::attrib_hash64("EA::Reflection::Int32") ? static_cast<float>(found->value->as_int32()) : found->value->as_float();
    }
    return out;
}

// What a scoring_trick record tells the speech: how good a trick it is (0 nothing to say, 1, 2, 4), the words that name it, and what
// sort of trick it is. `held`: a tweaked grab (eSk8AudioTweakTypes), after which no other grab of that air is called a tap. `side`: of a
// trick on a rail, 1 frontside, 2 backside, 4 a darkslide.
struct Trick { std::uint32_t tier = 0, name = 0, name_two = 0, late_flip = 0, finger_flip = 0, side = 0; bool style = false, held = false, under_flip = false; };
inline Trick read_trick(const assets::AttribDatabase& db, std::string name) {
    for (auto& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    Trick out;
    out.side = name.find("darkslide") != std::string::npos ? 4u : name.starts_with("fs_") ? 1u : 2u;
    const auto* record = db.find_collection(0x6918469984A8C596ull, assets::attrib_hash64(name));
    if (!record) return out;
    const auto word = [&](std::uint64_t key) {
        const auto found = db.resolve_field(*record, key);
        return found && found->value && found->value->raw.size() >= 4 ? found->value->as_u32() : 0u;
    };
    out.tier = word(0xF0A9EB2C4BAFA529ull);
    out.name = word(0xB415B189CFA427F7ull);
    out.name_two = word(0x603E2BA77B355EB5ull);
    out.late_flip = word(0xF53ACA6D07A92115ull);
    out.finger_flip = word(0x79C3B974BE9C1E20ull);
    out.held = word(0x227643980ACFAEA6ull) != 0;
    out.under_flip = word(0x8C3025DB4D1761AFull) == 38; // eSk8AudioTrickID: under flip
    if (const auto found = db.resolve_field(*record, 0x821ABE0B4B9D67D4ull); found && found->value && !found->value->raw.empty())
        out.style = std::any_of(found->value->raw.begin(), found->value->raw.end(), [](std::uint8_t b) { return b != 0; });
    return out;
}

// The player in one physics tick, as TU3's audio record of a skater has it (FillSkaterData 827A1B78 -> SFXCTL_PlayerPhysics 824B0DA8).
struct Skater {
    bool in_air = false, grinding = false, on_foot = false, hippy_jump = false, running_out = false, bailing = false, bail_over = false;
    bool in_line = false, tapped = false;               // a line of tricks is open; it holds one that was only tapped
    int wheels = 0, half_turns = 0;                     // wheels on the ground; the air's half turns so far
    std::uint32_t rail_side = 0;                        // Trick::side of the trick on the rail
    const Trick* trick = nullptr; bool counts = false;  // the trick being done; it has lasted long enough to count
    float points = 0.f;                                 // the number on the trick display
    float air_height = 0.f, landing_up = 0.f;           // how high the jump goes over its start; how level the ground is it comes down on
    bool sketchy = false;                               // an air was landed in this tick, badly
    bool groin = false, vehicle = false; float head = 0.f; // of a bail: hit there, by a car, the hardest knock of the head
    std::array<int, 3> hits{};                          // body parts that hit something in this tick, by strength
    struct Landed { float points = 0.f; std::vector<const Trick*> tricks; };
    std::optional<Landed> landed;                       // a line ended in this tick, not by a bail: its last four tricks
    bool touched = true;                                // the pad is being used
};
// The running challenge as the audio system keeps it (AudioSystem +892 .. +1040, filled by 82488330), and the career.
struct Challenge {
    std::string id;                                     // empty: none runs
    int type = 55, host = 104;                          // eChallengeType (55 none); who hosts it (eSk8Characters, 104 nobody)
    std::optional<float> left;                          // the clock on the HUD while it runs
    bool team = false, solo_run = false;                // a team contest; a round in which the skaters ride one by one
    float target = 0.f;                                 // the points a demo wants, 0 none
    std::uint32_t sponsor = 0;                          // its sponsor's bit, 0 none
    struct Standing { int id = 0; float points = 0.f; int side = 0; bool mate = false; }; // side: 0 the player's team, 1 the other
    std::vector<Standing> standings;                    // the best first
    std::array<std::uint32_t, 2> team_bits{};           // what the announcers call the player's team and the other one
    float since_points = 1e9f;                          // since the contest last counted something the player did
    int fallen = 0; float fallen_at = 0.f;              // a contestant who came off the board in this tick, and how far from the player
    bool reel_shown = false;                            // the challenge has shown a replay
    int leader = -1; std::uint32_t part = 0;            // of the overall standings on show: who is first; which sentences fit this round (parameter 5)
    bool career = false, reda_reminds = false; float sales = 0.f; // the career is on; Reda may remind the player; all board sales
};
// The bit of the team that has more points, 0 at a tie (82489958).
inline std::uint32_t leading_team(const Challenge& c) {
    std::array<float, 2> sum{};
    for (const auto& row : c.standings) if (row.side == 0 || row.side == 1) sum[static_cast<std::size_t>(row.side)] += row.points;
    return !c.team || sum[0] == sum[1] ? 0u : c.team_bits[sum[0] > sum[1] ? 0 : 1];
}

class Reactions {
public:
    explicit Reactions(std::optional<Limits> limits) : limits_(limits) {}
    // The challenge's clock: seconds gone and left of the HUD's; without one the seconds since the challenge began, nothing left.
    float gone() const { return gone_; }
    float left() const { return left_; }

    // The running challenge, its clock and what is on show: part of update(); alone (with 0 seconds) while the challenge holds the game.
    void watch(const Challenge& c, float dt) { // 82488330
        if (c.id != id_) { id_ = c.id; since_ = 0.f; chatting_ = true; overall_leader_ = -1; }
        else since_ += dt;
        if (c.reel_shown) chatting_ = false; // +912: a replay on show ends the photographer's chat for this challenge
        full_ = c.left ? (std::max)(full_, *c.left) : 0.f; // (a new clock begins anew)
        left_ = c.left.value_or(0.f);
        gone_ = c.left ? full_ - left_ : since_;
    }

    // One physics tick (none while the game is paused, in a menu or under a cutscene). The lines TU3 asks for in it, in its order.
    std::vector<Line> update(const Skater& s, const Challenge& c, float dt, std::mt19937& random) {
        watch(c, dt);
        if (!limits_) return {};
        out_.clear();
        announcers_ = c.host == 35 || c.host == 36;
        camera_ = c.type == 55 || c.host == 40 || c.host == 30 || c.host == 31; // 824ACD00
        keep_trick(s);
        landed(s, c, dt, random);
        bail(s);
        if (s.sketchy) { // 8248C5B8
            if (c.type != 55) announcer(427);
            if (c.type == 38 && c.host == 30) camera(1005);
        }
        rail(s, dt);
        specials(s, dt);
        air(s);
        foot(s, dt);
        if (c.fallen > 0 && c.fallen_at < limit(fall_distance)) { // 824DB688
            const bool mate = std::any_of(c.standings.begin(), c.standings.end(), [&](const auto& row) { return row.id == c.fallen && row.mate; });
            announcer(480, {0u, mate ? 4u : 0u}, mate ? 0 : c.fallen);
        }
        if (announcers_) banter(c, dt, random);
        clocks(s, c, dt);
        return std::exchange(out_, {});
    }
    // The line was really said: some of the original's flags are set only then.
    void spoken(int id) {
        if (id == 475 || id == 477) air_.said = id;
        else if (id == 412) banter_.early = true;
        else if (id == 835) absent_ = true;
    }
    // 8248C988: a contest's overall standings are looked at for the first time after a round.
    std::vector<Line> overall(const Challenge& c, std::mt19937& random) {
        if (c.leader < 0 || (c.host != 35 && c.host != 36)) return {};
        if (std::exchange(overall_leader_, c.leader) == c.leader && random() % 100u <= 15u) return {{445, true}};
        return {{426, true, {0u, c.leader == 0 ? 1u : 0u, 0u, c.part}, c.leader}};
    }

private:
    float limit(Limit which) const { return (*limits_)[which]; }
    void announcer(int id, std::array<std::uint32_t, 4> words = {}, int about = 0) { if (announcers_) out_.push_back({id, true, words, about}); }
    void camera(int id, std::array<std::uint32_t, 4> words = {}) { if (camera_) out_.push_back({id, false, words}); }
    static int percent(float part, float whole) { return static_cast<int>(part * 100.f / whole); }

    void keep_trick(const Skater& s) { // 824B2430: the last trick is remembered through a bail, else for ten ticks
        if (s.trick) { last_ = *s.trick; last_for_ = 10; }
        else if (!s.bailing && last_for_-- <= 0) { last_ = {}; last_for_ = 0; }
        if (s.in_air) {
            const int turns = std::abs(s.half_turns);
            spins_ = turns > 5 ? 8u : turns == 5 ? 4u : turns == 4 ? 2u : turns == 3 ? 1u : 0u;
        }
    }
    // A landed line: one of its last tricks is praised. 8248BA80; the announcers' half 8248C268 only when the contest has just counted
    // something of the player's (its script says so a moment after the line has ended).
    void landed(const Skater& s, const Challenge& c, float dt, std::mt19937& random) {
        if (s.landed) {
            std::vector<const Trick*> known;
            for (const auto* trick : s.landed->tricks) if (trick && trick->tier) known.push_back(trick);
            if (!known.empty()) {
                const Trick& trick = *known[random() % known.size()];
                if (s.landed->points > limit(line_announcer)) { praised_ = trick; praise_for_ = 0.25f; }
                if (s.landed->points > limit(line_camera)) camera(101, {trick.tier});
            }
        }
        if (praise_for_ <= 0.f) return;
        praise_for_ -= dt;
        if (c.since_points >= limit(points_age)) return;
        praise_for_ = 0.f;
        announcer(443, {praised_.name, praised_.name_two});
        announcer(417, {praised_.tier});
        announcer(419, {praised_.style ? 1u : 0u});
    }
    // 824BD358, once in a bail, when it is over. The hits before it count too.
    void bail(const Skater& s) {
        for (std::size_t i = 0; i < hits_.size(); ++i) hits_[i] += s.hits[i];
        if (s.bailing) {
            if (!bail_.on) { bail_ = {}; bail_.on = true; bail_.rail = was_grinding_; }
            bail_.groin |= s.groin;
            bail_.vehicle |= s.vehicle;
            bail_.head |= s.head > limit(head_knock);
        }
        was_grinding_ = s.grinding;
        if (bail_.on && !bail_.told && (s.bail_over || !s.bailing)) {
            bail_.told = true;
            if (bail_.groin) { announcer(432); camera(818); }
            if (bail_.head) { announcer(431); camera(817); }
            if (bail_.vehicle) camera(716);
            const auto [few, many] = hits_[2] > 3 ? std::pair{4u, 8u} : hits_[2] > 1 ? std::pair{4u, 4u} : hits_[1] > 2 ? std::pair{2u, 2u} : std::pair{1u, 1u};
            camera(104, {many});
            if (last_.name || last_.name_two) announcer(471, {last_.name, last_.name_two}); // (the trick that failed)
            announcer(bail_.rail ? 347 : 422, {few});
            hits_ = {};
        }
        if (!s.bailing) bail_ = {};
    }
    void rail(const Skater& s, float dt) { // 824C45D0. A hop from one rail to the next goes on with the same count
        auto& r = rail_;
        if (s.grinding) {
            if (!r.lock && r.seconds >= limit(rail_lock)) { r.lock = true; r.points = s.points; announcer(313, {s.rail_side}); }
            if (!r.mid && r.seconds >= limit(rail_mid)) { r.mid = true; announcer(314, {s.rail_side}); }
            if (!r.bounced) {
                if (std::exchange(r.off, false)) ++r.count;
                if (static_cast<float>(r.count) >= limit(rail_bounces)) { r.bounced = true; announcer(348); }
            }
            r.seconds += dt;
            return;
        }
        bool done = !r.lock || s.bailing || s.on_foot;
        if (r.lock && s.wheels <= 0) r.off = true;
        else if (r.lock && s.points != r.points) { // (the number moves once more when the wheels are down)
            const float gained = s.points - r.points;
            const std::uint32_t size = gained >= limit(rail_large) ? 4u : gained >= limit(rail_medium) ? 2u : gained >= limit(rail_small) ? 1u : 0u;
            if (size) announcer(315, {size});
            done = true;
        }
        if (done) r = {};
    }
    void specials(const Skater& s, float dt) { // 824CD390: each once until the player has been on the ground for two seconds
        auto& t = specials_;
        if (s.in_air) t.seconds = 2.f;
        else if (t.seconds > 0.f) t.seconds -= dt;
        else t = {};
        if (std::exchange(was_in_line_, s.in_line) && !s.in_line && !s.bailing && !s.running_out && spins_) announcer(451, {spins_});
        if (s.trick) {
            if (!t.late && s.trick->late_flip) { t.late = true; t.late_flip = s.trick->late_flip; announcer(452, {t.late_flip}); }
            if (!t.finger && s.trick->finger_flip) { t.finger = true; t.finger_flip = s.trick->finger_flip; announcer(454, {t.finger_flip}); }
            if (!t.under && s.trick->under_flip) { t.under = true; announcer(453); }
            if (s.trick->held && s.counts) t.tap = true; // (a grab that was held: no word about taps in this air)
        }
        if (!t.tap && s.in_air && s.tapped) { t.tap = true; announcer(456); }
        if (s.bailing && !t.bail) {
            if (t.late) { if (t.late_flip) { t.bail = true; announcer(472, {t.late_flip}); } }
            else if (t.finger && t.finger_flip) { t.bail = true; announcer(473, {t.finger_flip}); }
        }
    }
    void air(const Skater& s) { // 824DAD68
        if (s.in_air) {
            if (!air_.asked && s.air_height > limit(air_height)) { air_.asked = true; announcer(s.landing_up >= limit(air_flat) ? 477 : 475); }
            air_.wait = 5;
            air_.sketchy = false;
            return;
        }
        air_.sketchy |= s.sketchy;
        if (!air_.asked || air_.wait-- > 0) return;
        if (air_.said) announcer(air_.said + 1, {air_.sketchy ? 2u : s.bailing || s.running_out ? 4u : 1u});
        air_ = {};
    }
    void foot(const Skater& s, float dt) { // 824DB200
        auto& f = foot_;
        if (!s.on_foot) { f = {}; return; }
        f.hippy |= s.hippy_jump; // (off the board only to jump over something)
        if (f.hippy) return;
        if (s.bailing || s.running_out) f.off = true; // (not of their own will)
        if (!f.off && (f.seconds += dt) >= limit(foot_seconds)) { f.off = true; announcer(320); }
        if (!f.longer && (f.long_seconds += dt) >= limit(foot_long)) { f.longer = true; announcer(321); }
        if (s.running_out && !f.ran && (f.run_seconds += dt) >= limit(run_out_seconds)) { f.ran = true; announcer(479); }
    }
    // 824CF350, in every tick of a challenge the announcers host.
    void banter(const Challenge& c, float dt, std::mt19937& random) {
        auto& b = banter_;
        const std::uint32_t leading = leading_team(c);
        if ((b.second += dt) >= 1.f) {
            b.second = 0.f;
            if (!c.team) announcer(414);
            else if (leading) announcer(499, {leading});
        }
        if (!b.sponsor && gone_ > limit(sponsor_after)) { b.sponsor = true; announcer(433, {c.sponsor}); }
        if (gone_ <= 0.f) { // a new round's clock
            const float second = b.second;
            b = {};
            b.second = second;
            b.half = std::uniform_real_distribution<float>(limit(half_from), limit(half_to))(random);
            b.most = std::uniform_real_distribution<float>(limit(target_from), limit(target_to))(random);
            return;
        }
        const auto me = std::find_if(c.standings.begin(), c.standings.end(), [](const auto& row) { return row.id == 0; });
        if (me != c.standings.end()) {
            const auto& first = c.standings.front();
            const float second = c.standings.size() > 1 ? c.standings[1].points : 0.f, mine = me->points;
            const int rank = static_cast<int>(me - c.standings.begin()) + 1;
            const float part = full_ > 0.f ? gone_ / full_ * 100.f : 0.f;
            const auto named = [](const Challenge::Standing& row) { return row.id > 0 && !row.mate ? row.id : 0; };
            if (first.points > 0.f && second > 0.f) {
                if (first.id != b.leader) { b.leader = first.id; b.quiet = 0.f; b.lead = false; }
                else if ((b.quiet += dt) >= limit(lead_seconds) && !b.lead && percent(first.points, second) >= static_cast<int>(limit(lead_percent))) {
                    b.lead = true;
                    if (first.id == 0) announcer(488, {c.sales > limit(fame_high) ? 8u : c.sales > limit(fame_middle) ? 4u : c.sales > limit(fame_low) ? 2u : 1u});
                    else announcer(489, {}, named(first));
                }
            }
            if (!b.how && part >= b.half)
                if (const float rival = rank == 1 ? second : first.points; mine > 0.f && rival > 0.f) {
                    const int share = percent(mine, rival);
                    b.how = true;
                    announcer(496, {8u | (share >= static_cast<int>(limit(ahead_percent)) ? 1u : share >= static_cast<int>(limit(level_percent)) ? 2u : 4u)});
                }
            if (b.rank > 0 && mine > 0.f) {
                if (rank < b.rank && rank != 1) announcer(490);
                if (rank == 1 && b.rank - rank > 1) announcer(487);
                if (rank == 1 && !b.early && gone_ < limit(early_seconds) && second > 0.f && percent(first.points, second) > static_cast<int>(limit(early_percent))) announcer(412);
            }
            if (c.target > 0.f && !b.demo && part >= b.most) {
                b.demo = true;
                if (mine > c.target * limit(target_low)) announcer(440, {mine > c.target * limit(target_high) ? 4u : mine > c.target * limit(target_middle) ? 2u : 1u});
                else announcer(441);
            }
            b.rank = rank;
        }
        if (c.team) { // 824D0278: the leading team's best has just done something
            const Challenge::Standing* best = nullptr;
            for (const auto& row : c.standings)
                if (leading && row.points > 0.f && (row.side == 0 || row.side == 1) && c.team_bits[static_cast<std::size_t>(row.side)] == leading && (!best || row.points > best->points)) best = &row;
            if (best && leading == b.team)
                if (const auto had = b.points.find(best->id); had != b.points.end() && best->points - had->second >= limit(team_points))
                    announcer(450, {0u, best->id == 0 ? 1u : best->mate ? 4u : 0u, leading}, best->id > 0 && !best->mate ? best->id : 0);
            b.team = leading;
            for (const auto& row : c.standings) b.points[row.id] = row.points;
        }
    }
    void clocks(const Skater& s, const Challenge& c, float dt) { // 824D0888: the camera man's
        if (c.type == 55) warn_ = 0.f;
        else if ((warn_ += dt) > limit(warn_every)) { warn_ = 0.f; camera(713); }
        if (c.type == 38 && c.host == 30 && chatting_ && (chat_ += dt) >= 1.f) { chat_ = 0.f; camera(1002); camera(1014); }
        if (!c.career) { idle_ = 0.f; absent_ = false; }
        else if (s.touched) { idle_ = 0.f; if (std::exchange(absent_, false)) camera(837); }
        else if ((idle_ += dt) > limit(idle_seconds)) { idle_ = 0.f; camera(835); }
        if (!c.career || c.type != 55) remind_ = 0.f;
        else if (c.reda_reminds && c.sales < limit(remind_sales) && (remind_ += dt) >= limit(remind_seconds)) {
            remind_ = 0.f;
            out_.push_back({static_cast<int>(limit(remind_line)), false});
        }
    }

    std::optional<Limits> limits_;
    std::vector<Line> out_;
    bool announcers_ = false, camera_ = false;
    std::string id_;
    float since_ = 0.f, full_ = 0.f, left_ = 0.f, gone_ = 0.f;
    bool chatting_ = false;
    Trick last_, praised_;
    int last_for_ = 0;
    std::uint32_t spins_ = 0;
    float praise_for_ = 0.f;
    std::array<int, 3> hits_{};
    struct { bool on{}, told{}, rail{}, groin{}, head{}, vehicle{}; } bail_;
    bool was_grinding_ = false, was_in_line_ = false;
    struct Rail { bool lock = false, mid = false, off = false, bounced = false; int count = 1; float seconds = 0.f, points = 0.f; } rail_;
    struct { float seconds{}; bool late{}, finger{}, under{}, tap{}, bail{}; std::uint32_t late_flip{}, finger_flip{}; } specials_;
    struct { bool asked{}, sketchy{}; int said{}, wait{}; } air_;
    struct { bool hippy{}, off{}, longer{}, ran{}; float seconds{}, long_seconds{}, run_seconds{}; } foot_;
    struct Banter { float second = 0.f, half = 50.f, most = 70.f, quiet = 0.f; bool sponsor = false, lead = false, how = false, early = false, demo = false;
                    int leader = 104, rank = 0; std::uint32_t team = 0; std::map<int, float> points; } banter_;
    int overall_leader_ = -1;
    float warn_ = 0.f, chat_ = 0.f, idle_ = 0.f, remind_ = 0.f;
    bool absent_ = false;
};

} // namespace skate3::viewer::reactions
