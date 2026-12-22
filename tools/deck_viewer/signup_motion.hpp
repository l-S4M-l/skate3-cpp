#pragma once
// ==== sign-up characters ==== How the pros, hosts and photographers at a challenge's locator move: TU3's `marquee` and
// `Photographer` living-world graphs (data/state/livingworldentities/marquee: marquee.xml, Photographer.xml, motiongraph_marquee_collision.xml,
// MotionGraph_Photographer.xml), research/CHALLENGE_SIGNUP_CHARACTERS.md "How they move".
//   Idle       IdleBasicCyc of the entity's livingworld_entity_animation collection, blend 0.1 s.
//   Colliding  a touch by the skater or his board: CollisionBack / Fwd / Right / LeftStanding (blend 0.3 s, never mirrored), then Idle.
//   Pictures   Photographer only, while his challenge runs (cSpawnedCharacter flag 0x40: 82556B38 at the challenge's start, 82555724 for one
//              spawned during it; 82556848 clears it at the end): PHOT_SHOOT_FROMSTAND_N_0_INTO (1.0 s; only from Idle), the blend space
//              PHOTO_SHOOT_BLEND aimed at the skater (0.1 s), PHOT_SHOOT_FROMSTAND_N_0_OUT (1.0 s), then Idle.
// Not playable: PHOT_SHOOT_REVIEW (its flag 0x20 is only ever cleared in TU3) and ProTrackSkater's GreetChannel (no collection has the clip).
#include "living_world_locomotion.hpp"
#include "skate3/anim/stock_animation.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
#include <random>
#include <string>
#include <variant>
#include <vector>

namespace skate3::viewer::living_world {

// PhotographSkater (8269E878) sets BearingToTarget and PitchToTarget (degrees) and the bank's authored blend space picks the clips.
class PhotoAim {
public:
    explicit PhotoAim(const anim::abin::Bank& bank)
        // the digest is only the metadata's identity label; one bank, nothing to tell apart
        : tree_(anim::build_stock_tree(anim::AnimationMetadata::from_bank(bank, "pedestrian", std::string(64, '0')), "PHOTO_SHOOT_BLEND", {})) {
        if (!std::holds_alternative<anim::BlendSpace>(tree_.node)) throw std::runtime_error("PHOTO_SHOOT_BLEND is not a blend space");
    }
    void update(float dt, float bearing, float pitch) {
        const anim::SettableAttribute in[2]{{anim::encode_name("BearingToTarget"), bearing}, {anim::encode_name("PitchToTarget"), pitch}};
        tree_.set_attributes(in);
        anim::AdvanceResult ignored;
        tree_.advance(dt, 0.f, ignored);
    }
    std::vector<anim::Sqt> pose(const ClipBank& bank) const {
        std::vector<anim::Sqt> out;
        float sum = 0.f;
        each([&](const anim::ClipNode& clip, float weight) {
            const auto next = bank.sample(bank.clip(clip.name), clip.clip.clock.sample_time(), false, true);
            sum += weight;
            if (out.empty()) { out = next; return; }
            for (std::size_t b = 0; b < out.size() && b < next.size(); ++b) out[b] = anim::blend_sample(out[b], next[b], weight / sum);
        });
        return out;
    }
    // The clip with the largest weight (checks, traces).
    std::string dominant() const {
        std::string name;
        float best = -1.f;
        each([&](const anim::ClipNode& clip, float weight) { if (weight > best) { best = weight; name = clip.name; } });
        return name;
    }

private:
    template <class F> void each(const F& f) const {
        const auto& space = std::get<anim::BlendSpace>(tree_.node);
        const auto& children = space.simplexes[space.current].children;
        for (std::size_t k = 0; k < children.size(); ++k)
            if (space.weights[k] > 0.f) f(std::get<anim::ClipNode>(space.children[children[k]].node), space.weights[k]);
    }
    anim::PlaybackTree tree_;
};

struct SignupMotion {
    enum class State : std::uint8_t { idle, colliding, shoot_into, shooting, shoot_out };
    State state = State::idle;
    std::optional<PhotoAim> aim;

