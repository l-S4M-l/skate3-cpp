#pragma once
// Decoded stock samples, bank-backed and lazy. Port of the Rust reference
// skate-data animation_frames.rs + animation_frames/native.rs (the native,
// bank-backed path; the reference's legacy JSON sample loader is not ported).
// Playback/interpolation and reference composition are separate operations;
// this loader never repairs missing bone channels. Each clip/pose is decoded
// once on first request (thread-safe) and cached; registration only indexes.
#include "skate3/anim/abin.hpp"
#include "skate3/anim/sqt.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::anim {

struct AnimationBanks;

// How a clip's parts cover the hierarchy: full = every hierarchy part (the stock skater banks; anything else is
// an error); prefix = the clip's parts map positionally onto the first hierarchy parts and the remaining bones stay
// unanimated (living-world banks such as PedestrianSkeletonPres: 6 of 10 parts, no fingers / face / twist).
// leading = as prefix, but decoding stops at the first part that does not line up with its hierarchy part (absent, or another
// channel / frame count): the CAS banks' clips (cac_edit_<gender>, the gestures) leave out the hierarchy's 12-bone part 10, so
// only their leading parts (bones 0..69: body, board, fingers) map positionally; the bones after stay unanimated.
enum class PartCoverage { full, prefix, leading };

struct ClipFrames {
    std::string name;
    std::uint64_t source_offset{};
    std::uint32_t fps_bits{};
    std::array<std::uint32_t, 3> loop_translation_bits{};
    std::array<std::uint32_t, 4> loop_rotation_bits{};
    bool channel_animation{};
    // One f32 word per hierarchy bone; 1.0 unless the clip is channel animation.
    std::vector<std::uint32_t> channel_weights;
    // frames[frame][bone], bank hierarchy order.
    std::vector<std::vector<SqtWords>> frames;
    // PartCoverage::prefix only: per bone, whether the clip animates it (empty = every bone).
    std::vector<bool> animated;
    std::size_t frame_count() const { return frames.size(); }
};

struct ReferencePose {
    std::string name;
    std::uint64_t source_offset{};
    std::vector<SqtWords> samples; // one per hierarchy bone
    // PartCoverage::leading only: per bone, whether the pose holds it (empty = every bone).
    std::vector<bool> animated;
};

// SqtWords -> Sqt: use the shared sqt_from_words in skate3/anim/sqt.hpp.

// RAW ("RD") compressed rotation word -> quaternion {x, y, z, w}
// (RawDiscretize::QuatDecompress 8258AD20; see animation_frames.cpp).
std::array<float, 4> raw_quaternion(std::uint32_t packed);

namespace detail {
template <class T>
struct LazyRecord {
    std::size_t bank{}, offset{};
    std::once_flag once;
    std::optional<T> value;
    std::string error;
};
} // namespace detail

class AnimationFrames {
public:
    static AnimationFrames from_banks(const AnimationBanks& banks);
    static AnimationFrames from_banks(const AnimationBanks& banks, PartCoverage coverage) {
        auto out = from_banks(banks);
        out.coverage_ = coverage;
        return out;
    }

    // Lookups are ASCII case-insensitive. Missing names and decode failures
    // throw std::runtime_error (a failed decode is cached and rethrown).
    const ClipFrames& clip(std::string_view name) const;
    // HOST performance: decodes `name` afresh and hands the result over, leaving the cache alone (StockAnimation keeps its own
    // copy; caching here too held every clip twice). Throws as clip() does; clip() still caches a failure.
    ClipFrames decode(std::string_view name) const;
    // Explicit source-record lookup in bank 0, for auditing original bank data.
    const ReferencePose& reference_pose(std::uint64_t source_offset) const;
    const ReferencePose& reference_pose_in(std::size_t bank, std::uint64_t source_offset) const;
    // SetDBContent 82D1B45C assigns into the selected database's name map,
    // replacing earlier same-name records in that bank. named_pose uses bank 0.
    const ReferencePose& named_pose(std::string_view name) const;
    const ReferencePose& named_pose_in(std::size_t bank, std::string_view name) const;
    std::size_t clip_count() const { return clips_.size(); }
    // Sorted by name (byte order), like the reference BTreeMap.
    std::vector<std::string_view> clip_names() const;
    std::size_t clip_bank(std::string_view name) const;

    std::string source_sha256; // identity of bank 0 (OnBoard)
    std::vector<std::int32_t> parents;
    std::vector<std::string> bone_names;
    std::vector<std::int32_t> mirror_indices;
    bool has_trajectory{};

private:
    PartCoverage coverage_ = PartCoverage::full;
    std::vector<std::shared_ptr<const abin::Bank>> banks_;
    std::map<std::string, std::unique_ptr<detail::LazyRecord<ClipFrames>>, std::less<>> clips_;
    std::map<std::pair<std::size_t, std::uint64_t>, std::unique_ptr<detail::LazyRecord<ReferencePose>>> poses_;
    std::map<std::pair<std::size_t, std::string>, std::uint64_t> pose_names_;
};

} // namespace skate3::anim
