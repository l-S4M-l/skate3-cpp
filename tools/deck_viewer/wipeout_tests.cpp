// Wipeout owner tests (wipeout.hpp, skeleton_feedback.hpp, wipeout_owner.hpp):
//   (no args)                       unit checks ported from skate-core player/wipeout/tests.rs
//   --stock DB.BIG PROFILE.s3skel   the stock settings load (StockCollections)
//   --vs-rust TRACE DB PROFILE      the private Rust differential trace (wipeout_vs_rust.cpp)
//   --tumble DB ONBOARD.abin BOARD.s3deck DRIVES.s3skel RIG.s3rig PARENTS.s3parents   an opponent's body comes off its board
#include "wipeout_owner.hpp"
#include "skate3/skater_profile.hpp"
#if defined(SKATE3_HAS_SKATER_DRIVES)
#include "living_world.hpp"
#include "party_ghost_body.hpp"
#endif
#include <cstdio>
#include <filesystem>
#include <string>
#include <tuple>

int wipeout_vs_rust(const std::filesystem::path& trace, const std::filesystem::path& db, const std::filesystem::path& profile);

namespace {
namespace wo = skate3::viewer::reference::wipeout;
namespace wpo = skate3::viewer::wipeout_owner;
int failures = 0;
void check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", what);
        ++failures;
    }
}
wo::Settings settings() {
    wo::Settings s;
    s.ground.max_squash = 0.6f; s.ground.max_squash_coffin = 0.3f; s.ground.max_displacement = 0.4f; s.ground.max_contact = 8.5f;
    s.ground.max_arm_contact = 30.f; s.ground.max_deck_error = 1.1f; s.ground.y_acceleration = 60.f; s.ground.balance_total = 5.f;
    s.ground.balance_min_speed = 0.5f; s.ground.balance_base = 0.06f; s.ground.vehicle_contact = 9.f; s.ground.skitch_contact = 9.f;
    s.air.xz_trick = 0.1f; s.air.y_trick = 0.6f; s.air.xz_acceleration = 3.1f; s.air.y_acceleration = 60.f; s.air.max_squash = 0.3f;
    s.air.max_displacement = 0.1f; s.air.max_contact = 3.5f; s.air.max_arm_contact = 20.f; s.air.max_landing_speed = 11.2f;
    s.air.max_stairs_speed = 5.f; s.air.max_grind_speed = 8.f;
    for (std::size_t i = 0; i < 8; ++i) { s.air.max_landing_angle.x[i] = 9.f + i; s.air.max_landing_angle.y[i] = 1.6f - 0.1f * i; }
    s.lean_contact_y = 0.5f;
    return s;
}
wo::Frame flat_frame() {
    wo::Frame f;
    f.timestep = wo::kDt;
    f.animation_up = {0.f, 1.f, 0.f, 0.f};
    f.deck = f.input_board = f.world_to_animation = skate3::viewer::reference::kIdentity;
    f.board_contact_normal = {0.f, 1.f, 0.f, 0.f};
    return f;
}

