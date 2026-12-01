#pragma once
// Stock-bank bridge between the data and playback modules: authored tree
// construction (skate-game graph_host/motion_animation/tree_builder.rs) and a
// FrameSource over the lazily decoded bank frames (animation_pose.rs).
#include "skate3/anim/animation_banks.hpp"
#include "skate3/anim/animation_frames.hpp"
#include "skate3/anim/animation_metadata.hpp"
#include "skate3/anim/blend_pose.hpp"
#include "skate3/anim/playback.hpp"
#include "skate3/anim/pose_evaluator.hpp"
#include <filesystem>
#include <memory>
#include <mutex>
#include <thread>

namespace skate3::anim {

// Builds the authored tree for `name`. Selector 82D1B9B4..BAD8 resolves the
// first matching construction value at creation; a missing key/value selects
// its first authored child (authored data, not a host default). A top-level
// name held by no bank throws MissingAnimation (GetAnimTree null, VERIFIED).
PlaybackTree build_stock_tree(const AnimationMetadata& metadata, const std::string& name,
                              std::span<const std::pair<AttributeName, AttributeName>> construction);

// Both stock skater banks (OnBoard, OffBoard), their merged metadata and frames.
// Also the clips' authored blend-pose streams (Clip::EvalBlendPose 82D26010).
class StockAnimation : public FrameSource, public BlendPoseSource {
public:
    explicit StockAnimation(const std::filesystem::path& asset_root);
    // HOST performance (research/PERFORMANCE.md): one StockAnimation per asset root while any user holds it (the player's graph and
    // the AI skaters' GraphAssets loaded the same banks twice). Read-only to its users; clip() and the caches are thread-safe.
    static std::shared_ptr<const StockAnimation> shared(const std::filesystem::path& asset_root);
    const AnimationMetadata& metadata() const { return metadata_; }
    const AnimationFrames& frames() const { return *frames_; }
    TreeFactory tree_factory() const;

    const ClipSamples& clip(const std::string& name) const override;
    // HOST performance (research/PERFORMANCE.md): prepares every clip on a low-priority worker. A clip's first use decoded it
    // (VBR) and copied it on the frame it first played, up to ~3 ms; clip() stays usable meanwhile and returns the same samples.
    void start_warming() const;
    const std::vector<SqtWords>& named_pose(const std::string& name) const override;
    std::span<const std::int32_t> parents() const override { return frames_->parents; }
    std::span<const std::int32_t> mirror_indices() const override { return frames_->mirror_indices; }
    bool has_trajectory() const override { return frames_->has_trajectory; }
    const std::vector<BlendPoseTrack>& blend_pose_tracks(const std::string& clip) const override;

private:
    std::unique_ptr<AnimationBanks> banks_;
    std::unique_ptr<AnimationFrames> frames_;
    AnimationMetadata metadata_;
    mutable std::mutex mutex_;
    mutable std::map<std::string, ClipSamples, std::less<>> samples_;   // by upper-case clip name (the banks' lookup is case-blind)
    mutable std::map<std::string, const ClipSamples*, std::less<>> by_name_; // each name as asked -> its samples_ entry
    mutable std::map<std::string, std::vector<BlendPoseTrack>, std::less<>> tracks_;
    mutable bool warming_ = false;
    // start_warming's worker: declared last, so it is stopped and joined before anything it reads goes away.
    mutable std::jthread warmer_;
};

} // namespace skate3::anim
