#pragma once
// ==== world DMOs ==== The open world's streamed dynamic map objects (bins, benches, newspaper boxes, barriers, ...): TU3's
// LWDynamicObjectLocatorMan locators and CensusMan's dynamic-object census. Evidence: research/WORLD_DMOS.md (IDA copy
// research/private/tu3/symbols/sk83_tu3-worlddmo.i64, dumps worlddmo/run1 and the earlier pe-* runs). RECOVERED unless marked:
//  * every Sim cell's tDMOData record (0x00EB001D) becomes a streamed locator chunk (ProcessDMOData 82C9B540 -> RegDMOArena
//    8285B080 -> AddStreamedLocatorData 82C4EFF0); AddLocatorsForStreamedLocatorChunk 82C4F228 makes one locator per 128-byte
//    entry: id = entry +0x60, model = +0x70, transform = initial stream transform = the matrix +0x00; a SKATER.P persistence record
//    of that id (DynamicObjectsBackEnd::Data, tPersistentLocatorData) replaces the transform; flags 0x80 | 0x40 | 0x20;
//  * nothing is spawned with the cell: the locators wait in a passive 2-D KD tree (X / Z) until the census spawns them;
//  * EvaluateDynamicObjectCensus 826B7980 runs on CensusMan's round robin (EvaluateCensus 826B71F0: pedestrians, vehicles, dynamic
//    objects, props; one per call, all four on the initial fill) with livingworld_census_ranges/dynamicobjects (two tLWCensusCircle
//    {inner, outer, cull, shift, km/h}: 0, 90, 100, 0, 0 both; speed lerp 826B7D60 when low.speed < high.speed), the centre =
//    the skater + normalize(velocity) x shift; first the cull 826BAD98 (every census-managed live object outside the cull radius
//    -> RequestExplicitRecursiveCull -> DetachObjectFromLocator: the locator passive again), then EvaluativeSpawnDynamicObjects
//    826B9D58: FindNear(centre.xz, outer, max 256) nearest first, skip the ones nearer than inner (not on the initial fill), skip a
//    locator that is disabled (0x80 clear), already has an object (+0x94) or was deleted by the object dropper (flag 4), and spawn
//    until the budget runs out (49 a call, 100 on the initial fill); SpawnDynamicObject 826B8830 fails at >= 49 live objects;
//  * the spawn takes the locator's current transform and model (ModelMan keyed on the Instance_DMO +0x68 arena id = tDMOData
//    +0x70; the same id names the model's own 0x<id>.rx2 in content/parkassets.big, which the port loads).
// INFERRED / PROVISIONAL (research/WORLD_DMOS.md "open"):
//  * PROVISIONAL: the overlap test of 826B9D58 (BuildModelOverlapIDList: a lower-priority overlapping DMO / vehicle culled, a
//    higher one blocks the spawn) and the full-pool eviction by GeneratePriorityIndexForLocator priority are not ported;
//  * PROVISIONAL: a spawned object's body starts asleep (the BodyState CreateLivingWorldCollision 82C52A10 passes on was not
//    found; an authored DMO at rest freezes within 2 ticks either way, 82DC3130);
//  * INFERRED: the port loads the whole map, so the cells never stream out: a culled object's locator keeps the object's last
//    transform (TU3 writes it into the persistence table every frame, 82C50950, and re-reads it when the cell streams in again).
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/park.hpp"
#include "skate3/assets/park_world_data.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace world_dmos {
namespace sa = skate3::assets;

struct Locator {
    std::uint64_t id = 0, model = 0; // entry +0x60 / +0x70
    std::string name;                // the dropper object the port draws it with ("" = no model in the game data)
    sa::ParkRows rows{};             // mTransform: where its object spawns
    sa::ParkRows initial{};          // mInitialStreamTransform
    bool live = false;               // its object is spawned (attached; out of the passive tree)
    bool record = false;             // a persistence record of this id gave the transform
    bool deleted = false;            // flag 4 (the object dropper deleted its object)
    bool disabled = false;           // flag 0x80 clear: a challenge cleared it away (run_operation)
    std::optional<sa::ParkRows> saved; // where it was when the challenge began (operation Save)
};
struct Circle { float inner = 0.f, outer = 0.f, cull = 0.f, shift = 0.f, speed = 0.f; };
struct Ranges { Circle low, high; bool ready = false; };

