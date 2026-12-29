#pragma once
// ==== living world ==== Pedestrians, AI skaters and vehicles drawn as viewer extra actors
// (research/LIVING_WORLD.md; viewer ViewerOptions::extra_actor_models / set_extra_actor_poses).
//
// This file holds the animation side: a presentation bank (PedestrianSkeletonPres.abin: the
// pedestrian hierarchy, its RIG / SK83 T-poses and the 462 clips) sampled the way the stock pose
// evaluator samples clips (select_frames 82D20788 with blended keys, VBR block-boundary keys
// 82D1DE08, the channel weight in translation lane 3), composed with the detached trajectory root
// (828D3800 + 828D3B58), root motion through FetchSys' trajectory delta 82D178D8, and the binding of
// a skinned bundle's joints (RX2 names, inverse binds) to the bank's bones.
#include "skate3/anim/abin.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/anim/animation_banks.hpp"
#include "skate3/anim/animation_frames.hpp"
#include "skate3/anim/pose_math.hpp"
#include "skate3/anim/sqt.hpp"
#include "skate3/render/camera.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <array>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::living_world {
using render::Mat4;

// anim::Matrix rows (X, Y, Z, translation) -> the viewer's column-major Mat4 (same as main.cpp mat_of).
inline Mat4 to_mat4(const anim::Matrix& g) {
    Mat4 m{};
    for (unsigned c = 0; c < 4; ++c)
        for (unsigned r = 0; r < 3; ++r) m[c * 4 + r] = g[c][r];
    m[15] = 1.f;
    return m;
}
// General 3x3 (T-poses carry scale) plus translation, as main.cpp inverse_affine.
inline Mat4 inverse_affine(const Mat4& m) {
    const float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], k = m[10];
    const float A = e * k - f * h, B = -(d * k - f * g), C = d * h - e * g, det = a * A + b * B + c * C;
    if (!(std::abs(det) > 1e-12f)) throw std::runtime_error("living world: singular bind matrix");
    const float r = 1.f / det;
    Mat4 o{};
    o[0] = A * r; o[4] = -(b * k - c * h) * r; o[8] = (b * f - c * e) * r;
    o[1] = B * r; o[5] = (a * k - c * g) * r;  o[9] = -(a * f - c * d) * r;
    o[2] = C * r; o[6] = -(a * h - b * g) * r; o[10] = (a * e - b * d) * r;
    for (unsigned i = 0; i < 3; ++i) o[12 + i] = -(o[i] * m[12] + o[4 + i] * m[13] + o[8 + i] * m[14]);
    o[15] = 1.f;
    return o;
}
inline std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

