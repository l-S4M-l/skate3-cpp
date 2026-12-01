#include "skate3/anim/animation_frames.hpp"
#include "skate3/anim/animation_banks.hpp"
#include "skate3/anim/vbr.hpp"
#include <bit>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <span>
#include <stdexcept>

// Port of skate-data animation_frames.rs (native path) and
// animation_frames/native.rs. Each clip is decoded once on first request;
// registration indexes every record without allocating any decoded frame.
namespace skate3::anim {
namespace {

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error(message); }

using Frames = std::vector<std::vector<SqtWords>>;

void validate_samples(const std::vector<SqtWords>& samples, std::size_t bones) {
    bool ok = samples.size() == bones;
    for (const SqtWords& sample : samples)
        for (const std::uint32_t word : sample) ok = ok && std::isfinite(std::bit_cast<float>(word));
    if (!ok) fail("Decoded stock frame is incomplete or nonfinite");
}

void require_supported(std::uint32_t codec_word) {
    switch (abin::codec_from_word(codec_word)) {
    case abin::Codec::vbr:
    case abin::Codec::raw: return;
    default: fail("Unsupported native animation codec Other(" + std::to_string(codec_word) + ")");
    }
}

} // namespace

// RECOVERED mapping: ANIM_CODEC::RawDiscretize::QuatDecompress 8258AD20 with its
// spherical helper 8258A858 (listing 8258AD34..AE84, 8258A88C..A8E8). The in-game
// RAW extractor Andale::Vector_ExtractPackedN 82D1E658 (FetchSys codec 0, GetSQTs
// 82D201F8) unpacks the same 11/10/11-bit fields with the same 2047 / 1023 scales.
//   r     = (bits 0..10)  x 1/2047            (822F9278 = 3A001002)
//   phi   = (bits 11..20) x pi/1023 - pi/2    (822F927C = 3B49422C, 822538BC), fmsubs
//   theta = (bits 21..31) x 2pi/2047 - pi     (822F9280 = 3B492900, 82060C44), fmsubs
//   s = {sin theta, cos theta, sin phi, cos phi} (permutes 822FBAC0 / 822FBAD0, vsldoi 8)
//   q = {(r cos theta) cos phi, (r sin theta) cos phi, r sin phi, sqrt(1 - r^2)}
// with w = 0 when 1 - r^2 == 0 (vsel 8258AE78).
// HOST arithmetic: std::sin / std::cos / std::sqrt stand in for XMVectorSin 824531C8,
// XMVectorCos 82473930 and vrsqrtefp with two Newton steps, and 82D1E658's vectorized
// variant (vrefp-refined reciprocals, inlined polynomials) is not ported; both can
// differ from TU3 in the last bits only.
std::array<float, 4> raw_quaternion(std::uint32_t packed) {
    const float r = static_cast<float>(packed & 0x7ffu) * std::bit_cast<float>(0x3A001002u);
    const float phi = std::fma(static_cast<float>((packed >> 11) & 0x3ffu), std::bit_cast<float>(0x3B49422Cu),
                               -std::bit_cast<float>(0x3FC90FDBu));
    const float theta = std::fma(static_cast<float>((packed >> 21) & 0x7ffu), std::bit_cast<float>(0x3B492900u),
                                 -std::bit_cast<float>(0x40490FDBu));
    const float s[4] = {std::sin(theta), std::cos(theta), std::sin(phi), std::cos(phi)};
    const float rest = -std::fma(r, r, -1.f); // fnmsubs 8258ADD8
    const float w = rest == 0.f ? 0.f : std::sqrt(rest);
    return {(s[1] * r) * s[3], (s[0] * r) * s[3], s[2] * r, w};
}

namespace {

class RawDecoder {
public:
    RawDecoder(std::span<const std::uint8_t> bytes, const abin::AnimationPart& part)
        : reader_(bytes), part_(part), channels_(part.channel_count) {
        const std::size_t h = part.compression_header.begin;
        reader_.take(h, 29);
        for (std::size_t i = 0; i < masks_.size(); ++i) masks_[i] = reader_.u32(h + i * 4);
        frame_size_ = reader_.u16(h + 24);
        compressed_translation_ = reader_.u8(h + 27) != 0;
        compressed_quaternion_ = reader_.u8(h + 28) != 0;
        // A part whose masks select no channel stores no frame bytes (SkaterPresentationDB's
        // trajectory and reparented-bone parts): every channel keeps the identity defaults.
        bool any = false;
        for (const auto mask : masks_) any = any || mask != 0;
        if (!frame_size_ && any) fail("RAW codec has zero frame size");
    }

