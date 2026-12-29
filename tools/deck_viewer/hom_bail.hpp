// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Hall of Meat's bail bonus: the rest of TU3's HoM::WipeoutScorer::Update 82DAE4F0 beside the bone damage (assets/bail_damage.cpp).
// research/PARTY_PLAY.md section 17. RECOVERED from TU3 (checked against the decompiles in research/private/tu3/symbols/pp-hom/h1) and
// the Skate 2 port's Skate 3 mode (skate 2 rust rewrite, physics/player/output/conditioning/scoring/wipeout_skate3.rs, which cites the
// same addresses):
//  - the bonus sum 82DADA30 = the run-up score 82DAD528 + max rotation score + bail speed score + the current and accumulated drop
//    height / time scores + curve(+2180, response strength sum) + curve(+2980, moving wipeout seconds) + the three entity scorers;
//  - the pre-wipeout window (airborne, or within 0.1 s of it, 82DAEDC8) scores the run-up: the bail speed (the largest |COM velocity|
//    while airborne), the drops and the rotation (on curve +2260; in the wipeout +2900);
//  - in the wipeout (82DAF1D8) the skater is airborne while no bone touches the world with normal.y > 0.33; the moving duration counts
//    until the skeleton's wipeout is over; the response strength (Skeleton+580) adds up;
//  - the entity scorers (pedestrians 82DAF948, vehicles 82DAFBC0, props with the points of 82DAFE38) run in the wipeout only: each
//    thing the body or the board touches counts once, 8 of a kind at most (EntityTracker::Add 82DAF820), and adds its points.
// Curves: scoring_wipeouts/default PointNegGraphData8 at layout +2100 .. +2980, 80 bytes apart (the field hashes below).
// Body tweaks (UpdateBodyTweaks 82DAD728 in 82DAECB8, the run-up 82DAD528) and the heavy landing curve (82DADB48: the feet's damage, which
// main.cpp gives assets::BailDamage) since 2026-11-17 (research/PARTY_PLAY.md section 19).
// INFERRED: the hips frame's columns (pose part 23's x / y / z axes) stand for TU3's Skeleton +96 / +48 / +80 (the summed rotation
// measures each axis once either way); the COM velocity is the score input's damped one.

#include "skate3/assets/bail_damage.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/scoring.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace skate3::viewer::hom {

using V3 = std::array<float, 3>;

enum class Kind : std::uint8_t { person, vehicle, prop };
struct Hit { Kind kind{}; std::uint64_t id = 0; std::uint32_t points = 0; };

struct Frame {
    std::vector<Hit> touching;          // what the body or the board touches this tick (CollectNearbyEntitiesForScoring 82761460)
    scoring::FilteredState filtered = scoring::FilteredState::other;
    bool air_locked = false;            // PhysOut_Air +452 (use air reckoning)
    bool countdown = false;             // PhysOut_State +68 (the respawn countdown)
    bool teleport_requested = false;    // PhysOut_State +69
    bool skeleton_over = false;         // Skeleton +599 (the wipeout is over)
    float response_strength = 0.f;      // Skeleton +580
    V3 com_velocity{};                  // SystemReckoning +16 (INFERRED: the damped one)
    V3 damped_com{};                    // SystemReckoning +64
    std::array<V3, 3> hips{};           // the hips frame's axes (columns 0, 1, 2 of TU3's matrix)
    std::optional<bool> bones_airborne; // in a wipeout: no bone on the world with normal.y > 0.33 (nullopt: no contact data)
    std::array<float, 2> gesture{};     // PhysOut Trick wipeout gesture X / Y (Processed2916 / 2920, WipeoutGestureStickX / Y)
};

// The five metric / bonus pairs hud2/homscoring shows (HOM_GetBonusData / HOM_GetBonusScores; the movie's SetupBailSpeedMetric /
// DropDistance / AirTime / BailDuration / BodyRotation, INFERRED: the BailScoringOutData words in that order).
struct Metrics {
    std::array<int, 5> scores{};
    std::array<float, 5> values{}; // m/s, m, s, s, degrees
};