// One presentation bank. Clip names are looked up case-insensitively (AnimationFrames).
class ClipBank {
public:
    // `rest_pose`: the bank Pose record that fills the bones a clip does not animate (the pedestrian clips carry
    // 6 of the hierarchy's 10 parts: no fingers / face / twist; anim::PartCoverage::prefix).
    ClipBank(const std::filesystem::path& path, std::string_view rest_pose) {
        auto bank = std::make_shared<anim::abin::Bank>(anim::abin::Bank::load(path));
        banks_ = std::make_unique<anim::AnimationBanks>(anim::AnimationBanks{{bank}, {path.filename().string()}});
        frames_ = std::make_unique<anim::AnimationFrames>(anim::AnimationFrames::from_banks(*banks_, anim::PartCoverage::prefix));
        rest_ = named_pose(rest_pose);
    }
    // The same from a cutscene actor's clip file inside scene.big. Such a file has one Pose record, that of the skater it was made with, which
    // need not be the actor's (07_StreetTranny_Ai61.abin holds AI_SKATER_05 for ai_skater_06).
    ClipBank(std::vector<std::uint8_t> bytes, std::string name) {
        auto bank = std::make_shared<anim::abin::Bank>(anim::abin::Bank::parse(std::move(bytes)));
        const auto& records = bank->records();
        const auto pose = std::find_if(records.begin(), records.end(), [](const auto& record) { return std::holds_alternative<anim::abin::Pose>(record.data); });
        if (pose == records.end()) throw std::runtime_error("no pose in " + name);
        pose_name_ = pose->header.name;
        banks_ = std::make_unique<anim::AnimationBanks>(anim::AnimationBanks{{bank}, {std::move(name)}});
        frames_ = std::make_unique<anim::AnimationFrames>(anim::AnimationFrames::from_banks(*banks_, anim::PartCoverage::prefix));
        rest_ = named_pose(pose_name_);
    }
    const std::string& pose_name() const { return pose_name_; } // (a cutscene's clip file)
    const std::vector<anim::Sqt>& rest_locals() const { return rest_; }
    const std::vector<std::string>& bone_names() const { return frames_->bone_names; }
    const std::vector<std::int32_t>& parents() const { return frames_->parents; }
    bool has_trajectory() const { return frames_->has_trajectory; }
    std::vector<std::string_view> clip_names() const { return frames_->clip_names(); }
    bool has_clip(std::string_view name) const {
        const auto names = frames_->clip_names();
        const auto key = lower(name);
        return std::any_of(names.begin(), names.end(), [&](std::string_view n) { return lower(n) == key; });
    }
    const anim::ClipFrames& clip(std::string_view name) const { return frames_->clip(name); }
    // A bank Pose record (e.g. the hierarchy's bind pose PEDESTRIAN_RIG_TPOSE, the vehicles' per-model rig poses).
    std::vector<anim::Sqt> named_pose(std::string_view name) const {
        const auto& pose = frames_->named_pose(name);
        std::vector<anim::Sqt> out(pose.samples.size());
        for (std::size_t b = 0; b < out.size(); ++b) out[b] = anim::sqt_from_words(pose.samples[b]);
        return out;
    }
    const std::vector<std::int32_t>& mirrors() const { return frames_->mirror_indices; }
    // The trajectory's sideways axis, found from a walk clip's root motion (forward is the other horizontal axis). It
    // picks the ACS Mirror trajectory mode (828CDAF8): 1 reflects the trajectory and its children across the trajectory's
    // YZ plane (sideways X), 2 reflects every bone across its local XY plane (sideways Z).
    void detect_lateral(std::string_view walk_clip) {
        const auto& c = clip(walk_clip);
        const auto r = root_motion(c, 0.f, duration(c), false);
        lateral_x_ = std::abs(r.translation[2]) > std::abs(r.translation[0]);
    }
    bool lateral_x() const { return lateral_x_; }
    void set_lateral_x(bool v) { lateral_x_ = v; } // skater riding clips face +Z, so left / right is X (ACS Mirror trajectory mode 1)
    static float fps(const anim::ClipFrames& c) { return std::bit_cast<float>(c.fps_bits); }
    static float duration(const anim::ClipFrames& c) {
        return c.frames.size() > 1 ? static_cast<float>(c.frames.size() - 1) / fps(c) : 0.f;
    }
    // How a clip closes when it loops. Most cycles end on a copy of their first frame. Others store one frame per step of the
    // cycle with nothing repeated: NPC_WNDR_WLK_N_0_CYC has 34 frames, its last pose is one step before its first (the left
    // toe 10.8 cm short, exactly the frame 0 -> 1 step), its branch windows run to 1.134 s = 34 / 30, and its loop transform
    // is the trajectory's first-to-last frame change (33 steps). Wrapped at (frames - 1) / fps such a cycle jumps one step
    // of pose with no root motion: the feet pop once a cycle (measured 2026-11-12: a 10 m/s toe on every wrap). HOST: an open
    // cycle plays over frames / fps, its last interval blending the last stored frame into the first while the trajectory
    // goes on by its last step (TU3's handling of that interval is not traced).
    struct Loop { bool open = false; anim::Sqt step{}; };
    const Loop& loop_of(const anim::ClipFrames& c) const {
        if (const auto it = loops_.find(&c); it != loops_.end()) return it->second;
        Loop info;
        const auto n = c.frames.size();
        if (n >= 4) {
            const auto g0 = globals(sample_key(c, 0)), g1 = globals(sample_key(c, 1)), gl = globals(sample_key(c, n - 1));
            float wrap = 0.f, step = 0.f;
            for (std::size_t b = 1; b < g0.size(); ++b) {
                wrap = std::max(wrap, std::hypot(gl[b][12] - g0[b][12], gl[b][13] - g0[b][13], gl[b][14] - g0[b][14]));
                step = std::max(step, std::hypot(g1[b][12] - g0[b][12], g1[b][13] - g0[b][13], g1[b][14] - g0[b][14]));
            }
            info.open = wrap > 0.01f && wrap > 0.5f * step;
            if (info.open && has_trajectory()) info.step = anim::trajectory_delta(anim::sqt_from_words(c.frames[n - 1][0]), anim::sqt_from_words(c.frames[n - 2][0]), nullptr);
        }
        return loops_.emplace(&c, info).first->second;
    }
    // How far apart two model-space poses' legs are (the feet, toes and shins: the sum of squared distances): which point
    // of a cycle, or which side of a clip, continues a pose best.
    float leg_distance(const std::vector<Mat4>& a, const std::vector<Mat4>& b) const {
        if (legs_.empty())
            for (const char* name : {"LEFTFOOT", "RIGHTFOOT", "LEFTTOEBASE", "RIGHTTOEBASE", "LEFTLEG", "RIGHTLEG"})
                for (std::size_t k = 0; k < bone_names().size(); ++k)
                    if (lower(bone_names()[k]) == lower(name)) legs_.push_back(k);
        float d = 0.f;
        for (const auto k : legs_)
            if (k < a.size() && k < b.size())
                for (unsigned c = 12; c < 15; ++c) d += (a[k][c] - b[k][c]) * (a[k][c] - b[k][c]);
        return d;
    }
    // The stored frame of `c` whose legs are nearest the pose `from` (seconds into the clip).
    float nearest_phase(const anim::ClipFrames& c, const std::vector<Mat4>& from) const {
        std::size_t best = 0;
        float best_d = std::numeric_limits<float>::max();
        for (std::size_t f = 0; f < c.frames.size(); ++f) {
            const float d = leg_distance(from, globals(sample_key(c, f)));
            if (d < best_d) { best_d = d; best = f; }
        }
        return static_cast<float>(best) / fps(c);
    }
    // The time a clip takes to come round when it loops (duration() for a clip that ends on its first frame).
    float period(const anim::ClipFrames& c) const { return loop_of(c).open ? static_cast<float>(c.frames.size()) / fps(c) : duration(c); }
    // Local SQTs at `seconds` into the clip (the caller wraps looping clips); `mirrored` swaps left and right; `looping`
    // lets `seconds` run past the last stored frame of an open cycle (loop_of), toward the first.
    std::vector<anim::Sqt> sample(const anim::ClipFrames& c, float seconds, bool mirrored = false, bool looping = false) const {
        if (c.frames.empty()) throw std::runtime_error("living world: clip without frames " + c.name);
        const auto selection = anim::select_frames(std::max(0.f, seconds), fps(c), c.frames.size(), true, 0.f);
        const std::size_t bones = c.frames[0].size();
        const float tail = looping && seconds > duration(c) && loop_of(c).open ? std::clamp((seconds - duration(c)) * fps(c), 0.f, 1.f) : -1.f;
        std::vector<anim::Sqt> pose(bones);
        for (std::size_t b = 0; b < bones; ++b) {
            if (!c.animated.empty() && !c.animated[b]) { pose[b] = b < rest_.size() ? rest_[b] : anim::Sqt{}; continue; }
            const auto first = anim::sqt_from_words(c.frames[selection.first][b]);
            const auto second = anim::sqt_from_words(c.frames[selection.second][b]);
            pose[b] = tail >= 0.f && b != 0 ? anim::blend_sample(anim::sqt_from_words(c.frames.back()[b]), anim::sqt_from_words(c.frames.front()[b]), tail)
                                            : anim::sample_key_vbr(first, second, selection);
            if (b < c.channel_weights.size()) pose[b].translation[3] = std::bit_cast<float>(c.channel_weights[b]);
            // The clips are deltas over the bind pose: the evaluator's Add command with the bind pose
            // (AddBindPose 82B98118; PoseEvaluator Kind::Add flag set: add(motion, bind, true)).
            if (b < rest_.size()) pose[b] = anim::add(pose[b], rest_[b], true);
        }
        if (mirrored) anim::mirror(pose, parents(), mirrors(), lateral_x_ ? 1u : 2u);
        return pose;
    }
    // One stored frame's local SQTs (the key itself, no blended or block-boundary key), the bind pose added like sample().
    std::vector<anim::Sqt> sample_key(const anim::ClipFrames& c, std::size_t frame) const {
        const std::size_t bones = c.frames.at(frame).size();
        std::vector<anim::Sqt> pose(bones);
        for (std::size_t b = 0; b < bones; ++b) {
            if (!c.animated.empty() && !c.animated[b]) { pose[b] = b < rest_.size() ? rest_[b] : anim::Sqt{}; continue; }
            pose[b] = anim::sqt_from_words(c.frames[frame][b]);
            if (b < c.channel_weights.size()) pose[b].translation[3] = std::bit_cast<float>(c.channel_weights[b]);
            if (b < rest_.size()) pose[b] = anim::add(pose[b], rest_[b], true);
        }
        return pose;
    }
    // Root motion from `from` to `to` seconds (FetchSys trajectory delta 82D178D8): the trajectory's change
    // expressed in the `from` trajectory frame; a wrap past the end of a looping clip adds the clip's
    // authored loop transform (BatchFetch 82D20A40 selects it when looped).
    anim::Sqt root_motion(const anim::ClipFrames& c, float from, float to, bool wrapped, bool mirrored = false) const {
        if (!has_trajectory() || c.frames.empty()) return {};
        const auto at = [&](float t) {
            const auto selection = anim::select_frames(std::max(0.f, t), fps(c), c.frames.size(), true, 0.f);
            return anim::sample_key_vbr(anim::sqt_from_words(c.frames[selection.first][0]),
                                        anim::sqt_from_words(c.frames[selection.second][0]), selection);
        };
        anim::LoopTransform loop;
        for (unsigned k = 0; k < 4; ++k) loop.rotation[k] = std::bit_cast<float>(c.loop_rotation_bits[k]);
        for (unsigned k = 0; k < 3; ++k) loop.translation[k] = std::bit_cast<float>(c.loop_translation_bits[k]);
        auto delta = anim::trajectory_delta(at(to), at(from), wrapped ? &loop : nullptr);
        if (mirrored) { // reflected across the trajectory's forward / up plane
            const unsigned side = lateral_x_ ? 0u : 2u;
            delta.translation[side] = -delta.translation[side];
            for (unsigned k = 0; k < 3; ++k) if (k != side) delta.rotation[k] = -delta.rotation[k];
        }
        return delta;
    }
    // root_motion() as a placement change (world x this), for a clip played with `looping`: an open cycle's last
    // interval (loop_of) carries the trajectory on by its last step, and its wrap runs from the last stored frame.
    Mat4 root_matrix(const anim::ClipFrames& c, float from, float to, bool wrapped, bool mirrored, bool looping) const {
        Mat4 m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (!has_trajectory() || c.frames.empty()) return m;
        const bool open = looping && loop_of(c).open;
        if (!open) m = to_mat4(anim::sqt_to_matrix(root_motion(c, from, to, wrapped, false)));
        else {
            const float last = duration(c);
            const auto at = [&](float t) {
                const auto selection = anim::select_frames(std::max(0.f, t), fps(c), c.frames.size(), true, 0.f);
                return anim::sample_key_vbr(anim::sqt_from_words(c.frames[selection.first][0]), anim::sqt_from_words(c.frames[selection.second][0]), selection);
            };
            // one pass over the clip from a to b (a <= b): the stored frames, then the last step scaled over the closing interval
            const auto pass = [&](float a, float b) {
                Mat4 p{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                if (a < last) p = to_mat4(anim::sqt_to_matrix(anim::trajectory_delta(at(std::min(b, last)), at(a), nullptr)));
                if (b > last) {
                    const float f = (b - std::max(a, last)) * fps(c);
                    anim::Sqt part = anim::blend_sample(anim::Sqt{}, loop_of(c).step, std::clamp(f, 0.f, 1.f));
                    for (unsigned k = 0; k < 3; ++k) part.translation[k] = loop_of(c).step.translation[k] * f;
                    p = render::multiply(p, to_mat4(anim::sqt_to_matrix(part)));
                }
                return p;
            };
            if (!wrapped) m = pass(from, to);
            else {
                anim::LoopTransform loop;
                for (unsigned k = 0; k < 4; ++k) loop.rotation[k] = std::bit_cast<float>(c.loop_rotation_bits[k]);
                for (unsigned k = 0; k < 3; ++k) loop.translation[k] = std::bit_cast<float>(c.loop_translation_bits[k]);
                m = render::multiply(pass(from, period(c)), to_mat4(anim::sqt_to_matrix(anim::trajectory_delta(at(to), at(last), &loop))));
            }
        }
        if (mirrored) { // reflected across the trajectory's forward / up plane
            const unsigned side = lateral_x_ ? 0u : 2u;
            for (unsigned col = 0; col < 4; ++col)
                for (unsigned row = 0; row < 3; ++row)
                    if ((col == side) != (row == side)) m[col * 4 + row] = -m[col * 4 + row];
        }
        return m;
    }
    // Model-space matrices with the trajectory (bone 0 when the hierarchy has one) detached: the body
    // bones stay relative to the trajectory, which the caller places in the world (root motion).
    std::vector<Mat4> globals(const std::vector<anim::Sqt>& locals) const {
        std::vector<anim::Matrix> m(locals.size());
        for (std::size_t b = 0; b < locals.size(); ++b) m[b] = anim::sqt_to_matrix(locals[b]);
        if (has_trajectory() && !m.empty()) m[0] = anim::sqt_to_matrix(anim::Sqt{});
        anim::compose_hierarchy_in_place(parents(), -1, m);
        std::vector<Mat4> out(m.size());
        for (std::size_t b = 0; b < m.size(); ++b) out[b] = to_mat4(m[b]);
        return out;
    }

private:
    std::unique_ptr<anim::AnimationBanks> banks_;
    std::unique_ptr<anim::AnimationFrames> frames_;
    std::vector<anim::Sqt> rest_;
    std::string pose_name_;
    bool lateral_x_ = true;
    mutable std::unordered_map<const anim::ClipFrames*, Loop> loops_;
    mutable std::vector<std::size_t> legs_;
};

// A skinned bundle bound to a bank: each joint drives from the bank bone of the same name; joints
// without one ride rigidly on their nearest bound skin ancestor (as the player's face rig does).
// The bundle's inverse binds are in its model space; `alignment` carries the bank's rest pose
// (the given T-pose clip) into that space, fitted on one reference joint and checked on the rest.
struct Binding {
    std::vector<int> bone;            // per joint: bank bone, -1 none
    std::vector<int> rigid_ancestor;  // per unbound joint: bound skin ancestor, -1 none
    std::vector<bool> face_follow_head; // validated Reda face joints without matching OnBoard bones
    std::vector<bool> model_local;    // per joint: a root joint posed by its bank bone's local transform (needs the locals in palette)
    int face_head_joint = -1;
    std::vector<Mat4> inverse_bind;   // per joint (bundle)
    Mat4 alignment{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float alignment_error = 0.f;      // largest element difference over the bound joints
    std::size_t bound = 0;
    std::string rest;                 // the T-pose clip the alignment was fitted on

    static Binding make(const ClipBank& bank, const std::vector<std::string>& joint_names, const std::vector<std::int32_t>& joint_parents,
                        const std::vector<Mat4>& inverse_bind, std::string_view rest_clip, std::string_view reference_joint,
                        bool attach_unbound_face_to_head = false, const std::vector<std::string>* only = nullptr) {
        Binding b;
        b.inverse_bind = inverse_bind;
        b.bone.assign(joint_names.size(), -1);
        const auto& names = bank.bone_names();
        for (std::size_t j = 0; j < joint_names.size(); ++j) {
            const auto key = lower(joint_names[j]);
            // `only`: bind just these bank bones (another rig's bundle driven by this bank: its extra joints follow their bound ancestors).
            if (only && std::none_of(only->begin(), only->end(), [&](const std::string& n) { return lower(n) == key; })) continue;
            for (std::size_t k = 0; k < names.size(); ++k)
                if (lower(names[k]) == key) { b.bone[j] = static_cast<int>(k); ++b.bound; break; }
            // ==== career story ==== a skater-rig bundle on the pedestrian rig (`only` given): its prop joints Left_Prop / Right_Prop
            // (the `_prop` recipes' Accessory, Atiba's camera, is skinned to them) take the pedestrian rig's hand-prop bones
            // LEFTHANDPROP / RIGHTHANDPROP, the only prop bones that rig has (INFERRED pairing; research/CHALLENGE_SIGNUP_CHARACTERS.md 4).
            if (only && b.bone[j] < 0) {
                const char* alias = key == "left_prop" ? "lefthandprop" : key == "right_prop" ? "righthandprop" : nullptr;
                if (alias)
                    for (std::size_t k = 0; k < names.size(); ++k)
                        if (lower(names[k]) == alias) {
                            b.bone[j] = static_cast<int>(k); ++b.bound;
                            // The idle clips carry the hand-prop channel as a model-space placement (PHOT_STAND_IDLE: RIGHTHANDPROP local
                            // translation (-0.04, 1.06, 0.24), at the hands; the rest pose's is hand-relative, 7.5 cm along the hand), and the
                            // skater rig's prop joints are roots: a root joint takes the bone's local transform as its own (retargeting by
                            // name onto that hierarchy, INFERRED). Through the bank's hand parent it landed about 1 m beside the body.
                            if (joint_parents.size() == joint_names.size() && joint_parents[j] < 0) {
                                if (b.model_local.empty()) b.model_local.assign(joint_names.size(), false);
                                b.model_local[j] = true;
                            }
                            break;
                        }
            }
        }
        b.rigid_ancestor.assign(joint_names.size(), -1);
        for (std::size_t j = 0; j < joint_names.size() && joint_parents.size() == joint_names.size(); ++j) {
            if (b.bone[j] >= 0) continue;
            std::int32_t p = joint_parents[j];
            for (std::size_t hop = 0; p >= 0 && hop < joint_names.size() && b.bone[static_cast<std::size_t>(p)] < 0; ++hop)
                p = joint_parents[static_cast<std::size_t>(p)];
            if (p >= 0 && b.bone[static_cast<std::size_t>(p)] >= 0) b.rigid_ancestor[j] = p;
        }
        // Reda's retail S3SKTR06 has an independently rooted face rig: Head is animated by OnBoard bone 8,
        // while its facial joints have no matching OnBoard bones and therefore otherwise stay at `base`.
        // Bind those unanimated face joints rigidly to the animated Head palette. This is a presentation fix,
        // not recovered FACE-stream pose evaluation; keep it opt-in for the validated Reda leader only.
        if (attach_unbound_face_to_head && joint_parents.size() == joint_names.size()) {
            std::size_t head = joint_names.size();
            for (std::size_t j = 0; j < joint_names.size(); ++j)
                if (lower(joint_names[j]) == "head" && b.bone[j] >= 0) { head = j; break; }
            if (head < joint_names.size()) {
                const auto is_face_joint = [](std::string_view raw) {
                    const auto n = lower(raw);
                    for (const auto token : {"face", "jaw", "chin", "tongue", "lip", "mouth", "cheek", "eye", "brow", "nose", "teeth"})
                        if (n.find(token) != std::string::npos) return true;
                    return false;
                };
                std::vector<bool> face(joint_names.size());
                for (std::size_t j = 0; j < joint_names.size(); ++j) face[j] = is_face_joint(joint_names[j]);
                // Include descendants of facial roots even when their names are generic (e.g. an offset bone).
                for (std::size_t pass = 0; pass < joint_names.size(); ++pass) {
                    bool changed = false;
                    for (std::size_t j = 0; j < joint_names.size(); ++j) {
                        const auto p = joint_parents[j];
                        if (!face[j] && p >= 0 && static_cast<std::size_t>(p) < face.size() && face[static_cast<std::size_t>(p)]) {
                            face[j] = true;
                            changed = true;
                        }
                    }
                    if (!changed) break;
                }
                // Facial joints whose names / parents do not mark them as face (separately rooted lids, irises, lashes, ears, hair cards):
                // by the bind position. An unbound joint that sits in the head region (above the Head joint's origin, within 0.45 m) rides the
                // head; without this, those joints followed a root ancestor and trailed behind the head as soon as the graph pitched it
                // (PROVISIONAL geometry rule; fingers sit far from the head, shoulder / upper-leg helpers sit below it).
                if (inverse_bind.size() == joint_names.size()) {
                    const Mat4 head_bind = inverse_affine(inverse_bind[head]);
                    for (std::size_t j = 0; j < joint_names.size(); ++j) {
                        if (face[j] || b.bone[j] >= 0) continue;
                        const Mat4 jb = inverse_affine(inverse_bind[j]);
                        const float dx = jb[12] - head_bind[12], dy = jb[13] - head_bind[13], dz = jb[14] - head_bind[14];
                        if (dy >= -0.03f && std::sqrt(dx * dx + dy * dy + dz * dz) < 0.45f) face[j] = true;
                    }
                }
                for (std::size_t j = 0; j < joint_names.size(); ++j)
                    if (face[j] && b.bone[j] < 0) {
                        if (b.face_follow_head.empty()) b.face_follow_head.assign(joint_names.size(), false);
                        b.face_follow_head[j] = true;
                    }
                if (!b.face_follow_head.empty()) {
                    b.face_head_joint = static_cast<int>(head);
                }
            }
        }
        if (inverse_bind.size() != joint_names.size()) return b; // no binds: identity alignment, palette unusable
        // `rest_clip` may list several rest poses separated by '|': the first that decodes on this hierarchy, as
        // a bank Pose record of that name, else as the first frame of a clip of that name.
        std::vector<Mat4> rest;
        std::string errors;
        for (std::size_t start = 0; start <= rest_clip.size() && rest.empty();) {
            const auto bar = rest_clip.find('|', start);
            const auto name = rest_clip.substr(start, bar == std::string_view::npos ? std::string_view::npos : bar - start);
            try { rest = bank.globals(bank.named_pose(name)); b.rest = "pose " + std::string(name); }
            catch (const std::exception& e) {
                errors += "pose " + std::string(name) + ": " + e.what() + "; ";
                try { rest = bank.globals(bank.sample(bank.clip(name), 0.f)); b.rest = "clip " + std::string(name); }
                catch (const std::exception& e2) { errors += "clip " + std::string(name) + ": " + e2.what() + "; "; }
            }
            if (bar == std::string_view::npos) break;
            start = bar + 1;
        }
        if (rest.empty()) throw std::runtime_error("living world: no rest pose decodes (" + errors + ")");
        std::size_t reference = joint_names.size();
        for (std::size_t j = 0; j < joint_names.size(); ++j)
            if (lower(joint_names[j]) == lower(reference_joint) && b.bone[j] >= 0) reference = j;
        if (reference == joint_names.size()) throw std::runtime_error("living world: reference joint not bound");
        const Mat4 bind = inverse_affine(inverse_bind[reference]);
        b.alignment = render::multiply(bind, inverse_affine(rest[static_cast<std::size_t>(b.bone[reference])]));
        for (std::size_t j = 0; j < joint_names.size(); ++j) {
            if (b.bone[j] < 0) continue;
            const auto predicted = render::multiply(b.alignment, rest[static_cast<std::size_t>(b.bone[j])]);
            const auto actual = inverse_affine(inverse_bind[j]);
            for (unsigned k = 0; k < 16; ++k) b.alignment_error = std::max(b.alignment_error, std::abs(predicted[k] - actual[k]));
        }
        return b;
    }
    // Skin palette: world placement x alignment x the bone's model-space matrix x the joint's inverse bind.
    std::vector<Mat4> palette(const Mat4& world, const std::vector<Mat4>& globals, const std::vector<anim::Sqt>* locals = nullptr) const {
        std::vector<Mat4> joints(bone.size());
        const Mat4 base = render::multiply(world, alignment);
        for (std::size_t j = 0; j < bone.size(); ++j)
            if (bone[j] >= 0 && static_cast<std::size_t>(bone[j]) < globals.size()) {
                const auto k = static_cast<std::size_t>(bone[j]);
                const Mat4 g = locals && j < model_local.size() && model_local[j] && k < locals->size() ? to_mat4(anim::sqt_to_matrix((*locals)[k])) : globals[k];
                joints[j] = render::multiply(base, render::multiply(g, inverse_bind[j]));
            }
        for (std::size_t j = 0; j < bone.size(); ++j)
            if (bone[j] < 0) {
                if (j < face_follow_head.size() && face_follow_head[j] && face_head_joint >= 0)
                    joints[j] = joints[static_cast<std::size_t>(face_head_joint)];
                else joints[j] = rigid_ancestor[j] >= 0 ? joints[static_cast<std::size_t>(rigid_ancestor[j])] : base;
            }
        return joints;
    }
};

// One pedestrian: a viewer extra actor playing a bank clip, moved by the clip's root motion.
struct Pedestrian {
    std::size_t instance = 0;     // viewer extra actor index
    Binding binding;
    Mat4 world{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // trajectory placement (y up)
    const anim::ClipFrames* clip = nullptr;
    float time = 0.f;
    bool loop = true, mirrored = false;
    float rate = 1.f; // clip playback rate (HOST: AI air clips are fitted to the line's air time)
    // A clip change blends over `blend_seconds` (TU3: a blend transition of its animation tree, PlayRemappedAnimation
    // transType blend). The clip being left keeps playing while it fades (pose and root motion are both blended), so a
    // walker eases into its stop instead of freezing mid-stride; a change during a blend fades from the pose shown at
    // that moment instead (`from`).
    struct Fading { const anim::ClipFrames* clip = nullptr; float time = 0.f; bool loop = true, mirrored = false; float rate = 1.f; };
    Fading fading;
    std::vector<anim::Sqt> from;
    float blend = 1.f, blend_rate = 0.f;
    // A channel animation layered over the base pose (TU3 Pedestrian::PlayChannelAnim 82E3A418 -> cPedAnimData::
    // TransitionChannelAnim): every bone the channel clip animates blends toward it by the layer's weight x the clip's
    // channel weight for that bone (the stock ChannelBlend, pose_math channel_blend_sample).
    struct Channel { const anim::ClipFrames* clip = nullptr; float time = 0.f, weight = 0.f, target = 0.f, rate = 0.f; };
    Channel channel;
    void play_channel(const ClipBank& bank, std::string_view name, float blend_in) {
        const auto* c = &bank.clip(name);
        if (channel.clip != c) { channel.clip = c; channel.time = 0.f; }
        channel.target = 1.f;
        channel.rate = blend_in > 0.f ? 1.f / blend_in : 1e6f;
    }
    void stop_channel(float blend_out) { channel.target = 0.f; channel.rate = blend_out > 0.f ? 1.f / blend_out : 1e6f; }
    bool base_mirror = false; // every clip of this actor is played mirrored (a REGULAR rider on the goofy-authored clip bank); the external graph pose is not affected
    // A pose supplied by another evaluator (the stock-graph NPC driver, npc_graph_skater.hpp) instead of the clip: set_external()
    // crossfades from the pose shown at that moment, play() returns to clip playback.
    bool external = false;
    std::vector<anim::Sqt> ext_pose;
    void set_external(const ClipBank& bank, const std::vector<anim::Sqt>& pose, float blend_seconds) {
        if (!external && clip && blend_seconds > 0.f) { from = base_locals(bank); fading.clip = nullptr; blend = 0.f; blend_rate = 1.f / blend_seconds; }
        ext_pose = pose;
        external = true;
    }

    // Start a clip; a looping clip wraps, a one-shot holds its last frame (finished()). `blend_seconds` crossfades from
    // what is playing.
    void play(const ClipBank& bank, std::string_view name, float start = 0.f, bool looping = true, bool mirror = false, float blend_seconds = 0.f) {
        const auto* next = &bank.clip(name);
        if (clip && blend_seconds > 0.f) {
            if (external || blend < 1.f) { from = base_locals(bank); fading.clip = nullptr; }
            else { fading = Fading{clip, time, loop, mirrored, rate}; from.clear(); }
            blend = 0.f;
            blend_rate = 1.f / blend_seconds;
        } else { blend = 1.f; fading.clip = nullptr; from.clear(); }
        external = false;
        clip = next;
        rate = 1.f;
        time = start;
        loop = looping;
        mirrored = mirror;
    }
    bool finished() const { return clip && !loop && time >= ClipBank::duration(*clip); }
    // Seconds left of a one-shot clip at its playback rate (0 when finished or looping).
    float remaining() const { return clip && !loop && rate > 0.f ? std::max(0.f, ClipBank::duration(*clip) - time) / rate : 0.f; }
    // Advance the clip by dt and carry the trajectory by its root motion (looping clips wrap).
    void advance(const ClipBank& bank, float dt) {
        if (!clip) return;
        blend = std::min(1.f, blend + dt * blend_rate);
        Mat4 delta = step(bank, *clip, time, loop, mirrored != base_mirror, rate, dt);
        if (blend < 1.f && fading.clip)
            delta = mix(step(bank, *fading.clip, fading.time, fading.loop, fading.mirrored != base_mirror, fading.rate, dt), delta, weight());
        if (blend >= 1.f) { fading.clip = nullptr; from.clear(); }
        world = render::multiply(world, delta);
        if (channel.clip) {
            channel.weight = channel.weight < channel.target ? std::min(channel.target, channel.weight + dt * channel.rate) : std::max(channel.target, channel.weight - dt * channel.rate);
            const float length = bank.period(*channel.clip);
            channel.time = length > 0.f ? std::fmod(channel.time + dt, length) : 0.f;
            if (channel.weight <= 0.f && channel.target <= 0.f) channel.clip = nullptr;
        }
    }
    std::vector<anim::Sqt> locals(const ClipBank& bank) const {
        auto pose = base_locals(bank);
        if (channel.clip && channel.weight > 0.f) {
            const auto& c = *channel.clip;
            const auto layer = bank.sample(c, channel.time, false, true);
            for (std::size_t b = 1; b < pose.size() && b < layer.size(); ++b) {
                if (!c.animated.empty() && !c.animated[b]) continue;
                const float w = b < c.channel_weights.size() ? std::clamp(channel.weight * std::bit_cast<float>(c.channel_weights[b]), 0.f, 1.f) : 0.f;
                if (w > 0.f) pose[b] = anim::blend_sample(pose[b], layer[b], w);
            }
        }
        return pose;
    }
    // The pose without the channel layer: the clip playing (or the external pose), blended from the clip (or the pose) being left.
    std::vector<anim::Sqt> base_locals(const ClipBank& bank) const {
        auto pose = external ? ext_pose : bank.sample(*clip, time, mirrored != base_mirror, loop);
        if (blend < 1.f) {
            const float w = weight();
            if (fading.clip) {
                const auto old = bank.sample(*fading.clip, fading.time, fading.mirrored != base_mirror, fading.loop);
                for (std::size_t b = 0; b < pose.size() && b < old.size(); ++b) pose[b] = anim::blend_sample(old[b], pose[b], w);
            } else if (from.size() == pose.size())
                for (std::size_t b = 0; b < pose.size(); ++b) pose[b] = anim::blend_sample(from[b], pose[b], w);
        }
        return pose;
    }
    float weight() const { return blend * blend * (3.f - 2.f * blend); }
    // One clip's step: its time moved on by dt (wrapping a looping clip, holding a one-shot at its end), its root motion returned.
    static Mat4 step(const ClipBank& bank, const anim::ClipFrames& c, float& time, bool looping, bool mirror, float rate, float dt) {
        const float length = looping ? bank.period(c) : ClipBank::duration(c);
        float to = time + dt * rate;
        bool wrapped = false;
        if (length > 0.f && to > length) {
            if (looping && c.frames.size() > 1) { to = std::fmod(to, length); wrapped = true; }
            else to = length;
        }
        const Mat4 m = bank.root_matrix(c, std::min(time, length), to, wrapped, mirror, looping);
        time = to;
        return m;
    }
    // Two root-motion steps blended (w toward b): the translation, and the rotation by its quaternion.
    static Mat4 mix(const Mat4& a, const Mat4& b, float w) {
        const auto quaternion = [](const Mat4& m) {
            std::array<float, 4> q{};
            const float trace = m[0] + m[5] + m[10];
            if (trace > 0.f) { const float s = std::sqrt(trace + 1.f) * 2.f; q = {(m[6] - m[9]) / s, (m[8] - m[2]) / s, (m[1] - m[4]) / s, 0.25f * s}; }
            else if (m[0] > m[5] && m[0] > m[10]) { const float s = std::sqrt(1.f + m[0] - m[5] - m[10]) * 2.f; q = {0.25f * s, (m[4] + m[1]) / s, (m[8] + m[2]) / s, (m[6] - m[9]) / s}; }
            else if (m[5] > m[10]) { const float s = std::sqrt(1.f + m[5] - m[0] - m[10]) * 2.f; q = {(m[4] + m[1]) / s, 0.25f * s, (m[9] + m[6]) / s, (m[8] - m[2]) / s}; }
            else { const float s = std::sqrt(1.f + m[10] - m[0] - m[5]) * 2.f; q = {(m[8] + m[2]) / s, (m[9] + m[6]) / s, 0.25f * s, (m[1] - m[4]) / s}; }
            return q;
        };
        const auto qa = quaternion(a), qb = quaternion(b);
        const float sign = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3] < 0.f ? -1.f : 1.f;
        anim::Sqt s;
        float len = 0.f;
        for (unsigned k = 0; k < 4; ++k) { s.rotation[k] = qa[k] + (sign * qb[k] - qa[k]) * w; len += s.rotation[k] * s.rotation[k]; }
        for (auto& v : s.rotation) v /= std::sqrt(std::max(len, 1e-12f));
        for (unsigned k = 0; k < 3; ++k) s.translation[k] = a[12 + k] + (b[12 + k] - a[12 + k]) * w;
        s.translation[3] = 1.f;
        return to_mat4(anim::sqt_to_matrix(s));
    }
    // Advance the clip time only (no root motion): an entity locked to its position (marquee.xml LockToCurrentPosition).
    void advance_in_place(float dt) {
        if (!clip) return;
        blend = std::min(1.f, blend + dt * blend_rate);
        if (blend >= 1.f) { fading.clip = nullptr; from.clear(); }
        const float length = ClipBank::duration(*clip);
        float to = time + dt * rate;
        if (length > 0.f && to > length) to = loop && clip->frames.size() > 1 ? std::fmod(to, length) : length;
        time = to;
    }
    std::vector<Mat4> palette(const ClipBank& bank) const {
        if (!clip) return {};
        const auto pose = locals(bank);
        return binding.palette(world, bank.globals(pose), &pose);
    }
    // An attached rigid prop (an AI skater's board): every body of the prop rides on one bank bone
    // (SKATEBOARD_ROOT), placed like the body (world x alignment x the bone's model-space matrix).
    struct Attachment { std::size_t instance = 0, slots = 0; int bone = -1; };
    std::optional<Attachment> attachment;
    std::vector<Mat4> attachment_palette(const ClipBank& bank) const {
        if (!clip || !attachment || attachment->bone < 0) return {};
        return attachment_palette(bank.globals(locals(bank)));
    }
    std::vector<Mat4> attachment_palette(const std::vector<Mat4>& globals) const {
        if (!clip || !attachment || attachment->bone < 0) return {};
        const Mat4 pose = render::multiply(render::multiply(world, binding.alignment), globals.at(static_cast<std::size_t>(attachment->bone)));
        return std::vector<Mat4>(attachment->slots, pose);
    }
    // The body and the attachment palettes from one pose sample.
    std::pair<std::vector<Mat4>, std::vector<Mat4>> palettes(const ClipBank& bank) const {
        if (!clip) return {};
        const auto globals = bank.globals(locals(bank));
        return {binding.palette(world, globals), attachment_palette(globals)};
    }
    // The same with the local pose edited first (the cheat codes' per-skater pose pass 0x8278E270).
    template <class Edit>
    std::pair<std::vector<Mat4>, std::vector<Mat4>> palettes(const ClipBank& bank, Edit&& edit) const {
        if (!clip) return {};
        auto pose = locals(bank);
        edit(pose);
        const auto globals = bank.globals(pose);
        return {binding.palette(world, globals), attachment_palette(globals)};
    }
};
inline int bone_index(const ClipBank& bank, std::string_view name) {
    const auto key = lower(name);
    for (std::size_t b = 0; b < bank.bone_names().size(); ++b)
        if (lower(bank.bone_names()[b]) == key) return static_cast<int>(b);
    return -1;
}

// AI skater lines: the district's recorded skater paths (record type 0x00EB0014, research/LIVING_WORLD.md "Data";
// packed by tools/livingworld/pack_aipaths.py). Nodes at 60 fps: position, velocity (m / frame), board and skater
// orientation (+Z forward, +Y up), frames since the previous node, events / flags / trick index.
struct AiPathNode {
    std::array<float, 3> position{}, velocity{};
    std::array<float, 4> board{}, skater{};
    std::uint16_t frames = 0;
    std::uint8_t event = 0, flags = 0;
    std::int16_t trick = -1;
    std::uint16_t width = 0;
    std::uint8_t trick_class = 0, trick_variant = 0; // S3AIPTH2: scorable trick class; bit7 nollie, grab kind (pack_aipaths.py)
};
struct AiPath {
    std::vector<AiPathNode> nodes;
    std::vector<float> time; // seconds at each node from the path start
    std::array<float, 3> aabb_min{}, aabb_max{};
    // The first stored copy of this recording. The Sim streams hold a path once per 100 m cell its polyline enters (University:
    // 1411 copies of 508 recordings); TU3 keys them by AIPathID (PathManager::AddPathToDatabase 824586E0: a hash_map of
    // AIPathID -> AIPathAlias holding up to 9 copies), so the copies are one path. The packed file carries no id: copies
    // are told by their node count and their first and last nodes (DERIVED).
    std::uint32_t alias = 0;
    // ==== career story ==== where a challenge's line leaves for another one: at its node `node` for node `to` of line `path`
    // (challenge_ai_lines.hpp; the district's packed files hold none).
    struct Branch { std::uint32_t node = 0, path = 0, to = 0; };
    std::vector<Branch> branches;
    float seconds() const { return time.empty() ? 0.f : time.back(); }
};
struct AiPaths {
    std::vector<AiPath> paths;
    std::size_t recordings = 0; // distinct recordings (AiPath::alias)
    bool first_copy(const AiPath& p) const { return &paths[p.alias] == &p; }
    static AiPaths load(const std::filesystem::path& file) {
        skate3::io::ifstream in(file, std::ios::binary);
        if (!in) throw std::runtime_error("living world: cannot open " + file.string());
        const auto u32 = [&] { std::uint32_t v{}; in.read(reinterpret_cast<char*>(&v), 4); return v; };
        const auto f32 = [&] { float v{}; in.read(reinterpret_cast<char*>(&v), 4); return v; };
        char magic[8]{};
        in.read(magic, 8);
        const std::string_view tag(magic, 8);
        if (tag != "S3AIPTH1" && tag != "S3AIPTH2") throw std::runtime_error("living world: bad AI path file " + file.string());
        const bool v2 = tag == "S3AIPTH2";
        AiPaths out;
        out.paths.resize(u32());
        for (auto& p : out.paths) {
            p.nodes.resize(u32());
            for (auto& v : p.aabb_min) v = f32();
            for (auto& v : p.aabb_max) v = f32();
            float t = 0.f;
            for (auto& n : p.nodes) {
                for (auto& v : n.position) v = f32();
                for (auto& v : n.velocity) v = f32();
                for (auto& v : n.board) v = f32();
                for (auto& v : n.skater) v = f32();
                in.read(reinterpret_cast<char*>(&n.frames), 2);
                in.read(reinterpret_cast<char*>(&n.event), 1);
                in.read(reinterpret_cast<char*>(&n.flags), 1);
                in.read(reinterpret_cast<char*>(&n.trick), 2);
                in.read(reinterpret_cast<char*>(&n.width), 2);
                if (v2) { in.read(reinterpret_cast<char*>(&n.trick_class), 1); in.read(reinterpret_cast<char*>(&n.trick_variant), 1); }
                t += static_cast<float>(n.frames) / 60.f;
                p.time.push_back(t);
            }
            if (!in) throw std::runtime_error("living world: truncated AI path file " + file.string());
        }
        for (std::uint32_t i = 0; i < out.paths.size(); ++i) {
            auto& p = out.paths[i];
            p.alias = i;
            if (p.nodes.empty()) continue;
            for (std::uint32_t j = 0; j < i; ++j) {
                const auto& q = out.paths[j];
                if (q.alias == j && q.nodes.size() == p.nodes.size() && q.nodes.front().position == p.nodes.front().position &&
                    q.nodes.back().position == p.nodes.back().position && q.nodes.back().frames == p.nodes.back().frames) { p.alias = j; break; }
            }
            if (p.alias == i) ++out.recordings;
        }
        return out;
    }
};
// A row of TU3's scorable table (332 rows at 0x820862A8; challenge_ai_lines.hpp load_scorables): the trick's name and class, the trick a
// double or triple flip grows out of (`up`) and the one whose flick starts it (`base`), each -1 for none.
struct Scorable { std::uint32_t category = 0, cls = 0; std::string name; int up = -1, base = -1; };
constexpr int kOllie = 128;
// The flick a recorded pop starts with and the trick it turns into (PathController::StartAerialTrick 8246A080): a double or triple flip is
// the plain flip's flick held on (GetRecordedAerialScorable 82469FA8: the upgrades recorded next, each within 120 frames of the one
// before), a late flip starts with the ollie's. nullopt: an unknown trick, or an upgrade itself, whose own StartTrick does nothing.
struct RecordedPop { int flick = -1, trick = -1; };
inline std::optional<RecordedPop> recorded_pop(const AiPath& path, std::size_t k, const std::unordered_map<int, Scorable>& scorables) {
    const auto own = scorables.find(path.nodes[k].trick);
    if (own == scorables.end()) return std::nullopt;
    RecordedPop pop{own->second.base < 0 ? own->first : own->second.base, own->first};
    if (pop.flick != pop.trick && pop.flick != kOllie) return std::nullopt;
    for (std::size_t j = k + 1, from = k; j < path.nodes.size() && (path.time[j] - path.time[from]) * 60.f < 120.f; ++j) {
        if (path.nodes[j].event != 1) continue;
        const auto next = scorables.find(path.nodes[j].trick);
        if (next == scorables.end() || next->second.up != pop.trick) break;
        pop.trick = next->first;
        from = j;
    }
    return pop;
}
// The node at or before `seconds`.
inline std::size_t node_at(const AiPath& path, float seconds) {
    std::size_t i = 0;
    while (i + 1 < path.nodes.size() && path.time[i + 1] <= seconds) ++i;
    return i;
}
// Path playback between the two nodes around `seconds`, RECOVERED (TU3 Node::SetInterpolated 82454DB0): on the cubic curve through both places
// along both velocities (GetCurveMatrix 82454020; a flight is stored as little more than its two ends), at that curve's speed (82454210), turned
// along the shortest arc (824548A0). HOST: the flags of the node before (TU3: of the nearer one).
struct AiPathSample {
    std::array<float, 3> position{}, velocity{}; // m, m/s
    std::array<float, 4> board{0, 0, 0, 1}, skater{0, 0, 0, 1};
    std::uint8_t flags = 0;
};
inline AiPathSample sample_path(const AiPath& path, float seconds) {
    AiPathSample s;
    if (path.nodes.empty()) return s;
    const std::size_t i = node_at(path, seconds);
    const auto& a = path.nodes[i];
    const auto& b = path.nodes[std::min(i + 1, path.nodes.size() - 1)];
    const float span = i + 1 < path.nodes.size() ? path.time[i + 1] - path.time[i] : 0.f;
    const float w = span > 0.f ? std::clamp((seconds - path.time[i]) / span, 0.f, 1.f) : 0.f, w2 = w * w, w3 = w2 * w;
    for (unsigned k = 0; k < 3; ++k) {
        const float way = b.position[k] - a.position[k], from = a.velocity[k] * 60.f * span, to = b.velocity[k] * 60.f * span;
        s.position[k] = a.position[k] + way * (3.f * w2 - 2.f * w3) + from * (w3 - 2.f * w2 + w) + to * (w3 - w2);
        s.velocity[k] = span > 0.f ? (way * 6.f * (w - w2) + from * (3.f * w2 - 4.f * w + 1.f) + to * (3.f * w2 - 2.f * w)) / span : a.velocity[k] * 60.f;
    }
    const auto turned = [w](const std::array<float, 4>& p, const std::array<float, 4>& q) {
        const float dot = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3], cosine = (std::min)(std::abs(dot), 1.f), angle = std::acos(cosine);
        const bool near_enough = cosine > 0.9961947f; // (5 degrees: evenly along the chord)
        const float from = near_enough ? 1.f - w : std::sin((1.f - w) * angle), to = std::copysign(near_enough ? w : std::sin(w * angle), dot);
        std::array<float, 4> r{};
        float len = 0.f;
        for (unsigned k = 0; k < 4; ++k) { r[k] = p[k] * from + q[k] * to; len += r[k] * r[k]; }
        len = len > 0.f ? 1.f / std::sqrt(len) : 0.f;
        for (auto& v : r) v *= len;
        return r;
    };
    s.board = turned(a.board, b.board);
    s.skater = turned(a.skater, b.skater);
    s.flags = a.flags;
    return s;
}
// A recorded hand plant (class 6; its changes of pose are events of their own): the second it leaves the lip, its highest point, its end, its
// side, and the trick whose pose it is on the way to at `seconds`. HOST: TU3's plant works its highest point out (HandPlantManager 82D63280); here
// it is the middle of the time the recorded deck spends within 0.25 m of its top. A pose is named once the graph has reached it: 6 ticks after the
// stick for a lean, 12 for one foot off the board, 14 for both.
struct RecordedPlant { float start = 0.f, top = 0.f, end = 0.f; bool front = false; std::string pose; };
inline RecordedPlant recorded_plant(const AiPath& path, std::size_t k, float seconds, const std::unordered_map<int, Scorable>& scorables) {
    const auto plants = [&](std::size_t i) { return path.nodes[i].event == 1 && path.nodes[i].trick_class == 6; };
    std::size_t first = k, last = k;
    for (std::size_t i = k; i-- > 0 && (path.nodes[i].event == 0 || plants(i));) if (plants(i)) first = i;
    while (last + 1 < path.nodes.size() && (last == k || path.nodes[last].event == 0 || plants(last))) ++last;
    RecordedPlant plant{path.time[first], 0.f, path.time[last]};
    for (std::size_t i = first; i < last; ++i) {
        const auto trick = scorables.find(path.nodes[i].trick);
        if (!plants(i) || trick == scorables.end()) continue;
        const std::string& name = trick->second.name;
        if (i == first) plant.front = name.starts_with("fs_");
        const float lead = i == first ? 0.f : name.ends_with("_nofoot") ? 14.f : name.find("_onefoot") != std::string::npos ? 12.f : plant.pose.find("foot") != std::string::npos ? 0.f : 6.f;
        if (i == first || (path.time[i] - seconds) * 60.f <= lead) plant.pose = name;
    }
    float high = -(std::numeric_limits<float>::max)(), from = -1.f, to = 0.f;
    for (float t = plant.start; t <= plant.end; t += 1.f / 60.f) high = (std::max)(high, sample_path(path, t).position[1]);
    for (float t = plant.start; t <= plant.end; t += 1.f / 60.f)
        if (sample_path(path, t).position[1] > high - 0.25f) { if (from < 0.f) from = t; to = t; }
    plant.top = (from + to) * 0.5f;
    return plant;
}
// Of an attitude and the same turned half round about its own up axis, the one that goes on from `last`. By the whole attitude: at the top of a
// vert air or over the lip the forward axis passes the upright, and its horizontal part changes sign by itself.
inline std::array<float, 4> going_on(const std::array<float, 4>& q, const std::array<float, 4>& last) {
    const std::array<float, 4> round{-q[2], q[3], q[0], -q[1]};
    float as_is = 0.f, turned = 0.f;
    for (std::size_t k = 0; k < 4; ++k) { as_is += q[k] * last[k]; turned += round[k] * last[k]; }
    return std::fabs(turned) > std::fabs(as_is) ? round : q;
}
// World matrix of a quaternion (x, y, z, w) at a position.
inline Mat4 pose_matrix(const std::array<float, 4>& q, const std::array<float, 3>& t) {
    anim::Sqt s;
    s.rotation = q;
    s.translation = {t[0], t[1], t[2], 1.f};
    return to_mat4(anim::sqt_to_matrix(s));
}
inline Mat4 yaw_matrix(float heading, float x, float y, float z) {
    const float c = std::cos(heading), s = std::sin(heading);
    return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, x, y, z, 1};
}

