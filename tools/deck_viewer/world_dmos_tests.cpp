// ==== world DMOs ==== the dynamic-object census rules (world_dmos.hpp, research/WORLD_DMOS.md): data-free checks of the cull circle,
// the nearest-first spawn within the outer circle, the budgets 49 / 100 (826B9D58 li 0x31 / li 0x64), the 49-object cap (826B8830),
// the inner skip (not on the initial fill), deleted / model-less locators and the speed lerp (826B7D60).
#include "world_dmos.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void expect(bool ok, const std::string& what) { if (!ok) throw std::runtime_error(what); }
world_dmos::Locator at(float x, float z, std::uint64_t id) {
    world_dmos::Locator l;
    l.id = id; l.model = 1; l.name = "dmo";
    l.rows = {{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}, {x, 0.f, z}}};
    l.initial = l.rows;
    return l;
}
} // namespace

int main() {
    try {
        const world_dmos::Circle c{0.f, 90.f, 100.f, 0.f, 0.f};
        const std::array<float, 3> centre{0.f, 0.f, 0.f};
        const auto no_objects = [](std::size_t) { return std::array<float, 3>{}; };
        { // nearest first, outer radius inclusive, model-less / deleted skipped
            std::vector<world_dmos::Locator> l{at(50, 0, 1), at(10, 0, 2), at(90, 0, 3), at(91, 0, 4), at(5, 0, 5), at(20, 0, 6)};
            l[4].name.clear();    // no model in the game data
            l[5].deleted = true;  // flag 4
            const auto e = world_dmos::evaluate(std::span<const world_dmos::Locator>(l), centre, c, false, 0, no_objects);
            expect(e.cull.empty(), "nothing live: nothing to cull");
            expect(e.spawn == std::vector<std::size_t>{1, 0, 2}, "spawn order: 10 m, 50 m, 90 m (91 m outside)");
        }
        { // budget 49 a turn, 100 on the initial fill, and the 49-object cap
            std::vector<world_dmos::Locator> l;
            for (std::uint64_t k = 0; k < 120; ++k) l.push_back(at(static_cast<float>(k) * 0.5f, 1.f, k + 1));
            const auto turn = world_dmos::evaluate(std::span<const world_dmos::Locator>(l), centre, c, false, 0, no_objects);
            expect(turn.spawn.size() == 49, "budget 49 (and the cap 49)");
            const auto with_others = world_dmos::evaluate(std::span<const world_dmos::Locator>(l), centre, c, true, 40, no_objects);
            expect(with_others.spawn.size() == 9, "the cap counts every live object: 40 + 9 = 49");
        }
        { // the cull: a live object at or beyond the cull radius (3-D), inside stays
            std::vector<world_dmos::Locator> l{at(0, 0, 1), at(0, 0, 2), at(0, 0, 3)};
            for (auto& x : l) x.live = true;
            const std::array<std::array<float, 3>, 3> where{{{99.f, 0.f, 0.f}, {100.f, 0.f, 0.f}, {60.f, 80.f, 10.f}}};
            const auto e = world_dmos::evaluate(std::span<const world_dmos::Locator>(l), centre, c, false, 3,
                                                [&](std::size_t k) { return where[k]; });
            expect(e.cull == std::vector<std::size_t>{1, 2}, "cull at 100 m and at sqrt(60^2 + 80^2 + 10^2) > 100");
        }
        { // the inner radius skips near locators, except on the initial fill
            const world_dmos::Circle ring{20.f, 90.f, 100.f, 0.f, 0.f};
            std::vector<world_dmos::Locator> l{at(10, 0, 1), at(30, 0, 2)};
            expect(world_dmos::evaluate(std::span<const world_dmos::Locator>(l), centre, ring, false, 0, no_objects).spawn == std::vector<std::size_t>{1}, "inner skip");
            expect(world_dmos::evaluate(std::span<const world_dmos::Locator>(l), centre, ring, true, 0, no_objects).spawn.size() == 2, "initial fill: no inner skip");
        }
        { // 826B7D60: equal speeds -> the low circle; else the lerp by km/h
            world_dmos::Ranges r;
            r.low = {50.f, 60.f, 70.f, 0.f, 45.f};
            r.high = {50.f, 80.f, 90.f, 20.f, 80.f};
            const auto mid = world_dmos::at_speed(r, 62.5f);
            expect(mid.outer == 70.f && mid.cull == 80.f && mid.shift == 10.f, "halfway between the circles");
            expect(world_dmos::at_speed(r, 200.f).outer == 80.f, "clamped above");
            r.high.speed = 45.f;
            expect(world_dmos::at_speed(r, 200.f).outer == 60.f, "low.speed >= high.speed: the low circle");
            const auto shifted = world_dmos::centre_of({1.f, 0.f, 0.f}, {0.f, 0.f, 3.f}, 20.f);
            expect(shifted[0] == 1.f && shifted[2] == 20.f, "centre moved 20 m along the velocity");
        }
        { // ==== contests ==== a challenge's Save clears its ground and gives it back; Reset puts a moved prop back
            std::vector<world_dmos::Locator> l{at(1, 0, 1), at(2, 0, 2), at(50, 0, 3)};
            l[0].live = l[2].live = true;
            const auto inside = [](const std::array<float, 3>& p) { return p[0] < 10.f; };
            auto moved = l[0].rows;
            moved[3][0] = 5.f; // the skater pushed it
            const auto rows = [&](const world_dmos::Locator& x) { return x.id == 1 ? moved : x.rows; };
            expect(world_dmos::run_operation(l, 2, inside, rows) == std::vector<std::uint64_t>{1}, "the live prop in the volume goes, the one outside stays");
            expect(world_dmos::evaluate(std::span<const world_dmos::Locator>(l), centre, c, false, 1, no_objects).spawn.empty(), "nothing comes back while the challenge runs");
            world_dmos::run_operation(l, 1, inside, rows); // the next round
            world_dmos::undo_operations(l);
            expect(l[0].rows[3][0] == 5.f && world_dmos::evaluate(std::span<const world_dmos::Locator>(l), centre, c, false, 1, no_objects).spawn.size() == 2, "over: back where they were");
            world_dmos::run_operation(l, 0, inside, rows);
            expect(l[0].rows[3][0] == 1.f && !l[0].disabled, "Reset: back where the stream had it, and shown");
        }
        std::puts("world DMO census: ok");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