class BailBonus {
public:
    static BailBonus load(const std::filesystem::path& db_big) {
        const auto db_shared = assets::shared_attrib_database(db_big); const auto& db = *db_shared;
        const auto* row = db.find_collection("scoring_wipeouts", "default");
        if (!row) throw std::runtime_error("Missing scoring_wipeouts/default");
        // layout +2100 + 80 i (skate3_hom.rs S3_CURVES, the Skate 3 skaterschema order)
        static constexpr std::array<std::uint64_t, 12> fields{
            0xA9B81D5BF44762E4ull, 0x95AE883C533FC1EBull, 0x2E61C1BB9D8A8A95ull, 0x05B6EAA1D6A19CCEull,
            0xC2D28EFB70B37684ull, 0x96CDCC590988982Eull, 0x32B1A3C2961F4E6Eull, 0x36274FBAE087E832ull,
            0x1D49983B40C59E5Aull, 0xB2A997F8579B1998ull, 0x6CD9F0CD7675949Cull, 0x2451424AD330B08Full};
        BailBonus b;
        // BodyTweakAttribData (0x18): ID +0, direction +8 / +12, hold frames +16, points +20; the gesture threshold; the toe scale (+3064)
        const auto u32 = [](std::span<const std::uint8_t> raw, std::size_t o) {
            return (std::uint32_t(raw[o]) << 24) | (std::uint32_t(raw[o + 1]) << 16) | (std::uint32_t(raw[o + 2]) << 8) | raw[o + 3];
        };
        if (const auto t = db.resolve_field(*row, 0x5717CFCCCA59BD47ull); t && t->value && t->value->array)
            for (const auto item : t->value->array->items) {
                if (item.size() < 24) throw std::runtime_error("Short Hall of Meat body tweak");
                b.tweaks_.push_back({std::bit_cast<std::int32_t>(u32(item, 0)), {std::bit_cast<float>(u32(item, 8)), std::bit_cast<float>(u32(item, 12))},
                                     u32(item, 16), u32(item, 20)});
            }
        if (const auto t = db.resolve_field(*row, 0x9C494E9614FA5ED6ull); t && t->value && t->value->raw.size() >= 4) b.tweak_threshold_ = t->value->as_float();
        if (const auto t = db.resolve_field(*row, 0x72A3CCC3C75697CDull); t && t->value && t->value->raw.size() >= 4) b.toe_scale_ = t->value->as_float();
        // the points of a thing hit, by its type: {s32 type, u32 points} records and the default of the types without one
        const auto points_of = [&](std::uint64_t list, std::uint64_t fallback) {
            Points p;
            if (const auto t = db.resolve_field(*row, list); t && t->value && t->value->array)
                for (const auto item : t->value->array->items) if (item.size() >= 8) p.by_type[std::bit_cast<std::int32_t>(u32(item, 0))] = u32(item, 4);
            if (const auto t = db.resolve_field(*row, fallback); t && t->value && t->value->raw.size() >= 4) p.fallback = t->value->as_u32();
            return p;
        };
        b.points_ = {points_of(0x9E620977A93D37BAull, 0x96276C7210F1FDD2ull), points_of(0xFF1CED9B60B28CDAull, 0xFC8A190E55A10559ull),
                     points_of(0xD0E1C97AF413A1D3ull, 0xF54CF3579C22165Bull)};
        // a person's or vehicle's type: the livingworld_entities record of its model (recipe) -> ScoringEntityType -> EntityType
        if (const auto* any = db.find_collection("livingworld_entities", "default"))
            for (const auto& c : db.collections()) {
                if (c.class_key != any->class_key) continue;
                const auto at = [&](auto field) -> const assets::AttribCollection* {
                    const auto t = db.resolve_field(c, field);
                    if (!t || !t->value || t->value->raw.size() < 16) return nullptr;
                    const auto ref = t->value->refspec();
                    return db.find_collection(ref.class_key, ref.key);
                };
                const auto *model = at("Model"), *scoring = at(0xE356ED00ABF1D7F0ull);
                if (!model || !scoring) continue;
                const auto recipe = db.resolve_field(*model, 0x62F7C585686F3371ull), type = db.resolve_field(*scoring, 0x8B670C504A363A7Cull);
                if (recipe && recipe->value && type && type->value && type->value->raw.size() >= 4) b.types_[recipe->value->text()] = type->value->as_int32();
            }
        for (std::size_t i = 0; i < fields.size(); ++i) {
            const auto f = db.resolve_field(*row, fields[i]);
            if (!f || !f->value || f->value->raw.size() < 80) throw std::runtime_error("Missing a Hall of Meat curve");
            const auto raw = f->value->raw;
            const auto word = [&](std::size_t o) {
                return std::bit_cast<float>((std::uint32_t(raw[o]) << 24) | (std::uint32_t(raw[o + 1]) << 16) | (std::uint32_t(raw[o + 2]) << 8) | raw[o + 3]);
            };
            for (std::size_t k = 0; k < 8; ++k) { b.curves_[i].x[k] = word(16 + 4 * k); b.curves_[i].y[k] = word(48 + 4 * k); }
        }
        return b;
    }

