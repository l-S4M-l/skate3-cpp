// SPDX-License-Identifier: GPL-3.0-only
// ==== skate.Park ==== park_models.hpp against the converted maps it replaces: for every model in private/parks/objects/index.txt,
// the SkateMap read straight from the game data (content/parkassets.big + the DLC packs) is compared field by field with
// load_skate_map(<arena id>.skate) (render_only_collision, as the viewer loads it). Differences the header documents as
// TU3-correct choices are counted separately and do not fail the test; any other difference does.
// Usage: skate3_park_models_tests <game data folder (holds content/parkassets.big)> <private/parks/objects> [DLC folder]
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/object_dropper.hpp"
#include "skate3/assets/park_models.hpp"
#include "skate3/assets/skate_map.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace skate3::assets;

namespace {

struct Field {
    std::size_t models = 0;    // models with at least one difference in this field
    std::size_t elements = 0;  // differing elements
    double max_diff = 0;       // largest numeric difference seen (tolerance fields)
    std::vector<std::string> examples;
};

struct Report {
    std::map<std::string, Field> fields;        // undocumented differences (fail)
    std::map<std::string, Field> documented;    // documented TU3-correct deviations (reported, pass)
    std::map<std::string, std::size_t> compared;
    std::set<std::string> touched;              // fields that differed in the current model

    void bad(const std::string& field, const std::string& asset, const std::string& what, double diff = 0, bool doc = false) {
        auto& f = (doc ? documented : fields)[field];
        ++f.elements;
        f.max_diff = std::max(f.max_diff, diff);
        const auto key = (doc ? "doc:" : "") + field;
        if (touched.insert(key).second) ++f.models;
        if (f.examples.size() < 4) f.examples.push_back(asset + ": " + what);
    }
    void tolerance(const std::string& field, double diff) { auto& f = compared_max[field]; f = std::max(f, diff); }
    std::map<std::string, double> compared_max; // max difference among elements within tolerance
};

std::string str(double v) { char b[64]; std::snprintf(b, sizeof b, "%.9g", v); return b; }

void compare_floats(Report& r, const std::string& field, const std::string& asset, std::size_t index, const float* a, const float* b,
                    int n, double tolerance) {
    double d = 0;
    for (int k = 0; k < n; ++k) d = std::max(d, double(std::fabs(a[k] - b[k])));
    if (!(d <= tolerance)) r.bad(field, asset, "#" + std::to_string(index) + " differs by " + str(d), d);
    else r.tolerance(field, d);
    ++r.compared[field];
}

bool parameter_documented(const std::string& name, const std::string& old_value, const std::string& new_value) {
    // the old parser read the string at word 6 for these float-typed records ("" in every park model): TU3-correct value kept
    return (name == "embeddedDecal" || name == "gamePlayDesignate") && old_value.empty() && !new_value.empty();
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <game data folder> <private/parks/objects> [DLC folder]\n", argv[0]);
        return 2;
    }
    const auto started = std::chrono::steady_clock::now();
    fs::path data = argv[1], objects = argv[2];
    fs::path base_path = data / "content" / "parkassets.big";
    if (!fs::exists(base_path)) base_path = data / "parkassets.big";
    if (!fs::exists(base_path) || !fs::exists(objects / "index.txt")) {
        std::printf("SKIP park_models_tests: %s or %s missing\n", base_path.string().c_str(), (objects / "index.txt").string().c_str());
        return 0;
    }
    std::vector<std::unique_ptr<BigArchive>> owned;
    owned.push_back(std::make_unique<BigArchive>(base_path));
    const auto dlc = argc > 3 ? dlc_bigs_in(argv[3]) : find_dlc_bigs();
    for (const auto& p : dlc) {
        try { owned.push_back(std::make_unique<BigArchive>(p)); }
        catch (const std::exception& e) { std::printf("DLC pack skipped %s: %s\n", p.string().c_str(), e.what()); }
    }
    std::vector<const BigArchive*> archives;
    for (const auto& a : owned) archives.push_back(a.get());
    const ParkModelLibrary library(archives);
    std::printf("archives: %zu (parkassets.big + %zu DLC packs), models indexed: %zu\n", archives.size(), archives.size() - 1, library.model_ids().size());

