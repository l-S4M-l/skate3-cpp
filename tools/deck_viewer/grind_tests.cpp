// grind_vs_rust: replays the private Rust grind recording
// (research/private/grind-ref-stage, see its src/cases.rs) through the C++
// port (grind_world / grind_core / grind_game / grind_state) and requires
// every output word to be equal.
//   skate3_grind_tests TRACE.txt DB.BIG UNIVERSITY.skate
// Exits 0 (skip) when the private trace, db.big or the University package is absent.
// Always runs the data-free park-grind and grind-friction checks first; with a fourth argument (the user's TU3 image,
// tu3-mapped.bin) the friction check also reads TU3's own material table and constants (research/GRIND_FRICTION.md).
#include "grind_state.hpp"
#include "skate3/deck_lab.hpp"
#include "skate3/anim/stock_collections.hpp"
#include "skate3/assets/skate_map.hpp"
#include "skate3/collision.hpp"
#include <bit>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {
using namespace skate3;
using namespace skate3::viewer::reference;
using namespace skate3::viewer::reference::grind;
namespace tr = skate3::viewer::reference::trajectory;

std::uint32_t fw(float v) { return std::bit_cast<std::uint32_t>(v); }
float wf(std::uint32_t w) { return std::bit_cast<float>(w); }

struct Reader {
    const std::vector<std::uint32_t>& w;
    std::size_t at = 0;
    std::uint32_t u() {
        if (at >= w.size()) throw std::runtime_error("Truncated record");
        return w[at++];
    }
    float f() { return wf(u()); }
    bool b() { return u() != 0; }
    V v() { return {f(), f(), f(), f()}; }
    Frame4 frame() { return {v(), v(), v(), v()}; }
    std::uint64_t u64() { const std::uint64_t hi = u(); return (hi << 32) | u(); }
    std::optional<V> opt_v() { const bool present = b(); const V x = v(); return present ? std::optional<V>(x) : std::nullopt; }
    std::vector<std::uint32_t> rest() { return {w.begin() + static_cast<std::ptrdiff_t>(at), w.end()}; }
};
struct Words {
    std::vector<std::uint32_t> w;
    Words& u(std::uint32_t x) { w.push_back(x); return *this; }
    Words& f(float x) { w.push_back(fw(x)); return *this; }
    Words& b(bool x) { w.push_back(x ? 1u : 0u); return *this; }
    Words& v(const V& x) { for (float y : x) f(y); return *this; }
    Words& frame(const Frame4& m) { for (const V& c : m) v(c); return *this; }
    Words& u64(std::uint64_t x) { u(static_cast<std::uint32_t>(x >> 32)); u(static_cast<std::uint32_t>(x)); return *this; }
    Words& opt_v(const std::optional<V>& x) { if (x) { u(1); v(*x); } else { u(0); v(V{}); } return *this; }
};

struct Stats {
    std::map<std::string, std::pair<std::size_t, std::size_t>> records; // tag -> (records, words)
    std::size_t mismatches = 0, reported = 0;
};
void compare(Stats& s, const std::string& tag, const std::vector<std::uint32_t>& expected, const std::vector<std::uint32_t>& actual,
             std::size_t record) {
    auto& r = s.records[tag];
    ++r.first;
    r.second += expected.size();
    if (expected == actual) return;
    ++s.mismatches;
    if (s.reported++ < 15) {
        std::size_t first = 0;
        while (first < expected.size() && first < actual.size() && expected[first] == actual[first]) ++first;
        std::cerr << "MISMATCH " << tag << " record " << record << " word " << first << " of " << expected.size() << " (c++ "
                  << actual.size() << "):";
        for (std::size_t i = first; i < std::min<std::size_t>(first + 6, std::max(expected.size(), actual.size())); ++i) {
            char buffer[48];
            std::snprintf(buffer, sizeof buffer, " [%zu] %08x/%08x", i, i < expected.size() ? expected[i] : 0u, i < actual.size() ? actual[i] : 0u);
            std::cerr << buffer;
        }
        std::cerr << "\n";
    }
}

