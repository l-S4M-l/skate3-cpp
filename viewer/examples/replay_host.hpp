// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== replay editor ==== The recording and the take's presentation (research/REPLAY_EDITOR.md).
// TU3 DataSysMan (0x82726170) keeps 5400 frames, one per 60 Hz sim tick, of every presentation system; each rendered frame
// (GameModule::Render 0x826D7E20) the time controller gives a frame and a blend delta and every system restores frames
// N-1 / N blended by it (camera: CameraFrame::Lerp 0x828E0FD8, skater: UpdateSkater 0x8278D5A0 / joints 0x8278C9E8; quaternions
// nlerp above cos 5 degrees, slerp below; positions lerp; a hard-cut / teleport frame is not blended).
// HOST: the port records what its renderer is fed (board bodies, skater joint palette, gameplay camera, the hips), stamped
// with the presentation time, at most one sample per sim tick; particles are not recorded, the sound is by
// viewer/src/replay_sound.hpp. The living-world actors
// (pedestrians, traffic, AI skaters; TU3's LivingWorldPresentation records them too) are recorded as they are drawn: every
// shown extra actor's joint poses, packed (a quaternion of int16s, the translation and scale: ReplayActorPose), and the
// actor look slots (colours, fade), and the editor draws them back over the held world (record_actors / apply_actors).
#include "skate3/assets/replay_editor.hpp"
#include "skate3/assets/trick_guide.hpp"
#include "skate3/render/camera.hpp"
#include "skate3/render/snapshot.hpp"
#include "skate3/viewer/debug_viewer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace skate3::viewer::host {
namespace replay = assets::replay;

// ==== living world in replays ==== one shown extra actor of a sample: its joint poses, each a rotation (unit quaternion x
// 32767), the translation in millimetres from the actor's origin (its first pose's translation) and a scale per axis x 8192
// (the feet carry ~1 % of non-uniform scale), all 16-bit (20 bytes instead of a 64-byte matrix). An actor with a pose that is
// not a rotation x per-axis scale, or reaches past 32 m from its origin, keeps its matrices in `raw`.
struct ReplayActorPose {
    struct Joint { std::array<std::int16_t, 4> q{}; std::array<std::int16_t, 3> t{}; std::array<std::uint16_t, 3> s{8192, 8192, 8192}; };
    std::uint32_t instance = 0;
    std::array<float, 3> origin{};
    std::vector<Joint> joints;
    std::vector<render::Mat4> raw;
    std::size_t count() const { return raw.empty() ? joints.size() : raw.size(); }
};
struct ReplayActors {
    bool recorded = false;                   // the viewer had extra actors when this sample was taken
    std::vector<ReplayActorPose> shown;      // by instance, ascending
    std::vector<std::array<float, 12>> looks; // DebugViewer::extra_actor_looks
};

struct ReplaySample {
    double time = 0.0;  // presentation time (s): (tick - 1 + alpha) * step
    bool cut = false;   // reset / teleport this frame: not blended from the previous sample (wasTeleported)
    render::TransformSnapshot snapshot;
    std::vector<render::Mat4> joints;
    std::optional<render::FreeFlyCamera> camera;
    Vec3 hips{};
    ReplayActors actors;
};