// The district census (world-painter layers livingworld_npc_census / livingworld_vehicle_census resolved through
// tLWCensusEntry -> group -> categories -> entities -> recipes; research/LIVING_WORLD.md "Data"; packed by
// tools/livingworld/pack_population.py). GetPointCensusInfo 826B8A28: the key under a point gives the count.
struct CensusKey {
    bool vehicle = false;
    std::string name;
    int count = 0;
    std::vector<std::array<float, 4>> rects; // min x, min z, max x, max z
    struct Category { float probability = 0.f; std::vector<std::string> recipes; };
    std::vector<Category> categories;
    bool contains(float x, float z) const {
        for (const auto& r : rects) if (x >= r[0] && x < r[2] && z >= r[1] && z < r[3]) return true;
        return false;
    }
};
// A model's presentation fields (livingworld_models, research/LIVING_WORLD.md "Colours and fade"; S3CENSUS2 `model` lines).
struct ModelLook {
    int category = 0; // eLivingWorldModelCategory (0 pedestrians, 3 vehicles)
    // tLWOpacityDistance {FullyOpaqueDistance, FullyTransparentDistance, Speed} at low and high speed.
    std::array<float, 3> opacity_low{}, opacity_high{};
    // i_colorize_red / i_colorize_blue candidates (Num_Colors1 / Num_Colors2).
    std::vector<std::array<float, 3>> red, blue;
    // The skater collision capsules {radius, length, mass} of the main body and of each arm (tLWCollisionCapsuleParams,
    // LWPedestrianModel::Create 82E26430; S3CENSUS3 `collision` lines, all zero without one).
    std::array<float, 3> collision_main{}, collision_arm{};
    // cLivingWorldPresEntity::Update 827C1188: the low-speed distances, or (when the high record's speed is above the low
    // one's) EvaluateOpacityDistance 827C1870's lerp by speed; opaque inside the opaque distance, transparent past the
    // transparent one, linear between (opaque when the transparent distance is not beyond the opaque one).
    float opacity(float distance, float speed_kmh) const {
        std::array<float, 2> d{opacity_low[0], opacity_low[1]};
        if (opacity_low[2] < opacity_high[2]) {
            const float t = std::clamp((speed_kmh - opacity_low[2]) / (opacity_high[2] - opacity_low[2]), 0.f, 1.f);
            for (unsigned k = 0; k < 2; ++k) d[k] = opacity_low[k] + (opacity_high[k] - opacity_low[k]) * t;
        }
        if (distance <= d[0] || d[1] - d[0] <= 0.f) return 1.f;
        return 1.f - std::clamp((distance - d[0]) / (d[1] - d[0]), 0.f, 1.f);
    }
};
struct Census {
    std::vector<CensusKey> keys;
    std::unordered_map<std::string, ModelLook> looks; // by recipe (S3CENSUS2 / 3; empty for S3CENSUS1 files)
    const ModelLook* look(const std::string& recipe) const {
        const auto it = looks.find(recipe);
        return it == looks.end() ? nullptr : &it->second;
    }
    static Census load(const std::filesystem::path& file) {
        skate3::io::ifstream in(file);
        std::string word;
        if (!(in >> word) || (word != "S3CENSUS1" && word != "S3CENSUS2" && word != "S3CENSUS3")) throw std::runtime_error("living world: bad census file " + file.string());
        Census out;
        while (in >> word) {
            if (word == "collision") {
                std::string recipe;
                std::array<float, 3> main{}, arm{};
                in >> recipe >> main[0] >> main[1] >> main[2] >> arm[0] >> arm[1] >> arm[2];
                const auto it = out.looks.find(recipe);
                if (!in || it == out.looks.end()) throw std::runtime_error("living world: bad collision line in census file " + file.string());
                it->second.collision_main = main;
                it->second.collision_arm = arm;
                continue;
            }
            if (word == "model") {
                std::string recipe;
                ModelLook look;
                in >> recipe >> look.category;
                for (auto* o : {&look.opacity_low, &look.opacity_high}) in >> (*o)[0] >> (*o)[1] >> (*o)[2];
                for (auto* list : {&look.red, &look.blue}) {
                    std::size_t n = 0;
                    in >> n;
                    list->resize(n);
                    for (auto& c : *list) in >> c[0] >> c[1] >> c[2];
                }
                if (!in) throw std::runtime_error("living world: truncated census file " + file.string());
                out.looks[recipe] = std::move(look);
                continue;
            }
            if (word != "key") throw std::runtime_error("living world: census syntax near " + word);
            CensusKey k;
            std::string kind;
            std::size_t rects = 0, categories = 0;
            in >> kind >> k.name >> k.count >> rects >> categories;
            k.vehicle = kind == "vehicle";
            for (std::size_t r = 0; r < rects; ++r) { std::array<float, 4> box{}; in >> word >> box[0] >> box[1] >> box[2] >> box[3]; k.rects.push_back(box); }
            for (std::size_t c = 0; c < categories; ++c) {
                CensusKey::Category cat;
                std::size_t n = 0;
                in >> word >> cat.probability >> n;
                cat.recipes.resize(n);
                for (auto& r : cat.recipes) in >> r;
                k.categories.push_back(std::move(cat));
            }
            if (!in) throw std::runtime_error("living world: truncated census file " + file.string());
            out.keys.push_back(std::move(k));
        }
        return out;
    }
    const CensusKey* at(bool vehicle, float x, float z) const {
        for (const auto& k : keys) if (k.vehicle == vehicle && k.contains(x, z)) return &k;
        return nullptr; // "default": no census, count 0
    }
    std::vector<std::string> recipes(bool vehicle) const { // every recipe of that layer, once
        std::vector<std::string> out;
        for (const auto& k : keys)
            if (k.vehicle == vehicle)
                for (const auto& c : k.categories)
                    for (const auto& r : c.recipes) if (std::find(out.begin(), out.end(), r) == out.end()) out.push_back(r);
        return out;
    }
};

