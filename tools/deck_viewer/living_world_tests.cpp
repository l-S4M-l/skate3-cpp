// ==== living world ==== Checks of the population's navigation and locomotion code (research/LIVING_WORLD.md "Bug pass
// 2026-11-12").
//   skate3_living_world_tests
//       the navmesh loader's tile-border bridges on a two-tile mesh built here: a walker crossing the 0.3 m gap between
//       two tiles stays on the mesh at every step (before the bridges it was put back on the tile it came from).
//       the ground a challenge's sign-up character stands on, for a locator high above it, on a slope and on stacked floors.
//   skate3_living_world_tests --stock ASSET_ROOT DB_BIG
//       the pedestrian locomotion (IntentGen + motion graph port) on the retail bank and the retail animation attributes:
//       the four animation sets load with their speed rows, clips and branch windows; the walk is an open cycle played
//       over frames / fps; a standing pedestrian told to walk 100 degrees to one side turns with a turn clip, walks and,
//       told to stop, comes to a stand through the stop clip, with no bone moving faster than a pose snap would.
#include "living_world_locomotion.hpp"
#include "living_world_nav.hpp"
#include "living_world_system.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/collision.hpp"
#include "skate3/io/long_path.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>

namespace lw = skate3::viewer::living_world;
namespace {
int failures = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    ++failures;
    std::cout << "FAIL line " << line << ": " << what << '\n';
}
#define CHECK(c) check((c), #c, __LINE__)

void signup_ground() {
    skate3::CollisionAsset asset;
    asset.name = "floors";
    // a 20 m square whose height is `y` at z = 0 and rises by `slope` along z
    const auto floor = [&](float x, float y, float slope) {
        const auto at = [&](float dx, float z) { return skate3::Vec3{x + dx, y + slope * z, z}; };
        skate3::Triangle a, b;
        a.points = {at(-10.f, -10.f), at(-10.f, 10.f), at(10.f, 10.f)};
        b.points = {at(-10.f, -10.f), at(10.f, 10.f), at(10.f, -10.f)};
        asset.triangles.push_back(a);
        asset.triangles.push_back(b);
    };
    floor(0.f, 5.f, 0.f);                                                // flat ground
    floor(50.f, 5.f, .4f);                                               // a bank
    floor(100.f, 5.f, 0.f); floor(100.f, 8.f, 0.f); floor(100.f, 11.f, 0.f); // a street, a platform over it and a roof
    const skate3::CollisionWorld world(std::move(asset));
    const auto stands = [&](float x, float y, float z) {
        lw::Mat4 place{};
        place[12] = x; place[13] = y; place[14] = z;
        return lw::System::signup_ground([&](float px, float py, float pz, float depth) -> std::optional<float> {
            if (const auto hit = world.debug_raycast({px, py, pz}, {0.f, -1.f, 0.f}, depth)) return hit->point.y;
            return std::nullopt;
        }, place);
    };
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-3f; };
    for (const float gap : {-.2f, 0.f, .4f, .99f, 1.09f, 1.402f, 2.234f}) CHECK(near(stands(1.f, 5.f + gap, 2.f), 5.f)); // photo_univ_01: 1.402 m
    CHECK(near(stands(51.f, 5.f + .4f * 3.f + 1.4f, 3.f), 5.f + .4f * 3.f)); // the slope's own height there
    CHECK(near(stands(101.f, 9.4f, 2.f), 8.f));                          // on the platform, not the street below or the roof above
    CHECK(near(stands(101.f, 6.4f, 2.f), 5.f));                          // under it, on the street
    CHECK(near(stands(300.f, 7.f, 0.f), 7.f));                           // no ground: where the locator is
}

