// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/stats_backend.hpp"
#include "skate3/scoring.hpp"
#include <cmath>

namespace skate3::viewer::graph_skater {

// Bridges the local player's fixed simulation tick to the profile. The port
// has no PhysOut packet for these counters yet. See research/RETAIL_STATS.md
// for the source of each mapping and the remaining differences.
class StatsFeed {
public:
    explicit StatsFeed(assets::StatsBackend& stats) : stats_(stats) {}

    void load_bail_damage(const std::filesystem::path& db) {
        if (stats_.available()) bail_damage_ = assets::BailDamage::load(db, stats_.bail_damage_constants());
    }

    // ==== Party Play ==== this bail's bone damage so far (HoM WipeoutScorer GetBoneScore 82DAD448 and the bone levels)
    std::optional<assets::BailDamageResult> bail_result() const {
        if (!bail_damage_) return std::nullopt;
        return bail_damage_->result();
    }

    // ==== Party Play ==== the Hall of Meat heavy landing (82DADB48): each foot's damage (curve +2420 x the damage scale), the toes x scale
    float bail_damage_scale() const { return bail_damage_ ? bail_damage_->damage_scale() : 0.f; }
    void heavy_landing(float left, float right, float toe_scale) {
        if (!bail_damage_) return;
        bail_damage_->hit(15, left); bail_damage_->hit(14, toe_scale * left);
        bail_damage_->hit(19, right); bail_damage_->hit(18, toe_scale * right);
    }

    void begin_bail() {
        bail_frames_ = 0;
        bail_recorded_ = false;
        if (bail_damage_) bail_damage_->reset();
    }

    void bail_contact(const std::array<assets::BailContactForce, 24>& contacts, bool over) {
        // UpdateWipeouts 82774DA0 counts the first Skeleton+599 over tick.
        if (over && !bail_recorded_) {
            stats_.add(assets::Statistic::wipeouts, 1.f);
            if (bail_damage_) {
                const auto seconds = static_cast<float>(bail_frames_) * (1.f / 60.f);
                stats_.finish_bail(bail_damage_->result(), seconds, seconds);
            }
            bail_recorded_ = true;
        }
        // The bones break for as long as the bail is scored (82DAF1D8), over or not: a body at rest can start to roll again.
        if (bail_damage_) bail_damage_->tick(contacts);
        if (!bail_recorded_) ++bail_frames_;
    }

    void movement(std::array<float, 3> position, unsigned state, bool pushed, bool mongo) {
        if (!stats_.available()) return;
        const auto category = state / 100;
        const bool bailing = category == 3;
        const bool walking = category == 5;
        if (category == 7) {
            previous_.reset();
            walk_distance_ = 0;
            stats_.reset_transient();
            pending_tricks_.clear();
            return;
        }
        constexpr float dt = 1.f / 60.f;
        stats_.add(assets::Statistic::time_played, dt);
        if (pushed) stats_.add(mongo ? assets::Statistic::mongo_pushes : assets::Statistic::pushes, 1.f);
        if (previous_ && previous_category_ == category) {
            const float delta = std::hypot(position[0] - (*previous_)[0], position[1] - (*previous_)[1], position[2] - (*previous_)[2]);
            if (delta > stats_.distance_cutoff()) {
                if (bailing) {
                    stats_.bank(assets::Statistic::bail_distance, delta);
                } else if (walking) {
                    stats_.bank(assets::Statistic::walking_distance, delta);
                    walk_distance_ += delta;
                    stats_.raise(assets::PersonalBest::walking, walk_distance_);
                } else {
                    stats_.bank(assets::Statistic::distance, delta);
                }
            }
        }
        if (!walking) walk_distance_ = 0;
        previous_ = position;
        previous_category_ = category;
    }

    void scoring(const scoring::ScoreModule& module, const scoring::ScorableCatalog& catalog) {
        if (!stats_.available()) return;
        using assets::PersonalBest;
        using assets::Statistic;
        using scoring::EventType;
        using scoring::MetricKind;
        const auto& finished = module.state().finished;
        for (const auto& event : module.events()) {
            switch (event.type) {
            case EventType::trick_ended:
                if (const auto* info = catalog.info(event.id); info && info->category != scoring::Category::metric)
                    pending_tricks_.push_back({info->name, info->category == scoring::Category::flips,
                                              info->name.starts_with("late")});
                break;
            case EventType::sequence_finished:
                settle_tricks(!event.tap);
                if (!event.tap) {
                    stats_.raise(PersonalBest::sequence_score, event.value);
                    stats_.raise(PersonalBest::sequence_tricks, static_cast<float>(finished.sequence_size));
                }
                break;
            case EventType::bailed:
                settle_tricks(false);
                break;
            case EventType::line_finished:
                stats_.raise(PersonalBest::line_score, event.value);
                break;
            case EventType::metrics_finished:
                switch (static_cast<MetricKind>(static_cast<int>(event.value))) {
                case MetricKind::air:
                    stats_.raise(PersonalBest::air_time, finished.air_time);
                    stats_.raise(PersonalBest::air_distance, finished.air_horizontal);
                    stats_.raise(PersonalBest::launch, finished.air_height);
                    stats_.raise(PersonalBest::grass_gap, finished.gaps[0]);
                    stats_.raise(PersonalBest::stair_gap, finished.gaps[1]);
                    stats_.add(Statistic::grab_time, finished.grab_time);
                    break;
                case MetricKind::manual:
                    stats_.add(Statistic::manual_distance, finished.manual_length);
                    stats_.raise(PersonalBest::manual, finished.manual_length);
                    break;
                case MetricKind::grind:
                    stats_.add(Statistic::grind_distance, finished.grind_length);
                    stats_.raise(PersonalBest::grind, finished.grind_length);
                    break;
                case MetricKind::powerslide:
                    stats_.add(Statistic::powerslide_distance, finished.powerslide_length);
                    stats_.raise(PersonalBest::powerslide, finished.powerslide_length);
                    break;
                case MetricKind::handplant:
                    // 82774230 consumes the completed invert duration from Scoring2.
                    stats_.add(Statistic::invert_time, finished.handplant_time);
                    break;
                default: break;
                }
                break;
            default: break;
            }
        }
    }

private:
    void settle_tricks(bool landed) {
        using assets::Statistic;
        for (const auto& trick : pending_tricks_) {
            stats_.trick(trick.name, landed);
            stats_.add(landed ? Statistic::successful_tricks : Statistic::unsuccessful_tricks, 1.f);
            if (landed && trick.flip) stats_.add(Statistic::flip_tricks, 1.f);
            if (landed && trick.late) stats_.add(Statistic::late_flips, 1.f);
        }
        pending_tricks_.clear();
    }

    struct Trick {
        std::string name;
        bool flip, late;
    };
    assets::StatsBackend& stats_;
    std::optional<assets::BailDamage> bail_damage_;
    unsigned bail_frames_{};
    bool bail_recorded_{};
    std::optional<std::array<float, 3>> previous_;
    unsigned previous_category_ = 0;
    float walk_distance_ = 0;
    std::vector<Trick> pending_tricks_;
};
}