namespace replay_math {
using Quat = std::array<float, 4>; // x y z w
inline Quat blend(Quat a, Quat b, float t) { // CameraFrame::Lerp 0x828E0FD8: shortest path, nlerp when dot > 0.9961947, else slerp
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (d < 0.f) { for (auto& v : b) v = -v; d = -d; }
    Quat out{};
    if (d > 0.9961947f) {
        for (int i = 0; i < 4; ++i) out[static_cast<std::size_t>(i)] = a[static_cast<std::size_t>(i)] + (b[static_cast<std::size_t>(i)] - a[static_cast<std::size_t>(i)]) * t;
    } else {
        const float angle = std::acos(std::min(1.f, d)), s = std::sin(angle);
        const float wa = std::sin((1.f - t) * angle) / s, wb = std::sin(t * angle) / s;
        for (int i = 0; i < 4; ++i) out[static_cast<std::size_t>(i)] = a[static_cast<std::size_t>(i)] * wa + b[static_cast<std::size_t>(i)] * wb;
    }
    const float n = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
    if (n > 0.f) for (auto& v : out) v /= n;
    return out;
}
// Rotation part of a column-major Mat4 (columns 0..2) -> quaternion, and back, with the column scale kept.
inline Quat quat_of(const render::Mat4& m, float scale) {
    const float r00 = m[0] / scale, r10 = m[1] / scale, r20 = m[2] / scale, r01 = m[4] / scale, r11 = m[5] / scale, r21 = m[6] / scale,
                r02 = m[8] / scale, r12 = m[9] / scale, r22 = m[10] / scale;
    Quat q{};
    const float tr = r00 + r11 + r22;
    if (tr > 0.f) { const float s = std::sqrt(tr + 1.f) * 2.f; q = {(r21 - r12) / s, (r02 - r20) / s, (r10 - r01) / s, 0.25f * s}; }
    else if (r00 > r11 && r00 > r22) { const float s = std::sqrt(1.f + r00 - r11 - r22) * 2.f; q = {0.25f * s, (r01 + r10) / s, (r02 + r20) / s, (r21 - r12) / s}; }
    else if (r11 > r22) { const float s = std::sqrt(1.f + r11 - r00 - r22) * 2.f; q = {(r01 + r10) / s, 0.25f * s, (r12 + r21) / s, (r02 - r20) / s}; }
    else { const float s = std::sqrt(1.f + r22 - r00 - r11) * 2.f; q = {(r02 + r20) / s, (r12 + r21) / s, 0.25f * s, (r10 - r01) / s}; }
    return q;
}
inline render::Mat4 joint_blend(const render::Mat4& a, const render::Mat4& b, float t) {
    const float sa = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), sb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    if (sa <= 1e-6f || sb <= 1e-6f) return t < 0.5f ? a : b;
    const Quat q = blend(quat_of(a, sa), quat_of(b, sb), t);
    const float s = sa + (sb - sa) * t;
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    render::Mat4 m = a;
    m[0] = (1 - 2 * (y * y + z * z)) * s; m[1] = (2 * (x * y + z * w)) * s; m[2] = (2 * (x * z - y * w)) * s;
    m[4] = (2 * (x * y - z * w)) * s; m[5] = (1 - 2 * (x * x + z * z)) * s; m[6] = (2 * (y * z + x * w)) * s;
    m[8] = (2 * (x * z + y * w)) * s; m[9] = (2 * (y * z - x * w)) * s; m[10] = (1 - 2 * (x * x + y * y)) * s;
    for (int k = 12; k < 15; ++k) m[static_cast<std::size_t>(k)] = a[static_cast<std::size_t>(k)] + (b[static_cast<std::size_t>(k)] - a[static_cast<std::size_t>(k)]) * t;
    return m;
}
// ==== living world in replays ==== a joint pose packed (ReplayActorPose::Joint: rotation, translation from `origin`, a scale per
// axis) and back; nullopt when its axes are not at right angles within 1 % (the crowd's skin matrices carry ~0.3 % of shear from
// their blends, which the packing drops), a scale is 0 or past 7.9, or the translation is more than 32 m from the origin.
inline std::optional<ReplayActorPose::Joint> pack_joint(const render::Mat4& m, const std::array<float, 3>& origin) {
    const float s[3]{std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]),
                     std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10])};
    for (const float v : s) if (!(v > 1e-6f && v <= 7.9f)) return std::nullopt;
    render::Mat4 r = m; // the rotation: each axis at unit length
    for (std::size_t c = 0; c < 3; ++c) for (std::size_t k = 0; k < 3; ++k) r[4 * c + k] /= s[c];
    const float d01 = r[0] * r[4] + r[1] * r[5] + r[2] * r[6], d02 = r[0] * r[8] + r[1] * r[9] + r[2] * r[10], d12 = r[4] * r[8] + r[5] * r[9] + r[6] * r[10];
    if (std::abs(d01) > 1e-2f || std::abs(d02) > 1e-2f || std::abs(d12) > 1e-2f) return std::nullopt;
    ReplayActorPose::Joint j;
    for (std::size_t k = 0; k < 3; ++k) {
        const float mm = (m[12 + k] - origin[k]) * 1000.f;
        if (!(std::abs(mm) <= 32767.f)) return std::nullopt;
        j.t[k] = static_cast<std::int16_t>(std::lround(mm));
        j.s[k] = static_cast<std::uint16_t>(std::lround(s[k] * 8192.f));
    }
    auto q = quat_of(r, 1.f);
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (q[3] < 0.f) for (auto& v : q) v = -v; // one sign per rotation (blends take the shorter way anyway)
    for (std::size_t k = 0; k < 4; ++k) j.q[k] = static_cast<std::int16_t>(std::lround(std::clamp(q[k] / n, -1.f, 1.f) * 32767.f));
    return j;
}
// A joint from its parts: unit quaternion (x y z w), scales per axis, translation.
inline render::Mat4 joint_matrix(const Quat& q, const std::array<float, 3>& s, const std::array<float, 3>& t) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {(1 - 2 * (y * y + z * z)) * s[0], (2 * (x * y + z * w)) * s[0], (2 * (x * z - y * w)) * s[0], 0.f,
            (2 * (x * y - z * w)) * s[1], (1 - 2 * (x * x + z * z)) * s[1], (2 * (y * z + x * w)) * s[1], 0.f,
            (2 * (x * z + y * w)) * s[2], (2 * (y * z - x * w)) * s[2], (1 - 2 * (x * x + y * y)) * s[2], 0.f,
            t[0], t[1], t[2], 1.f};
}
struct JointParts { Quat q{}; std::array<float, 3> s{}, t{}; };
inline JointParts joint_parts(const ReplayActorPose::Joint& j, const std::array<float, 3>& origin) {
    JointParts p;
    float n = 0.f;
    for (std::size_t k = 0; k < 4; ++k) { p.q[k] = j.q[k] / 32767.f; n += p.q[k] * p.q[k]; }
    n = std::sqrt(n);
    if (n > 0.f) for (auto& v : p.q) v /= n;
    for (std::size_t k = 0; k < 3; ++k) { p.s[k] = j.s[k] / 8192.f; p.t[k] = origin[k] + j.t[k] / 1000.f; }
    return p;
}
inline render::Mat4 unpack_joint(const ReplayActorPose::Joint& j, const std::array<float, 3>& origin) {
    const auto p = joint_parts(j, origin);
    return joint_matrix(p.q, p.s, p.t);
}
inline ReplayActorPose pack_actor(std::uint32_t instance, const std::vector<render::Mat4>& poses) {
    ReplayActorPose a;
    a.instance = instance;
    if (!poses.empty()) a.origin = {poses[0][12], poses[0][13], poses[0][14]};
    a.joints.reserve(poses.size());
    for (const auto& m : poses) {
        const auto j = pack_joint(m, a.origin);
        if (!j) { a.joints.clear(); a.raw = poses; break; }
        a.joints.push_back(*j);
    }
    return a;
}
inline std::vector<render::Mat4> unpack_actor(const ReplayActorPose& a) {
    if (!a.raw.empty()) return a.raw;
    std::vector<render::Mat4> out(a.joints.size());
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = unpack_joint(a.joints[i], a.origin);
    return out;
}
// Two samples of one actor at f between them: the rotations as blend() does, the scales and translations lerped (packed
// actors); matrices (raw ones) as joint_blend does.
inline std::vector<render::Mat4> blend_actor(const ReplayActorPose& a, const ReplayActorPose& b, float f) {
    std::vector<render::Mat4> out(b.count());
    if (a.raw.empty() && b.raw.empty()) {
        for (std::size_t i = 0; i < out.size(); ++i) {
            const auto pa = joint_parts(a.joints[i], a.origin), pb = joint_parts(b.joints[i], b.origin);
            std::array<float, 3> s{}, t{};
            for (std::size_t k = 0; k < 3; ++k) { s[k] = pa.s[k] + (pb.s[k] - pa.s[k]) * f; t[k] = pa.t[k] + (pb.t[k] - pa.t[k]) * f; }
            out[i] = joint_matrix(blend(pa.q, pb.q, f), s, t);
        }
        return out;
    }
    const auto ma = unpack_actor(a), mb = unpack_actor(b);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = joint_blend(ma[i], mb[i], f);
    return out;
}
inline replay::V3 ice(Vec3 v) { return replay::ice_from_skate(v.x, v.y, v.z); }
inline Vec3 skate(replay::V3 v) { const auto s = replay::skate_from_ice(v); return {s[0], s[1], s[2]}; }
inline Vec3 cross3(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 unit(Vec3 v) { const float n = std::sqrt(dot3(v, v)); return n > 0.f ? Vec3{v.x / n, v.y / n, v.z / n} : v; }
} // namespace replay_math