void prim(Words& w, const Primitive& p) { w.v(p.start).v(p.end).u64(p.owner); }
Primitive read_prim(Reader& r) { Primitive p; p.start = r.v(); p.end = r.v(); p.owner = r.u64(); return p; }
void fields(Words& w, const GrindInvestigationFields& f) {
    for (const V& v : {f.tangent_1104, f.point_1120, f.direction_1136, f.normal_1152, f.target_up_1168, f.entry_velocity_1184,
                       f.front_contact_1200, f.rear_contact_1216, f.vector_1232})
        w.v(v);
    w.u(f.family_1248).u(f.entry_kind_1252).v(f.primitive_start_1264).v(f.primitive_end_1280);
    if (f.owner_1296) w.u(1).u64(*f.owner_1296); else w.u(0).u(0).u(0);
    w.u(f.primitive_flags_1300).v(f.second_start_1312).v(f.second_end_1328);
    if (f.second_owner_1344) w.u(1).u64(*f.second_owner_1344); else w.u(0).u(0).u(0);
    w.u(f.second_flags_1348).v(f.center_1360).v(f.far_points_1376_1392[0]).v(f.far_points_1376_1392[1]).v(f.upmost_normal_1408)
        .v(f.surface_direction_1424).v(f.high_side_1440).f(f.normal_limits_1456_1460[0]).f(f.normal_limits_1456_1460[1])
        .u(f.geometry_kind_1464).u(f.audio_surface_1468).u(f.physics_surface_1472).u(f.geometry_flags_1476).b(f.valid_1488)
        .f(f.impact_speed_1492).f(f.friction_1496).f(f.exit_lean_1500).f(f.yaw_1504).f(f.pitch_1508).f(f.gravity_relief_1512)
        .u(f.flags_1516);
}
void surface_words(Words& w, const GrindSurface& s) {
    w.v(s.center).v(s.far_points[0]).v(s.far_points[1]).v(s.upmost_normal).v(s.direction).v(s.high_side).f(s.normal_limits[0])
        .f(s.normal_limits[1]).u(static_cast<std::uint32_t>(s.kind)).u(s.audio_surface).u(s.physics_surface).u(s.flags)
        .v(s.tilted_upmost_normal);
}
void landing_words(Words& w, const V& up, const LandingOrientation& o) {
    w.v(up).u(static_cast<std::uint32_t>(o.kind)).b(o.garbage).v(o.boardslide_dir).v(o.tipslide_dir).v(o.backslash_dir).v(o.high_side);
}
tr::Prediction read_prediction(Reader& r) {
    tr::Prediction p;
    p.request.trajectory.position = r.v();
    p.request.trajectory.velocity = r.v();
    p.request.trajectory.acceleration = r.v();
    p.request.trajectory.duration = r.f();
    p.request.radius = r.f();
    p.request.start_error = r.f();
    p.request.end_error = r.f();
    auto& q = p.result;
    q.contact_position = r.v();
    q.contact_normal = r.v();
    q.landing_normal = r.v();
    q.contact_time = r.f();
    q.contact_transform = r.frame();
    q.contact_frame = static_cast<std::int32_t>(r.u());
    q.surface = r.u();
    q.geometry = r.u();
    return p;
}
void prediction_words(Words& w, const tr::Prediction& p) {
    const auto& t = p.request.trajectory;
    w.v(t.position).v(t.velocity).v(t.acceleration).f(t.duration).f(p.request.radius).f(p.request.start_error).f(p.request.end_error);
    const auto& q = p.result;
    w.v(q.contact_position).v(q.contact_normal).v(q.landing_normal).f(q.contact_time).frame(q.contact_transform)
        .u(static_cast<std::uint32_t>(q.contact_frame)).u(q.surface).u(q.geometry);
}
Jumper read_jumper(Reader& r) {
    Jumper j;
    j.launched = r.b(); j.cooldown = r.u(); j.family = r.u(); j.energy = r.f(); j.geometry.geometry_kind = r.u();
    j.geometry.high_side = r.v(); j.geometry.normal = r.v(); j.geometry.direction = r.v(); j.geometry.upmost = r.v(); j.geometry.point = r.v();
    return j;
}
void jumper_words(Words& w, const Jumper& j) {
    w.b(j.launched).u(j.cooldown).u(j.family).f(j.energy).u(j.geometry.geometry_kind).v(j.geometry.high_side).v(j.geometry.normal)
        .v(j.geometry.direction).v(j.geometry.upmost).v(j.geometry.point);
}

