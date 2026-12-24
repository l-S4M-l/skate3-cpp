// SPDX-License-Identifier: GPL-3.0-only
// ==== cloth / hair ==== TU3 ROPA (skate3/assets/ropa.hpp, research/CLOTH_HAIR.md) against the user's retail data:
//  - every data/ropa2/*.r2b in big/miscload.big parses, its sections add up to its exact size, the distance octets hold every
//    particle pair once and never a particle twice, every driver gets its range;
//  - the animation collection "ropa" in db.big gives the curves 0x82817930 reads;
//  - every Create-A-Skater part with a *_ropa material has its r2b and maps all of its particles (ClothInit's test), and the
//    marquee (pro) parts that have an r2b map too;
//  - a skater composed with a cloth part simulates without leaving its drivers (static and moving), and the sidecar round-trips.
// Usage: skate3_ropa_tests <game data dir holding big/ and content/>. Missing data skips (0).
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_parts.hpp"
#include "skate3/assets/create_skater.hpp"
#include "skate3/assets/ropa.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <set>

using namespace skate3::assets;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL " << what << '\n'; }
}
std::uint32_t le32(const std::vector<std::uint8_t>& d, std::size_t at) {
    return std::uint32_t{d[at]} | std::uint32_t{d[at + 1]} << 8 | std::uint32_t{d[at + 2]} << 16 | std::uint32_t{d[at + 3]} << 24;
}

void synthetic() {
    ropa::Curve8 c;
    c.x = {0, 1, 2, 3, 4, 5, 6, 7};
    c.y = {0, 10, 20, 30, 40, 50, 60, 70};
    check(c.evaluate(-1.f) == 0.f && c.evaluate(9.f) == 70.f && std::fabs(c.evaluate(2.5f) - 25.f) < 1e-5f, "Curve8 clamps and interpolates");
    check(ropa::r2b_path(0xdab42bb4a1d129a3ull) == "data/ropa2/0xdab42bb4a1d129a3.r2b" && ropa::r2b_path(0x1aull) == "data/ropa2/0x1a.r2b",
          "r2b path prints lower-case hex without leading zeros");
}

// One synthetic particle hanging from its driver under gravity: the tether keeps it inside the ellipsoid.
void tether() {
    auto data = std::make_shared<ropa::EffectData>();
    data->rest = {{0.f, 1.f, 0.f, 1.f}};
    data->rest_prev_w = {1.f};
    data->driver.resize(1);
    data->driver[0].a[0] = data->driver[0].b[0] = 0;
    data->driver[0].hi[0] = 0.05f;
    data->distance.resize(1);
    ropa::Effect e(data);
    ropa::Tuning t;
    ropa::Clock clock;
    const ropa::Driver d{{0.f, 1.f, 0.f, 1.f}, {0.f, 0.f, 1.f, 0.f}};
    e.snap_to(std::span(&d, 1));
    for (int i = 0; i < 600; ++i) e.update(1.f / 60.f, std::span(&d, 1), 0.f, 0.f, t, clock);
    const auto& p = e.particles()[0].pos;
    // hangs straight down (gravity -2 m/s^2): the world-y axis is scaled by 1 / 0.375 in the tether, so the reach is 0.05 * 0.375
    check(std::fabs(p[0]) < 1e-5f && std::fabs(p[2]) < 1e-5f && p[1] < 1.f && 1.f - p[1] <= 0.05f * 0.375f + 1e-4f,
          "a tethered particle hangs at the tether's vertical reach (" + std::to_string(1.f - p[1]) + ")");
    check(!e.update(0.f, std::span(&d, 1), 0.f, 0.f, t, clock), "a zero step does not simulate");
}

struct R2bStats { std::size_t files = 0, particles = 0, pairs = 0, fixed = 0; };