class ReplayRecorder {
public:
    static constexpr std::size_t kFrames = 5400; // DataSysMan numframes (0x82726170)
    static constexpr double kStep = 1.0 / 60.0;  // one recorded frame per sim tick
    static constexpr double kHold = 0.25; // longer than any frame's ticks (8 at most): the game ran on without being recorded

    // `time` is the game's presentation time, which restarts near 0 whenever the board is reset (a respawn, the wipeout
    // teleport, Go To Marker: DeckLab::reset clears its tick count). DataSysMan keeps recording across those (no
    // ResetSystem), so the recording keeps its own clock: a cut that would go back in time continues one step after the
    // last frame (offset_), and the frames stay in time order for sample()'s binary search and first() / seconds().
    // HOST: a clock that began again while nothing was recorded (a reset under a menu, whose cut nobody saw) and time the game ran on
    // unrecorded (the object dropper) are cuts too, one step long.
    void capture(double time, bool cut, const render::TransformSnapshot& snapshot, const std::vector<render::Mat4>& joints,
                 const std::optional<render::FreeFlyCamera>& camera, Vec3 hips, const DebugViewer* actors_from = nullptr) {
        capture_with(time, cut, snapshot, joints, camera, hips, [&] { return actors_from ? record_actors(*actors_from) : ReplayActors{}; });
    }
    // The same with the actors from `actors()`, called only when the frame is kept (at most once per sim tick).
    template <class Actors>
    void capture_with(double time, bool cut, const render::TransformSnapshot& snapshot, const std::vector<render::Mat4>& joints,
                      const std::optional<render::FreeFlyCamera>& camera, Vec3 hips, Actors&& actors) {
        time += offset_;
        if (!samples_.empty() && !cut && std::fabs(time - samples_.back().time) < kStep * 0.999) return;
        if (!samples_.empty() && (time <= samples_.back().time || time > samples_.back().time + kHold)) { // time ran backwards (a reset / reload) or on without a recording: a cut, on the recording's clock
            offset_ += samples_.back().time + kStep - time;
            time = samples_.back().time + kStep;
            cut = true;
        }
        samples_.push_back({time, cut, snapshot, joints, camera, hips, actors()});
        while (samples_.size() > kFrames) {
            if (wanted(samples_.front())) kept_.push_back(std::move(samples_.front()));
            samples_.pop_front();
        }
    }
    // The spans (first and last second) sample() can show although the recording has gone on past them: the frames a challenge's
    // highlights have pinned (PinnedFrameManager::RequestPin 0x82DBF900). The editor does not see what is only kept.
    void keep(std::vector<std::array<double, 2>> spans) {
        spans_ = std::move(spans);
        std::erase_if(kept_, [&](const ReplaySample& s) { return !wanted(s); });
    }
    // ==== living world in replays ==== the extra actors as the viewer draws them this frame (call after every system has posed
    // them): the shown ones (non-empty poses) packed, and the look slots.
    static ReplayActors record_actors(const DebugViewer& viewer) {
        ReplayActors out;
        const auto n = viewer.extra_actor_count();
        if (!n) return out;
        out.recorded = true;
        for (std::size_t i = 0; i < n; ++i) {
            const auto& poses = viewer.extra_actor_poses(i);
            if (!poses.empty()) out.shown.push_back(replay_math::pack_actor(static_cast<std::uint32_t>(i), poses));
        }
        out.looks = viewer.extra_actor_looks();
        return out;
    }
    // The recorded actors drawn instead of the held world's: shown ones posed, every other instance hidden, the looks restored.
    static void apply_actors(DebugViewer& viewer, const ReplayActors& actors) {
        if (!actors.recorded) return;
        const auto n = viewer.extra_actor_count();
        std::size_t k = 0;
        for (std::size_t i = 0; i < n; ++i) {
            while (k < actors.shown.size() && actors.shown[k].instance < i) ++k;
            if (k < actors.shown.size() && actors.shown[k].instance == i) viewer.set_extra_actor_poses(i, replay_math::unpack_actor(actors.shown[k]));
            else viewer.set_extra_actor_poses(i, {});
        }
        viewer.set_extra_actor_looks(actors.looks);
    }
    // Bytes the recorded actors take (the REPLAY_RECORDING trace).
    std::size_t actor_bytes() const {
        std::size_t b = 0;
        for (const auto& s : samples_)
            for (const auto& a : s.actors.shown) b += a.joints.size() * sizeof(ReplayActorPose::Joint) + a.raw.size() * sizeof(render::Mat4);
        return b;
    }
    void clear() { samples_.clear(); kept_.clear(); offset_ = 0.0; } // DataSysMan::ResetSystem 0x82726B68 (StateReplay leave 0x8271BE40)
    bool ordered() const { // every frame later than the one before (sample()'s binary search needs it)
        for (std::size_t i = 1; i < samples_.size(); ++i) if (!(samples_[i].time > samples_[i - 1].time)) return false;
        return true;
    }
    bool empty() const { return samples_.size() < 2; }
    double first() const { return samples_.empty() ? 0.0 : samples_.front().time; }
    double seconds() const { return samples_.size() < 2 ? 0.0 : samples_.back().time - samples_.front().time; }
    std::size_t size() const { return samples_.size(); }