// tests.rs: the air landing uses the selected velocity and keeps the impact value.
void air_landing_into_stairs_requests_six_with_its_speed() {
    auto s = settings();
    wo::Mode mode{true, true, 7.1f, 1.f};
    auto f = flat_frame();
    f.board_contact = true;
    f.deck_velocity = {0.f, -5.3f, 4.f, 0.f};
    f.board_material_flags = 1u << 31; // stairs
    wo::Requests q;
    wo::check_air(q, s, mode, f, false);
    check(q.reasons[6] && q.values[6] == 5.3f, "stairs landing at 5.3 m/s requests reason 6 with the into speed");
    const wo::RequestInput ri{0u, 0u, 0u, 0u, 1.f, 200u};
    check(wo::requests_wipeout(q, ri) && !wo::requests_runout(q, ri), "a reason-6 request is a wipeout");
    q = {};
    f.board_material_flags = 0u;
    wo::check_air(q, s, mode, f, false);
    check(!q.reasons[6], "the same landing on flat ground stays under MaxSpeedIntoGround");
}
// requests.rs: one closing-velocity trigger with an upright skater is a runout, two triggers are not.
void a_single_closing_request_runs_out() {
    wo::Requests q;
    q.request(2, 0.f);
    const wo::RequestInput upright{0u, 0u, 0u, 0u, 0.99f, 100u};
    check(wo::requests_runout(q, upright) && !wo::requests_wipeout(q, upright), "a single reason-2 request is a runout");
    q.request(2, 0.f);
    check(!wo::requests_runout(q, upright) && wo::requests_wipeout(q, upright), "the counter counts triggers, not reasons");
}
// tests.rs: the cooldown has the native initial and teleport lifetimes; GroundAnimation checks run during it.
void cooldown_lifetimes_and_ground_animation_extra_checks() {
    wo::Requests q;
    q.initialize_player();
    check(std::bit_cast<std::uint32_t>(q.cooldown) == 0x3D23D70Au, "initial cooldown 0.04");
    q.teleport();
    check(std::bit_cast<std::uint32_t>(q.cooldown) == 0x3ECCCCCDu, "teleport cooldown 0.4");
    auto s = settings();
    wo::Mode mode{false, true, 7.1f, 1.f};
    auto f = flat_frame();
    f.regions_force[0] = 4.f; // over the air body contact, under the ground one
    wo::check_ground_animation(q, s, mode, f, 1.f);
    check(q.reasons[0] && q.mode == 1u, "GroundAnimation's air-contact check runs during the cooldown");
}
// skeleton_controller.rs: a repeated override request is ignored; driven effective 1..2 blocks.
void controller_gate() {
    wo::SkeletonController c;
    check(c.select_request(8) == 7u, "request 8 selects mode 7");
    check(c.select_request(11) == 10u, "request 11 selects mode 10");
    c.override_enabled = true;
    check(c.select_request(4) == 0u && c.select_request(4) == std::nullopt, "override: the same request is ignored");
}
// ragdoll/settings.rs limits: 0.01 floors on swing and twist.
void joint_limit_floors() {
    const auto l = wo::joint_limits(0.f, 0.5f, [](float x) { return skate3::viewer::reference::grind::math::native_cos(x); });
    check(l[0] == 0.01f && l[1] == 0.5f, "swing floored at 0.01");
}
// board_input_output.rs: the travel angle is folded onto the velocity side.
void travel_angle_folds_the_forward_axis() {
    const wo::V up{0.f, 1.f, 0.f, 0.f};
    const float a = wo::travel_angle({0.f, 0.f, -1.f, 0.f}, {0.f, 0.f, 4.f, 0.f}, up, up);
    check(std::fabs(a) < 1e-6f, "a backwards deck along the velocity has no landing angle");
    const float b = wo::travel_angle({1.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 4.f, 0.f}, up, up);
    check(std::fabs(std::fabs(b) - 1.5707964f) < 1e-3f, "a sideways deck lands at a right angle");
}

// 82D3B748..B768 -> 82BE75B0: three bails out of a stumble up a ledge, recorded in TU3 (research/BAILS.md section 9): the mass centre's
// velocity and the walking velocity going in, and its velocity one tick later (gravity 0.16 m/s included).
void a_bail_from_a_ledge_keeps_two_metres_a_second_upward() {
    const std::array<std::array<wo::V, 3>, 3> recorded{{{{{0.48f, 8.73f, -6.22f}, {1.03f, 0.f, -5.65f}, {0.87f, 1.97f, -5.90f}}},
                                                       {{{0.90f, 4.88f, -6.92f}, {2.01f, 0.18f, -6.55f}, {1.52f, 2.00f, -6.69f}}},
                                                       {{{0.47f, 7.64f, -6.77f}, {1.00f, 0.f, -6.29f}, {0.90f, 1.85f, -6.50f}}}}};
    for (const auto& [before, walking, after] : recorded) {
        wo::Skeleton body{};
        wo::body::set_velocity(body, before);
        wo::body::blend_velocity(body, walking);
        for (std::size_t k = 0; k < 3; ++k)
            check(std::fabs(body.linear_velocity[23][k] - (k == 1 ? 0.163f : 0.f) - after[k]) < 0.15f, "a bail out of a step up starts as TU3's");
    }
}

