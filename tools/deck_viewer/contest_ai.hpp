#pragma once
// ==== contests ==== what an AI contestant lands and scores while its rider (challenge_rider.hpp) skates the round (research/CONTESTS.md).
//
// RECOVERED (TU3): an AI skater scores like the player. 82DF18B0 walks every actor and GenerateScoringMessages 82DF0878 posts its
// cMsgSequenceBegin / SequenceComplete / AirCompleted / GrindCompleted from its OWN Score2 output; there is no AI branch. So the port's
// ScoreModule (scoring.hpp) runs over what each contestant is seen doing on the challenge's recorded lines.
//  - whether it bails: UpdateAirborneStatus 8246A8D4 rolls once when an air ends, for the last trick issued in it (82460460, its
//    character's ai_skater_profiles record), in a contest, a 1-Up and a race alike; the wipeout and the respawn 8246EE30 / 8246EA90,
//    in a race behind the fall (824553D8), else ahead of it (82455728).
// INFERRED: the score input comes from the recorded line. TU3's contestant is a physical skater who follows that line and does the
// recorded tricks, so what its physics makes of it is missing here: no bails of its own making, no clean / sketchy landing scale, no
// gap points (they need the ground under it), riding fakie unknown.
#include "challenge_rider.hpp"
#include "scoring_retail.hpp"

#include <cstdint>
#include <memory>
#include <utility>

namespace skate3::viewer::contest_ai {
using living_world::AiPath;
using living_world::AiPathNode;

// How often it lands a trick, in percent by the trick's scoring_trick difficulty (0 / 1 / 2), times a factor for every 180 degrees turned:
// its character's ai_skater_profiles record; and whether it does grabs, finger flips and bonelesses at all. These are the `default` profile's.
struct Profile { std::array<float, 3> land_percent{100.f, 90.f, 75.f}; float land_spin_factor = 1.f; bool grabs = true; };

struct Event {
    enum class Kind : std::uint8_t { sequence_begin, sequence_end, air, grind, points } kind{};
    bool wiped = false;
    float score = 0.f;                  // sequence_end: Scoring2 +108; points: what this tick has brought
    float height = 0.f, distance = 0.f; // air; grind: distance = its length
    int tricks = 0;                     // sequence_end, with the taps
    std::array<std::int8_t, scoring::kTrickTypeCount> types{}; // sequence_end: Trick.GetNumTrickType
};

// The node an AI that fell at `node` in a race rides on from (824553D8, searched backwards), RECOVERED: more than 2 nodes in a row on the
// ground, not inside a trick (or more than 3 nodes clear of one), not on a steep piece; else the line's start.
template <class TypeOf>
std::size_t respawn_node(const AiPath& line, std::size_t node, const TypeOf& type_of) {
    const auto end = static_cast<int>(line.nodes.size()) - 1, from = (std::min)(static_cast<int>(node) + 2, end);
    int ground = 0, clear = 0, last = 0;
    const auto see = [&](int k) {
        const auto& n = line.nodes[static_cast<std::size_t>(k)];
        ground = n.flags & challenge_rider::kAir ? 0 : ground + 1;
        if (n.event == 1) { clear = 0; last = type_of(n.trick); } else ++clear;
    };
    const auto calm = [](int type) { return type == 0 || type == 4 || type == 8; }; // none, grab, manual
    for (int k = from; k > static_cast<int>(node); --k) see(k);
    for (int k = static_cast<int>(node); k > 0; --k) {
        see(k);
        if (ground <= 2 || (!calm(last) && clear <= 3)) continue;
        const auto& v = line.nodes[static_cast<std::size_t>(k)].velocity;
        const float flat = v[0] * v[0] + v[2] * v[2];
        if (flat > 0.001f && v[1] * v[1] / flat >= 1.f) continue; // (82063A48, 8231A844: steeper than 45 degrees)
        int doing = 0;
        for (int j = 0; j < k; ++j) {
            const auto& n = line.nodes[static_cast<std::size_t>(j)];
            doing = n.event == 1 ? type_of(n.trick) : n.event == 2 ? 0 : doing;
        }
        if (calm(doing)) return static_cast<std::size_t>(k);
    }
    return 0;
}

inline scoring::Basis basis(const std::array<float, 4>& q) { // x right, y up, z forward
    const auto m = living_world::pose_matrix(q, {0.f, 0.f, 0.f});
    return {{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}};
}

class Contestant {
public:
    struct Rules {
        std::array<bool, scoring::kTrickTypeCount> trick_types = scoring::FrameInput{}.trick_type_enabled; // the types that score
        bool manuals_connect = false;  // ChallengeManager.SetManualsAreConnectors: setup_round turns it off, a spot volume on
        bool multiplier = true;        // 82761548: the round adds up
        bool respawn_at_start = false; // AI.SetAIRespawnBehaviour(true, StartLocation)
        bool race = false;             // challenge types 19 and 20
    };
    Contestant(const RetailScoring& data, const Profile& profile, std::uint32_t seed)
        : data_(&data), profile_(profile), seed_(seed), module_(std::make_unique<scoring::ScoreModule>(data.catalog, data.tricks, data.tuning)) {}

