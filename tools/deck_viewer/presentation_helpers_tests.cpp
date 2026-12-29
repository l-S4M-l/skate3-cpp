// ==== helpers ==== Units for presentation_helpers.hpp, the port of TU3's presentation twist /
// helper joints 82474A80 (research/HAND_ANIMATION.md, "Helper joints").
#include "presentation_helpers.hpp"
#include "skate3/anim/pose_math.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace h = skate3::viewer::helpers;
namespace {
unsigned checks{};
void require(bool b, const char* message) { ++checks; if (!b) throw std::runtime_error(message); }
h::Q about(const h::Q& axis, float angle) { return h::axis_angle(axis, angle * .5f); }
bool near(const h::Q& a, const h::Q& b, float tolerance = 2e-6f) {
    float d = 0.f, e = 0.f;
    for (int i = 0; i < 4; ++i) { d = std::fmax(d, std::fabs(a[i] - b[i])); e = std::fmax(e, std::fabs(a[i] + b[i])); }
    return std::fmin(d, e) < tolerance;
}
const h::Q identity{0.f, 0.f, 0.f, 1.f};
}

int main() {
    try {
        // Twist (82475080): a pure x twist of the source passes `ratio` of itself to the destination.
        for (const float ratio : {-.55f, -.5f, -.3f, -.9f})
            require(near(h::twist(identity, about(h::kX, .8f), identity, ratio), about(h::kX, .8f * ratio)), "pure x twist keeps ratio x angle");
        // ... relative to both binds.
        const h::Q bind_src = about(h::kZ, .4f), bind_dst = about(h::kY, -.3f);
        require(near(h::twist(bind_src, h::mul(bind_src, about(h::kX, .6f)), bind_dst, -.5f), h::mul(bind_dst, about(h::kX, -.3f))),
                "twist is measured from the source bind and applied on the destination bind");
        // A pure swing (no x twist) leaves the destination at its bind.
        require(near(h::twist(identity, about(h::kY, .7f), bind_dst, -.9f), bind_dst), "pure y swing passes no twist");
        require(near(h::twist(identity, about(h::kZ, -1.1f), bind_dst, -.9f), bind_dst), "pure z swing passes no twist");
        // A 90 degree swing (the one case where 82474DA8's unnormalised axis is unit length) is removed exactly.
        require(near(h::twist(identity, h::mul(about(h::kY, 1.5707964f), about(h::kX, .5f)), identity, -.55f), about(h::kX, -.275f), 2e-5f),
                "swing then twist: only the twist passes");

        // Up-leg helper (824756E0): follows a pure x twist entirely ...
        require(near(h::upleg_helper(identity, about(h::kX, .5f), identity), about(h::kX, .5f)), "up-leg helper follows the leg's twist");
        // ... and 40% of a z swing past 0.673 degrees (0.6 of it removed).
        require(near(h::upleg_helper(identity, about(h::kZ, 1.5707964f), identity), about(h::kZ, 1.5707964f * .4f), 2e-5f),
                "up-leg helper keeps 40% of a 90 degree z swing");
        // 82474DA8's swing axis is cross(rotated axis, axis), unnormalised (length sin(angle)), so a
        // small swing is barely removed: under 0.673 degrees (k = 1) the helper still follows the leg.
        require(near(h::upleg_helper(identity, about(h::kZ, .01f), identity), about(h::kZ, .01f), 1e-4f), "up-leg helper follows a tiny z swing");

        // Shoulder helper (82475298): at the shoulder's bind no rotation and unit scale.
        {
            const auto r = h::shoulder_helper(identity, identity, identity, identity);
            require(std::fabs(r.rotation[0]) + std::fabs(r.rotation[1]) + std::fabs(r.rotation[2]) == 0.f && r.scale == 1.f, "shoulder helper at rest");
        }
        // Past 9.343 degrees of y swing: (d1 / 2 - 4.671) degrees about y, and the scale 0.944 - 0.003 x 2 d1.
        {
            const float d1 = 40.f, a = d1 * h::kRadians;
            const auto r = h::shoulder_helper(identity, identity, about(h::kZ, a), identity);
            require(std::fabs(r.scale - (0.944f - 0.003f * 2.f * d1)) < 1e-4f, "shoulder helper shrinks past 9.343 degrees");
            const auto s = h::shoulder_helper(identity, identity, about(h::kZ, 5.f * h::kRadians), identity);
            require(s.scale == 1.f, "shoulder helper keeps unit scale under 9.343 degrees");
        }

        // update (82474A80) writes rotations (and the shoulder helpers' scale) of the 10 driven slots only.
        {
            std::vector<skate3::anim::Sqt> bind(h::SlotCount), pose(h::SlotCount);
            std::array<std::size_t, h::SlotCount> slots{};
            for (std::size_t k = 0; k < h::SlotCount; ++k) { slots[k] = k; bind[k].translation = {float(k), 1.f, 2.f, 1.f}; }
            pose = bind;
            const auto set = [&](h::Slot s, const h::Q& q) { pose[s].rotation = {q[0], q[1], q[2], q[3]}; };
            set(h::LeftArm, about(h::kX, .4f));
            set(h::RightForeArm, about(h::kX, -.6f));
            set(h::LeftUpLeg, about(h::kX, .2f));
            const auto before = pose;
            h::update(bind, pose, slots, {-.55f, -.5f, -.3f, -.9f});
            const auto rot = [&](h::Slot s) { const auto& r = pose[s].rotation; return h::Q{r[0], r[1], r[2], r[3]}; };
            require(near(rot(h::LeftArmTwist), about(h::kX, .4f * -.55f)), "update: arm twist");
            require(near(rot(h::RightForeArmTwist), about(h::kX, -.6f * -.5f)), "update: forearm twist");
            require(near(rot(h::RightForeArmTwist1), about(h::kX, -.6f * -.3f)), "update: forearm twist 1");
            require(near(rot(h::LeftUpLegTwist), about(h::kX, .2f * -.9f)), "update: up-leg twist");
            require(near(rot(h::LeftUpLegHlp), about(h::kX, .2f)), "update: up-leg helper");
            for (std::size_t k = 0; k < h::SlotCount; ++k) require(pose[k].translation == before[k].translation, "update: translations untouched");
            for (const auto driver : {h::LeftArm, h::LeftShoulder, h::LeftForeArm, h::LeftUpLeg, h::RightArm, h::RightShoulder, h::RightForeArm, h::RightUpLeg})
                require(pose[driver].rotation == before[driver].rotation, "update: drivers untouched");
        }

        // The slots of a hierarchy: found by name whatever the case, none when one is missing.
        {
            std::vector<std::string> bones{"Trajectory", "Hips"};
            for (auto name = h::kSlotNames.rbegin(); name != h::kSlotNames.rend(); ++name) bones.push_back(*name);
            bones.back() = "LeftArm";
            const auto slots = h::find_slots(bones);
            require(slots && (*slots)[h::LeftArm] == bones.size() - 1 && (*slots)[h::RightUpLegHlp] == 2, "the slots of a hierarchy");
            bones[5] = "Head";
            require(!h::find_slots(bones), "a rig without one of them has none");
        }

        // rotation_of inverts anim::sqt_to_matrix (the viewer reads the driver locals back from matrices).
        for (const auto& q : {about(h::kX, 2.9f), about(h::kY, -1.2f), h::mul(about(h::kZ, 3.f), about(h::kX, .3f)), identity}) {
            skate3::anim::Sqt sqt;
            sqt.rotation = {q[0], q[1], q[2], q[3]};
            sqt.scale = {1.3f, 1.3f, 1.3f, 1.f};
            const auto m = skate3::anim::sqt_to_matrix(sqt);
            std::array<float, 16> c{};
            for (unsigned col = 0; col < 4; ++col)
                for (unsigned row = 0; row < 4; ++row) c[col * 4 + row] = m[col][row];
            require(near(h::rotation_of(c), q, 1e-5f), "rotation_of inverts sqt_to_matrix (scaled)");
        }
        // ==== skin ancestry ==== presentation_skin_parents: a palette without Face / Offset_Jaw (Cuz-like) puts the face roots
        // under Head through the presentation skeleton; stored parents, unknown names and the skeleton root stay as they are.
        {
            const std::vector<std::string> skeleton{"Root", "Hips", "Spine", "Neck", "Head", "Face", "Offset_Jaw", "Jaw", "Chin", "LeftEye", "RightShoulderHlp", "RightShoulder"};
            const std::vector<std::int32_t> skeleton_parents{-1, 0, 1, 2, 3, 4, 5, 6, 7, 5, 2, 2};
            const std::vector<std::string> skin{"HIPS", "Spine", "Neck", "Head", "Jaw", "Chin", "LeftEye", "RightShoulderHlp", "Strap", "RightShoulder"};
            const std::vector<std::int32_t> stored{-1, 0, 1, 2, -1, 4, -1, -1, -1, 1};
            std::size_t repaired = 0;
            const auto out = h::presentation_skin_parents(skin, stored, skeleton, skeleton_parents, &repaired);
            require(out[0] == -1, "skin ancestry: the skeleton root's child Hips stays a root (Root is not in the skin)");
            require(out[4] == 3 && out[6] == 3, "skin ancestry: Jaw and LeftEye ride on Head through Face / Offset_Jaw");
            require(out[5] == 4, "skin ancestry: a stored parent is kept");
            require(out[7] == 1, "skin ancestry: a helper root takes its skeleton parent (Spine)");
            require(out[8] == -1, "skin ancestry: a name the skeleton lacks stays a root");
            require(out[9] == 1, "skin ancestry: stored parents are never replaced");
            require(repaired == 3, "skin ancestry: three roots repaired");
            // A skin that contradicts the skeleton (Head stored under Jaw) must not get a cycle: Jaw's repair to Head is dropped.
            const auto cyclic = h::presentation_skin_parents({"Head", "Jaw"}, {1, -1}, skeleton, skeleton_parents, &repaired);
            require(cyclic[1] == -1 && repaired == 0, "skin ancestry: a repair closing a cycle is dropped");
            // Mismatched input sizes return the stored parents unchanged.
            require(h::presentation_skin_parents(skin, {-1}, skeleton, skeleton_parents) == std::vector<std::int32_t>{-1}, "skin ancestry: size mismatch keeps the input");
        }
        std::cout << "PASS " << checks << " presentation helper checks\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