#if defined(SKATE3_HAS_SKATER_DRIVES)
// ==== bail physics ==== SetUpRagdoll 82BE6FA4..6FB8 / SetUpNormal 82BE7438..744C: the world inverse inertia rows (words 28..30,
// 32..34) and the inverse mass in body word 31, the copy every row builder reads; words 35 (state) and the rest untouched.
void ragdoll_inverse_mass_reaches_the_solver_word() {
    skate3::research::BodyWords body{};
    for (std::size_t c = 0; c < 3; ++c) body[16 + 4 * c + c] = std::bit_cast<std::uint32_t>(1.f); // identity basis columns 16 / 20 / 24
    body[35] = 4u;
    skate3::research::InertiaWords inertia{};
    inertia[0] = std::bit_cast<std::uint32_t>(2.f);
    inertia[1] = std::bit_cast<std::uint32_t>(3.f);
    inertia[2] = std::bit_cast<std::uint32_t>(5.f);
    inertia[4] = std::bit_cast<std::uint32_t>(0.320422f); // the stock ragdoll hips: 1 / 3.12088 kg
    wpo::refresh_world_inverse_inertia(body, inertia);
    check(body[31] == inertia[4], "the ragdoll inverse mass is splatted into body word 31");
    check(std::bit_cast<float>(body[28]) == 2.f && std::bit_cast<float>(body[29]) == 0.f && std::bit_cast<float>(body[30]) == 0.f,
          "the full world inverse-inertia row of an identity basis is (Ixx, 0, 0)");
    check(body[35] == 4u, "the body state word is untouched");
}
// ==== bail physics ==== the single-player SkeletonCullingTables (82BE82C0 / 82BE8728, decoded by emulating their bit stores):
// 6 and 68 colliding pairs, symmetric, never a part with itself.
void skeleton_culling_tables() {
    const auto count = [](const skate3::research::SkaterSelfCulling& t) {
        std::size_t clear = 0;
        bool symmetric = true, diagonal = true;
        for (std::size_t a = 0; a < 26; ++a)
            for (std::size_t b = 0; b < 26; ++b) {
                if (!t[a][b]) ++clear;
                symmetric = symmetric && t[a][b] == t[b][a];
                diagonal = diagonal && (a != b || t[a][b]);
            }
        return std::tuple{clear / 2, symmetric, diagonal};
    };
    const auto normal = skate3::research::skater_normal_culling(), ragdoll = skate3::research::skater_ragdoll_culling();
    const auto [n, ns, nd] = count(normal);
    const auto [r, rs, rd] = count(ragdoll);
    check(n == 6 && ns && nd, "the normal table lets 6 part pairs collide");
    check(r == 68 && rs && rd, "the ragdoll table lets 68 part pairs collide");
    check(!normal[4][23] && !normal[8][14] && normal[3][11], "normal: forearms against the hips and spine only");
    check(!ragdoll[1][11] && !ragdoll[3][22] && !ragdoll[18][20] && ragdoll[3][4] && ragdoll[23][22] && ragdoll[6][11],
          "ragdoll: head / spine, hand / leg, leg / leg collide; joint neighbours, HIPS and the shoulders do not");
}
#endif

wpo::StockSettings load_settings(const std::filesystem::path& db, const skate3::research::SkaterProfile& skater) {
    wpo::BoneInputs bones;
    for (std::size_t i = 0; i < 24; ++i) {
        bones.names[i] = skater.bones[i].name;
        bones.limit_words[i] = {skater.bones[i].words[21], skater.bones[i].words[20]};
    }
    return wpo::StockSettings::load(skate3::anim::StockCollections::load(db), bones);
}

#if defined(SKATE3_HAS_SKATER_DRIVES)
// party_ghost::tumble: at 8 m/s from its riding pose, on the ground and 3 m above it, the body goes on that way, falls over and lies still.
int tumble(char** paths) {
    namespace rs = skate3::research;
    namespace pg = skate3::viewer::party_ghost;
    namespace lw = skate3::viewer::living_world;
    const auto deck = rs::read_deck_profile(paths[2]);
    const auto skater = rs::SkaterProfile::read(paths[3]);
    skate3::Triangle floor;
    floor.points = {skate3::Vec3{-500, 0, -500}, skate3::Vec3{0, 0, 500}, skate3::Vec3{500, 0, -500}};
    floor.one_sided = floor.has_edges = true;
    floor.edges = {0x20, 0x20, 0x20};
    skate3::CollisionAsset ground;
    ground.triangles = {floor};
    const skate3::CollisionWorld world(std::move(ground));
    rs::DeckLab lab(deck);
    lab.reset({0, 1, 0});
    const auto one = 0x3f800000u;
    lab.attach_skater(rs::SkaterAssembly(rs::SkaterProfile(skater), rs::SkaterRigPose::read(paths[4]), rs::SkaterJointTopology::read(paths[5], skater),
                                         rs::PoseWords{one, 0, 0, 0, 0, one, 0, 0, 0, 0, one, 0, lab.body()[4], lab.body()[5], lab.body()[6], 0}, deck.simulation, rs::skater_normal_culling()));
    const auto settings = load_settings(paths[0], skater);
    const lw::ClipBank bank(paths[1], "RIG_TPOSE");
    const auto map = rs::AnimationPartMap::build(skater, bank.bone_names(), rs::reference_skater_spawn_candidate());
    const auto part = pg::joint_parts(skater, bank.bone_names(), bank.parents());
    const auto globals = bank.globals(bank.sample(bank.clip("R_IDLE_RIDE_N_0_CYC"), 0.3f, false, true));
    const auto& board = globals.at(static_cast<std::size_t>(lw::bone_index(bank, "SKATEBOARD_ROOT")));
    for (const float height : {0.f, 3.f}) {
        pg::Mat4 at{};
        at[0] = at[5] = at[10] = at[15] = 1.f;
        at[13] = height + 0.09f - board[13]; // (the deck above its wheels)
        std::vector<pg::Mat4> body, plank{pg::multiply(at, board)};
        for (const auto& bone : globals) body.push_back(pg::multiply(at, bone));
        const auto sim = pg::tumble(deck, *lab.skater(), settings, map, globals, at, {0.f, 0.f, 8.f}, part, body, plank);
        const auto place = [&](std::size_t k) { return pg::part_frame(sim->lab->skater()->state.parts[k]); };
        const float start = place(23)[14];
        for (int tick = 0; tick < 20; ++tick) pg::tick(*sim, world, {});
        check(place(23)[14] - start > 2.3f && place(23)[14] - start < 3.f, "a third of a second at 8 m/s");
        for (int tick = 20; tick < 240; ++tick) pg::tick(*sim, world, {});
        check(pg::speed(*sim) < 0.2f && place(23)[13] < 0.6f && place(1)[13] < 0.6f, "then it lies still");
        for (std::size_t k = 1; k < 24; ++k) check(place(k)[13] > 0.f, "on the ground, not in it");
        pg::follow(*sim, part, {}, false, body);
        for (const auto& bone : body) check(std::abs(std::hypot(bone[0], bone[1], bone[2]) - 1.f) < 0.05f, "its skin keeps its shape");
    }
    if (failures) return 1;
    std::printf("an opponent's body falls\n");
    return 0;
}
#endif