    // Update 82DAE4F0, once per game tick (the bone damage stays with assets::BailDamage).
    void update(const Frame& f) {
        const bool was_wiping = wiping_, was_window = window_;
        const bool in_air = f.filtered == scoring::FilteredState::air || f.filtered == scoring::FilteredState::offboard_air;
        const bool wiping = f.filtered == scoring::FilteredState::wipeout && !f.teleport_requested && !f.countdown;
        wiping_ = wiping;
        window_timer_ = in_air ? 0.f : window_timer_ + kDt;
        window_ = in_air || (was_window && window_timer_ < 0.1f);
        const bool window_opened = !was_window && window_;
        const bool unannounced = !was_window && !was_wiping && wiping;
        if (window_opened || unannounced) {
            reset(f);
            if (unannounced) { bail_velocity_ = f.com_velocity; bail_speed_score_ = score(curve(2820, length(bail_velocity_))); speed_scored_ = true; }
        }
        if (wiping) in_wipeout(f); else outside(f);
    }
    bool wiping() const { return wiping_; }
    float seconds() const { return static_cast<float>(overall_frames_) * kDt; } // the whole bail so far, its run-up included
    // 82DAF1D8's end (RECOVERED): a bone reaching damage level 4 (break) this tick holds +2036 at 30 ticks, else it counts down; while
    // it runs the output's +200 is 1.0 (the camera's IsBrokenBoneSlowMo with the input word's bit 4, Skate 2 port publication.rs), and
    // +208 = the bones broken this tick. Call once per wipeout tick with the bone damage levels (assets::BailDamage).
    template <std::size_t N>
    void bones(const std::array<assets::BailDamageLevel, N>& levels) {
        int broken = 0;
        for (std::size_t i = 0; i < N && i < previous_levels_.size(); ++i)
            if (levels[i] >= assets::BailDamageLevel::break_part && previous_levels_[i] < assets::BailDamageLevel::break_part) ++broken;
        for (std::size_t i = 0; i < N && i < previous_levels_.size(); ++i) previous_levels_[i] = levels[i];
        if (broken != 0) broken_hold_ = 30; else if (broken_hold_ != 0) --broken_hold_;
    }
    bool broken_bone_slowmo() const { return wiping_ && broken_hold_ != 0; } // the output's +200 > 0
    // 82DADB48 (R, the Skate 2 port's start_wipeout_skate3): on entering the wipeout the feet take curve(+2420, the heavy landing speed)
    // x the damage scale: bone 15 (left foot) that, 14 (left toe) x the toe scale, 19 / 18 the right foot's.
    float heavy_landing_damage(float speed) const { return curve(2420, speed); }
    float toe_scale() const { return toe_scale_; }
    std::size_t tweak_count() const { return tweaks_.size(); }
    std::array<float, 2> tweak_direction(std::size_t i) const { return tweaks_.at(i).direction; }
    std::uint32_t tweak_frames(std::size_t i) const { return tweaks_.at(i).frames; }
    std::uint32_t tweak_points(std::size_t i) const { return tweaks_.at(i).points; }
    std::uint32_t body_tweak_score() const { return body_tweak_score_; }
    int current_tweak() const { return tweak_valid_ ? current_tweak_ : -1; } // OutputBailData's current body tweak

