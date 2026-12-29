// SPDX-License-Identifier: GPL-3.0-only
// challenge_rider.hpp on made-up lines: which line a challenge's AI skater takes, and that it gets onto it without a jump or a stop.
// rider_camera.hpp with the retail camera data: the camera on such a skater.
// Usage: skate3_challenge_rider_tests [PROFILE.s3cam]
#include "challenge_rider.hpp"
#include "rider_camera.hpp"

#include <cstdio>
#include <filesystem>

using namespace skate3::viewer;
using namespace skate3::viewer::challenge_rider;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}
living_world::Mat4 spot(V3 at) { return living_world::pose_matrix({0.f, 0.f, 0.f, 1.f}, at); } // facing +z

// A recorded line from `from` along `way`: a node every 0.1 s.
AiPath straight(V3 from, V3 way, float speed, float seconds) {
    AiPath out;
    const V3 step = mul(unit(way), speed * 0.1f);
    const float yaw = std::atan2(way[0], way[2]);
    for (int k = 0; k <= static_cast<int>(seconds * 10.f); ++k) {
        AiPathNode node;
        node.position = add(from, mul(step, static_cast<float>(k)));
        node.velocity = mul(unit(way), speed / 60.f);
        node.board = node.skater = {0.f, std::sin(yaw / 2.f), 0.f, std::cos(yaw / 2.f)};
        node.frames = k ? 6 : 0;
        out.nodes.push_back(node);
        out.time.push_back(static_cast<float>(k) * 0.1f);
    }
    return out;
}
Lines on(const AiPaths& paths) {
    Lines out;
    out.recorded = &paths;
    out.allowed.assign(paths.paths.size(), true);
    return out;
}

struct Ride { float longest_step = 0.f, slowest = 100.f; int changes = 0; }; // the longest step in one tick, over what its speed allows
Ride ride(Rider& rider, const Lines& lines, float seconds, bool pinned = false) {
    Ride out;
    for (int tick = 0; tick < static_cast<int>(seconds * 60.f); ++tick) {
        Rider::Tick t;
        t.dt = 1.f / 60.f; t.id = 1; t.started = true; t.pinned = pinned;
        const V3 before = rider.position();
        const float speed = rider.speed();
        out.changes += rider.advance(lines, t, [](std::size_t) {});
        out.longest_step = (std::max)(out.longest_step, length(sub(rider.position(), before)) / ((std::max)({speed, rider.speed(), 0.5f}) / 60.f));
        out.slowest = (std::min)(out.slowest, rider.speed());
    }
    return out;
}
} // namespace

