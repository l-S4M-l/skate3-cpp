// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== peds ==== the pedestrians' voices: the living world's SPCH project (data/audio/english/livingworldspeech.big), read from the game's
// own files at run time. Evidence: side-session notes bugfix-nov20b-pedspeech.md (TU3 dumps research/private/tu3/symbols/bugfix-nov20b/
// pedspeech). RECOVERED unless marked:
//  * a pedestrian speaks when its audio state CHANGES (SFXObj_PedestrianSpeech 824D9908; lw::System::take_speech holds the latch);
//  * sub_824AB6C8 maps the state to an event of the project (event_of below; 7 / 8 are the grunt 51);
//  * sub_824ABA18 -> sub_824A8C78: the speaker's repeat of the event and the speaker's gap (clocks per eSk8Characters number, so peds of
//    one model share them) -> sub_824A75F0: the probability roll, the player's speed window (km/h), zombie mode lets only the events with
//    tuning byte 60 through -> sub_824A73F0: a free stream of the two the living world has, or the interrupt of a lower-priority line
//    when the new event's +13 flag is set -> sub_824ABD90 plays with parameters [1] CharType, [2] CharID (aud_characteristics of the
//    model's Character), [3] near (2) / far (1) by the speaker's near distance for 101 / 104 / 202 / 501 / 203 (and 603, whose [4] is the
//    zombie flag), or the zombie flag (1 / 2) for 606 / 609 / 201 / 1901;
//  * the voice is positioned (SFXCTL_3DObjPos: the distance and the azimuth from the listener; MixMap roll-off 4..70 m "1 - sin"); a line
//    that stays silent for 60 updates is cut (aud_speech.default lowvol count 60).
// HOST: the MixMap slot levels (7 near / 8 far), the echo voice's pre-delay and the azimuth notch filter are not applied; a pan by the
// side component stands in for the azimuth; the NotFollow lists, the challenge-type blocks and the race-mode mute are not read.
#include "spch_speech.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>

namespace skate3::viewer::ped_speech {

// sub_824AB6C8: the pedestrian audio state -> the livingworld SPCH event (0: the state says nothing).
inline std::uint16_t event_of(int state, std::uint32_t char_type, std::mt19937& rng) {
    const auto coin = [&] { return std::uniform_int_distribution<int>(0, 1)(rng) == 0; };
    switch (state) {
    case 1: case 3: // Wandering / Walk: security guards' radio, the bums' three
        if (char_type == 0x40u) return 8277; // 102_Radio
        if (char_type == 0x4000u) { const int k = std::uniform_int_distribution<int>(0, 2)(rng); return k == 0 ? 8214 : k == 1 ? 8247 : 8248; }
        return 0;
    case 2: return 8214;                                     // Idle: 1901_shout
    case 4: case 5: return 8208;                             // AvoidJump / AvoidSkater: 204_gasp
    case 6: return 8207;                                     // CollisionKnockdown: 202_impact_react
    case 7: case 8: case 51: return 8206;                    // CollisionStanding / Colliding (-> PedGrunt): 201_grunt
    case 10: return coin() ? 8220 : 8209;                    // CollisionNearbyReaction: 203_concern / 205_spec_collision
    case 11: case 16: case 60: return 8196;                  // 605_chase_terminate
    case 12: return 8201;                                    // ChaseResting: 611_cool_down
    case 14: return coin() ? 8194 : 8198;                    // JoinChase: 603_chase_start / 607_chase_join
    case 15: return 8198;                                    // JoinChasePrimary: 607_chase_join
    case 17: return 8199;                                    // AttemptTakeDown: 609_lunge
    case 18: return 8195;                                    // TakeDownFailure: 604_hot_pursuit
    case 19: case 65: return 8197;                           // TakeDownSuccess / Block: 606_catch
    case 20: case 21: case 22: return coin() ? 8224 : 8217;  // Flee: 108_flee / 109_help
    case 23: case 24: return 8202;                           // cheers: 101_pos
    case 25: return 8204;                                    // StopCheer: 104_spec_slam
    case 53: case 54: return 8210;                           // the warning: 501_warn
    case 66: return 8298;                                    // the taze: 330_TzerStart
    case 67: return 8299;                                    // EndTaze: 331_TzerDone
    default: return 0;
    }
}

class Speaker {
public:
    Speaker(std::shared_ptr<const spch_speech::Project> project, std::shared_ptr<const spch_speech::TuningTable> tuning)
        : project_(std::move(project)), tuning_(std::move(tuning)) {}