int run(const std::filesystem::path& trace, const std::filesystem::path& db, const std::filesystem::path& university) {
    std::ifstream file(trace);
    std::string line;
    std::getline(file, line);
    if (line != "GRINDREF 1") throw std::runtime_error("Unexpected trace header: " + line);
    const auto collections = anim::StockCollections::load(db);
    const ManagerSettings manager_settings = ManagerSettings::load(collections);
    const RuntimeSettings runtime_settings = RuntimeSettings::load(collections);
    const TrajectoryGrindSettings evaluator = TrajectoryGrindSettings::load(collections);
    std::cout << "Loading " << university.string() << "\n";
    assets::SkateLoadOptions options;
    options.decode_textures = false;
    const auto map = assets::load_skate_map(university, options);
    const StaticProvider provider = StaticProvider::from_map(map.rails, map.extensions);
    std::cout << "provider: " << map.rails.size() << " rails, " << provider.primitives().size() << " primitives, "
              << provider.asset_count() << " source sections\n";
    Stats stats;
    std::size_t record = 0, primitive_index = 0;
    std::unique_ptr<CollisionWorld> world;
    std::unique_ptr<tr::TrajectoryWorld> trajectory_world;
    std::vector<std::size_t> nearby;
    std::optional<GrindInputState> manager;
    std::optional<Chromosome> chromosome;
    GrindCamera camera;
    V cam_direction{}, cam_target{};
    // The grind states over a recording board (encoding of the harness mirror.rs Op).
    std::optional<GrindRuntime> runtime;
    Jumper runtime_jumper;
    Words ops;
    std::size_t op_count = 0;
    GrindBoard recording;
    recording.apply_world_force = [&](const V& force, const V& point) { ++op_count; ops.u(0).v(force).v(point); };
    recording.set_hook_transform = [&](const Frame4& m) { ++op_count; ops.u(1).frame(m); };
    recording.enable_angular_only = [&] { ++op_count; ops.u(2); };
    recording.disable_animation = [&] { ++op_count; ops.u(3); };
    recording.set_velocity_all = [&](const V& v) { ++op_count; ops.u(4).v(v); };
    recording.set_deck_angular_drag = [&](float d) { ++op_count; ops.u(5).f(d); };
    recording.set_wheel_angular_drag = [&](std::size_t w, float d) { ++op_count; ops.u(6).u(static_cast<std::uint32_t>(w)).f(d); };
    recording.set_feet_collision_disabled = [&](bool b) { ++op_count; ops.u(7).b(b); };
    recording.request_wipeout = [&](std::size_t reason) { ++op_count; ops.u(8).u(static_cast<std::uint32_t>(reason)); };
    while (std::getline(file, line)) {
        if (line == "END") break;
        std::istringstream in(line);
        std::string tag;
        std::size_t n{};
        in >> tag >> n;
        if (tag == "WORLD") {
            CollisionAsset asset;
            std::getline(file, line); // CROP
            for (std::size_t i = 0; i < n; ++i) {
                std::getline(file, line);
                std::istringstream t(line);
                std::string skip;
                std::size_t count{};
                t >> skip >> count;
                std::array<std::uint32_t, 10> w{};
                for (auto& x : w) { std::string s; t >> s; x = static_cast<std::uint32_t>(std::stoul(s, nullptr, 16)); }
                Triangle tri;
                for (int k = 0; k < 3; ++k) tri.points[k] = Vec3{wf(w[3 * k]), wf(w[3 * k + 1]), wf(w[3 * k + 2])};
                tri.surface = static_cast<std::uint16_t>(w[9]);
                tri.has_surface = true;
                asset.triangles.push_back(tri);
            }
            world = std::make_unique<CollisionWorld>(std::move(asset));
            trajectory_world = std::make_unique<tr::TrajectoryWorld>(*world);
            continue;
        }
        std::vector<std::uint32_t> words;
        words.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            std::string s;
            in >> s;
            words.push_back(static_cast<std::uint32_t>(std::stoul(s, nullptr, 16)));
        }
        ++record;
        Reader r{words};
        Words out;
        if (tag == "SETTINGS_MANAGER") {
            const auto& s = manager_settings;
            for (const auto* g : {&s.friction, &s.slope_threshold, &s.vertical_help, &s.gravity_vertical, &s.gravity_linear}) {
                for (float x : g->x) out.f(x);
                for (float x : g->y) out.f(x);
            }
            for (float x : s.exit_lean.x) out.f(x);
            for (float x : s.exit_lean.y) out.f(x);
            out.f(s.truck_to_wheel).f(s.deck_to_truck).f(s.test_above).f(s.test_below).f(s.max_impact);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "SETTINGS_RUNTIME") {
            compare(stats, tag, words, runtime_settings.words(), record);
        } else if (tag == "PRIM") {
            if (primitive_index >= provider.primitives().size()) throw std::runtime_error("More PRIM records than C++ primitives");
            const auto* m = provider.metadata(primitive_index);
            prim(out, provider.primitives()[primitive_index]);
            out.u64(m->spline_guids[0]).u64(m->spline_guids[1]).u(m->segment_index).u(m->flags);
            ++primitive_index;
            compare(stats, tag, words, out.w, record);
        } else if (tag == "QUERY") {
            std::array<float, 3> min{r.f(), r.f(), r.f()}, max{r.f(), r.f(), r.f()};
            for (float x : min) out.f(x);
            for (float x : max) out.f(x);
            const auto indices = provider.query(min, max);
            out.u(static_cast<std::uint32_t>(indices.size()));
            for (const std::size_t i : indices) out.u(static_cast<std::uint32_t>(i));
            compare(stats, tag, words, out.w, record);
        } else if (tag == "SURF") {
            InvestigationInput input;
            input.start = r.v(); input.end = r.v(); input.reference = r.v(); input.optional_probe = r.opt_v();
            input.deck_center_to_truck = r.f();
            const V takeoff = r.v();
            out.v(input.start).v(input.end).v(input.reference).opt_v(input.optional_probe).f(input.deck_center_to_truck).v(takeoff);
            out.b(prepare_surface(input).has_value());
            const GrindSurface s = investigate_surface(input, [&](std::size_t i, const Probe& p) { return surface_probe(*trajectory_world, i, p); });
            surface_words(out, s);
            LandingOrientation o{GeometryType::Impossible, false, {}, {}, {}, {}};
            V up{};
            update_landing_orientation(&s, takeoff, input.reference, up, o);
            landing_words(out, up, o);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "EVALSEQ") {
            nearby.clear();
        } else if (tag == "EVAL") {
            const bool acquire = r.b();
            const float lock = r.f();
            GrindContext context{r.v(), r.v()};
            tr::Prediction p = read_prediction(r);
            out.b(acquire).f(lock).v(context.board_position).v(context.body_position);
            prediction_words(out, p);
            const auto e = evaluator.evaluate(p, acquire, *trajectory_world, provider, nearby, lock, context);
            if (e.target) {
                out.u(1);
                prim(out, e.target->edge);
                out.u(static_cast<std::uint32_t>(e.target->provider_index)).u(e.target->primitive_flags);
                landing_words(out, V{}, e.target->orientation);
                out.v(e.target->point).v(e.target->vertical_normal);
            } else {
                out.u(0);
            }
            out.f(e.score).f(e.distance);
            if (e.effective_lock_distance) out.u(1).f(*e.effective_lock_distance); else out.u(0).f(0.f);
            out.f(e.penalty_domain);
            prediction_words(out, p);
            out.u(static_cast<std::uint32_t>(nearby.size()));
            for (const std::size_t i : nearby) out.u(static_cast<std::uint32_t>(i));
            compare(stats, tag, words, out.w, record);
        } else if (tag == "MGRSEQ") {
            manager.emplace(manager_settings);
        } else if (tag == "MGR") {
            ManagerProcessed p;
            p.state_2504 = r.u(); p.state_2508 = r.u(); p.category_2512 = r.u(); p.flags_2468 = r.u(); p.flags_2472 = r.u();
            p.flags_2476 = r.u(); p.flags_2484 = r.u(); p.flags_2488 = r.u(); p.speed_2652 = r.f(); p.velocity_400 = r.v();
            p.wheel_count_2556 = static_cast<std::int32_t>(r.u()); p.grind_words_2532_2536 = {r.u(), r.u()};
            p.timestep_2604 = r.f(); p.state_timer_2664 = r.f(); p.ground_normal_464 = r.v(); p.up_544 = r.v(); p.com_velocity_608 = r.v();
            ManagerContext c;
            c.board = r.frame(); c.air_counter = static_cast<std::int32_t>(r.u()); c.tip_state = r.u(); c.air_targeting_grind_9653 = r.b();
            c.balance_2720 = r.f(); c.translation_2796 = r.f(); c.stability_nudge_2800 = r.f(); c.up_down_2804 = r.f();
            c.grab_min_height_2808 = r.f();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            std::optional<MaterialMode> mode;
            ManagerHost host;
            host.apply_material_mode = [&](MaterialMode m) { mode = m; };
            host.surface_probe = [&](std::size_t i, const Probe& probe) { return surface_probe(*trajectory_world, i, probe); };
            host.force_exit_line = [&](const V& a, const V& b) { return force_exit_line(*trajectory_world, a, b); };
            auto pending = manager->pre_update(p, provider, c, host);
            out.u(!mode ? 9u : *mode == MaterialMode::Unchanged ? 0u : *mode == MaterialMode::Standard ? 1u : 2u);
            fields(out, manager->investigation);
            const auto result = manager->post_update(p, std::move(pending), c, host);
            out.u(p.flags_2468).u(p.flags_2476);
            fields(out, p.grind);
            out.u(static_cast<std::uint32_t>(result.wipeout_reasons.size()));
            for (const std::size_t x : result.wipeout_reasons) out.u(static_cast<std::uint32_t>(x));
            const auto& o = result.observation;
            out.v(o.geometry.point_1120).v(o.geometry.direction_1136).v(o.geometry.normal_1152).v(o.geometry.target_up_1168)
                .v(o.geometry.primitive_start_1264).v(o.geometry.primitive_end_1280);
            if (o.geometry.spline_guids_1296) out.u(1).u64((*o.geometry.spline_guids_1296)[0]).u64((*o.geometry.spline_guids_1296)[1]);
            else out.u(0).u(0).u(0).u(0).u(0);
            out.v(o.geometry.upmost_normal_1408).v(o.geometry.high_side_1440).u(o.geometry.kind_1464).u(o.geometry.flags_1476)
                .f(o.geometry.impact_speed_1492).u(o.surface.audio_surface_1468).u(o.surface.material_1472)
                .f(o.surface.friction_vs_time_1496).f(o.surface.reckon_blend_selector_1500).f(o.surface.gravity_relief_1512)
                .u(o.control.flags_1516).u(o.control.flags_2488).f(o.control.translation_2796).f(o.control.balance_2800)
                .u(o.engagement.kind_1248);
            for (const auto x : manager->state_words()) out.u(x);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "LPIN") {
            const Frame4 board = r.frame();
            const V point = r.v(), across = r.v(), velocity = r.v();
            const float strength = r.f(), fo = r.f(), uo = r.f();
            const bool selected = r.b();
            const float slope = r.f();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            out.opt_v(forces::lateral_pin(board, point, across, velocity, strength, fo, uo, selected, slope));
            compare(stats, tag, words, out.w, record);
        } else if (tag == "SUPPORT") {
            const V velocity = r.v(), normal = r.v(), support = r.v();
            const float tm = r.f();
            const bool flagged = r.b();
            const float sm = r.f();
            const std::uint32_t kind = r.u();
            const std::array<float, 3> strengths{r.f(), r.f(), r.f()};
            const std::uint32_t material = r.u();
            const float relief = r.f();
            PointGraph<4> graph;
            graph.x = {-1.f, -0.2f, 0.4f, 1.f};
            graph.y = {r.f(), r.f(), r.f(), r.f()};
            const float angle = r.f(), pitch = r.f();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            out.v(forces::friction(velocity, normal, support, tm, flagged, sm, kind, strengths));
            out.b(forces::friction_applies(velocity, normal));
            out.f(forces::material_multiplier(material));
            out.f(forces::pin_slope(normal, support, relief, graph));
            out.opt_v(forces::pin(normal, relief));
            out.opt_v(forces::coping(support, velocity, relief));
            out.opt_v(forces::exit_lean(normal, angle, graph));
            out.v(forces::truck_compensation(normal, pitch));
            compare(stats, tag, words, out.w, record);
        } else if (tag == "ORIENT") {
            const std::uint32_t family = r.u();
            forces::OrientationInput i;
            i.board = r.frame(); i.direction = r.v(); i.normal = r.v(); i.point = r.v(); i.yaw_1504 = r.f(); i.pitch_1508 = r.f();
            i.switched = r.b();
            const std::array<std::uint32_t, 3> samples{r.u(), r.u(), r.u()};
            const float speed = r.f();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            if (family > 5) {
                bool threw = false;
                try { (void)forces::orientation_target(family, i); } catch (const std::runtime_error&) { threw = true; }
                out.u(threw ? 0u : 99u);
            } else {
                const auto t = forces::orientation_target(family, i);
                out.u(1).frame(t.frame).f(t.noise_amount);
                const Frame4 blended = forces::orientation_blend(i.board, t.frame);
                out.frame(blended);
                out.frame(forces::noise_apply(blended, speed, std::fmax(t.noise_amount, 0.09f), samples));
                const auto a = forces::noise_angles(speed, t.noise_amount, samples);
                out.f(a[0]).f(a[1]).f(a[2]);
            }
            compare(stats, tag, words, out.w, record);
        } else if (tag == "INTERP") {
            const Frame4 a = r.frame(), b = r.frame();
            const float weight = r.f();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            const auto [frame, angle] = interpolate_native(a, b, weight);
            out.frame(frame).f(angle);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "SLIDE") {
            const bool dark = r.b();
            forces::SlideInput i;
            i.position = r.v(); i.point = r.v(); i.direction = r.v(); i.across = r.v(); i.velocity = r.v();
            i.translation_2796 = r.f(); i.total_mass_2660 = r.f(); i.update_frequency = r.f(); i.preparing_jump = r.b(); i.geometry_kind = r.u();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            const auto list = forces::slide_control(dark ? forces::Slide::Darkslide : forces::Slide::Boardslide, i);
            out.u(static_cast<std::uint32_t>(list.size()));
            for (const V& x : list) out.v(x);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "RELEASE") {
            forces::ReleaseInput i;
            i.position = r.v(); i.point = r.v(); i.across = r.v(); i.normal = r.v(); i.velocity = r.v(); i.geometry_kind = r.u();
            i.high_side = r.v(); i.force_across = r.b(); i.enable_lift = r.b(); i.strength = r.f(); i.speed_limit = r.f(); i.lift = r.f();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            out.opt_v(forces::release_force(i));
            compare(stats, tag, words, out.w, record);
        } else if (tag == "LAUNCH") {
            const Jumper j = read_jumper(r);
            forces::LaunchInput i;
            i.velocity_400 = r.v(); i.position_112 = r.v(); i.current_point_1120 = r.v(); i.balance_2800 = r.f();
            i.geometry_side_jump = r.f(); i.vertical_jump = r.f();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            const auto o = forces::launch(j, i);
            out.v(o.velocity);
            jumper_words(out, o.jumper);
            out.u(o.flags_2476_to_or);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "WFORCE") {
            research::BodyWords body{};
            const V position = r.v(), full = r.v(), split = r.v(), force_acceleration = r.v(), torque_acceleration = r.v();
            const std::uint32_t cool_down = r.u();
            const float inverse_mass = r.f();
            const V force = r.v(), point = r.v();
            for (unsigned k = 0; k < 4; ++k) {
                body[4 + k] = fw(position[k]); body[28 + k] = fw(full[k]); body[32 + k] = fw(split[k]);
                body[36 + k] = fw(force_acceleration[k]); body[40 + k] = fw(torque_acceleration[k]);
            }
            body[43] = cool_down;
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            research::accumulate_world_force(body, fw(inverse_mass), Vec3{force[0], force[1], force[2]}, Vec3{point[0], point[1], point[2]});
            for (unsigned k = 0; k < 3; ++k) out.u(body[36 + k]);
            for (unsigned k = 0; k < 3; ++k) out.u(body[40 + k]);
            out.u(body[43]);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "RTSEQ") {
            const std::uint32_t state = r.u();
            const Frame4 deck = r.frame();
            runtime.emplace(runtime_settings);
            runtime_jumper = Jumper{};
            out.u(state).frame(deck);
            ops.w.clear();
            op_count = 0;
            runtime->enter(state, deck, recording);
            out.u(static_cast<std::uint32_t>(op_count)).w.insert(out.w.end(), ops.w.begin(), ops.w.end());
            ops.w.clear();
            op_count = 0;
            compare(stats, tag, words, out.w, record);
        } else if (tag == "RT") {
            GrindTickInput t;
            ManagerProcessed p;
            t.deck = r.frame(); t.effective_forward = r.v(); t.total_mass_2660 = r.f(); t.update_frequency = r.f();
            p.flags_2468 = r.u(); p.flags_2472 = r.u(); p.flags_2476 = r.u(); p.flags_2484 = r.u(); p.speed_2652 = r.f();
            p.velocity_400 = r.v(); p.up_544 = r.v(); p.grind.point_1120 = r.v(); p.grind.geometry_kind_1464 = r.u();
            p.grind.flags_1516 = r.u(); p.grind.entry_velocity_1184 = r.v(); p.grind.yaw_1504 = r.f(); p.grind.pitch_1508 = r.f();
            t.state_variant_2528 = r.u(); t.jump_strength = r.f(); t.stability_nudge_2800 = r.f();
            for (auto& c : t.wheel_contacts) c = r.b();
            ManagerObservation m;
            m.geometry.point_1120 = r.v(); m.geometry.direction_1136 = r.v(); m.geometry.normal_1152 = r.v(); m.geometry.target_up_1168 = r.v();
            m.geometry.primitive_start_1264 = r.v(); m.geometry.primitive_end_1280 = r.v();
            { const bool has = r.b(); const std::array<std::uint64_t, 2> g{r.u64(), r.u64()}; if (has) m.geometry.spline_guids_1296 = g; }
            m.geometry.upmost_normal_1408 = r.v(); m.geometry.high_side_1440 = r.v(); m.geometry.kind_1464 = r.u();
            m.geometry.flags_1476 = r.u(); m.geometry.impact_speed_1492 = r.f();
            m.surface.audio_surface_1468 = r.u(); m.surface.material_1472 = r.u(); m.surface.friction_vs_time_1496 = r.f();
            m.surface.reckon_blend_selector_1500 = r.f(); m.surface.gravity_relief_1512 = r.f();
            m.control.flags_1516 = r.u(); m.control.flags_2488 = r.u(); m.control.translation_2796 = r.f(); m.control.balance_2800 = r.f();
            m.engagement.kind_1248 = r.u();
            runtime_jumper = read_jumper(r);
            t.processed = &p;
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            std::uint32_t flags_2476 = p.flags_2476;
            ops.w.clear();
            op_count = 0;
            const auto result = runtime->advance(t, m, runtime_jumper, flags_2476, recording);
            if (result.reckoning) out.u(1).v(result.reckoning->normal).v(result.reckoning->heading).f(result.reckoning->smoothing).b(result.reckoning->reverse_stance);
            else out.u(0);
            out.opt_v(result.prediction_velocity).b(result.jumped_now).b(result.ground_skeleton).b(result.animated_skeleton_target)
                .opt_v(result.launched_velocity);
            out.u(static_cast<std::uint32_t>(op_count)).w.insert(out.w.end(), ops.w.begin(), ops.w.end());
            jumper_words(out, runtime_jumper);
            out.u(flags_2476);
            GrindOutputFields f;
            const auto fx = runtime->fill(m, f);
            out.opt_v(fx.air_jump_velocity_128);
            out.v(f.direction_0).v(f.point_16).v(f.normal_32).v(f.across_48).f(f.crouch_132).u(f.words_136_140[0]).u(f.words_136_140[1])
                .u(f.trick_out_240).u(f.leaving_317).u(f.flag_318).u(f.dropping_in_324).u(f.tipslide_325).u(f.tipslide_326);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "RTEXIT") {
            ops.w.clear();
            op_count = 0;
            runtime->exit(recording);
            out.u(static_cast<std::uint32_t>(op_count)).w.insert(out.w.end(), ops.w.begin(), ops.w.end());
            compare(stats, tag, words, out.w, record);
        } else if (tag == "RNG") {
            OrientationRandom random;
            for (std::size_t i = 0; i < 400; ++i) for (const auto d : random.take_three()) out.u(d);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "NAME") {
            const std::uint32_t i = r.u();
            const std::array<std::uint32_t, 6> c{i / 192 % 2, i / 96 % 2, i / 48 % 2, i / 24 % 2, i / 6 % 4, i % 6};
            const auto name = lookup_grind_name(c);
            out.u(i).u(static_cast<std::uint32_t>(name->skating_id)).u(static_cast<std::uint32_t>(name->scorable_id));
            for (const auto x : anim::encode_name(name->attribute).words) out.u(x);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "CHROMOSEQ") {
            chromosome.emplace();
        } else if (tag == "CHROMO") {
            ChromosomeInput i;
            i.category = r.u(); i.grinding_316 = r.b(); i.air_event_439 = r.b();
            const std::uint32_t family = r.u();
            if (family != 0xFFFFFFFFu) i.family = static_cast<Family>(family);
            i.basic_right_0 = r.v(); i.basic_forward_32 = r.v(); i.basic_position_48 = r.v(); i.basic_location_axis_96 = r.v();
            i.basic_twist_axis_128 = r.v(); i.basic_location_position_144 = r.v(); i.feet_256_272 = {r.v(), r.v()};
            i.fakie_155 = r.b(); i.point = r.v(); i.direction = r.v(); i.normal = r.v(); i.across = r.v();
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            chromosome->initialize_host_fakie(i.fakie_155);
            if (const auto p = chromosome->update(i)) {
                out.u(1);
                for (const auto x : p->volatile_components) out.u(x);
                if (p->animation) { out.u(1); for (const auto x : *p->animation) out.u(x); } else { out.u(0); for (int k = 0; k < 6; ++k) out.u(0); }
                if (p->scoring) { out.u(1); for (const auto x : *p->scoring) out.u(x); } else { out.u(0); for (int k = 0; k < 6; ++k) out.u(0); }
            } else {
                out.u(0);
            }
            compare(stats, tag, words, out.w, record);
        } else if (tag == "CAMSEQ") {
            camera = GrindCamera{};
            cam_direction = V{1.f, 0.f, 0.f, 0.f};
            cam_target = V{};
        } else if (tag == "CAM") {
            std::optional<CameraContact> contact;
            if (r.b()) {
                CameraContact c;
                c.point = r.v(); c.direction = r.v(); c.endpoints = {r.v(), r.v()}; c.family = r.u();
                contact = c;
            }
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            camera.update(contact, cam_direction, cam_target);
            out.v(cam_direction).v(cam_target);
            compare(stats, tag, words, out.w, record);
        } else if (tag == "OUTFILL") {
            const Family family = static_cast<Family>(r.u());
            OutputState s;
            s.direction = r.v(); s.normal = r.v(); s.across = r.v(); s.crouch = r.f(); s.leaving = r.b(); s.substate = r.u();
            s.classification_104 = r.u(); s.just_jumped = r.b(); s.jump_velocity = r.v(); s.slide_wipeout = r.b(); s.slide_impulse = r.v();
            s.tipslide_97_98_99 = {r.b(), r.b(), r.b()};
            ManagerObservation m;
            m.geometry.point_1120 = r.v(); m.geometry.direction_1136 = r.v(); m.geometry.primitive_start_1264 = r.v();
            m.geometry.primitive_end_1280 = r.v();
            const bool has_guids = r.b();
            const std::array<std::uint64_t, 2> guids{r.u64(), r.u64()};
            if (has_guids) m.geometry.spline_guids_1296 = guids;
            m.geometry.high_side_1440 = r.v(); m.geometry.kind_1464 = r.u(); m.geometry.flags_1476 = r.u();
            m.geometry.impact_speed_1492 = r.f(); m.surface.audio_surface_1468 = r.u(); m.control.flags_1516 = r.u();
            GrindOutputFields f;
            f.high_side_112 = r.v(); f.flag_318 = static_cast<std::uint8_t>(r.u()); f.dropping_in_324 = static_cast<std::uint8_t>(r.u());
            f.spline_guids_224_232 = {r.u64(), r.u64()};
            out.w.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(r.at));
            const auto fx = fill_fields(family, s, m, f);
            out.v(f.direction_0).v(f.point_16).v(f.normal_32).v(f.across_48).v(f.primitive_start_64).v(f.primitive_end_80)
                .v(f.high_side_112).f(f.impact_speed_128).f(f.crouch_132).u(f.words_136_140[0]).u(f.words_136_140[1])
                .u(f.audio_surface_216).u64(f.spline_guids_224_232[0]).u64(f.spline_guids_224_232[1]).u(f.trick_out_240)
                .u(f.leaving_317).u(f.flag_318).u(f.is_ledge_320).u(f.curb_321).u(f.dropping_in_324).u(f.tipslide_325).u(f.tipslide_326);
            out.opt_v(fx.air_jump_velocity_128).opt_v(fx.wipeout_impulse_16);
            compare(stats, tag, words, out.w, record);
        } else {
            throw std::runtime_error("Unknown trace tag " + tag);
        }
    }
    if (primitive_index != provider.primitives().size()) {
        std::cerr << "Primitive count differs: Rust " << primitive_index << ", C++ " << provider.primitives().size() << "\n";
        ++stats.mismatches;
    }
    std::size_t total_records = 0, total_words = 0;
    for (const auto& [tag, rw] : stats.records) {
        std::cout << "  " << tag << ": " << rw.first << " records, " << rw.second << " words\n";
        total_records += rw.first;
        total_words += rw.second;
    }
    std::cout << "grind_vs_rust: " << total_records << " records, " << total_words << " words, " << stats.mismatches
              << " mismatched records\n";
    return stats.mismatches == 0 ? 0 : 1;
}
} // namespace

