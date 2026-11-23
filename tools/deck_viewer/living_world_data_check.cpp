// SPDX-License-Identifier: GPL-3.0-only
// ==== retail direct ==== Builds worlds' living-world files from the game data (living_world_data.hpp) and compares them, through the
// game's own loaders, with the converted files tools/livingworld wrote (a reference folder such as skate 3 cpp's private/livingworld).
//   skate3_living_world_data_check <game data folder (big/, content/)> <reference folder> <out folder> [world ...]
// Default worlds: University DownTown Industrial AGPark. Exit 0 when every compared file agrees.
#include "camera_road.hpp"
#include "challenge_ai_lines.hpp"
#include "living_world_data.hpp"
#include "living_world_nav.hpp"
#include "skate3/assets/cas_sources.hpp"

#include <cmath>
#include <iostream>
#include <map>

namespace lw = skate3::viewer::living_world;
namespace data = skate3::viewer::living_world_data;

namespace {
int failures = 0;
bool with_tricks = false; // trick class / variant come from the TU3 image, which this check does not map
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "  MISMATCH " << what << '\n'; }
}
bool close(double a, double b, double tol = 2e-3) { return std::abs(a - b) <= tol * std::max(1.0, std::abs(b)); }
template <class A> bool close_all(const A& a, const A& b, double tol = 2e-3) {
    for (std::size_t i = 0; i < a.size(); ++i) if (!close(a[i], b[i], tol)) return false;
    return true;
}

void census(const std::filesystem::path& mine, const std::filesystem::path& ref) {
    const auto a = lw::Census::load(mine), b = lw::Census::load(ref);
    check(a.keys.size() == b.keys.size(), "census keys " + std::to_string(a.keys.size()) + " vs " + std::to_string(b.keys.size()));
    for (std::size_t i = 0; i < std::min(a.keys.size(), b.keys.size()); ++i) {
        const auto& x = a.keys[i];
        const auto& y = b.keys[i];
        const std::string k = "census key " + y.name;
        check(x.vehicle == y.vehicle && x.count == y.count, k + " kind / count");
        check(x.rects == y.rects, k + " rects " + std::to_string(x.rects.size()) + " vs " + std::to_string(y.rects.size()));
        check(x.categories.size() == y.categories.size(), k + " categories");
        for (std::size_t c = 0; c < std::min(x.categories.size(), y.categories.size()); ++c)
            check(close(x.categories[c].probability, y.categories[c].probability, 1e-5) && x.categories[c].recipes == y.categories[c].recipes,
                  k + " category " + std::to_string(c));
    }
    check(a.looks.size() == b.looks.size(), "census models " + std::to_string(a.looks.size()) + " vs " + std::to_string(b.looks.size()));
    for (const auto& [recipe, y] : b.looks) {
        const auto* x = a.look(recipe);
        if (!x) { check(false, "census model " + recipe + " missing"); continue; }
        check(x->category == y.category && close_all(x->opacity_low, y.opacity_low) && close_all(x->opacity_high, y.opacity_high) &&
                  x->red.size() == y.red.size() && x->blue.size() == y.blue.size() && close_all(x->collision_main, y.collision_main) &&
                  close_all(x->collision_arm, y.collision_arm),
              "census model " + recipe);
    }
    std::cout << "  census: " << a.keys.size() << " keys, " << a.looks.size() << " models\n";
}

void rain(const std::filesystem::path& mine, const std::filesystem::path& ref) {
    const auto a = lw::Roads::load(mine), b = lw::Roads::load(ref);
    check(a.roads.size() == b.roads.size(), "roads " + std::to_string(a.roads.size()) + " vs " + std::to_string(b.roads.size()));
    std::map<std::string, const lw::Road*> by_id;
    for (const auto& r : a.roads) by_id[r.id + '|' + r.pin_b] = &r; // a passage's id repeats per out road (Roads::load)
    std::size_t compared = 0;
    for (std::size_t i = 0; i < b.roads.size(); ++i) { // in order (a passage's id repeats per lane pair); by id when the order differs
        const auto& y = b.roads[i];
        const auto it = by_id.find(y.id + '|' + y.pin_b);
        if (it == by_id.end()) { check(false, "road " + y.id + " missing"); continue; }
        const auto& x = i < a.roads.size() && a.roads[i].id == y.id && a.roads[i].pin_b == y.pin_b ? a.roads[i] : *it->second;
        bool ok = x.pin_a == y.pin_a && x.pin_b == y.pin_b && close(x.speed_limit, y.speed_limit) && x.lanes == y.lanes &&
                  close(x.lane_width, y.lane_width) && x.segments.size() == y.segments.size() && x.out.has_value() == y.out.has_value();
        for (std::size_t s = 0; ok && s < x.segments.size(); ++s)
            ok = close_all(x.segments[s].p0, y.segments[s].p0) && close_all(x.segments[s].p1, y.segments[s].p1) &&
                 close_all(x.segments[s].t0, y.segments[s].t0) && close_all(x.segments[s].t1, y.segments[s].t1) &&
                 close(x.segments[s].length, y.segments[s].length) && close_all(x.segments[s].arc, y.segments[s].arc);
        check(ok, "road " + y.id);
        ++compared;
    }
    std::cout << "  roads: " << a.roads.size() << " (with passages), " << compared << " compared\n";
}

