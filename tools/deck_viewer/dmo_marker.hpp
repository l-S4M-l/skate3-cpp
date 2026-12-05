#pragma once
// ==== object dropper ==== The session marker's dynamic objects and the object HUD's reset (object-dropper, 2026-12-04; user: "cant set
// object to marker"). TU3 (IDA copies sk83_tu3-dropper-a1..a3.i64, side-session notes ce-object-dropper-ida-a.md; RECOVERED unless marked):
//  * SessionMarker (vtable 0x82315940) keeps mDynamicObjectLocatorInfoMap at +4: a hash map cAssetID -> Matrix44Affine, a fixed pool of 50
//    nodes (ctor 8289C340). AddDynamicObjectLocatorToSessionMarker 8289BC90 (slot 0x2C): full (50) -> nothing; no locator -> nothing;
//    the LOCATOR's current transform is saved (not its initial stream transform, not the live object's); the entries already in the map
//    that overlap the new one are saved again at their own current transforms (BuildObjectLocatorResetListVolumeTestInfo 82C4B2D0: their
//    boxes at the saved transforms; BuildRecursiveObjectLocatorUpdateList 82C4AD68: the new locator's volume at its current transform,
//    VolumeVolumeListOverlapTest tolerance 0.05, recursing on each id found); locator +0x98 |= 0x10 (mbInSessionMarker).
//    Remove 8289BFD8 (slot 0x30) clears the flag and the entry; Clear 8289C2B8 (slot 0x3C) removes every entry.
//  * PlayerUI::UpdateSessionMarker 82898FC8: a successful Set (slot 0x20) clears the map at once (82899058..82899104); the use, on its
//    trigger tick, runs ResetDynamicObjectLocatorsInSessionMarker 8289C1B8 (slot 0x38) just before the TeleportToPosition flow message.
//  * 8289C1B8, per saved entry (id, T): BuildRecursiveObjectResetListFromLocator 82C4AAC0 (the saved object's volume at T against the
//    live objects, tolerance 0: each one found that is not the saved object and not in the map goes through BuildRecursiveObjectResetList
//    82C4A788); ResetDynamicObjectsFromResetList 82C4B780 (a listed object with a locator: ResetLocator to its INITIAL stream transform
//    (+0x40); without one: culled); then ResetLocator(id, T) (82C510D8: the live object culled, the locator moved to T; it spawns there
//    again at rest, INFERRED). Then RequestAllUnusedHandPropsCull 82C49408 (the port has no hand props).
//  * 82C4A788: an object without a locator is listed and not followed; else it is listed (a marked one met while recursing is skipped)
//    and every live object overlapping its volume at its INITIAL transform is followed (cap 50).
//  * The HUD's reset (cMsgResetDMO 0x31806EF2 -> LWDynamicObjectMan vt+36 ResetDynamicObject 82C4B5F0): CanResetDynamicObject 82C4B000 =
//    the reset list's initial-transform boxes do not overlap the local skater's capsule (tolerance 0); the reset sends every listed
//    object back to its initial transform, culls those without a locator, and hides the board first when the board's capsule overlaps
//    a listed box while the skater is off it (Actor::RequestHideSkateboard 825924C0).
// The volumes (HOST / PROVISIONAL): an object's volume is its model's box (the dropper object's render bounds) at the transform, not
// TU3's hi-LOD physics volume; the map keeps insertion order (TU3 walks its hash buckets).
#include "skate3/assets/park.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace dmo_marker {
using Rows = skate3::assets::ParkRows; // x, y, z rows and the origin: world = x r0 + y r1 + z r2 + origin
struct Box { std::array<float, 3> min{}, max{}; };       // model space
struct Capsule { std::array<float, 3> a{}, b{}; float radius{}; };

inline constexpr std::size_t kCapacity = 50;             // 8289BC90 `count >= 0x32`, the pool of 8289C340
inline constexpr float kRefreshTolerance = 0.05f;        // 8289BC90 -> VolumeVolumeListOverlapTest(.., 0.05f)