    struct Line { std::string asset, category; float bounds[6]{}; };
    std::vector<Line> lines;
    {
        std::ifstream index(objects / "index.txt");
        for (std::string text; std::getline(index, text);) {
            std::istringstream in(text);
            Line l;
            if (!(in >> l.asset >> l.category)) continue;
            for (auto& b : l.bounds) in >> b;
            lines.push_back(std::move(l));
        }
    }
    Report report;
    std::size_t full = 0, loaded = 0, vertices = 0, textures = 0, texels = 0, rails = 0;
    std::map<std::string, std::size_t> note_kinds;
    for (const auto& line : lines) {
        report.touched.clear();
        const std::string& asset = line.asset;
        const std::uint64_t id = std::stoull(asset.substr(2), nullptr, 16);
        ParkModel pm;
        SkateMap ref;
        try {
            pm = library.load(id);
        } catch (const std::exception& e) { report.bad("load", asset, e.what()); continue; }
        try {
            SkateLoadOptions o; o.render_only_collision = true;
            ref = load_skate_map(objects / (asset + ".skate"), o);
        } catch (const std::exception& e) { report.bad("reference load", asset, e.what()); continue; }
        // a picture of the player's team stands in a slot of its own, after the others: the converted maps know only the texture it starts with
        for (const auto& s : pm.map.team_surfaces) {
            const auto start = static_cast<std::uint32_t>(std::find_if(pm.map.textures.begin(), pm.map.textures.end(), [&](const auto& t) { return t.name == s.start; }) - pm.map.textures.begin() + 1);
            for (auto& material : pm.map.materials) {
                for (auto& t : material.textures) if (t == s.texture) t = start;
                if (material.retail) for (auto& b : material.retail->bindings) if (b.texture == s.texture) b.texture = start;
            }
        }
        pm.map.textures.resize(pm.map.textures.size() - pm.map.team_surfaces.size());
        ++loaded;
        for (const auto& n : pm.notes) ++note_kinds[n.substr(0, n.find(':'))];
        const SkateMap& m = pm.map;
        // header
        if (m.name != ref.name) report.bad("map.name", asset, m.name + " vs " + ref.name);
        if (m.version != ref.version) report.bad("map.version", asset, std::to_string(m.version));
        if (m.spawn != ref.spawn || m.heading != ref.heading || m.environment != ref.environment) report.bad("map.spawn/environment", asset, "differs");
        if (pm.category != line.category) report.bad("index.category", asset, pm.category + " vs " + line.category);
        for (int k = 0; k < 3; ++k) {
            const double d = std::max(std::fabs(double(pm.bounds_min[k]) - line.bounds[k]), std::fabs(double(pm.bounds_max[k]) - line.bounds[3 + k]));
            if (d > 6e-5) report.bad("index.bounds", asset, "axis " + std::to_string(k) + " by " + str(d), d);
        }
        // counts
        const auto count = [&](const char* field, std::size_t a, std::size_t b) {
            ++report.compared[field];
            if (a != b) { report.bad(field, asset, std::to_string(a) + " vs " + std::to_string(b)); return false; }
            return true;
        };
        const bool same_vertices = count("vertex.count", m.geometry.vertices.size(), ref.geometry.vertices.size());
        const bool same_indices = count("index.count", m.geometry.indices.size(), ref.geometry.indices.size());
        const bool same_materials = count("material.count", m.materials.size(), ref.materials.size());
        const bool same_textures = count("texture.count", m.textures.size(), ref.textures.size());
        const bool same_rails = count("rail.count", m.rails.size(), ref.rails.size());
        count("collision.count", m.geometry.collision.size(), ref.geometry.collision.size());
        // vertices
        if (same_vertices) {
            vertices += m.geometry.vertices.size();
            for (std::size_t i = 0; i < m.geometry.vertices.size(); ++i) {
                const auto &a = m.geometry.vertices[i], &b = ref.geometry.vertices[i];
                compare_floats(report, "vertex.position", asset, i, a.position, b.position, 3, 1e-4);
                compare_floats(report, "vertex.normal", asset, i, a.normal, b.normal, 3, 1e-4);
                compare_floats(report, "vertex.uv", asset, i, a.uv, b.uv, 2, 1e-4);
                compare_floats(report, "vertex.lightmap_uv", asset, i, a.lightmap_uv, b.lightmap_uv, 2, 1e-4);
                compare_floats(report, "vertex.decal_uv", asset, i, a.decal_uv, b.decal_uv, 2, 1e-4);
                if (a.material != b.material) report.bad("vertex.material", asset, "#" + std::to_string(i));
                int fd = 0;
                for (int k = 0; k < 4; ++k) fd = std::max(fd, std::abs(int(a.tangent_frame[k]) - int(b.tangent_frame[k])));
                ++report.compared["vertex.tangent_frame"];
                if (fd > 1) report.bad("vertex.tangent_frame", asset, "#" + std::to_string(i) + " by " + std::to_string(fd), fd);
                else report.tolerance("vertex.tangent_frame", fd);
            }
        }
        if (same_indices) {
            ++report.compared["index.values"];
            for (std::size_t i = 0; i < m.geometry.indices.size(); ++i)
                if (m.geometry.indices[i] != ref.geometry.indices[i]) { report.bad("index.values", asset, "#" + std::to_string(i)); break; }
        }
        // materials
        if (same_materials)
            for (std::size_t i = 0; i < m.materials.size(); ++i) {
                const auto &a = m.materials[i], &b = ref.materials[i];
                const std::string at = "material " + std::to_string(i);
                ++report.compared["material"];
                if (a.name != b.name) report.bad("material.name", asset, at + " " + a.name + " vs " + b.name);
                if (a.flags != b.flags || a.friction != b.friction || a.restitution != b.restitution || a.colour != b.colour || a.roughness != b.roughness ||
                    a.emissive != b.emissive || a.indirect_strength != b.indirect_strength || a.alpha_cutoff != b.alpha_cutoff || a.audio != b.audio ||
                    a.physics != b.physics || a.pattern != b.pattern)
                    report.bad("material.scalars", asset, at);
                if (a.textures != b.textures) report.bad("material.textures", asset, at);
                if (a.alpha_mode != b.alpha_mode) report.bad("material.alpha_mode", asset, at + " " + std::to_string(a.alpha_mode) + " vs " + std::to_string(b.alpha_mode));
                if (a.depth_layer != b.depth_layer) report.bad("material.depth_layer", asset, at);
                if (a.retail.has_value() != b.retail.has_value()) { report.bad("material.retail", asset, at + " presence"); continue; }
                if (!a.retail) continue;
                const auto &ra = *a.retail, &rb = *b.retail;
                if (ra.guid != rb.guid) report.bad("retail.guid", asset, at);
                if (ra.handle != rb.handle) report.bad("retail.handle", asset, at);
                if (ra.group != rb.group) report.bad("retail.group", asset, at + " " + std::to_string(ra.group) + " vs " + std::to_string(rb.group));
                if (ra.shader != rb.shader) report.bad("retail.shader", asset, at + " " + ra.shader + " vs " + rb.shader);
                if (ra.family != rb.family) report.bad("retail.family", asset, at);
                if (ra.render_flags != rb.render_flags) report.bad("retail.render_flags", asset, at);
                bool bindings_same = ra.bindings.size() == rb.bindings.size();
                for (std::size_t k = 0; bindings_same && k < ra.bindings.size(); ++k) {
                    const auto &x = ra.bindings[k], &y = rb.bindings[k];
                    bindings_same = x.role == y.role && x.texture == y.texture && x.uv_set == y.uv_set && x.clamp_u == y.clamp_u && x.clamp_v == y.clamp_v;
                }
                if (!bindings_same) report.bad("retail.bindings", asset, at);
                bool documented_parameter = false, parameters_same = ra.parameters.size() == rb.parameters.size();
                for (std::size_t k = 0; parameters_same && k < ra.parameters.size(); ++k) {
                    const auto &x = ra.parameters[k], &y = rb.parameters[k];
                    if (x.name != y.name || x.values.size() != y.values.size()) { parameters_same = false; break; }
                    for (std::size_t v = 0; v < x.values.size(); ++v)
                        if (x.values[v] != y.values[v]) {
                            if (parameter_documented(x.name, y.values[v], x.values[v])) {
                                documented_parameter = true;
                                report.bad("retail.parameters (float value; old parser stored \"\")", asset, at + " " + x.name + "=" + x.values[v], 0, true);
                            } else {
                                parameters_same = false;
                                report.bad("retail.parameters", asset, at + " " + x.name + ": " + x.values[v] + " vs " + y.values[v]);
                            }
                        }
                }
                if (!parameters_same && ra.parameters.size() != rb.parameters.size()) report.bad("retail.parameters", asset, at + " count");
                if (ra.provenance_json != rb.provenance_json) report.bad("retail.provenance", asset, at + " " + ra.provenance_json + " vs " + rb.provenance_json);
                if (!documented_parameter) {
                    ++report.compared["retail.definition bytes"];
                    if (a.retail_definition != b.retail_definition) report.bad("retail.definition bytes", asset, at);
                }
            }
        // textures
        if (same_textures)
            for (std::size_t i = 0; i < m.textures.size(); ++i) {
                const auto &a = m.textures[i], &b = ref.textures[i];
                const auto& info = pm.textures[i];
                ++textures;
                if (a.name != b.name) report.bad("texture.name", asset, a.name + " vs " + b.name);
                if (a.width != b.width || a.height != b.height || a.colour_space != b.colour_space) {
                    report.bad("texture.size", asset, a.name + " " + std::to_string(a.width) + "x" + std::to_string(a.height) + " vs " +
                                                       std::to_string(b.width) + "x" + std::to_string(b.height));
                    continue;
                }
                std::size_t differing = 0;
                int max_diff = 0;
                for (std::size_t k = 0; k < a.rgba.size(); ++k)
                    if (a.rgba[k] != b.rgba[k]) { ++differing; max_diff = std::max(max_diff, std::abs(int(a.rgba[k]) - int(b.rgba[k]))); }
                texels += a.rgba.size() / 4;
                ++report.compared["texture.rgba"];
                if (differing) {
                    const std::string what = a.name + " format " + std::to_string(info.format) + " " + std::to_string(a.width) + "x" + std::to_string(a.height) +
                                             " " + std::to_string(differing) + " bytes, max " + std::to_string(max_diff);
                    // a cube strip: the converter's texture entries carry no cube_faces, so its writer flipped the strip's rows
                    bool flipped_equal = info.dimension == 3;
                    const std::size_t pitch = std::size_t(a.width) * 4;
                    for (std::uint32_t y = 0; flipped_equal && y < a.height; ++y)
                        flipped_equal = std::equal(a.rgba.begin() + std::ptrdiff_t(y * pitch), a.rgba.begin() + std::ptrdiff_t((y + 1) * pitch),
                                                   b.rgba.begin() + std::ptrdiff_t((a.height - 1 - y) * pitch));
                    if (flipped_equal) report.bad("texture.rgba (cube strip kept unflipped; the converter's writer flipped it)", asset, what, max_diff, true);
                    else if (info.packed_tail && info.format != 4) report.bad("texture.rgba (packed mip tail read at its offset; old decoder read the tile origin)", asset, what, max_diff, true);
                    else report.bad("texture.rgba", asset, what, max_diff);
                }
            }
        // rails
        if (same_rails)
            for (std::size_t i = 0; i < m.rails.size(); ++i) {
                ++rails;
                const auto &a = m.rails[i], &b = ref.rails[i];
                if (a.name != b.name) report.bad("rail.name", asset, a.name + " vs " + b.name);
                if (a.closed != b.closed) report.bad("rail.closed", asset, a.name);
                if (a.native != b.native || a.points != b.points) report.bad("rail.native", asset, a.name);
            }
        bool clean = true;
        for (const auto& t : report.touched) if (!t.starts_with("doc:")) clean = false;
        if (clean) ++full;
    }

