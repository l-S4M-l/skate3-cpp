// TU3 surface types port (surfaces.hpp).
//   skate3_surfaces_tests                       the Rust unit tests of special_surface.rs and the
//                                               input_phase select_surface test, ported, plus the
//                                               82C08818 vote edges
//   skate3_surfaces_tests --stock DB.BIG        Profiles load the five physics_surfaces profiles and
//                                               the state variants from the stock db.big
//   skate3_surfaces_tests --vs-rust TRACE [DB]  replays the private Rust trace
//       (research/private/surfaces-ref-stage: choose_surface, select_surface, publish_special_surface,
//       publish_physical_outputs, the FilteredState stairs counter and the composed pipeline) and
//       requires every output word to be bit-identical; with DB the stock settings lines are compared
//       with StockCollections on db.big and the pipeline uses the C++-loaded variant table. Skips
//       (exit 0) when the trace is absent.
//   skate3_surfaces_tests --survey MAP          lists the map's collision surface types (diagnostic,
//                                               not a test): per physics type the triangle count and
//                                               the clusters of up-facing triangles nearest the spawn
#include "surfaces.hpp"
#include "skate3/assets/skate_map.hpp"
#include "skate3/collision.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/world_district.hpp"
#include "skate3/assets/big_archive.hpp"
#include <optional>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {
namespace ref = skate3::viewer::reference;
namespace sf = ref::surfaces;

std::uint32_t wd(float v) { return std::bit_cast<std::uint32_t>(v); }
bool nan_word(std::uint32_t w) { return (w & 0x7F800000u) == 0x7F800000u && (w & 0x007FFFFFu) != 0u; }

struct Reader {
    const char* p{};
    const char* e{};
    bool bad{};
    std::uint32_t u() {
        while (p < e && *p == ' ') ++p;
        std::uint32_t v = 0;
        int n = 0;
        while (p < e && n < 8) {
            const char c = *p;
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) break;
            v = (v << 4) | static_cast<std::uint32_t>(d);
            ++p;
            ++n;
        }
        if (n != 8) bad = true;
        return v;
    }
    float f() { return std::bit_cast<float>(u()); }
    bool b() { return u() != 0u; }
    bool done() {
        while (p < e && (*p == ' ' || *p == '\r')) ++p;
        return p == e;
    }
};

struct Stat {
    std::string name;
    std::uint64_t cases{}, words{}, mismatches{}, nans{};
};
std::uint64_t g_printed = 0;
struct Check {
    Stat* stat{};
    std::uint64_t case_id{};
    int tick{-1};
    void word(const char* what, long index, std::uint32_t expected, std::uint32_t actual) {
        ++stat->words;
        if (expected == actual) return;
        if (nan_word(expected) && nan_word(actual)) {
            ++stat->nans;
            return;
        }
        ++stat->mismatches;
        if (g_printed++ < 20)
            std::printf("MISMATCH %s case %llu tick %d %s[%ld]: rust %08X cpp %08X\n", stat->name.c_str(), static_cast<unsigned long long>(case_id),
                        tick, what, index, expected, actual);
    }
    void f(const char* what, Reader& r, float actual) { word(what, -1, r.u(), wd(actual)); }
    void b(const char* what, Reader& r, bool actual) { word(what, -1, r.u(), actual ? 1u : 0u); }
    void u(const char* what, Reader& r, std::uint32_t actual) { word(what, -1, r.u(), actual); }
};