    std::size_t channel_count() const { return channels_; }

    void decode_frame(std::size_t frame, std::span<SqtWords> out) const {
        if (out.size() != channels_) fail("RAW output channel count differs from codec");
        if (!frame_size_) {
            const std::uint32_t zero = std::bit_cast<std::uint32_t>(0.f), one = std::bit_cast<std::uint32_t>(1.f);
            for (auto& value : out) value = SqtWords{one, one, one, zero, zero, zero, one, zero, zero, zero};
            return;
        }
        if (frame > SIZE_MAX / frame_size_) fail("RAW frame offset overflow");
        const std::size_t delta = frame * frame_size_;
        if (delta > part_.compressed_data.size() || frame_size_ > part_.compressed_data.size() - delta)
            fail("RAW frame lies outside compressed data");
        std::size_t p = part_.compressed_data.begin + delta;
        const std::size_t end = p + frame_size_;
        const auto take = [&](std::size_t bytes) {
            if (bytes > end - p) fail("RAW frame is truncated");
            const std::size_t at = p;
            p += bytes;
            return at;
        };
        const std::uint32_t zero = std::bit_cast<std::uint32_t>(0.f);
        const std::uint32_t one = std::bit_cast<std::uint32_t>(1.f);
        // Per channel in hierarchy order: rotation then translation, each present when
        // its mask bit is set (masks words 2/3 rotation, 4/5 translation). INFERRED from
        // the stock RAW records: SkaterLeftHand POSES frame size 212 = 17 compressed
        // rotations + 12 translations, and only this interleaving yields finite,
        // bone-length translations in every RAW record of the hand banks.
        for (std::size_t channel = 0; channel < channels_; ++channel) {
            SqtWords value{one, one, one, zero, zero, zero, one, zero, zero, zero};
            // Scale (masks words 0/1): three f32, uncompressed, before the channel's rotation. Only the cutscene clips
            // of scene.big carry it (the face part of the marquee / CAC characters). RECOVERED from the frame sizes
            // (02_PassesBaton_Reda1 part 16: 684 = 8 x 12 + 18 x 16 + 25 x 12) and checked on those clips: with the
            // scale first every rotation that follows is a unit quaternion (skate3_clip_bank_list --decode).
            // Compressed translations stay refused: no clip the game plays here needs them.
            if (has(channel, 0)) {
                const std::size_t at = take(12);
                for (std::size_t i = 0; i < 3; ++i) value[i] = reader_.u32(at + i * 4);
            }
            if (has(channel, 2)) {
                if (compressed_quaternion_) {
                    const auto q = raw_quaternion(reader_.u32(take(4)));
                    for (std::size_t i = 0; i < 4; ++i) value[3 + i] = std::bit_cast<std::uint32_t>(q[i]);
                } else {
                    const std::size_t at = take(16);
                    for (std::size_t i = 0; i < 4; ++i) value[3 + i] = reader_.u32(at + i * 4);
                }
            }
            if (has(channel, 4)) {
                if (compressed_translation_) fail("RAW compressed translations are not recovered");
                const std::size_t at = take(12);
                for (std::size_t i = 0; i < 3; ++i) value[7 + i] = reader_.u32(at + i * 4);
            }
            out[channel] = value;
        }
    }

private:
    bool has(std::size_t channel, std::size_t kind) const {
        return (masks_[kind + (channel >> 5)] & (std::uint32_t{1} << (channel & 31))) != 0;
    }