inline bool enabled = true;                       // --no-world-dmos clears it (HOST diagnostic)
inline bool trace = false;                        // --world-dmo-trace: one line per spawn / cull
inline std::vector<Locator> locators;             // this map's streamed locators
inline std::string stem;                          // the map they belong to
inline Ranges ranges;                             // livingworld_census_ranges/dynamicobjects
inline bool filled = false;                       // the initial fill ran
inline std::uint64_t next_tick = 0;               // the first lab tick not yet looked at
inline constexpr std::size_t kLiveCap = 49;        // SpawnDynamicObject 826B8830: liveCount >= 0x31 fails
inline constexpr int kBudget = 49, kInitialBudget = 100; // 826B9D58: li 0x31 / li 0x64 (bInitialSpawn)
inline constexpr std::size_t kFindNear = 256;     // 826B9E3C: li r6, 0x100
inline constexpr unsigned kCensusTurns = 4;       // EvaluateCensus 826B71F0's round robin
inline constexpr unsigned kDmoTurn = 2;           // pedestrians 0, vehicles 1, dynamic objects 2, props 3

// livingworld_census_ranges/<key>: the two tLWCensusCircle layout fields (low E0C6647F889A71FC at +0x00, high D993B45FFEB335F6
// at +0x14), through the collection's parents (skatepark_dynamicobjects inherits from dynamicobjects).
inline Ranges load_ranges(const sa::AttribDatabase& db, const std::string& key) {
    Ranges r;
    const auto* c = db.find_collection("livingworld_census_ranges", key);
    if (!c) return r;
    const auto circle = [&](std::uint64_t field) -> std::optional<Circle> {
        const auto f = db.resolve_field(*c, field);
        if (!f || !f->value || f->value->raw.size() < 20) return std::nullopt;
        const auto* b = f->value->raw.data();
        const auto fl = [b](std::size_t k) { return std::bit_cast<float>(std::uint32_t(b[4 * k]) << 24 | std::uint32_t(b[4 * k + 1]) << 16 | std::uint32_t(b[4 * k + 2]) << 8 | b[4 * k + 3]); };
        return Circle{fl(0), fl(1), fl(2), fl(3), fl(4)};
    };
    const auto low = circle(0xE0C6647F889A71FCull), high = circle(0xD993B45FFEB335F6ull);
    if (!low || !high) return r;
    r.low = *low; r.high = *high; r.ready = true;
    return r;
}
// 826B7980 / 826B7D60: the low circle unless low.speed < high.speed, then every field lerped by the clamped speed ratio.
inline Circle at_speed(const Ranges& r, float kmh) {
    if (!(r.low.speed < r.high.speed)) return r.low;
    const float t = std::clamp((kmh - r.low.speed) / (r.high.speed - r.low.speed), 0.f, 1.f);
    const auto mix = [t](float a, float b) { return a + (b - a) * t; };
    return {mix(r.low.inner, r.high.inner), mix(r.low.outer, r.high.outer), mix(r.low.cull, r.high.cull), mix(r.low.shift, r.high.shift), mix(r.low.speed, r.high.speed)};
}
// The census centre: the skater moved `shift` along its normalised velocity (zero velocity: no shift).
inline std::array<float, 3> centre_of(const std::array<float, 3>& position, const std::array<float, 3>& velocity, float shift) {
    const float v = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
    if (!(v > 1e-6f) || shift == 0.f) return position;
    return {position[0] + velocity[0] / v * shift, position[1] + velocity[1] / v * shift, position[2] + velocity[2] / v * shift};
}
inline float distance_xz(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    const float dx = a[0] - b[0], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dz * dz);
}