void retail_r2b(const BigArchive& misc, R2bStats& stats) {
    for (const auto& e : misc.entries()) {
        if (!e.path.starts_with("data/ropa2/") || !e.path.ends_with(".r2b")) continue;
        ++stats.files;
        const auto d = misc.read(e);
        const auto key = std::stoull(e.path.substr(e.path.rfind("/0x") + 3), nullptr, 16);
        check(ropa::r2b_path(key) == e.path, "path round trip " + e.path);
        ropa::EffectData fx;
        try { fx = ropa::parse_r2b(d, key); }
        catch (const std::exception& ex) { check(false, e.path + ": " + ex.what()); continue; }
        const auto& h = fx.header;
        const std::uint64_t size = 108ull + h[1] * 116ull + h[2] * 88ull + h[0] * 88ull + h[9] * 240ull + h[4] * 48ull + h[6] * 24ull +
                                   h[5] * 24ull + h[7] * 76ull + h[8] * 120ull;
        check(size == d.size(), e.path + ": sections add up to " + std::to_string(size) + " of " + std::to_string(d.size()) + " bytes");
        check(h[9] == h[0], e.path + ": one driver per particle");
        stats.particles += fx.particles();
        // the raw pair records, to check the packing
        std::multiset<std::tuple<int, int, float, float>> raw;
        std::size_t drivers_ranged = 0;
        const std::size_t at0 = 108 + h[1] * 116ull + h[2] * 88ull + h[0] * 88ull + h[9] * 240ull;
        for (std::uint32_t r = 0; r < h[4]; ++r) {
            const std::size_t at = at0 + 48ull * r;
            float lo, hi;
            const std::uint32_t l = le32(d, at + 16), u = le32(d, at + 20);
            std::memcpy(&lo, &l, 4), std::memcpy(&hi, &u, 4);
            if (le32(d, at + 8) == 0) raw.insert({static_cast<int>(le32(d, at + 4)), static_cast<int>(le32(d, at + 12)), lo, hi});
            else ++drivers_ranged;
        }
        check(drivers_ranged == fx.particles(), e.path + ": every driver gets a range record");
        std::multiset<std::tuple<int, int, float, float>> packed;
        bool unique = true;
        for (const auto& o : fx.distance) {
            std::set<int> seen;
            for (unsigned l = 0; l < 8; ++l) {
                if (o.a[l] < 0) { check(o.b[l] < 0, e.path + ": half-empty lane"); continue; }
                packed.insert({o.a[l], o.b[l], o.lo[l], o.hi[l]});
                unique = seen.insert(o.a[l]).second && unique;
                unique = seen.insert(o.b[l]).second && unique;
            }
        }
        check(unique, e.path + ": no particle twice in one octet");
        check(packed == raw, e.path + ": every particle pair packed once (" + std::to_string(packed.size()) + " of " + std::to_string(raw.size()) + ")");
        stats.pairs += raw.size();
        if (fx.pairs_past_allocation || fx.empty_lanes_past_allocation)
            std::cout << "ROPA " << e.path << ": " << fx.pairs_past_allocation << " pair(s) packed past TU3's initialised octets, "
                      << fx.empty_lanes_past_allocation << " empty lane(s) carried off them\n";
        stats.fixed += static_cast<std::size_t>(std::count(fx.rest_prev_w.begin(), fx.rest_prev_w.end(), -1.f));
    }
    check(stats.files == 141, "miscload.big holds 141 r2b (found " + std::to_string(stats.files) + ")");
}