    // Its rider has come to a node: the recorded events, 1 a trick, 2 its end.
    void passed(const challenge_rider::Rider& rider) {
        const auto& n = rider.line()->nodes[rider.node()];
        if (std::exchange(line_, rider.line()) != rider.line()) trick_ = grind_ = -1;
        const bool was_airborne = std::exchange(airborne_, (n.flags & challenge_rider::kAir) != 0);
        if (n.event == 1 && n.trick >= 0) {
            trick_ = issued_ = n.trick;
            if (type_of(n.trick) == 5) grind_ = n.trick;
        } else if (n.event == 2) trick_ = grind_ = -1;
        if (airborne_) grind_ = -1;
        // (the catch can lie past the touchdown: the landing animation replaces the trick's)
        else if (was_airborne && trick_ >= 0 && n.event != 1 && type_of(trick_) <= 4) trick_ = -1;
    }
    // After its rider's update of `dt` seconds: say(Event) for what it has done. A trick it does not land throws the rider off.
    template <class Say>
    void ride(challenge_rider::Rider& rider, float dt, const Rules& rules, Say&& say) {
        for (time_ += dt; time_ > 0.999f / 60.f; time_ -= 1.f / 60.f) step(rider, rules, say);
    }

    void knock() { bails_ = true; } // somebody has run into it

private:
    const RetailScoring* data_;
    Profile profile_;
    std::uint32_t seed_;
    std::unique_ptr<scoring::ScoreModule> module_;
    float time_ = 0.f;
    const AiPath* line_ = nullptr;
    int trick_ = -1, issued_ = -1;  // the trick it is doing; TU3 controller +844, the last one issued
    int grind_ = -1;                // the grind it is on
    int spin_ = 0;                  // +876: the air's 180s
    bool airborne_ = false, was_air_ = false, bails_ = false, lay_ = false;

    float random() { seed_ = seed_ * 1664525u + 1013904223u; return static_cast<float>(seed_ >> 8) / 16777216.f; }
    int type_of(int id) const { const auto* i = data_->catalog.info(id); return i ? static_cast<int>(i->type) : 0; }