    // How many people, vehicles or props this bail hit (ObjectiveHOM.GetNumPedestriansHit / GetNumVehiclesHit / GetNumDMOsHit).
    std::size_t hits(Kind kind) const { return hit_[static_cast<std::size_t>(kind)].size(); }
    std::uint32_t points(Kind kind, int type) const {
        const auto& p = points_[static_cast<std::size_t>(kind)];
        const auto it = p.by_type.find(type);
        return it == p.by_type.end() ? p.fallback : it->second;
    }
    std::uint32_t points(Kind kind, const std::string& recipe) const {
        const auto it = types_.find(recipe);
        return points(kind, it == types_.end() ? -1 : it->second);
    }

    // The bail's hits and body tweaks since the last call, for the bonus rows of hud2/homscoring, which add them up themselves (UpdateHoM
    // 82774828 writes a tick's into the display's data, +68 .. +168, +84 and +248). Those of the run-up are not shown.
    struct News {
        std::array<std::vector<int>, 3> hits; // each one's points, by Kind
        std::optional<int> tweak;             // the points of the body tweaks
    };
    News take_news() { return std::exchange(news_, {}); }

    // the bonus sum 82DADA30
    std::uint32_t bonus() const {
        const std::uint32_t duration = score(curve(2980, static_cast<float>(moving_frames_) * kDt));
        return run_up_score() + max_rotation_score_ + bail_speed_score_ + current_.height_score + current_.time_score + total_.height_score +
               total_.time_score + score(curve(2180, response_sum_)) + duration + hit_score_;
    }
    Metrics metrics() const {
        Metrics m;
        m.scores = {static_cast<int>(bail_speed_score_), static_cast<int>(total_.height_score), static_cast<int>(total_.time_score),
                    static_cast<int>(score(curve(2980, static_cast<float>(moving_frames_) * kDt))), static_cast<int>(max_rotation_score_)};
        m.values = {length(bail_velocity_), max_.height, static_cast<float>(total_.frames) * kDt, static_cast<float>(moving_frames_) * kDt, max_rotation_};
        return m;
    }

private:
    static constexpr float kDt = std::bit_cast<float>(0x3C888889u);     // 1/60
    static constexpr float kDegrees = std::bit_cast<float>(0x42652EE1u); // 57.29578
    static constexpr float kPi = std::bit_cast<float>(0x40490FDBu), kTwoPi = std::bit_cast<float>(0x40C90FDBu);
    struct Points { std::unordered_map<int, std::uint32_t> by_type; std::uint32_t fallback = 0; };
    struct Drop { std::uint32_t frames = 0, time_score = 0, height_score = 0; float height = 0.f; };
    struct Tweak { std::int32_t id = -1; std::array<float, 2> direction{}; std::uint32_t frames = 0, points = 0; };
    // RotationTracker 82DEB830 / CalculateRotation (types: 0 yaw, 1 roll, 2 pitch)
    struct Tracker {
        int type = 0;
        std::optional<std::array<V3, 3>> last;
        float accumulated = 0.f;
        void reset(const std::array<V3, 3>& m) { last = m; accumulated = 0.f; }
        static V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
        static float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        static V3 normalize(V3 a) { const float l = std::sqrt(dot(a, a)); return l > 0.f ? V3{a[0] / l, a[1] / l, a[2] / l} : a; }
        float rotation(const std::array<V3, 3>& now) const {
            if (!last) return 0.f;
            const int axis_i = type == 0 ? 1 : type == 1 ? 2 : 0, ref_i = type == 1 ? 1 : type == 0 ? 2 : 1;
            const V3 axis = (*last)[axis_i], old_ref = (*last)[ref_i], new_ref = now[ref_i];
            const V3 side = normalize(cross(axis, new_ref));
            const V3 projected = normalize(cross(side, axis));
            if (0.f > dot(projected, old_ref)) return 0.f;
            // signed angle 0x829B0628: acos of the normalised dot, 2 pi - angle when (a x b) . axis < 0
            const V3 a = normalize(projected), b = normalize(old_ref);
            const float angle = std::acos(std::clamp(dot(a, b), -1.f, 1.f));
            return dot(cross(a, b), axis) < 0.f ? kTwoPi - angle : angle;
        }
        void update(const std::array<V3, 3>& now) {
            float delta = rotation(now);
            if (delta > kPi) delta -= kTwoPi; else if (delta < -kPi) delta += kTwoPi;
            accumulated = delta + accumulated;
            last = now;
        }
        // 82DF0CF8: a turn that unwinds after passing the minimum is banked whole
        float update_with_banking(const std::array<V3, 3>& now, float minimum) {
            const float before = accumulated, degrees = std::fabs(before * kDegrees);
            update(now);
            if (std::fabs(accumulated * kDegrees) >= degrees || degrees <= minimum) return 0.f;
            accumulated -= before;
            return degrees;
        }
    };