void tuning(const fs::path& db_big) {
    try {
        const auto t = ropa::load_tuning(load_cas_attrib_database(db_big));
        check(std::fabs(t.frequency.y[7] - 15.7143f) < 1e-3f && std::fabs(t.frequency.x[7] - 19.9023f) < 1e-3f, "frequency curve (+16)");
        check(std::fabs(t.wave.y[7] - 20.4643f) < 1e-3f, "wave curve (+96)");
        check(std::fabs(t.amplitude.y[7] - 0.0027f) < 1e-4f, "amplitude curve (+176)");
        check(t.axis[0] && t.axis[1] && t.axis[2] && !t.fixed_frequency && !t.fixed_wave && !t.fixed_amplitude, "ropa flags");
        check(t.frequency_fixed == std::array<float, 3>{15.f, 5.f, 5.f} && t.wave_fixed == std::array<float, 3>{5.f, 15.f, 15.f},
              "fixed frequency / wave values (384..376, 396..388)");
        check(t.frequency.evaluate(0.f) == 0.f && t.amplitude.evaluate(0.f) == 0.f, "a playing skater's speed 0 reads no flutter");
    } catch (const std::exception& e) { check(false, std::string("tuning: ") + e.what()); }
}

// Every part model in an archive whose material is *_ropa: its r2b exists (CAS) and its vertices map all its particles.
void parts(const BigArchive& archive, const std::string& prefix, ropa::Store& store, bool require_r2b, std::size_t& ropa_parts,
           std::size_t& mapped, const CasPartGeometry** keep, std::vector<CasPartGeometry>& kept) {
    for (const auto& e : archive.entries()) {
        if (!e.path.starts_with(prefix) || !e.path.ends_with(".rx2")) continue;
        std::vector<std::uint8_t> bytes;
        try { bytes = archive.read(e); } catch (...) { continue; }
        if (bytes.size() < 12 || bytes[1] != 'R' || bytes[2] != 'W') continue;
        const auto slash = e.path.rfind('/');
        const auto slot = e.path.substr(e.path.rfind('/', slash - 1) + 1, slash - e.path.rfind('/', slash - 1) - 1);
        CasPartGeometry g;
        try { g = read_cas_part_geometry(bytes, slot, false); } catch (...) { continue; }
        if (!g.ropa()) continue;
        ++ropa_parts;
        const auto fx = store.effect(g.model_key);
        if (!fx) { check(!require_r2b, e.path + ": *_ropa part without data/ropa2/" + ropa::r2b_path(g.model_key)); continue; }
        std::vector<int> hits(fx->particles(), 0);
        bool in_range = g.coord_index.size() == g.model.vertices.size() && g.authored_normal.size() == g.model.vertices.size();
        for (const auto ci : g.coord_index) { if (ci < 0 || static_cast<std::size_t>(ci) >= hits.size()) in_range = false; else ++hits[static_cast<std::size_t>(ci)]; }
        const bool all = in_range && std::find(hits.begin(), hits.end(), 0) == hits.end();
        check(all, e.path + ": its vertices map every particle of " + ropa::r2b_path(g.model_key));
        if (all) ++mapped;
        if (all && !*keep && g.slot == "OuterTorso") { kept.push_back(std::move(g)); *keep = &kept.back(); }
    }
}

