#pragma once
// ==== Create-A-Skater ==== the CAS animation banks decoded from the game's own .abin files at run time (no baked clips):
//  - the set's waiting loop and posture loops: data/anim/cac_edit_<gender>.abin (loose on the disc; Character::CASAnimationManager::
//    LoadBaseAnims 82532E58 requests cac_edit_male / cac_edit_female), clips CAS_STAND / CAS_STAND_STIFF / _SLOUCH / _BUFF, bound to
//    their CAC_* pose. Replaces private/cas/cas_edit_<gender>[_<posture>].clip (tools/cas/bake_cas_clip.py).
//  - the gestures: miscload.big data/anim/gesture/cac_<gender>_<gesture>.abin, the file's first clip bound to CAC_MALE / CAC_FEMALE,
//    and the posture poses POSTURE_STIFF_POSE / _SLOUCH_ / _BUFF_ of cac_<gender>_wave.abin. Replaces private/menu/cas/gestures/
//    *.clip and posture_<gender>.casp (tools/cas/bake_gestures.py).
// The samples are the bank's own decode (skate3_anim_data AnimationFrames: VBR / RAW as the stock skater banks), in the layout the
// bakers wrote: the first 66 bones (body, board, fingers), frames as deltas over the bind, identity where the clip does not animate
// a bone, and identity for the trajectory bone 0 (HOST: the host places the skater). cas_animation_tests compares them with the
// baked files when those are present.
#include "cas_animation.hpp"
#include "skate3/anim/abin.hpp"
#include "skate3/anim/animation_banks.hpp"
#include "skate3/anim/animation_frames.hpp"
#include "skate3/anim/sqt.hpp"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::viewer::host {

class CasBank {
public:
    static constexpr std::size_t kBones = 66; // body, board and fingers: what the bakers kept of the CAC hierarchies

    static CasBank parse(std::vector<std::uint8_t> bytes, std::string name) {
        CasBank b;
        auto bank = std::make_shared<anim::abin::Bank>(anim::abin::Bank::parse(std::move(bytes)));
        b.bank_ = bank;
        b.banks_ = std::make_unique<anim::AnimationBanks>(anim::AnimationBanks{{bank}, {std::move(name)}});
        b.frames_ = std::make_unique<anim::AnimationFrames>(anim::AnimationFrames::from_banks(*b.banks_, anim::PartCoverage::leading));
        if (b.frames_->bone_names.size() < kBones) throw std::runtime_error("CAS bank: hierarchy has fewer than 66 bones");
        return b;
    }

    std::vector<std::string_view> clip_names() const { return frames_->clip_names(); }
    std::vector<std::string> pose_names() const {
        std::vector<std::string> out;
        for (const auto& r : bank_->records())
            if (std::holds_alternative<anim::abin::Pose>(r.data)) out.push_back(r.header.name);
        return out;
    }
    // The first pose whose name starts with `prefix` (bake_cas_clip.py --bind-prefix; bake_gestures.py: the exact name).
    std::optional<std::string> pose_named(std::string_view prefix, bool exact = false) const {
        const auto want = anim::abin::to_ascii_upper(prefix);
        for (const auto& n : pose_names()) {
            const auto up = anim::abin::to_ascii_upper(n);
            if (exact ? up == want : up.starts_with(want)) return n;
        }
        return std::nullopt;
    }

    // A pose record's first 66 bones; the bones the pose does not hold are identity, and bone 0 too with `identity_root` (the
    // posture poses: bake_gestures.py). `missing`: how many of the 66 the pose does not hold.
    std::vector<anim::Sqt> pose(std::string_view name, bool identity_root = false, std::size_t* missing = nullptr) const {
        const auto& p = frames_->named_pose(name);
        std::vector<anim::Sqt> out(kBones);
        if (missing) *missing = 0;
        for (std::size_t b = 0; b < kBones; ++b) {
            const bool held = p.animated.empty() || p.animated[b];
            if (!held && missing) ++*missing;
            out[b] = (identity_root && b == 0) || !held ? anim::Sqt{} : anim::sqt_from_words(p.samples[b]);
        }
        return out;
    }

    // bake_cas_clip.py (CASC v2: hierarchy + bind + frames) for a waiting loop. `trajectory`: bone 0 keeps its authored track
    // (==== trick guide ==== the ViewScene clips move the skater through the scene: scene/trickguide/*.abin).
    CasAnimation clip(std::string_view clip_name, std::string_view bind_pose, bool trajectory = false) const {
        const auto& c = frames_->clip(clip_name);
        CasAnimation a;
        a.bones = static_cast<std::uint32_t>(kBones);
        a.frames = static_cast<std::uint32_t>(c.frames.size());
        a.fps = std::bit_cast<float>(c.fps_bits);
        for (std::size_t b = 0; b < kBones; ++b) {
            a.parents.push_back(frames_->parents[b]);
            a.names.push_back(anim::abin::to_ascii_upper(frames_->bone_names[b]));
        }
        a.bind = pose(bind_pose);
        a.samples.reserve(c.frames.size() * kBones);
        for (const auto& frame : c.frames)
            for (std::size_t b = 0; b < kBones; ++b)
                a.samples.push_back((b == 0 && !trajectory) || (!c.animated.empty() && !c.animated[b]) ? anim::Sqt{} : anim::sqt_from_words(frame[b]));
        return a;
    }

    const anim::AnimationFrames& frames() const { return *frames_; }

private:
    std::shared_ptr<const anim::abin::Bank> bank_;
    std::unique_ptr<anim::AnimationBanks> banks_;
    std::unique_ptr<anim::AnimationFrames> frames_;
};

} // namespace skate3::viewer::host