    // The presentation at time t (first() .. first() + seconds(), or in a kept span), blended between the two recorded samples around it.
    ReplaySample sample(double t) const {
        using namespace replay_math;
        if (samples_.empty()) return {};
        const auto at = [&](std::size_t i) -> const ReplaySample& { return i < kept_.size() ? kept_[i] : samples_[i - kept_.size()]; };
        if (t <= at(0).time) return at(0);
        if (t >= samples_.back().time) return samples_.back();
        std::size_t low = 0, high = kept_.size() + samples_.size() - 1; // the sample before (or at) t, one after it
        while (high - low > 1) {
            const auto middle = (low + high) / 2;
            (at(middle).time > t ? high : low) = middle;
        }
        const ReplaySample& b = at(high);
        const ReplaySample& a = at(low);
        if (b.cut) return b; // hard cut: the newer frame unblended (CameraPresentation::DoSimRestore 0x827A0080, t = 1)
        const float f = static_cast<float>((t - a.time) / std::max(1e-9, b.time - a.time));
        ReplaySample out;
        out.time = t;
        out.snapshot = b.snapshot;
        if (a.snapshot.bodies.size() == b.snapshot.bodies.size())
            for (std::size_t i = 0; i < out.snapshot.bodies.size(); ++i) {
                const auto& pa = a.snapshot.bodies[i];
                auto& o = out.snapshot.bodies[i];
                if (o.flags & render::body_flags::teleported) continue;
                for (int k = 0; k < 3; ++k) o.position[k] = pa.position[k] + (o.position[k] - pa.position[k]) * f;
                const Quat q = blend({pa.rotation[0], pa.rotation[1], pa.rotation[2], pa.rotation[3]}, {o.rotation[0], o.rotation[1], o.rotation[2], o.rotation[3]}, f);
                for (int k = 0; k < 4; ++k) o.rotation[k] = q[static_cast<std::size_t>(k)];
            }
        out.joints = b.joints;
        if (a.joints.size() == b.joints.size())
            for (std::size_t i = 0; i < out.joints.size(); ++i) out.joints[i] = joint_blend(a.joints[i], b.joints[i], f);
        out.camera = b.camera;
        if (a.camera && b.camera) {
            auto& c = *out.camera;
            const auto& ca = *a.camera;
            c.position = {ca.position.x + (c.position.x - ca.position.x) * f, ca.position.y + (c.position.y - ca.position.y) * f, ca.position.z + (c.position.z - ca.position.z) * f};
            c.yaw = ca.yaw + std::remainder(c.yaw - ca.yaw, 6.28318531f) * f;
            c.pitch = ca.pitch + (c.pitch - ca.pitch) * f;
            c.roll = ca.roll + (c.roll - ca.roll) * f;
            c.fov_y = ca.fov_y + (c.fov_y - ca.fov_y) * f;
        }
        out.hips = {a.hips.x + (b.hips.x - a.hips.x) * f, a.hips.y + (b.hips.y - a.hips.y) * f, a.hips.z + (b.hips.z - a.hips.z) * f};
        // ==== living world in replays ==== the actors of the newer sample; one shown in both with the same joints is blended as
        // the skater's joints are (an actor appearing / leaving between the two takes the newer sample's state).
        out.actors = b.actors;
        std::size_t k = 0;
        for (auto& actor : out.actors.shown) {
            while (k < a.actors.shown.size() && a.actors.shown[k].instance < actor.instance) ++k;
            if (k >= a.actors.shown.size() || a.actors.shown[k].instance != actor.instance || a.actors.shown[k].count() != actor.count()) continue;
            actor.raw = blend_actor(a.actors.shown[k], actor, f);
            actor.joints.clear();
        }
        if (a.actors.looks.size() == b.actors.looks.size())
            for (std::size_t s = 0; s < out.actors.looks.size(); ++s) out.actors.looks[s][8] = a.actors.looks[s][8] + (b.actors.looks[s][8] - a.actors.looks[s][8]) * f; // opacity
        return out;
    }
    // GetAvatarPosition 0x82681870 at a take parameter: 1 the replay (game) camera, 2 three metres along its forward, 3 the hips.
    replay::Avatars avatars(const ReplaySample& s) const {
        using namespace replay_math;
        replay::Avatars a;
        a.hips = ice(s.hips);
        if (s.camera) {
            const Vec3 p = s.camera->position, f = s.camera->forward();
            a.replay_camera = ice(p);
            a.replay_lookat = ice({p.x + f.x * 3.f, p.y + f.y * 3.f, p.z + f.z * 3.f}); // (0, 0, 3) in the replay matrix (0x40400000)
        } else a.replay_camera = a.replay_lookat = a.hips;
        return a;
    }

private:
    bool wanted(const ReplaySample& s) const { // (a frame more on each side, to blend with)
        return std::any_of(spans_.begin(), spans_.end(), [&](const auto& span) { return s.time > span[0] - 2 * kStep && s.time < span[1] + 2 * kStep; });
    }
    std::deque<ReplaySample> samples_, kept_; // (kept_ comes before samples_ in time)
    std::vector<std::array<double, 2>> spans_;
    double offset_ = 0.0; // recording clock - game presentation time (grows at each reset, see capture)
};