namespace detail {
inline float dot(const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
struct Oriented { std::array<float, 3> centre{}; std::array<std::array<float, 3>, 3> axis{}; std::array<float, 3> half{}; };
inline Oriented oriented(const Box& box, const Rows& r, float grow) {
    Oriented o;
    std::array<float, 3> c{};
    for (std::size_t k = 0; k < 3; ++k) { c[k] = 0.5f * (box.min[k] + box.max[k]); o.half[k] = 0.5f * (box.max[k] - box.min[k]) + grow; }
    for (std::size_t k = 0; k < 3; ++k) o.centre[k] = c[0] * r[0][k] + c[1] * r[1][k] + c[2] * r[2][k] + r[3][k];
    for (std::size_t a = 0; a < 3; ++a) {
        const float len = std::sqrt(dot(r[a], r[a]));
        for (std::size_t k = 0; k < 3; ++k) o.axis[a][k] = len > 0.f ? r[a][k] / len : (a == k ? 1.f : 0.f);
        o.half[a] *= len > 0.f ? len : 1.f;
    }
    return o;
}
inline std::array<float, 3> cross(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
} // namespace detail

// Two model boxes at their transforms overlap (separating axes; each box grown by half the tolerance, so boxes `tolerance` apart touch).
inline bool boxes_overlap(const Box& a, const Rows& ra, const Box& b, const Rows& rb, float tolerance) {
    using namespace detail;
    const auto A = oriented(a, ra, 0.5f * tolerance), B = oriented(b, rb, 0.5f * tolerance);
    const std::array<float, 3> d{B.centre[0] - A.centre[0], B.centre[1] - A.centre[1], B.centre[2] - A.centre[2]};
    const auto separates = [&](const std::array<float, 3>& axis) {
        const float n = dot(axis, axis);
        if (n < 1e-12f) return false;
        float ra_ = 0.f, rb_ = 0.f;
        for (std::size_t k = 0; k < 3; ++k) { ra_ += A.half[k] * std::fabs(dot(A.axis[k], axis)); rb_ += B.half[k] * std::fabs(dot(B.axis[k], axis)); }
        return std::fabs(dot(d, axis)) > ra_ + rb_;
    };
    for (std::size_t k = 0; k < 3; ++k) if (separates(A.axis[k]) || separates(B.axis[k])) return false;
    for (std::size_t i = 0; i < 3; ++i) for (std::size_t j = 0; j < 3; ++j) if (separates(cross(A.axis[i], B.axis[j]))) return false;
    return true;
}
// A capsule overlaps a model box at its transform (closest distance from the capsule's segment to the box <= radius + tolerance).
inline bool capsule_overlaps(const Capsule& c, const Box& box, const Rows& r, float tolerance) {
    using namespace detail;
    const auto o = oriented(box, r, 0.f);
    const auto distance = [&](float t) {
        std::array<float, 3> p{}, rel{};
        for (std::size_t k = 0; k < 3; ++k) { p[k] = c.a[k] + (c.b[k] - c.a[k]) * t; rel[k] = p[k] - o.centre[k]; }
        float sq = 0.f;
        for (std::size_t k = 0; k < 3; ++k) { const float local = dot(rel, o.axis[k]), out = std::fabs(local) - o.half[k]; if (out > 0.f) sq += out * out; }
        return std::sqrt(sq);
    };
    float lo = 0.f, hi = 1.f; // the distance along the segment is convex: a ternary search finds its minimum
    for (int i = 0; i < 60; ++i) { const float m1 = lo + (hi - lo) / 3.f, m2 = hi - (hi - lo) / 3.f; if (distance(m1) <= distance(m2)) hi = m2; else lo = m1; }
    return std::min({distance(0.f), distance(1.f), distance(0.5f * (lo + hi))}) <= c.radius + tolerance;
}

// A live object as these rules see it: the host's prop with its world locator (0: TU3's null asset id, an Object Dropper spawn).
struct Prop {
    std::uint64_t locator = 0;
    Rows now{};                    // where its body is
    std::optional<Rows> initial;   // its locator's initial stream transform (+0x40); nullopt without a locator
    Box box{};
};

struct Marker {
    std::vector<std::pair<std::uint64_t, Rows>> saved; // mDynamicObjectLocatorInfoMap: locator id -> its saved transform
    bool contains(std::uint64_t id) const { return std::any_of(saved.begin(), saved.end(), [id](const auto& e) { return e.first == id; }); }
    const Rows* find(std::uint64_t id) const { for (const auto& e : saved) if (e.first == id) return &e.second; return nullptr; }
    void clear() { saved.clear(); }                                               // 8289C2B8
    bool remove(std::uint64_t id) {                                               // 8289BFD8
        const auto it = std::find_if(saved.begin(), saved.end(), [id](const auto& e) { return e.first == id; });
        if (it == saved.end()) return false;
        saved.erase(it);
        return true;
    }
    enum class Added { saved, full, no_locator };
    // 8289BC90 for the locator `id` (its live object `props[index]` where it is now; `current(id)` gives any other marked locator's
    // current transform, nullopt when it has none). `box_of(id)` is a marked locator's model box.
    template <class Current, class BoxOf>
    Added add(std::uint64_t id, const Rows& now, const Box& box, Current current, BoxOf box_of) {
        if (saved.size() >= kCapacity) return Added::full;
        if (id == 0) return Added::no_locator;
        // the marked others (not id) whose boxes at their saved transforms overlap the new volume, and recursively theirs
        std::vector<std::uint64_t> found;
        std::vector<std::pair<Rows, Box>> frontier{{now, box}};
        while (!frontier.empty() && found.size() < kCapacity) {
            const auto [rows, volume] = frontier.back();
            frontier.pop_back();
            for (const auto& [other, at] : saved) {
                if (other == id || std::find(found.begin(), found.end(), other) != found.end()) continue;
                const auto other_box = box_of(other);
                if (!other_box || !boxes_overlap(volume, rows, *other_box, at, kRefreshTolerance)) continue;
                found.push_back(other);
                if (const auto c = current(other)) frontier.push_back({*c, *other_box});
            }
        }
        for (const auto other : found) if (const auto c = current(other)) for (auto& e : saved) if (e.first == other) e.second = *c;
        for (auto& e : saved) if (e.first == id) { e.second = now; return Added::saved; }
        saved.push_back({id, now});
        return Added::saved;
    }
};

// 82C4A788 from `start` into `list` (indices into `props`): a prop without a locator is listed only; one with a locator is listed and
// every prop overlapping its box at its initial transform is followed. `skip_marked`: a marked prop (in `marker`) is neither listed nor
// followed (the recursion's rule; the HUD's reset passes false for its own object).
inline void reset_list(std::size_t start, std::span<const Prop> props, const Marker& marker, bool skip_marked, std::vector<std::size_t>& list) {
    if (start >= props.size() || list.size() >= kCapacity || std::find(list.begin(), list.end(), start) != list.end()) return;
    const auto& p = props[start];
    if (skip_marked && p.locator && marker.contains(p.locator)) return;
    list.push_back(start);
    if (!p.locator || !p.initial) return;
    for (std::size_t k = 0; k < props.size(); ++k)
        if (k != start && boxes_overlap(p.box, *p.initial, props[k].box, props[k].now, 0.f)) reset_list(k, props, marker, true, list);
}
// What a reset does to one object: to `rows` (its locator moves there; the object comes back there at rest), or culled (nullopt).
struct Move { std::size_t prop = static_cast<std::size_t>(-1); std::uint64_t locator = 0; std::optional<Rows> rows; };
inline std::vector<Move> moves_of(const std::vector<std::size_t>& list, std::span<const Prop> props) { // 82C4B780
    std::vector<Move> out;
    for (const auto k : list) out.push_back({k, props[k].locator, props[k].locator ? props[k].initial : std::nullopt});
    return out;
}
// 8289C1B8: every saved entry, in order. `live(id)` = the index of the locator's live object (nullopt: culled); `box_of(id)` its box.
template <class Live, class BoxOf>
std::vector<Move> restore(const Marker& marker, std::span<const Prop> props, Live live, BoxOf box_of) {
    std::vector<Move> out;
    for (const auto& [id, at] : marker.saved) {
        const auto own = live(id);
        std::vector<std::size_t> list;
        if (const auto box = box_of(id))
            for (std::size_t k = 0; k < props.size(); ++k)
                if ((!own || k != *own) && boxes_overlap(*box, at, props[k].box, props[k].now, 0.f)) reset_list(k, props, marker, true, list);
        if (own) std::erase(list, *own);
        for (const auto& m : moves_of(list, props)) out.push_back(m);
        out.push_back({own ? *own : static_cast<std::size_t>(-1), id, at}); // ResetLocator(id, T)
    }
    return out;
}
// 82C4B000: the reset list of `start` (its own object always listed) has no initial-transform box overlapping the skater's capsule.
inline bool can_reset(std::size_t start, std::span<const Prop> props, const Marker& marker, const Capsule& skater) {
    std::vector<std::size_t> list;
    reset_list(start, props, marker, false, list);
    for (const auto k : list) if (props[k].initial && capsule_overlaps(skater, props[k].box, *props[k].initial, 0.f)) return false;
    return true;
}
} // namespace dmo_marker
