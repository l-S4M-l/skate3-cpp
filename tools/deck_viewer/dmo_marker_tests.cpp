// Unit checks of dmo_marker.hpp: the session marker's object set (8289BC90 / 8289BFD8 / 8289C2B8), its restore on Go To Marker
// (8289C1B8) and the object HUD's reset list (82C4A788 / 82C4B000). object-dropper, 2026-12-04.
#include "dmo_marker.hpp"
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
int checks = 0;
void require(bool ok, const char* what) { ++checks; if (!ok) throw std::runtime_error(what); }
dmo_marker::Rows at(float x, float y, float z, float yaw = 0.f) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {{{c, 0.f, -s}, {0.f, 1.f, 0.f}, {s, 0.f, c}, {x, y, z}}};
}
const dmo_marker::Box unit{{-0.5f, 0.f, -0.5f}, {0.5f, 1.f, 0.5f}};
} // namespace

int main() {
    try {
        using namespace dmo_marker;
        // volumes
        require(boxes_overlap(unit, at(0, 0, 0), unit, at(0.9f, 0, 0), 0.f), "boxes 0.1 m into each other overlap");
        require(!boxes_overlap(unit, at(0, 0, 0), unit, at(1.04f, 0, 0), 0.f), "boxes 4 cm apart do not overlap at tolerance 0");
        require(boxes_overlap(unit, at(0, 0, 0), unit, at(1.04f, 0, 0), kRefreshTolerance), "boxes 4 cm apart are within the 0.05 tolerance");
        require(!boxes_overlap(unit, at(0, 0, 0), unit, at(1.06f, 0, 0), kRefreshTolerance), "boxes 6 cm apart are outside it");
        require(boxes_overlap(unit, at(0, 0, 0), unit, at(1.1f, 0, 0, 0.785398f), 0.f), "a box turned 45 degrees reaches 0.707 m");
        require(!boxes_overlap(unit, at(0, 0, 0), unit, at(1.3f, 0, 0, 0.785398f), 0.f), "and not 0.8 m");
        const Capsule standing{{0.f, 0.2f, 2.f}, {0.f, 0.55f, 2.f}, 0.3f};
        require(!capsule_overlaps(standing, unit, at(0, 0, 0), 0.f), "a capsule 1.2 m from the box's face misses it");
        require(capsule_overlaps(standing, unit, at(0, 0, 1.4f), 0.f), "and touches it 0.1 m away (radius 0.3)");

        // the set: add, the null id, the 50 cap, remove, clear
        Marker m;
        const auto none = [](std::uint64_t) -> std::optional<Rows> { return std::nullopt; };
        const auto box_none = [](std::uint64_t) -> std::optional<Box> { return std::nullopt; };
        require(m.add(0, at(0, 0, 0), unit, none, box_none) == Marker::Added::no_locator && m.saved.empty(), "an Object Dropper spawn (null id) is not added");
        require(m.add(7, at(0, 0, 0), unit, none, box_none) == Marker::Added::saved && m.contains(7), "a world object is added");
        require(m.add(7, at(5, 0, 0), unit, none, box_none) == Marker::Added::saved && m.saved.size() == 1 && (*m.find(7))[3][0] == 5.f, "adding it again saves where it is now");
        for (std::uint64_t id = 100; m.saved.size() < kCapacity; ++id) m.add(id, at(static_cast<float>(id), 0, 0), unit, none, box_none);
        require(m.add(999, at(0, 0, 0), unit, none, box_none) == Marker::Added::full && !m.contains(999), "the 51st object is refused");
        require(m.remove(7) && !m.contains(7) && !m.remove(7), "remove");
        m.clear();
        require(m.saved.empty(), "clear (a new marker)");

        // refresh: a marked object whose saved box the new one overlaps is saved again where it is now
        m.add(1, at(0, 0, 0), unit, none, box_none);
        const auto current = [](std::uint64_t id) -> std::optional<Rows> { if (id == 1) return at(0.2f, 0, 0); return std::nullopt; };
        const auto box_of = [](std::uint64_t) -> std::optional<Box> { return unit; };
        m.add(2, at(0.95f, 0, 0), unit, current, box_of);
        require((*m.find(1))[3][0] == 0.2f && (*m.find(2))[3][0] == 0.95f, "the overlapped marked object is saved again at its current transform");
        m.add(3, at(9, 0, 0), unit, [](std::uint64_t) -> std::optional<Rows> { return at(4, 0, 0); }, box_of);
        require((*m.find(1))[3][0] == 0.2f, "an add far away refreshes nothing");

        // Go To Marker: the obstruction at the saved spot goes to its initial transform, a dropper spawn there is culled, the object
        // goes back to its saved transform
        Marker g;
        std::vector<Prop> props(3);
        props[0] = {10, at(6, 0, 0), at(6, 0, 0), unit};        // the marked bench, pushed away to 6 after the add
        props[1] = {11, at(0.3f, 0, 0), at(20, 0, 0), unit};    // another world object pushed into the saved spot (its home: 20)
        props[2] = {0, at(-0.3f, 0, 0.2f), std::nullopt, unit}; // an Object Dropper spawn there
        g.saved.push_back({10, at(0, 0, 0)});
        const auto moves = restore(g, props, [](std::uint64_t id) -> std::optional<std::size_t> { if (id == 10) return 0; return std::nullopt; }, box_of);
        require(moves.size() == 3, "two obstructions and the object");
        require(moves[0].prop == 1 && moves[0].rows && (*moves[0].rows)[3][0] == 20.f, "the world object goes home");
        require(moves[1].prop == 2 && !moves[1].rows, "the dropper spawn is culled");
        require(moves[2].prop == 0 && moves[2].locator == 10 && moves[2].rows && (*moves[2].rows)[3][0] == 0.f, "the marked object goes back to its saved spot");
        // a culled marked object (no live one) still has its locator moved
        const auto culled = restore(g, std::span(props).subspan(1), [](std::uint64_t) -> std::optional<std::size_t> { return std::nullopt; }, box_of);
        require(!culled.empty() && culled.back().prop == static_cast<std::size_t>(-1) && culled.back().locator == 10, "a culled marked object's locator moves");

        // the HUD's reset: the object and what sits on its home spot, recursively; refused while the skater stands on a listed home spot
        std::vector<Prop> street(3);
        street[0] = {20, at(3, 0, 0), at(0, 0, 0), unit};    // a bin knocked 3 m from its home at 0
        street[1] = {21, at(0, 0, 0.2f), at(0, 0, 9), unit}; // a box pushed onto the bin's home (its own home: z 9)
        street[2] = {22, at(0, 0, 9.3f), at(0, 0, 30), unit}; // a crate on the box's home
        std::vector<std::size_t> list;
        reset_list(0, street, Marker{}, false, list);
        require(list.size() == 3 && list[0] == 0 && list[1] == 1 && list[2] == 2, "the reset list follows the home spots");
        require(can_reset(0, street, Marker{}, Capsule{{5.f, 0.2f, 5.f}, {5.f, 0.55f, 5.f}, 0.3f}), "can reset with the skater away");
        require(!can_reset(0, street, Marker{}, Capsule{{0.f, 0.2f, 0.7f}, {0.f, 0.55f, 0.7f}, 0.3f}), "not while the skater stands at a listed home spot");
        require(!can_reset(0, street, Marker{}, Capsule{{0.f, 0.2f, 9.7f}, {0.f, 0.55f, 9.7f}, 0.3f}), "nor at the home spot of an object the list follows");
        Marker marked; marked.saved.push_back({21, at(0, 0, 0.2f)});
        std::vector<std::size_t> skipping;
        reset_list(0, street, marked, false, skipping);
        require(skipping.size() == 1, "a marked object met on the way is neither listed nor followed");
        std::vector<Prop> spawn{{0, at(1, 0, 0), std::nullopt, unit}, {30, at(1.2f, 0, 0), at(50, 0, 0), unit}};
        std::vector<std::size_t> single;
        reset_list(0, spawn, Marker{}, false, single);
        require(single.size() == 1 && moves_of(single, spawn).front().rows == std::nullopt, "a dropper spawn's reset culls it and follows nothing");
        std::printf("PASS %d dmo_marker checks\n", checks);
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL after %d checks: %s\n", checks, e.what());
        return 1;
    }
}