    template <class Say>
    void step(challenge_rider::Rider& rider, const Rules& rules, Say& say) {
        using FS = scoring::FilteredState;
        using TT = scoring::TrickType;
        if (std::exchange(bails_, false)) { // the request of the last tick: it goes down
            // for 2 s (ECEC585830D72610; in a race 3: 0C7F6466F4191E92) plus the line time to the respawn node, 1.5 .. 7.9 s
            std::optional<std::size_t> back;
            float wait = rules.race ? 3.f : 2.f;
            if (!rules.respawn_at_start) {
                back = rules.race ? respawn_node(*rider.line(), rider.node(), [this](int id) { return type_of(id); })
                                  : challenge_rider::safe_node(*rider.line(), rider.node() + 2);
                wait = std::clamp(wait + rider.line()->time[*back] - rider.seconds(), 1.5f, 7.9f);
            }
            rider.fall(wait, back);
        }
        scoring::FrameInput in;
        in.trick_type_enabled = rules.trick_types;
        in.manuals_are_connectors = rules.manuals_connect;
        in.multiplier_active = rules.multiplier;
        if (rider.down()) {
            in.filtered = FS::wipeout;
            in.physical_state = 500;
            in.wheels_in_contact = 0;
            trick_ = issued_ = grind_ = -1;
            airborne_ = false;
            lay_ = true;
        } else {
            in.reset = std::exchange(lay_, false); // back on the board (UpdateWipingOut 8246EA90)
            const auto s = living_world::sample_path(*rider.line(), rider.seconds());
            const auto& n = rider.line()->nodes[rider.node()];
            const auto at = rider.position();
            const auto way = challenge_rider::heading(n);
            const auto type = trick_ >= 0 ? static_cast<TT>(type_of(trick_)) : TT::none;
            in.player = basis(s.skater);
            in.board = basis(s.board);
            in.filtered = n.flags & challenge_rider::kOffBoard ? FS::offboard : airborne_ ? FS::air : grind_ >= 0 ? FS::grind : FS::ground;
            in.on_ground_category = in.filtered == FS::ground;
            in.on_grind_category = in.filtered == FS::grind;
            in.physical_state = type == TT::handplant ? 600u : in.filtered == FS::air ? 200u : in.filtered == FS::grind ? 400u : 100u;
            in.wheels_in_contact = in.filtered == FS::ground ? (type == TT::manual ? 2 : 4) : 0;
            if (in.filtered == FS::grind) in.grind_id = static_cast<scoring::ScorableId>(grind_);
            switch (type) {
            case TT::none: case TT::grind: break;
            case TT::grab: in.anim_bits = 0x02000000u; break;
            case TT::manual: in.anim_bits = trick_ == scoring::id::manual_nose ? 0x08000000u : 0x04000000u; break;
            case TT::slide: in.anim_bits = trick_ == scoring::id::powerslide_fs ? 0x80000000u : 0x40000000u; break;
            case TT::revert: in.anim_bits = trick_ == scoring::id::revert_fs ? 0x20000000u : 0x10000000u; in.reverting = true; break;
            default: in.anim_bits = 0x01000000u; break;
            }
            if (in.anim_bits & 0x03000000u) in.anim_name = data_->catalog.info(trick_)->name;
            in.switched = (n.flags & 1u) != 0;
            in.deck_position = {at[0], at[1], at[2]};
            in.damped_com = in.deck_position;
            in.damped_com_velocity = {way[0] * rider.speed(), way[1] * rider.speed(), way[2] * rider.speed()};
            in.board_velocity_direction = {way[0], way[1], way[2]};
            in.system_up = in.player.up;
            in.ground_normal = in.grind_normal = in.board.up;
            in.deck_up_y = in.board.up.y;
            in.landing_analyzed = !airborne_; // landed (cMsgAirCompleted Wipedout 0); its quality stays "other": no clean / sketchy scale
        }
        module_->step(in);
        const auto& state = module_->state();
        if (state.points_awarded > 0) say(Event{.kind = Event::Kind::points, .score = static_cast<float>(state.points_awarded)});
        for (const auto& e : module_->events()) {
            Event out;
            switch (e.type) {
            case scoring::EventType::sequence_began: say(out); break;
            case scoring::EventType::sequence_finished:
                out.kind = Event::Kind::sequence_end;
                out.score = std::floor(e.value);
                out.wiped = e.tap;
                out.tricks = state.finished.sequence_total;
                out.types = state.finished.sequence_types;
                say(out);
                break;
            case scoring::EventType::air_rewarded:
                out.kind = Event::Kind::air;
                out.wiped = !e.landed_ok;
                out.height = state.finished.air_height;
                out.distance = state.finished.air_horizontal;
                say(out);
                break;
            case scoring::EventType::metrics_finished:
                if (static_cast<scoring::MetricKind>(static_cast<int>(e.value)) != scoring::MetricKind::grind) break;
                out.kind = Event::Kind::grind;
                out.distance = state.finished.grind_length;
                say(out);
                break;
            default: break;
            }
        }
        if (state.hud.air_filled) {
            spin_ = std::abs(state.hud.air_spin_180);
            was_air_ = true;
        } else if (std::exchange(was_air_, false) && !rider.down() && issued_ >= 0 && issued_ != scoring::id::coffin) { // the air is over: does it land it?
            const auto* info = data_->catalog.info(issued_);
            const auto* settings = info ? data_->tricks.find(info->name) : nullptr;
            using C = scoring::Category;
            if (settings && (info->category == C::grabs || info->category == C::flips || info->category == C::air)) {
                const auto level = static_cast<std::size_t>(settings->difficulty); // (3 and out of range read the second field again)
                bails_ = random() * 100.f > profile_.land_percent[level < 3 ? level : 1] * std::pow(profile_.land_spin_factor, static_cast<float>(spin_));
                issued_ = -1;
            }
        }
    }
};

} // namespace skate3::viewer::contest_ai
