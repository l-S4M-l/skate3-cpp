// Regression test of the placed props' DMO-DMO contacts (viewer/examples/dmo_physics.hpp): no game data and no timing.
// TU3 gathers one job's object-object rows in a TempContactBuffer with deferred reduction (82763EE0 Run r8 = 1, 8277A508): at most
// 4 rows per coplanar group for each hull box of the first object. Without it four touching kicker ramps (15 hull boxes each) kept
// over a thousand rows, more than a 60 Hz step can solve.
#include "dmo_physics.hpp"

#include <cstdio>

namespace {
namespace D = dmo_physics;
int failures = 0;
void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) ++failures; }

void configure() { // the deck profile's simulation block and pair settings (settings::configure reads them from the user's game files)
    auto& s = D::settings;
    s.simulation[37] = D::uw(-9.8f);
    s.simulation[40] = 0x3C888889u; // dt 1/60
    s.simulation[41] = 0x426FFFFFu; // 60 Hz
    s.simulation[42] = 2u;          // CoolDown
    s.simulation[43] = D::uw(0.00001f);
    s.padding = 0x3D4CCCCDu; s.maximum_separation = 0x3F000000u; s.normal_threshold = 0x34000000u; s.bend = 0x3F7FBE77u;
    s.epsilon = 0x3C23D70Au; s.face_tolerance = 0x3F7FF62Bu; s.edgeless_tolerance = 0x3F800000u;
    s.world_material = {0u, 0u, D::uw(1.f)};
    s.ready = true;
}
D::Shape shape_of(std::vector<D::Box> boxes, float mass, std::array<float, 3> half) {
    D::Shape s;
    s.mass = mass;
    s.principal = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    const float x = half[0] * half[0], y = half[1] * half[1], z = half[2] * half[2];
    s.inverse_inertia = {3.f / (mass * (y + z)), 3.f / (mass * (x + z)), 3.f / (mass * (x + y))};
    s.spherical = 1.f / std::min({s.inverse_inertia[0], s.inverse_inertia[1], s.inverse_inertia[2]});
    s.boxes = std::move(boxes);
    s.material = {D::uw(.6f), D::uw(.5f), D::uw(.1f)};
    return s;
}
D::Box box(D::V3 centre, std::array<float, 3> half, double pitch = 0.0) {
    D::Box b;
    b.centre = centre;
    b.half = half;
    const double c = std::cos(pitch), s = std::sin(pitch);
    b.axes = {{{1, 0, 0}, {0, c, -s}, {0, s, c}}};
    return b;
}
D::Shape crate() { return shape_of({box({0, 0, 0}, {.5f, .5f, .5f})}, 100.f, {.5f, .5f, .5f}); }
D::Shape ramp() { // a kicker as the game builds one: a thin base plate and slices tilted along the curve, all of the full width
    std::vector<D::Box> boxes{box({0, -.29, 0}, {.932f, .01f, 1.2f})};
    for (int k = 0; k < 14; ++k) {
        const double t = k / 13.0;
        boxes.push_back(box({0, -.28 + .5 * t * t, -1.1 + 2.2 * t}, {.932f, .01f + .1f * static_cast<float>(t), .2f}, -.6 * t));
    }
    return shape_of(std::move(boxes), 150.f, {.932f, .3f, 1.2f});
}
skate3::assets::ParkRows at(float x, float y, float z) { return {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {x, y, z}}}; }
skate3::CollisionWorld floor() {
    skate3::CollisionAsset asset;
    asset.name = "floor";
    skate3::Triangle t;
    t.points = {skate3::Vec3{-100, 0, -100}, skate3::Vec3{0, 0, 100}, skate3::Vec3{100, 0, -100}};
    t.one_sided = true; t.has_edges = true; t.edges = {0x20, 0x20, 0x20};
    asset.triangles = {t};
    return skate3::CollisionWorld(std::move(asset));
}
std::size_t object_rows(const skate3::CollisionWorld& world) { // the DMO-DMO rows the pool would solve now (generate changes no pose)
    const auto n = static_cast<std::uint32_t>(D::bodies.size());
    std::size_t rows = 0;
    for (const auto& c : D::generate(world, 0u, n, nullptr).pool) if (c.words[3] != n && c.words[7] != n) ++rows;
    return rows;
}
float x_of(std::size_t i) { return D::rows_of(D::bodies[i])[3][0]; }
float y_of(std::size_t i) { return D::rows_of(D::bodies[i])[3][1]; }
}

int main() {
    configure();
    const auto world = floor();

    std::vector<D::Box> planks; // eight planks of one face against a block's face: one coplanar group for the block's box
    for (int k = 0; k < 8; ++k) planks.push_back(box({0, -.4375 + .125 * k, 0}, {.5f, .0625f, .5f}));
    D::add(1, "block", at(0.f, .5f, 0.f), crate());
    D::add(2, "planks", at(1.f, .5f, 0.f), shape_of(std::move(planks), 100.f, {.5f, .5f, .5f}));
    const auto group = object_rows(world);
    std::printf("     a block against eight planks: %zu object rows\n", group);
    check(group > 0 && group <= 4u, "a coplanar group keeps at most 4 rows");

    D::bodies.clear();
    const auto kicker = ramp();
    for (std::uint64_t i = 0; i < 4; ++i) D::add(i + 1, "ramp", at(1.86f * static_cast<float>(i), .3f, 0.f), kicker, true);
    D::thaw(D::bodies[0]); // the skater touches one of four sleeping, touching ramps
    D::step(world);
    check(!D::frozen(D::bodies[1]), "an awake ramp still wakes the sleeping ramp it touches");
    std::size_t most = 0;
    for (int k = 0; k < 60; ++k) { D::step(world); most = std::max(most, object_rows(world)); }
    std::printf("     four touching ramps: at most %zu object rows a step\n", most);
    check(most > 0 && most <= 500u, "the touching ramps stay within a solvable number of rows");
    float drift = 0.f;
    for (std::size_t i = 0; i < 4; ++i) drift = std::max({drift, std::fabs(x_of(i) - 1.86f * static_cast<float>(i)), std::fabs(y_of(i) - .3f)});
    std::printf("     largest drift %.4f m\n", drift);
    check(drift < .05f, "the ramps keep their places");

    D::bodies.clear();
    D::add(1, "crate", at(0.f, .5f, 0.f), crate(), true);
    D::add(2, "crate", at(1.3f, .5f, 0.f), crate(), true);
    D::thaw(D::bodies[0]);
    D::bodies[0].body[8] = D::uw(4.f);
    for (int k = 0; k < 60; ++k) D::step(world);
    std::printf("     pushed crate at %.3f, the other at %.3f\n", x_of(0), x_of(1));
    check(x_of(1) > 1.4f, "a moving crate pushes a sleeping one");
    check(x_of(1) - x_of(0) > .98f, "the crates do not pass through each other");

    D::bodies.clear();
    D::add(1, "crate", at(0.f, .5f, 0.f), crate());
    D::add(2, "crate", at(.1f, 1.52f, 0.f), crate());
    for (int k = 0; k < 180; ++k) D::step(world);
    std::printf("     stacked crates at %.3f and %.3f m\n", y_of(0), y_of(1));
    check(std::fabs(y_of(0) - .5f) < .03f && std::fabs(y_of(1) - 1.5f) < .06f, "a crate rests on another");
    std::printf("%s\n", failures ? "FAILED" : "ALL PASSED");
    return failures ? 1 : 0;
}