void surface(const std::filesystem::path& mine, const std::filesystem::path& ref) {
    const auto a = deck_camera_road::RoadSurface::load(mine), b = deck_camera_road::RoadSurface::load(ref);
    check(a.tris.size() == b.tris.size(), "road surface triangles " + std::to_string(a.tris.size()) + " vs " + std::to_string(b.tris.size()));
    std::size_t same = 0;
    for (std::size_t i = 0; i < std::min(a.tris.size(), b.tris.size()); ++i)
        same += close_all(a.tris[i].x, b.tris[i].x, 1e-4) && close_all(a.tris[i].z, b.tris[i].z, 1e-4);
    check(same == b.tris.size(), "road surface: " + std::to_string(same) + " of " + std::to_string(b.tris.size()) + " triangles equal in order");
    std::cout << "  road surface: " << a.tris.size() << " triangles\n";
}

void navmesh(const std::filesystem::path& mine, const std::filesystem::path& ref) {
    const auto a = lw::NavMesh::load(mine), b = lw::NavMesh::load(ref);
    std::size_t la = 0, lb = 0;
    for (const auto& l : a.links) la += l.size();
    for (const auto& l : b.links) lb += l.size();
    check(a.polygons.size() == b.polygons.size() && a.vertices.size() == b.vertices.size(),
          "navmesh polygons / vertices " + std::to_string(a.polygons.size()) + '/' + std::to_string(a.vertices.size()) + " vs " +
              std::to_string(b.polygons.size()) + '/' + std::to_string(b.vertices.size()));
    check(la == lb, "navmesh links " + std::to_string(la) + " vs " + std::to_string(lb));
    std::size_t same = 0;
    for (std::size_t i = 0; i < std::min(a.vertices.size(), b.vertices.size()); ++i) same += close_all(a.vertices[i], b.vertices[i], 1e-4);
    check(same == b.vertices.size(), "navmesh: " + std::to_string(same) + " of " + std::to_string(b.vertices.size()) + " vertices equal in order");
    std::cout << "  navmesh: " << a.polygons.size() << " polygons, " << la << " links\n";
}

void aipath(const std::filesystem::path& mine, const std::filesystem::path& ref) {
    const auto a = lw::AiPaths::load(mine), b = lw::AiPaths::load(ref);
    check(a.paths.size() == b.paths.size() && a.recordings == b.recordings,
          "AI paths " + std::to_string(a.paths.size()) + '/' + std::to_string(a.recordings) + " vs " + std::to_string(b.paths.size()) + '/' +
              std::to_string(b.recordings));
    std::size_t same = 0, nodes = 0;
    for (std::size_t i = 0; i < std::min(a.paths.size(), b.paths.size()); ++i) {
        const auto& x = a.paths[i];
        const auto& y = b.paths[i];
        bool ok = x.nodes.size() == y.nodes.size();
        for (std::size_t n = 0; ok && n < x.nodes.size(); ++n) {
            const auto& p = x.nodes[n];
            const auto& q = y.nodes[n];
            ok = close_all(p.position, q.position) && close_all(p.velocity, q.velocity) && close_all(p.board, q.board) && close_all(p.skater, q.skater) &&
                 p.frames == q.frames && p.event == q.event && p.flags == q.flags && p.trick == q.trick && p.width == q.width &&
                 (!with_tricks || (p.trick_class == q.trick_class && p.trick_variant == q.trick_variant)); // the reference's need the TU3 image
        }
        same += ok;
        nodes += x.nodes.size();
    }
    check(same == b.paths.size(), "AI paths: " + std::to_string(same) + " of " + std::to_string(b.paths.size()) + " equal in order");
    std::cout << "  AI paths: " << a.paths.size() << " copies of " << a.recordings << " recordings, " << nodes << " nodes\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 4) { std::cerr << "usage: skate3_living_world_data_check <game data> <reference folder> <out folder> [world ...]\n"; return 2; }
    const std::filesystem::path game = argv[1], reference = argv[2], out = argv[3];
    std::vector<std::string> worlds;
    for (int i = 4; i < argc; ++i) worlds.emplace_back(argv[i]);
    if (worlds.empty()) worlds = {"University", "DownTown", "Industrial", "AGPark"};
    data::Inputs in;
    in.data_dir = game;
    in.dlc_bigs = skate3::assets::find_dlc_bigs();
    for (const auto& world : worlds) {
        std::cout << "== " << world << '\n';
        const auto files = data::ensure(in, world, out, std::cout);
        const auto ref = [&](const char* ext) { return reference / (world + ext); };
        const auto compare = [&](const std::filesystem::path& mine, const char* ext, auto&& fn) {
            const bool have_ref = skate3::io::exists(ref(ext));
            if (mine.empty() != !have_ref) check(false, std::string(ext) + (mine.empty() ? " not built but the reference has one" : " built, no reference"));
            if (!mine.empty() && have_ref) try { fn(mine, ref(ext)); } catch (const std::exception& e) { check(false, std::string(ext) + ": " + e.what()); }
        };
        compare(files.census, ".s3census", census);
        compare(files.rain, ".s3rain", rain);
        compare(files.roads, ".s3roads", surface);
        compare(files.navmesh, ".s3navmesh", navmesh);
        compare(files.aipath, ".s3aipath", aipath);
    }
    std::cout << (failures ? "LIVING_WORLD_DATA_CHECK FAILED: " + std::to_string(failures) + " mismatch(es)\n" : std::string("LIVING_WORLD_DATA_CHECK OK\n"));
    return failures ? 1 : 0;
}