// One evaluation: the locators to cull (live, census-managed, outside the cull circle: d^2 - cull^2 >= 0 as 826BAD98 compares; the
// distance taken in 3-D from the object's position is INFERRED from a garbled decompile; `object_at` gives the position) and to spawn (passive, within the outer circle in X / Z, nearest first, up to the budget and the live
// cap). `live_objects` = every live dynamic object (census-managed or not: the pool cap counts them all).
struct Evaluation { std::vector<std::size_t> cull, spawn; };
template <class ObjectAt>
Evaluation evaluate(std::span<const Locator> locators, const std::array<float, 3>& centre, const Circle& c, bool initial, std::size_t live_objects,
                    ObjectAt&& object_at) {
    Evaluation e;
    const float cull2 = c.cull * c.cull;
    for (std::size_t k = 0; k < locators.size(); ++k) {
        if (!locators[k].live) continue;
        const auto at = object_at(k);
        const float dx = at[0] - centre[0], dy = at[1] - centre[1], dz = at[2] - centre[2];
        if (dx * dx + dy * dy + dz * dz - cull2 >= 0.f) e.cull.push_back(k);
    }
    std::size_t live = live_objects >= e.cull.size() ? live_objects - e.cull.size() : 0;
    std::vector<std::pair<float, std::size_t>> found; // FindNear 82C57AF8: the passive tree's entries within the radius, nearest first
    for (std::size_t k = 0; k < locators.size(); ++k) {
        const auto& l = locators[k];
        if (l.live || l.name.empty() || l.disabled) continue;
        const float d = distance_xz(l.rows[3], centre);
        if (d <= c.outer) found.push_back({d, k});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (found.size() > kFindNear) found.resize(kFindNear);
    int budget = initial ? kInitialBudget : kBudget;
    for (const auto& [d, k] : found) {
        if (budget <= 0) break;
        if (!initial && d < c.inner) continue;
        if (locators[k].deleted) continue;
        if (live >= kLiveCap) break; // SpawnDynamicObject refuses: the rest stay passive
        e.spawn.push_back(k);
        ++live;
        --budget;
    }
    return e;
}

// ==== contests ==== One authored DMO operation of a challenge (cChallengeDMOManager::RunDMOOperations 8255EBE0, RECOVERED:
// 0 Reset, 1 Clear, 2 Save) over the locators in its trigger volume (`inside`: a 0.1 m sphere at the locator, where it is or where the
// stream put it: 82C51540). Every operation removes the live objects in the volume (LWDynamicObjectMan slot 13, 82C58FA8). Reset puts
// the locators back where the stream had them (82C511E0), so the next census spawns them there; Clear and Save disable them, so the
// ground is empty for the challenge (Save remembers where they were, 8255F040; the first Save of a challenge counts, 8255F2F0).
// Returns the locators whose objects go. The challenge's own props are not among these: they are added after the operations.
template <class Inside, class ObjectAt>
std::vector<std::uint64_t> run_operation(std::vector<Locator>& all, int type, Inside&& inside, ObjectAt&& object_rows) {
    std::vector<std::uint64_t> gone;
    if (type < 0 || type > 2) return gone; // 3 DisableAll: skipped by the native, not in the data
    for (auto& l : all) {
        const auto now = l.live ? object_rows(l) : l.rows;
        if (!inside(now[3]) && !inside(l.initial[3])) continue;
        if (type == 2 && !l.saved && !l.disabled) l.saved = now;
        if (type == 0) l.rows = l.initial;
        else { l.rows = now; l.disabled = true; }
        if (std::exchange(l.live, false)) gone.push_back(l.id);
    }
    return gone;
}
// UnwindDMOOperations 8255EEB8, the challenge is over: what it cleared is back, a saved locator where it was.
inline void undo_operations(std::vector<Locator>& all) {
    for (auto& l : all) {
        if (l.saved) l.rows = *l.saved;
        l.saved.reset();
        l.disabled = false;
    }
}

// The streamed locators of a world (AddLocatorsForStreamedLocatorChunk per entry, in stream order; a repeated id keeps the
// first, as GetLocator finds the existing one). `model_name` names the dropper object for a model id ("" = not loadable).
template <class ModelName>
std::vector<Locator> locators_of(std::span<const sa::WorldDmo> dmos, ModelName&& model_name) {
    std::vector<Locator> out;
    std::vector<std::uint64_t> seen;
    for (const auto& m : dmos) {
        if (std::find(seen.begin(), seen.end(), m.id_a) != seen.end()) continue;
        seen.push_back(m.id_a);
        Locator l;
        l.id = m.id_a;
        l.model = m.model;
        l.name = model_name(m.model);
        l.rows = l.initial = m.rows;
        out.push_back(std::move(l));
    }
    return out;
}

} // namespace world_dmos
