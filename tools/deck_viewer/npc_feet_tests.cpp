// SPDX-License-Identifier: GPL-3.0-only
// Headless checks of the kinematic skater's feet-on-board step (tools/deck_viewer/npc_feet.hpp).
#include "npc_feet.hpp"

#include "skate3/anim/pose_math.hpp"

#include <cstdio>

namespace nf = skate3::viewer::npc_feet;
namespace anim = skate3::anim;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL %s\n", what); ++failures; }
}
nf::Mat4 to_mat4(const anim::Matrix& g) { // as living_world.hpp
    nf::Mat4 m{};
    for (unsigned c = 0; c < 4; ++c)
        for (unsigned r = 0; r < 3; ++r) m[c * 4 + r] = g[c][r];
    m[15] = 1.f;
    return m;
}
std::vector<nf::Mat4> globals(const std::vector<anim::Sqt>& pose, const std::vector<std::int32_t>& parents) {
    std::vector<anim::Matrix> m(pose.size());
    for (std::size_t b = 0; b < pose.size(); ++b) m[b] = anim::sqt_to_matrix(pose[b]);
    anim::compose_hierarchy_in_place(parents, -1, m);
    std::vector<nf::Mat4> out(m.size());
    for (std::size_t b = 0; b < m.size(); ++b) out[b] = to_mat4(m[b]);
    return out;
}
anim::Sqt joint(float x, float y, float z, const nf::M3& r = nf::identity()) {
    anim::Sqt s;
    s.translation = {x, y, z, 1.f};
    s.rotation = nf::quaternion(r);
    return s;
}
bool near(const nf::V3& a, const nf::V3& b, float eps = 2e-3f) { return nf::length(nf::sub(a, b)) <= eps; }
} // namespace