int stock_settings(const std::filesystem::path& db, const std::filesystem::path& profile) {
    if (!std::filesystem::exists(db) || !std::filesystem::exists(profile)) {
        std::printf("SKIP: db.big or the skater profile absent\n");
        return 0;
    }
    const auto s = load_settings(db, skate3::research::SkaterProfile::read(profile));
    std::printf("physics_wipeout: MaxSpeedIntoGround %g, MaxSpeedIntoStairs %g, AirXZAcceleration %g, GroundMaxAngularDeckError %g, "
                "TeleportMinTimeForAutoReset %g, WipeoutOverSpeed %g, TimeToRemoveDrives %g; profiles %g/%g/%g/%g/%g torque\n",
                s.requests.air.max_landing_speed, s.requests.air.max_stairs_speed, s.requests.air.xz_acceleration,
                s.requests.ground.max_deck_error, s.recovery.minimum_time, s.recovery.over_speed, s.weights.remove_drives_time,
                s.profiles[0].torque_velocity, s.profiles[1].torque_velocity, s.profiles[2].torque_velocity, s.profiles[3].torque_velocity,
                s.profiles[4].torque_velocity);
    bool finite = true;
    for (const auto& b : s.drives.bone) for (float v : b) finite = finite && std::isfinite(v);
    for (const auto& l : s.ragdoll_limits) for (float v : l) finite = finite && std::isfinite(v);
    check(finite, "stock drive coefficients and ragdoll limits are finite");
    check(s.requests.air.max_stairs_speed < s.requests.air.max_landing_speed, "stairs are stricter than flat ground");
    // ==== bail physics ==== SetUpRagdoll 82BE6E7C / 6E80 reads physics_wipeout bytes 356 / 357 (DoInverseMass / DoInverseInertia):
    // both set in the stock db.big, so the ragdoll masses replace the animated ones.
    check(s.inverse_mass && s.inverse_inertia, "stock DoInverseMass and DoInverseInertia are set");
    if (failures) return 1;
    std::printf("wipeout stock settings loaded\n");
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 4 && std::string(argv[1]) == "--stock") return stock_settings(argv[2], argv[3]);
        if (argc >= 3 && std::string(argv[1]) == "--vs-rust")
            return wipeout_vs_rust(argv[2], argc >= 4 ? argv[3] : "", argc >= 5 ? argv[4] : "");
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (argc >= 8 && std::string(argv[1]) == "--tumble") return tumble(argv + 2);
#endif
        air_landing_into_stairs_requests_six_with_its_speed();
        a_single_closing_request_runs_out();
        cooldown_lifetimes_and_ground_animation_extra_checks();
        controller_gate();
        joint_limit_floors();
        travel_angle_folds_the_forward_axis();
        a_bail_from_a_ledge_keeps_two_metres_a_second_upward();
#if defined(SKATE3_HAS_SKATER_DRIVES)
        ragdoll_inverse_mass_reaches_the_solver_word();
        skeleton_culling_tables();
#endif
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ERROR: %s\n", e.what());
        return 1;
    }
    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("wipeout tests passed\n");
    return 0;
}