void simulate(const CasPartGeometry& shirt, ropa::Store& store) {
    const CasPartGeometry* list[] = {&shirt};
    auto model = compose_cas_skater(list, CasMorphValues{});
    check(model.cloth.size() == 1 && model.cloth[0].vertex_count == model.vertices.size(), "the composed skater lists its cloth part");
    ropa::SkaterCloth cloth(model, store);
    check(cloth.effect_count() == 1, "SkaterCloth builds the shirt's effect");
    if (cloth.empty()) return;
    const std::size_t joints = model.skin->joint_names.size();
    std::vector<std::array<float, 16>> pose(joints);
    double worst = 0.0;
    bool finite = true;
    for (int frame = 0; frame < 360; ++frame) {
        // the skater travels at 6 m/s along x and turns about y (presentation steps of 1/60)
        const float t = static_cast<float>(frame) / 60.f, yaw = 0.8f * std::sin(t * 3.f);
        const float c = std::cos(yaw), s = std::sin(yaw);
        for (auto& m : pose) m = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 6.f * t, 0, 0, 1};
        auto posed = model.vertices;
        for (auto& v : posed) {
            const float x = v.position[0], z = v.position[2];
            v.position[0] = c * x + s * z + 6.f * t, v.position[2] = -s * x + c * z;
        }
        const auto drivers = posed;
        cloth.apply(model, pose, posed, 1.f / 60.f, frame == 0);
        for (std::size_t i = 0; i < posed.size(); ++i) {
            double d2 = 0.0;
            for (unsigned k = 0; k < 3; ++k) { finite = finite && std::isfinite(posed[i].position[k]); d2 += std::pow(posed[i].position[k] - drivers[i].position[k], 2.0); }
            worst = std::max(worst, std::sqrt(d2));
        }
    }
    std::cout << "ROPA shirt: worst particle distance from its skinned vertex over 6 s of travel " << worst * 100.0 << " cm\n";
    check(finite && worst < 0.15, "the shirt stays on the skater (worst " + std::to_string(worst) + " m)");
    // the same travel drawn at 300 fps: the cloth still steps at TU3's 30 Hz presentation, and the frames between steps carry the
    // cloth with the body (no trailing); a paused clock (dt 0, the last second) keeps it on the body too
    {
        ropa::SkaterCloth fast(model, store);
        double far = 0.0;
        for (int frame = 0; frame < 900; ++frame) {
            const float t = static_cast<float>(frame) / 300.f, yaw = 0.8f * std::sin(t * 3.f);
            const float c = std::cos(yaw), s = std::sin(yaw);
            for (auto& m : pose) m = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 6.f * t, 0, 0, 1};
            auto posed = model.vertices;
            for (auto& v : posed) {
                const float x = v.position[0], z = v.position[2];
                v.position[0] = c * x + s * z + 6.f * t, v.position[2] = -s * x + c * z;
            }
            const auto drivers = posed;
            fast.apply(model, pose, posed, frame < 600 ? 1.f / 300.f : 0.f, frame == 0);
            for (std::size_t i = 0; i < posed.size(); ++i) {
                double d2 = 0.0;
                for (unsigned k = 0; k < 3; ++k) d2 += std::pow(posed[i].position[k] - drivers[i].position[k], 2.0);
                far = std::max(far, std::sqrt(d2));
            }
        }
        std::cout << "ROPA shirt at 300 fps: " << fast.step_count() << " cloth steps in 2 s of clock, worst " << far * 100.0 << " cm\n";
        check(fast.step_count() >= 59 && fast.step_count() <= 62, "300 fps steps the cloth at 30 Hz (" + std::to_string(fast.step_count()) + " steps in 2 s)");
        check(far < 0.15, "the 300 fps cloth stays on the skater (worst " + std::to_string(far) + " m)");
    }
    // HOST (user 2026-12-13: cloth drawn as long spikes after loading a demo from another map): the skater jumps 100 m (a demo loaded
    // elsewhere, a teleport) at 60 fps, once on an ordinary frame and once with a 0.5 s clock gap (the reset path); the cloth starts
    // again where the body is, so no particle ends up far from its skinned vertex
    for (const float gap : {1.f / 60.f, 0.5f}) {
        ropa::SkaterCloth c(model, store);
        double far = 0.0;
        for (int frame = 0; frame < 120; ++frame) {
            const float t = static_cast<float>(frame) / 60.f, yaw = 0.8f * std::sin(t * 3.f);
            const float cy = std::cos(yaw), sy = std::sin(yaw), shift = 6.f * t + (frame >= 60 ? 100.f : 0.f);
            for (auto& m : pose) m = {cy, 0, -sy, 0, 0, 1, 0, 0, sy, 0, cy, 0, shift, 0, 0, 1};
            auto posed = model.vertices;
            for (auto& v : posed) {
                const float x = v.position[0], z = v.position[2];
                v.position[0] = cy * x + sy * z + shift, v.position[2] = -sy * x + cy * z;
            }
            const auto drivers = posed;
            c.apply(model, pose, posed, frame == 0 ? 0.f : frame == 60 ? gap : 1.f / 60.f, frame == 0);
            if (frame >= 60)
                for (std::size_t i = 0; i < posed.size(); ++i) {
                    double d2 = 0.0;
                    for (unsigned k = 0; k < 3; ++k) d2 += std::pow(posed[i].position[k] - drivers[i].position[k], 2.0);
                    far = std::max(far, std::sqrt(d2));
                }
        }
        std::cout << "ROPA shirt after a 100 m jump (clock step " << gap << " s): worst " << far * 100.0 << " cm\n";
        check(far < 0.15, "the cloth starts again where the skater jumped to (worst " + std::to_string(far) + " m, clock step " + std::to_string(gap) + " s)");
    }
    // the sidecar round trip
    const auto dir = fs::temp_directory_path() / "skate3_ropa_tests";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const auto bundle = dir / "shirt.s3skater";
    save_skater_model(model, bundle);
    ropa::save_cloth_sidecar(model, bundle);
    check(ropa::cloth_sidecar_current(bundle), "sidecar current for its bundle");
    const auto back = load_skater_model(bundle);
    const auto parts = ropa::load_cloth_sidecar(bundle, back);
    check(parts && parts->size() == 1 && (*parts)[0].particle == model.cloth[0].particle && (*parts)[0].normal == model.cloth[0].normal &&
              (*parts)[0].key == model.cloth[0].key, "sidecar round trip");
    auto other = back;
    other.vertices[0].position[0] += 1.f;
    check(!ropa::load_cloth_sidecar(bundle, other), "a sidecar of another build is ignored");
    fs::remove_all(dir, ec);
}
} // namespace