// ==== park grinds ==== StaticProvider::set_placed (82868860 / 82C1F098 pieces, 82C4C4E0 objects): data-free checks.
namespace placed_checks {
assets::SkateRail native_rail(const std::vector<std::array<float, 3>>& points) { // straight segments: C = b - a, D = a
    assets::SkateRail rail;
    rail.name = "test";
    const auto word = [&](std::uint32_t w) { for (int k = 0; k < 4; ++k) rail.native.push_back(static_cast<std::uint8_t>(w >> (8 * k))); };
    const auto f = [&](float v) { word(std::bit_cast<std::uint32_t>(v)); };
    for (const std::uint32_t w : {0x11u, 0x22u, 0x33u, 0x44u, 0u, 0u}) word(w);
    word(static_cast<std::uint32_t>(points.size() - 1));
    for (std::size_t s = 0; s + 1 < points.size(); ++s) {
        const auto& a = points[s];
        const auto& b = points[s + 1];
        for (int v = 0; v < 8; ++v) f(0.f);                                         // A, B
        f(b[0] - a[0]); f(b[1] - a[1]); f(b[2] - a[2]); f(0.f);                     // C
        f(a[0]); f(a[1]); f(a[2]); f(1.f);                                          // D
        for (int v = 0; v < 4; ++v) f(0.f);
        for (int k = 0; k < 3; ++k) f(std::min(a[k], b[k])); f(0.f);                // AABB (segment +0x50)
        for (int k = 0; k < 3; ++k) f(std::max(a[k], b[k])); f(0.f);
        f(0.f); f(0.f);
    }
    return rail;
}
int run() {
    int failures = 0;
    const auto expect = [&](bool ok, const char* what) { if (!ok) { std::cerr << "park grinds: " << what << '\n'; ++failures; } };
    const std::array<std::array<float, 4>, 4> yaw90{{{0, 0, -1, 0}, {0, 1, 0, 0}, {1, 0, 0, 0}, {10, 1, 5, 1}}};
    const std::vector<assets::SkateRail> flat{native_rail({{0, 0, 0}, {2, 0, 0}})}, upright{native_rail({{0, 0, 0}, {0, 1, 0}})};
    std::vector<std::array<float, 3>> long_points;
    for (int i = 0; i <= 50; ++i) long_points.push_back({0.1f * static_cast<float>(i), 0.f, 0.f});
    const std::vector<assets::SkateRail> many{native_rail(long_points)};
    StaticProvider p;
    PlacedSplines piece{7, yaw90, {0, 0, 0}, {2, 0, 0}, &flat}, post{8, yaw90, {0, 0, 0}, {0, 1, 0}, &upright};
    PlacedSplines object{9, yaw90, {}, {}, &upright};
    p.set_placed({object}, {piece, post});
    expect(p.primitives().size() == 3 && p.placed_object_count() == 1 && p.placed_piece_count() == 2, "three placed primitives");
    // piece: D -> r3, (A + B) + (C + D) = (2, 0, 0) -> 2 r0 + r3
    const auto& e = p.primitives()[1];
    expect(e.start[0] == 10.f && e.start[2] == 5.f && e.end[0] == 10.f && e.end[2] == 3.f && e.end[1] == 1.f, "piece chord through the rows");
    expect(p.metadata(1)->flags == 0u && p.metadata(2)->flags == 0x80000000u, "82C1F098 near-vertical bit on the upright piece only");
    expect(p.metadata(0)->flags == 0u, "82C4C4E0 leaves the bit clear");
    expect(p.metadata(1)->spline_guids[0] == 0x2200000011ull, "spline id from the rail header");
    // order: objects (82C4C4E0) then pieces (82868860); the object is skipped from 15 m (dist^2 >= 225)
    auto hits = p.query({9.f, 0.f, 2.5f}, {11.f, 3.f, 5.5f});
    expect(hits.size() == 3 && hits[0] == 0 && hits[1] == 1 && hits[2] == 2, "object then pieces");
    p.move_object(0, {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {10, 1, 19.9f, 1}}});
    hits = p.query({9.f, 0.f, 2.5f}, {11.f, 3.f, 5.5f}); // box centre z 4: object 15.9 m away
    expect(hits.size() == 2, "object gate at 15 m");
    expect(p.primitives()[0].start[2] == 19.9f, "move_object recomputes in place");
    // the forty-result cap
    p.set_placed({}, {PlacedSplines{3, {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}}, {0, 0, 0}, {5, 0, 0}, &many}});
    expect(p.query({-1.f, -1.f, -1.f}, {6.f, 1.f, 1.f}).size() == 40, "at most forty");
    if (!failures) std::cout << "park grinds placed providers: OK\n";
    return failures;
}
} // namespace placed_checks

