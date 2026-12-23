#pragma once
// ==== contests ==== what the AI contestants of a contest round ride, land and score (research/CONTESTS.md).
//
// RECOVERED (TU3): an AI skater scores like the player. 82DF18B0 walks every actor and GenerateScoringMessages 82DF0878 posts his
// cMsgSequenceBegin / SequenceComplete / AirCompleted / GrindCompleted from his OWN Score2 output; there is no AI branch. So this
// plans the ride of each contestant along the challenge's recorded lines and runs the port's ScoreModule (scoring.hpp) over it.
//  - which line: AI.FilterPaths 8284A4C8 (the round's `Paths`), FindNewPath 8246C7F8 (the lines that begin within 4 m, else the
//    nearest), CheckForBranch 8246BEE0 at each node, PickBestPath 8246C1C8 = the lowest cost of 8246C230 (line_cost below).
//  - whether he bails: UpdateAirborneStatus 8246A8D4 rolls once when an air ends, for the last trick issued in it (82460460,
//    his character's ai_skater_profiles record); the wipeout and the respawn 8246EE30 / 8246EA90 / 824553D8.
// INFERRED: the score input comes from the recorded line. TU3's contestant is a physical skater who follows that line and does
// the recorded tricks, so what his physics makes of it is missing here: no bails of his own making, no clean / sketchy landing
// scale, no gap points (they need the ground under him), riding fakie unknown.
#include "challenge_ai_lines.hpp"
#include "scoring_retail.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <numbers>

