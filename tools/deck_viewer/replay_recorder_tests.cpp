// ==== replay editor ==== ReplayRecorder (viewer/examples/replay_host.hpp): the recording keeps its own clock across board resets.
// The deck viewer stamps each frame with the game's presentation time, (DeckLab ticks - 1 + alpha) / 60, and DeckLab::reset (a
// respawn, the wipeout teleport, Go To Marker) sets the ticks back to 0. DataSysMan records on through those, so the frames after
// a reset must come after the ones before it: first() / seconds() span the whole recording and sample() finds the right frame.
#include "replay_host.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}
} // namespace

int main() {
    using skate3::viewer::host::ReplayRecorder;
    constexpr double step = 1.0 / 60.0;
    const skate3::render::TransformSnapshot snapshot{};
    const std::vector<skate3::render::Mat4> joints;
    const std::optional<skate3::render::FreeFlyCamera> camera;

    // Two runs: 2 s from the spawn, a reset (the respawn's first frame is a cut at game time (-1 + alpha) / 60), then 1 s more.
    // hips.x tells the runs apart: 100 + game time for the first, 200 + game time for the second.
    ReplayRecorder rec;
    for (int t = 0; t <= 120; ++t) rec.capture(t * step, t == 0, snapshot, joints, camera, {100.f + static_cast<float>(t * step), 0.f, 0.f});
    for (int t = 0; t <= 60; ++t) rec.capture((t - 0.5) * step, t == 0, snapshot, joints, camera, {200.f + static_cast<float>((t - 0.5) * step), 0.f, 0.f});
    check(rec.size() == 182, "every frame kept");
    check(rec.ordered(), "frames in time order after the reset");
    check(std::fabs(rec.first()) < 1e-9, "the recording starts at the first run's first frame");
    check(std::fabs(rec.seconds() - (2.0 + step + 60 * step)) < 1e-6, "seconds() spans both runs (3 s + one step)");
    const auto before = rec.sample(rec.first() + 1.0);
    check(std::fabs(before.hips.x - 101.f) < 1e-3f, "1 s in: the first run, 1 s after its spawn");
    const auto cut = rec.sample(rec.first() + 2.0 + 0.5 * step);
    check(std::fabs(cut.hips.x - (200.f - static_cast<float>(0.5 * step))) < 1e-4f, "between the runs: the reset frame unblended (a cut)");
    const auto after = rec.sample(rec.first() + 2.0 + step + 0.5);
    check(std::fabs(after.hips.x - (200.f + static_cast<float>(0.5 * step) + 0.5f - static_cast<float>(step))) < 1e-3f, "2.5 s in: the second run, 0.5 s after its reset");
    const auto end = rec.sample(rec.first() + rec.seconds());
    check(std::fabs(end.hips.x - (200.f + static_cast<float>(59.5 * step))) < 1e-4f, "the end: the second run's last frame");

    // A second reset keeps adding to the clock; clear() (ResetSystem) starts it again from the game's time.
    rec.capture(-0.5 * step, true, snapshot, joints, camera, {300.f, 0.f, 0.f});
    check(rec.ordered() && std::fabs(rec.seconds() - (2.0 + step + 60 * step + step)) < 1e-6, "a second reset continues the clock");
    rec.clear();
    rec.capture(5.0, true, snapshot, joints, camera, {400.f, 0.f, 0.f});
    rec.capture(5.0 + step, false, snapshot, joints, camera, {401.f, 0.f, 0.f});
    check(std::fabs(rec.first() - 5.0) < 1e-9 && std::fabs(rec.seconds() - step) < 1e-9, "clear() drops the offset");

    // Frames closer than one step apart are still dropped (one frame per sim tick), a non-cut backwards frame too.
    ReplayRecorder dense;
    dense.capture(0.0, true, snapshot, joints, camera, {});
    dense.capture(0.5 * step, false, snapshot, joints, camera, {});
    dense.capture(step, false, snapshot, joints, camera, {});
    dense.capture(0.2 * step, false, snapshot, joints, camera, {});
    check(dense.size() == 2 && dense.ordered(), "sub-step and non-cut backwards frames dropped");

    // A reset under a menu: its frame was not captured, so no cut arrives with the clock's restart. The recording goes on at once.
    {
        ReplayRecorder menu;
        for (int t = 0; t <= 300; ++t) menu.capture(t * step, t == 0, snapshot, joints, camera, {static_cast<float>(t), 0.f, 0.f});
        for (int t = 3; t <= 63; ++t) menu.capture(t * step, false, snapshot, joints, camera, {1000.f + static_cast<float>(t), 0.f, 0.f});
        check(menu.size() == 301 + 61 && menu.ordered(), "a restarted clock without a cut: every frame after it kept");
        check(menu.sample(menu.first() + 300.5 * step).hips.x == 1003.f, "and its first frame is a cut");
    }
    // The game running on unrecorded (the object dropper): one step of the recording and a cut, whatever the time it took.
    {
        ReplayRecorder held;
        for (int t = 0; t <= 60; ++t) held.capture(t * step, t == 0, snapshot, joints, camera, {static_cast<float>(t), 0.f, 0.f});
        for (int t = 660; t <= 720; ++t) held.capture(t * step, false, snapshot, joints, camera, {static_cast<float>(t), 0.f, 0.f});
        check(held.size() == 122 && held.ordered() && std::fabs(held.seconds() - 121 * step) < 1e-6, "ten seconds nobody recorded take one step");
        check(held.sample(held.first() + 60.5 * step).hips.x == 660.f, "the next frame is a cut");
        held.capture(728 * step, false, snapshot, joints, camera, {728.f, 0.f, 0.f}); // a slow frame (8 ticks) is no hold
        check(std::fabs(held.sample(held.first() + 121 * step + 4 * step).hips.x - 724.f) < 1e-2f, "a slow frame is blended as before");
    }

    // The 5400-frame ring keeps the newest frames across a reset.
    ReplayRecorder ring;
    for (int t = 0; t < 5000; ++t) ring.capture(t * step, t == 0, snapshot, joints, camera, {});
    for (int t = 0; t < 1000; ++t) ring.capture((t - 0.5) * step, t == 0, snapshot, joints, camera, {});
    check(ring.size() == ReplayRecorder::kFrames && ring.ordered(), "the ring stays in order when it wraps after a reset");
    check(std::fabs(ring.seconds() - (ReplayRecorder::kFrames - 1) * step) < 1e-6, "the ring spans 5400 frames");

    // The editor's 100-marker limit (0x82613500) counts TU3's keys: a deleted clip's keys go with it (ICELITETake::Delete
    // 0x82C89528), so 60 hard cuts placed and deleted again leave the channel's two keys, not 122.
    {
        skate3::assets::replay::Channel<skate3::assets::replay::CameraKey, skate3::assets::replay::CameraSelectors> c;
        bool inserted = true;
        for (int n = 0; n < 60; ++n) { inserted = inserted && c.insert(0.5, true, 1e-4); c.remove_boundary(0); }
        check(inserted && c.count() == 1 && c.live_keys() == 2, "placed and deleted clips leave two live keys");
        check(c.keys.size() > 100, "(the deleted keys stay in the port's key list)");
        c.insert(0.25, false, 1e-4);
        c.insert(0.75, true, 1e-4);
        check(c.count() == 3 && c.live_keys() == 5, "a soft cut adds one key, a hard cut two (ChangeSize +1 / +2)");
    }

    // ==== living world in replays ==== a joint pose packed into a ReplayActorPose and back stays within 0.1 mm at 2 m from its
    // origin; a sheared one is refused (kept raw); two samples' actors blend like the skater's joints.
    {
        using namespace skate3::viewer::host;
        const float a = 0.7f, c = std::cos(a), s = std::sin(a);
        const skate3::render::Mat4 m{c, 0.f, -s, 0.f, 0.f, 1.f, 0.f, 0.f, s, 0.f, c, 0.f, 12.5f, -3.25f, 400.f, 1.f};
        const std::array<float, 3> origin{12.f, -3.f, 399.f};
        const auto packed = replay_math::pack_joint(m, origin);
        check(packed.has_value(), "a rotation + translation packs");
        if (packed) {
            const auto back = replay_math::unpack_joint(*packed, origin);
            float worst = 0.f;
            for (int k = 0; k < 16; ++k) worst = std::max(worst, std::fabs(back[static_cast<std::size_t>(k)] - m[static_cast<std::size_t>(k)]) * (k < 12 ? 2.f : 1.f));
            check(worst < 1e-3f, "packed joint round trip within 1 mm at 2 m");
        }
        skate3::render::Mat4 foot = m; // a foot's ~1 % non-uniform scale is kept
        for (int k = 0; k < 3; ++k) foot[static_cast<std::size_t>(k)] *= 1.0107f;
        if (const auto pf = replay_math::pack_joint(foot, origin)) {
            const auto back = replay_math::unpack_joint(*pf, origin);
            float worst = 0.f;
            for (int k = 0; k < 12; ++k) worst = std::max(worst, std::fabs(back[static_cast<std::size_t>(k)] - foot[static_cast<std::size_t>(k)]));
            check(worst < 5e-4f, "a non-uniformly scaled joint round trips");
        } else check(false, "a non-uniformly scaled joint packs");
        skate3::render::Mat4 shear = m;
        shear[4] += 0.2f;
        check(!replay_math::pack_joint(shear, origin).has_value(), "a sheared pose is not packed");
        check(!replay_math::pack_joint(m, {100.f, 0.f, 0.f}).has_value(), "a pose past 32 m from the origin is not packed");
        const auto far = replay_math::pack_actor(1, {m, shear});
        check(far.joints.empty() && far.raw.size() == 2, "an actor with an unpackable pose keeps its matrices");
        ReplayActorPose p0, p1;
        p0.instance = p1.instance = 3;
        skate3::render::Mat4 m1 = m;
        m1[12] += 1.f;
        p0 = replay_math::pack_actor(3, {m});
        p1 = replay_math::pack_actor(3, {m1});
        ReplayActorPose other;
        other.instance = 7;
        other = replay_math::pack_actor(7, {m});
        ReplayRecorder r;
        int made = 0;
        r.capture_with(0.0, true, snapshot, joints, camera, {}, [&] { ++made; ReplayActors x; x.recorded = true; x.shown = {p0}; return x; });
        r.capture_with(0.5 * step, false, snapshot, joints, camera, {}, [&] { ++made; return ReplayActors{}; }); // dropped: not asked
        r.capture_with(step, false, snapshot, joints, camera, {}, [&] { ++made; ReplayActors x; x.recorded = true; x.shown = {p1, other}; return x; });
        check(made == 2, "actors are made only for the frames kept");
        const auto mid = r.sample(0.5 * step);
        check(mid.actors.recorded && mid.actors.shown.size() == 2, "the newer sample's actors");
        if (mid.actors.shown.size() == 2) {
            const auto blended = replay_math::unpack_actor(mid.actors.shown[0]);
            check(blended.size() == 1 && std::fabs(blended[0][12] - (m[12] + 0.5f)) < 1e-3f, "an actor in both samples is blended halfway");
            const auto fresh = replay_math::unpack_actor(mid.actors.shown[1]);
            check(fresh.size() == 1 && std::fabs(fresh[0][12] - m[12]) < 1e-3f, "an actor new in the newer sample is taken as it is");
        }
    }

    // ==== career story ==== a challenge's highlights: each keeps its own part of the recording, whatever is recorded after it.
    {
        using skate3::viewer::host::HighlightClips;
        ReplayRecorder run;
        HighlightClips clips;
        const auto ride = [&](int from, int to) { // hips.x = the second it was recorded at
            for (int t = from; t < to; ++t) {
                run.capture(t * step, t == 0, snapshot, joints, camera, {static_cast<float>(t * step), 0.f, 0.f});
                clips.update(run);
            }
        };
        ride(0, 601); // 10 s: a sequence begun at 7 s has just met an objective
        clips.pin(1, run.first() + run.seconds(), 3.5, 0.5);
        check(!clips.find(1), "a highlight waits for its last frame");
        ride(601, 660);
        const auto one = clips.find(1);
        check(one && std::fabs(one->first() - 6.5) < 1.01 * step && std::fabs(one->seconds() - 4.0) < 2.01 * step, "it runs from the lead-in to the lead-out");
        check(one && std::fabs(one->sample(one->first() + 2.0).hips.x - 8.5f) < 2e-2f, "2 s in: what the skater did then");
        ride(660, 660 + static_cast<int>(ReplayRecorder::kFrames)); // 90 s more: the recording no longer holds it
        clips.pin(2, run.first() + run.seconds(), 0.5, 0.5);
        check(run.first() > 10.5 && clips.find(1) == one && std::fabs(one->sample(one->first()).hips.x - 6.5f) < 2e-2f, "it outlives the recording's 90 s");
        clips.update(run, true);
        const auto two = clips.find(2);
        check(two && two->first() > one->first() + 80.0 && std::fabs(two->seconds() - 0.5) < 2.01 * step, "another objective has its own; taken early, it ends with the recording");
        check(two && HighlightClips::length(*two) == HighlightClips::kShortest && HighlightClips::length(*one) == one->seconds(), "a scene lasts as long as its highlight, at least 1.5 s");
        check(!clips.find(3), "no highlight, no clip");
        clips.clear();
        check(!clips.find(1) && one->size() > 200, "clear() forgets them; a scene keeps the one it plays");
    }

    if (failures) { std::printf("replay_recorder_tests: %d failure(s)\n", failures); return EXIT_FAILURE; }
    std::printf("replay_recorder_tests: all passed\n");
    return EXIT_SUCCESS;
}