// The ICE camera of the editor for one rendered frame: the take's eye / look / lens, the shake of the clip `seconds` into the take, as
// the FreeFlyCamera the renderer draws (User_ICELITECamera::SetCameraMatrix 0x82682170 -> CameraPresentation::SetICEMatrix).
inline render::FreeFlyCamera replay_camera(const replay::CameraPose& pose, replay::V3 eye_ice, const replay::ShakeKey& sh, double seconds,
                                           const std::vector<replay::ShakeTake>& shakes) {
    using namespace replay_math;
    const float fov_deg = replay::lens_fov_degrees(pose.lens);
    // CreateWorldCameraMatrix 0x82C8C210: forward = look - eye, up reference = world up, side = forward x up, dutch about forward.
    Vec3 eye = skate(eye_ice);
    const Vec3 look = skate(pose.look);
    Vec3 fwd = unit({look.x - eye.x, look.y - eye.y, look.z - eye.z});
    if (dot3(fwd, fwd) < 1e-8f) fwd = {0.f, 0.f, 1.f};
    Vec3 side = unit(cross3(fwd, {0.f, 1.f, 0.f}));
    if (dot3(side, side) < 1e-8f) side = {1.f, 0.f, 0.f};
    Vec3 up = cross3(side, fwd);
    if (pose.dutch != 0.f) {
        const float r = pose.dutch * 6.2831853f, c = std::cos(r), s = std::sin(r);
        const Vec3 u2{up.x * c + side.x * s, up.y * c + side.y * s, up.z * c + side.z * s};
        side = unit(cross3(fwd, u2));
        up = u2;
    }
    // UpdateShake 0x82C8AF50 (a scene's, 0x828F2410, is the same): the recorded shake take (type 1..13), 30 frames per second of take time x
    // frequency, scaled by amplitude * sin(fov / 2) / sin(30 deg). The rotations of the two frames are made whole one by one (W from the
    // length, not from its square: sic) and blended; the position is the first frame's. QUAT_X turns the view up / down, _Y sideways, _Z rolls.
    const int type = static_cast<int>(sh.type);
    if (type > 0 && type < static_cast<int>(shakes.size()) && !shakes[static_cast<std::size_t>(type)].frames.empty() && sh.amplitude > 0.f) {
        const auto& frames = shakes[static_cast<std::size_t>(type)].frames;
        const double at = seconds * sh.frequency * 30.0;
        const auto idx = static_cast<long long>(std::floor(at));
        const float frac = static_cast<float>(at - static_cast<double>(idx));
        const auto n = static_cast<long long>(frames.size());
        const auto& f0 = frames[static_cast<std::size_t>(((idx % n) + n) % n)];
        const auto& f1 = frames[static_cast<std::size_t>((((idx + 1) % n) + n) % n)];
        const float scale = sh.amplitude * std::sin(fov_deg * 0.5f * 0.017453292f) / 0.5f;
        float x = 0.f, y = 0.f, z = 0.f, w = 0.f;
        const auto add = [&](const std::array<float, 6>& f, float weight) {
            const float qx = f[0] * scale, qy = -f[1] * scale, qz = f[2] * scale;
            x += qx * weight; y += qy * weight; z += qz * weight;
            w += std::sqrt(std::max(0.f, 1.f - std::sqrt(qx * qx + qy * qy + qz * qz))) * weight;
        };
        add(f0, 1.f - frac);
        add(f1, frac);
        const auto along = [&](float ahead, float left, float above) {
            return Vec3{fwd.x * ahead - side.x * left + up.x * above, fwd.y * ahead - side.y * left + up.y * above, fwd.z * ahead - side.z * left + up.z * above};
        };
        const Vec3 nf = along(1 - 2 * (x * x + y * y), 2 * (x * z + w * y), 2 * (y * z - w * x));
        const Vec3 nu = along(2 * (y * z + w * x), 2 * (x * y - w * z), 1 - 2 * (x * x + z * z));
        const Vec3 moved = along(-f0[5] * scale, -f0[3] * scale, f0[4] * scale);
        eye = {eye.x + moved.x, eye.y + moved.y, eye.z + moved.z};
        fwd = unit(nf);
        up = unit(nu);
    }
    render::FreeFlyCamera cam;
    cam.position = eye;
    cam.yaw = std::atan2(fwd.x, fwd.z);
    cam.pitch = std::asin(std::clamp(fwd.y, -1.f, 1.f));
    const Vec3 world_up{0.f, 1.f, 0.f};
    const Vec3 u0 = unit({world_up.x - fwd.x * fwd.y, world_up.y - fwd.y * fwd.y, world_up.z - fwd.z * fwd.y});
    cam.roll = std::atan2(dot3(up, cross3(fwd, u0)), dot3(up, u0));
    if (std::abs(cam.roll) < 1e-6f) cam.roll = 0.f;
    cam.fov_y = fov_deg * 0.017453292f;
    cam.near_plane = 0.1f; // CLIPPING_NEAR 0.1 (UpdateCameraZoom 0x82C80B48)
    return cam;
}
// ==== cutscenes ==== The camera of a scene `seconds` into its take: the take's view with its tilt, its hand shake and its near plane.
inline render::FreeFlyCamera nis_camera(const assets::trick_guide::CameraPose& shot, double seconds, const std::vector<replay::ShakeTake>& shakes) {
    const auto eye = replay::ice_from_skate(shot.eye[0], shot.eye[1], shot.eye[2]);
    auto cam = replay_camera({eye, replay::ice_from_skate(shot.look[0], shot.look[1], shot.look[2]), shot.dutch, std::clamp(shot.lens, 10.f, 500.f)}, eye, shot.shake, seconds, shakes);
    cam.near_plane = shot.near_plane;
    return cam;
}
// The picture of a scene `param` (0..1) into its take (research/CAREER_STORY.md 20): Scene::Init 0x8282A8F8 switches the ICE picture on for every scene until
// it is unloaded, so TU3 draws it with post-effect set 4414 (the lens with its round dark edge) and with the take's own colours and bloom where it keys them.
// (Its focus goes by the camera: nis_blur.)
inline DebugViewer::ReplayLook nis_look(const assets::trick_guide::CameraTrack& track, double param) {
    static const bool no_lens = [] { char* e = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&e, &n, "SKATE3_NO_LENS") == 0 && e; std::free(e); return on; }(); // test aid (A / B)
    DebugViewer::ReplayLook look;
    look.scene = true;
    const auto keyed = [&](const std::optional<assets::trick_guide::CameraTrack::PostChannel>& channel, std::size_t override_flag) {
        if (!channel) return std::vector<float>{};
        auto [flags, values] = channel->at(param);
        return override_flag < flags.size() && flags[override_flag] ? std::move(values) : std::vector<float>{};
    };
    if (!no_lens) { // FISHEYE_MULTIPLIER: only the win celebrations key it, .21 is the whole lens (82679430: x 4.7619)
        const auto v = keyed(track.fisheye, 0);
        look.fisheye = v.empty() ? 1.f : v[1] / .21f;
    }
    if (const auto v = keyed(track.brightness, 0); !v.empty()) { look.brightness_far = v[0]; look.brightness_near = v[1]; }
    if (const auto v = keyed(track.contrast, 0); !v.empty()) { look.contrast_far = v[0]; look.midpoint_far = v[1]; look.contrast_near = v[2]; look.midpoint_near = v[3]; }
    if (const auto v = keyed(track.saturate, 0); !v.empty()) look.saturate = v[1];
    if (const auto v = keyed(track.tint, 2); !v.empty()) {
        look.modulate_near = assets::trick_guide::ice_tint_rgb(v[0], v[1], v[2]);
        look.modulate_far = assets::trick_guide::ice_tint_rgb(v[3], v[4], v[5]);
    }
    if (track.bloom && track.bloom->intervals[static_cast<std::size_t>(track.bloom->at(param))].selectors.on) {
        const auto bloom = track.bloom->value(param);
        look.bloom_intensity = bloom.intensity;
        look.bloom_threshold = bloom.threshold;
    }
    return look;
}
// ... and what is out of its focus. `more`: the photo picker's depth of field (0 to 0.2), which adds to the take's own (0x826766B4: x 3; 0x827F42F0: x 5).
inline std::optional<std::array<float, 3>> nis_blur(const assets::trick_guide::CameraPose& shot, float more = 0.f) {
    if (!shot.blur) return std::nullopt;
    return std::array<float, 3>{shot.blur->from, shot.blur->full, 15.f * std::clamp(shot.blur->strength + more, 0.f, 1.f)};
}

} // namespace skate3::viewer::host