int main(int argc, char** argv) {
    synthetic();
    tether();
    if (argc < 2) { std::cout << "ropa_tests: synthetic only (no game data dir)\n"; return failures ? 1 : 0; }
    const fs::path data = argv[1];
    const auto misc_path = data / "big" / "miscload.big", db = data / "big" / "db.big", cac = data / "content" / "createacharacter.big",
               marquee = data / "content" / "marquee.big";
    if (!skate3::io::exists(misc_path) || !skate3::io::exists(db) || !skate3::io::exists(cac)) {
        std::cout << "ropa_tests: no game data under " << data.string() << " (skipped)\n";
        return failures ? 1 : 0;
    }
    const BigArchive misc(misc_path);
    R2bStats stats;
    retail_r2b(misc, stats);
    std::cout << "ROPA r2b: " << stats.files << " files, " << stats.particles << " particles, " << stats.pairs << " distance pairs, "
              << stats.fixed << " fixed particles\n";
    tuning(db);
    ropa::Store store(misc_path, db);
    std::size_t ropa_parts = 0, mapped = 0, pro_parts = 0, pro_mapped = 0;
    const CasPartGeometry* shirt = nullptr;
    std::vector<CasPartGeometry> kept;
    kept.reserve(1);
    parts(BigArchive(cac), "data/content/createacharacter/model/cas_db/", store, true, ropa_parts, mapped, &shirt, kept);
    std::cout << "ROPA CAS parts: " << ropa_parts << " with a *_ropa material, " << mapped << " mapped to their r2b\n";
    check(ropa_parts > 0 && mapped == ropa_parts, "every CAS ropa part maps");
    if (skate3::io::exists(marquee)) {
        const CasPartGeometry* none = nullptr;
        std::vector<CasPartGeometry> unused;
        parts(BigArchive(marquee), "data/content/marquee/model/", store, false, pro_parts, pro_mapped, &none, unused);
        std::cout << "ROPA marquee parts: " << pro_parts << " with a *_ropa material, " << pro_mapped << " mapped to their r2b\n";
        check(pro_mapped > 0, "marquee ropa parts map");
    }
    if (shirt) simulate(*shirt, store);
    else check(false, "no OuterTorso ropa part to simulate");
    std::cout << (failures ? "ropa_tests: FAILED " + std::to_string(failures) : std::string("ropa_tests: ok")) << '\n';
    return failures ? 1 : 0;
}