void navmesh_bridges() {
    const auto file = std::filesystem::temp_directory_path() / "skate3_living_world_tests.s3navmesh";
    {
        skate3::io::ofstream out(file, std::ios::binary);
        const auto u32 = [&](std::uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
        const auto f32 = [&](float v) { out.write(reinterpret_cast<const char*>(&v), 4); };
        out.write("S3NAVM01", 8);
        u32(2); u32(8); u32(1);                    // polygons, vertices, links
        u32(0); u32(4u | 1u << 8);                 // tile A: 4 vertices, class 1
        u32(4); u32(4u | 1u << 8);                 // tile B
        for (const float x0 : {0.f, 4.3f}) {       // two 4 x 4 m squares, 0.3 m apart along x
            const std::array<std::array<float, 3>, 4> square{{{x0, 0.f, 0.f}, {x0 + 4.f, 0.f, 0.f}, {x0 + 4.f, 0.f, 4.f}, {x0, 0.f, 4.f}}};
            for (const auto& v : square) { f32(v[0]); f32(v[1]); f32(v[2]); }
        }
        u32(0); u32(1);                            // the cross-tile link: its portal on the midline of the gap
        f32(4.15f); f32(0.f); f32(0.5f); f32(4.15f); f32(0.f); f32(3.5f);
    }
    const auto mesh = lw::NavMesh::load(file);
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
    CHECK(mesh.bridges == 1);
    CHECK(mesh.polygons.size() == 3);
    const auto a = mesh.locate(2.f, 0.f, 2.f), gap = mesh.locate(4.15f, 0.f, 2.f), b = mesh.locate(6.3f, 0.f, 2.f);
    CHECK(a && gap && b);
    if (!a || !gap || !b) return;
    CHECK(gap->polygon == 2);
    CHECK(mesh.connected(*a, *gap));
    CHECK(mesh.connected(*gap, *b));
    CHECK(mesh.raycast(*a, *b));
    CHECK(!mesh.path(*a, *b).empty());
    std::size_t off = 0, steps = 0;
    for (float x = 2.f; x < 6.3f; x += 0.023f, ++steps) { // a walk at 1.4 m/s in 60 Hz steps
        const auto on = mesh.locate(x, 0.f, 2.f, 0.65f, 1.5f);
        if (!on || !mesh.inside(on->polygon, x, 2.f)) ++off;
    }
    CHECK(off == 0);
    // outside the bridged part of the border the gap is still off the mesh (nearest border point, not inside)
    const auto corner = mesh.locate(4.15f, 0.f, 0.2f, 0.65f, 1.5f);
    CHECK(corner && !mesh.inside(corner->polygon, 4.15f, 0.2f));
    std::cout << "living world navmesh: 1 bridge over the tile gap, " << steps << " steps across on the mesh\n";
}

void stock(const std::filesystem::path& assets_root, const std::filesystem::path& db_big) {
    lw::ClipBank bank(assets_root / "private/stock/data/anim/PedestrianSkeletonPres.abin", "PEDESTRIAN_RIG_TPOSE");
    bank.detect_lateral("NPC_WNDR_WLK_N_0_CYC");
    const auto db = skate3::assets::load_attrib_database(db_big);
    for (const char* collection : {"default", "female", "bum", "zombie"}) {
        const auto set = lw::AnimSet::load(db, collection, bank);
        CHECK(set.rows.size() >= 5);
        CHECK(set.rows.front().major == "Idle");
        CHECK(set.list("FwdWalkCyc") && set.list("FwdWalkCyc")->front().windows.size() == 3);
        for (const char* key : {"IdleBasicCyc", "Stand2Walk", "Walk2Stand", "WalkTurnR90", "StandTurnR90", "FwdChaseRunCyc", "AvoidStepLeft", "WipeoutFwdFall", "WipeoutFwdGetUp"}) {
            if (!set.list(key)) { ++failures; std::cout << "FAIL " << collection << ": no clip for " << key << '\n'; }
        }
        const auto* walk = set.row(2.4f);
        CHECK(walk && walk->major == "Walk" && walk->minor.empty());
        const auto* run = set.row(8.4f);
        CHECK(run && run->major == "ChaseRun");
        const auto* stand = set.row(0.4f);
        CHECK(stand && stand->major == "Idle");
    }
    CHECK(lw::AnimSet::load(db, "zombie", bank).list("ZombieChannel") != nullptr);
    const auto& cycle = bank.clip("NPC_WNDR_WLK_N_0_CYC");
    CHECK(bank.loop_of(cycle).open);
    CHECK(std::abs(bank.period(cycle) - static_cast<float>(cycle.frames.size()) / lw::ClipBank::fps(cycle)) < 1e-4f);

    const auto set = lw::AnimSet::load(db, "default", bank);
    std::mt19937 rng(7u);
    lw::Pedestrian actor;
    lw::Locomotion loco;
    loco.start(actor, bank, set, rng, false);
    const float dt = 1.f / 60.f, target = 100.f * 0.017453293f;
    std::set<std::string> played;
    std::vector<std::array<float, 3>> last;
    float fastest = 0.f;
    bool entered = false;
    const auto tick = [&](const lw::Locomotion::Drive& drive) {
        loco.update(actor, bank, set, rng, dt, drive);
        actor.advance(bank, dt);
        loco.rotate(actor);
        played.insert(actor.clip->name);
        entered = entered || loco.phase() == lw::Locomotion::Phase::into;
        const auto globals = bank.globals(actor.locals(bank));
        if (last.size() == globals.size())
            for (std::size_t b = 1; b < globals.size(); ++b)
                fastest = std::max(fastest, std::hypot(globals[b][12] - last[b][0], globals[b][13] - last[b][1], globals[b][14] - last[b][2]) / dt);
        last.resize(globals.size());
        for (std::size_t b = 0; b < globals.size(); ++b) last[b] = {globals[b][12], globals[b][13], globals[b][14]};
    };
    lw::Locomotion::Drive go;
    go.speed = 2.4f;
    go.has_direction = true;
    go.dx = std::sin(target);
    go.dz = std::cos(target);
    for (int k = 0; k < 480; ++k) tick(go);
    const float off = std::abs(std::remainder(target - std::atan2(actor.world[8], actor.world[10]), 6.2831853f)) * 57.29578f;
    const float walked = std::hypot(actor.world[12], actor.world[14]);
    CHECK(loco.base() == lw::Locomotion::Base::walk && loco.phase() == lw::Locomotion::Phase::cycle);
    CHECK(played.contains("NPC_WNDR_STND2WLK_R_90_N")); // the start-with-a-turn clip (Walk.WalkInto with a 90 degree turn intent)
    CHECK(entered);
    CHECK(off < 5.f);
    CHECK(walked > 4.f);
    lw::Locomotion::Drive stop;
    stop.speed = 0.4f;
    for (int k = 0; k < 300; ++k) tick(stop);
    CHECK(loco.standing());
    CHECK(played.contains("NPC_WNDR_WLK2STND_N_0_N"));
    CHECK(played.contains("NPC_WNDR_WLK_N_0_CYC"));
    CHECK(fastest < 9.f);
    std::cout << "living world locomotion: turned to within " << off << " deg, walked " << walked << " m, stood; fastest bone " << fastest << " m/s; clips";
    for (const auto& name : played) std::cout << ' ' << name;
    std::cout << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 4 && std::string(argv[1]) == "--stock") stock(argv[2], argv[3]);
        else if (argc == 1) { signup_ground(); navmesh_bridges(); }
        else { std::cout << "usage: skate3_living_world_tests [--stock ASSET_ROOT DB_BIG]\n"; return 2; }
    } catch (const std::exception& e) {
        std::cout << "FAIL: " << e.what() << '\n';
        return 1;
    }
    if (failures) { std::cout << failures << " check(s) failed\n"; return 1; }
    std::cout << "PASS\n";
    return 0;
}