// The RAIN road network (pegasus::tRAINData 0x00EB0013; research/LIVING_WORLD.md "Data"): roads made of cubic Hermite
// segments with 16-step cumulative arc-length tables, connected through their pins to roads or intersections.
struct RoadSegment {
    std::array<float, 3> p0{}, p1{}, t0{}, t1{};
    float length = 0.f;
    std::array<float, 16> arc{};
    // Hermite parameter at `distance` along the segment (the arc table at uniform parameter steps).
    float parameter(float distance) const {
        if (distance <= 0.f) return 0.f;
        for (std::size_t i = 0; i + 1 < arc.size(); ++i)
            if (distance <= arc[i + 1]) {
                const float span = arc[i + 1] - arc[i];
                return (static_cast<float>(i) + (span > 0.f ? (distance - arc[i]) / span : 0.f)) / static_cast<float>(arc.size() - 1);
            }
        return 1.f;
    }
    std::array<float, 3> point(float s) const {
        const float s2 = s * s, s3 = s2 * s;
        const float h00 = 2 * s3 - 3 * s2 + 1, h10 = s3 - 2 * s2 + s, h01 = -2 * s3 + 3 * s2, h11 = s3 - s2;
        return {h00 * p0[0] + h10 * t0[0] + h01 * p1[0] + h11 * t1[0], h00 * p0[1] + h10 * t0[1] + h01 * p1[1] + h11 * t1[1],
                h00 * p0[2] + h10 * t0[2] + h01 * p1[2] + h11 * t1[2]};
    }
    std::array<float, 3> tangent(float s) const {
        const float s2 = s * s;
        const float d00 = 6 * s2 - 6 * s, d10 = 3 * s2 - 4 * s + 1, d01 = -6 * s2 + 6 * s, d11 = 3 * s2 - 2 * s;
        return {d00 * p0[0] + d10 * t0[0] + d01 * p1[0] + d11 * t1[0], d00 * p0[1] + d10 * t0[1] + d01 * p1[1] + d11 * t1[1],
                d00 * p0[2] + d10 * t0[2] + d01 * p1[2] + d11 * t1[2]};
    }
};
struct Road {
    std::string id, pin_a, pin_b; // pin neighbours: a road or intersection id ("0000000000000000" none)
    float speed_limit = 0.f, lane_width = 0.f, length = 0.f;
    int lanes = 0;
    std::vector<RoadSegment> segments;
    // An intersection passage (S3RAIN2 `passage`, tRAINPassage): one curve from the end of road `pin_a` to the start of
    // road `out`, at the intersection's speed limit; `intersection` is its id. Not a spawn road.
    std::optional<std::size_t> out;
    std::string intersection;
    // Centre-line point and unit tangent (along pin a -> pin b) at `distance` from pin a.
    std::pair<std::array<float, 3>, std::array<float, 3>> at(float distance) const {
        float d = std::clamp(distance, 0.f, length);
        for (const auto& s : segments) {
            if (d <= s.length || &s == &segments.back()) {
                const float p = s.parameter(d);
                auto t = s.tangent(p);
                const float n = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
                if (n > 0.f) for (auto& v : t) v /= n;
                return {s.point(p), t};
            }
            d -= s.length;
        }
        return {};
    }
};
struct Roads {
    std::vector<Road> roads;
    static Roads load(const std::filesystem::path& file) {
        skate3::io::ifstream in(file);
        std::string word;
        std::size_t count = 0;
        if (!(in >> word >> count) || (word != "S3RAIN1" && word != "S3RAIN2")) throw std::runtime_error("living world: bad road file " + file.string());
        Roads out;
        out.roads.resize(count);
        const auto read_segment = [&](RoadSegment& s) {
            for (auto* v : {&s.p0, &s.p1, &s.t0, &s.t1}) in >> (*v)[0] >> (*v)[1] >> (*v)[2];
            in >> s.length;
            for (auto& a : s.arc) in >> a;
        };
        for (auto& r : out.roads) {
            std::size_t segments = 0;
            in >> word >> r.id >> r.pin_a >> r.pin_b >> r.speed_limit >> r.lanes >> r.lane_width >> segments;
            r.segments.resize(segments);
            for (auto& s : r.segments) {
                in >> word;
                read_segment(s);
                r.length += s.length;
            }
            if (!in) throw std::runtime_error("living world: truncated road file " + file.string());
        }
        const auto index = [&](const std::string& id) -> std::optional<std::size_t> {
            for (std::size_t i = 0; i < count; ++i) if (out.roads[i].id == id) return i;
            return std::nullopt;
        };
        while (in >> word) {
            if (word != "passage") throw std::runtime_error("living world: road file syntax near " + word);
            Road p;
            std::string to;
            p.segments.resize(1);
            in >> p.intersection >> p.pin_a >> to >> p.speed_limit;
            read_segment(p.segments[0]);
            if (!in) throw std::runtime_error("living world: truncated road file " + file.string());
            p.length = p.segments[0].length;
            p.lanes = 1;
            p.out = index(to);
            p.id = "passage:" + p.intersection + ":" + p.pin_a;
            p.pin_b = to;
            if (p.out && index(p.pin_a)) out.roads.push_back(std::move(p));
        }
        return out;
    }
    // Where a vehicle leaving `road` through its pin a (`end_b` false) or pin b goes next: (road index, enters at
    // pin b) for every road joined there directly or through the same intersection.
    std::vector<std::pair<std::size_t, bool>> exits(std::size_t road, bool end_b) const {
        std::vector<std::pair<std::size_t, bool>> out;
        if (roads[road].out) { // a passage continues onto its out road at that road's start
            if (end_b) out.push_back({*roads[road].out, false});
            return out;
        }
        const auto& via = end_b ? roads[road].pin_b : roads[road].pin_a;
        if (via.empty() || via == "0000000000000000") return out;
        // Into an intersection: its passages from this road (Vehicle::UpdateOnIntersectionTargetTransform drives them).
        for (std::size_t i = 0; i < roads.size(); ++i)
            if (roads[i].out && roads[i].intersection == via && roads[i].pin_a == roads[road].id) out.push_back({i, false});
        if (!out.empty()) return out;
        // A road directly: enter at its pin that points back. Only an intersection id joins every road pinned to it (a road
        // id there also matches the roads that start at the far end of that road: until 2026-10-31 vehicles took those and
        // jumped up to 127 m).
        for (std::size_t i = 0; i < roads.size(); ++i) {
            const auto& r = roads[i];
            if (r.id != via) continue;
            if (r.pin_a == roads[road].id) out.push_back({i, false});
            else if (r.pin_b == roads[road].id) out.push_back({i, true});
            return out;
        }
        for (std::size_t i = 0; i < roads.size(); ++i) { // through an intersection without passage data
            if (i == road || roads[i].out) continue;
            if (roads[i].pin_a == via) out.push_back({i, false});
            if (roads[i].pin_b == via) out.push_back({i, true});
        }
        return out;
    }
};