    // At his spot. False: his animation set has no idle clip (never stand him in the bind pose).
    bool start(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, bool photographing, const PhotoAim* photo) {
        const auto* clip = set.pick("IdleBasicCyc", rng);
        if (!clip) return false;
        actor.play(bank, clip->name, std::uniform_real_distribution<float>(0.f, 1.f)(rng), true, false, 0.f); // HOST: a random phase
        state = State::idle;
        aim.reset();
        if (photographing && photo) { aim = *photo; state = State::shooting; } // no last state: TrackTargetFromIdle is passed over
        return true;
    }
    // Touched. `side`: the way he is pushed against his facing (F / B / L / R; FromBack / FromFront / FromRight / FromLeft).
    // PictureTaking holds IgnoreCollision, and Colliding is not interruptable.
    bool bump(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, char side) {
        if (state != State::idle && state != State::shoot_out) return false;
        const auto* clip = set.pick(side == 'F' ? "CollisionFwdStanding" : side == 'B' ? "CollisionBackStanding" : side == 'L' ? "CollisionLeftStanding" : "CollisionRightStanding", rng);
        if (!clip) return false;
        actor.play(bank, clip->name, 0.f, false, false, 0.3f);
        state = State::colliding;
        return true;
    }
    // One update; no root motion (LockToCurrentPosition). bearing / pitch: degrees to the skater (right and up positive).
    void update(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, bool photographing, const PhotoAim* photo, float bearing, float pitch, float dt) {
        actor.advance_in_place(dt);
        photographing = photographing && photo;
        const bool over = actor.remaining() <= 0.01f; // WillExpire InTime 0.01
        const auto idle = [&] {
            if (const auto* clip = set.pick("IdleBasicCyc", rng)) actor.play(bank, clip->name, 0.f, true, false, 0.1f);
            state = State::idle;
            aim.reset();
        };
        const auto shoot = [&] { aim = *photo; state = State::shooting; };
        switch (state) {
        case State::idle:
            if (!photographing) break;
            actor.play(bank, "PHOT_SHOOT_FROMSTAND_N_0_INTO", 0.f, false, false, 1.f);
            state = State::shoot_into;
            break;
        case State::colliding:
            if (over) { if (photographing) shoot(); else idle(); }
            break;
        case State::shoot_into:
        case State::shooting:
            if (!photographing) { actor.play(bank, "PHOT_SHOOT_FROMSTAND_N_0_OUT", 0.f, false, false, 1.f); state = State::shoot_out; aim.reset(); }
            else if (state == State::shoot_into && over) shoot();
            break;
        case State::shoot_out:
            if (over) idle();
            break;
        }
        if (state != State::shooting) return;
        aim->update(dt, bearing, pitch);
        actor.set_external(bank, aim->pose(bank), 0.1f);
    }
};

// The skater collision capsules {radius, length, mass} of the entity's livingworld_models record (main body, each arm), as
// the pedestrians' (living_world_data.cpp): a marquee character is an ordinary Pedestrian to the physics (82E26430).
struct SignupCapsules { std::array<float, 3> main{}, arm{}; };
inline SignupCapsules signup_capsules(const assets::AttribDatabase& db, const std::string& entity) {
    SignupCapsules out;
    const auto be32 = [](std::span<const std::uint8_t> b, std::size_t at) { return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3]; };
    const auto* record = db.find_collection("livingworld_entities", entity);
    const auto ref = record ? db.resolve_field(*record, "Model") : std::nullopt;
    if (!ref || !ref->value || ref->value->array || ref->value->raw.size() < 16) return out;
    const auto* model = db.find_collection(assets::attrib_hash64("livingworld_models"), std::uint64_t(be32(ref->value->raw, 8)) << 32 | be32(ref->value->raw, 12));
    if (!model) return out;
    const auto three = [&](std::uint64_t field, std::array<float, 3>& to) {
        const auto v = db.resolve_field(*model, field);
        if (v && v->value && !v->value->array && v->value->raw.size() >= 12) for (std::size_t k = 0; k < 3; ++k) to[k] = std::bit_cast<float>(be32(v->value->raw, 4 * k));
    };
    three(0xB470A93464F84774ull, out.main);
    three(0xE8DEC58645CB5EAFull, out.arm);
    return out;
}

} // namespace skate3::viewer::living_world