    abin::Reader reader_;
    abin::AnimationPart part_;
    std::array<std::uint32_t, 6> masks_{};
    std::size_t channels_{}, frame_size_{};
    bool compressed_translation_{}, compressed_quaternion_{};
};

// Rust `f32 as usize` for a finite value >= 1 (saturating).
std::size_t saturating_size(float count) {
    if (count >= 18446744073709551616.f) return SIZE_MAX; // 2^64
    return static_cast<std::size_t>(count);
}

// Every part is checked (codec frame/channel counts, coverage) before any frame
// storage is allocated; the reference interleaves checks with decoding, so only
// the reported error can differ, and only for data that is malformed twice.
// coverage prefix (living-world banks, e.g. PedestrianSkeletonPres): the parts decode positionally onto the
// first hierarchy parts and the remaining bones are left unanimated (`animated` false, zero words); the
// pedestrian clips carry 6 of the hierarchy's 10 parts (no fingers / face / twist). full: every part, as before.
Frames decode_parts(const abin::Bank& bank, const std::vector<abin::PartEntry>& parts, std::size_t count,
                    abin::Codec codec, PartCoverage coverage = PartCoverage::full, std::vector<bool>* animated = nullptr) {
    const abin::Hierarchy* hierarchy = bank.hierarchy();
    if (!hierarchy) fail("Missing stock hierarchy");
    const std::size_t bones = hierarchy->bone_count;
    if (coverage == PartCoverage::full ? parts.size() != hierarchy->parts.size() : parts.size() > hierarchy->parts.size())
        fail("Animation part count differs from hierarchy");
    struct Pending {
        std::optional<VbrDecoder> vbr;
        std::optional<RawDecoder> raw;
        std::size_t start, end;
    };
    std::vector<Pending> pending;
    std::vector<bool> assigned(bones, false);
    const bool leading = coverage == PartCoverage::leading;
    // Which hierarchy part a clip part is for. Positional, except for a clip with fewer parts than the hierarchy whose
    // count is the number of hierarchy parts with flag bit 0 set: then clip part k is the k-th flagged part. RECOVERED from
    // the cutscene character clips of scene.big (17 parts; their hierarchy has 18, HELPERBONES with flags 0: the twist
    // helpers are procedural); the stock banks have every flag set or fewer flagged parts than this rule needs.
    std::vector<std::size_t> layout_of(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i) layout_of[i] = i;
    if (coverage != PartCoverage::full && parts.size() < hierarchy->parts.size()) {
        std::vector<std::size_t> flagged;
        for (std::size_t i = 0; i < hierarchy->parts.size(); ++i)
            if (hierarchy->parts[i].flags & 1u) flagged.push_back(i);
        if (flagged.size() == parts.size()) layout_of = flagged;
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const abin::HierarchyPart& layout = hierarchy->parts[layout_of[i]];
        const auto& part = parts[i].part;
        if (!part && leading) break;
        if (!part) fail("Required stock animation part is absent");
        Pending item;
        if (codec == abin::Codec::vbr) {
            item.vbr.emplace(bank.bytes(), part->offset, part->compression_header_relative,
                             part->compressed_data_relative);
            if (item.vbr->frame_count() != count || item.vbr->channel_count() != layout.bone_count) {
                if (leading) break;
                fail(layout.name + ": codec frame/channel count disagrees with bank header");
            }
        } else {
            item.raw.emplace(bank.bytes(), *part);
            if (item.raw->channel_count() != layout.bone_count) {
                if (leading) break;
                fail(layout.name + ": RAW channel count disagrees with bank hierarchy");
            }
        }
        if (layout.sqt_offset < 0) fail("Negative animation part offset");
        const std::size_t start = static_cast<std::size_t>(layout.sqt_offset);
        const std::size_t end = start + layout.bone_count;
        bool overlap = end > bones;
        for (std::size_t b = start; !overlap && b < end; ++b) overlap = assigned[b];
        if (overlap) fail("Overlapping animation parts");
        for (std::size_t b = start; b < end; ++b) assigned[b] = true;
        item.start = start;
        item.end = end;
        pending.push_back(std::move(item));
    }
    if (coverage == PartCoverage::full)
        for (const bool b : assigned)
            if (!b) fail("Incomplete animation hierarchy channels");
    if (animated) *animated = assigned;
    Frames frames(count, std::vector<SqtWords>(bones, SqtWords{}));
    for (Pending& p : pending)
        for (std::size_t index = 0; index < count; ++index)
            if (p.vbr) p.vbr->decode_frame(index, std::span<SqtWords>(frames[index]).subspan(p.start, p.end - p.start));
            else p.raw->decode_frame(index, std::span<SqtWords>(frames[index]).subspan(p.start, p.end - p.start));
    for (const auto& frame : frames) {
        if (coverage == PartCoverage::full) { validate_samples(frame, bones); continue; }
        std::vector<SqtWords> covered;
        for (std::size_t b = 0; b < bones; ++b) if (assigned[b]) covered.push_back(frame[b]);
        validate_samples(covered, covered.size());
    }
    return frames;
}

ClipFrames decode_clip(const abin::Bank& bank, std::size_t offset, PartCoverage coverage = PartCoverage::full) {
    const abin::Record* record = bank.record_at(offset);
    if (!record) fail("Missing clip source record");
    const auto* clip = std::get_if<abin::Clip>(&record->data);
    if (!clip) fail("Source record is not a clip");
    require_supported(record->header.codec_word);
    const std::string& name = record->header.name;
    const float count = std::bit_cast<float>(clip->frame_count_bits);
    if (!std::isfinite(count) || count < 1.f || count != std::trunc(count)) fail(name + ": invalid frame count");
    ClipFrames out;
    try {
        out.frames = decode_parts(bank, clip->parts, saturating_size(count), record->header.codec(), coverage,
                                  coverage == PartCoverage::full ? nullptr : &out.animated);
    } catch (const std::exception& e) {
        fail(name + ": " + e.what());
    }
    const abin::Hierarchy* hierarchy = bank.hierarchy();
    if (!hierarchy) fail("No bank hierarchy");
    out.channel_weights.assign(hierarchy->bone_count, std::bit_cast<std::uint32_t>(1.f));
    if (clip->channel_animation()) {
        const abin::Reader reader(bank.bytes());
        for (std::size_t i = 0; i < clip->parts.size() && i < hierarchy->parts.size(); ++i) {
            const abin::HierarchyPart& layout = hierarchy->parts[i];
            const auto& part = clip->parts[i].part;
            if (!part) fail("Channel animation part is absent");
            if (!part->channel_weights) fail("Channel animation weights are absent");
            for (std::size_t lane = 0; lane < layout.bone_count; ++lane) {
                const std::uint32_t word = reader.u32(part->channel_weights->begin + lane * 4);
                if (!std::isfinite(std::bit_cast<float>(word))) fail("Nonfinite channel weight");
                out.channel_weights[static_cast<std::size_t>(layout.sqt_offset) + lane] = word;
            }
        }
    }
    out.name = name;
    out.source_offset = offset;
    out.fps_bits = clip->fps_bits;
    for (std::size_t i = 0; i < 3; ++i) out.loop_translation_bits[i] = clip->loop_translation_words[i];
    out.loop_rotation_bits = clip->loop_rotation_words;
    out.channel_animation = clip->channel_animation();
    return out;
}

// Poses decode with every part (full), except under PartCoverage::leading (the CAS banks), whose poses decode like their clips.
ReferencePose decode_pose(const abin::Bank& bank, std::size_t offset, PartCoverage coverage = PartCoverage::full) {
    const abin::Record* record = bank.record_at(offset);
    if (!record) fail("Missing pose source record");
    const auto* pose = std::get_if<abin::Pose>(&record->data);
    if (!pose) fail("Source record is not a pose");
    require_supported(record->header.codec_word);
    Frames frames;
    std::vector<bool> animated;
    const bool leading = coverage == PartCoverage::leading;
    try {
        frames = decode_parts(bank, pose->parts, 1, record->header.codec(), leading ? coverage : PartCoverage::full, leading ? &animated : nullptr);
    } catch (const std::exception& e) {
        fail(record->header.name + ": " + e.what());
    }
    return {record->header.name, offset, std::move(frames.front()), std::move(animated)};
}

// Decode once (std::call_once); a failure is cached and rethrown like the
// reference's OnceLock<Result<..>>.
template <class T, class Decode>
const T& resolve(detail::LazyRecord<T>& entry, Decode&& decode) {
    std::call_once(entry.once, [&] {
        try {
            entry.value.emplace(decode());
        } catch (const std::exception& e) {
            entry.error = e.what();
        }
    });
    if (!entry.value) fail(entry.error);
    return *entry.value;
}

std::string hex(std::uint64_t value) {
    char text[32];
    std::snprintf(text, sizeof text, "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

} // namespace

AnimationFrames AnimationFrames::from_banks(const AnimationBanks& banks) {
    if (banks.banks.empty() || banks.identities.empty()) fail("Missing animation banks");
    const abin::Hierarchy* hierarchy = banks.banks[0]->hierarchy();
    if (!hierarchy) fail("Missing animation hierarchy");
    AnimationFrames out;
    out.source_sha256 = banks.identities[0];
    out.parents = hierarchy->parents;
    out.bone_names = hierarchy->bone_names;
    out.mirror_indices = hierarchy->mirrors;
    out.has_trajectory = hierarchy->has_trajectory;
    out.banks_ = banks.banks;
    for (std::size_t bank_index = 0; bank_index < banks.banks.size(); ++bank_index) {
        for (const abin::Record& record : banks.banks[bank_index]->records()) {
            const std::string& name = record.header.name;
            const std::size_t at = record.header.offset;
            if (std::holds_alternative<abin::Clip>(record.data)) {
                const auto it = out.clips_.find(name);
                if (it != out.clips_.end() && it->second->bank != bank_index)
                    fail("Ambiguous clip " + name + " in multiple animation banks");
                auto entry = std::make_unique<detail::LazyRecord<ClipFrames>>();
                entry->bank = bank_index;
                entry->offset = at;
                out.clips_[name] = std::move(entry); // later same-bank record wins
            } else if (std::holds_alternative<abin::Pose>(record.data)) {
                auto entry = std::make_unique<detail::LazyRecord<ReferencePose>>();
                entry->bank = bank_index;
                entry->offset = at;
                out.poses_[{bank_index, at}] = std::move(entry);
                out.pose_names_[{bank_index, name}] = at;
            }
        }
    }
    return out;
}

const ClipFrames& AnimationFrames::clip(std::string_view name) const {
    const auto it = clips_.find(abin::to_ascii_upper(name));
    if (it == clips_.end()) fail("Missing stock animation clip " + std::string(name));
    detail::LazyRecord<ClipFrames>& entry = *it->second;
    return resolve(entry, [&] { return decode_clip(*banks_[entry.bank], entry.offset, coverage_); });
}

ClipFrames AnimationFrames::decode(std::string_view name) const {
    const auto it = clips_.find(abin::to_ascii_upper(name));
    if (it == clips_.end()) fail("Missing stock animation clip " + std::string(name));
    return decode_clip(*banks_[it->second->bank], it->second->offset, coverage_);
}

const ReferencePose& AnimationFrames::reference_pose(std::uint64_t source_offset) const {
    return reference_pose_in(0, source_offset);
}

const ReferencePose& AnimationFrames::reference_pose_in(std::size_t bank, std::uint64_t source_offset) const {
    const auto it = poses_.find({bank, source_offset});
    if (it == poses_.end()) fail("Missing reference pose " + std::to_string(bank) + ":" + hex(source_offset));
    detail::LazyRecord<ReferencePose>& entry = *it->second;
    return resolve(entry, [&] { return decode_pose(*banks_[entry.bank], entry.offset, coverage_); });
}

const ReferencePose& AnimationFrames::named_pose(std::string_view name) const { return named_pose_in(0, name); }

const ReferencePose& AnimationFrames::named_pose_in(std::size_t bank, std::string_view name) const {
    const auto it = pose_names_.find({bank, abin::to_ascii_upper(name)});
    if (it == pose_names_.end())
        fail("Missing reference pose " + std::string(name) + " in bank " + std::to_string(bank));
    return reference_pose_in(bank, it->second);
}

std::vector<std::string_view> AnimationFrames::clip_names() const {
    std::vector<std::string_view> names;
    names.reserve(clips_.size());
    for (const auto& entry : clips_) names.push_back(entry.first);
    return names;
}

std::size_t AnimationFrames::clip_bank(std::string_view name) const {
    const auto it = clips_.find(abin::to_ascii_upper(name));
    if (it == clips_.end()) fail("Missing stock animation clip " + std::string(name));
    return it->second->bank;
}

} // namespace skate3::anim