namespace skate3::viewer::contest_ai {
namespace lw = skate3::viewer::living_world;

struct Contestant {
    int id = 0;
    std::array<float, 3> at{}, forward{0.f, 0.f, 1.f}; // his start slot
    std::array<float, 3> land_percent{100.f, 90.f, 75.f}; // by scoring_trick difficulty 0 / 1 / 2 (the `default` profile's)
    float land_spin_factor = 1.f;                          // per 180 degrees turned
};
struct Event {
    enum class Kind : std::uint8_t { sequence_begin, sequence_end, air, grind } kind{};
    int tick = 0;                      // 60 Hz ticks from AI.StartPath
    bool wiped = false;
    float score = 0.f;                 // sequence_end: Scoring2 +108
    float height = 0.f, distance = 0.f; // air; grind: distance = its length
    int tricks = 0;
    std::array<std::uint8_t, scoring::kTrickTypeCount> types{}; // sequence_end: Trick.GetNumTrickType
};
struct Ride {
    std::vector<lw::AiPath> route; // the pieces of line he rides, in order; a bail = he stands where he fell until he respawns
    std::vector<Event> events;
    std::vector<int> bails;        // ticks
    std::array<float, 3> position(int tick) const {
        float t = static_cast<float>(tick) / 60.f;
        for (const auto& piece : route) {
            if (t < piece.seconds() || &piece == &route.back()) return lw::sample_path(piece, t).position;
            t -= piece.seconds();
        }
        return {};
    }
};

namespace detail {
inline float dot(const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline std::array<float, 3> minus(const std::array<float, 3>& a, const std::array<float, 3>& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline scoring::Basis basis(const std::array<float, 4>& q) { // x right, y up, z forward
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
            {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
            {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
}
struct Rider {
    Contestant who;
    Ride ride;
    std::unique_ptr<scoring::ScoreModule> module;
    const lw::AiPath* line = nullptr;
    std::size_t path = 0, node = 0, first_node = 0;
    float seconds = 0.f;               // on the line
    int trick = -1, issued = -1;       // the trick he is doing; TU3 controller +844, the last one issued
    int grind = -1;                    // the grind he is on
    bool airborne = false, was_air = false, bail_next = false;
    int down = 0;                      // wipeout ticks left
    std::size_t respawn = 0;
    int spin = 0;                      // +876: the air's 180s
    std::array<float, 3> at{}, forward{};
    std::array<std::uint8_t, scoring::kTrickTypeCount> types{};
    bool started = false;
};
} // namespace detail

// PickBestPath's cost of riding `line` on from `node` for a skater at `at` facing `forward` (8246C230), RECOVERED; nullopt = refused.
// Its other two terms never act in a contest: "near the player" (actor type 0 / 2; AI.SpawnAIAtLocation makes type 1) and the
// preferred skill level (AI.SetPreferredAIPathSkillLevel is not called by contest_shared).
inline std::optional<float> line_cost(const lw::AiPath& line, std::uint32_t flags, std::size_t node, const std::array<float, 3>& at, const std::array<float, 3>& forward, int crowd, float random) {
    if (node + 1 >= line.nodes.size()) return std::nullopt;
    if (node > 0)
        for (std::size_t k = node - 1; k <= node + 1; ++k)
            if ((line.nodes[k].flags & 4u) || line.nodes[k].event) return std::nullopt; // 8246C4F8
    const auto to = detail::minus(line.nodes[node + 1].position, at);
    const float size = std::sqrt(detail::dot(to, to) * detail::dot(forward, forward));
    const float angle = size > 0.f ? std::acos(std::clamp(detail::dot(to, forward) / size, -1.f, 1.f)) : 0.f;
    if (angle > 0.872665f) return std::nullopt; // 822F91B0: 50 degrees
    return angle * 572.958f + random * 400.f + 1024.f * static_cast<float>(crowd) + ((flags & 7u) == 7u ? 1000.f : 0.f);
}

// The node an AI that fell at `node` rides on from (824553D8, searched backwards), RECOVERED: more than 2 nodes in a row on the
// ground, not inside a trick (or more than 3 nodes clear of one), not on a steep piece; else the line's start.
inline std::size_t respawn_node(const lw::AiPath& line, std::size_t node, const std::function<int(int)>& type_of) {
    const auto end = static_cast<int>(line.nodes.size()) - 1, from = (std::min)(static_cast<int>(node) + 2, end);
    int ground = 0, clear = 0, last = 0;
    const auto see = [&](int k) {
        const auto& n = line.nodes[static_cast<std::size_t>(k)];
        ground = n.flags & 4u ? 0 : ground + 1;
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

struct Round {
    std::vector<std::string> paths; // the round's `Paths` (none: every line of the challenge, INFERRED)
    float seconds = 90.f;
    bool respawn_at_start = false;  // AI.SetAIRespawnBehaviour(true, StartLocation)
    std::uint32_t seed = 1;
    std::array<bool, scoring::kTrickTypeCount> trick_types = scoring::FrameInput{}.trick_type_enabled; // the types that score
    std::function<bool(const std::array<float, 3>&)> manuals_connect; // is he where ChallengeManager.SetManualsAreConnectors is on (none: nowhere)
};

// The rides of everybody in a round where all skate at once, stepped together at 60 Hz (they keep off each other's lines).
// Empty when the challenge has no usable line for the round.
inline std::map<int, Ride> plan_round(const lw::ChallengeLines& lines, const Round& round, const std::vector<Contestant>& contestants, const RetailScoring& data) {
    std::vector<std::size_t> open;
    for (std::size_t i = 0; i < lines.lines.paths.size(); ++i)
        if (lines.lines.paths[i].nodes.size() >= 2 && (round.paths.empty() || std::find(round.paths.begin(), round.paths.end(), lines.names[i]) != round.paths.end()))
            open.push_back(i);
    if (open.empty() || !data.ready()) return {};
    std::uint32_t seed = round.seed;
    const auto random = [&] { seed = seed * 1664525u + 1013904223u; return static_cast<float>(seed >> 8) / 16777216.f; };
    const auto type_of = [&](int id) { const auto* i = data.catalog.info(id); return i ? static_cast<int>(i->type) : 0; };

    std::vector<detail::Rider> riders;
    for (const auto& c : contestants) {
        detail::Rider r;
        r.who = c;
        r.at = c.at;
        r.forward = c.forward;
        r.module = std::make_unique<scoring::ScoreModule>(data.catalog, data.tricks, data.tuning);
        riders.push_back(std::move(r));
    }
    const auto best = [&](detail::Rider& r, const std::vector<std::pair<std::size_t, std::size_t>>& choices) { // PickBestPath
        std::optional<float> lowest;
        std::size_t pick = 0;
        for (std::size_t c = 0; c < choices.size(); ++c) {
            const auto [path, node] = choices[c];
            int crowd = 0; // 82456A38: others on it within 5 nodes
            for (const auto& o : riders)
                if (&o != &r && o.line && o.path == path && std::abs(static_cast<int>(o.node) - static_cast<int>(node)) <= 5) ++crowd;
            const auto cost = line_cost(lines.lines.paths[path], lines.flags[path], node, r.at, r.forward, crowd, random());
            if (cost && (!lowest || *cost < *lowest)) { lowest = cost; pick = c; }
        }
        return choices[pick];
    };
    const auto close_piece = [&](detail::Rider& r) { // the nodes ridden since the last change of line
        if (!r.line) return;
        lw::AiPath piece;
        float t = 0.f;
        for (std::size_t k = r.first_node; k <= r.node; ++k) {
            piece.nodes.push_back(r.line->nodes[k]);
            if (k == r.first_node) piece.nodes.back().frames = 0;
            t += static_cast<float>(piece.nodes.back().frames) / 60.f;
            piece.time.push_back(t);
        }
        if (piece.nodes.size() > 1) r.ride.route.push_back(std::move(piece));
    };
    const auto take = [&](detail::Rider& r, std::size_t path, std::size_t node) {
        close_piece(r);
        r.path = path;
        r.line = &lines.lines.paths[path];
        r.node = r.first_node = node;
        r.seconds = r.line->time[node];
    };
    const auto find_new = [&](detail::Rider& r) { // FindNewPath 8246C7F8
        std::vector<std::pair<std::size_t, std::size_t>> near_heads;
        std::size_t nearest = open.front();
        float gap = (std::numeric_limits<float>::max)();
        for (const auto i : open) {
            const auto to = detail::minus(lines.lines.paths[i].nodes.front().position, r.at);
            const float d = detail::dot(to, to);
            if (d < 16.f && near_heads.size() < 16) near_heads.emplace_back(i, 0);
            if (d < gap) { gap = d; nearest = i; }
        }
        take(r, near_heads.empty() ? nearest : best(r, near_heads).first, 0);
    };
    const auto stand = [&](detail::Rider& r, int ticks) { // where he fell, until he respawns
        close_piece(r);
        lw::AiPath piece;
        for (const int frames : {0, ticks}) {
            piece.nodes.push_back(r.line->nodes[r.node]);
            auto& n = piece.nodes.back();
            n.frames = static_cast<std::uint16_t>(frames);
            n.velocity = {}; n.event = n.flags = 0; n.trick = -1;
            piece.time.push_back(static_cast<float>(frames) / 60.f);
        }
        r.ride.route.push_back(std::move(piece));
        r.line = nullptr;
    };
    const auto at_node = [&](detail::Rider& r) { // the recorded events: 1 a trick, 2 its end
        const auto& n = r.line->nodes[r.node];
        const bool was_airborne = r.airborne;
        r.airborne = (n.flags & 4u) != 0;
        if (n.event == 1 && n.trick >= 0) {
            r.trick = r.issued = n.trick;
            if (type_of(n.trick) == 5) r.grind = n.trick;
        } else if (n.event == 2) r.trick = r.grind = -1;
        if (r.airborne) r.grind = -1;
        // (the catch can lie past the touchdown: the landing animation replaces the trick's)
        else if (was_airborne && r.trick >= 0 && n.event != 1 && type_of(r.trick) <= 4) r.trick = -1;
    };

    const int ticks = static_cast<int>(round.seconds * 60.f);
    for (auto& r : riders) find_new(r);
    for (int tick = 0; tick < ticks; ++tick)
        for (auto& r : riders) {
            scoring::FrameInput in;
            in.trick_type_enabled = round.trick_types;
            in.manuals_are_connectors = round.manuals_connect && round.manuals_connect(r.at); // setup_round turns it off, a spot volume on
            if (r.down > 0) {
                in.filtered = scoring::FilteredState::wipeout;
                in.wheels_in_contact = 0;
                in.physical_state = 500;
                if (--r.down == 0) { // UpdateWipingOut 8246EA90: back on the board
                    if (round.respawn_at_start) { r.at = r.who.at; r.forward = r.who.forward; find_new(r); }
                    else take(r, r.path, r.respawn);
                    r.trick = r.issued = -1;
                    r.grind = -1;
                    r.airborne = false;
                    in.reset = true;
                }
            } else {
                if (r.started) r.seconds += 1.f / 60.f;
                while (r.node + 1 < r.line->nodes.size() && r.line->time[r.node + 1] <= r.seconds + 1e-4f) {
                    ++r.node;
                    at_node(r);
                    if (r.node + 1 == r.line->nodes.size()) break;
                    for (const auto& branch : lines.branches[r.path])
                        if (branch.node == r.node) {
                            std::vector<std::pair<std::size_t, std::size_t>> choices{{r.path, r.node}};
                            for (const auto& to : branch.to)
                                if (std::find(open.begin(), open.end(), to.first) != open.end()) choices.push_back(to);
                            if (const auto go = best(r, choices); go != choices.front()) take(r, go.first, go.second);
                            break;
                        }
                }
                if (r.node + 1 == r.line->nodes.size()) find_new(r);
                if (!r.started) { r.started = true; at_node(r); }
                const auto s = lw::sample_path(*r.line, r.seconds);
                const auto& n = r.line->nodes[r.node];
                r.at = s.position;
                in.player = detail::basis(s.skater);
                in.board = detail::basis(s.board);
                r.forward = {in.player.forward.x, in.player.forward.y, in.player.forward.z};
                const auto type = r.trick >= 0 ? static_cast<scoring::TrickType>(type_of(r.trick)) : scoring::TrickType::none;
                using FS = scoring::FilteredState;
                using TT = scoring::TrickType;
                in.filtered = n.flags & 8u ? FS::offboard : r.airborne ? FS::air : r.grind >= 0 ? FS::grind : FS::ground;
                in.on_ground_category = in.filtered == FS::ground;
                in.on_grind_category = in.filtered == FS::grind;
                in.physical_state = type == TT::handplant ? 600u : in.filtered == FS::air ? 200u : in.filtered == FS::grind ? 400u : 100u;
                in.wheels_in_contact = in.filtered == FS::ground ? (type == TT::manual ? 2 : 4) : 0;
                if (in.filtered == FS::grind) in.grind_id = static_cast<scoring::ScorableId>(r.grind);
                switch (type) {
                case TT::none: case TT::grind: break;
                case TT::grab: in.anim_bits = 0x02000000u; break;
                case TT::manual: in.anim_bits = r.trick == scoring::id::manual_nose ? 0x08000000u : 0x04000000u; break;
                case TT::slide: in.anim_bits = r.trick == scoring::id::powerslide_fs ? 0x80000000u : 0x40000000u; break;
                case TT::revert: in.anim_bits = r.trick == scoring::id::revert_fs ? 0x20000000u : 0x10000000u; in.reverting = true; break;
                default: in.anim_bits = 0x01000000u; break;
                }
                if (in.anim_bits & 0x03000000u) in.anim_name = data.catalog.info(r.trick)->name;
                in.switched = (n.flags & 1u) != 0;
                in.deck_position = {s.position[0], s.position[1], s.position[2]};
                in.damped_com = in.deck_position;
                in.damped_com_velocity = {n.velocity[0] * 60.f, n.velocity[1] * 60.f, n.velocity[2] * 60.f};
                if (const float speed = std::sqrt(detail::dot(n.velocity, n.velocity)); speed > 0.f)
                    in.board_velocity_direction = {n.velocity[0] / speed, n.velocity[1] / speed, n.velocity[2] / speed};
                in.system_up = in.player.up;
                in.ground_normal = in.grind_normal = in.board.up;
                in.deck_up_y = in.board.up.y;
                in.landing_analyzed = !r.airborne; // landed (cMsgAirCompleted Wipedout 0); its quality stays "other": no clean / sketchy scale
                if (r.bail_next) { // the request of the last tick: he goes down
                    r.bail_next = false;
                    in.filtered = FS::wipeout;
                    in.physical_state = 500;
                    in.wheels_in_contact = 0;
                    in.landing_analyzed = false;
                    // wait = 2 s (ECEC585830D72610) plus the line time to the respawn node (behind him, so less), 1.5 .. 7.9 s
                    float wait = 2.f;
                    if (!round.respawn_at_start) {
                        r.respawn = respawn_node(*r.line, r.node, type_of);
                        wait = std::clamp(wait + r.line->time[r.respawn] - r.seconds, 1.5f, 7.9f);
                    }
                    r.ride.bails.push_back(tick);
                    r.down = static_cast<int>(wait * 60.f);
                    stand(r, r.down + static_cast<int>((r.seconds - r.line->time[r.node]) * 60.f));
                }
            }
            r.module->step(in);
            const auto& state = r.module->state();
            for (const auto& e : r.module->events()) {
                Event out;
                out.tick = tick;
                switch (e.type) {
                case scoring::EventType::sequence_began: out.kind = Event::Kind::sequence_begin; r.ride.events.push_back(out); break;
                case scoring::EventType::trick_ended: // EndTrickGeneric 82DA6198; EndSequence 82DA65E8 hands the counts to Scoring2 +5750
                    if (const auto type = static_cast<std::size_t>(type_of(e.id)); r.types[type] < 127) ++r.types[type];
                    break;
                case scoring::EventType::sequence_finished:
                    out.kind = Event::Kind::sequence_end;
                    out.score = std::floor(e.value);
                    out.wiped = e.tap;
                    out.tricks = state.finished.sequence_size;
                    out.types = std::exchange(r.types, {});
                    r.ride.events.push_back(out);
                    break;
                case scoring::EventType::air_rewarded:
                    out.kind = Event::Kind::air;
                    out.wiped = !e.landed_ok;
                    out.height = state.finished.air_height;
                    out.distance = state.finished.air_horizontal;
                    r.ride.events.push_back(out);
                    break;
                case scoring::EventType::metrics_finished:
                    if (static_cast<scoring::MetricKind>(static_cast<int>(e.value)) == scoring::MetricKind::grind) {
                        out.kind = Event::Kind::grind;
                        out.distance = state.finished.grind_length;
                        r.ride.events.push_back(out);
                    }
                    break;
                default: break;
                }
            }
            if (state.hud.air_filled) {
                r.spin = std::abs(state.hud.air_spin_180);
                r.was_air = true;
            } else if (std::exchange(r.was_air, false) && r.down == 0 && r.issued >= 0 && r.issued != scoring::id::coffin) { // the air is over: does he land it?
                const auto* info = data.catalog.info(r.issued);
                const auto* settings = info ? data.tricks.find(info->name) : nullptr;
                using C = scoring::Category;
                if (settings && (info->category == C::grabs || info->category == C::flips || info->category == C::air)) {
                    const auto level = static_cast<std::size_t>(settings->difficulty); // (3 and out of range read the second field again)
                    r.bail_next = random() * 100.f > r.who.land_percent[level < 3 ? level : 1] * std::pow(r.who.land_spin_factor, static_cast<float>(r.spin));
                    r.issued = -1;
                }
            }
        }
    std::map<int, Ride> out;
    for (auto& r : riders) {
        if (r.line) close_piece(r);
        out[r.who.id] = std::move(r.ride);
    }
    return out;
}

} // namespace skate3::viewer::contest_ai