    struct Context { double now = 0.0; float speed_kmh = 0.f; bool zombie = false; };
    // A pedestrian's new audio state. Returns what started (diagnostics), nullopt when nothing plays.
    std::optional<std::string> cue(std::size_t ped, int state, int character, std::uint32_t char_type, std::uint32_t char_id, float near_distance,
                                   float distance, const Context& ctx) {
        const std::uint16_t event = event_of(state, char_type, rng_);
        why_.clear();
        const auto tune = tuning_ ? tuning_->get(1, event) : spch_speech::Tuning{};
        if (ctx.zombie && !tune.zombie) { why_ = "zombie mode"; return std::nullopt; }
        if (const auto said = said_.find({character, event}); said != said_.end() && ctx.now - said->second < tune.repeat) { why_ = "repeat"; return std::nullopt; }
        if (tune.speaker_gap > 0.f)
            if (const auto spoke = spoke_.find(character); spoke != spoke_.end() && ctx.now - spoke->second < tune.speaker_gap) { why_ = "speaker gap"; return std::nullopt; }
        if (tune.probability < 99.9f && std::uniform_int_distribution<int>(0, 999)(rng_) * 0.1f >= tune.probability) { why_ = "probability"; return std::nullopt; }
        if ((tune.speed_min > 0.f && ctx.speed_kmh < tune.speed_min) || (tune.speed_max > 0.f && ctx.speed_kmh > tune.speed_max)) { why_ = "speed window"; return std::nullopt; }
        std::array<std::uint32_t, 8> parameters{};
        parameters[1] = char_type;
        parameters[2] = char_id;
        const std::uint32_t near_far = distance <= near_distance ? 2u : 1u, zombie = ctx.zombie ? 2u : 1u;
        switch (event) {
        case 8202: case 8204: case 8207: case 8210: case 8220: parameters[3] = near_far; break;
        case 8194: parameters[3] = near_far; parameters[4] = zombie; break;
        case 8197: case 8199: case 8206: case 8214: parameters[3] = zombie; break;
        default: break;
        }
        auto samples = project_->pick_event(event, parameters, rng_);
        if (samples.empty()) { why_ = "no sentence of this voice (event " + std::to_string(event) + ")"; return std::nullopt; }
        std::size_t slot = streams_.size();
        for (std::size_t k = 0; k < streams_.size(); ++k) if (!streams_[k] && slot == streams_.size()) slot = k;
        if (slot == streams_.size()) { // both streams busy: the interrupt of the lowest-priority line below this one
            if (!tune.interrupt) { why_ = "both streams busy"; return std::nullopt; }
            for (std::size_t k = 0; k < streams_.size(); ++k)
                if (streams_[k]->priority < tune.priority && (slot == streams_.size() || streams_[k]->priority < streams_[slot]->priority)) slot = k;
            if (slot == streams_.size()) { why_ = "both streams busy with higher lines"; return std::nullopt; }
        }
        said_[{character, event}] = ctx.now;
        spoke_[character] = ctx.now;
        const std::string label = "pedestrian " + std::to_string(ped) + " voice " + std::to_string(character) + " event " + std::to_string(event) + " (state " +
                                  std::to_string(state) + ", " + std::to_string(static_cast<int>(distance)) + " m)";
        streams_[slot].reset();
        streams_[slot] = Playing{std::make_unique<spch_speech::Line>(project_, std::move(samples), label, 0x50454400u + static_cast<std::uint32_t>(slot)), ped, tune.priority};
        return label;
    }
    // Every frame: each line at its pedestrian's head (`where(ped)`: nullopt when it is gone: the line stops), heard from `listener`
    // whose right axis is `right`; `gain` the Dialogue slider.
    template <class Where>
    void update(Where&& where, const std::array<float, 3>& listener, const std::array<float, 3>& right, float gain) {
        for (auto& s : streams_) {
            if (!s) continue;
            const auto at = where(s->ped);
            if (!at) { s.reset(); continue; }
            const float dx = (*at)[0] - listener[0], dy = (*at)[1] - listener[1], dz = (*at)[2] - listener[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float u = std::clamp((d - 4.f) / 66.f, 0.f, 1.f);
            const float level = 1.f - std::sin(u * 1.5707963f);
            const float side = d > 1e-3f ? std::clamp((dx * right[0] + dy * right[1] + dz * right[2]) / d, -1.f, 1.f) : 0.f;
            const float a = (side + 1.f) * 0.78539816f; // equal power: left cos, right sin
            s->line->set_pan(std::cos(a), std::sin(a));
            s->line->update(gain * level);
            if (level <= 0.f) { if (++s->quiet > 60) { s.reset(); continue; } }
            else s->quiet = 0;
            if (s->line->finished() || ++s->age > 60 * 30) s.reset();
        }
    }
    void stop() { for (auto& s : streams_) s.reset(); }
    const std::string& why_silent() const { return why_; } // the last cue that played nothing (diagnostics)

private:
    struct Playing {
        std::unique_ptr<spch_speech::Line> line;
        std::size_t ped = 0;
        std::uint32_t priority = 50;
        int quiet = 0, age = 0;
    };
    std::shared_ptr<const spch_speech::Project> project_;
    std::shared_ptr<const spch_speech::TuningTable> tuning_;
    std::array<std::optional<Playing>, 2> streams_; // eSpeechChannel_Living_World: the Default and Auxiliary streams
    std::map<std::pair<int, std::uint16_t>, double> said_; // (speaker, event) -> when
    std::map<int, double> spoke_;                          // speaker -> when
    std::mt19937 rng_{0x5045444Fu};
    std::string why_;
};

} // namespace skate3::viewer::ped_speech