    static std::uint32_t score(float v) { return static_cast<std::uint32_t>(static_cast<std::int64_t>(v)); }
    static float length(V3 v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
    float curve(int offset, float x) const { return curves_[static_cast<std::size_t>((offset - 2100) / 80)].evaluate(x); }

    // Reset 82DAD0A8 (the wipeout flag and the window kept)
    void reset(const Frame& f) {
        bail_velocity_ = {}; overall_frames_ = moving_frames_ = 0;
        banked_ = current_rotation_ = max_rotation_ = 0.f;
        bail_speed_score_ = rotation_score_ = max_rotation_score_ = 0;
        current_ = max_ = total_ = Drop{};
        for (auto& h : hit_) h.clear();
        hit_score_ = 0; news_ = {};
        airborne_ = false; speed_scored_ = false;
        response_sum_ = 0.f;
        apex_ = start_ = {};
        broken_hold_ = 0; previous_levels_.fill(assets::BailDamageLevel::none);
        for (auto* t : {&pitch_, &yaw_, &roll_}) t->reset(f.hips);
        tweak_max_time_ = tweak_time_ = tweak_rotation_ = {}; tweak_entity_score_ = 0; previous_tweak_ = -1; last_rotation_ = banked_;
        current_tweak_ = -1; tweak_valid_ = just_tweaked_ = false; tweak_frames_ = 0; body_tweak_score_ = current_tweak_score_ = num_tweaks_ = 0;
    }
    void bank_rotation(const Frame& f, bool hold) {
        if (hold) { for (auto* t : {&pitch_, &yaw_, &roll_}) t->last = f.hips; return; }
        banked_ = pitch_.update_with_banking(f.hips, 30.f) + banked_;
        banked_ = yaw_.update_with_banking(f.hips, 30.f) + banked_;
        banked_ = roll_.update_with_banking(f.hips, 30.f) + banked_;
    }
    // 82DAD640: the window scores on +2260, the wipeout on +2900
    void rotation_scores() {
        const float yaw = std::fabs(yaw_.accumulated * kDegrees), pitch = std::fabs(pitch_.accumulated * kDegrees), roll = std::fabs(roll_.accumulated * kDegrees);
        current_rotation_ = ((yaw + pitch) + roll) + banked_;
        rotation_score_ = score(curve(window_ ? 2260 : 2900, current_rotation_));
        if (current_rotation_ - max_rotation_ >= 0.f) max_rotation_ = current_rotation_;
        max_rotation_score_ = std::max(max_rotation_score_, rotation_score_);
    }
    void start_drop(const Frame& f) {
        start_ = apex_ = f.damped_com; current_ = Drop{};
        last_rotation_ = banked_; current_tweak_ = -1; tweak_valid_ = just_tweaked_ = false; tweak_frames_ = 0;
    }
    // 82DAECB8: the apex, the airtime and drop height scores, then the body tweaks
    void air_drop(const Frame& f) {
        if (f.damped_com[1] > apex_[1]) apex_ = f.damped_com;
        if (!f.air_locked) ++current_.frames;
        current_.height = apex_[1] - f.damped_com[1];
        current_.time_score = score(curve(2500, static_cast<float>(current_.frames) * kDt));
        current_.height_score = score(curve(2580, current_.height));
        update_body_tweaks(f.air_locked, f.gesture);
        previous_tweak_ = current_tweak_;
    }
    // the unsigned 2-D angle (a squared length up to 1e-4 gives 0), as the Skate 2 port's try_unsigned_angle_2d
    static float unsigned_angle(std::array<float, 2> a, std::array<float, 2> b) {
        const float na = a[0] * a[0] + a[1] * a[1], nb = b[0] * b[0] + b[1] * b[1], minimum = std::bit_cast<float>(0x38D1B717u);
        if (!(na > minimum) || !(nb > minimum)) return 0.f;
        const float la = std::sqrt(na), lb = std::sqrt(nb);
        return std::acos(std::clamp((a[0] / la) * (b[0] / lb) + (a[1] / la) * (b[1] / lb), -1.f, 1.f));
    }
    // UpdateBodyTweaks 82DAD728: the gesture past the threshold picks the authored tweak within pi / count of it; holding it counts
    // frames, time and rotation for its slot, and reaching its hold frames scores its points once.
    void update_body_tweaks(bool locked, std::array<float, 2> gesture) {
        const int previous = current_tweak_;
        tweak_valid_ = just_tweaked_ = false; current_tweak_score_ = 0; current_tweak_ = -1;
        bool matched = false;
        if (!tweaks_.empty() && gesture[0] * gesture[0] + gesture[1] * gesture[1] > tweak_threshold_ * tweak_threshold_) {
            const float limit = kPi / static_cast<float>(tweaks_.size());
            for (const auto& t : tweaks_) {
                if (unsigned_angle(t.direction, gesture) >= limit) continue;
                const float rotation = current_rotation_, last = last_rotation_;
                last_rotation_ = rotation; current_tweak_ = t.id;
                if (t.id == previous) {
                    if (locked) tweak_valid_ = true;
                    else if (t.id >= 0 && t.id < 4) {
                        ++tweak_frames_;
                        const auto slot = static_cast<std::size_t>(t.id);
                        tweak_rotation_[slot] += rotation - last; tweak_time_[slot] += kDt;
                        const float held = static_cast<float>(tweak_frames_) * kDt;
                        if (held - tweak_max_time_[slot] >= 0.f) tweak_max_time_[slot] = held;
                    }
                } else {
                    tweak_frames_ = 0;
                    if (locked) just_tweaked_ = true;
                }
                if (tweak_frames_ == t.frames) { ++num_tweaks_; body_tweak_score_ += t.points; current_tweak_score_ = t.points; just_tweaked_ = true; }
                if (tweak_frames_ >= t.frames) tweak_valid_ = true;
                matched = true;
                break;
            }
        }
        if (!matched) tweak_frames_ = 0;
    }
    // EndAir 82DAEBC0
    void end_air() {
        total_.frames += current_.frames; total_.time_score += current_.time_score; total_.height_score += current_.height_score;
        total_.height = current_.height + total_.height;
        max_.frames = std::max(max_.frames, current_.frames); max_.time_score = std::max(max_.time_score, current_.time_score);
        max_.height_score = std::max(max_.height_score, current_.height_score);
        if (max_.height - current_.height < 0.f) max_.height = current_.height;
        current_ = Drop{};
        tweak_valid_ = just_tweaked_ = false; tweak_frames_ = 0; previous_tweak_ = current_tweak_; current_tweak_ = -1; last_rotation_ = banked_;
    }
    // 82DAD528: the things hit in tweak 2 (+2340), tweak 1's hold time (+2100), tweaks 3 and 0
    // in whole spins (+2740 / +2660) and the body tweak points
    std::uint32_t run_up_score() const {
        const auto spins = [](float a) { return std::floor((a + 90.f) * std::bit_cast<float>(0x3B360B61u)); };
        return score(curve(2340, static_cast<float>(tweak_entity_score_)) + curve(2100, tweak_time_[1]) + curve(2740, spins(tweak_rotation_[3])) +
                     curve(2660, spins(tweak_rotation_[0]))) + body_tweak_score_;
    }
    // 82DAF1D8 (the bone damage and severity stay with assets::BailDamage)
    void in_wipeout(const Frame& f) {
        const bool was_airborne = airborne_;
        airborne_ = f.bones_airborne.value_or(false);
        if (!was_airborne && airborne_) start_drop(f);
        else if (was_airborne && !airborne_) { air_drop(f); end_air(); }
        for (const auto& h : f.touching) {
            auto& known = hit_[static_cast<std::size_t>(h.kind)];
            if (known.size() >= 8 || std::find(known.begin(), known.end(), h.id) != known.end()) continue;
            known.push_back(h.id); hit_score_ += h.points;
            news_.hits[static_cast<std::size_t>(h.kind)].push_back(static_cast<int>(h.points));
            if (current_tweak_ == 2 || previous_tweak_ == 2) ++tweak_entity_score_;
        }
        if (airborne_) air_drop(f);
        bank_rotation(f, f.air_locked || f.skeleton_over);
        rotation_scores();
        if (!f.air_locked) { ++overall_frames_; if (!f.skeleton_over) ++moving_frames_; }
        if (f.response_strength > 0.f) response_sum_ += f.response_strength;
        if (just_tweaked_) news_.tweak = news_.tweak.value_or(0) + static_cast<int>(current_tweak_score_);
    }
    // 82DAEDC8: the window's run-up (the heavy landing memory: PROVISIONAL none)
    void outside(const Frame& f) {
        if (!window_) return;
        const bool was_airborne = airborne_;
        airborne_ = f.filtered == scoring::FilteredState::air || f.filtered == scoring::FilteredState::offboard_air;
        if (airborne_ && !was_airborne) start_drop(f);
        else if (was_airborne && !airborne_) { air_drop(f); end_air(); }
        if (airborne_) {
            air_drop(f);
            if (!speed_scored_ || length(f.com_velocity) > length(bail_velocity_)) bail_velocity_ = f.com_velocity;
            bail_speed_score_ = score(curve(2820, length(bail_velocity_)));
            speed_scored_ = true;
        }
        bank_rotation(f, f.air_locked);
        rotation_scores();
        if (!f.air_locked) ++overall_frames_;
    }

    std::array<scoring::PointGraph, 12> curves_{};
    bool wiping_ = false, window_ = false, airborne_ = false, speed_scored_ = false;
    float window_timer_ = 0.f;
    V3 bail_velocity_{}, start_{}, apex_{};
    std::uint32_t overall_frames_ = 0, moving_frames_ = 0;
    float banked_ = 0.f, current_rotation_ = 0.f, max_rotation_ = 0.f, response_sum_ = 0.f;
    std::uint32_t bail_speed_score_ = 0, rotation_score_ = 0, max_rotation_score_ = 0;
    Drop current_, max_, total_;
    Tracker pitch_{2}, yaw_{0}, roll_{1};
    std::uint32_t broken_hold_ = 0;
    std::array<assets::BailDamageLevel, 25> previous_levels_ = [] { std::array<assets::BailDamageLevel, 25> a; a.fill(assets::BailDamageLevel::none); return a; }();
    std::array<Points, 3> points_;                          // by Kind
    std::unordered_map<std::string, int> types_;            // EEntityType by recipe
    std::array<std::vector<std::uint64_t>, 3> hit_;         // the things this bail hit, by Kind
    std::uint32_t hit_score_ = 0;
    News news_;
    std::vector<Tweak> tweaks_;
    float tweak_threshold_ = 0.f, toe_scale_ = 0.f;
    // +2100 last rotation, +2120 / +2136 / +2152 per tweak longest hold / total hold / rotation, +2168 tweak-2 entity hits, +2176 previous
    float last_rotation_ = 0.f;
    std::array<float, 4> tweak_max_time_{}, tweak_time_{}, tweak_rotation_{};
    std::uint32_t tweak_entity_score_ = 0;
    int previous_tweak_ = -1, current_tweak_ = -1;
    bool tweak_valid_ = false, just_tweaked_ = false;
    std::uint32_t tweak_frames_ = 0, body_tweak_score_ = 0, current_tweak_score_ = 0, num_tweaks_ = 0;
};

} // namespace skate3::viewer::hom