int main() {
    // 1. the quaternion convention: a rotation survives quaternion -> Sqt -> matrix
    {
        const nf::M3 r = nf::mul(nf::about({0.f, 1.f, 0.f}, 0.7f), nf::about(nf::unit({1.f, 0.3f, -0.2f}), -1.1f));
        const nf::M3 back = nf::rotation(to_mat4(anim::sqt_to_matrix(joint(0.f, 0.f, 0.f, r))));
        float worst = 0.f;
        for (std::size_t i = 0; i < 9; ++i) worst = std::max(worst, std::fabs(r[i] - back[i]));
        check(worst < 1e-4f, "quaternion round trip through sqt_to_matrix");
        check(near(nf::turned(nf::arc({1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}), {1.f, 0.f, 0.f}), {0.f, 1.f, 0.f}), "arc takes from to to");
        const nf::M3 half = nf::part(nf::about({0.f, 0.f, 1.f}, 1.f), 0.5f), want = nf::about({0.f, 0.f, 1.f}, 0.5f);
        worst = 0.f;
        for (std::size_t i = 0; i < 9; ++i) worst = std::max(worst, std::fabs(half[i] - want[i]));
        check(worst < 1e-4f, "part scales the angle");
    }
    // 2. a rider: root 0, hips 1 at 0.9 m, deck 2 at the ground, two legs (thigh, shin, foot) standing on the deck
    //    bones: 0 root, 1 hips, 2 deck, 3 / 4 / 5 left thigh / shin / foot, 6 / 7 / 8 right thigh / shin / foot
    const std::vector<std::int32_t> parents{-1, 0, 0, 1, 3, 4, 1, 6, 7};
    const auto rider = [] {
        std::vector<anim::Sqt> pose(9);
        pose[0] = joint(0.f, 0.f, 0.f);
        pose[1] = joint(0.f, 0.75f, 0.f);          // crouched: the legs are bent
        pose[2] = joint(0.f, 0.05f, 0.f);          // the deck joint
        pose[3] = joint(0.f, 0.f, 0.25f);          // left hip, towards +Z (the deck's long axis)
        pose[4] = joint(0.15f, -0.35f, 0.f);       // knee forward (+X) of the hip-ankle line
        pose[5] = joint(-0.15f, -0.25f, 0.f);      // ankle at y = 0.15: 0.10 over the deck joint
        pose[6] = joint(0.f, 0.f, -0.25f);
        pose[7] = joint(0.15f, -0.35f, 0.f);
        pose[8] = joint(-0.15f, -0.25f, 0.f);
        return pose;
    };
    nf::Rig rig;
    rig.deck = 2; rig.left = {3, 4, 5}; rig.right = {6, 7, 8};
    {
        auto pose = rider();
        const auto before = globals(pose, parents);
        nf::deck_axes(rig, before[2]);
        check(rig.axis[0] == 2 && rig.axis[1] == 0 && rig.axis[2] == 1, "deck axes of an unrotated deck joint");
        // the drawn deck = the pose's deck: nothing moves
        const auto same = nf::plant(pose, before, parents, rig, nf::rotation(before[2]), 1.f);
        const auto after = globals(pose, parents);
        check(same.feet == 2 && same.moved < 1e-4f && near(nf::position(after[5]), nf::position(before[5]), 1e-4f), "no gap: the feet stay");
    }
    {
        // the drawn deck pitched 15 degrees about the deck's wide axis (X): the ankles follow the deck, the hips stay
        auto pose = rider();
        const auto before = globals(pose, parents);
        const nf::M3 drawn = nf::about({1.f, 0.f, 0.f}, 0.2618f);
        const auto planted = nf::plant(pose, before, parents, rig, drawn, 1.f);
        const auto after = globals(pose, parents);
        const nf::V3 pivot = nf::position(before[2]);
        const nf::V3 want_left = nf::add(pivot, nf::turned(drawn, nf::sub(nf::position(before[5]), pivot)));
        const nf::V3 want_right = nf::add(pivot, nf::turned(drawn, nf::sub(nf::position(before[8]), pivot)));
        check(planted.feet == 2 && planted.moved > 0.05f, "a pitched deck moves both ankles");
        check(near(nf::position(after[5]), want_left) && near(nf::position(after[8]), want_right), "the ankles are where the deck carries them");
        check(near(nf::position(after[1]), nf::position(before[1]), 1e-5f) && near(nf::position(after[3]), nf::position(before[3]), 1e-4f), "hips and hip joints stay");
        check(std::fabs(nf::length(nf::sub(nf::position(after[4]), nf::position(after[3]))) - nf::length(nf::sub(nf::position(before[4]), nf::position(before[3])))) < 1e-3f, "the thigh keeps its length");
        check(nf::position(after[4])[0] > nf::position(after[3])[0], "the knee stays on its side");
        // the foot turns with the deck: its up axis is the drawn deck's
        const nf::M3 foot = nf::rotation(after[5]);
        check(near({foot[1], foot[4], foot[7]}, nf::turned(drawn, {0.f, 1.f, 0.f}), 5e-3f), "the foot is turned with the deck");
        // half the amount: half the way
        auto half_pose = rider();
        (void)nf::plant(half_pose, before, parents, rig, drawn, 0.5f);
        const auto half = globals(half_pose, parents);
        const float full_move = nf::length(nf::sub(want_left, nf::position(before[5]))), half_move = nf::length(nf::sub(nf::position(half[5]), nf::position(before[5])));
        check(half_move > full_move * 0.4f && half_move < full_move * 0.6f, "amount scales the correction");
    }
    {
        // a push foot beside the deck on the ground is left alone
        auto pose = rider();
        pose[6] = joint(0.35f, 0.f, -0.1f); // the right leg out to the side: ankle 0.35 m off the deck's centre line
        const auto before = globals(pose, parents);
        const auto planted = nf::plant(pose, before, parents, rig, nf::about({1.f, 0.f, 0.f}, 0.2618f), 1.f);
        const auto after = globals(pose, parents);
        check(planted.feet == 1 && near(nf::position(after[8]), nf::position(before[8]), 1e-5f), "a foot beside the deck is not planted");
    }
    std::printf("npc feet: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