// ------------------------------------------------------------------ records
// S: mode index, surface, then the surface-dependent bindings of ground_runtime/settings.rs.
void case_s(Reader& r, Check& c, const std::array<sf::Profiles, 3>& profiles) {
    const std::uint32_t mode = r.u(), surface = r.u();
    if (mode >= 3u || surface < 1u || surface > 5u) {
        r.bad = true;
        return;
    }
    const auto& s = profiles[mode].ground[surface - 1u];
    c.f("BrakingScalar", r, s.surface_braking_factor);
    c.f("Friction_MaxSpeedChange", r, s.speed.speed_error_bound);
    for (std::size_t i = 0; i < 8; ++i) c.word("FrictionVsSpeedNew.x", static_cast<long>(i), r.u(), wd(s.speed.surface_friction.x[i]));
    for (std::size_t i = 0; i < 8; ++i) c.word("FrictionVsSpeedNew.y", static_cast<long>(i), r.u(), wd(s.speed.surface_friction.y[i]));
    const std::uint32_t heading_time_limit = r.u();
    c.word("StraightenOut_ForceTime(slide)", -1, heading_time_limit, wd(s.slide.heading_time_limit));
    c.word("StraightenOut_ForceTime(straighten)", -1, heading_time_limit, wd(s.straighten_.heading_time_limit));
    c.f("SideFriction_Scalar", r, s.slide.friction);
    c.f("StraightenOut_Scalar", r, s.straighten_.strength);
    c.u("WheelStaticFriction", r, s.wheel_material[0]);
    c.u("WheelDynamicFriction", r, s.wheel_material[1]);
}
void case_t(Reader& r, Check& c, const std::array<bool, 5>& variants) {
    for (std::size_t i = 0; i < 5; ++i) c.word("Hash_5548109D7B0CB70C", static_cast<long>(i), r.u(), variants[i] ? 1u : 0u);
}
void case_v(Reader& r, Check& c) {
    std::array<std::uint32_t, 4> surfaces{};
    std::array<bool, 4> contacts{};
    for (auto& s : surfaces) s = r.u();
    for (auto& k : contacts) k = r.b();
    const bool forced = r.b();
    c.u("vote", r, sf::choose_surface(surfaces, contacts, forced));
}
void case_p(Reader& r, Check& c) {
    std::array<bool, 5> variants{};
    for (auto& v : variants) v = (r.u() & 0xFFu) != 0u; // the +60 byte, tested for nonzero
    const std::uint32_t index = r.u(), surface_default = r.u();
    bool ok = true;
    sf::Selection s{};
    try {
        s = sf::select_surface(variants, index, surface_default);
    } catch (const std::runtime_error&) {
        ok = false;
    }
    c.b("ok", r, ok);
    c.u("2528", r, index); // stored before the variant lookup in both paths
    c.u("2540", r, ok ? s.mode_2540 : 0u);
    c.u("2544", r, ok ? s.primary_2544 : 0u);
    c.u("2552", r, ok ? s.secondary_2552 : 0u);
}
void case_w(Reader& r, Check& c) {
    sf::SpecialSurfaceFrame f;
    f.state_2508 = r.u();
    for (auto& line : f.line_tests_960_1008_1056) {
        line.surface = r.u();
        line.position_y = r.f();
        line.valid = (r.u() & 0xFFu) != 0u;
    }
    f.collision_surface_16 = r.u();
    f.board_flags_808 = r.u();
    f.board_height = r.f();
    f.air_surface_category_232 = r.u();
    f.air_184 = r.f();
    f.air_collision_position_16_y = r.f();
    f.collision_214 = (r.u() & 0xFFu) != 0u;
    f.collision_217 = (r.u() & 0xFFu) != 0u;
    f.collision_3483 = (r.u() & 0xFFu) != 0u;
    f.collision_surface_height_208 = r.f();
    f.collision_predicted_position_64_y = r.f();
    f.offboard_306_307[0] = (r.u() & 0xFFu) != 0u;
    f.offboard_306_307[1] = (r.u() & 0xFFu) != 0u;
    f.offboard_word_144 = r.u();
    f.offboard_scalar_32 = r.f();
    f.offboard_scalar_148 = r.f();
    f.air_448 = (r.u() & 0xFFu) != 0u;
    f.footplant_surface_224 = r.u();
    f.footplant_surface_height_216 = r.f();
    sf::SpecialSurfaceOutput out;
    out.state_65 = r.b();
    out.state_69 = r.b();
    out.collision_3481 = static_cast<std::uint8_t>(r.u());
    out.collision_28 = r.f();
    sf::publish_special_surface(f, out);
    c.b("State65", r, out.state_65);
    c.b("State69", r, out.state_69);
    c.b("State.flag_69", r, out.state_69);
    c.u("Collision3481", r, out.collision_3481);
    c.f("Collision28", r, out.collision_28);
}
void case_o(Reader& r, Check& c) {
    const std::uint32_t flags = r.u();
    const auto flag_3481 = static_cast<std::uint8_t>(r.u());
    const float height = r.f();
    const auto o = sf::publish_physical_outputs(flags, flag_3481, height);
    c.u("2488", r, o.flags_2488);
    c.f("2924", r, o.collision_scalar_2924);
}
void case_f(Reader& r, Check& c) {
    const std::uint32_t ticks = r.u();
    std::int32_t count = 0;
    for (std::uint32_t t = 0; t < ticks; ++t) {
        c.tick = static_cast<int>(t);
        const auto category = static_cast<std::int32_t>(r.u());
        const auto surface = static_cast<std::int32_t>(r.u());
        count = sf::frames_since_ground_stairs(count, category, surface);
        c.u("frames_since_ground_stairs", r, static_cast<std::uint32_t>(count));
    }
}
void case_q(Reader& r, Check& c, const std::array<bool, 5>& variants) {
    const std::uint32_t index = r.u(), ticks = r.u();
    // The completed PhysOut before the first ProcessInput: the reset.
    std::uint32_t collision_16 = 0;
    sf::SpecialSurfaceOutput published;
    for (std::uint32_t t = 0; t < ticks; ++t) {
        c.tick = static_cast<int>(t);
        const std::uint32_t flags_2488 = r.u();
        const auto o = sf::publish_physical_outputs(flags_2488, published.collision_3481, published.collision_28);
        const auto s = sf::select_surface(variants, index, collision_16);
        c.u("2488", r, o.flags_2488);
        c.f("2924", r, o.collision_scalar_2924);
        c.u("2540", r, s.mode_2540);
        c.u("2544", r, s.primary_2544);
        c.u("2552", r, s.secondary_2552);
        std::array<std::uint32_t, 4> surfaces{};
        std::array<bool, 4> contacts{};
        for (auto& x : surfaces) x = r.u();
        for (auto& x : contacts) x = r.b();
        sf::SpecialSurfaceFrame f;
        f.board_flags_808 = r.u();
        f.board_height = r.f();
        f.state_2508 = r.u();
        collision_16 = sf::choose_surface(surfaces, contacts, (f.board_flags_808 & 0x0200'0000u) != 0u);
        f.collision_surface_16 = collision_16;
        published = {};
        sf::publish_special_surface(f, published);
        c.u("Collision16", r, collision_16);
        c.b("State65", r, published.state_65);
        c.b("State69", r, published.state_69);
        c.u("Collision3481", r, published.collision_3481);
        c.f("Collision28", r, published.collision_28);
    }
}

int vs_rust(const std::filesystem::path& trace, const std::filesystem::path& db) {
    if (!std::filesystem::exists(trace)) {
        std::printf("surfaces_vs_rust: trace %s absent; skipped\n", trace.string().c_str());
        return 0;
    }
    const bool stock = !db.empty() && std::filesystem::exists(db);
    std::array<sf::Profiles, 3> profiles{};
    if (stock) {
        const auto collections = skate3::anim::StockCollections::load(db);
        for (std::size_t m = 0; m < 3; ++m) profiles[m] = sf::Profiles::load(collections, sf::kStateVariantKeys[m]);
    } else {
        std::printf("surfaces_vs_rust: db.big absent; the stock settings lines are not compared (the pipeline uses the trace's variant table)\n");
    }
    std::array<bool, 5> trace_variants{};
    std::ifstream in(trace, std::ios::binary);
    std::map<std::string, Stat> stats;
    std::string line;
    std::uint64_t parse_errors = 0;
    bool settings_seen = false;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const auto space = line.find(' ');
        if (space == std::string::npos) continue;
        const std::string tag = line.substr(0, space);
        const std::uint64_t case_id = std::strtoull(line.c_str() + space + 1, nullptr, 10);
        const auto words = line.find(' ', space + 1);
        Reader r{line.data() + (words == std::string::npos ? line.size() : words), line.data() + line.size()};
        auto& stat = stats[tag];
        stat.name = tag;
        ++stat.cases;
        Check c{&stat, case_id};
        if (tag == "T") { // the trace's own table for the pipeline without db.big
            Reader copy = r;
            for (auto& v : trace_variants) v = copy.u() != 0u;
        }
        if (tag == "S" || tag == "T") {
            if (!stock) {
                --stat.cases;
                continue;
            }
            if (tag == "S") case_s(r, c, profiles);
            else case_t(r, c, profiles[0].surface_override_enabled_60);
            settings_seen = true;
        } else if (tag == "V") case_v(r, c);
        else if (tag == "P") case_p(r, c);
        else if (tag == "W") case_w(r, c);
        else if (tag == "O") case_o(r, c);
        else if (tag == "F") case_f(r, c);
        else if (tag == "Q") case_q(r, c, stock ? profiles[0].surface_override_enabled_60 : trace_variants);
        else {
            std::printf("unknown tag %s\n", tag.c_str());
            ++parse_errors;
            continue;
        }
        if (r.bad || !r.done()) {
            ++parse_errors;
            if (parse_errors < 10) std::printf("PARSE %s case %llu: %s\n", tag.c_str(), static_cast<unsigned long long>(case_id), r.bad ? "short line" : "trailing words");
        }
    }
    std::uint64_t words = 0, mismatches = 0, cases = 0;
    for (const auto& [tag, s] : stats) {
        std::printf("%-4s %8llu cases %11llu words %llu mismatches (%llu NaN pairs)\n", tag.c_str(), static_cast<unsigned long long>(s.cases),
                    static_cast<unsigned long long>(s.words), static_cast<unsigned long long>(s.mismatches), static_cast<unsigned long long>(s.nans));
        words += s.words;
        mismatches += s.mismatches;
        cases += s.cases;
    }
    std::printf("surfaces_vs_rust: %llu cases, %llu words, %llu mismatches, %llu parse errors%s\n", static_cast<unsigned long long>(cases),
                static_cast<unsigned long long>(words), static_cast<unsigned long long>(mismatches), static_cast<unsigned long long>(parse_errors),
                settings_seen ? "" : " (stock settings not compared)");
    return mismatches == 0 && parse_errors == 0 ? 0 : 1;
}

// ------------------------------------------------------------------ the Rust unit tests, ported
int g_failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL %s\n", what);
    }
}
sf::SpecialSurfaceOutput run(sf::SpecialSurfaceFrame f, std::uint32_t state, sf::SpecialSurfaceOutput out = {}) {
    f.state_2508 = state;
    sf::publish_special_surface(f, out);
    return out;
}
void unit_tests() {
    // special_surface.rs board_feedback_is_owned_by_riding_states (82DB832C..8388).
    for (const std::uint32_t state : {200u, 202u, 400u, 401u, 500u, 501u, 502u, 600u, 601u, 602u, 701u, 702u}) {
        sf::SpecialSurfaceFrame f;
        f.collision_surface_16 = 12;
        f.board_flags_808 = 1u << 25;
        f.board_height = 8.f;
        const auto o = run(f, state);
        expect(!o.state_65 && o.collision_3481 == 0u, "board feedback outside the riding states");
    }
    for (const std::uint32_t state : {100u, 101u, 102u, 103u, 104u, 503u}) {
        for (const auto& [surface, bail, teleport] : {std::tuple{0u, false, false}, std::tuple{6u, false, true}, std::tuple{9u, true, false},
                                                     std::tuple{12u, true, false}}) {
            sf::SpecialSurfaceFrame f;
            f.collision_surface_16 = surface;
            f.board_flags_808 = 1u << 25;
            f.board_height = 8.f;
            auto o = run(f, state);
            expect(o.state_65 == bail && o.state_69 == teleport && o.collision_3481 == 1u, "riding state reaction");
            f.board_flags_808 = 0;
            o = run(f, state, o);
            expect(o.collision_3481 == 0u && o.collision_28 == 8.f, "riding state height without the flag");
        }
    }
    // air_probes_use_the_exact_strict_threshold (fcmpu / bge 82DB8190 / 82DB82DC).
    for (const std::uint32_t state : {201u, 501u}) {
        for (const auto& [t, expected] : {std::pair{ref::bits(0x3D851EB7u), true}, std::pair{ref::bits(sf::kProbeTimeBits), false},
                                          std::pair{ref::bits(0x3D851EB9u), false}, std::pair{std::numeric_limits<float>::quiet_NaN(), false}}) {
            sf::SpecialSurfaceFrame f;
            f.air_surface_category_232 = 12;
            f.air_184 = t;
            f.air_collision_position_16_y = 3.f;
            f.offboard_word_144 = 12;
            f.offboard_scalar_32 = t;
            f.offboard_scalar_148 = 3.f;
            const auto o = run(f, state);
            expect(o.state_65 == expected && (o.collision_3481 != 0u) == expected, "air probe threshold");
            if (expected) expect(o.collision_28 == 3.f, "air probe height");
        }
    }
    // foot_priority_and_existing_height_match_the_native_branches (82DB8390..8478).
    for (const std::uint32_t state : {500u, 502u}) {
        sf::SpecialSurfaceFrame f;
        f.line_tests_960_1008_1056[0] = {12u << 7, 8.f, false};
        f.line_tests_960_1008_1056[1] = {12u << 7, 4.f, false};
        auto o = run(f, state);
        expect(o.state_65 && o.collision_28 == 4.f, "unselected feet: the lower water height");
        o.collision_28 = 20.f;
        o = run(f, state, o);
        expect(o.collision_28 == 20.f, "unselected feet keep a preceding height");
        f.offboard_306_307 = {true, true};
        o = run(f, state, o);
        expect(o.collision_28 == 8.f, "left foot overrides the height");
        f.offboard_306_307 = {false, true};
        o = run(f, state, o);
        expect(o.collision_28 == 8.f, "right foot keeps a preceding water height");
        o.collision_3481 = 0;
        o = run(f, state, o);
        expect(o.collision_28 == 4.f, "right foot water height");
        f = {};
        f.line_tests_960_1008_1056[0] = {12u << 7, 8.f, false};
        const auto none = run(f, state);
        expect(!none.state_65 && none.collision_3481 == 0u, "one water foot without selection");
    }
    // ragdoll_contacts_outrank_prediction_without_a_new_bail (82DB81CC..8240).
    {
        sf::SpecialSurfaceFrame f;
        f.collision_214 = f.collision_217 = f.collision_3483 = true;
        f.collision_surface_height_208 = 6.f;
        f.collision_predicted_position_64_y = 10.f;
        auto o = run(f, 300);
        expect(!o.state_65 && o.state_69 && o.collision_28 == 6.f, "ragdoll contact outranks prediction");
        f.collision_217 = false;
        o = run(f, 300, o);
        expect(o.collision_28 == 10.f, "prediction height");
    }
    // plant_contacts_use_the_native_validity_and_packed_surface (82DB847C..8520).
    for (const std::uint32_t state : {601u, 602u})
        for (const bool valid : {false, true})
            for (const std::uint32_t surface : {0u, 6u, 9u, 12u}) {
                sf::SpecialSurfaceFrame f;
                f.air_448 = valid;
                f.footplant_surface_224 = (surface << 7) | 37u;
                f.footplant_surface_height_216 = 7.f;
                f.line_tests_960_1008_1056[2] = {(surface << 7) | 37u, 7.f, valid};
                const auto o = run(f, state);
                expect(o.state_65 == (valid && (surface == 9u || surface == 12u)), "plant bail");
                expect(o.state_69 == (valid && surface == 6u), "plant teleport");
                expect((o.collision_3481 != 0u) == (valid && surface == 12u), "plant water");
                if (valid && surface == 12u) expect(o.collision_28 == 7.f, "plant water height");
            }
    // input_phase tests.rs surface_selector_and_effective_transform_match_recovered_switches.
    {
        std::array<bool, 5> variants{};
        variants[2] = true;
        auto s = sf::select_surface(variants, 2, 13);
        expect(s.mode_2540 == 2u && s.primary_2544 == 40u && s.secondary_2552 == 116u, "override 13 -> rough");
        variants[2] = false;
        s = sf::select_surface(variants, 2, 6);
        expect(s.mode_2540 == 3u, "6 -> slow");
        bool threw = false;
        try {
            (void)sf::select_surface(variants, 5, 1);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        expect(threw, "invalid state variant");
    }
    // 82C08818: contacting wheels count four, line-only wheels one; ties keep the lower ID; 14 / 15
    // are never winners; no hit at all is smooth; the water flag forces 12.
    expect(sf::choose_surface({2, 2, 3, 3}, {false, false, true, false}, false) == 3u, "contact outweighs two lines");
    expect(sf::choose_surface({3, 3, 2, 2}, {false, false, false, false}, false) == 2u, "tie keeps the lower ID");
    expect(sf::choose_surface({14, 14, 15, 0}, {true, true, true, true}, false) == 1u, "14 / 15 never win");
    expect(sf::choose_surface({0, 0, 0, 0}, {true, true, true, true}, false) == 1u, "no hit -> smooth");
    expect(sf::choose_surface({2, 2, 2, 2}, {true, true, true, true}, true) == 12u, "water flag");
    // publish_physical_outputs: replace_byte uses the byte's low bit.
    expect(sf::publish_physical_outputs(0xFFFF'FFFFu, 2, 1.f).flags_2488 == 0xBFFF'FFFFu, "replace_byte low bit");
    expect(sf::publish_physical_outputs(0u, 1, 1.f).flags_2488 == 0x4000'0000u, "replace_byte set");
    std::printf("surfaces_rust_tests: %s\n", g_failures == 0 ? "ok" : "FAILED");
}

// ------------------------------------------------------------------ --survey
skate3::CollisionAsset survey_asset(const std::filesystem::path& map);
template <class Cells>
int survey_report(const skate3::CollisionAsset& asset, const std::array<std::size_t, 32>& histogram, const Cells& cells, float kCell);
// A top-down picture of the top surface's physics type: one vertical debug ray per cell from
// `top` metres above the spawn (diagnostic only; not the game's queries).
int survey_grid(const std::filesystem::path& map, float cx, float cz, float half, float step, float top) {
    auto asset = survey_asset(map);
    const skate3::Vec3 spawn = asset.spawn;
    const skate3::CollisionWorld world(std::move(asset));
    static constexpr char glyph[32] = {'0', '.', 'r', 's', 'p', 'v', 'T', '7', 'S', 'B', 'a', 'b', 'W', 'd', 'e', 'f',
                                       'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'q', 't', 'u', 'w', 'x', 'y', 'z'};
    std::printf("GRID centre %.1f %.1f half %.1f step %.2f (spawn %.2f %.2f %.2f; rows +Z down, columns +X right)\n", cx, cz, half, step, spawn.x,
                spawn.y, spawn.z);
    std::printf("legend: . smooth 1, r rough 2, s slow 3, p slippery 4, v veryslow 5, T teleport 6, 7, S stairs 8, B bail 9, W water 12, d 13, 0 none-type, "
                "blank: no hit\n");
    const int n = static_cast<int>(std::floor(half / step));
    for (int j = -n; j <= n; ++j) {
        std::string row;
        const float z = cz + static_cast<float>(j) * step;
        for (int i = -n; i <= n; ++i) {
            const float x = cx + static_cast<float>(i) * step;
            const auto hit = world.debug_raycast({x, spawn.y + top, z}, {0.f, -1.f, 0.f}, top + 40.f, false);
            char c = ' ';
            if (hit) c = glyph[(static_cast<std::uint32_t>(world.asset().triangles[hit->triangle].surface) >> 7) & 31u];
            row.push_back(c);
        }
        std::printf("%8.1f %s\n", z, row.c_str());
    }
    return 0;
}
// Rideable +Z transitions from smooth (type 1) onto another physics type within RADIUS of the spawn:
// 8 m of flat type 1 run-up, then at least 4 m of the new type with no step above 10 cm (or a drop of
// at most 30 cm onto water) and normals above 0.9 (diagnostic only; vertical debug rays).
int survey_transitions(const std::filesystem::path& map, float radius) {
    auto asset = survey_asset(map);
    const skate3::Vec3 spawn = asset.spawn;
    const skate3::CollisionWorld world(std::move(asset));
    struct Sample { bool hit{}; float y{}, ny{}; std::uint32_t type{}; };
    const auto sample = [&](float x, float z) {
        const auto hit = world.debug_raycast({x, spawn.y + 30.f, z}, {0.f, -1.f, 0.f}, 80.f, false);
        if (!hit) return Sample{};
        return Sample{true, hit->point.y, hit->normal.y, (static_cast<std::uint32_t>(world.asset().triangles[hit->triangle].surface) >> 7) & 31u};
    };
    constexpr float kStep = 0.5f;
    std::size_t printed = 0;
    for (float x = spawn.x - radius; x <= spawn.x + radius; x += 2.f) {
        std::vector<Sample> line;
        const float z0 = spawn.z - radius;
        const int n = static_cast<int>(2.f * radius / kStep);
        for (int i = 0; i <= n; ++i) line.push_back(sample(x, z0 + static_cast<float>(i) * kStep));
        const int run = static_cast<int>(8.f / kStep), after = static_cast<int>(4.f / kStep);
        for (int i = run; i + after < static_cast<int>(line.size()); ++i) {
            const auto& t = line[static_cast<std::size_t>(i)];
            if (!t.hit || t.type == 1u || t.type == 0u || t.type == 8u || t.type == 7u) continue;
            bool ok = true;
            for (int k = i - run; k < i && ok; ++k) {
                const auto& p = line[static_cast<std::size_t>(k)];
                ok = p.hit && p.type == 1u && p.ny > 0.99f && std::fabs(p.y - line[static_cast<std::size_t>(i - 1)].y) < 0.05f;
            }
            const float step = t.y - line[static_cast<std::size_t>(i - 1)].y;
            ok = ok && (t.type == 12u ? step <= 0.f && step > -0.3f : std::fabs(step) < 0.1f);
            for (int k = i; k < i + after && ok; ++k) {
                const auto& p = line[static_cast<std::size_t>(k)];
                ok = p.hit && p.type == t.type && p.ny > 0.9f && std::fabs(p.y - line[static_cast<std::size_t>(k - 1)].y) < 0.1f;
            }
            if (!ok) continue;
            const float z = z0 + static_cast<float>(i) * kStep;
            const float dx = x - spawn.x, dz = z - spawn.z;
            std::printf("TRANSITION type 1 -> %2u at %8.2f %7.3f %8.2f (step %+.3f, %.1f m from the spawn)\n", t.type, x, t.y, z, step,
                        std::sqrt(dx * dx + dz * dz));
            ++printed;
            break;
        }
    }
    std::printf("%zu transitions\n", printed);
    return 0;
}
// The top surface along a straight line: x z y type packed-tag (diagnostic only).
int survey_line(const std::filesystem::path& map, float x0, float z0, float x1, float z1, int samples, float top) {
    auto asset = survey_asset(map);
    const skate3::Vec3 spawn = asset.spawn;
    const skate3::CollisionWorld world(std::move(asset));
    for (int i = 0; i <= samples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(samples);
        const float x = x0 + (x1 - x0) * t, z = z0 + (z1 - z0) * t;
        const auto hit = world.debug_raycast({x, spawn.y + top, z}, {0.f, -1.f, 0.f}, top + 40.f, false);
        if (!hit) {
            std::printf("%8.2f %8.2f   no hit\n", x, z);
            continue;
        }
        const std::uint32_t tag = world.asset().triangles[hit->triangle].surface;
        std::printf("%8.2f %8.2f %7.3f  type %2u tag %04X normal y %.3f\n", x, z, hit->point.y, (tag >> 7) & 31u, tag, hit->normal.y);
    }
    return 0;
}
// ==== water ==== Every drawn water / ocean triangle of a district (its own stream and the world row's water model) against the
// district's collision: one vertical debug ray at the triangle's centroid from 1 m above. Water that the player can fall into
// without TU3's water path is where the first hit is not a type-12 sheet at the drawn height. Diagnostic only (research/WATER.md).
int survey_water(const std::filesystem::path& data_dir, const std::string& district, const std::array<float, 4>* box = nullptr, bool box_all = false) {
    std::map<std::string, std::pair<std::size_t, double>> shader_hist;
    struct BoxRow { float x, y, z, x0, x1, z0, z1; std::string shader, hit; };
    std::vector<BoxRow> box_rows;
    namespace sa = skate3::assets;
    sa::WorldArchive archive(data_dir, district);
    sa::DistrictLoadOptions o;
    o.textures = false;
    const sa::District d = sa::load_district(archive, o);
    const auto rwcm = std::find_if(d.map.extensions.begin(), d.map.extensions.end(),
                                   [](const auto& e) { return std::string_view(e.tag.data(), 4) == "RWCM" && e.schema == 1; });
    if (rwcm == d.map.extensions.end()) throw std::runtime_error("district has no RWCM collision");
    const skate3::CollisionWorld world(skate3::decode_rwcmset(rwcm->payload));
    struct Source { std::string label; const sa::SkateMap* map; };
    std::vector<Source> sources{{"district", &d.map}};
    std::optional<sa::WorldWater> water;
    try {
        const auto db = sa::load_attrib_database(data_dir / "big" / "db.big");
        water = sa::load_world_water(db, data_dir / "big", archive.district());
    } catch (const std::exception& e) { std::printf("world water model not read: %s\n", e.what()); }
    if (water) sources.push_back({"water model " + water->model, &water->map});
    struct Cell { std::size_t triangles{}, sheet{}, other{}, none{}; float y{}, hit_y{}; std::map<std::uint32_t, std::size_t> types; std::string shader; };
    std::map<std::pair<int, int>, Cell> cells;
    std::size_t total = 0, on_sheet = 0;
    for (const auto& source : sources) {
        const auto& m = *source.map;
        const auto& v = m.geometry.vertices;
        const auto& ix = m.geometry.indices;
        for (std::size_t t = 0; t + 2 < ix.size(); t += 3) {
            const auto& a = v[ix[t]];
            const auto mi = a.material;
            if (!mi || mi > m.materials.size() || !m.materials[mi - 1].retail) continue;
            const std::string& shader = m.materials[mi - 1].retail->shader;
            if (box && box_all) { // --survey-shaders: every drawn material in the box
                const float cx = (a.position[0] + v[ix[t + 1]].position[0] + v[ix[t + 2]].position[0]) / 3.f, cz = (a.position[2] + v[ix[t + 1]].position[2] + v[ix[t + 2]].position[2]) / 3.f;
                if (cx >= (*box)[0] && cx <= (*box)[1] && cz >= (*box)[2] && cz <= (*box)[3]) {
                    auto& s = shader_hist[source.label + " " + shader + " / " + m.materials[mi - 1].name];
                    ++s.first; s.second += (a.position[1] + v[ix[t + 1]].position[1] + v[ix[t + 2]].position[1]) / 3.f;
                }
                continue;
            }
            if (!shader.starts_with("water.") && !shader.starts_with("ocean.")) continue;
            if (shader.starts_with("ocean.reflection")) continue; // the building reflection cards on the sea, not a surface
            const auto& b = v[ix[t + 1]];
            const auto& c = v[ix[t + 2]];
            const float x = (a.position[0] + b.position[0] + c.position[0]) / 3.f, y = (a.position[1] + b.position[1] + c.position[1]) / 3.f,
                        z = (a.position[2] + b.position[2] + c.position[2]) / 3.f;
            ++total;
            auto& cell = cells[{static_cast<int>(std::floor(x / 20.f)), static_cast<int>(std::floor(z / 20.f))}];
            ++cell.triangles;
            cell.y = y;
            cell.shader = source.label + " " + shader;
            const auto hit = world.debug_raycast({x, y + 1.f, z}, {0.f, -1.f, 0.f}, 3.f, false);
            if (box && x >= (*box)[0] && x <= (*box)[1] && z >= (*box)[2] && z <= (*box)[3]) {
                char h[96] = "none within 3 m";
                if (hit) std::snprintf(h, sizeof h, "type %u y %.2f", (static_cast<std::uint32_t>(world.asset().triangles[hit->triangle].surface) >> 7) & 31u, hit->point.y);
                box_rows.push_back({x, y, z, std::min({a.position[0], b.position[0], c.position[0]}), std::max({a.position[0], b.position[0], c.position[0]}),
                                    std::min({a.position[2], b.position[2], c.position[2]}), std::max({a.position[2], b.position[2], c.position[2]}), source.label + " " + shader, h});
            }
            if (!hit) { ++cell.none; continue; }
            const std::uint32_t type = (static_cast<std::uint32_t>(world.asset().triangles[hit->triangle].surface) >> 7) & 31u;
            if (type == 12u && std::fabs(hit->point.y - y) < 0.5f) { ++cell.sheet; ++on_sheet; }
            else { ++cell.other; ++cell.types[type]; }
        }
    }
    std::printf("SURVEY_WATER %s: %zu drawn water triangles, %zu over a type-12 sheet within 0.5 m; 20 m cells without one:\n", district.c_str(), total, on_sheet);
    std::size_t bad = 0;
    for (const auto& [key, cell] : cells) {
        if (cell.sheet == cell.triangles) continue;
        ++bad;
        std::printf("  cell x %6d..%6d z %6d..%6d y %8.2f  %4zu tris: sheet %zu, no hit %zu, other %zu", key.first * 20, key.first * 20 + 20, key.second * 20,
                    key.second * 20 + 20, cell.y, cell.triangles, cell.sheet, cell.none, cell.other);
        for (const auto& [type, n] : cell.types) std::printf(" [type %u x%zu]", type, n);
        std::printf("  %s\n", cell.shader.c_str());
    }
    for (const auto& [name, s] : shader_hist) std::printf("  SHADER %-70s %6zu tris, mean y %.2f\n", name.c_str(), s.first, s.second / static_cast<double>(s.first));
    for (const auto& r : box_rows)
        std::printf("  BOX tri (%.2f %.2f %.2f) x %.2f..%.2f z %.2f..%.2f  %s  hit %s\n", r.x, r.y, r.z, r.x0, r.x1, r.z0, r.z1, r.shader.c_str(), r.hit.c_str());
    std::printf("%zu of %zu cells incomplete\n", bad, cells.size());
    return 0;
}
// ==== water ==== The world row's water model RX2 (miscload.big data/content/<model>.rx2): its ClusteredMesh collision sections (RW4
// dictionary type 0x00080006), decoded like the district's (RWCMSET1), with a histogram of physics types and the y range. Diagnostic.
int survey_water_model(const std::filesystem::path& data_dir, const std::string& model) {
    const skate3::assets::BigArchive misc(data_dir / "big" / "miscload.big");
    const auto* e = misc.find("data/content/" + model + ".rx2");
    if (!e) throw std::runtime_error("no data/content/" + model + ".rx2 in miscload.big");
    const auto b = misc.read(*e);
    const auto be = [&](std::size_t at) { return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) | b[at + 3]; };
    const std::uint32_t n = be(0x20), table = be(0x30);
    std::vector<std::uint8_t> p{'R', 'W', 'C', 'M', 'S', 'E', 'T', '1'};
    const auto le = [&](std::uint32_t v) { for (int k = 0; k < 32; k += 8) p.push_back(static_cast<std::uint8_t>(v >> k)); };
    std::vector<std::pair<std::uint32_t, std::uint32_t>> meshes;
    for (std::uint32_t i = 0; i < n; ++i)
        if (be(table + 24 * i + 20) == 0x00080006u) meshes.push_back({be(table + 24 * i), be(table + 24 * i + 8)});
    le(static_cast<std::uint32_t>(meshes.size()));
    for (std::size_t k = 0; k < meshes.size(); ++k) {
        const std::string name = model + "#" + std::to_string(k);
        le(static_cast<std::uint32_t>(name.size()));
        p.insert(p.end(), name.begin(), name.end());
        le(meshes[k].second);
        p.insert(p.end(), b.begin() + meshes[k].first, b.begin() + meshes[k].first + meshes[k].second);
    }
    const auto asset = skate3::decode_rwcmset(p);
    std::map<std::uint32_t, std::size_t> types;
    std::map<std::uint32_t, std::pair<float, float>> y;
    float lo[3]{1e9f, 1e9f, 1e9f}, hi[3]{-1e9f, -1e9f, -1e9f};
    for (const auto& t : asset.triangles) {
        const std::uint32_t type = (static_cast<std::uint32_t>(t.surface) >> 7) & 31u;
        ++types[type];
        auto& r = y.try_emplace(type, 1e9f, -1e9f).first->second;
        for (const auto& q : t.points) {
            r.first = std::min(r.first, q.y); r.second = std::max(r.second, q.y);
            const float c[3]{q.x, q.y, q.z};
            for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], c[k]); hi[k] = std::max(hi[k], c[k]); }
        }
    }
    std::printf("WATER_MODEL %s: %zu ClusteredMesh sections, %zu triangles, bounds %.1f %.1f %.1f .. %.1f %.1f %.1f\n", model.c_str(), meshes.size(),
                asset.triangles.size(), lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    for (const auto& [type, count] : types) std::printf("  type %2u: %zu triangles, y %.2f..%.2f\n", type, count, y[type].first, y[type].second);
    return 0;
}
int survey(const std::filesystem::path& map) {
    const auto asset = survey_asset(map);
    std::array<std::size_t, 32> histogram{};
    struct Cell { std::size_t count{}; double x{}, y{}, z{}; float min_y{1e9f}, max_y{-1e9f}; std::map<std::uint32_t, std::size_t> tags; };
    std::array<std::map<std::pair<int, int>, Cell>, 32> cells;
    constexpr float kCell = 6.f;
    for (const auto& t : asset.triangles) {
        const std::uint32_t kind = (static_cast<std::uint32_t>(t.surface) >> 7) & 31u;
        ++histogram[kind];
        const auto& a = t.points[0];
        const auto& b = t.points[1];
        const auto& d = t.points[2];
        const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z, vx = d.x - a.x, vy = d.y - a.y, vz = d.z - a.z;
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (!(length > 0.f) || std::fabs(ny / length) < 0.7f) continue; // rideable-ish (either winding)
        const float cx = (a.x + b.x + d.x) / 3.f, cy = (a.y + b.y + d.y) / 3.f, cz = (a.z + b.z + d.z) / 3.f;
        auto& cell = cells[kind][{static_cast<int>(std::floor(cx / kCell)), static_cast<int>(std::floor(cz / kCell))}];
        ++cell.count;
        cell.x += cx;
        cell.y += cy;
        cell.z += cz;
        cell.min_y = std::min(cell.min_y, cy);
        cell.max_y = std::max(cell.max_y, cy);
        ++cell.tags[t.surface];
    }
    return survey_report(asset, histogram, cells, kCell);
}
skate3::CollisionAsset survey_asset(const std::filesystem::path& map) {
    // The viewer's decode of a .skate package (debug_viewer.cpp: the RWCM schema-1 extension).
    skate3::CollisionAsset asset;
    if (map.extension() == ".skate") {
        const auto skate = skate3::assets::load_skate_map(map);
        const auto rwcm = std::find_if(skate.extensions.begin(), skate.extensions.end(),
                                       [](const auto& e) { return std::string_view(e.tag.data(), 4) == "RWCM" && e.schema == 1; });
        if (rwcm == skate.extensions.end()) throw std::runtime_error("package has no RWCM collision archive");
        asset = skate3::decode_rwcmset(rwcm->payload);
        asset.name = skate.name;
        asset.spawn = {skate.spawn[0], skate.spawn[1], skate.spawn[2]};
    } else {
        asset = skate3::load_collision_asset(map);
    }
    return asset;
}
template <class Cells>
int survey_report(const skate3::CollisionAsset& asset, const std::array<std::size_t, 32>& histogram, const Cells& cells, float kCell) {
    std::printf("SURVEY %s: %zu triangles, spawn %.2f %.2f %.2f\n", asset.name.c_str(), asset.triangles.size(), asset.spawn.x, asset.spawn.y, asset.spawn.z);
    for (std::size_t k = 0; k < 32; ++k)
        if (histogram[k] != 0) std::printf("  type %2zu: %zu triangles, %zu up-facing cells\n", k, histogram[k], cells[k].size());
    for (std::size_t k = 0; k < 32; ++k) {
        if (cells[k].empty()) continue;
        struct Row { float distance; float x, y, z, min_y, max_y; std::size_t count; std::uint32_t tag; };
        std::vector<Row> rows;
        for (const auto& [key, cell] : cells[k]) {
            const float x = static_cast<float>(cell.x / static_cast<double>(cell.count)), y = static_cast<float>(cell.y / static_cast<double>(cell.count)),
                        z = static_cast<float>(cell.z / static_cast<double>(cell.count));
            const float dx = x - asset.spawn.x, dz = z - asset.spawn.z;
            const auto top = std::max_element(cell.tags.begin(), cell.tags.end(), [](const auto& l, const auto& r) { return l.second < r.second; });
            rows.push_back({std::sqrt(dx * dx + dz * dz), x, y, z, cell.min_y, cell.max_y, cell.count, top->first});
        }
        std::sort(rows.begin(), rows.end(), [](const Row& l, const Row& r) { return l.distance < r.distance; });
        std::printf("  type %zu nearest up-facing cells (%.0f m grid):\n", k, kCell);
        for (std::size_t i = 0; i < rows.size() && i < 12; ++i)
            std::printf("    %7.1f m  at %8.2f %7.2f %8.2f  y %.2f..%.2f  %zu tris  tag %04X (audio %u)\n", rows[i].distance, rows[i].x, rows[i].y, rows[i].z,
                        rows[i].min_y, rows[i].max_y, rows[i].count, rows[i].tag, rows[i].tag & 0x7Fu);
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 3 && std::strcmp(argv[1], "--stock") == 0) {
            const std::filesystem::path db = argv[2];
            if (!std::filesystem::exists(db)) {
                std::printf("surfaces_stock_settings: %s absent; skipped\n", db.string().c_str());
                return 0;
            }
            const auto collections = skate3::anim::StockCollections::load(db);
            for (std::size_t m = 0; m < 3; ++m) {
                const auto p = sf::Profiles::load(collections, sf::kStateVariantKeys[m]);
                for (std::uint32_t s = 1; s <= 5; ++s) {
                    const auto& g = p.ground[s - 1u];
                    std::printf("surfaces_stock_settings: %s %-8s BrakingScalar %g Friction_MaxSpeedChange %g SideFriction %g StraightenOut %g / %g s "
                                "wheel friction %g / %g\n",
                                sf::kStateVariantKeys[m], sf::surface_key(s), g.surface_braking_factor, g.speed.speed_error_bound, g.slide.friction,
                                g.straighten_.strength, g.straighten_.heading_time_limit, ref::bits(g.wheel_material[0]), ref::bits(g.wheel_material[1]));
                }
                if (m == 0)
                    std::printf("surfaces_stock_settings: state variant override (Hash_5548109D7B0CB70C) easy %d normal %d hardcore %d motorized %d test %d\n",
                                p.surface_override_enabled_60[0], p.surface_override_enabled_60[1], p.surface_override_enabled_60[2],
                                p.surface_override_enabled_60[3], p.surface_override_enabled_60[4]);
            }
            return 0;
        }
        if (argc >= 3 && std::strcmp(argv[1], "--vs-rust") == 0) return vs_rust(argv[2], argc >= 4 ? argv[3] : "");
        if (argc >= 10 && std::strcmp(argv[1], "--survey-ray") == 0) { // MAP X Y Z DX DY DZ LENGTH: one debug ray (any direction)
            auto asset = survey_asset(argv[2]);
            const skate3::CollisionWorld world(std::move(asset));
            const skate3::Vec3 o{std::stof(argv[3]), std::stof(argv[4]), std::stof(argv[5])}, d{std::stof(argv[6]), std::stof(argv[7]), std::stof(argv[8])};
            const auto hit = world.debug_raycast(o, d, std::stof(argv[9]), false);
            if (!hit) { std::printf("no hit\n"); return 0; }
            const auto& t = world.asset().triangles[hit->triangle];
            std::printf("hit %.3f %.3f %.3f normal %.3f %.3f %.3f type %u tag %04X mesh %u\n", hit->point.x, hit->point.y, hit->point.z, hit->normal.x,
                        hit->normal.y, hit->normal.z, (static_cast<std::uint32_t>(t.surface) >> 7) & 31u, t.surface, t.mesh);
            return 0;
        }
        if (argc >= 4 && std::strcmp(argv[1], "--survey-water-model") == 0) return survey_water_model(argv[2], argv[3]); // DATA_DIR world/models/X
        if (argc >= 8 && std::strcmp(argv[1], "--survey-water-box") == 0) { // DATA_DIR District X0 X1 Z0 Z1: also list each drawn water triangle in the box
            const std::array<float, 4> box{std::stof(argv[4]), std::stof(argv[5]), std::stof(argv[6]), std::stof(argv[7])};
            return survey_water(argv[2], argv[3], &box);
        }
        if (argc >= 8 && std::strcmp(argv[1], "--survey-shaders") == 0) { // DATA_DIR District X0 X1 Z0 Z1: drawn materials in the box
            const std::array<float, 4> box{std::stof(argv[4]), std::stof(argv[5]), std::stof(argv[6]), std::stof(argv[7])};
            return survey_water(argv[2], argv[3], &box, true);
        }
        if (argc >= 4 && std::strcmp(argv[1], "--survey-water") == 0) return survey_water(argv[2], argv[3]); // DATA_DIR District
        if (argc >= 3 && std::strcmp(argv[1], "--survey") == 0) return survey(argv[2]);
        if (argc >= 8 && std::strcmp(argv[1], "--survey-grid") == 0) // MAP X Z HALF STEP TOP
            return survey_grid(argv[2], std::stof(argv[3]), std::stof(argv[4]), std::stof(argv[5]), std::stof(argv[6]), std::stof(argv[7]));
        if (argc >= 4 && std::strcmp(argv[1], "--survey-transitions") == 0) return survey_transitions(argv[2], std::stof(argv[3])); // MAP RADIUS
        if (argc >= 9 && std::strcmp(argv[1], "--survey-line") == 0) // MAP X0 Z0 X1 Z1 SAMPLES TOP
            return survey_line(argv[2], std::stof(argv[3]), std::stof(argv[4]), std::stof(argv[5]), std::stof(argv[6]), std::stoi(argv[7]),
                               std::stof(argv[8]));
        unit_tests();
        return g_failures == 0 ? 0 : 1;
    } catch (const std::exception& e) {
        std::printf("surfaces_tests: %s\n", e.what());
        return 1;
    }
}