int main(int argc, char** argv) {
    const V3 ahead{0.f, 0.f, 1.f};
    { // the cost
        AiPaths paths;
        const auto turned = [](float degrees) { return V3{std::sin(degrees * 0.0174532925f), 0.f, std::cos(degrees * 0.0174532925f)}; };
        paths.paths = {straight({}, turned(49.f), 5.f, 2.f), straight({}, turned(51.f), 5.f, 2.f), straight({}, ahead, 5.f, 2.f)};
        paths.paths[2].nodes[10].flags = kAir;
        const auto lines = on(paths);
        check(cost(lines, {0, 0}, {}, ahead, {}) == 489 || cost(lines, {0, 0}, {}, ahead, {}) == 490, "a line 49 degrees off: ten a degree");
        check(!cost(lines, {1, 0}, {}, ahead, {}), "a line 51 degrees off cannot be taken");
        check(cost(lines, {2, 0}, {}, ahead, {{2, {}, {}, Place{2, 5}}, {3, {}, {}, Place{2, 6}}, {4, {}, {}, Place{0, 0}}}) == 1024, "one other skater within five nodes of it");
        check(!cost(lines, {2, 9}, {}, ahead, {}) && !cost(lines, {2, 11}, {}, ahead, {}) && cost(lines, {2, 8}, {}, ahead, {}), "nobody joins beside the air");
        check(!cost(lines, {2, 20}, {}, ahead, {}), "nor at the last node");
    }
    { // the next line
        AiPaths paths;
        paths.paths = {straight({0.5f, 0.f, 2.f}, ahead, 5.f, 2.f), straight({-1.f, 0.f, 2.5f}, ahead, 5.f, 2.f), straight({0.f, 0.f, 30.f}, ahead, 5.f, 2.f), straight({0.f, 0.f, 20.f}, ahead, 5.f, 2.f)};
        auto lines = on(paths);
        check(find_line(lines, {}, {}, ahead, {})->line == 0, "the cheaper of two beside it");
        check(find_line(lines, {}, {}, ahead, {{2, {}, {}, Place{0, 0}}})->line == 1, "the one nobody is on");
        check(find_line(lines, {}, {-1.5f, 0.f, 0.f}, ahead, {})->line == 1, "the one on its side of the lane");
        lines.allowed = {false, false, true, true};
        check(find_line(lines, {}, {}, ahead, {})->line == 3, "with none beside it the nearest, however far");
        lines.allowed.assign(4, false);
        check(!find_line(lines, {}, {}, ahead, {}), "no line at all");
    }
    { // a line that begins 20 m to the side: it gets off and runs there
        AiPaths paths;
        paths.paths = {straight({}, ahead, 6.f, 3.f), straight({20.f, 0.f, 18.f}, {-1.f, 0.f, 1.f}, 8.f, 5.f)};
        auto lines = on(paths);
        lines.corners = [](const V3&, const V3& to) { return std::vector<V3>{to}; };
        Rider rider;
        rider.place(spot({0.f, 0.f, -2.f}));
        check(rider.standing() && rider.line(), "placed, it stands");
        ride(rider, lines, 2.f);
        lines.allowed = {false, true};
        ride(rider, lines, 3.f);
        const auto& run = rider.line()->nodes[rider.node()];
        check(rider.line() != &paths.paths[1] && (run.flags & kOffBoard) && std::abs(run.position[1] + 0.09f) < 1e-3f && rider.speed() < 6.01f, "on foot, on the ground, at a run");
        const auto over = ride(rider, lines, 5.f);
        check(over.changes == 1, "and onto the line");
        check(over.longest_step < 1.35f, "without a jump");
        check(over.slowest > 1.f, "without a stop");
        check(rider.on() && rider.on()->line == 1 && rider.line() == &paths.paths[1], "it is on the second line");
    }
    { // a line that begins beside it: the gap fades
        AiPaths paths;
        paths.paths = {straight({}, ahead, 6.f, 2.f), straight({1.f, 0.f, 12.f}, ahead, 6.f, 5.f)};
        const auto lines = on(paths);
        Rider rider;
        rider.place(spot({}));
        const auto all = ride(rider, lines, 5.f);
        check(rider.on() && rider.on()->line == 1 && std::abs(rider.position()[0] - 1.f) < 1e-4f, "it ends on the line itself");
        check(all.longest_step < 1.35f, "without a jump sideways");
    }
    { // two skaters on one line: side by side in its lane with room between them, one behind the other where it closes, and apart again
        AiPaths paths;
        paths.paths = {straight({}, ahead, 8.f, 12.f)};
        for (std::size_t k = 0; k < paths.paths[0].nodes.size(); ++k) paths.paths[0].nodes[k].width = k > 50 && k < 60 ? 0 : 100 | (100 << 8);
        const auto lines = on(paths);
        Rider riders[2];
        for (int k = 0; k < 2; ++k) riders[k].place(spot({k ? 0.6f : -0.6f, 0.f, -2.f}));
        float nearest = 10.f, beside = 0.f, middle = 0.f;
        for (int tick = 0; tick < 600; ++tick) {
            for (int k = 0; k < 2; ++k) {
                Rider::Tick t;
                t.dt = 1.f / 60.f; t.id = k + 1; t.started = true;
                t.others = {riders[1 - k].as_other(2 - k)};
                riders[k].advance(lines, t, [](std::size_t) {});
                if (riders[k].line() == &paths.paths[0] && riders[k].node() > 50 && riders[k].node() < 59) middle = (std::max)(middle, std::abs(riders[k].position()[0]));
            }
            nearest = (std::min)(nearest, length(sub(riders[0].position(), riders[1].position())));
            if (tick == 180) beside = riders[1].position()[0] - riders[0].position()[0];
        }
        check(beside > 1.19f, "each on the side it started on, or farther out");
        check(middle < 1e-3f && nearest > 0.6f, "nobody beside a lane that is closed, nor inside the other");
        check(riders[1].position()[0] > 0.59f && riders[0].position()[0] < -0.59f, "and back to their sides");
    }
    for (const int width : {150, 0}) { // the player stands in the lane: it passes a metre or more beside, and comes back to its side; where the lane is closed it slows down
        AiPaths paths;
        paths.paths = {straight({}, ahead, 8.f, 12.f)};
        for (auto& node : paths.paths[0].nodes) node.width = static_cast<std::uint16_t>(width | (width << 8));
        const auto lines = on(paths);
        Rider rider;
        rider.place(spot({0.f, 0.f, -2.f}));
        float nearest = 100.f, slowest = 100.f, turn = 0.f;
        for (int tick = 0; tick < 700; ++tick) {
            Rider::Tick t;
            t.dt = 1.f / 60.f; t.id = 1; t.started = true;
            t.others = {{0, {-0.3f, 0.f, 40.f}, {}, std::nullopt}};
            rider.advance(lines, t, [](std::size_t) {});
            nearest = (std::min)(nearest, length(sub(rider.position(), t.others[0].at)));
            turn = (std::max)(turn, std::abs(rider.swerve()));
            if (std::abs(rider.position()[2] - 35.f) < 5.f) slowest = (std::min)(slowest, rider.speed());
        }
        check(width ? nearest > 0.95f && slowest > 7.9f && turn < 0.26f : slowest < 7.f && turn == 0.f, "past who stands in its lane");
        check(std::abs(rider.position()[0]) < 0.01f, "and back to its side");
    }
    { // a line of three metres whose end is within reach of its own start: it is not ridden again
        AiPaths paths;
        paths.paths = {straight({}, ahead, 6.f, 0.5f), straight({2.f, 0.f, 4.f}, ahead, 6.f, 5.f)};
        const auto lines = on(paths);
        Rider rider;
        rider.place(spot({}));
        const auto all = ride(rider, lines, 3.f);
        check(all.changes < 5 && rider.on() && rider.on()->line == 1, "it goes on to the next");
    }
    { // two lines that run into one: one skater lets the other go first
        AiPaths paths;
        paths.paths = {straight({}, ahead, 8.f, 8.f), straight({-8.f, 0.f, 0.f}, {0.2f, 0.f, 1.f}, 8.16f, 8.f)};
        Rider riders[2];
        Lines lines[2] = {on(paths), on(paths)};
        for (int k = 0; k < 2; ++k) { lines[k].allowed = {k == 0, k == 1}; riders[k].place(spot(paths.paths[k].nodes[0].position)); }
        float nearest = 10.f;
        for (int tick = 0; tick < 420; ++tick) {
            for (int k = 0; k < 2; ++k) {
                Rider::Tick t;
                t.dt = 1.f / 60.f; t.id = k + 1; t.started = true;
                t.others = {riders[1 - k].as_other(2 - k)};
                riders[k].advance(lines[k], t, [](std::size_t) {});
            }
            nearest = (std::min)(nearest, length(sub(riders[0].position(), riders[1].position())));
        }
        check(nearest > 0.7f, "they do not meet");
    }
    { // AI.PinAI
        AiPaths paths;
        paths.paths = {straight({}, ahead, 6.f, 10.f)};
        const auto lines = on(paths);
        Rider rider;
        rider.place(spot({}));
        ride(rider, lines, 3.f);
        const V3 at = rider.position();
        ride(rider, lines, 2.f, true);
        const V3 stopped = rider.position();
        check(rider.speed() == 0.f && stopped[2] > at[2] + 1.f, "pinned, it brakes");
        ride(rider, lines, 1.f, true);
        check(rider.position() == stopped, "and stays");
        ride(rider, lines, 1.f);
        check(rider.position()[2] > stopped[2] + 1.f, "unpinned, it rides on");
    }
    { // pinned at the end of its line, at the finish of a race: it rolls out
        AiPaths paths;
        paths.paths = {straight({}, ahead, 9.f, 2.f)};
        const auto lines = on(paths);
        Rider rider;
        rider.place(spot({}));
        ride(rider, lines, 3.f);
        const auto out = ride(rider, lines, 3.f, true);
        const V3 at = rider.position();
        check(rider.speed() == 0.f && at[2] > 18.f && at[2] < 28.f && std::abs(at[0]) < 1e-3f && out.longest_step < 1.35f, "straight on until it stands");
    }
    { // a branch at node 10 for node 5 of the other line, which lies beside it
        AiPaths paths;
        paths.paths = {straight({}, ahead, 6.f, 4.f), straight({0.5f, 0.f, 3.f}, ahead, 6.f, 4.f)};
        paths.paths[0].branches = {{10, 1, 5}};
        auto lines = on(paths);
        lines.allowed = {true, true};
        int asked = 0;
        lines.random = [&] { return asked++ ? 0.f : 1.f; }; // staying costs 400 more
        const V3 at = paths.paths[0].nodes[10].position;
        const auto to = find_branch(lines, {0, 10}, at, ahead, {});
        check(to && to->line == 1 && to->node == 5, "it goes over at the branch");
        asked = 1;
        check(!find_branch(lines, {0, 10}, at, ahead, {}), "and stays when that is no dearer");
        check(!find_branch(lines, {0, 11}, at, ahead, {}), "no branch at another node");
        lines.allowed = {true, false};
        asked = 0;
        check(!find_branch(lines, {0, 10}, at, ahead, {}), "nor to a line it may not take");
    }
    { // a bail: it steps off, runs its speed out, and is back on its line after the time given
        AiPaths paths;
        paths.paths = {straight({}, ahead, 6.f, 10.f)};
        const auto lines = on(paths);
        Rider rider;
        rider.place(spot({}));
        ride(rider, lines, 3.f);
        const V3 at = rider.position();
        rider.fall(2.f, 5);
        const auto out = ride(rider, lines, 1.9f);
        check(rider.down() && !rider.on() && rider.speed() == 0.f && (rider.line()->nodes[rider.node()].flags & kOffBoard), "fallen, it comes to stand off its board");
        check(rider.position()[2] > at[2] + 1.f && rider.position()[2] < at[2] + 2.5f && out.longest_step < 1.5f, "after a run of its speed");
        ride(rider, lines, 0.2f, true);
        check(rider.down(), "held, it does not get up");
        ride(rider, lines, 0.2f);
        check(!rider.down() && rider.on() && rider.position()[2] > 3.f && rider.position()[2] < 4.f, "then it rides on from the node given");
        rider.fall(1.5f, std::nullopt);
        ride(rider, lines, 1.6f);
        check(!rider.down() && rider.on() && rider.position()[2] < 0.5f, "or from where it was placed");
        rider.place(spot({0.f, 0.f, -9.f}));
        ride(rider, lines, 0.5f);
        rider.fall(1.5f, 1);
        check(rider.down() && rider.down_for() == 1.5f, "it falls on its way over to a line too");
        ride(rider, lines, 1.6f);
        check(!rider.down() && rider.on() && rider.position()[2] > -0.5f && rider.position()[2] < 1.f, "and gets up where it would have joined it");
    }
    { // on to a line whose recorder started from a stand, with one point after a second and a half
        AiPaths paths;
        paths.paths = {straight({}, ahead, 6.f, 2.f), straight({0.f, 0.f, 16.5f}, ahead, 6.f, 5.f)};
        auto& start = paths.paths[1];
        start.nodes[0].position[2] = 12.f;
        start.nodes[0].velocity = {};
        for (std::size_t k = 1; k < start.nodes.size(); ++k) start.time[k] += 1.4f;
        const auto lines = on(paths);
        Rider rider;
        rider.place(spot({}));
        ride(rider, lines, 2.f);
        const auto out = ride(rider, lines, 2.f);
        check(rider.on() && rider.on()->line == 1 && rider.on()->node > 1, "it rides on there");
        check(out.longest_step < 1.1f && out.slowest > 3.f, "at its own speed, neither thrown nor held back");
    }
    { // its recorder fell and lay there until they were put back 8 m to the side: it rides on upright, and over to that place
        AiPaths paths;
        paths.paths = {straight({}, ahead, 6.f, 10.f)};
        auto& line = paths.paths[0];
        const float half = std::sqrt(0.5f);
        const std::array<float, 4> lying{0.f, 0.f, half, half}, over{1.f, 0.f, 0.f, 0.f}; // on its side; upside down
        for (std::size_t k = 30; k < 40; ++k) { line.nodes[k].skater = lying; line.nodes[k].board = over; }
        for (std::size_t k = 40; k < line.nodes.size(); ++k) line.nodes[k].position[0] = 8.f;
        line.nodes[40].velocity = {8.f, 0.f, 0.1f};
        for (std::size_t k = 60; k < 64; ++k) line.nodes[k].skater = over; // ... in a handplant
        line.nodes[60].event = 1; line.nodes[60].trick_class = 6;
        line.nodes[63].event = 2;
        stand_up(line);
        bool up = true;
        for (std::size_t k = 30; k < 40; ++k)
            for (const auto& q : {line.nodes[k].skater, line.nodes[k].board}) { const auto m = living_world::pose_matrix(q, {}); up &= m[10] > 0.99f && (k < 32 || m[5] > 0.99f); }
        check(up, "it stands on its wheels, facing as before");
        check(line.nodes[29].skater == line.nodes[0].skater && line.nodes[61].skater == over, "nothing else is changed, a handplant neither");
        const auto put = std::count_if(line.nodes.begin(), line.nodes.end(), [](const AiPathNode& n) { return (n.flags & kPutBack) != 0; });
        check(put == 1 && (line.nodes[40].flags & kPutBack) && length(line.nodes[40].velocity) * 60.f < 7.f, "the place is marked, without the jump in its speed");
        const auto lines = on(paths);
        Rider rider;
        rider.place(spot({}));
        const auto out = ride(rider, lines, 9.f);
        check(out.longest_step < 1.5f && rider.position()[0] > 7.5f && rider.on() && rider.on()->node > 40, "no jump on its way there");
        const HeightUnder ledge = [](float, float, float z, float) { return z < 23.6f ? std::optional(0.f) : std::nullopt; };
        rider.place(spot({}));
        for (int k = 0, held = 0; k < 600; ++k) {
            Rider::Tick tick;
            tick.dt = 1.f / 60.f; tick.started = true; tick.ground = &ledge;
            held += held || (rider.on() && rider.on()->node >= 38); // the recording breaks off at the next one, and the ground ends there
            tick.pinned = held && held < 60;
            rider.advance(lines, tick, [](std::size_t) {});
            if (held == 59) check(!rider.on() && rider.speed() == 0.f && rider.position()[2] < 23.6f, "held right there it stops");
        }
        check(rider.on().has_value(), "and it rides again when it is let go");
        for (std::size_t k = 40; k < line.nodes.size(); ++k) line.nodes[k].velocity = {};
        paths.paths.push_back(straight({0.f, 0.f, 26.f}, ahead, 6.f, 10.f));
        const auto both = on(paths);
        rider.place(spot({}));
        ride(rider, both, 9.f);
        check(rider.on() && rider.on()->line == 1 && rider.position()[0] < 1.f, "on to the next line where the recorder never got going again");
    }
    { // between two points it is on the curve the recording means: a flight of one second is stored as its two ends
        AiPath flight = straight({}, ahead, 6.f, 0.1f);
        flight.nodes[1].position = {0.f, 0.f, 6.f};
        flight.time[1] = 1.f;
        flight.nodes[0].velocity[1] = 4.9f / 60.f;
        flight.nodes[1].velocity[1] = -4.9f / 60.f;
        flight.nodes[1].board = {0.f, 1.f, 0.f, 0.f}; // turned round
        const auto top = living_world::sample_path(flight, 0.5f), falls = living_world::sample_path(flight, 0.75f);
        const auto z = living_world::pose_matrix(living_world::sample_path(flight, 1.f / 6.f).board, {});
        check(length(sub(top.position, {0.f, 1.225f, 3.f})) < 1e-4f && length(sub(falls.position, {0.f, 0.91875f, 4.5f})) < 1e-4f, "a flight goes through its top");
        check(length(sub(top.velocity, {0.f, 0.f, 6.f})) < 1e-3f && length(sub(falls.velocity, {0.f, -2.45f, 6.f})) < 1e-3f, "at the speed it has there");
        check(std::abs(z[8] - 0.5f) < 1e-3f, "and the board turns evenly");
        flight.nodes[1].flags = kAir;
        const auto jump = jump_at(flight, 1);
        check(jump && jump->from == 0 && std::abs(jump->top - 0.5f) < 0.01f, "its highest point lies between them");
    }
    { // the jump it is in
        auto line = straight({}, ahead, 6.f, 3.f);
        for (std::size_t k = 10; k < 16; ++k) { line.nodes[k].flags = kAir; line.nodes[k].position[1] = k < 13 ? 0.2f * static_cast<float>(k - 9) : 0.15f * static_cast<float>(16 - k); }
        const auto jump = jump_at(line, 14);
        check(jump && jump->from == 9 && std::abs(jump->top - line.time[12]) < 0.02f && jump->to == 16, "from the last node on the ground to the first one back on it, over the highest");
        check(!jump_at(line, 9) && !jump_at(line, 16), "none on the ground");
    }
    { // where it may get back on: three nodes in a row, clear of the take-off, the air and the trick
        auto line = straight({}, ahead, 6.f, 20.f);
        const auto frames = static_cast<std::size_t>(line.nodes[1].frames);
        check(safe_node(line, 4) == 4, "plain ground: the node asked for");
        for (std::size_t k = 10; k < 14; ++k) line.nodes[k].flags = kAir;
        const auto clear = (std::max)(std::size_t{10} + 45 / frames + 1, std::size_t{13} + 15 / frames + 1);
        check(safe_node(line, 11) == clear, "45 frames after the take-off and 15 after the air");
        check(safe_node(line, 5) == 5 && safe_node(line, 8) == clear, "three in a row before the take-off, or after the landing");
        line.nodes[clear].event = 1; line.nodes[clear].trick = 90; line.nodes[clear].trick_class = 2;
        line.nodes[clear + 2].event = 2;
        check(safe_node(line, 11) == clear + 2, "not inside a trick");
        check(safe_node(line, 1000) == line.nodes.size() - 1, "past the end: the last node");
    }
    if (argc > 1 && std::filesystem::exists(argv[1])) { // the camera on it
        namespace rs = skate3::research;
        const auto profile = rs::CameraProfile::read(argv[1]);
        const auto riding = [](float z) {
            rs::CameraSubject s;
            s.deck_position = s.board = s.left_foot = s.right_foot = {0.f, 0.f, z};
            s.com = s.hips = s.damped_com = {0.f, 0.95f, z};
            s.head = {0.f, 1.6f, z};
            s.velocity = {0.f, 0.f, 5.f};
            s.graph_branches = true;
            return s;
        };
        const auto apart = [](const rs::CameraView& a, const rs::CameraView& b) { return length(sub(a.position, b.position)) + std::abs(a.yaw - b.yaw) + std::abs(a.pitch - b.pitch); };
        rs::CameraRig players(profile), alone(profile);
        for (int k = 0; k < 60; ++k) players.update(riding(-0.1f * static_cast<float>(k)));
        players.set_slow_motion({});
        RiderCamera camera(players.another(), 1);
        camera.update(riding(0.f), 0); // (the game stands still as it comes on)
        alone.update(riding(0.f));
        check(apart(camera.view(0.5f), alone.view()) < 1e-6f && camera.view(1.f).position[2] < -1.f, "it begins behind that skater, with nothing of the player's camera");
        auto before = alone.view();
        for (int k = 1; k <= 120; ++k) {
            before = alone.view();
            alone.update(riding(static_cast<float>(k) / 12.f));
            if (k % 2 == 0) camera.update(riding(static_cast<float>(k) / 12.f), 2);
        }
        check(apart(camera.view(1.f), alone.view()) < 1e-3f && apart(camera.view(0.f), before) < 1e-3f, "two ticks at a time it goes as with one");
        camera.update(riding(40.f), 1);
        check(apart(camera.view(0.f), camera.view(1.f)) == 0.f && std::abs(camera.view(0.f).position[2] - 40.f) < 4.f, "a skater put somewhere else is cut to");
        auto jump = riding(40.f);
        jump.in_ground_physics = false;
        jump.trajectory_valid = true;
        jump.trajectory_duration = jump.predicted_air_time = 2.5f;
        check(camera.take_sim_rates().empty(), "the game's clock is left alone");
        camera.update(jump, 2);
        check(!camera.take_sim_rates().empty(), "but for a jump of over two seconds");
    }
    std::printf(failures ? "%d challenge rider check(s) failed\n" : "challenge rider checks passed\n", failures);
    return failures ? 1 : 0;
}