    // the recipe path: load_park_model(archives, recipe item) agrees with the library
    std::size_t recipe_items = 0, recipe_models = 0, recipe_converted = 0;
    {
        std::set<std::string> converted;
        for (const auto& l : lines) converted.insert(l.asset);
        const auto recipes = load_park_recipes(archives);
        std::set<std::uint64_t> seen;
        const DropperCatalogItem* probe = nullptr;
        for (const auto& item : recipes) {
            if (!item.arena_id || !seen.insert(item.arena_id).second) continue;
            ++recipe_items;
            if (library.has_model(item.arena_id)) ++recipe_models;
            char name[24];
            std::snprintf(name, sizeof name, "0x%016llx", static_cast<unsigned long long>(item.arena_id));
            if (converted.contains(name)) { ++recipe_converted; if (!probe) probe = &item; }
        }
        if (probe) {
            const auto a = load_park_model(archives, *probe);
            const auto b = library.load(probe->arena_id).map;
            ++report.compared["recipe path"];
            if (a.geometry.vertices.size() != b.geometry.vertices.size() || a.textures.size() != b.textures.size() || a.materials.size() != b.materials.size())
                report.bad("recipe path", probe->name, "load_park_model(recipe item) differs from the library");
            // the uncached and the header-only paths
            ParkModelOptions uncached; uncached.cache_textures = false;
            ParkModelOptions headers; headers.decode_textures = false;
            const auto c = library.load(probe->arena_id, uncached).map, h = library.load(probe->arena_id, headers).map;
            ++report.compared["options paths"];
            bool same = c.textures.size() == b.textures.size() && h.textures.size() == b.textures.size();
            for (std::size_t i = 0; same && i < b.textures.size(); ++i)
                same = c.textures[i].rgba == b.textures[i].rgba && h.textures[i].rgba.empty() && h.textures[i].width == b.textures[i].width &&
                       h.textures[i].height == b.textures[i].height && h.textures[i].name == b.textures[i].name;
            if (!same) report.bad("options paths", probe->name, "cache_textures = false / decode_textures = false differ");
        }
    }

    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::printf("models in index.txt: %zu, loaded: %zu, fully matching: %zu (%.2f %%), vertices %zu, textures %zu (%zu texels), rails %zu, %.1f s\n",
                lines.size(), loaded, full, lines.empty() ? 0.0 : 100.0 * double(full) / double(lines.size()), vertices, textures, texels, rails, seconds);
    std::printf("recipe items with a model id: %zu, model in the archives: %zu, converted (index.txt): %zu; texture cache %zu\n", recipe_items,
                recipe_models, recipe_converted, library.cached_textures());
    for (const auto& [field, n] : report.compared) {
        const auto it = report.compared_max.find(field);
        std::printf("  compared %-24s %8zu%s\n", field.c_str(), n, it != report.compared_max.end() ? (" (max diff within tolerance " + str(it->second) + ")").c_str() : "");
    }
    for (const auto& [kind, n] : note_kinds) std::printf("  note: %s x%zu\n", kind.c_str(), n);
    for (const auto& [field, f] : report.documented) {
        std::printf("DOCUMENTED %s: %zu models, %zu elements\n", field.c_str(), f.models, f.elements);
        for (const auto& e : f.examples) std::printf("    %s\n", e.c_str());
    }
    for (const auto& [field, f] : report.fields) {
        std::printf("MISMATCH %s: %zu models, %zu elements, max diff %s\n", field.c_str(), f.models, f.elements, str(f.max_diff).c_str());
        for (const auto& e : f.examples) std::printf("    %s\n", e.c_str());
    }
    if (!report.fields.empty()) { std::printf("FAIL park_models_tests\n"); return 1; }
    std::printf("PASS park_models_tests\n");
    return 0;
}