// One vehicle: a viewer extra actor with the VehiclesDB rig (tools/livingworld/convert_vehicles.py: Vehicle_Root,
// four or six *_wheel joints at the wheel centres, Chassis; +Z front, +X left, +Y up, tyres at y = 0). The body
// rides on `world`; each wheel turns about its axle (joint x) by the distance travelled over its radius (the
// bind centre height). Motion source (lanes, speeds) is the caller's.
struct Vehicle {
    std::size_t instance = 0;
    std::vector<Mat4> inverse_bind;
    std::vector<bool> wheel;
    std::vector<float> radius;
    Mat4 world{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float speed = 0.f, travelled = 0.f;
    float length = 4.5f; // body length: the wheelbase plus a HOST 0.9 m overhang each end (TU3 reads the vehicle box)
    // The model's bounds in vehicle space (+X left, +Y up, +Z front; the tyres on y = 0): the collision box.
    std::array<float, 3> box_min{-0.95f, 0.f, -2.25f}, box_max{0.95f, 1.45f, 2.25f};
    void set_bounds(const std::array<float, 6>& b) {
        if (!(b[3] - b[0] > 0.5f) || !(b[4] - b[1] > 0.5f) || !(b[5] - b[2] > 1.f)) return;
        box_min = {b[0], b[1], b[2]};
        box_max = {b[3], b[4], b[5]};
        length = b[5] - b[2]; // the vehicle box's length (TU3 UpdateFrontVehicleParams 82C41120 reads the model's dimensions)
    }

    void bind(const std::vector<std::string>& names, std::vector<Mat4> inverse) {
        inverse_bind = std::move(inverse);
        wheel.assign(names.size(), false);
        radius.assign(names.size(), 0.f);
        float front = -1e9f, back = 1e9f;
        for (std::size_t j = 0; j < names.size() && j < inverse_bind.size(); ++j) {
            if (lower(names[j]).find("_wheel") == std::string::npos) continue;
            wheel[j] = true;
            const auto centre = inverse_affine(inverse_bind[j]);
            radius[j] = centre[13];
            front = std::max(front, centre[14]);
            back = std::min(back, centre[14]);
        }
        if (front > back) length = front - back + 1.8f;
    }
    void advance(float dt) {
        const float step = speed * dt;
        for (unsigned k = 0; k < 3; ++k) world[12 + k] += world[8 + k] * step; // along the vehicle's +Z
        travelled += step;
    }
    std::vector<Mat4> palette() const {
        std::vector<Mat4> joints(inverse_bind.size(), world);
        for (std::size_t j = 0; j < joints.size(); ++j) {
            if (!wheel[j] || radius[j] <= 0.f) continue;
            const float a = travelled / radius[j], c = std::cos(a), s = std::sin(a);
            const Mat4 spin{1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1}; // about the axle (x), forward roll
            joints[j] = render::multiply(world, render::multiply(inverse_affine(inverse_bind[j]), render::multiply(spin, inverse_bind[j])));
        }
        return joints;
    }
};

} // namespace skate3::viewer::living_world