// ==== grind friction ==== forces::friction / material_multiplier against TU3 0x82D3FD88 (research/GRIND_FRICTION.md).
// Data-free: the formula, the kind -> strength choice, the 0.001 gate and the clamped load. With the user's TU3 image
// (tu3-mapped.bin, base 0x82000000) it also re-derives the material table from the friction function's own jump table
// 0x82D3FDF8 (lis / lfs pairs at each target) and the default, curb and gain constants it loads.
namespace friction_checks {
int run(const std::filesystem::path& image_path) {
    int failures = 0;
    const auto expect = [&](bool ok, const std::string& what) { if (!ok) { std::cerr << "grind friction: " << what << '\n'; ++failures; } };
    const std::array<float, 3> strengths{50.f, 40.f, 30.f};
    const V velocity{3.f, 2.f, 4.f, 0.f}, normal{0.f, 1.f, 0.f, 0.f}, support{0.f, 0.8f, 0.6f, 0.f};
    // tangent (3, 0, 4), speed 5: F = tangent * (load / speed * fvt * curb * material * strength * -0.48)
    for (std::uint32_t kind = 0; kind < 4; ++kind) {
        const float strength = strengths[kind == 0 ? 0 : kind == 1 ? 1 : 2];
        const V f = forces::friction(velocity, normal, support, 0.7f, true, forces::material_multiplier(5), kind, strengths);
        const float k = 0.8f / 5.f * 0.7f * 1.9f * 4.f * strength * wf(0xbef5c28fu);
        expect(std::fabs(f[0] - 3.f * k) <= 1e-5f * std::fabs(3.f * k) && f[1] == 0.f && std::fabs(f[2] - 4.f * k) <= 1e-5f * std::fabs(4.f * k),
               "kind " + std::to_string(kind) + " force");
    }
    const V unflagged = forces::friction(velocity, normal, support, 0.7f, false, 1.f, 0, strengths);
    expect(std::fabs(unflagged[0] - 3.f * (0.8f / 5.f * 0.7f * 50.f * wf(0xbef5c28fu))) < 1e-4f, "curb bit off = x1");
    const V below = forces::friction(velocity, normal, V{0.f, -0.5f, 0.f, 0.f}, 0.7f, false, 1.f, 0, strengths);
    expect(below[0] == 0.f && below[2] == 0.f, "load clamped at 0 (fsel 82D3FF68)");
    const V slow = forces::friction(V{0.0005f, 3.f, 0.f, 0.f}, normal, support, 0.7f, false, 1.f, 0, strengths);
    expect(slow[0] == 0.f && !forces::friction_applies(V{0.0005f, 3.f, 0.f, 0.f}, normal), "planar speed <= 0.001 skipped");
    const std::array<float, 14> table{1.3f, 1.3f, 1.7f, 2.6f, 0.6f, 4.f, 5.f, 1.3f, 1.3f, 1.3f, 1.3f, 1.3f, 1.3f, 1.7f};
    for (std::uint32_t m = 0; m < 20; ++m)
        expect(forces::material_multiplier(m) == (m < table.size() ? table[m] : 1.3f), "material " + std::to_string(m));
    if (!image_path.empty() && std::filesystem::exists(image_path)) {
        std::ifstream in(image_path, std::ios::binary);
        const std::vector<char> image((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto word = [&](std::uint32_t ea) {
            const std::size_t o = ea - 0x82000000u;
            if (o + 4 > image.size()) throw std::runtime_error("TU3 image too small");
            std::uint32_t w = 0;
            for (int i = 0; i < 4; ++i) w = (w << 8) | static_cast<std::uint8_t>(image[o + static_cast<std::size_t>(i)]);
            return w;
        };
        const auto real = [&](std::uint32_t ea) { return wf(word(ea)); };
        // lis rD, hi / lfs fD, lo(rD) at a jump target -> the constant's address
        const auto pair_address = [&](std::uint32_t at) {
            const std::uint32_t lis = word(at), lfs = word(at + 4);
            if ((lis >> 26) != 15u || (lfs >> 26) != 48u) throw std::runtime_error("unexpected friction jump target");
            return ((lis & 0xFFFFu) << 16) + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(lfs & 0xFFFFu)));
        };
        const float fallback = real(0x82099484u); // 82D3FDCC: material 1 and anything outside 2..13
        expect(fallback == forces::material_multiplier(1) && fallback == forces::material_multiplier(0) &&
                   fallback == forces::material_multiplier(14), "TU3 default material 0x82099484");
        for (std::uint32_t m = 2; m <= 13; ++m) {
            const std::uint32_t target = word(0x82D3FDF8u + 4u * (m - 2u));
            const float value = target == 0x82D3FE60u ? fallback : real(pair_address(target)); // 82D3FE60 keeps the default
            expect(forces::material_multiplier(m) == value, "TU3 jump table material " + std::to_string(m));
        }
        expect(real(0x82099480u) == 1.9f && real(0x8231A844u) == 1.f, "TU3 curb gain 0x82099480 / 1.0 0x8231A844");
        expect(word(0x822F93A8u) == 0xbef5c28fu && real(0x82063A48u) == 0.001f, "TU3 -0.48 0x822F93A8 / 0.001 0x82063A48");
        // the six family callers' strengths (82D41178 / 82D41888 boardslide, darkslide; 82D41D98 50-50; 82D42064 tipslide;
        // 82D42894 5-0; 82D42A48 backslash), as grind_state.cpp contact_advance passes them
        expect(real(0x8209959Cu) == 55.f && real(0x821FF080u) == 60.f && real(0x8220E13Cu) == 50.f && real(0x821EB794u) == 40.f &&
                   real(0x8218155Cu) == 70.f && real(0x820E5748u) == 80.f, "TU3 family strengths");
        if (!failures) std::cout << "grind friction vs TU3 image " << image_path.string() << ": OK\n";
    } else if (!failures) {
        std::cout << "grind friction (data-free): OK; no TU3 image, jump-table check skipped\n";
    }
    return failures;
}
} // namespace friction_checks

int main(int argc, char** argv) {
    if (placed_checks::run()) return 1;
    try {
        if (friction_checks::run(argc >= 5 ? std::filesystem::path(argv[4]) : std::filesystem::path())) return 1;
    } catch (const std::exception& e) {
        std::cerr << "grind friction failed: " << e.what() << "\n";
        return 1;
    }
    if (argc != 4 && argc != 5) {
        std::cerr << "usage: skate3_grind_tests TRACE.txt DB.BIG UNIVERSITY.skate [TU3_IMAGE]\n";
        return 2;
    }
    for (int i = 1; i < 4; ++i)
        if (!std::filesystem::exists(argv[i])) {
            std::cout << "SKIP: " << argv[i] << " is absent (private grind trace, db.big and the University package)\n";
            return 0;
        }
    try {
        return run(argv[1], argv[2], argv[3]);
    } catch (const std::exception& e) {
        std::cerr << "grind_vs_rust failed: " << e.what() << "\n";
        return 1;
    }
}
