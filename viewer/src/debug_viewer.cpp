#include "skate3/viewer/debug_viewer.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/game_files.hpp"
#include "skate3/assets/world_cull.hpp"
#include "skate3/assets/apt_renderer.hpp"
#include "skate3/assets/skate_map.hpp"
#include "skate3/assets/skater_model.hpp"
#include "skate3/assets/ropa.hpp" // ==== cloth / hair ==== TU3 ROPA (research/CLOTH_HAIR.md)
#include "skate3/render/animation_time.hpp"
#include "skate3/render/collision_mesh.hpp"
#include "skate3/park_collision.hpp"
#include "skate3/render/gizmos.hpp"
#include "skate3/render/png_writer.hpp"
#include "skate3/render/shadows.hpp"
#include "skate3/render/visual_map.hpp"
#include "retail_shadows.hpp"
#include "retail_world.hpp"
#include "character_scene_lighting.hpp"
#include "skate3/viewer/scene_sun.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/park_models.hpp"
#include "skate3/assets/world_texture_stream.hpp"
#include "skate3/assets/world_district.hpp"
#include "skate3/assets/cas_originals.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include <mutex>
#include <sstream>
#include <deque>
#include <limits>
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/cas_set.hpp" // ==== Create-A-Skater ==== the character-creator set from miscload.big
#include "skate3/assets/trick_guide.hpp" // ==== trick guide ==== the trick guide stage from miscload.big
#include "win32_window.hpp"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include <psapi.h>
#include <share.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <exception>
#include <execution>
#include <future>
#include <source_location>
#include <thread>
#include <chrono>
#include <cmath>
#include <map>
#include <numeric>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace skate3::viewer {
using namespace skate3::render;

namespace {
// ==== world streaming ==== HOST test switch: SKATE3_MODEL_TEXTURES_RGBA=1 keeps the character / board bundles' and the park /
// dropper models' textures as RGBA (the path before they used the game's originals), for A/B comparisons.
bool model_textures_rgba() {
    static const bool on = [] {
        char* v = nullptr; std::size_t n = 0;
        const bool set = _dupenv_s(&v, &n, "SKATE3_MODEL_TEXTURES_RGBA") == 0 && v && *v && *v != '0';
        std::free(v);
        return set;
    }();
    return on;
}
// ==== skate.Park ==== a park model: from the game data (DebugViewerOptions::park_models) when it holds the model (arena 0 = the id
// the path's stem names, "0x<arena id>"), else the converted .skate at `path` (HOST fallback). decode_textures false: a model only
// its rails / collision are taken from (a live park piece the host draws from the palette).
assets::SkateMap load_park_object_model(const DebugViewerOptions& options, const std::filesystem::path& path, std::uint64_t arena,
                                        bool decode_textures) {
    if (!arena) {
        const auto stem = path.stem().string();
        if (stem.size() == 18 && stem.compare(0, 2, "0x") == 0) try { arena = std::stoull(stem.substr(2), nullptr, 16); } catch (const std::exception&) {}
    }
    if (arena && options.park_models && options.park_models->has_model(arena)) {
        assets::ParkModelOptions load; load.decode_textures = decode_textures; load.render_only_collision = true;
        load.original_textures = decode_textures && !model_textures_rgba(); // ==== world streaming ==== the stored format and mips, not RGBA
        return options.park_models->load(arena, load).map;
    }
    assets::SkateLoadOptions load; load.render_only_collision = true; load.decode_textures = decode_textures;
    return assets::load_skate_map(path, load);
}
// Pose slots of a rigid bundle (living world extra actor): one per owning body.
std::size_t rigid_body_count(const assets::SkaterModel& model) {
    std::size_t count = 0;
    for (const auto body : model.rigid_bodies) count = std::max<std::size_t>(count, static_cast<std::size_t>(body) + 1);
    return count;
}
const char* const filter_names[] = {"none", "surface", "group", "mesh"};

void print_controls() {
    std::cout <<
        "Controls (debug camera only - not player movement):\n"
        "  RMB drag look/orbit | WASD move | Q/E down/up | Shift x5 | Ctrl x0.2 | wheel speed / follow distance\n"
        "  LMB pick triangle (prints surface/group/mesh/edges/sidedness)\n"
        "  1-6 collision colour: shaded surface group mesh sidedness edges | Z wire off/overlay/only\n"
        "  I isolate picked surface/group/mesh | O clear isolation\n"
        "  C collision on/off | G gizmos on/off | X gizmos x-ray | J board shadow (deck AO) | K dynamic shadows | R spawn view | B overview\n"
        "  F follow first/last published body on/off\n"
        "  L cycle camera: low -> standard follow -> free -> low\n"
        "  F3 frame-rate cap (--max-frame-rate) on/off | Alt+Enter borderless window on/off\n"
        "  M visual map on/off | V map view lit/albedo/lightmap/material/decal | [ ] basic exposure\n"
        "  P screenshot (internal render image, unscaled) | F1 help | Esc quit\n";
}

std::wstring widen(const std::string& s) { return {s.begin(), s.end()}; }

// F1 in the game (debug_controls off): hide / show the console window the launcher opened, without taking focus from the game.
// The state is kept here: under Windows Terminal GetConsoleWindow is a pseudo window whose visibility does not read back.
void toggle_console_window() {
    static bool hidden = false;
    const HWND console = GetConsoleWindow();
    if (!console) return;
    hidden = !hidden;
    ShowWindow(console, hidden ? SW_HIDE : SW_SHOWNOACTIVATE);
    std::cout << "CONSOLE " << (hidden ? "hidden" : "shown") << " (F1)\n";
}

Mat4 skater_view_projection(const Mat4& view_projection, const BodyTransform& body, QuaternionOrder order, float scale) {
    const Basis basis = quaternion_to_basis(body.rotation, order);
    Mat4 model{};
    for (std::size_t c = 0; c < 3; ++c) {
        model[c * 4 + 0] = basis[c].x * scale;
        model[c * 4 + 1] = basis[c].y * scale;
        model[c * 4 + 2] = basis[c].z * scale;
    }
    model[12] = body.position[0];
    model[13] = body.position[1];
    model[14] = body.position[2];
    model[15] = 1.f;
    return multiply(view_projection, model);
}

} // namespace

// ==== world streaming ==== the district's own world stream (find_district_stream): a base district's content/worldDIST_<map stem>.big
// under the game data, else a DLC pack (find_dlc_bigs) holding the world stream data/content/world/stream/DIST_<stem> or <stem>
// (Dist_Zen, DLC_DW_MegaCompund: the directory match is case-insensitive).
std::string DistrictStream::describe() const {
    return pack.empty() ? (data_dir / "content").string() : pack.string() + ":" + directory;
}
std::optional<DistrictStream> find_district_stream(const std::filesystem::path& map, const std::optional<std::filesystem::path>& game_big_dir) {
    if (map.extension() != ".skate" || map.stem() == "CreateSkater" || map.stem() == assets::trick_guide::kSetName) return std::nullopt;
    const std::string stem = map.stem().string();
    std::string key = stem;
    for (auto& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    static std::mutex mutex;
    static std::map<std::string, std::optional<DistrictStream>> cache;
    static std::optional<std::filesystem::path> remembered; // the last game_big_dir given: callers without one (travel lookups) use it
    std::optional<std::filesystem::path> big_dir;
    {
        std::lock_guard lock(mutex);
        if (game_big_dir) remembered = game_big_dir;
        big_dir = remembered;
        if (big_dir) key += "|" + big_dir->string();
        if (const auto it = cache.find(key); it != cache.end()) return it->second;
    }
    std::optional<DistrictStream> found;
    std::vector<std::filesystem::path> roots;
    if (big_dir) roots.push_back(big_dir->parent_path());
    if (const auto prepared = skate3::game_files::data_dir(); !prepared.empty()) roots.push_back(prepared); // ==== dev setup ====
    roots.push_back("private/game-data");
    roots.push_back("../skate 3 data/game/data");
    roots.push_back("../data"); // the playtest layout's game data (the deck viewer's ../data/big default)
    for (const auto& root : roots) {
        std::error_code ec;
        if (skate3::io::is_regular_file(root / "content" / ("worldDIST_" + stem + ".big"), ec)) { found = DistrictStream{root, {}, {}}; break; }
    }
    if (!found) {
        std::vector<std::filesystem::path> packs;
        try { packs = assets::find_dlc_bigs(); } catch (const std::exception&) {}
        for (const auto& pack : packs) {
            for (const std::string& dir : {"DIST_" + stem, stem}) {
                try { assets::WorldArchive probe(assets::WorldStreamLocation{pack, dir}); found = DistrictStream{{}, pack, dir}; break; }
                catch (const std::exception&) {}
            }
            if (found) break;
        }
        if (found) // the base game's data (db.big, global_locators): the DLC district's start
            for (const auto& root : roots)
                if (std::error_code ec; skate3::io::is_regular_file(root / "big" / "db.big", ec)) { found->data_dir = root; break; }
    }
    std::lock_guard lock(mutex);
    cache[key] = found;
    return found;
}
bool map_available(const std::filesystem::path& map, const std::optional<std::filesystem::path>& game_big_dir) {
    std::error_code ec;
    if (map.empty()) return false;
    if (skate3::io::is_regular_file(map, ec)) return true;
    return find_district_stream(map, game_big_dir).has_value();
}
namespace {
std::unique_ptr<assets::WorldArchive> open_district_archive(const DistrictStream& s, const std::string& stem) {
    if (s.pack.empty()) return std::make_unique<assets::WorldArchive>(s.data_dir, stem);
    return std::make_unique<assets::WorldArchive>(assets::WorldStreamLocation{s.pack, s.directory});
}
// The archive's identity for the load caches (path, size, time): the cached district / collision tree is reused only for the same file.
std::string district_identity(const DistrictStream& s, const std::string& stem) {
    const auto file = s.pack.empty() ? s.data_dir / "content" / ("worldDIST_" + stem + ".big") : s.pack;
    std::error_code ec;
    const auto size = skate3::io::file_size(file, ec);
    const auto stamp = skate3::io::last_write_time(file, ec).time_since_epoch().count();
    return "stream|" + std::filesystem::absolute(file).lexically_normal().string() + "|" + s.directory + "|" + std::to_string(size) + "|" + std::to_string(stamp);
}
// The district read from its world stream (assets/world_district.hpp), with its start (resolve_district_start, the converter's choice
// on retail data). The last one read is kept: a CAS visit or a reload of the same archive copies it instead of reading again (the
// copy is working data: lighting and the upload move parts of it; the textures are shared).
// HOST: the converter's spawn for a district without a start locator (map_writer.py SpawnSelector, kept so the native district lands
// where its converted package did): districts at most 500 m across take ground_spawn (the walkable ground nearest the area-weighted
// centre of the flat surfaces: the lowest surface at its XZ, 2.5 m headroom, no ground over 1 m lower within 25 m; first 512
// candidates by distance), else the upward triangle whose centroid is nearest the origin; 1 m above the surface.
std::optional<std::array<float, 3>> converter_spawn(const std::vector<Triangle>& triangles) {
    struct T { std::array<double, 3> a, ab, ac, low, high, centre; double length, cross_y, det; };
    std::vector<T> all;
    all.reserve(triangles.size());
    std::array<double, 3> lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    for (const auto& tri : triangles) {
        T o{};
        const std::array<double, 3> a{tri.points[0].x, tri.points[0].y, tri.points[0].z}, b{tri.points[1].x, tri.points[1].y, tri.points[1].z},
            c{tri.points[2].x, tri.points[2].y, tri.points[2].z};
        for (int k = 0; k < 3; ++k) {
            o.a[k] = a[k]; o.ab[k] = b[k] - a[k]; o.ac[k] = c[k] - a[k];
            o.low[k] = std::min({a[k], b[k], c[k]}); o.high[k] = std::max({a[k], b[k], c[k]}); o.centre[k] = (a[k] + b[k] + c[k]) / 3;
            lo[k] = std::min(lo[k], o.low[k]); hi[k] = std::max(hi[k], o.high[k]);
        }
        const double cx = o.ab[1] * o.ac[2] - o.ab[2] * o.ac[1], cy = o.ab[2] * o.ac[0] - o.ab[0] * o.ac[2], cz = o.ab[0] * o.ac[1] - o.ab[1] * o.ac[0];
        o.length = std::sqrt(cx * cx + cy * cy + cz * cz);
        o.cross_y = cy;
        o.det = o.ab[0] * o.ac[2] - o.ac[0] * o.ab[2];
        all.push_back(o);
    }
    if (all.empty()) return std::nullopt;
    if (std::max(hi[0] - lo[0], hi[2] - lo[2]) <= 500.) { // ground_spawn
        std::vector<std::size_t> flat;
        double wx = 0, wz = 0, w = 0;
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].length >= 4 && std::fabs(all[i].cross_y) >= .9 * all[i].length) {
                flat.push_back(i);
                wx += all[i].centre[0] * all[i].length; wz += all[i].centre[2] * all[i].length; w += all[i].length;
            }
        if (!flat.empty()) {
            const double mx = wx / w, mz = wz / w;
            std::vector<std::size_t> order(flat.size());
            std::iota(order.begin(), order.end(), std::size_t{0});
            const auto d2 = [&](std::size_t k) { const auto& c = all[flat[k]].centre; return (c[0] - mx) * (c[0] - mx) + (c[2] - mz) * (c[2] - mz); };
            std::stable_sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) { return d2(x) < d2(y); });
            for (std::size_t n = 0; n < order.size() && n < 512; ++n) {
                const auto& p = all[flat[order[n]]].centre;
                const double x = p[0], y = p[1], z = p[2];
                double nearest_low = 1e300;
                for (const auto f : flat)
                    if (all[f].low[0] <= x + 25 && all[f].high[0] >= x - 25 && all[f].low[2] <= z + 25 && all[f].high[2] >= z - 25)
                        nearest_low = std::min(nearest_low, all[f].low[1]);
                if (nearest_low < y - 1.) continue;
                bool lower = false;
                double above = 1e300;
                for (const auto& o : all) {
                    if (!(o.low[0] <= x && x <= o.high[0] && o.low[2] <= z && z <= o.high[2]) || std::fabs(o.det) < 1e-12) continue;
                    const double dx = x - o.a[0], dz = z - o.a[2];
                    const double first = (dx * o.ac[2] - o.ac[0] * dz) / o.det, second = (o.ab[0] * dz - dx * o.ab[2]) / o.det;
                    if (!(first >= -1e-5 && second >= -1e-5 && first + second <= 1.00001)) continue;
                    const double h = o.a[1] + first * o.ab[1] + second * o.ac[1];
                    if (h < y - .05) lower = true;
                    if (h > y + .05) above = std::min(above, h);
                }
                if (lower || above - y < 2.5) continue;
                return std::array<float, 3>{static_cast<float>(x), static_cast<float>(y + 1.), static_cast<float>(z)};
            }
        }
    }
    double best = std::numeric_limits<double>::infinity(); // the upward triangle nearest the origin
    std::optional<std::array<float, 3>> out;
    for (const auto& o : all) {
        if (!(o.length >= 4 && o.cross_y >= .9 * o.length)) continue;
        const double s = o.centre[0] * o.centre[0] + o.centre[2] * o.centre[2];
        if (s < best) { best = s; out = std::array<float, 3>{static_cast<float>(o.centre[0]), static_cast<float>(o.centre[1] + 1.), static_cast<float>(o.centre[2])}; }
    }
    return out;
}
// ==== world streaming ==== the other character archives (marquee.big: pros and AI skaters; livingworld.big: pedestrians and vehicles),
// opened once for the process, for attach_archive_originals.
std::vector<const assets::BigArchive*> character_archives(const std::optional<std::filesystem::path>& game_big_dir) {
    static std::mutex mutex;
    static std::vector<std::unique_ptr<assets::BigArchive>> opened;
    static std::filesystem::path from;
    std::lock_guard lock(mutex);
    std::filesystem::path content = game_big_dir ? game_big_dir->parent_path() / "content"
                                  : !skate3::game_files::data_dir().empty() ? skate3::game_files::data_dir() / "content" // ==== dev setup ====
                                                                           : std::filesystem::path("../skate 3 data/game/data/content");
    if (opened.empty() || from != content) {
        opened.clear();
        from = content;
        for (const char* name : {"marquee.big", "livingworld.big"})
            try { opened.push_back(std::make_unique<assets::BigArchive>(content / name)); } catch (const std::exception&) {}
    }
    std::vector<const assets::BigArchive*> out;
    for (const auto& a : opened) out.push_back(a.get());
    return out;
}
// The bundle's name for its own part models (marquee/model/<name>/...): the file stem without ".lod2".
std::string character_name(const std::filesystem::path& bundle) {
    std::string s = bundle.stem().string();
    if (s.ends_with(".lod2")) s.resize(s.size() - 5);
    return s;
}
// A run-time built skater's files share one base name: <dir>/<name> for <name>.s3skater and its board <name>.board.s3skater
// (marquee_skater.hpp: <name>.materials.s3matx, <name>.native.s3matx).
std::filesystem::path built_skater_base(const std::filesystem::path& bundle) {
    auto base = bundle.parent_path() / bundle.stem();
    if (base.extension() == ".board") base.replace_extension();
    return base;
}
void report_originals(const std::string& what, const assets::CasOriginalStats& s) {
    std::cout << "CHARACTER_TEXTURES " << what << ": " << s.matched << " of " << s.textures << " from the game's originals ("
              << (s.rgba_bytes >> 10) << " KB RGBA -> " << (s.original_bytes >> 10) << " KB stored with mips), " << s.candidates
              << " candidates, " << s.memo << " from an earlier load, " << s.ms << " ms";
    for (const auto& u : s.unmatched) std::cout << " | kept RGBA: " << u;
    std::cout << '\n';
}
// A skin joint past the host's posed table (the first `posed` joints) rides on its nearest ancestor inside it: joints that
// replace_character appended (their parents may be appended too), identity when no ancestor is posed.
Mat4 ride_on_posed_ancestor(const std::vector<std::int32_t>& parents, std::size_t joint, const std::vector<Mat4>& poses, std::size_t posed) {
    std::int32_t p = joint < parents.size() ? parents[joint] : -1;
    for (std::size_t hop = 0; p >= 0 && static_cast<std::size_t>(p) >= posed && static_cast<std::size_t>(p) < parents.size() && hop < parents.size(); ++hop)
        p = parents[static_cast<std::size_t>(p)];
    return p >= 0 && static_cast<std::size_t>(p) < posed && static_cast<std::size_t>(p) < poses.size() ? poses[static_cast<std::size_t>(p)]
                                                                                                     : Mat4{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
}
// ==== world streaming ==== the board / character bundles and their material maps as the load reads them (any thread): the maps
// in order (the HOST maps, then the native ones), and with `originals` the textures matched to the game's own (cas_originals.hpp:
// stored format and mips in place of the bundles' RGBA; a texture the bundle changed keeps its RGBA). Also the Free Play
// picker's in-place swap (DebugViewer::load_character_swap).
struct LoadedBundles { std::optional<assets::SkaterModel> board, character; std::vector<assets::MaterialMap> maps; };
LoadedBundles load_bundles(const std::optional<std::filesystem::path>& board, const std::optional<std::filesystem::path>& character,
                           const std::optional<std::filesystem::path>& material, const std::optional<std::filesystem::path>& native,
                           bool originals, const std::optional<std::filesystem::path>& big_dir) {
    LoadedBundles b;
    if (board) b.board = assets::load_skater_model(*board);
    if (material) b.maps = assets::load_material_maps(*material);
    if (native) { // appended after the HOST maps, as the viewer combines them
        auto n = assets::load_material_maps(*native);
        b.maps.insert(b.maps.end(), std::make_move_iterator(n.begin()), std::make_move_iterator(n.end()));
    }
    if (character) {
        b.character = assets::load_skater_model(*character);
        // ==== cloth / hair ==== the cloth parts the run-time builder wrote beside the bundle (ropa.hpp; none for an old bundle)
        try { if (auto cloth = assets::ropa::load_cloth_sidecar(*character, *b.character)) b.character->cloth = std::move(*cloth); }
        catch (const std::exception& e) { std::cout << "ROPA sidecar ignored: " << e.what() << '\n'; }
    }
    if (!originals) return b;
    // a pro / AI skater as the player: its own part models first (marquee.big), then createacharacter for the rest
    if (b.character && character) {
        const auto archives = character_archives(big_dir);
        report_originals("character (marquee / livingworld)", assets::attach_archive_originals(archives, character_name(*character), &*b.character, nullptr));
    }
    std::shared_ptr<const assets::CasSources> sources;
    try { sources = assets::cas_sources(); } catch (const std::exception& e) { std::cout << "CHARACTER_TEXTURES no createacharacter.big: " << e.what() << '\n'; }
    if (!sources) return b;
    if (b.board) report_originals("board", assets::attach_cas_originals(*sources, &*b.board, nullptr));
    // the character and every map in one pass: they share the slots' candidates
    report_originals("character + material maps", assets::attach_cas_originals(*sources, b.character ? &*b.character : nullptr, b.maps.empty() ? nullptr : &b.maps));
    return b;
}
// `cull`: the district's frustum-cull data (assets/world_cull.hpp), collected from the same read (DistrictLoadOptions::on_asset).
// `proxy`: the district's proxy world (the stream its world row names, assets::load_proxy_district), when it has one.
struct NativeDistrict { assets::District district; std::optional<assets::DistrictStart> start; std::optional<assets::WorldSky> sky; std::string sky_error;
                        std::optional<assets::WorldWater> water; std::string water_error; double ms = 0; bool reused = false;
                        std::shared_ptr<const assets::WorldCullData> cull; std::shared_ptr<const assets::District> proxy; double proxy_ms = 0; std::string proxy_error, proxy_row;
                        std::vector<assets::StreamCollection> pres_collections;
                        std::shared_ptr<const assets::WorldCullData> proxy_cull; }; // the proxy models' islands (same read)
NativeDistrict load_native_district(const DistrictStream& s, const std::string& stem) {
    static std::mutex mutex;
    static std::shared_ptr<const NativeDistrict> retained;
    static std::string retained_identity;
    const std::string identity = district_identity(s, stem);
    std::lock_guard lock(mutex);
    if (retained && retained_identity == identity) { NativeDistrict copy = *retained; copy.reused = true; return copy; }
    retained.reset(); // one district in memory
    const auto began = std::chrono::steady_clock::now();
    auto archive = open_district_archive(s, stem);
    auto out = std::make_shared<NativeDistrict>();
    assets::WorldCullCollector cull; // ==== culling ==== TU3's islands / anti-frustum quads from the same decode (research/RENDER_CULL_LOD.md)
    assets::DistrictLoadOptions load_options;
    load_options.on_asset = [&](std::string_view stream, const assets::AtocRecord& record, std::span<const std::uint8_t> bytes) {
        cull.add(stream, record, bytes);
    };
    out->district = assets::load_district(*archive, load_options);
    try { out->cull = std::make_shared<assets::WorldCullData>(cull.finish(archive->table("Pres"), archive->district())); }
    catch (const std::exception& e) { std::cout << "MAP_ISLANDS cull data unreadable: " << e.what() << '\n'; }
    try { // ==== proxy world ==== the Pres stream's cell records (.xss boxes + .xsm names): TU3's residency grid
        const auto xss = archive->read_stream_file(archive->district() + "_Pres.xss");
        const auto xsm = archive->read_stream_file(archive->district() + "_Pres.xsm");
        if (!xss.empty() && !xsm.empty()) out->pres_collections = assets::parse_stream_collections(xss, xsm);
    } catch (const std::exception& e) { std::cout << "PROXY_WORLD Pres .xss unreadable (cells from their names): " << e.what() << '\n'; }
    if (!s.data_dir.empty()) {
        try {
            // a DLC world: its `world` / fe_locations rows are in the packs' vaults, its locators and sky in its pack
            const std::shared_ptr<const assets::AttribDatabase> db_shared = s.pack.empty()
                ? assets::shared_attrib_database(s.data_dir / "big" / "db.big")
                : std::make_shared<const assets::AttribDatabase>(assets::load_attrib_database_with_dlc(s.data_dir / "big" / "db.big", assets::find_dlc_bigs()));
            const auto& db = *db_shared;
            const std::vector<std::filesystem::path> packs = s.pack.empty() ? std::vector<std::filesystem::path>{} : std::vector<std::filesystem::path>{s.pack};
            out->start = assets::resolve_district_start(db, s.data_dir, archive->district(), packs);
            try { out->sky = assets::load_world_sky(db, s.data_dir / "big", archive->district(), packs); } // the world row's sky (TU3 sub_828A1460)
            catch (const std::exception& e) { out->sky_error = e.what(); }
            // the world row's water model (TU3 sub_82476608 world info +1644 / +1900): Industrial's sea, DownTown's / University's far sea
            try { out->water = assets::load_world_water(db, s.data_dir / "big", archive->district(), packs); }
            catch (const std::exception& e) { out->water_error = e.what(); }
            // ==== proxy world ==== the stream the world row names (TU3's world-load stage sub_828A1058; research/RENDER_CULL_LOD.md 1.6),
            // read like the district, with the proxy models' islands from the same read
            const auto proxy_began = std::chrono::steady_clock::now();
            try {
                if (const auto row = assets::resolve_proxy_world_row(db, archive->district()); row && !row->stream.empty()) {
                    out->proxy_row = row->row + " -> " + row->archive_dir + "/" + row->archive_name + ":" + row->stream;
                    assets::WorldCullCollector proxy_cull;
                    assets::AtocTable proxy_pres;
                    if (auto proxy = assets::load_proxy_district(*row, s.data_dir, packs, &out->district, 4,
                                                                 [&](std::string_view stream, const assets::AtocRecord& record, std::span<const std::uint8_t> bytes) {
                                                                     proxy_cull.add(stream, record, bytes);
                                                                 }, &proxy_pres)) {
                        out->proxy = std::make_shared<const assets::District>(std::move(*proxy));
                        try { out->proxy_cull = std::make_shared<assets::WorldCullData>(proxy_cull.finish(proxy_pres, row->stream)); }
                        catch (const std::exception& e) { std::cout << "PROXY_WORLD cull data unreadable (HOST blocks): " << e.what() << '\n'; }
                    } else out->proxy_error = "the row's proxy stream " + out->proxy_row + " is not in the game data";
                } else if (row) out->proxy_row = row->row + " names no proxy stream";
            } catch (const std::exception& e) { out->proxy_error = e.what(); }
            out->proxy_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - proxy_began).count();
        } catch (const std::exception& e) { std::cout << "WORLD_DISTRICT start unreadable: " << e.what() << '\n'; }
    }
    out->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    retained = out;
    retained_identity = identity;
    return *out;
}
// ==== proxy world ==== (research/RENDER_CULL_LOD.md 1.6) A Pres cell file's name coordinates: "cPres_<x>_<z>_high[_proxy][.xsf]" (TU3
// sub_8247D9B0 / sub_8247EF40 name format "c%s_%d_%d_high"); nullopt for cPres_Global and anything else.
std::optional<std::pair<int, int>> pres_cell_coordinates(std::string_view name) {
    std::string l(name);
    for (auto& ch : l) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (l.ends_with(".xsf")) l.resize(l.size() - 4);
    if (l.ends_with("_proxy")) l.resize(l.size() - 6);
    if (!l.starts_with("cpres_") || !l.ends_with("_high") || l.size() <= 11) return std::nullopt;
    l = l.substr(6, l.size() - 11); // "<x>_<z>" (either may be negative)
    const auto u = l.find('_', 1);
    if (u == std::string::npos) return std::nullopt;
    try {
        std::size_t a = 0, b = 0;
        const int x = std::stoi(l.substr(0, u), &a), z = std::stoi(l.substr(u + 1), &b);
        if (a != u || b != l.size() - u - 1) return std::nullopt;
        return std::pair{x, z};
    } catch (const std::exception&) { return std::nullopt; }
}
// The map's Pres cell residency (render::MapResidency): every full-detail cell of the district (its asset lists' cell files), per
// district material the cells holding its model (District::asset_cells; in cPres_Global: always), and, merged after the map's
// current materials, the proxy world's meshes, each standing in for the full cell of its name (cPres_<x>_<z>_high_proxy ->
// cPres_<x>_<z>_high, sub_8247EF40). The proxy is drawn geometry only: no collision, and it is not merged-object geometry
// (SkateMap::unmerged_geometry stays as it was: the park casters are the skate.Park objects merged later). `asset_sets` gets each
// district asset's set (its anti-frustum quads draw by it).
render::MapResidency merge_proxy_world(assets::SkateMap& map, const assets::District& district, const assets::District* proxy,
                                       const std::vector<assets::StreamCollection>& pres_collections,
                                       std::unordered_map<std::uint64_t, std::uint16_t>& asset_sets, std::size_t& skipped_cells) {
    render::MapResidency r;
    // The .xss records by name coordinates (cStreamFile::Update 8247CE58: S = the first record's cell width, O from its min x; a record
    // with a nonzero flag is skipped, so its cell is in no neighbour list: never resident).
    std::map<std::pair<int, int>, const assets::StreamCollection*> records;
    const assets::StreamCollection* first = nullptr;
    skipped_cells = 0;
    for (const auto& c : pres_collections) {
        const auto xz = pres_cell_coordinates(c.name);
        if (!xz) continue;
        if (!first) first = &c;
        records.emplace(*xz, &c);
    }
    if (first && first->cell_max[0] > first->cell_min[0]) {
        r.cell_size = first->cell_max[0] - first->cell_min[0];
        r.origin_x = first->cell_min[0];
    }
    std::map<std::pair<int, int>, std::uint32_t> cell_index;
    for (const auto& [asset, cells] : district.asset_cells)
        for (const auto& c : cells)
            if (const auto xz = pres_cell_coordinates(c)) cell_index.emplace(*xz, 0u);
    for (auto& [xz, index] : cell_index) { // sorted by name coordinates
        index = static_cast<std::uint32_t>(r.cells.size());
        render::StreamCell cell{static_cast<float>(xz.first), static_cast<float>(xz.second)};
        if (const auto it = records.find(xz); it != records.end()) {
            if (it->second->flag) { // never streamed: an empty box far away keeps it out of every block
                ++skipped_cells;
                cell.min_x = cell.min_z = 1e30f;
                cell.max_x = cell.max_z = 2e30f;
            } else {
                cell.min_x = it->second->cell_min[0];
                cell.min_z = it->second->cell_min[2];
                cell.max_x = it->second->cell_max[0];
                cell.max_z = it->second->cell_max[2];
            }
        }
        r.cells.push_back(cell);
    }
    r.sets.push_back({}); // 0: always
    std::map<std::pair<int, std::vector<std::uint32_t>>, std::uint16_t> ids;
    const auto set_of = [&](render::ResidencySet::Kind kind, std::vector<std::uint32_t> cells) -> std::uint16_t {
        std::sort(cells.begin(), cells.end());
        cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
        const auto key = std::pair{static_cast<int>(kind), cells};
        if (const auto it = ids.find(key); it != ids.end()) return it->second;
        if (r.sets.size() >= 0xFFFEu) throw std::runtime_error("proxy world: too many residency sets");
        const auto id = static_cast<std::uint16_t>(r.sets.size());
        r.sets.push_back({kind, std::move(cells)});
        ids.emplace(key, id);
        return id;
    };
    r.material_set.assign(map.materials.size() + 1, 0);
    for (std::size_t i = 0; i < district.sources.size() && i < map.materials.size(); ++i) {
        const auto asset = district.sources[i].asset;
        std::uint16_t id = 0;
        if (const auto it = district.asset_cells.find(asset); it != district.asset_cells.end()) {
            std::vector<std::uint32_t> cells;
            bool global = false;
            for (const auto& c : it->second) {
                if (const auto xz = pres_cell_coordinates(c)) cells.push_back(cell_index.at(*xz));
                else global = true; // cPres_Global (never unloaded by the focus)
            }
            if (!global && !cells.empty()) id = set_of(render::ResidencySet::full, std::move(cells));
        }
        r.material_set[i + 1] = id;
        asset_sets[asset] = id;
    }
    if (proxy) {
        const auto base = map.materials.size();
        const auto unmerged = map.unmerged_geometry;
        const auto collision = map.geometry.collision.size();
        assets::merge_skate_object(map, proxy->map, {0.f, 0.f, 0.f}, 0.f, "proxy world");
        map.unmerged_geometry = unmerged;
        map.geometry.collision.resize(collision);
        r.material_set.resize(map.materials.size() + 1, 0);
        for (std::size_t j = 0; j < proxy->sources.size() && base + j < map.materials.size(); ++j) {
            std::vector<std::uint32_t> cells;
            if (const auto xz = pres_cell_coordinates(proxy->sources[j].cell))
                if (const auto it = cell_index.find(*xz); it != cell_index.end()) cells.push_back(it->second);
            r.material_set[base + j + 1] = set_of(render::ResidencySet::proxy, std::move(cells));
        }
    }
    return r;
}
} // namespace

struct DebugViewer::Impl {
    std::chrono::steady_clock::time_point constructed_at = std::chrono::steady_clock::now(); // ==== loading times ==== offload at_ms
    DebugViewerOptions options;
    std::shared_ptr<CollisionWorld> world;
    std::map<std::string, std::uint32_t> dropper_material_bases; // object dropper palette: name -> material count before it
    std::map<std::uint64_t, std::uint32_t> park_material_bases;   // skate.Park palette: model -> material count before it
    std::map<std::string, DebugViewer::MissionHull, std::less<>> mission_hulls; // ==== career story ==== challenge hulls by group (stable addresses)
    std::map<std::uint64_t, assets::SkateMap> park_models;        // skate.Park palette geometry (textures moved into the map)
    std::vector<assets::SkateRail> map_rails;               // .skate rails (grind splines)
    std::vector<assets::SkateExtension> map_grind_extensions; // WMET source identities
    Bounds bounds;
    std::shared_ptr<Win32Window> window;
    std::shared_ptr<VulkanRenderer> renderer;
    FreeFlyCamera camera;
    FreeFlyCamera gameplay_camera;
    bool host_gameplay_camera = false;
    std::optional<RetailWorldLighting> world_lighting;
    float water_time=0,water_frame_time=0;std::uint16_t water_frame=0;
    // ==== g_fAnimationTime ==== (research/UV_SCROLL_TICKER.md) the host's presentation clock (set_presentation_clock): the 60 Hz sim
    // frame and its interpolation fraction. TU3's WorldPresentation keeps the previous pair (mPrevFrame +0x50 as a float, mPrevDelta
    // +0x54) to step the animation time by their difference.
    std::optional<std::pair<std::uint32_t,float>> presentation_clock;
    bool presentation_clock_seen=false;
    // ==== cloth / hair ==== (research/CLOTH_HAIR.md) the skinned character's ROPA effects, rebuilt when the character changes;
    // cloth_step: this frame's presentation step (TU3 0x82782C48: |frame change + fraction change| / 60); cloth_reset: TU3
    // SkaterPresEntity+0x40C clear (a new character, new positions).
    std::optional<assets::ropa::SkaterCloth> character_cloth;
    bool character_cloth_dirty=true,cloth_reset=true;
    float cloth_step=0.f;
    float clock_previous_frame=0.f,clock_previous_fraction=0.f;
    FrameParams params;
    std::optional<assets::SkaterModel> rigid_board;
    std::vector<assets::SkateVertex> posed_board;
    std::optional<assets::SkaterModel> character; // GPU material ids, after the board
    std::vector<Mat4> character_poses;
    // Living world actors (ViewerOptions::extra_actor_models): the shared bundle (GPU material ids, like
    // `character`), the latest poses and, once needed, the collapsed vertices that hide the instance. Their slices of
    // posed_board persist between frames: an instance is re-skinned only when set_extra_actor_poses changed it (`dirty`).
    // `slot`: the bundle's look slot (actor_looks[slot - 1]; 0 none), shared by the instances of one bundle.
    struct ExtraActor { std::shared_ptr<assets::SkaterModel> model; std::vector<Mat4> poses; std::vector<assets::SkateVertex> hidden; bool dirty = true; std::uint32_t slot = 0;
                        std::uint32_t vertex_first = 0; // its slice of the skater model's vertices
                        Vec3 box_min{}, box_max{}; // the world box of its last skinned vertices (the renderer's per-instance cull)
                        float slice_top = -INFINITY; }; // the highest vertex y of its posed_board slice (-1e4 while hidden)
    std::vector<render::FrameParams::ActorView> actor_views; // FrameParams::actor_instances, rebuilt each frame
    std::vector<ExtraActor> extra_actors;
    // Per look slot: i_colorize_red, i_colorize_blue, opacity (FrameParams::actor_looks); each bundle's materials in
    // `skater` (first, count, colourised) until build_visual_map has assigned their GPU materials.
    std::vector<std::array<float, 12>> actor_looks;
    std::array<render::FrameParams::CasGraphic, 5> cas_graphics{}; // set_cas_graphics (Create-A-Skater live stamp placement)
    render::DynamicPropRanges pending_prop_ranges;  // set_dynamic_prop_ranges, consumed by the next set_dynamic_props
    render::FrameParams::ParkItems park_items;      // set_park_items (skate.Park editor item states)
    bool world_skatepark = false;                   // set_world_skatepark: RenderMan+0x34786 (the world's IsSkatePark, 8279EBA0)
    struct ActorBundleMaterials { std::uint32_t first = 0, slot = 0; std::vector<bool> colorize; };
    std::vector<ActorBundleMaterials> actor_bundle_materials;
    // DebugViewerOptions::swap_with_extra_actors: each bundle's materials (texture ids its own) and textures as read, its first
    // material in the skater model now and its GPU look data, for replace_character to append them after a new character.
    struct ExtraBundleSource {
        std::shared_ptr<assets::SkaterModel> model;
        decltype(assets::SkaterModel::materials) materials;
        std::vector<assets::SkateTexture> textures;
        std::uint32_t material_first = 0;
        ActorBundleMaterials gpu;
    };
    std::vector<ExtraBundleSource> extra_bundle_sources;
    std::size_t player_vertex_end = 0; // posed_board: [0, board_vertex_count) board, then the character up to here, then the extra actors
    std::vector<std::size_t> actor_offsets; // each extra actor's first vertex in posed_board
    std::vector<std::function<void()>> collision_readers; // hold_collision_changes
    // ==== render thread ==== (research/PERFORMANCE.md) A normal frame's renderer->draw_frame (culling, command recording, submit,
    // present) runs on this worker while the host computes the next frame. The draw reads draw_params, whose lists are copies made
    // at launch (UI, ribbons / particles, splines, gizmo, labels, debug lines, the stream's change list) or data only frame() writes
    // (the skinned stream, actor views, residency), and frame() and every DebugViewer call that touches the renderer or those data
    // wait for it first (join_render). Frames with a capture, screenshot, photo, present dump, frame-time log or the last frame draw
    // on this thread as before. `presented` counts the frame at launch, and is taken back at the join if the draw reports no
    // present (swapchain recreation). SKATE3_RENDER_THREAD=0: every draw on this thread.
    struct RenderWorker {
        std::thread thread;
        std::mutex m;
        std::condition_variable wake, finished;
        std::function<bool()> job;
        bool busy = false, quit = false, result = true;
        std::exception_ptr error;
        RenderWorker() : thread([this] { run(); }) {}
        ~RenderWorker() {
            { const std::lock_guard lock(m); quit = true; }
            wake.notify_one();
            thread.join();
        }
        void run() {
            for (;;) {
                std::function<bool()> j;
                {
                    std::unique_lock lock(m);
                    wake.wait(lock, [&] { return quit || static_cast<bool>(job); });
                    if (!job) return;
                    j = std::move(job);
                    job = nullptr;
                }
                bool r = false;
                std::exception_ptr e;
                try { r = j(); } catch (...) { e = std::current_exception(); }
                // (a job submitted while this one ran keeps the worker busy: wait() must not return while it draws. It was set
                // false here, so after one draw launched without a join the host's joins stopped waiting: 2026-12-07)
                { const std::lock_guard lock(m); result = r; error = e; busy = static_cast<bool>(job); }
                finished.notify_all();
            }
        }
        void submit(std::function<bool()> j) {
            { const std::lock_guard lock(m); job = std::move(j); busy = true; }
            wake.notify_one();
        }
        bool wait() { // the job's result; its exception is rethrown here
            std::unique_lock lock(m);
            finished.wait(lock, [&] { return !busy; });
            if (error) std::rethrow_exception(std::exchange(error, nullptr));
            return result;
        }
    };
    std::unique_ptr<RenderWorker> render_worker;
    bool draw_in_flight = false;
    bool renderer_shared = false; // share_renderer: another viewer may use the renderer, so this one draws on its own thread
    FrameParams draw_params;
    std::vector<LineVertex> draw_tested, draw_on_top;
    std::vector<UiVertex> draw_ui_vertices;
    std::vector<UiBatch> draw_ui_batches;
    std::vector<RibbonVertex> draw_ribbons, draw_gizmo;
    std::vector<RibbonBatch> draw_ribbon_batches;
    std::vector<SplineBlock> draw_splines;
    std::vector<LabelVertex> draw_labels;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> draw_board_changes;
    static bool render_thread_enabled() {
        static const bool on = [] { char* v = nullptr; std::size_t n = 0; const bool off = _dupenv_s(&v, &n, "SKATE3_RENDER_THREAD") == 0 && v && *v == '0'; std::free(v); return !off; }();
        return on;
    }
    // One draw in flight at a time, process-wide (viewers can share a renderer: the loading screen's, then the game's): joining
    // waits for it whichever viewer launched it. Only the host thread launches and joins.
    static Impl*& in_flight() { static Impl* owner = nullptr; return owner; }
    // The thread that launches the draws (the host's). A join from any other thread is ignored: it took the draw in flight from
    // the host, whose next frame then went on (posed vertices, the draw's inputs, the next draw queued) while the render thread
    // still drew, and every later join stopped waiting: the Swap Skater hover's device lost (2026-12-07, user: "hovering over a
    // saved skater in swap skater after saving another crashes the game"; the picker's read called load_character_swap, which
    // joined, on its worker since 2026-11-19).
    static std::atomic<std::thread::id>& host_thread() { static std::atomic<std::thread::id> id{}; return id; }
    static void join_render() {
        if (const auto host = host_thread().load(); host != std::thread::id{} && host != std::this_thread::get_id()) {
            static std::atomic<int> told{0};
            if (told++ < 3) std::cout << "RENDER_THREAD a join from another thread is ignored (only the host thread joins its draws)\n";
            return;
        }
        Impl* owner = std::exchange(in_flight(), nullptr);
        if (!owner) return;
        owner->draw_in_flight = false;
        if (!owner->render_worker->wait()) { --owner->presented; --owner->fps_frames; } // no present after all (the old count never had it)
    }
    void launch_draw(const FrameParams& p, std::vector<LineVertex>& tested, std::vector<LineVertex>& on_top) {
        if (!render_worker) render_worker = std::make_unique<RenderWorker>();
        draw_params = p;
        draw_tested.swap(tested);
        draw_on_top.swap(on_top);
        draw_params.debug_tested = draw_tested;
        draw_params.debug_on_top = draw_on_top;
        draw_ui_vertices.assign(p.ui.vertices.begin(), p.ui.vertices.end());
        draw_ui_batches.assign(p.ui.batches.begin(), p.ui.batches.end());
        draw_params.ui = {draw_ui_vertices, draw_ui_batches};
        draw_ribbons.assign(p.ribbons.begin(), p.ribbons.end());
        draw_ribbon_batches.assign(p.ribbon_batches.begin(), p.ribbon_batches.end());
        draw_params.ribbons = draw_ribbons;
        draw_params.ribbon_batches = draw_ribbon_batches;
        draw_gizmo.assign(p.park_gizmo.begin(), p.park_gizmo.end());
        draw_params.park_gizmo = draw_gizmo;
        draw_splines.assign(p.ribbon_splines.begin(), p.ribbon_splines.end());
        draw_params.ribbon_splines = draw_splines;
        draw_labels.assign(p.park_labels.begin(), p.park_labels.end());
        draw_params.park_labels = draw_labels;
        draw_board_changes.assign(p.board_vertex_changes.begin(), p.board_vertex_changes.end());
        draw_params.board_vertex_changes = draw_board_changes;
        draw_in_flight = true;
        in_flight() = this;
        host_thread() = std::this_thread::get_id();
        // HOST diagnostic SKATE3_RENDER_THREAD_DELAY_MS=N: each draw waits N ms first (a slow GPU frame: widens any host / render
        // thread overlap, the check of the Swap Skater device lost)
        static const int delay_ms = [] { char* v = nullptr; std::size_t n = 0; int ms = 0; if (_dupenv_s(&v, &n, "SKATE3_RENDER_THREAD_DELAY_MS") == 0 && v) ms = std::atoi(v); std::free(v); return std::clamp(ms, 0, 200); }();
        render_worker->submit([this] {
            if (delay_ms) std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
            return renderer->draw_frame(draw_params, nullptr);
        });
    }
    void wait_collision_readers() { if (collision_readers.empty()) return; for (auto& w : collision_readers) w(); collision_readers.clear(); }
    // posed_board ranges [first, count) written since the renderer last took them (FrameParams::board_vertex_changes); all of it
    // when board_changes_all. Cleared after the frame's draw calls (research/PERFORMANCE.md).
    std::vector<std::pair<std::uint32_t, std::uint32_t>> board_changes;
    bool board_changes_all = true;
    double extra_actor_ms = 0.0; std::uint64_t extra_actor_frames = 0; // skinning time since the last fps print
    float character_hand_curl{};
    std::array<float,2> board_steering{};
    float board_wobble_tilt=0.f,board_wobble_squish=0.f;
    bool board_at_rest=false; // set_board_at_rest: the trucks as built (a held board)
    std::size_t board_vertex_count = 0;
    std::optional<RetailShadowData> retail_shadows;
    DebugDraw debug;
    DebugDraw bodies_draw; // rebuilt every frame from the latest snapshot
    bool has_map = false;
    bool has_skater = false;
    bool preview_visible=true;
    bool body_debug_visible = true;
    bool has_board = false;
    float base_speed = 10.f;
    std::uint64_t presented = 0, fps_frames = 0;
    std::chrono::steady_clock::time_point last, fps_start;
    std::chrono::steady_clock::time_point pace_deadline{}; // --max-frame-rate: the earliest start of the next frame
    bool frame_cap_on = true; // F3
    double fps = 0.0;
    int screenshot_index = 0, resize_step = 0;
    std::optional<std::filesystem::path> pending_screenshot;
    std::function<void(const Capture&)> pending_capture; // request_capture (host portrait pass)
    bool capture_without_ui = false;                      // request_capture(..., true): that frame has no UI layer
    std::optional<DebugViewer::PhotoFrame> photo_frame; // ==== skater photo ==== set_photo_frame: the next frame draws it off screen
    bool presentation_held = false;                      // ==== skater photo ==== set_presentation_held: no draw, no present
    // HOST diagnostic (SKATE3_PRESENT_DUMP=<folder>[,<frames>]): every presented frame's image is read back (the internal image the
    // present blits into the window); the last <frames> (default 40) of each scene's viewer are written to
    // <folder>/scene<n>_presented<k>.png when that viewer finishes. Held frames are counted in the log, not drawn.
    struct PresentDump {
        std::filesystem::path folder;
        std::size_t keep = 40;
        int scene = 0;
        std::uint64_t held = 0;
        std::deque<std::pair<std::uint64_t, Capture>> frames;
    } present_dump;
    void flush_present_dump() {
        if (present_dump.folder.empty()) return;
        std::error_code ec;
        skate3::io::create_directories(present_dump.folder, ec);
        for (const auto& [k, c] : present_dump.frames) {
            const auto file = present_dump.folder / ("scene" + std::to_string(present_dump.scene) + "_presented" + std::to_string(k) + ".png");
            write_png_rgba(file, c.rgba, c.width, c.height);
        }
        std::cout << "PRESENT_DUMP scene " << present_dump.scene << ": wrote " << present_dump.frames.size() << " presented frames ("
                  << (present_dump.frames.empty() ? 0 : present_dump.frames.front().first) << ".." << (present_dump.frames.empty() ? 0 : present_dump.frames.back().first)
                  << ") to " << present_dump.folder.string() << ", " << present_dump.held << " held frames\n";
        present_dump.frames.clear();
    }
    // ==== replay-camera-menu ==== set_replay_look (one frame) and the inputs of the default colour matrix (post_fx/colour_matrix, the
    // stand-in for TU3's block A at Presentation+0x7A90, whose fill was not traced: PROVISIONAL)
    std::optional<DebugViewer::ReplayLook> replay_look;
    bool cameraman = false; // ==== cameraman ==== set_cameraman: the fisheye final pass in play
    bool cameraman_logged = false;
    std::optional<std::array<float, 3>> lens_warp; // ==== Party Play ==== postfx/main's fisheye warp (the fisheye pass's f_Fisheye_Warp)
    std::vector<render::RibbonVertex> replay_overlay;
    struct ColourInputs { float c = 1.f, m = 0.5f, s = 1.f; std::array<float, 4> b{}, k{1.f, 1.f, 1.f, 0.f}; };
    std::array<ColourInputs, 2> colour_defaults{}; // near, far
    // ==== cheat codes ==== zombie mode's grade (set_zombie_look): post_fx / colour_matrix_zombiemode (near, far), when the database has it
    std::optional<std::array<ColourInputs, 2>> zombie_colour;
    bool zombie_look = false, zombie_look_logged = false;
    // ==== Hall of Meat ==== (set_hom_bail) post_fx / colour_matrix_hall_of_meat (near, far) and hom_slomo_effect's f_Hom_Params /
    // f_Hom_Vig_Params, when the database has them
    std::optional<HomBail> hom_bail;
    std::optional<std::array<ColourInputs, 2>> hom_colour;
    std::array<std::array<float, 4>, 2> hom_uber{};
    // the bones x-ray (set_hom_skeleton): the bones' model, each of its joints' index in the shown character, and this frame's triangles
    std::shared_ptr<const assets::SkaterModel> hom_skeleton;
    std::uint32_t hom_skeleton_texture = ~0u;
    std::vector<std::string> hom_joints_of; // the character joints hom_joint_map was made for
    std::vector<std::int32_t> hom_joint_map;
    std::vector<assets::SkateVertex> hom_skinned;
    std::vector<BoneVertex> hom_bone_vertices;
    std::vector<std::uint32_t> hom_bone_indices;
    void pose_hom_bones() {
        hom_bone_vertices.clear();
        hom_bone_indices.clear();
        if (!hom_bail || !hom_skeleton || !character || !character->skin || character_poses.empty()) return;
        const auto& bones = *hom_skeleton;
        const auto& live = character->skin->joint_names;
        const auto& poses = character_poses;
        if (hom_joint_map.size() != bones.skin->joint_names.size() || hom_joints_of != live) {
            hom_joints_of = live;
            const auto find = [&](const std::string& name) {
                const auto at = std::find_if(live.begin(), live.end(), [&](const std::string& n) { return _stricmp(n.c_str(), name.c_str()) == 0; });
                return at == live.end() ? -1 : static_cast<std::int32_t>(at - live.begin());
            };
            hom_joint_map.assign(bones.skin->joint_names.size(), -1);
            std::size_t missing = 0;
            float bind_difference = 0.f; // the bones and the skater are parts of one rig: 0
            for (std::size_t j = 0; j < hom_joint_map.size(); ++j) {
                for (std::int32_t k = static_cast<std::int32_t>(j); k >= 0 && hom_joint_map[j] < 0; k = bones.skin->joint_parents[static_cast<std::size_t>(k)])
                    hom_joint_map[j] = find(bones.skin->joint_names[static_cast<std::size_t>(k)]); // else its nearest ancestor's
                if (hom_joint_map[j] < 0) { ++missing; hom_joint_map[j] = std::max(0, find("Hips")); }
                else if (const auto at = static_cast<std::size_t>(hom_joint_map[j]); at < character->skin->inverse_bind.size() && live[at] == bones.skin->joint_names[j])
                    for (std::size_t i = 0; i < 16; ++i) bind_difference = std::max(bind_difference, std::abs(character->skin->inverse_bind[at][i] - bones.skin->inverse_bind[j][i]));
            }
            std::cout << "HOM bones x-ray: " << hom_joint_map.size() << " joints, " << missing << " not on this skater, bind difference " << bind_difference << '\n';
        }
        std::vector<Mat4> joints(hom_joint_map.size());
        for (std::size_t j = 0; j < joints.size(); ++j) {
            const auto at = static_cast<std::size_t>(hom_joint_map[j]);
            if (at >= poses.size()) return;
            joints[j] = poses[at];
        }
        hom_skinned.resize(bones.vertices.size());
        skin_character_vertices_into(bones, joints, hom_skinned);
        const auto colour_of = [&](std::uint32_t material) -> const std::optional<std::array<float, 3>>* {
            return material - 1 < hom_bail->bones.size() && hom_bail->bones[material - 1] ? &hom_bail->bones[material - 1] : nullptr;
        };
        for (std::size_t i = 0; i + 2 < bones.indices.size(); i += 3)
            if (colour_of(bones.vertices[bones.indices[i]].material))
                hom_bone_indices.insert(hom_bone_indices.end(), bones.indices.begin() + static_cast<std::ptrdiff_t>(i), bones.indices.begin() + static_cast<std::ptrdiff_t>(i + 3));
        if (hom_bone_indices.empty()) return;
        hom_bone_vertices.resize(hom_skinned.size());
        for (std::size_t i = 0; i < hom_skinned.size(); ++i) {
            const auto& v = hom_skinned[i];
            float bz;
            std::memcpy(&bz, v.tangent_frame, sizeof bz);
            const Vec3 n = cross({v.normal[0], v.normal[1], v.normal[2]}, {v.decal_uv[0], v.decal_uv[1], bz}); // native frames: T x B
            const auto* c = colour_of(v.material);
            const auto rgb = c ? **c : std::array<float, 3>{};
            hom_bone_vertices[i] = {{v.position[0], v.position[1], v.position[2]}, {n.x, n.y, n.z}, {v.uv[0], v.uv[1]}, {rgb[0], rgb[1], rgb[2]}};
        }
    }
    // ApplyFX_NEW 0x827F13D8 (the port's re-expression; see load_park_postfx): contrast c, midpoint m, saturation s, add b, modulate k.
    static void apply_fx(float c, float m, float s, std::array<float, 4> b, std::array<float, 4> k, std::array<float, 4>* rows) {
        const float sat[3][3] = {{0.3f + 0.7f * s, 0.6f * (1.f - s), 0.1f * (1.f - s)},
                                 {0.3f * (1.f - s), 0.6f + 0.4f * s, 0.1f * (1.f - s)},
                                 {0.3f * (1.f - s), 0.6f * (1.f - s), 0.1f + 0.9f * s}};
        for (int i = 0; i < 3; ++i) {
            float w = 0.f;
            for (int j = 0; j < 3; ++j) { rows[i][j] = k[i] * c * sat[i][j]; w += sat[i][j] * (b[j] + m * (1.f - c)); }
            rows[i][3] = k[i] * w;
        }
    }
    // World auto exposure (research/AUTO_EXPOSURE.md). Tuning RECOVERED from db.big rendering/auto_exposure (min 0.75, max 2.5,
    // target luminance 0.25, damping 0.5); the metering is HOST: every 15th frame a readback of the internal image, each
    // channel inverted through the map shader's tone_out, log-averaged, divided by the exposure it was drawn with.
    struct AutoExposure {
        bool enabled = false, metering = false;
        float min = .75f, max = 2.5f, target = .25f, damping = .5f, goal = 0.f, last_scene = 0.f;
        std::uint64_t next_sample = 0;
    } auto_exposure;
    static float tone_out_scalar(float xe) { // renderer/shaders/map.frag tone_out, one channel
        const float t1 = std::clamp(1.f - xe, 0.f, 1.f);
        const float tm = std::max(xe * .25f + .75f, 1.f) - t1 * t1;
        return std::clamp(std::sqrt(std::max(tm * .5f, 0.f)) * 1.41f, 0.f, 1.f);
    }
    // ==== world streaming ==== TU3's per-update stream step (cGameAssetManager::Update 82477A68 -> UpdateAssetStreamManager 82479C30)
    // with the focus at the skater (Pres_ / Sim_LocalPlayerStreamerController::UpdateStreamer 8272AA88 / 8272AB80).
    // The stream focus: the host's override (--fixed-camera / --stream-path start), else the skater, else the followed body, else the
    // camera. The texture stream and the map's Pres cell residency (FrameParams::stream_focus, the proxy world) share it.
    std::array<float, 3> stream_focus_point() const {
        if (replay_stream_focus) {
            const auto& eye = (*replay_stream_focus)[0];
            return {eye.x, eye.y, eye.z};
        }
        std::array<float, 3> f{camera.position.x, camera.position.y, camera.position.z};
        if (stream_focus_override) f = *stream_focus_override;
        else if (const BodyTransform* b = body(options.skater_body_id)) f = {b->position[0], b->position[1], b->position[2]};
        else if (const BodyTransform* b2 = follow_id ? body(*follow_id) : nullptr) f = {b2->position[0], b2->position[1], b2->position[2]};
        return f;
    }
    void stream_world_textures() {
        if (!world_textures || world_texture_ids.empty()) return;
        const std::array<float, 3> f = stream_focus_point();
        // A teleport (TU3 StateLoading::DoTeleport 82706F50 -> the blocking load sub_828A3708): the focus jumped further than one cell
        // in a frame; wait for the new cells instead of showing the low-resolution copies (HOST threshold: one 100 m cell).
        const bool jump = !replay_stream_focus && stream_last_focus &&
            std::hypot(f[0] - (*stream_last_focus)[0], f[2] - (*stream_last_focus)[1]) > 100.f;
        std::optional<std::array<float, 2>> skater;
        if (replay_stream_focus) {
            const auto& at = (*replay_stream_focus)[1];
            skater = std::array<float, 2>{at.x, at.z};
        } else stream_last_focus = std::array<float, 2>{f[0], f[2]};
        world_textures->set_focus(f[0], f[2], skater);
        const auto began = std::chrono::steady_clock::now();
        const auto changes = jump ? world_textures->load_focus_blocking(std::chrono::milliseconds(3000)) : world_textures->poll();
        if (changes.empty()) return;
        std::size_t in = 0, out = 0;
        for (const auto& c : changes) {
            (c.high ? in : out) += 1;
            if (const auto it = world_texture_ids.find(c.key); it != world_texture_ids.end()) renderer->stream_map_texture(it->second, c.high);
        }
        if (jump) renderer->flush_streamed_textures();
        const auto st = world_textures->stats();
        std::cout << "STREAM_TEX frame " << presented << " focus " << f[0] << ',' << f[2];
        if (skater) std::cout << " replay_skater " << (*skater)[0] << ',' << (*skater)[1];
        std::cout << " cell " << st.focus_cell << " +" << in << " -" << out
                  << " cells " << st.loaded_cells << '/' << st.wanted_cells << " pending " << st.pending_loads << " streamed_mb " << (st.streamed_bytes >> 20)
                  << " cell_ms " << st.last_cell_ms << (jump ? " teleport_ms " + std::to_string(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count()) : std::string())
                  << '\n';
    }

    void meter_exposure(const Capture& c, float drawn_with) {
        static const std::array<float, 256> inverse = [] { // display byte -> tone_out input (bisection; tone_out is monotonic)
            std::array<float, 256> t{};
            for (int b = 0; b < 256; ++b) {
                float lo = 0.f, hi = 4.f; const float want = b / 255.f;
                for (int k = 0; k < 40; ++k) { const float mid = .5f * (lo + hi); (tone_out_scalar(mid) < want ? lo : hi) = mid; }
                t[static_cast<std::size_t>(b)] = .5f * (lo + hi);
            }
            return t;
        }();
        if (!c.width || !c.height || c.rgba.size() < std::size_t(c.width) * c.height * 4 || drawn_with <= 0.f) return;
        double log_sum = 0.0; std::size_t n = 0;
        for (std::uint32_t y = 4; y < c.height; y += 8) for (std::uint32_t x = 4; x < c.width; x += 8) {
            const auto* px = c.rgba.data() + (std::size_t(y) * c.width + x) * 4;
            const float lum = .2126f * inverse[px[0]] + .7152f * inverse[px[1]] + .0722f * inverse[px[2]];
            log_sum += std::log(lum + 1e-3f); ++n;
        }
        if (!n) return;
        const float scene = static_cast<float>(std::exp(log_sum / static_cast<double>(n))) / drawn_with;
        auto_exposure.last_scene = scene;
        auto_exposure.goal = std::clamp(auto_exposure.target / std::max(scene, 1e-4f), auto_exposure.min, auto_exposure.max);
    }
    std::string status, snapshot_error;
    std::vector<UiVertex> ui_vertices;
    std::vector<UiBatch> ui_batches;
    std::vector<RibbonVertex> ribbon_vertices;
    std::vector<RibbonBatch> ribbon_batches;
    std::vector<RibbonVertex> particle_vertices; // set_particles (retail particles, before the ribbons)
    std::vector<RibbonBatch> particle_batches;
    std::vector<RibbonVertex> merged_ribbon_vertices; // the frame's particles + ribbons (FrameParams::ribbons)
    std::vector<RibbonBatch> merged_ribbon_batches;
    std::vector<RibbonVertex> park_gizmo; // set_park_gizmo (the skate.Park axis gizmo pass)
    std::vector<SplineBlock> ribbon_splines; // set_ribbon_splines (spline_defaultVS constants)
    std::vector<LabelVertex> park_labels;    // set_park_labels (the skate.Park ribbon labels)
    render::ScreenBlur screen_blur;
    std::optional<TransformSnapshot> snapshot;
    std::unordered_map<std::uint32_t, BodyShape> shapes;
    std::optional<std::uint32_t> follow_id, last_follow_id;
    float follow_distance = 6.f;
    // ==== world streaming ==== (research/WORLD_STREAMING_TEXTURES.md)
    std::unique_ptr<assets::WorldTextureStream> world_textures;
    std::unordered_map<std::string, std::uint32_t> world_texture_ids; // streamed key -> one-based map texture id
    std::optional<assets::WorldSky> native_sky; // the world row's sky read from the game data (native districts)
    std::string district_cache_identity; // the loaded district's source (stream archive / package: path, size, time) for the load caches
    std::optional<std::array<float, 3>> stream_focus_override;
    std::optional<std::array<Vec3, 2>> replay_stream_focus;
    std::vector<std::uint8_t> replay_resident_cells;
    std::optional<std::array<float, 2>> stream_last_focus;
    std::FILE* frame_times = nullptr; // SKATE3_FRAME_TIMES=<csv>: one line per presented frame (frame interval, stream uploads)
    std::chrono::steady_clock::time_point frame_times_last{};
    bool low_camera = false;
    bool text_input = false; // host text entry: the viewer's own key controls are suspended
    bool board_trucks_hidden = false; // ==== cheat codes ==== mcfly: the trucks and wheels drawn at zero scale (0x8278E270)
    bool low_camera_initialized = false;
    Vec3 low_camera_position{};
    float follow_speed = 0.f;
    std::optional<RayHit> pick;
    bool open = true;

    // 827FFFB0 82800014..82800098 (research/SHADOWS.md 9): S+0 = the world's IsSkatePark (RenderMan+0x34786) unless the
    // RenderMan+0x20 override is set, which only the Create-A-Skater camera / the trick guide write (the port's "cas" location).
    // HOST A / B switch: SKATE3_PARK_CSM_OFF=1 keeps the open-world set (S+0 = 0) in park worlds too.
    bool park_shadow_world() const {
        static const bool off = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_PARK_CSM_OFF") == 0 && v && *v == '1'; std::free(v); return on; }();
        return world_skatepark && options.shadow_location != "cas" && options.shadow_location != "trick_guide" && !off;
    }
    float character_top = -INFINITY; // highest posed board / character / actor vertex (the park far set's 827FC4D0 scan)
    std::optional<FreeFlyCamera> gameplay_camera_previous; // set_gameplay_camera_previous: the motion blur's previous camera

    // Per-frame inputs of the retail shadows (research/SHADOWS.md). `board_world`
    // maps board-root bind space to world (the posed deck part). `player` false: a cutscene without it, its people stand in.
    void apply_retail_shadows(const Mat4& board_world, bool player) {
        if (options.dynamic_shadows) {
            // 827FC4D0 centres the depth range on the flagged scene instance's AABB
            // (INFERRED: the player skater): the posed character, else the board.
            const std::size_t end = player ? std::min(player_vertex_end, posed_board.size()) : 0; // the player only, not the living world actors
            const std::size_t first = character && end > board_vertex_count ? board_vertex_count : 0;
            CasterBounds casters{{INFINITY, INFINITY, INFINITY}, {-INFINITY, -INFINITY, -INFINITY}};
            const auto cover = [&](const Vec3& lo, const Vec3& hi) {
                casters.minimum = {std::min(casters.minimum.x, lo.x), std::min(casters.minimum.y, lo.y), std::min(casters.minimum.z, lo.z)};
                casters.maximum = {std::max(casters.maximum.x, hi.x), std::max(casters.maximum.y, hi.y), std::max(casters.maximum.z, hi.z)};
            };
            for (std::size_t i = first; i < end; ++i) {
                const Vec3 v{posed_board[i].position[0], posed_board[i].position[1], posed_board[i].position[2]};
                cover(v, v);
            }
            if (!player) for (const auto& actor : extra_actors) if (!actor.poses.empty()) cover(actor.box_min, actor.box_max);
            const Vec3 middle = (casters.minimum + casters.maximum) * 0.5f;
            params.skater_middle = {middle.x, middle.y, middle.z, 1.f};
            // 827FFFB0: a park world (S+0 = 1, outside Create-A-Skater) reads rendering/csm_park_edit, whose near-set fields are
            // cascade_shadowmap's (inherited); research/SHADOWS.md 9.
            const auto& settings = park_shadow_world() ? retail_shadows->park_cascades : retail_shadows->cascades;
            const auto fit = fit_cascade_shadows(settings, retail_shadows->sun, gameplay_camera.forward(), gameplay_camera.position, casters);
            params.shadows = {true, fit.caster_view_projection, fit.row0, fit.row1, fit.row2,
                              settings.self_bias, settings.blur_bias, fit.weights_5, fit.weights_3};
            // 827FC4D0's far-set scan: the highest AABB top of every renderable shadow-view entity; the host's share is the posed
            // board / character / living-world actor stream (hidden actor slots sit at y = -1e4).
            // The same maximum as one pass over the whole stream: the player's range, then each actor slice's own maximum in stream order
            // (kept since its last skinning: slices only change when skinned).
            character_top = -INFINITY;
            const std::size_t player_end = std::min(player_vertex_end, posed_board.size());
            for (std::size_t i = 0; i < player_end; ++i) character_top = std::max(character_top, posed_board[i].position[1]);
            if (posed_board.size() > player_end)
                for (const auto& actor : extra_actors) character_top = std::max(character_top, actor.slice_top);
            static const bool verify_top = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_VERIFY_BOARD_UPLOAD") == 0 && v && *v == '1'; std::free(v); return on; }();
            if (verify_top) { // HOST check: the old single pass over the whole stream
                float scan = -INFINITY;
                for (const auto& v : posed_board) scan = std::max(scan, v.position[1]);
                if (std::bit_cast<std::uint32_t>(scan) != std::bit_cast<std::uint32_t>(character_top)) std::cout << "CHARACTER_TOP_MISMATCH " << scan << " vs " << character_top << '\n';
            }
        }
        if (options.board_shadow) {
            // f_Deck_Matrix maps the game's camera space to board space (camWorld x
            // inverse(boardWorld), 827F1710); map.frag has world positions, so the
            // rows here are inverse(boardWorld) alone (HOST, same composition).
            const float a = board_world[0], b = board_world[4], c = board_world[8];
            const float d = board_world[1], e = board_world[5], f = board_world[9];
            const float g = board_world[2], h = board_world[6], k = board_world[10];
            const float det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
            if (std::abs(det) < 1e-12f) return;
            const float inv[3][3] = {{(e * k - f * h) / det, (c * h - b * k) / det, (b * f - c * e) / det},
                                     {(f * g - d * k) / det, (a * k - c * g) / det, (c * d - a * f) / det},
                                     {(d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det}};
            const Vec3 t{board_world[12], board_world[13], board_world[14]};
            for (int r = 0; r < 3; ++r)
                params.deck_occlusion.rows[static_cast<std::size_t>(r)] = {inv[r][0], inv[r][1], inv[r][2],
                    -(inv[r][0] * t.x + inv[r][1] * t.y + inv[r][2] * t.z)};
            // Board-root space = model space minus the Skateboard_Root bind
            // translation Y 0.0889999941 (RECOVERED, BOARD_RENDER_ASSETS.md); the
            // game's board matrix is the model origin (INFERRED), so restore it.
            params.deck_occlusion.rows[1][3] += 0.0889999941f;
            params.deck_occlusion.params = retail_shadows->deck_params;
            params.deck_occlusion.colour = retail_shadows->deck_colour;
            params.deck_occlusion.enabled = true;
        }
    }

    void view_spawn() {
        const CollisionAsset& asset = world->asset();
        const Vec3 forward = heading_forward(asset.heading);
        camera.position = asset.spawn - forward * 12.f + Vec3{0.f, 6.f, 0.f};
        camera.look_at(asset.spawn);
    }
    void view_overview() {
        const Vec3 centre = (bounds.minimum + bounds.maximum) * 0.5f;
        const float extent = length(bounds.maximum - bounds.minimum);
        camera.position = centre + Vec3{-0.35f, 0.45f, -0.35f} * extent;
        camera.look_at(centre);
    }
    const BodyTransform* body(std::uint32_t id) const {
        if (!snapshot) return nullptr;
        for (const auto& b : snapshot->bodies)
            if (b.stable_id == id) return &b;
        return nullptr;
    }

    // One upload: board vertices first, then the character (actor ranges). The character keeps its vertices with the merged
    // material ids; its textures move into `merged`.
    static void merge_character(assets::SkaterModel& merged, assets::SkaterModel& character) {
        const auto vertex_base = static_cast<std::uint32_t>(merged.vertices.size());
        const auto material_base = static_cast<std::uint32_t>(merged.materials.size());
        const auto texture_base = static_cast<std::uint32_t>(merged.textures.size());
        for (auto v : character.vertices) { v.material += material_base; merged.vertices.push_back(v); }
        for (const auto i : character.indices) merged.indices.push_back(vertex_base + i);
        for (auto m : character.materials) {
            if (m.albedo) m.albedo += texture_base;
            if (m.normal) m.normal += texture_base;
            if (m.specular) m.specular += texture_base;
            if (m.params) m.params += texture_base;
            if (m.native_params) m.native_params += texture_base;
            merged.materials.push_back(m);
        }
        merged.textures.insert(merged.textures.end(), std::make_move_iterator(character.textures.begin()), std::make_move_iterator(character.textures.end()));
        for (auto& v : character.vertices) v.material += material_base;
        character.textures.clear();
    }
    // TU3's Optimesh islands and anti-frustum quads of the map's district (research/RENDER_CULL_LOD.md) as its frustum-cull data, read
    // from the district's retail Pres stream when the map loads (assets::read_world_cull_data: the model / simulation assets' CPU
    // sections) and mapped onto the converted package (map_cull_from_world). Kept for the map's later rebuilds (Create-A-Skater). Without
    // the retail world stream the renderer culls HOST blocks.
    std::shared_ptr<const MapCullData> map_cull;
    std::string map_cull_key;
    std::shared_ptr<const assets::WorldCullData> native_cull; // from the district read (load_native_district), else read on demand
    // ==== proxy world ==== the loaded district's Pres cell residency (merge_proxy_world) and each district asset's set (its anti-frustum
    // quads); empty for a converted package (every cell drawn).
    render::MapResidency map_residency;
    std::unordered_map<std::uint64_t, std::uint16_t> map_asset_sets;
    // TU3's request pump over the map's cells (one collection request per update; render::pump_cells), run once per frame.
    render::CellStreamPump cell_pump;
    std::uint32_t cell_pump_updates = 0; // updates since the last settled state, for the PROXY_STREAM log
    void attach_residency(VisualMapData& data) {
        data.residency = map_residency;
        for (auto& q : data.curtains) {
            const auto it = map_asset_sets.find(q.asset);
            q.residency = it == map_asset_sets.end() ? 0 : it->second;
        }
    }
    void attach_map_islands(VisualMapData& data, const assets::SkateMap& map) {
        try {
            const std::string key = map.name + '|' + std::to_string(map.geometry.indices.size()) + '|' + std::to_string(map.geometry.vertices.size());
            if (map_cull_key != key) {
                map_cull.reset();
                map_cull_key = key;
                std::shared_ptr<const assets::WorldCullData> retail = native_cull;
                std::string from = "the district read";
                if (!retail)
                    if (const auto stream = find_district_stream(options.map, options.game_big_dir)) {
                        auto archive = open_district_archive(*stream, options.map.stem().string());
                        retail = std::make_shared<assets::WorldCullData>(assets::read_world_cull_data(*archive, 4));
                        from = archive->big_path().string() + " (slot index)";
                    }
                if (retail) {
                    const auto started = std::chrono::steady_clock::now();
                    auto cull = std::make_shared<MapCullData>(map_cull_from_world(map, *retail));
                    std::cout << "MAP_ISLANDS " << map.name << " from " << from << ' ' << retail->district << ": " << retail->models
                              << " models, " << cull->islands.size() << " islands (" << cull->meshes_matched << " meshes matched, " << cull->meshes_unmatched
                              << " not), " << cull->curtains.size() << " anti-frustum quads; index_ms " << retail->index_ms << " read_ms " << retail->read_ms
                              << " map_ms " << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()
                              << (retail->skipped_models ? " (" + std::to_string(retail->skipped_models) + " multi-model assets left to HOST blocks)" : std::string())
                              << '\n';
                    map_cull = std::move(cull);
                } else std::cout << "MAP_ISLANDS " << map.name << ": no retail world stream (worldDIST_" << map.name << ".big or a DLC pack); HOST cull blocks\n";
            }
            if (map_cull) {
                const auto used = attach_island_clusters(data, map_cull->islands);
                data.curtains = map_cull->curtains;
                std::cout << "MAP_ISLANDS " << map.name << ' ' << used << " of " << map_cull->islands.size() << " TU3 islands, "
                          << data.opaque_clusters.size() + data.blend_clusters.size() << " clusters, " << data.curtains.size() << " anti-frustum quads\n";
            } else data.source_triangle_slot = {};
        } catch (const std::exception& e) {
            data.opaque_clusters.clear();
            data.blend_clusters.clear();
            data.island_clusters = 0;
            data.source_triangle_slot = {};
            data.curtains.clear();
            std::cout << "MAP_ISLANDS " << map.name << " not used: " << e.what() << '\n';
        }
    }
    void keep_foliage_cutoffs(VisualMapData& data, const assets::SkateMap& visual) const {
        if (options.reference_foliage) return;
        for (std::size_t i = 0; i < visual.materials.size(); ++i)
            if (data.materials[i + 1].family == 9 || data.materials[i + 1].family == 10 ||
                (visual.materials[i].retail && visual.materials[i].retail->shader == "environmentsimple.alphatest"))
                data.materials[i + 1].alpha_cutoff = visual.materials[i].alpha_cutoff;
    }

    // Create-A-Skater (options.live_character): the set and the board as loaded, for replace_character.
    std::optional<assets::SkateMap> live_map;
    std::optional<assets::SkaterModel> live_board;
    // ==== cloth / hair ==== TU3 ROPA over the posed character (research/CLOTH_HAIR.md): after the skinning, before the upload.
    void apply_character_cloth(std::span<assets::SkateVertex> posed) {
        if (character_cloth_dirty) {
            character_cloth.reset();
            if (character && !character->cloth.empty()) {
                character_cloth.emplace(*character, assets::ropa::Store::process());
                std::cout << "ROPA character cloth: " << character_cloth->effect_count() << " effect(s) of " << character->cloth.size() << " ropa part(s)\n";
                if (character_cloth->empty()) character_cloth.reset();
            }
            character_cloth_dirty = false;
            cloth_reset = true;
        }
        if (!character_cloth) return;
        // HOST diagnostics: SKATE3_NO_ROPA=1 leaves the character rigid (A/B captures); SKATE3_ROPA_TRACE=1 prints, per frame, the step
        // and the largest distance a cloth vertex was moved from its skinned position.
        static const auto env_on = [](const char* name) { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, name) == 0 && v && *v && *v != '0'; std::free(v); return on; };
        static const bool no_cloth = env_on("SKATE3_NO_ROPA"), trace = env_on("SKATE3_ROPA_TRACE");
        if (no_cloth) return;
        std::vector<std::array<float, 3>> before;
        if (trace) { before.resize(posed.size()); for (std::size_t i = 0; i < posed.size(); ++i) before[i] = {posed[i].position[0], posed[i].position[1], posed[i].position[2]}; }
        character_cloth->apply(*character, character_poses, posed, cloth_step, cloth_reset);
        if (trace) {
            float worst = 0.f;
            std::ostringstream parts;
            for (const auto& part : character->cloth) {
                float w = 0.f;
                for (std::size_t i = part.first_vertex; i < part.first_vertex + std::size_t{part.vertex_count} && i < posed.size(); ++i) {
                    const float dx = posed[i].position[0] - before[i][0], dy = posed[i].position[1] - before[i][1], dz = posed[i].position[2] - before[i][2];
                    w = std::max(w, std::sqrt(dx * dx + dy * dy + dz * dz));
                }
                worst = std::max(worst, w);
                char key[24];
                std::snprintf(key, sizeof key, "%llx", static_cast<unsigned long long>(part.key));
                parts << ' ' << key << '=' << w * 100.f;
            }
            std::cout << "ROPA_TRACE frame " << presented << " step " << cloth_step << (cloth_reset ? " reset" : "") << " max_offset_cm " << worst * 100.f
                      << " parts_cm" << parts.str() << '\n';
        }
        cloth_reset = false;
    }

    bool replace_character(assets::SkaterModel next, std::vector<assets::MaterialMap> maps, std::optional<assets::SkaterModel> board) {
        if (!live_map || !live_board || !character || !next.skin || (!extra_actors.empty() && extra_bundle_sources.empty()) || !renderer) return false;
        for (const auto& m : next.materials)
            if (m.name.starts_with("Retail_Skate")) return false;
        if (board) { // ==== Free Play characters ==== his own board: the load's checks (articulated, board parts only, the same rig kind)
            if (board->rigid_bodies.empty() || board->board_rig.has_value() != live_board->board_rig.has_value() || !rigid_board) return false;
            for (const auto& m : board->materials)
                if (!m.name.starts_with("Retail_Skate")) return false;
        }
        // The live joint table stays as it is (the host's pose mapping is by index): the new skin is renumbered onto it by
        // name, joints it lacks keep their slot, joints it adds go after.
        const auto& names = character->skin->joint_names;
        auto& skin = *next.skin;
        const bool retail = !skin.inverse_bind.empty();
        if (retail != !character->skin->inverse_bind.empty()) return false;
        std::vector<std::string> table = names;
        std::vector<std::int32_t> parents = character->skin->joint_parents;
        std::vector<Mat4> inverse = character->skin->inverse_bind;
        std::vector<std::uint8_t> slot(skin.joint_names.size());
        for (std::size_t j = 0; j < skin.joint_names.size(); ++j) {
            const auto at = std::find(table.begin(), table.end(), skin.joint_names[j]);
            if (at != table.end()) {
                slot[j] = static_cast<std::uint8_t>(at - table.begin());
                if (retail) inverse[slot[j]] = skin.inverse_bind[j]; // the bind the new vertices were authored against
                continue;
            }
            if (table.size() >= 256) return false;
            slot[j] = static_cast<std::uint8_t>(table.size());
            table.push_back(skin.joint_names[j]);
            parents.push_back(-1);
            if (retail) inverse.push_back(skin.inverse_bind[j]);
        }
        for (std::size_t j = names.size(); j < table.size(); ++j) { // an added joint's parent, by name, in the live table
            const auto source = static_cast<std::size_t>(std::find(skin.joint_names.begin(), skin.joint_names.end(), table[j]) - skin.joint_names.begin());
            const auto parent = skin.joint_parents[source];
            parents[j] = parent < 0 ? -1 : slot[static_cast<std::size_t>(parent)];
        }
        for (auto& joints : skin.joints)
            for (auto& j : joints) j = slot[j];
        skin.joint_names = std::move(table);
        skin.joint_parents = std::move(parents);
        if (retail) skin.inverse_bind = std::move(inverse);
        if (options.game_big_dir && options.shadow_location == "cas") apply_character_scene_lighting(maps, *options.game_big_dir, "cas", scene_sun_yaw_degrees);
        else if (options.game_big_dir && options.shadow_location == "trick_guide") // ==== trick guide ==== the stage's render location
            try { apply_character_scene_lighting(maps, *options.game_big_dir, "trick_guide", 0.f); } catch (const std::exception& e) { std::cout << "TRICK_GUIDE character lighting: " << e.what() << '\n'; }
        if (!maps.empty()) assets::attach_material_maps(next, maps);
        const bool new_board = board.has_value();
        if (new_board) live_board = std::move(*board); // the new maps go on it below, as the load attaches its maps to the board
        auto merged = *live_board;
        // The build's Retail_SkateBoard / Truck / Wheel banks (the deck, trucks and wheels picked, CorrectSkateboard's editor
        // twin) go on the board too: attaching them to the skater alone kept the board as loaded.
        if (!maps.empty()) try { assets::attach_material_maps(merged, maps); }
        catch (const std::exception& e) { std::cout << "CAS board banks not attached (board kept): " << e.what() << '\n'; merged = *live_board; }
        std::optional<assets::SkaterModel> next_rigid; // the posed board's CPU copy, as the load makes it (GPU material ids after the set's)
        if (new_board) {
            next_rigid = merged;
            next_rigid->textures.clear();
            for (auto& v : next_rigid->vertices) v.material += static_cast<std::uint32_t>(live_map->materials.size());
        }
        merge_character(merged, next);
        // The extra actors (swap_with_extra_actors) after the new character, as the load appends them: each bundle's materials and
        // textures, then every instance's slice (hidden until posed again).
        std::vector<std::uint32_t> actor_first, actor_count;
        std::vector<ActorBundleMaterials> actor_gpu;
        if (!extra_actors.empty()) {
            const auto map_materials = static_cast<std::uint32_t>(live_map->materials.size());
            for (auto& src : extra_bundle_sources) {
                const auto material_base = static_cast<std::uint32_t>(merged.materials.size());
                const auto texture_base = static_cast<std::uint32_t>(merged.textures.size());
                for (auto m : src.materials) {
                    if (m.albedo) m.albedo += texture_base;
                    if (m.normal) m.normal += texture_base;
                    if (m.specular) m.specular += texture_base;
                    if (m.params) m.params += texture_base;
                    if (m.native_params) m.native_params += texture_base;
                    merged.materials.push_back(m);
                }
                merged.textures.insert(merged.textures.end(), src.textures.begin(), src.textures.end());
                // the bundle's vertices hold GPU ids (the map's count + its first in the skater model): move them to the new first
                for (auto& v : src.model->vertices) v.material = v.material - src.material_first + material_base;
                src.material_first = material_base;
                src.gpu.first = material_base;
                actor_gpu.push_back(src.gpu);
            }
            for (auto& actor : extra_actors) {
                const auto first = static_cast<std::uint32_t>(merged.vertices.size());
                for (auto v : actor.model->vertices) {
                    v.position[0] = 0.f; v.position[1] = -1.0e4f; v.position[2] = 0.f;
                    v.material -= map_materials; // skater-model ids, as the merged model holds them
                    merged.vertices.push_back(v);
                }
                for (const auto i : actor.model->indices) merged.indices.push_back(first + i);
                actor.vertex_first = first;
                actor.hidden.clear();
                actor.dirty = true;
                actor_first.push_back(first);
                actor_count.push_back(static_cast<std::uint32_t>(actor.model->vertices.size()));
            }
        }
        auto data = build_visual_map(*live_map, &merged);
        attach_map_islands(data, *live_map);
        attach_residency(data);
        if (!extra_actors.empty()) {
            attach_actor_instances(data, merged, actor_first, actor_count);
            for (const auto& bundle : actor_gpu) // as the load: their GPU materials follow the map's (map count + skater index + 1)
                for (std::size_t k = 0; k < bundle.colorize.size(); ++k) {
                    auto& m = data.materials[live_map->materials.size() + bundle.first + k + 1];
                    m.flags |= bundle.slot << render::visual_material_flags::actor_slot_shift;
                    if (bundle.slot && bundle.colorize[k]) m.flags |= render::visual_material_flags::colorize;
                }
        } else data.skater_triangle_position = {}; // no living-world instances here
        keep_foliage_cutoffs(data, *live_map);
        std::vector<assets::SkateTexture> textures = live_map->textures;
        textures.insert(textures.end(), std::make_move_iterator(merged.textures.begin()), std::make_move_iterator(merged.textures.end()));
        renderer->upload_visual_map(data, textures);
        if (world_textures) { // ==== world streaming ==== the re-upload dropped the swapped-in copies: give them back
            for (const auto& c : world_textures->current())
                if (const auto it = world_texture_ids.find(c.key); it != world_texture_ids.end()) renderer->stream_map_texture(it->second, c.high);
            renderer->flush_streamed_textures();
        }
        for (auto& v : next.vertices) v.material += static_cast<std::uint32_t>(live_map->materials.size());
        if (next_rigid) {
            board_vertex_count = next_rigid->vertices.size();
            rigid_board = std::move(next_rigid);
        }
        // Joints the new parts add ride on their nearest ancestor in the posed table until the host poses them.
        if (character_poses.size() == names.size()) {
            const auto posed = character_poses.size();
            for (std::size_t j = posed; j < next.skin->joint_names.size(); ++j)
                character_poses.push_back(ride_on_posed_ancestor(next.skin->joint_parents, j, character_poses, posed));
        }
        character = std::move(next);
        character_cloth_dirty = true;
        return true;
    }

    // Runs a pure-CPU load step. With a loading_tick the step runs on a worker thread while this thread keeps the host's loading screen alive.
    template <class F> auto offload(F&& work, std::source_location site=std::source_location::current()) -> decltype(work()) {
        if (!options.loading_tick) return work();
        const auto began=std::chrono::steady_clock::now();
        auto result = std::async(std::launch::async, std::forward<F>(work));
        while (result.wait_for(std::chrono::milliseconds(2)) != std::future_status::ready) options.loading_tick();
        auto value=result.get();
        const auto now=std::chrono::steady_clock::now();
        // ==== loading times ==== at_ms: since this viewer's construction began (the gaps between steps are main-thread work)
        std::cout<<"LOADING cpu line="<<site.line()<<" elapsed_ms="<<std::chrono::duration<double,std::milli>(now-began).count()
                 <<" at_ms="<<std::chrono::duration<double,std::milli>(now-constructed_at).count()<<'\n';
        return value;
    }

    void load() {
        const auto start = std::chrono::steady_clock::now();
        district_cache_identity.clear();
        native_sky.reset();
        // ==== world streaming ==== the board / character bundles and their material maps, read on a worker while the district
        // loads, their textures matched to the game's own createacharacter textures (cas_originals.hpp: stored format and mips in
        // place of the bundles' RGBA; a texture the bundle changed keeps its RGBA). --no-world-textures keeps every RGBA.
        using Bundles = LoadedBundles;
        std::future<Bundles> bundles;
        if (options.articulated_board_model && !options.skater_model)
            bundles = std::async(std::launch::async, [board = *options.articulated_board_model, character = options.skinned_character_model,
                                                      material = options.material_maps, native = options.native_material_maps,
                                                      originals = options.world_textures && !model_textures_rgba(), big_dir = options.game_big_dir] {
                return load_bundles(board, character, material, native, originals, big_dir);
            });
        DecodeOptions decode;
        decode.include_surfaceless_meshes = options.include_surfaceless;
        std::optional<assets::SkateMap> skate;
        // ==== object dropper ==== retail objects' render meshes join the map only after the native world step: its frames sidecar
        // is fingerprinted over the original vertices, and merging first made it fail (no native world shading or retail sky).
        std::vector<std::function<void()>> deferred_object_renders;
        std::vector<Triangle> load_dynamic_triangles; // retail objects' collision: applied as dynamic triangles (survives the cached world)
        CollisionAsset asset;
        if (options.placeholder_world) {
            asset.name = "loading";
            Triangle floor; floor.points = {Vec3{-1.f, 0.f, -1.f}, Vec3{1.f, 0.f, -1.f}, Vec3{0.f, 0.f, 1.f}};
            asset.triangles.push_back(floor);
        } else if (options.map.extension() == ".skate") {
            const std::string stem = options.map.stem().string();
            // ==== world streaming ==== the district from its retail world stream (default), else the converted package (HOST fallback)
            const auto stream = find_district_stream(options.map, options.game_big_dir);
            std::error_code map_ec;
            const bool stage = stem == "CreateSkater" || stem == assets::trick_guide::kSetName; // sets read from miscload.big (no file)
            if (!stream && !stage && !skate3::io::is_regular_file(options.map, map_ec))
                throw std::runtime_error("no world stream for " + stem + " (content/worldDIST_" + stem + ".big under the game data, or a DLC pack) and no " + options.map.string());
            const bool native_district = stream && !options.skate_package;
            bool native_start_unresolved = false;
            assets::WorldTextureStreamOptions texture_options;
            texture_options.stream = options.texture_streaming;
            native_cull.reset(); // only a district read from its stream carries its cull data
            map_residency = {};
            map_asset_sets.clear();
            cell_pump = {};
            cell_pump_updates = 0;
            if (native_district) {
                auto native = offload([&] { return load_native_district(*stream, stem); });
                const auto& st = native.district.stats;
                std::cout << "WORLD_DISTRICT " << stem << " from " << stream->describe() << (native.reused ? " (kept from the last load)" : "") << ": "
                          << st.pres_cells << " Pres + " << st.sim_cells << " Sim cells, " << st.models << " models, " << st.meshes << " meshes, "
                          << st.textures << " textures, " << st.collision_meshes << " collision meshes, " << st.rails << " rails; "
                          << (st.bytes_read >> 20) << " MB read in " << st.read_ms << " ms, total " << native.ms << " ms, notes " << native.district.notes.size() << '\n';
                for (std::size_t n = 0; n < native.district.notes.size() && n < 5; ++n) std::cout << "WORLD_DISTRICT note " << native.district.notes[n] << '\n';
                skate = std::move(native.district.map);
                native_cull = native.cull;
                if (native.start) {
                    skate->spawn = native.start->position;
                    skate->heading = native.start->heading;
                    std::cout << "WORLD_DISTRICT start " << native.start->locator << " (" << native.start->source << ") " << skate->spawn[0] << ','
                              << skate->spawn[1] << ',' << skate->spawn[2] << " heading " << skate->heading << '\n';
                } else native_start_unresolved = true; // the converter's geometric rule on the collision, below
                district_cache_identity = district_identity(*stream, stem);
                native_sky = std::move(native.sky);
                if (native_sky && native_sky->scenery) { // the sky model's background meshes (DLC_DW_MegaCompund): world geometry, drawn, not solid
                    assets::merge_skate_object(*skate, *native_sky->scenery, {0.f, 0.f, 0.f}, 0.f, "sky scenery");
                    std::cout << "WORLD_DISTRICT sky scenery: " << native_sky->scenery->materials.size() << " meshes, "
                              << native_sky->scenery->geometry.indices.size() / 3 << " triangles, " << native_sky->scenery->textures.size() << " textures\n";
                }
                if (native.water) { // the world's water model: world geometry, drawn, not solid (TU3's water wipeout is the district's collision)
                    assets::merge_skate_object(*skate, native.water->map, {0.f, 0.f, 0.f}, 0.f, "water");
                    std::cout << "WORLD_DISTRICT water " << native.water->model << " + " << native.water->texture_set << ": " << native.water->map.materials.size()
                              << " meshes, " << native.water->map.geometry.indices.size() / 3 << " triangles, " << native.water->map.textures.size() << " textures, "
                              << native.water->unresolved << " unresolved\n";
                } else if (!native.water_error.empty()) std::cout << "WORLD_DISTRICT water not read: " << native.water_error << '\n';
                if (!native_sky) std::cout << "WORLD_DISTRICT sky not read from the game data" << (native.sky_error.empty() ? std::string(" (no world row names one)") : ": " + native.sky_error) << '\n';
                if (options.proxy_world) { // ==== proxy world ==== TU3's Pres cell residency and far LOD (research/RENDER_CULL_LOD.md 1.6)
                    try {
                        std::size_t skipped_cells = 0;
                        map_residency = merge_proxy_world(*skate, native.district, native.proxy.get(), native.pres_collections, map_asset_sets, skipped_cells);
                        if (native.proxy && native.proxy_cull && native_cull) { // the proxy models' islands join the district's (model ordinals after it)
                            auto both = std::make_shared<assets::WorldCullData>(*native_cull);
                            for (auto mesh : native.proxy_cull->meshes) { mesh.model += static_cast<std::uint32_t>(both->models); both->meshes.push_back(std::move(mesh)); }
                            both->models += native.proxy_cull->models;
                            both->assets_read += native.proxy_cull->assets_read;
                            both->skipped_models += native.proxy_cull->skipped_models;
                            native_cull = std::move(both);
                        }
                        std::size_t full = 0, proxies = 0;
                        for (const auto& set : map_residency.sets) full += set.kind == render::ResidencySet::full, proxies += set.kind == render::ResidencySet::proxy;
                        std::cout << "PROXY_WORLD " << stem << ": " << map_residency.cells.size() << " Pres cells (" << native.pres_collections.size()
                                  << " .xss records, cell " << map_residency.cell_size << " m, first min x " << map_residency.origin_x << ", " << skipped_cells
                                  << " flagged), " << full << " full-detail cell sets, "
                                  << (native.proxy ? std::to_string(native.proxy->sources.size()) + " proxy meshes in " + std::to_string(proxies) + " proxy cells, " +
                                                         std::to_string(native.proxy->map.geometry.indices.size() / 3) + " triangles, " +
                                                         std::to_string(native.proxy->map.textures.size()) + " textures, read in " + std::to_string(native.proxy_ms) + " ms"
                                                   : std::string("no proxy world") + (native.proxy_error.empty() ? "" : " (" + native.proxy_error + ")"))
                                  << " [world row " << (native.proxy_row.empty() ? std::string("not found") : native.proxy_row) << "]"
                                  << "; full detail within " << map_residency.reach << " m of the skater's cell\n";
                        if (native.proxy) for (std::size_t n = 0; n < native.proxy->notes.size() && n < 3; ++n) std::cout << "PROXY_WORLD note " << native.proxy->notes[n] << '\n';
                    } catch (const std::exception& e) {
                        map_residency = {};
                        map_asset_sets.clear();
                        std::cout << "PROXY_WORLD not used: " << e.what() << '\n';
                    }
                }
                if (options.world_textures)
                    world_textures = offload([&]() -> std::unique_ptr<assets::WorldTextureStream> {
                        try { return std::make_unique<assets::WorldTextureStream>(open_district_archive(*stream, stem), std::move(native.district.textures), texture_options); }
                        catch (const std::exception& e) { std::cout << "WORLD_TEXTURES streaming off: " << e.what() << '\n'; return nullptr; }
                    });
                if (world_textures) {
                    const auto ts = world_textures->stats();
                    std::cout << "WORLD_TEXTURES resident " << ts.resident_textures << " (" << (ts.resident_bytes >> 20) << " MB with mips, " << ts.cube_textures
                              << " cube maps), " << ts.tex_cells << " Tex cells streamed (cells_ms " << ts.cells_ms << ")" << (texture_options.stream ? "" : " (streaming off)") << '\n';
                }
            } else {
            if (stream && options.world_textures && !stage) // the stream's originals in place of the package's RGBA
                world_textures = offload([&]() -> std::unique_ptr<assets::WorldTextureStream> {
                    try {
                        auto archive = open_district_archive(*stream, stem);
                        assets::DistrictLoadOptions textures_only;
                        textures_only.models = false;
                        textures_only.collision = false;
                        auto d = assets::load_district(*archive, textures_only);
                        std::cout << "WORLD_TEXTURES " << stem << " from " << stream->describe() << ": " << d.textures.size() << " Pres copies read in " << d.stats.total_ms << " ms\n";
                        return std::make_unique<assets::WorldTextureStream>(std::move(archive), std::move(d.textures), texture_options);
                    } catch (const std::exception& e) {
                        std::cout << "WORLD_TEXTURES " << stream->describe() << " unreadable: " << e.what() << "; the converted package's textures are used\n";
                        return nullptr;
                    }
                });
            if (!stage) {
                std::error_code ec;
                district_cache_identity = "skate|" + std::filesystem::absolute(options.map).lexically_normal().string() + "|" + std::to_string(skate3::io::file_size(options.map, ec)) +
                                          "|" + std::to_string(skate3::io::last_write_time(options.map, ec).time_since_epoch().count());
            }
            skate = offload([&] {
                assets::SkateLoadOptions load;
                if(stem=="CreateSkater"){ // ==== Create-A-Skater ==== the set from the game's miscload.big at run time (assets/cas_set.hpp; no packed file)
                    std::filesystem::path big;
                    std::error_code big_ec;
                    if(options.game_big_dir&&skate3::io::is_regular_file(*options.game_big_dir/"miscload.big",big_ec))big=*options.game_big_dir;
                    else if(const auto misc=assets::find_cas_game_file("big/miscload.big");!misc.empty())big=misc.parent_path();
                    if(big.empty())throw std::runtime_error("the character-creator set needs the game's data/big/miscload.big (--game-data)");
                    assets::CasSetOptions set_options;
                    set_options.rgba=!options.world_textures; // --no-world-textures: the RGBA decode, as the packed set held it
                    auto set=assets::load_cas_set(big,set_options);
                    std::cout<<"CAS_SET "<<assets::kCasSetModel<<" from "<<(big/"miscload.big").string()<<": "<<set.map.materials.size()<<" materials, "
                             <<set.map.textures.size()<<" textures ("<<(set_options.rgba?"RGBA":"stored formats + mips")<<"), "<<set.map.geometry.indices.size()/3
                             <<" triangles, "<<set.unresolved<<" unresolved texture slots\n";
                    for(const auto& note:set.notes)std::cout<<"CAS_SET note: "<<note<<'\n';
                    return std::move(set.map);
                }
                if(stem==assets::trick_guide::kSetName){ // ==== trick guide ==== the stage from the game's miscload.big at run time (trick_guide.hpp)
                    std::filesystem::path big;
                    std::error_code big_ec;
                    if(options.game_big_dir&&skate3::io::is_regular_file(*options.game_big_dir/"miscload.big",big_ec))big=*options.game_big_dir;
                    else if(const auto misc=assets::find_cas_game_file("big/miscload.big");!misc.empty())big=misc.parent_path();
                    if(big.empty())throw std::runtime_error("the trick guide stage needs the game's data/big/miscload.big (--game-data)");
                    std::size_t unresolved=0;std::vector<std::string> notes;
                    auto map=assets::trick_guide::load_set(big,!options.world_textures,&unresolved,&notes);
                    std::array<float,3> lo{1e30f,1e30f,1e30f},hi{-1e30f,-1e30f,-1e30f};
                    for(const auto& v:map.geometry.vertices)for(int k=0;k<3;++k){lo[k]=std::min(lo[k],v.position[k]);hi[k]=std::max(hi[k],v.position[k]);}
                    std::cout<<"TRICK_GUIDE_SET "<<assets::trick_guide::kSetModel<<" from "<<(big/"miscload.big").string()<<": "<<map.materials.size()<<" materials, "
                             <<map.textures.size()<<" textures, "<<map.geometry.indices.size()/3<<" triangles, "<<unresolved<<" unresolved texture slots, bounds ("
                             <<lo[0]<<','<<lo[1]<<','<<lo[2]<<")..("<<hi[0]<<','<<hi[1]<<','<<hi[2]<<")\n";
                    for(const auto& note:notes)std::cout<<"TRICK_GUIDE_SET note: "<<note<<'\n';
                    return map;
                }
                // ==== world streaming ==== the originals replace these textures: their converted RGBA is never inflated
                if(world_textures)load.skip_texture_decode=[ws=world_textures.get()](std::string_view name){bool cube=false;return ws->known(name,&cube)&&!cube;};
                static bool retained_skipped=false;
                // Bound the CPU cache to one original district. Copies are working
                // data because lighting/upload moves its textures/materials later.
                static std::shared_ptr<const assets::SkateMap> retained;
                static std::filesystem::path path;
                static std::filesystem::file_time_type stamp;
                static std::uintmax_t size=0;
                const auto next_path=std::filesystem::absolute(options.map).lexically_normal();
                const auto next_stamp=skate3::io::last_write_time(options.map);
                const auto next_size=skate3::io::file_size(options.map);
                MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);
                if(GlobalMemoryStatusEx(&memory)&&memory.ullAvailPageFile<next_size*3ull+(512ull<<20)){
                    retained.reset();
                    std::cout<<"LOADING decoded cache bypassed: low commit headroom\n";
                    return assets::load_skate_map(options.map,load);
                }
                if(!retained||path!=next_path||stamp!=next_stamp||size!=next_size||retained_skipped!=bool(load.skip_texture_decode)){
                    retained=std::make_shared<const assets::SkateMap>(assets::load_skate_map(options.map,load));
                    path=next_path;stamp=next_stamp;size=next_size;retained_skipped=bool(load.skip_texture_decode);
                }else std::cout<<"LOADING reused decoded district package\n";
                return *retained;
            });
            if (world_textures) { // ==== world streaming ==== the stored format and mips in place of the converted RGBA
                std::size_t originals = 0;
                for (auto& t : skate->textures)
                    if (auto g = world_textures->resident(t.name)) { t.original = std::move(g); ++originals; }
                std::cout << "WORLD_TEXTURES " << originals << " of " << skate->textures.size() << " package textures replaced by the originals\n";
            }
            } // the package (HOST fallback)
            const auto rwcm = std::find_if(skate->extensions.begin(), skate->extensions.end(), [](const auto& e) {
                return std::string_view(e.tag.data(), 4) == "RWCM" && e.schema == 1;
            });
            if (rwcm == skate->extensions.end()) {
                // HOST: a render-only scene map (character-creator set) carries its visible triangles as stand-in collision (assets/src/skate_map.cpp).
                if (skate->geometry.collision.empty()) throw std::runtime_error("package has no RWCM collision archive");
                for (const auto& c : skate->geometry.collision) {
                    Triangle t;
                    for (std::size_t k = 0; k < 3; ++k) t.points[k] = Vec3{c.points[k][0], c.points[k][1], c.points[k][2]};
                    asset.triangles.push_back(t);
                }
            }
            else asset = offload([&] { return decode_rwcmset(rwcm->payload, decode); });
            if (native_start_unresolved) { // HOST (map_writer's SpawnSelector, as the converted package chose it): no start locator
                // the converter decoded every ClusteredMesh (decode_rx2_clustered_meshes), surfaceless ones included
                const auto at = offload([&] {
                    if (decode.include_surfaceless_meshes || rwcm == skate->extensions.end()) return converter_spawn(asset.triangles);
                    DecodeOptions every = decode;
                    every.include_surfaceless_meshes = true;
                    return converter_spawn(decode_rwcmset(rwcm->payload, every).triangles);
                });
                skate->spawn = at.value_or(std::array<float, 3>{0.f, 0.f, 0.f});
                skate->heading = 0.f;
                std::cout << "WORLD_DISTRICT start unresolved: the converter's geometric spawn " << skate->spawn[0] << ',' << skate->spawn[1] << ','
                          << skate->spawn[2] << (at ? "" : " (none found: origin)") << '\n';
            }
            for (const auto& e : skate->extensions)
                if (std::string_view(e.tag.data(), 4) == "WMET") map_grind_extensions.push_back(e);
            std::size_t park_pieces_retail = 0, park_pieces_visible = 0, park_pieces_fused = 0;
            std::vector<std::unique_ptr<assets::BigArchive>> park_archives; // opened on the first piece (index only)
            struct ParkModelCollision { std::vector<std::vector<std::uint8_t>> meshes; std::vector<Triangle> local; };
            std::map<std::string, ParkModelCollision> park_collision_cache; // model id -> its ClusteredMesh objects, decoded (local space)
            std::vector<ParkFusePiece> park_fuse_inputs;                     // TU3's fused park mesh (skate3/park_collision.hpp)
            const auto park_model_collision = [&](const std::string& stem) -> const ParkModelCollision& {
                if (const auto found = park_collision_cache.find(stem); found != park_collision_cache.end()) return found->second;
                auto& entry = park_collision_cache[stem];
                auto& out = entry.local;
                std::uint64_t id = 0;
                if (stem.size() != 18 || stem.compare(0, 2, "0x") != 0) return entry;
                try { id = std::stoull(stem.substr(2), nullptr, 16); } catch (const std::exception&) { return entry; }
                if (park_archives.empty())
                    for (const auto& path : options.park_model_archives)
                        try { park_archives.push_back(std::make_unique<assets::BigArchive>(path)); }
                        catch (const std::exception& e) { std::cout << "PARK_COLLISION archive skipped " << path.string() << ": " << e.what() << '\n'; }
                std::vector<const assets::BigArchive*> archives;
                for (const auto& a : park_archives) archives.push_back(a.get());
                try {
                    DecodeOptions keep; keep.include_surfaceless_meshes = true;
                    entry.meshes = assets::load_park_model_collision(archives, id);
                    for (const auto& mesh : entry.meshes) {
                        const auto local = decode_rwcmset(assets::wrap_clustered_mesh_as_rwcmset(mesh, stem), keep);
                        out.insert(out.end(), local.triangles.begin(), local.triangles.end());
                    }
                } catch (const std::exception& e) { std::cout << "PARK_COLLISION " << stem << " unreadable: " << e.what() << '\n'; out.clear(); entry.meshes.clear(); }
                return entry;
            };
            // ==== loading times ==== each distinct park piece model is read once, all in one load step: a park repeats its piece types
            // (MegaPark: 450 pieces), and one step per piece cost a loading-screen frame each (15 s of a 19 s MegaPark load in hidden
            // runs). load_park_object_model depends only on the library, the path and the decode flag; merge_skate_object only reads
            // the model. SKATE3_LOADING_AB=old reads every piece in its own step, as before.
            struct ParkPart { std::optional<assets::SkateMap> map; std::string error; };
            std::map<std::pair<std::string, bool>, ParkPart> park_parts;
            static const bool park_parts_ab_old = [] { char* v = nullptr; std::size_t len = 0; const bool old = _dupenv_s(&v, &len, "SKATE3_LOADING_AB") == 0 && v && std::string_view(v) == "old"; std::free(v); return old; }();
            if (!park_parts_ab_old) {
                std::vector<std::pair<std::filesystem::path, bool>> wanted;
                for (const auto& object : options.map_objects)
                    if (!object.retail && park_parts.try_emplace({object.path.string(), object.static_render}).second) wanted.push_back({object.path, object.static_render});
                if (!wanted.empty()) {
                    const auto began = std::chrono::steady_clock::now();
                    offload([&] {
                        for (const auto& [path, static_render] : wanted) {
                            auto& part = park_parts.at({path.string(), static_render});
                            try { part.map = load_park_object_model(options, path, 0, static_render); } catch (const std::exception& e) { part.error = e.what(); }
                        }
                        return true;
                    });
                    std::cout << "PARK_PIECES " << wanted.size() << " distinct models for " << options.map_objects.size() << " objects read in "
                              << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() << " ms\n";
                }
            }
            for (std::size_t n = 0; n < options.map_objects.size(); ++n) { // HOST skate.Park objects: drawn with the map, solid in its collision, grindable
                const auto& object = options.map_objects[n];
                if (object.retail) { // ==== object dropper ==== retail parkassets.big object (research/OBJECT_DROPPER.md)
                    try {
                        std::array<float, 3> position = object.position;
                        float yaw = object.yaw;
                        if (object.spawn_relative) { // HOST placement: offset in the spawn frame, then dropped onto the collision below
                            const auto anchor = object.anchor ? *object.anchor : skate->spawn;
                            const float ay = object.anchor_yaw, c = std::cos(ay), s = std::sin(ay);
                            position = {anchor[0] + c * object.position[0] + s * object.position[2], anchor[1] + object.position[1],
                                        anchor[2] - s * object.position[0] + c * object.position[2]};
                            yaw += ay;
                            { // HOST: centre the object's render footprint (XZ AABB) on the drop point; retail pivots are unrecovered
                                const auto& lo = object.retail->bounds_min; const auto& hi = object.retail->bounds_max;
                                const float cx = .5f * (lo[0] + hi[0]), cz = .5f * (lo[2] + hi[2]), yc = std::cos(yaw), ys = std::sin(yaw);
                                position[0] -= yc * cx + ys * cz; position[2] -= -ys * cx + yc * cz;
                            }
                            // Downward ray (Moller-Trumbore) from 3 m above against every triangle: the highest surface below.
                            const Vec3 o{position[0], position[1] + 3.f, position[2]};
                            float best = 8.f; bool hit = false;
                            for (const auto& t : asset.triangles) {
                                const auto& a = t.points[0]; const auto& b = t.points[1]; const auto& q = t.points[2];
                                const float e1x = b.x - a.x, e1y = b.y - a.y, e1z = b.z - a.z, e2x = q.x - a.x, e2y = q.y - a.y, e2z = q.z - a.z;
                                const float px = -e2z, pz = e2x; // d = (0,-1,0): p = d x e2 = (-e2z, 0, e2x)
                                const float det = e1x * px + e1z * pz;
                                if (std::fabs(det) < 1e-9f) continue;
                                const float inv = 1.f / det, tx = o.x - a.x, ty = o.y - a.y, tz = o.z - a.z;
                                const float u = (tx * px + tz * pz) * inv; if (u < 0.f || u > 1.f) continue;
                                const float qx = ty * e1z - tz * e1y, qy = tz * e1x - tx * e1z, qz = tx * e1y - ty * e1x;
                                const float v = (-qy) * inv; if (v < 0.f || u + v > 1.f) continue;
                                const float d = (e2x * qx + e2y * qy + e2z * qz) * inv;
                                if (d > 0.f && d < best) { best = d; hit = true; }
                            }
                            if (hit) position[1] = o.y - best;
                            std::cout << "DROPPER ground " << (hit ? "hit" : "miss (kept spawn height)") << " y=" << position[1] << '\n';
                        } else { // absolute (LB + B menu layout): the stored point is the footprint centre, as the cursor showed it
                            const auto& lo = object.retail->bounds_min; const auto& hi = object.retail->bounds_max;
                            const float cx = .5f * (lo[0] + hi[0]), cz = .5f * (lo[2] + hi[2]), yc = std::cos(yaw), ys = std::sin(yaw);
                            position[0] -= yc * cx + ys * cz; position[2] -= -ys * cx + yc * cz;
                        }
                        const auto instance = std::to_string(n) + ":" + object.retail->name;
                        deferred_object_renders.push_back([&skate, retail = object.retail, position, yaw, instance] {
                            assets::merge_skate_object(*skate, retail->render, position, yaw, instance); }); // render only (no collision)
                        std::size_t added = 0;
                        if (!object.retail->clustered_mesh.empty()) {
                            DecodeOptions keep; keep.include_surfaceless_meshes = true;
                            const auto local = decode_rwcmset(assets::wrap_clustered_mesh_as_rwcmset(object.retail->clustered_mesh, object.retail->name), keep);
                            const float c = std::cos(yaw), s = std::sin(yaw); // merge_skate_object's rotation about +Y
                            for (auto t : local.triangles) {
                                for (auto& p : t.points) p = Vec3{c * p.x + s * p.z + position[0], p.y + position[1], -s * p.x + c * p.z + position[2]};
                                load_dynamic_triangles.push_back(t); ++added;
                            }
                        }
                        std::cout << "DROPPER placed " << object.retail->name << " at " << position[0] << ',' << position[1] << ',' << position[2]
                                  << " yaw " << yaw << ": render tris " << object.retail->render.geometry.indices.size() / 3
                                  << ", retail collision tris " << added << '\n';
                    } catch (const std::exception& e) { std::cout << "DROPPER skipped " << object.retail->name << ": " << e.what() << '\n'; }
                    continue;
                }
                try {
                    std::optional<assets::SkateMap> own_part; // SKATE3_LOADING_AB=old: this piece's own load step
                    const assets::SkateMap* part_model = nullptr;
                    if (const auto found = park_parts.find({object.path.string(), object.static_render}); found != park_parts.end()) {
                        if (!found->second.map) throw std::runtime_error(found->second.error);
                        part_model = &*found->second.map;
                    } else {
                        own_part = offload([&] { return load_park_object_model(options, object.path, 0, object.static_render); });
                        part_model = &*own_part;
                    }
                    const auto& part = *part_model;
                    const auto instance = std::to_string(n) + ":" + object.path.stem().string();
                    // A live park piece is drawn by the host (dynamic props) and its rails are NOT the map's: TU3 queries the committed
                    // pieces' splines through the terrain manager (82868860) and the DMOs' through LWDynamicObjectMan (82C4C4E0) at their
                    // current matrices (the deck viewer's ViewerGrind::set_placed), so a load-time copy would go stale.
                    assets::SkateMap rails_only;
                    auto& target = object.static_render ? *skate : rails_only;
                    const auto visible = object.rotation ? assets::merge_skate_object(target, part, object.position, *object.rotation, instance, object.tint)
                                                         : assets::merge_skate_object(target, part, object.position, object.yaw, instance, object.tint);
                    if (!object.static_render && options.park_rails_in_map) for (auto& rail : rails_only.rails) skate->rails.push_back(std::move(rail));
                    // The model's own collision (its RX2 ClusteredMesh objects, edge codes and sidedness as authored), placed like
                    // the drawn mesh: local point v -> v.x row0 + v.y row1 + v.z row2 + position (the yaw form is the same rotation).
                    if (!object.collide) continue; // the host's live park collision
                    const auto& retail = park_model_collision(object.path.stem().string());
                    const auto& retail_collision = retail.local;
                    std::array<std::array<float, 3>, 3> rows;
                    if (object.rotation) rows = *object.rotation;
                    else { const float c = std::cos(object.yaw), s = std::sin(object.yaw); rows = {{{c, 0.f, -s}, {0.f, 1.f, 0.f}, {s, 0.f, c}}}; }
                    if (!retail.meshes.empty() && object.park_fuse && !options.park_unfused_collision) { // the fused park mesh, built after the loop
                        for (const auto& mesh : retail.meshes) park_fuse_inputs.push_back({mesh, {rows[0], rows[1], rows[2], object.position}});
                        ++park_pieces_fused;
                    } else if (!retail_collision.empty()) {
                        for (auto t : retail_collision) {
                            for (auto& p : t.points) {
                                const Vec3 v = p;
                                p = Vec3{v.x * rows[0][0] + v.y * rows[1][0] + v.z * rows[2][0] + object.position[0],
                                         v.x * rows[0][1] + v.y * rows[1][1] + v.z * rows[2][1] + object.position[1],
                                         v.x * rows[0][2] + v.y * rows[1][2] + v.z * rows[2][2] + object.position[2]};
                            }
                            load_dynamic_triangles.push_back(t); // dynamic: the cached district tree never holds park pieces
                        }
                        ++park_pieces_retail;
                    } else {
                        for (const auto& c : visible) { // HOST fallback: the visible triangles (no edge codes, two-sided)
                            Triangle t;
                            for (std::size_t k = 0; k < 3; ++k) t.points[k] = Vec3{c.points[k][0], c.points[k][1], c.points[k][2]};
                            load_dynamic_triangles.push_back(t);
                        }
                        ++park_pieces_visible;
                    }
                } catch (const std::exception& e) { std::cout << "MAP_OBJECT skipped " << object.path.string() << ": " << e.what() << '\n'; }
            }
            map_rails = skate->rails; // the map's own rails, then the placed objects' (named "object:<n>:<asset>/...")
            if (!park_fuse_inputs.empty()) { // SkateParkView 0x827765C0: one welded mesh for every fused piece (TU3 weld tolerance 0.02)
                ParkFuseStats fuse_stats;
                const auto fused = offload([&] { return fuse_park_collision(park_fuse_inputs, 0.02f, &fuse_stats); });
                load_dynamic_triangles.insert(load_dynamic_triangles.end(), fused.begin(), fused.end()); // dynamic tree (rebuilt per load and edit)
                std::cout << "PARK_COLLISION fused " << park_pieces_fused << " pieces: " << fuse_stats.vertices << " vertices (" << fuse_stats.welded
                          << " welded), " << fuse_stats.triangles << " triangles (" << fuse_stats.degenerate << " degenerate, " << fuse_stats.coincident
                          << " coincident faces removed), edges " << fuse_stats.matched_edges << " matched / " << fuse_stats.unmatched_edges << " open\n";
            }
            if (!options.map_objects.empty())
                std::cout << "MAP_OBJECTS " << options.map_objects.size() << " merged; collision: " << park_pieces_fused << " fused, " << park_pieces_retail
                          << " own retail ClusteredMesh, " << park_pieces_visible << " visible triangles (HOST, model not in the park archives)\n";
            asset.name = skate->name;
            asset.spawn = {skate->spawn[0], skate->spawn[1], skate->spawn[2]};
            asset.heading = skate->heading;
            if (skate->frames_applied)
                std::cout << "WORLD_DISTRICT map materials=" << skate->materials.size() << " textures=" << skate->textures.size()
                          << " triangles=" << skate->geometry.indices.size() / 3 << " [retail world stream]\n";
            else if (stage)
                std::cout << "STAGE_SET " << stem << " map materials=" << skate->materials.size() << " textures=" << skate->textures.size()
                          << " triangles=" << skate->geometry.indices.size() / 3 << " [retail miscload.big]\n";
            else
                std::cout << "SKATE package v" << skate->version << " materials=" << skate->materials.size()
                          << " textures=" << skate->textures.size() << " triangles=" << skate->geometry.indices.size() / 3
                          << " [CONVERTED INTERMEDIATE - not the parity asset path]\n";
        } else {
            asset = offload([&] { return load_collision_asset(options.map, decode); });
        }
        std::optional<assets::SkaterModel> skater;
        if (options.articulated_board_model) {
            if (options.skater_model) throw std::invalid_argument("Choose articulated board or legacy CAS model");
            auto prefetched = offload([&] { return bundles.get(); }); // read (and matched) while the district loaded
            skater = std::move(prefetched.board);
            if (skater->rigid_bodies.empty()) throw std::invalid_argument("Articulated board requires rigid vertex ownership (v2/v3)");
            for (const auto& m : skater->materials)
                if (!m.name.starts_with("Retail_Skate")) throw std::invalid_argument("Articulated model contains non-board geometry");
            for (const auto id : options.board_part_body_ids)
                if (!id) throw std::invalid_argument("Articulated board needs explicit body ids");
            for (const auto& inverse : options.board_inverse_rest) {
                if (std::any_of(inverse.begin(), inverse.end(), [](float v) { return !std::isfinite(v); }) ||
                    inverse[3] != 0.f || inverse[7] != 0.f || inverse[11] != 0.f || inverse[15] != 1.f)
                    throw std::invalid_argument("Articulated board needs finite affine inverse-rest frames");
            }
            if(skater->board_rig) {
                if(!std::isfinite(options.board_truck_rest_height))throw std::invalid_argument("Missing truck rest height");
                for(const auto& frame:options.board_truck_frames)
                    if(frame[15]!=1.f||std::any_of(frame.begin(),frame.end(),[](float v){return !std::isfinite(v);}))
                        throw std::invalid_argument("Posed board requires explicit constructor truck frames");
            }
            has_board = true;
            board_vertex_count=skater->vertices.size();
            std::vector<assets::MaterialMap> maps;
            maps = std::move(prefetched.maps); // options.material_maps, then options.native_material_maps
            offload([&]{
                if(options.game_big_dir&&options.shadow_location=="cas")apply_character_scene_lighting(maps,*options.game_big_dir,"cas",scene_sun_yaw_degrees);
                else if(options.game_big_dir&&options.shadow_location=="trick_guide") // ==== trick guide ==== the stage's render location
                    try{apply_character_scene_lighting(maps,*options.game_big_dir,"trick_guide",0.f);}catch(const std::exception& e){std::cout<<"TRICK_GUIDE character lighting: "<<e.what()<<'\n';}
                if(!maps.empty())assets::attach_material_maps(*skater,maps);
                return true;
            });
            if (options.skinned_character_model) {
                character = std::move(prefetched.character);
                if (!maps.empty()) offload([&]{assets::attach_material_maps(*character,maps);return true;});
                if (!character->skin) throw std::invalid_argument("Skinned character needs an S3SKTR04 bundle");
                for (const auto& m : character->materials)
                    if (m.name.starts_with("Retail_Skate")) throw std::invalid_argument("Skinned character contains board geometry");
                board_vertex_count = skater->vertices.size();
                if (options.live_character) live_board = *skater; // the board alone, with its textures (replace_character)
                merge_character(*skater, *character);
                std::cout << "SKINNED_CHARACTER vertices=" << character->vertices.size() << " triangles=" << character->indices.size() / 3
                          << " joints=" << character->skin->joint_names.size() << '\n';
            }
            if (!options.extra_actor_models.empty() || !options.crowd_actors.empty()) {
                if (!character) throw std::invalid_argument("Living world actors need the skinned character");
                // Same merge as the character: each bundle's materials and textures once, each instance's
                // vertices and indices after it. The uploaded copy starts collapsed (hidden) because the
                // static actor range is drawn whenever the stream is not used.
                std::vector<DebugViewerOptions::CrowdActor> wanted; // the actors' models in their one look (0), then the crowd's
                for (const auto& path : options.extra_actor_models) wanted.push_back({path, 0});
                wanted.insert(wanted.end(), options.crowd_actors.begin(), options.crowd_actors.end());
                std::map<std::pair<std::string, int>, std::shared_ptr<assets::SkaterModel>> loaded;
                struct Read { std::shared_ptr<assets::SkaterModel> model; std::uint32_t material_first = 0, texture_first = 0; };
                std::unordered_map<std::string, Read> first_looks; // a model's first bundle: another look of it takes its textures
                std::unordered_map<const assets::SkaterModel*, std::uint32_t> slots;
                std::size_t vertices = 0;
                // Every distinct bundle read in one offload, in parallel (one loading-screen wait instead of one per bundle), with
                // ==== world streaming ==== its textures matched to the game's originals (pros, AI skaters, pedestrians, vehicles).
                std::vector<std::filesystem::path> unique_paths;
                for (const auto& [path, colours] : wanted)
                    if (std::none_of(unique_paths.begin(), unique_paths.end(), [&](const auto& p) { return p.generic_string() == path.generic_string(); }))
                        unique_paths.push_back(path);
                auto read_bundles = offload([&] {
                    std::vector<std::optional<assets::SkaterModel>> out(unique_paths.size());
                    std::vector<std::string> errors(unique_paths.size()), reports(unique_paths.size());
                    const bool originals = options.world_textures && !model_textures_rgba();
                    const auto archives = originals ? character_archives(options.game_big_dir) : std::vector<const assets::BigArchive*>{};
                    std::vector<std::size_t> order(unique_paths.size());
                    std::iota(order.begin(), order.end(), std::size_t{0});
                    std::for_each(std::execution::par, order.begin(), order.end(), [&](std::size_t i) {
                        try {
                            auto m = assets::load_skater_model(unique_paths[i]);
                            // A skater built from the game's files at run time (marquee_skater.hpp: an AI skater, a called pro) has
                            // its own maps as the player's has: <name>.materials.s3matx (the HOST maps, empty) then
                            // <name>.native.s3matx (each part's native bank); its board <name>.board.s3skater takes the same pair.
                            // The player character's maps (the default skater's slots) never land on such a bundle.
                            const auto built = built_skater_base(unique_paths[i]);
                            const std::filesystem::path built_material = built.string() + ".materials.s3matx", built_native = built.string() + ".native.s3matx";
                            const bool has_own = skate3::io::exists(built_native);
                            std::vector<assets::MaterialMap> own_maps;
                            if (has_own) {
                                if (skate3::io::exists(built_material)) own_maps = assets::load_material_maps(built_material);
                                auto native = assets::load_material_maps(built_native);
                                own_maps.insert(own_maps.end(), std::make_move_iterator(native.begin()), std::make_move_iterator(native.end()));
                                // the skater's file carries its board's maps too: each bundle keeps (and matches) only its own materials'
                                std::erase_if(own_maps, [&](const assets::MaterialMap& map) {
                                    return std::none_of(m.materials.begin(), m.materials.end(), [&](const auto& mat) { return mat.name == map.material; }); });
                            }
                            if (originals) {
                                const auto st = assets::attach_archive_originals(archives, character_name(has_own ? std::filesystem::path(built) += ".s3skater" : unique_paths[i]), &m,
                                                                                 has_own ? &own_maps : nullptr);
                                bool board = false;
                                for (const auto& mat : m.materials) board = board || mat.name.starts_with("Retail_Skate");
                                // an AI skater's stock board: createacharacter's board parts. A skater built from a Create-A-Skater record
                                // (Call Skater's teammate, private/cas/teammates) matches nothing in the character archives: its model
                                // and its own maps take createacharacter's textures, as the player's do.
                                if ((board || (has_own && st.matched == 0)) && st.matched < st.textures)
                                    if (const auto sources = assets::cas_sources()) assets::attach_cas_originals(*sources, &m, has_own ? &own_maps : nullptr);
                                reports[i] = std::to_string(st.matched) + "/" + std::to_string(st.textures);
                            }
                            if (has_own) assets::attach_material_maps(m, own_maps);
                            out[i] = std::move(m);
                        } catch (const std::exception& e) { errors[i] = e.what(); }
                    });
                    if (originals) {
                        std::cout << "CHARACTER_TEXTURES actors (marquee / livingworld originals, matched / textures):";
                        for (std::size_t i = 0; i < unique_paths.size(); ++i) std::cout << ' ' << unique_paths[i].filename().string() << ' ' << reports[i];
                        std::cout << '\n';
                    }
                    for (std::size_t i = 0; i < unique_paths.size(); ++i)
                        if (!errors[i].empty()) throw std::runtime_error(unique_paths[i].string() + ": " + errors[i]);
                    return out;
                });
                for (const auto& [path, colours] : wanted) {
                    auto& shared = loaded[{path.generic_string(), colours}];
                    if (!shared) {
                        const auto at = static_cast<std::size_t>(std::find_if(unique_paths.begin(), unique_paths.end(), [&](const auto& p) {
                            return p.generic_string() == path.generic_string(); }) - unique_paths.begin());
                        auto& first = first_looks[path.generic_string()];
                        const bool again = first.model != nullptr;
                        auto model = again ? *first.model : std::move(*read_bundles.at(at));
                        // Skinned (pedestrians, vehicles, AI skaters) or rigid (an AI skater's board: one pose per body).
                        if (!model.skin && model.rigid_bodies.size() != model.vertices.size())
                            throw std::invalid_argument("Living world actor needs a skinned or rigid bundle: " + path.string());
                        // The bundle's own material maps (tools/livingworld converters write <name>.s3matx beside
                        // <name>[.lod2].s3skater), else the character's.
                        auto own = path;
                        own.replace_extension(".s3matx");
                        if (!skate3::io::exists(own) && own.stem().extension() == ".lod2") own = own.parent_path() / (own.stem().stem().string() + ".s3matx");
                        // A skater built at run time got its own maps in the read above (with their originals).
                        if (again || skate3::io::exists(built_skater_base(path).string() + ".native.s3matx")) {}
                        else if (skate3::io::exists(own)) assets::attach_material_maps(model, assets::load_material_maps(own));
                        else if (!maps.empty()) assets::attach_material_maps(model, maps);
                        const auto material_base = static_cast<std::uint32_t>(skater->materials.size());
                        const auto texture_base = again ? first.texture_first : static_cast<std::uint32_t>(skater->textures.size());
                        // A look slot per bundle; the pedestrian body (pedestrian_high_stamp -> livingworld_stamp) and the
                        // vehicle body (vehicle_chassis -> vehicle) carry the colourise mask (tools/livingworld material names:
                        // '<slot>:<type>' for pedestrians, '<type>' for vehicles).
                        ExtraBundleSource source; // swap_with_extra_actors: as read, before the merge below renumbers it
                        if (options.live_character && options.swap_with_extra_actors) { source.materials = model.materials; source.textures = model.textures; }
                        ActorBundleMaterials bundle{material_base, 0, {}};
                        if (actor_looks.size() < render::max_actor_looks) {
                            actor_looks.push_back({1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 0.f});
                            bundle.slot = static_cast<std::uint32_t>(actor_looks.size());
                        }
                        for (auto m : model.materials) {
                            bundle.colorize.push_back(m.name.ends_with(":pedestrian_high_stamp") || m.name == "vehicle_chassis" || m.name.ends_with(":vehicle_chassis"));
                            if (m.albedo) m.albedo += texture_base;
                            if (m.normal) m.normal += texture_base;
                            if (m.specular) m.specular += texture_base;
                            if (m.params) m.params += texture_base;
                            if (m.native_params) m.native_params += texture_base;
                            skater->materials.push_back(m);
                        }
                        skater->textures.insert(skater->textures.end(), std::make_move_iterator(model.textures.begin()), std::make_move_iterator(model.textures.end()));
                        model.textures.clear();
                        for (auto& v : model.vertices) v.material += material_base - first.material_first;
                        shared = std::make_shared<assets::SkaterModel>(std::move(model));
                        if (!again) first = {shared, material_base, texture_base};
                        slots[shared.get()] = bundle.slot;
                        if (options.live_character && options.swap_with_extra_actors) {
                            source.model = shared;
                            source.material_first = material_base;
                            source.gpu = bundle;
                            extra_bundle_sources.push_back(std::move(source));
                        }
                        actor_bundle_materials.push_back(std::move(bundle));
                    }
                    const auto vertex_base = static_cast<std::uint32_t>(skater->vertices.size());
                    for (auto v : shared->vertices) { v.position[0] = 0.f; v.position[1] = -1.0e4f; v.position[2] = 0.f; skater->vertices.push_back(v); }
                    for (const auto i : shared->indices) skater->indices.push_back(vertex_base + i);
                    extra_actors.push_back({shared, {}, {}, true, slots[shared.get()], vertex_base});
                    vertices += shared->vertices.size();
                }
                std::cout << "LIVING_WORLD_ACTORS instances=" << extra_actors.size() << " bundles=" << loaded.size() << " vertices=" << vertices << '\n';
            }
        }
        if (options.skater_model) {
            if (!skate) throw std::runtime_error("skater model requires a .skate visual map");
            skater = assets::load_skater_model(*options.skater_model);
            has_skater = true;
            has_board = std::any_of(skater->materials.begin(), skater->materials.end(), [](const auto& material) {
                return material.name.starts_with("Retail_Skate");
            });
        }
        // The district collision tree is immutable during gameplay. Keep one
        // original tree across CAS visits instead of rebuilding >1M triangles.
        static std::shared_ptr<CollisionWorld> retained_district_collision;
        static std::string retained_collision_identity; // ==== world streaming ==== the stream archive's or the package's (path, size, time)
        static bool retained_collision_surfaceless=false;
        const bool district=!options.placeholder_world&&!district_cache_identity.empty();
        const bool reuse_collision=district&&retained_district_collision&&retained_collision_identity==district_cache_identity&&retained_collision_surfaceless==options.include_surfaceless;
        // ==== performance ==== (research/PERFORMANCE.md) the collision chain (tree, collision render mesh, fingerprint) builds on a
        // worker while the visual chain below (park palette, world materials, visual map: none of them read it) runs; joined before
        // the renderer step. Same steps, same inputs, as when each was its own offload.
        struct CollisionChain { std::shared_ptr<CollisionWorld> world; CollisionMeshData mesh; std::uint64_t fingerprint{}; double world_ms{}, mesh_ms{}, fingerprint_ms{}; };
        auto collision_chain = std::async(std::launch::async, [&, reuse_collision, dynamic = std::move(load_dynamic_triangles)]() mutable {
            CollisionChain c;
            auto t = std::chrono::steady_clock::now();
            const auto lap = [&t] { const auto n = std::chrono::steady_clock::now(); const double ms = std::chrono::duration<double, std::milli>(n - t).count(); t = n; return ms; };
            if (reuse_collision) { c.world = retained_district_collision; asset = {}; }
            else c.world = std::make_shared<CollisionWorld>(std::move(asset));
            c.world_ms = lap();
            c.world->set_dynamic(std::move(dynamic)); // ==== object dropper ==== also clears a cached world's previous props
            c.mesh = build_collision_mesh(c.world->asset().triangles);
            c.mesh_ms = lap();
            c.fingerprint = collision_fingerprint(c.world->asset().triangles);
            c.fingerprint_ms = lap();
            return c;
        });
        if(!options.placeholder_world && !options.game_big_dir && !skate3::game_files::big_dir().empty())options.game_big_dir=skate3::game_files::big_dir(); // ==== dev setup ====
        if(!options.placeholder_world && !options.game_big_dir && skate3::io::is_regular_file("private/game-data/big/db.big"))options.game_big_dir="private/game-data/big";
        if(!options.placeholder_world && !options.game_big_dir && skate3::io::is_regular_file("../skate 3 data/game/data/big/db.big")) options.game_big_dir="../skate 3 data/game/data/big";
        if (skate && !options.park_palette.empty()) { // ==== skate.Park ==== the editor's models: materials + textures before the native step
            const auto palette_start = std::chrono::steady_clock::now();
            std::vector<std::optional<assets::SkateMap>> loaded(options.park_palette.size());
            std::vector<std::string> failures(options.park_palette.size());
            std::vector<std::size_t> order(options.park_palette.size());
            std::iota(order.begin(), order.end(), std::size_t{0});
            offload([&] {
                std::for_each(std::execution::par, order.begin(), order.end(), [&](std::size_t i) {
                    try { loaded[i] = load_park_object_model(options, options.park_palette[i].path, options.park_palette[i].arena, true); }
                    catch (const std::exception& e) { failures[i] = e.what(); }
                });
                return true;
            });
            std::size_t from_game = 0; // loaded through the game data (the rest: the converted .skate HOST fallback)
            for (std::size_t i = 0; i < loaded.size(); ++i)
                from_game += loaded[i] && options.park_models && options.park_models->has_model(options.park_palette[i].arena);
            for (std::size_t i = 0; i < failures.size(); ++i)
                if (!failures[i].empty()) std::cout << "PARK palette model 0x" << std::hex << options.park_palette[i].arena << std::dec << " unreadable: " << failures[i] << '\n';
            std::unordered_map<std::uint64_t, std::uint32_t> by_content; // texture content -> one-based map texture id (shared copies)
            const auto content = [](const assets::SkateTexture& t) { // 8 bytes at a time (identity of the pixels, not a TU3 value)
                // ==== world streaming ==== a texture kept as the game's original is identified by its stored data and format
                const auto& bytes = t.original ? t.original->data : t.rgba;
                std::uint64_t h = 0xCBF29CE484222325ull ^ (std::uint64_t(t.width) << 32 | t.height) ^ (std::uint64_t(bytes.size()) << 7);
                if (t.original) h ^= (std::uint64_t(t.original->format) << 48) ^ (std::uint64_t(t.original->faces) << 40) ^ (std::uint64_t(t.original->levels.size()) << 36);
                std::size_t k = 0;
                for (; k + 8 <= bytes.size(); k += 8) { std::uint64_t w; std::memcpy(&w, bytes.data() + k, 8); h = (h ^ w) * 0x100000001B3ull; h ^= h >> 29; }
                for (; k < bytes.size(); ++k) h = (h ^ bytes[k]) * 0x100000001B3ull;
                return h;
            };
            std::size_t shared = 0;
            for (std::size_t i = 0; i < loaded.size(); ++i) {
                if (!loaded[i] || park_material_bases.count(options.park_palette[i].arena)) continue;
                auto& model = *loaded[i];
                std::vector<std::uint32_t> remap(model.textures.size() + 1, 0);
                for (std::size_t t = 0; t < model.textures.size(); ++t) {
                    const auto key = content(model.textures[t]);
                    if (const auto found = by_content.find(key); found != by_content.end()) { remap[t + 1] = found->second; ++shared; continue; }
                    skate->textures.push_back(std::move(model.textures[t]));
                    remap[t + 1] = static_cast<std::uint32_t>(skate->textures.size());
                    by_content.emplace(key, remap[t + 1]);
                }
                park_material_bases[options.park_palette[i].arena] = static_cast<std::uint32_t>(skate->materials.size());
                for (auto material : model.materials) {
                    for (auto& t : material.textures) if (t && t < remap.size()) t = remap[t];
                    if (material.retail) for (auto& b : material.retail->bindings) if (b.texture && b.texture < remap.size()) b.texture = remap[b.texture];
                    material.park_tint = std::array<float, 3>{-1.f, -1.f, -1.f}; // the sentinel: the piece's tint comes from the vertex
                    skate->materials.push_back(std::move(material));
                }
                model.textures.clear();
                park_models.emplace(options.park_palette[i].arena, std::move(model));
            }
            if (options.park_models) options.park_models->clear_texture_cache(); // the palette holds its copies
            std::cout << "PARK palette " << park_models.size() << " models registered with the visual map (" << from_game << " read from the game data, "
                      << shared << " textures shared) in "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - palette_start).count() << " ms\n";
        }
        if (skate && !options.mission_hulls.empty() && !options.mission_hull_archives.empty()) { // ==== career story ==== challenge hulls
            const auto hulls_start = std::chrono::steady_clock::now();
            struct LoadedHull { std::optional<assets::District> district; std::vector<Triangle> collision; };
            std::vector<LoadedHull> loaded(options.mission_hulls.size());
            std::vector<std::size_t> order(options.mission_hulls.size());
            std::iota(order.begin(), order.end(), std::size_t{0});
            offload([&] {
                std::for_each(std::execution::par, order.begin(), order.end(), [&](std::size_t i) {
                    for (const auto& archive_path : options.mission_hull_archives) {
                        try {
                            assets::WorldArchive archive(assets::WorldStreamLocation{archive_path, "data/content/missions/" + options.mission_hulls[i]});
                            assets::DistrictLoadOptions load;
                            load.workers = 1;
                            auto hull_read = assets::load_district(archive, load);
                            if (hull_read.map.geometry.vertices.empty()) return; // a Sim-only group (triggers, locators): nothing to draw
                            for (const auto& extension : hull_read.map.extensions)
                                if (std::string_view(extension.tag.data(), 4) == "RWCM")
                                    try { loaded[i].collision = decode_rwcmset(extension.payload).triangles; } catch (const std::exception&) {} // (no clustered mesh)
                            loaded[i].district = std::move(hull_read);
                            return;
                        } catch (const std::exception&) {} // not in this archive
                    }
                });
                return true;
            });
            std::size_t vertices = 0, triangles = 0, rails = 0;
            for (std::size_t i = 0; i < loaded.size(); ++i) {
                if (!loaded[i].district || mission_hulls.count(options.mission_hulls[i])) continue;
                auto& hull_data = *loaded[i].district;
                DebugViewer::MissionHull hull;
                hull.group = options.mission_hulls[i];
                hull.material_base = static_cast<std::uint32_t>(skate->materials.size());
                assets::SkateMap shell; // the materials and textures only: the geometry is drawn through the dynamic props while its challenge runs
                shell.textures = std::move(hull_data.map.textures);
                shell.materials = std::move(hull_data.map.materials);
                assets::merge_skate_object(*skate, shell, {0.f, 0.f, 0.f}, 0.f, hull.group);
                hull.vertices = std::move(hull_data.map.geometry.vertices);
                hull.indices = std::move(hull_data.map.geometry.indices);
                hull.rails = std::move(hull_data.map.rails);
                hull.collision = std::move(loaded[i].collision);
                vertices += hull.vertices.size(); triangles += hull.collision.size(); rails += hull.rails.size();
                mission_hulls.emplace(hull.group, std::move(hull));
            }
            std::cout << "MISSION_HULLS " << mission_hulls.size() << " of " << options.mission_hulls.size() << " challenge groups hold geometry: " << vertices << " vertices, "
                      << triangles << " collision triangles, " << rails << " rails, in "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - hulls_start).count() << " ms\n";
        }
        #if SKATE3_HAS_NATIVE_WORLD
        if(skate && options.game_big_dir && options.native_world){
            try{world_lighting=offload([&]{return load_retail_world_materials(*skate,*options.game_big_dir,options.shadow_location,native_sky?&*native_sky:nullptr,options.retail_water);});}
            catch(const std::exception& e){std::cout<<"NATIVE_WORLD unavailable: "<<e.what()<<'\n';}
        }
        #endif
        for (auto& merge : deferred_object_renders) merge(); // ==== object dropper ==== after the native world frames (see above)
        deferred_object_renders.clear();
        if (skate) for (const auto& object : options.dropper_palette) { // the live dropper's materials / textures (no geometry)
            if (!object || dropper_material_bases.count(object->name)) continue;
            assets::SkateMap shell; shell.textures = object->render.textures; shell.materials = object->render.materials;
            dropper_material_bases[object->name] = static_cast<std::uint32_t>(skate->materials.size());
            assets::merge_skate_object(*skate, shell, {0.f, 0.f, 0.f}, 0.f, object->name);
        }
        if (!options.dropper_palette.empty()) std::cout << "DROPPER palette " << dropper_material_bases.size() << " objects registered with the visual map\n";
        // Visual map data is pure CPU too; build it before the renderer exists so the loading screen keeps animating through it.
        std::optional<VisualMapData> prepared_visual;
        assets::SkateMap empty_visual_map;
        if (skate || skater) prepared_visual = offload([&] {
            auto data = build_visual_map(skate ? *skate : empty_visual_map, skater ? &*skater : nullptr);
            if (skate) attach_map_islands(data, *skate);
            if (skate) attach_residency(data);
            if (skater && !extra_actors.empty()) { // ==== culling ==== each living-world instance's index runs (research/RENDER_CULL_LOD.md)
                std::vector<std::uint32_t> first, count;
                for (const auto& actor : extra_actors) { first.push_back(actor.vertex_first); count.push_back(static_cast<std::uint32_t>(actor.model->vertices.size())); }
                attach_actor_instances(data, *skater, first, count);
            } else data.skater_triangle_position = {};
            return data;
        });
        auto collision_done = offload([&] { return collision_chain.get(); }); // ==== performance ==== the collision chain's join
        world = std::move(collision_done.world);
        if (reuse_collision) std::cout << "LOADING reused district collision tree\n";
        else if (district) { retained_district_collision = world; retained_collision_identity = district_cache_identity; retained_collision_surfaceless = options.include_surfaceless; }
        std::cout << "LOADING collision chain world_ms=" << collision_done.world_ms << " mesh_ms=" << collision_done.mesh_ms
                  << " fingerprint_ms=" << collision_done.fingerprint_ms << " (beside the visual chain)\n";
        const CollisionAsset& a = world->asset();
        CollisionMeshData mesh = std::move(collision_done.mesh);
        if (options.before_renderer) { auto handed=options.before_renderer();
            if(handed.window)options.reuse_window=std::move(handed.window);
            if(handed.renderer)options.reuse_renderer=std::move(handed.renderer);
        }
        bounds = mesh.bounds;
        const auto fingerprint=collision_done.fingerprint;
        std::cout << "VIEWER [DIAGNOSTIC] map=" << a.name << " triangles=" << a.triangles.size()
                  << " meshes=" << a.mesh_names.size() << " decoded_fnv64=" << std::hex << fingerprint
                  << std::dec << " spawn=" << a.spawn.x << ',' << a.spawn.y << ',' << a.spawn.z << " heading=" << a.heading
                  << '\n';

        std::vector<LineVertex> lines;
        append_axes(lines, {0.f, 0.f, 0.f}, 50.f);
        append_spawn_marker(lines, a.spawn, a.heading, 2.5f);
        append_bounds(lines, mesh.bounds);

        if (options.reuse_window) { window = std::static_pointer_cast<Win32Window>(options.reuse_window); window->set_title(widen(options.title)); }
        else window = std::make_shared<Win32Window>(widen(options.title), options.width, options.height, !options.hidden, reinterpret_cast<void*>(options.embed_parent_window));
        if(options.embed_parent_window){
            const auto parent=reinterpret_cast<HWND>(options.embed_parent_window);
            const auto child=static_cast<HWND>(window->native().hwnd);
            const auto style=GetWindowLongPtrW(child,GWL_STYLE);
            if(!IsWindow(parent)||!IsWindow(child)||GetParent(child)!=parent||GetAncestor(child,GA_ROOT)!=parent||!(style&WS_CHILD))
                throw std::runtime_error("Reused viewer window is not embedded in the requested parent");
        }
        if(options.reuse_renderer){renderer=std::static_pointer_cast<VulkanRenderer>(options.reuse_renderer);std::cout<<"LOADING renderer retained\n";}
        else renderer = std::make_shared<VulkanRenderer>(window->native(), window->width(), window->height(),
                                                    VulkanRenderer::Options{options.validation, options.vsync, options.resolution,
                                                                            options.msaa_samples, options.upscale, options.prepare_map_pipelines});
        assets::set_apt_screen(renderer->render_extent()); // widescreen: the UI the host builds lays out on this image
        renderer->upload_collision(mesh.vertices,options.loading_tick);
        renderer->upload_lines(lines);
        offload([&]{mesh={};return true;});
        if (options.game_big_dir) {
            try {
                retail_shadows = offload([&]{return load_retail_shadow_data(*options.game_big_dir, options.shadow_location,
                                                                            skate ? std::string_view(skate->name) : std::string_view{});});
                renderer->set_board_occlusion_texture(*retail_shadows->board_occlusion);
                if (retail_shadows->vignette_gradient) renderer->set_vignette_texture(*retail_shadows->vignette_gradient); // ==== Party Play ==== the fisheye pass
                const auto& c = retail_shadows->cascades;
                std::cout << "RETAIL_SHADOWS cascade_shadowmap half_extents=" << c.half_extent[0] << ',' << c.half_extent[1] << ','
                          << c.half_extent[2] << " margin=" << c.depth_margin << " sigma=" << c.blur_sigma_5 << ',' << c.blur_sigma_3
                          << " sun(" << options.shadow_location << ")=" << retail_shadows->sun.x << ',' << retail_shadows->sun.y << ','
                          << retail_shadows->sun.z << " deck_ao=" << retail_shadows->deck_params[0] << ',' << retail_shadows->deck_params[1]
                          << ',' << retail_shadows->deck_params[2] << " board_occlusion=" << retail_shadows->board_occlusion->width << 'x'
                          << retail_shadows->board_occlusion->height << '\n';
                const auto& k = retail_shadows->park;
                std::cout << "RETAIL_SHADOWS csm_park_edit far half_extents=" << k.half_extent[0] << ',' << k.half_extent[1] << " sigma="
                          << k.blur_sigma_5 << ',' << k.blur_sigma_3 << " exp_bias=" << k.exp_bias[0] << ',' << k.exp_bias[1] << ','
                          << k.exp_bias[2] << " world=" << (retail_shadows->park_world.empty() ? "(none: S+0 != 1 values)" : retail_shadows->park_world)
                          << " heights=" << k.near_height << ',' << k.min_far_height << " dynamic=" << k.dynamic_colour[0] << ','
                          << k.dynamic_colour[1] << ',' << k.dynamic_colour[2] << " exponential=" << k.exponential_colour[0] << ','
                          << k.exponential_colour[1] << ',' << k.exponential_colour[2] << '\n';
            } catch (const std::exception& e) {
                std::cout << "RETAIL_SHADOWS off: " << e.what() << '\n';
            }
        } else {
            std::cout << "RETAIL_SHADOWS off: no game data folder (db.big, miscboot.big)\n";
        }
        if (skate || skater) {
            // A retail board can also be inspected over the collision-only map.
            assets::SkateMap empty_map;
            const auto& visual = skate ? *skate : empty_map;
            // Ownership transfers to the upload; copying a district's decoded
            // pixels here otherwise blocks presentation while duplicating >1 GB.
            std::vector<assets::SkateTexture> textures;
            if(options.live_character&&live_board&&skate)live_map=*skate; // the set as loaded (replace_character rebuilds this upload)
            world_texture_ids.clear();
            if (skate && world_textures) // map texture ids are one-based in upload order: the map's own textures come first
                for (std::size_t i = 0; i < skate->textures.size(); ++i)
                    if (world_textures->known(skate->textures[i].name)) world_texture_ids.emplace(skate->textures[i].name, static_cast<std::uint32_t>(i + 1));
            const std::array<float, 3> map_spawn = skate ? skate->spawn : std::array<float, 3>{};
            if(skate)textures=std::move(skate->textures);
            if(skater)textures.insert(textures.end(),std::make_move_iterator(skater->textures.begin()),std::make_move_iterator(skater->textures.end()));
            auto visual_data=std::move(*prepared_visual);
            keep_foliage_cutoffs(visual_data,visual);
            // Living world bundles: their GPU materials follow the map's (build_visual_map: map count + skater index + 1).
            for (const auto& bundle : actor_bundle_materials)
                for (std::size_t k = 0; k < bundle.colorize.size(); ++k) {
                    auto& m = visual_data.materials[visual.materials.size() + bundle.first + k + 1];
                    m.flags |= bundle.slot << render::visual_material_flags::actor_slot_shift;
                    if (bundle.slot && bundle.colorize[k]) m.flags |= render::visual_material_flags::colorize;
                }
            actor_bundle_materials.clear();
            const VisualMapStats s = renderer->upload_visual_map(visual_data, textures, options.loading_tick);
            if (world_textures && !world_texture_ids.empty()) { // TU3 sub_828A3708: the world load waits for the focus's cells
                const auto began = std::chrono::steady_clock::now();
                const auto at = options.stream_focus ? *options.stream_focus : options.camera ? std::array<float, 3>{(*options.camera)[0], (*options.camera)[1], (*options.camera)[2]} : map_spawn;
                world_textures->set_focus(at[0], at[2]);
                const auto changes = world_textures->load_focus_blocking(std::chrono::milliseconds(5000));
                for (const auto& c : changes)
                    if (const auto it = world_texture_ids.find(c.key); it != world_texture_ids.end()) renderer->stream_map_texture(it->second, c.high);
                renderer->flush_streamed_textures();
                stream_last_focus = std::array<float, 2>{at[0], at[2]};
                const auto st = world_textures->stats();
                const auto rs = renderer->streamed_texture_stats();
                std::cout << "STREAM_TEX initial focus " << at[0] << ',' << at[2] << " cell " << st.focus_cell << " cells " << st.loaded_cells << " textures "
                          << rs.streamed << " streamed_mb " << (rs.streamed_bytes >> 20) << " map_texture_mb " << (rs.map_texture_bytes >> 20) << " ms "
                          << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() << '\n';
            }
            if (options.articulated_board_model) {
                rigid_board = *skater;
                if (character) {
                    rigid_board->vertices.resize(board_vertex_count);
                    for (auto& v : character->vertices) v.material += static_cast<std::uint32_t>(visual.materials.size());
                }
                std::vector<const assets::SkaterModel*> offset_bundles; // living world bundles are shared by their instances
                for (auto& actor : extra_actors) {
                    if (std::find(offset_bundles.begin(), offset_bundles.end(), actor.model.get()) != offset_bundles.end()) continue;
                    offset_bundles.push_back(actor.model.get());
                    for (auto& v : actor.model->vertices) v.material += static_cast<std::uint32_t>(visual.materials.size());
                }
                // GPU material ids share the visual map's namespace.
                for (auto& v : rigid_board->vertices) v.material += static_cast<std::uint32_t>(visual.materials.size());
                rigid_board->textures.clear();
                std::cout << "RETAIL_BOARD vertices=" << rigid_board->vertices.size()
                          << " triangles=" << rigid_board->indices.size() / 3 << " articulated_bodies=7\n";
            }
            std::cout << "VISUAL_MAP textures=" << s.textures << " materials=" << s.materials
                      << " opaque_triangles=" << s.opaque_triangles << " blend_triangles=" << s.blend_triangles
                      << " environment_cubes=" << s.environment_cubes
                      << " texture_gpu_mb=" << s.texture_bytes / (1024 * 1024) << '\n';
            if (options.skater_model)
                std::cout << "SKATER_MODEL " << options.skater_model->string() << " body_id=" << options.skater_body_id
                          << " scale=" << options.skater_scale << " vertices=" << skater->vertices.size()
                          << " triangles=" << skater->indices.size() / 3 << " static_pose=1\n";
            offload([&]{
                // Free large CPU upload buffers away from the presentation thread too.
                textures.clear();visual_data={};skate.reset();skater.reset();return true;
            });
        }
        std::cout << "device=" << renderer->device_name() << " msaa=" << renderer->msaa_samples() << "x load_ms="
                  << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()
                  << '\n';
        { // ==== world streaming ==== process memory after the load (native district vs package comparisons)
            PROCESS_MEMORY_COUNTERS_EX pm{};
            pm.cb = sizeof(pm);
            if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof(pm)))
                std::cout << "LOAD_MEMORY private_mb=" << (pm.PrivateUsage >> 20) << " working_set_mb=" << (pm.WorkingSetSize >> 20)
                          << " peak_working_set_mb=" << (pm.PeakWorkingSetSize >> 20) << '\n';
        }
        if (options.print_controls && options.debug_controls) print_controls();
        if(options.loading_tick)options.loading_tick();

        if (options.camera) {
            const auto& c = *options.camera;
            camera.position = {c[0], c[1], c[2]};
            camera.yaw = c[3];
            camera.pitch = c[4];
        } else if (options.overview) view_overview();
        else view_spawn();

        params.colour = options.colour;
        params.wire = options.wire;
        has_map = renderer->has_visual_map();
        params.show_collision = options.map.extension() != ".skate" || !has_map || options.show_collision_with_map;
        params.show_gizmos = options.show_reference_gizmos;
        params.map_view = options.map_view;
        params.exposure = options.exposure;
        params.user_exposure = options.user_exposure > 0.f && std::isfinite(options.user_exposure) ? options.user_exposure : 1.f; // HOST
        if(options.game_big_dir&&has_map){
            const auto db_shared=offload([&]{return assets::shared_attrib_database(*options.game_big_dir/"db.big");});const auto& db=*db_shared;
            // ==== culling ==== the anti-frustum selection radius (rendering/viz_curtains 0x26E595493AC54662, 300 m; the collection the
            // RenderMan ctor binds for AntiFrustumManager::Select_Antifrustums 827FD548; research/RENDER_CULL_LOD.md 1.5)
            if(options.anti_frustums)if(const auto* curtains=db.find_collection("rendering","viz_curtains"))
                if(const auto f=db.resolve_field(*curtains,0x26E595493AC54662ull);f&&f->value&&f->value->raw.size()==4){
                    params.curtain_radius=f->value->as_float();std::cout<<"MAP_CURTAINS radius "<<params.curtain_radius<<" m (rendering/viz_curtains)\n";}
            const auto* location=db.find_collection("render_locations",options.shadow_location);
            const auto selected=[&](std::string_view group,std::uint64_t field,std::string_view fallback){
                if(location)if(const auto ref=db.resolve_field(*location,field);ref&&ref->value&&ref->value->raw.size()>=8){
                    std::uint64_t key=0;for(unsigned i=0;i<8;++i)key=(key<<8)|ref->value->raw[i];
                    if(const auto* value=db.find_collection(assets::attrib_hash64(group),key))return value;
                }
                return db.find_collection(group,fallback);
            };
            const auto* c=selected("rendering",0xC345507C4B9B6F62ull,"auto_exposure");
            if(c){const auto f=db.resolve_field(*c,0xA3BC00DBC916B065ull);if(f&&f->value)if(options.reference_world_exposure)params.world_exposure=f->value->as_float();}
            if(c&&options.reference_world_exposure&&options.auto_world_exposure){ // ==== auto exposure ==== the retail tuning drives the world exposure
                const auto read=[&](std::string_view n,float& out){if(const auto f=db.resolve_field(*c,n);f&&f->value&&f->value->raw.size()==4)out=f->value->as_float();};
                read("auto_exposure_min",auto_exposure.min);read("auto_exposure_max",auto_exposure.max);
                read("auto_exposure_target_luminance",auto_exposure.target);read("auto_exposure_damping",auto_exposure.damping);
                auto_exposure.enabled=auto_exposure.min>0.f&&auto_exposure.max>=auto_exposure.min&&auto_exposure.target>0.f;
                if(auto_exposure.enabled){params.world_exposure=std::clamp(1.f,auto_exposure.min,auto_exposure.max);auto_exposure.goal=params.world_exposure;}
                std::cout<<"AUTO_EXPOSURE "<<(auto_exposure.enabled?"on":"off")<<": min "<<auto_exposure.min<<" max "<<auto_exposure.max<<" target "<<auto_exposure.target
                         <<" damping "<<auto_exposure.damping<<" [retail tuning; HOST metering]\n";
            }
            const auto* bloom=selected("post_fx",0xFCA631C5B7DE4BE2ull,"bloom");
            if(bloom){const auto value=[&](std::uint64_t key){const auto f=db.resolve_field(*bloom,key);if(!f||!f->value)throw std::runtime_error("missing bloom field");return f->value->as_float();};
                params.bloom={options.bloom,true,false,value(0x1C226B5FDD1A430Dull),value(0x9EF7C9EADE67E97Cull),value(0xF3DCD6B381BCE484ull),value(0x88EBAC70289B826Dull)};
            }
            load_park_postfx(db,bloom);
            // ==== Party Play ==== the fisheye pass's f_Fisheye_Warp: postfx/main's three floats PostFX::SetParameters loads into PostFX+0x440
            // every frame (fields ..5E35E90C, ..09FC3D00, ..5DF6C989; research/PARTY_PLAY.md section 13). INFERRED that +0x440 is the
            // shader's c1 (the name hash of the effect's parameter table was not resolved); z = 1 puts the vignette's black edge at
            // r = 0.94 of the screen height, where the retail capture has it.
            if(const auto* postfx_main=db.find_collection("postfx","main"))try{
                const auto number=[&](std::uint64_t key){const auto f=db.resolve_field(*postfx_main,key);if(!f||!f->value||f->value->raw.size()!=4)throw std::runtime_error("postfx/main field");return f->value->as_float();};
                lens_warp={number(0x03D419B25E35E90Cull),number(0xC83E225B09FC3D00ull),number(0xD35E9A015DF6C989ull)};
                std::cout<<"LENS fisheye warp ("<<(*lens_warp)[0]<<", "<<(*lens_warp)[1]<<", "<<(*lens_warp)[2]<<") from postfx/main\n";
            }catch(const std::exception& e){std::cout<<"LENS no fisheye warp: "<<e.what()<<'\n';}
            try{if(options.colour_grade){renderer->set_colour_lut_texture(load_retail_colour_lut(*options.game_big_dir,options.shadow_location,options.shipped_cube_candidate));params.bloom.colour_grade=true;}}catch(const std::exception& e){std::cout<<"COLOUR_GRADE off: "<<e.what()<<'\n';}
            std::cout<<"WORLD_EXPOSURE "<<params.world_exposure<<" [fixed authored maximum; reference baseline, not adaptive Xbox verification]\n";
        }
        params.glass_response = options.glass_response;
        params.frustum_cull = options.frustum_cull;
        params.detail_cull = options.detail_cull;
        params.proxy_world = options.proxy_world;
        if (has_map) params.clear_colour = {0.45f, 0.6f, 0.78f}; // flat placeholder, not the original sky
        if(options.placeholder_world){params.show_map=false;params.show_collision=false;params.show_skater=false;params.show_board=false;params.show_gizmos=false;params.clear_colour={0.f,0.f,0.f};}
        last = fps_start = std::chrono::steady_clock::now();
    }

    // Post-effect set 286 (park worlds, FrameParams::park_postfx; research/park_editor/remaining.md 6.2.4): the frame-independent
    // constants of postfx_visualfxPS and postfx_uberPS on TU3's default path (SetParameters 827F3D20 without ICE / NIS: byte +0x370
    // of Presentation+0x7A90 clear; VisualFX_Animation 827F5450's default store at 0x827F6850; SetUberParams 827F2828), RECOVERED:
    // f_MotionBlur_Intensity = postfx/main BF9461E3A8A4C420 (827F40D4); f_maxCoC = (postfx/main `maxCoC` 368B9887963ED632, 0, 0, 0)
    // (PostFX+0x1F8 at 827F418C, copied to +0x200 by 827F2688); the focal constants = 827F1158(-1000, -500, DOF_planes[2],
    // DOF_planes[3]) (827F493C; DOF_planes = postfx/main F53954F62983A1C0): near (1 / (F2 - F1), F2), far (-1 / (F4 - F3), F3), z / w
    // lanes 0 (w NOT FOUND, unread); the six FxMatrix rows = ApplyFX_NEW 827F13D8 of post_fx/colour_matrix's near / far fields
    // (contrast c, midpoint m, saturation s, add b, modulate k: row i = k_i c Sat_i, w = k_i sum_j Sat_ij (b_j + m (1 - c)), Sat with
    // luma 0.3 / 0.6 / 0.1); f_NISLerp_Mult / Add = (-1 / d, 1 / d) / (f / d, -n / d), d = f - n over its distance_near / far
    // (827F4940); f_bloomColor = (1 + the bloom collection's B967801EE8EFFEB8, 0) (827EF1F0; w = 0 with the ICE default block's
    // +0x338 = 0); f_StencilLerpMod.x = 1 (827F3D84); uber: f_Hom_Params (1, 0, 0, 0) and f_Hom_Vig_Params (1, 1, 1, 1) (827F54D0 /
    // 54D8), f_ScanlineOffset 0 (827F3D54), f_bTint (0, 1, 0, 0) (0x10 cleared at 827F4FFC; y = PostFX+0xD66 = 1), f_OverlayAdd 0
    // (827F5490), f_FinalMult (1, 1, 1, 0) (827F3D5C). Missing data keeps the fast uber.
    template <class Db, class Collection>
    void load_park_postfx(const Db& db, const Collection* bloom) {
        auto& pp = params.park_postfx;
        pp = {};
        zombie_colour.reset();
        hom_colour.reset();
        char fast_uber[4]{};
        if (GetEnvironmentVariableA("SKATE3_FAST_UBER", fast_uber, sizeof fast_uber) && fast_uber[0] && fast_uber[0] != '0') { // HOST A / B: set 21 everywhere
            std::cout << "PARK_POSTFX off: SKATE3_FAST_UBER (comparison)\n";
            return;
        }
        const auto* main = db.find_collection("postfx", "main");
        const auto* matrix = db.find_collection("post_fx", "colour_matrix");
        if (!main || !matrix || !bloom) { std::cout << "PARK_POSTFX off: postfx/main, post_fx/colour_matrix or the bloom collection missing\n"; return; }
        const auto read = [&](const auto* c, std::uint64_t key, std::size_t n) {
            std::array<float, 4> out{};
            const auto f = db.resolve_field(*c, key);
            if (!f || !f->value || f->value->raw.size() < 4 * n) throw std::runtime_error("missing post-fx field");
            const auto& raw = f->value->raw;
            for (std::size_t i = 0; i < n; ++i)
                out[i] = std::bit_cast<float>(std::uint32_t(raw[4 * i]) << 24 | std::uint32_t(raw[4 * i + 1]) << 16 |
                                              std::uint32_t(raw[4 * i + 2]) << 8 | std::uint32_t(raw[4 * i + 3]));
            return out;
        };
        try {
            auto& v = pp.visualfx;
            const auto bc = read(bloom, 0xB967801EE8EFFEB8ull, 3);
            v[0] = {1.f + bc[0], 1.f + bc[1], 1.f + bc[2], 0.f};
            const auto planes = read(main, 0xF53954F62983A1C0ull, 4);
            const float f1 = -1000.f, f2 = -500.f, f3 = planes[2], f4 = planes[3];
            v[1] = {1.f / (f2 - f1), f2, 0.f, 0.f};
            v[2] = {-1.f / (f4 - f3), f3, 0.f, 0.f};
            v[5] = {read(main, 0xBF9461E3A8A4C420ull, 1)[0], 0.f, 0.f, 0.f};
            colour_defaults[0] = {read(matrix, 0x297A6D21445AE451ull, 1)[0], read(matrix, 0xF50A2257B30758CAull, 1)[0], read(matrix, 0xEB1A6826B18E44A3ull, 1)[0],
                                  read(matrix, 0x04394C39632A1F2Dull, 3), read(matrix, 0x5F75DF46F653CE96ull, 3)};
            colour_defaults[1] = {read(matrix, 0xF7B10B6E4ABB612Cull, 1)[0], read(matrix, 0xAB5872D5385F99B2ull, 1)[0], read(matrix, 0xAB72F15930ED87F1ull, 1)[0],
                                  read(matrix, 0x81713A2D07544613ull, 3), read(matrix, 0x671BA9AB8E163C3Bull, 3)};
            // ==== cheat codes ==== the same ten fields of colour_matrix_zombiemode (child of colour_matrix: resolve_field gives the
            // inherited midpoints). Retail: multiply (2, 1.4, 1), saturation 0.5, contrast 1.3 near / 1.5 far, far add -0.4.
            if (const auto* zombie = db.find_collection("post_fx", "colour_matrix_zombiemode")) try {
                zombie_colour = std::array<ColourInputs, 2>{{
                    {read(zombie, 0x297A6D21445AE451ull, 1)[0], read(zombie, 0xF50A2257B30758CAull, 1)[0], read(zombie, 0xEB1A6826B18E44A3ull, 1)[0],
                     read(zombie, 0x04394C39632A1F2Dull, 3), read(zombie, 0x5F75DF46F653CE96ull, 3)},
                    {read(zombie, 0xF7B10B6E4ABB612Cull, 1)[0], read(zombie, 0xAB5872D5385F99B2ull, 1)[0], read(zombie, 0xAB72F15930ED87F1ull, 1)[0],
                     read(zombie, 0x81713A2D07544613ull, 3), read(zombie, 0x671BA9AB8E163C3Bull, 3)}}};
            } catch (const std::exception&) { zombie_colour.reset(); }
            // ==== Hall of Meat ==== (VisualFX_Animation 0x827F5450, RECOVERED: research/HOM_BAIL_VISUALS.md). Retail: multiply
            // (1, 1, 1.2), contrast 1, no add. The saturation is not the collection's 0.5 but the slow motion's, which only ever moves
            // off 1 in Air.MegaParkAirBugFix's game-time slow motion; that ends as the bail's camera begins, so it stays 1.
            const auto* hom = db.find_collection("post_fx", "colour_matrix_hall_of_meat");
            if (const auto* slomo = db.find_collection("post_fx", "hom_slomo_effect"); hom && slomo) try {
                hom_colour = std::array<ColourInputs, 2>{{
                    {read(hom, 0x297A6D21445AE451ull, 1)[0], read(hom, 0xF50A2257B30758CAull, 1)[0], 1.f,
                     read(hom, 0x04394C39632A1F2Dull, 3), read(hom, 0x5F75DF46F653CE96ull, 3)},
                    {read(hom, 0xF7B10B6E4ABB612Cull, 1)[0], read(hom, 0xAB5872D5385F99B2ull, 1)[0], 1.f,
                     read(hom, 0x81713A2D07544613ull, 3), read(hom, 0x671BA9AB8E163C3Bull, 3)}}};
                hom_uber[0] = {1.f, read(slomo, 0xC32276E6BCA1684Cull, 1)[0], read(slomo, 0xF5769EB3FD15A4AFull, 1)[0], read(slomo, 0xF89A4B81C61AC6CBull, 1)[0]};
                const auto edge = read(slomo, 0xCACFCE165EDACE5Bull, 3);
                hom_uber[1] = {edge[0], edge[1], edge[2], read(slomo, 0x455DC39701EFE688ull, 1)[0]};
            } catch (const std::exception&) { hom_colour.reset(); }
            apply_fx(colour_defaults[0].c, colour_defaults[0].m, colour_defaults[0].s, colour_defaults[0].b, colour_defaults[0].k, &v[7]);
            std::array<float, 4> far_rows[3];
            apply_fx(colour_defaults[1].c, colour_defaults[1].m, colour_defaults[1].s, colour_defaults[1].b, colour_defaults[1].k, far_rows);
            v[10] = far_rows[0]; v[11] = far_rows[1]; v[12] = far_rows[2];
            const float dn = read(matrix, 0xE6820C3B7F79CC08ull, 1)[0], df = read(matrix, 0x3D5A3F5FC9F0FDA3ull, 1)[0], d = df - dn;
            v[13] = {-1.f / d, 1.f / d, 0.f, 0.f};
            v[14] = {df / d, -dn / d, 0.f, 0.f};
            v[15] = {read(main, 0x368B9887963ED632ull, 1)[0], 0.f, 0.f, 0.f};
            v[16] = {1.f, 0.f, 0.f, 0.f};
            pp.uber = {{{1.f, 0.f, 0.f, 0.f}, {1.f, 1.f, 1.f, 1.f}, {0.f, 0.f, 0.f, 0.f}, {0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}, {1.f, 1.f, 1.f, 0.f}}};
        } catch (const std::exception& e) {
            pp = {};
            std::cout << "PARK_POSTFX off: " << e.what() << '\n';
            return;
        }
        pp.loaded = true;
        const auto& v = pp.visualfx;
        std::cout << "PARK_POSTFX set 286 constants: motion blur intensity " << v[5][0] << ", maxCoC " << v[15][0] << ", focal near ("
                  << v[1][0] << ", " << v[1][1] << ") far (" << v[2][0] << ", " << v[2][1] << "), bloomColor (" << v[0][0] << ", " << v[0][1]
                  << ", " << v[0][2] << ", " << v[0][3] << "), NISLerp (" << v[13][0] << ", " << v[13][1] << ") + (" << v[14][0] << ", "
                  << v[14][1] << "), FxMatrix R_A (" << v[7][0] << ", " << v[7][1] << ", " << v[7][2] << ", " << v[7][3] << ") [retail]\n";
    }

    void handle_viewer_keys() {
        Win32Window& w = *window;
        if (w.key_pressed(VK_F3)) {
            if (options.max_frame_rate > 0.f) {
                frame_cap_on = !frame_cap_on;
                pace_deadline = {};
                std::cout << "FRAME_CAP " << (frame_cap_on ? "on " : "off (uncapped)") << (frame_cap_on ? std::to_string(static_cast<int>(options.max_frame_rate)) + " fps" : "") << '\n';
            } else std::cout << "FRAME_CAP none set (start with --max-frame-rate N)\n";
        }
        if (!options.debug_controls) { // the game: F3 above, F1 (console window) and Alt+Enter (Win32Window) are its only keys
            if (w.key_pressed(VK_F1)) toggle_console_window();
            return;
        }
        if (w.key_pressed(VK_ESCAPE)) w.close();
        if (w.key_pressed(VK_F1)) print_controls();
        for (int k = 0; k < 6; ++k)
            if (w.key_pressed('1' + k)) params.colour = static_cast<ColourMode>(k);
        if (w.key_pressed('Z')) params.wire = static_cast<WireMode>((static_cast<int>(params.wire) + 1) % 3);
        if (w.key_pressed('C')) params.show_collision = !params.show_collision;
        if (w.key_pressed('G')) params.show_gizmos = !params.show_gizmos;
        if (w.key_pressed('J')) options.board_shadow = !options.board_shadow;
        if (w.key_pressed('K')) options.dynamic_shadows = !options.dynamic_shadows;
        if (w.key_pressed('X')) params.gizmos_on_top = !params.gizmos_on_top;
        if (w.key_pressed('R')) low_camera = false, follow_id.reset(), view_spawn();
        if (w.key_pressed('B')) low_camera = false, follow_id.reset(), view_overview();
        if (w.key_pressed('O')) params.filter = FilterKind::none;
        if (w.key_pressed('M')) params.show_map = !params.show_map;
        if (w.key_pressed('V')) params.map_view = static_cast<MapView>((static_cast<int>(params.map_view) + 1) % 5);
        if (w.key_pressed(VK_OEM_4)) params.exposure = std::max(0.25f, params.exposure - 0.25f);
        if (w.key_pressed(VK_OEM_6)) params.exposure = std::min(8.f, params.exposure + 0.25f);
        if (w.key_pressed('F')) {
            low_camera = false;
            if (follow_id) follow_id.reset();
            else if (last_follow_id && body(*last_follow_id)) follow_id = last_follow_id;
            else if (snapshot && !snapshot->bodies.empty()) follow_id = snapshot->bodies.front().stable_id;
            if (follow_id) last_follow_id = follow_id;
        }
        if (w.key_pressed('L')) {
            if (low_camera) {
                low_camera = false;
                follow_id = options.board_body_id;
                last_follow_id = follow_id;
                std::cout << "CAMERA STANDARD FOLLOW\n";
            } else if (follow_id) {
                last_follow_id = follow_id;
                follow_id.reset();
                std::cout << "CAMERA FREE (RMB look, WASD/QE move)\n";
            } else {
                low_camera = true;
                follow_id = options.skater_body_id;
                last_follow_id = follow_id;
                std::cout << "CAMERA LOW (Skate 3 low follow)\n";
            }
        }
        if (w.key_pressed('I') && params.picked_triangle != no_pick) {
            const Triangle& t = world->asset().triangles[params.picked_triangle];
            switch (params.colour) {
            case ColourMode::group: params.filter = FilterKind::group, params.filter_value = t.group; break;
            case ColourMode::mesh: params.filter = FilterKind::mesh, params.filter_value = t.mesh; break;
            default: params.filter = FilterKind::surface, params.filter_value = t.surface; break;
            }
            std::cout << "ISOLATE " << filter_names[static_cast<int>(params.filter)] << '=' << params.filter_value << '\n';
        }
        if (w.key_pressed('P')) pending_screenshot = "viewer-capture-" + std::to_string(screenshot_index++) + ".png";
    }

    // Keep gameplay shadow framing independent of standard/free inspection cameras.
    void update_gameplay_camera(float dt) {
        if (host_gameplay_camera) return; // the host owns the camera (set_gameplay_camera): the built-in approximation below is only the fallback
        const auto* target=body(options.skater_body_id);
        if(!target)return;
        // Retail's Low graph uses close bl_chase shots: 1.8 m at a slow
        // pace, opening toward 2.5 m as speed rises. Camera elevation is
        // about 7 degrees at low speed and 5 degrees at pace.
        // Riding direction comes from the deck, not the skater's
        // sideways stance (or a wheel's spinning local frame).
        const BodyTransform* board = body(options.board_body_id);
        const BodyTransform* reference = board ? board : target;
        const Basis basis = quaternion_to_basis(reference->rotation, snapshot->conventions.quaternion_order);
        Vec3 forward{basis[2].x, 0.f, basis[2].z};
        forward = normalize(forward);
        if (length(forward) < 0.001f) forward = gameplay_camera.forward();
        const Vec3 p{reference->position[0], reference->position[1], reference->position[2]};
        const float pace = std::clamp((follow_speed - 1.5f) / 3.f, 0.f, 1.f);
        const float distance = 1.8f + (2.5f - 1.8f) * pace;
        const float elevation = (7.f - 2.f * pace) * 0.01745329252f;
        // Retail's board reference is offset above the deck; the
        // documented Low standing camera height is about 0.59 m.
        const Vec3 aim = p + Vec3{0.f, 0.37f, 0.f};
        const Vec3 desired = aim - forward * distance + Vec3{0.f, distance * std::tan(elevation), 0.f};
        const bool reset_camera = !low_camera_initialized || (target->flags & body_flags::teleported);
        if (reset_camera) {
            low_camera_position = desired;
            low_camera_initialized = true;
        } else {
            const float blend = 1.f - std::exp(-dt * 8.f);
            low_camera_position = low_camera_position + (desired - low_camera_position) * blend;
        }
        gameplay_camera.position = low_camera_position;
        const Vec3 look = normalize(aim - gameplay_camera.position);
        const float wanted_yaw = std::atan2(look.x, look.z);
        const float wanted_pitch = std::asin(std::clamp(look.y, -1.f, 1.f)) + 4.f * 0.01745329252f;
        if (reset_camera) {
            gameplay_camera.yaw = wanted_yaw;
            gameplay_camera.pitch = wanted_pitch;
        } else {
            const float blend = 1.f - std::exp(-dt * 10.f);
            gameplay_camera.yaw = std::remainder(gameplay_camera.yaw + std::remainder(wanted_yaw - gameplay_camera.yaw, 6.28318531f) * blend,
                                        6.28318531f);
            gameplay_camera.pitch += (wanted_pitch - gameplay_camera.pitch) * blend;
        }
    }

    void update_camera(float dt) {
        update_gameplay_camera(dt);
        Win32Window& w = *window;
        const auto [mdx, mdy] = w.consume_mouse_delta();
        if (options.debug_controls && w.look_active()) camera.rotate(-mdx * 0.0035f, -mdy * 0.0035f);
        float wheel = w.consume_wheel();
        if (!options.debug_controls) wheel = 0.f; // the game: the mouse does not move the camera
        // Follow stays armed while the body is absent (e.g. before the first snapshot);
        // the camera is free until it appears.
        // A host-owned gameplay camera (set_gameplay_camera) is the view whether or not the skater's body exists: the park editor's
        // GodHand camera (GodHand+5728) runs with the skater's body gone, and the view used to stay at the entry frame there.
        if (low_camera && host_gameplay_camera) { camera = gameplay_camera; return; }
        const BodyTransform* target = low_camera ? body(options.skater_body_id) : (follow_id ? body(*follow_id) : nullptr);
        if (target) {
            if (low_camera) { camera=gameplay_camera; return; }
            if (wheel != 0.f) follow_distance = std::clamp(follow_distance * std::pow(0.85f, wheel), 0.5f, 200.f);
            const Vec3 p{target->position[0], target->position[1], target->position[2]};
            camera.position = p - camera.forward() * follow_distance;
            return;
        }
        if (!options.debug_controls) return; // the game: no free camera (WASD / Q / E)
        if (wheel != 0.f) base_speed = std::clamp(base_speed * std::pow(1.25f, wheel), 0.5f, 2000.f);
        const float speed = base_speed * (w.key_down(VK_SHIFT) ? 5.f : 1.f) * (w.key_down(VK_CONTROL) ? 0.2f : 1.f);
        Vec3 move{};
        if (w.key_down('W')) move.z += 1.f;
        if (w.key_down('S')) move.z -= 1.f;
        if (w.key_down('D')) move.x += 1.f;
        if (w.key_down('A')) move.x -= 1.f;
        if (w.key_down('E')) move.y += 1.f;
        if (w.key_down('Q')) move.y -= 1.f;
        camera.move_local(move * (speed * dt));
    }

    void handle_pick(const Extent& internal) {
        auto click = window->consume_click();
        if(options.pick_test&&presented>=20&&presented<110&&(presented-20)%10==0){
            const auto cell=(presented-20)/10;
            click=Click{static_cast<int>((2*(cell%3)+1)*window->width()/6),static_cast<int>((2*(cell/3)+1)*window->height()/6)};
            std::cout<<"PICK_TEST cell="<<cell<<" click="<<click->x<<','<<click->y<<'\n';
        }
        if (!click || !internal.width || !internal.height) return;
        const auto px = output_to_internal(static_cast<float>(click->x), static_cast<float>(click->y),
                                           renderer->presented_rect(), internal);
        if (!px) return;
        const Ray ray = pixel_ray(camera, px->first, px->second, static_cast<float>(internal.width),
                                  static_cast<float>(internal.height));
        pick = world->debug_raycast(ray.origin, ray.direction, 10000.f, false); // inspection query only
        if (pick) {
            const CollisionAsset& a = world->asset();
            const Triangle& t = a.triangles[pick->triangle];
            params.picked_triangle = pick->triangle;
            std::printf("PICK tri=%u point=%.4f,%.4f,%.4f dist=%.3f surface=%u%s group=%u mesh=%u(%s) "
                        "cluster=%u unit=%u one_sided=%d edges=%s%02x,%02x,%02x\n",
                        pick->triangle, pick->point.x, pick->point.y, pick->point.z, pick->distance, t.surface,
                        t.has_surface ? "" : "(none)", t.group, t.mesh, collision_mesh_label(a,t.mesh), t.cluster, t.unit,
                        t.one_sided ? 1 : 0, t.has_edges ? "" : "(none)", t.edges[0], t.edges[1], t.edges[2]);
        } else {
            params.picked_triangle = no_pick;
            std::cout << "PICK miss\n";
        }
    }

    void resize_test_step() {
        const std::uint64_t step = presented / 15;
        if (step <= static_cast<std::uint64_t>(resize_step)) return;
        resize_step = static_cast<int>(step);
        switch (resize_step) {
        case 1: window->set_client_size(640, 360); break;
        case 2: window->set_client_size(1920, 1080); break;
        case 3: window->minimize(); Sleep(300); window->restore(); break;
        case 4: window->set_client_size(options.width, options.height); break;
        default:
            std::cout << "RESIZE_TEST ok recreations=" << renderer->swapchain_recreations() << " final=" << renderer->width()
                      << 'x' << renderer->height() << '\n';
            window->close();
        }
    }

    // --max-frame-rate: hold frame starts 1 / N s apart. Sleep / sleep_until round up to the 15.6 ms system tick, so a
    // high-resolution waitable timer sleeps to 1 ms before the deadline and the rest spins. A frame that ran more than one
    // period late restarts the schedule instead of bursting frames to catch up.
    void pace_frame() {
        using clock = std::chrono::steady_clock;
        const auto period = std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / options.max_frame_rate));
        const auto now = clock::now();
        if (pace_deadline == clock::time_point{} || now > pace_deadline + period) pace_deadline = now;
        else if (now < pace_deadline) {
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
            static const HANDLE timer = [] {
                HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
                return h ? h : CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS); // before Windows 10 1803: coarse
            }();
            const auto coarse = pace_deadline - std::chrono::milliseconds(1);
            if (timer && now < coarse) {
                LARGE_INTEGER due{};
                due.QuadPart = -static_cast<LONGLONG>(std::chrono::duration_cast<std::chrono::nanoseconds>(coarse - now).count() / 100);
                if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, INFINITE);
            }
            while (clock::now() < pace_deadline) YieldProcessor();
        }
        pace_deadline += period;
    }

    bool frame() {
        if (!open) return false;
        join_render(); // ==== render thread ==== the previous frame's draw is done before anything it reads changes
        if (!window->pump()) return finish();
        // Hidden verification should not run an uncapped GPU workload while
        // the user is using the desktop. Interactive presentation is unchanged.
        // SKATE3_HIDDEN_UNCAPPED=1 lifts the cap for frame-rate measurements.
        static const bool hidden_uncapped = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_HIDDEN_UNCAPPED") == 0 && v && *v && *v != '0'; std::free(v); return on; }();
        if(options.hidden&&!hidden_uncapped)std::this_thread::sleep_until(last+std::chrono::milliseconds(33));
        else if(frame_cap_on&&options.max_frame_rate>0.f)pace_frame();
        const auto now = std::chrono::steady_clock::now();
        const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
        last = now;
        if(!options.placeholder_world){if(!text_input)handle_viewer_keys();update_camera(dt);}
        else if(options.debug_controls&&window->key_pressed(VK_ESCAPE))window->close();
        static const bool trace_camera = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_CAMERA_TRACE") == 0 && v; std::free(v); return on; }();
        if (trace_camera) std::cout << "RENDERCAM " << camera.position.x << ' ' << camera.position.y << ' ' << camera.position.z << " yaw " << camera.yaw << " pitch " << camera.pitch << " fov " << camera.fov_y << " low " << low_camera << " target " << (low_camera ? (body(options.skater_body_id) != nullptr) : -1) << " hostcam " << host_gameplay_camera << " gp " << gameplay_camera.position.x << ' ' << gameplay_camera.yaw << std::endl;
        const Extent internal = renderer->render_extent();
        assets::set_apt_screen(internal); // widescreen: the next UI frame the host builds lays out on this image
        if(!options.placeholder_world&&options.debug_controls)handle_pick(internal);
        if (window->consume_resized()) renderer->resize(window->width(), window->height());
        if (options.resize_test) resize_test_step();

        if (window->minimized() || window->width() == 0 || window->height() == 0 || !internal.width || !internal.height) {
            debug.clear();
            Sleep(16);
            return true;
        }
        bodies_draw.clear();
        if (snapshot && body_debug_visible)
            for (const auto& b : snapshot->bodies) {
                const auto it = shapes.find(b.stable_id);
                draw_body(bodies_draw, b, it != shapes.end() ? it->second : BodyShape{}, snapshot->conventions.quaternion_order);
            }
        // Merge host debug geometry and bodies into one list per depth mode.
        std::vector<LineVertex> tested;
        if (body_debug_visible) tested.assign(debug.tested().begin(), debug.tested().end());
        tested.insert(tested.end(), bodies_draw.tested().begin(), bodies_draw.tested().end());
        std::vector<LineVertex> on_top;
        if (body_debug_visible) on_top.assign(debug.on_top().begin(), debug.on_top().end());
        on_top.insert(on_top.end(), bodies_draw.on_top().begin(), bodies_draw.on_top().end());
        params.debug_tested = tested;
        params.ui = {ui_vertices, ui_batches};
        if (particle_batches.empty()) {
            params.ribbons = ribbon_vertices;
            params.ribbon_batches = ribbon_batches;
        } else { // the particles first (TU3 0x82799418 before 827AFC80), then the ribbons with their vertex offsets moved
            merged_ribbon_vertices.assign(particle_vertices.begin(), particle_vertices.end());
            merged_ribbon_vertices.insert(merged_ribbon_vertices.end(), ribbon_vertices.begin(), ribbon_vertices.end());
            merged_ribbon_batches.assign(particle_batches.begin(), particle_batches.end());
            const auto base = static_cast<std::uint32_t>(particle_vertices.size());
            for (RibbonBatch b : ribbon_batches) { // every batch indexes params.ribbons (the spline_defaultVS ones too)
                b.first_vertex += base;
                merged_ribbon_batches.push_back(b);
            }
            params.ribbons = merged_ribbon_vertices;
            params.ribbon_batches = merged_ribbon_batches;
        }
        params.park_gizmo = park_gizmo;
        pose_hom_bones(); // ==== Hall of Meat ====
        params.bones = hom_bone_vertices;
        params.bone_indices = hom_bone_indices;
        params.bone_texture = hom_skeleton_texture;
        params.ribbon_splines = ribbon_splines;
        params.park_labels = park_labels;
        params.screen_blur = screen_blur;
        params.debug_on_top = on_top;
        params.view_projection = camera.view_projection(static_cast<float>(internal.width) / static_cast<float>(internal.height));
        params.camera_position = camera.position;
        { // ==== proxy world ==== the Pres cell residency follows the stream focus (TU3: the local skater, Pres_LocalPlayerStreamerController)
            const auto f = stream_focus_point();
            params.has_stream_focus = true;
            params.stream_focus = {f[0], f[1], f[2]};
            params.resident_cells = {};
            if (map_residency.active() && options.proxy_world && replay_stream_focus) {
                // The geometry is already in memory. Apply both replay areas immediately even when scrubbing or cutting.
                render::residency_wanted_cells(map_residency, params.stream_focus, map_residency.reach,
                                               replay_resident_cells, (*replay_stream_focus)[1]);
                params.resident_cells = replay_resident_cells;
            } else if (map_residency.active() && options.proxy_world) {
                const bool was_pending = cell_pump.pending > 0 || cell_pump.requests > 0;
                render::pump_cells(map_residency, params.stream_focus, cell_pump);
                params.resident_cells = cell_pump.pres;
                if (cell_pump.requests || cell_pump.pending) ++cell_pump_updates;
                if (was_pending && !cell_pump.requests && !cell_pump.pending) { // a cell crossing has finished streaming
                    const auto fc = render::residency_focus_cell(map_residency, params.stream_focus);
                    std::cout << "PROXY_STREAM settled after " << cell_pump_updates << " updates (one request each), focus cell " << fc.x << ',' << fc.z << '\n';
                    cell_pump_updates = 0;
                }
                if (cell_pump.teleported) cell_pump_updates = 0;
            }
        }
        // SetParameters_MotionBlur's previous camera (research/park_editor/remaining.md 6.2.5): the host's camera one tick earlier, when
        // this frame draws the host's gameplay camera; otherwise the renderer keeps the previous drawn frame (HOST).
        params.has_motion_previous = false;
        // HOST A / B switch: SKATE3_MOTION_FRAME_PREVIOUS=1 keeps the previous drawn frame (the round-11 behaviour).
        static const bool frame_previous = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_MOTION_FRAME_PREVIOUS") == 0 && v && *v == '1'; std::free(v); return on; }();
        if (!frame_previous && gameplay_camera_previous && low_camera && camera.position.x == gameplay_camera.position.x &&
            camera.position.y == gameplay_camera.position.y && camera.position.z == gameplay_camera.position.z &&
            camera.yaw == gameplay_camera.yaw && camera.pitch == gameplay_camera.pitch && camera.roll == gameplay_camera.roll) {
            // 827F3418: Z = E2 Pj^-1 C P^-1 Pj E1 has one projection Pj (ViewCamera.mP, this frame's) around the two camera-to-world
            // matrices, so the previous view takes this frame's projection.
            FreeFlyCamera previous = *gameplay_camera_previous;
            previous.fov_y = camera.fov_y;
            previous.near_plane = camera.near_plane;
            params.has_motion_previous = true;
            params.motion_previous_view_projection =
                previous.view_projection(static_cast<float>(internal.width) / static_cast<float>(internal.height));
        }
        { // HOST diagnostic: SKATE3_MOTION_TRACE=<n> logs every n-th frame's camera motion against the blur's previous camera and
          // against the previous drawn frame (the round-11 source).
            static const int every = [] { char* v = nullptr; std::size_t n = 0; int k = 0; if (_dupenv_s(&v, &n, "SKATE3_MOTION_TRACE") == 0 && v) k = std::atoi(v); std::free(v); return k; }();
            static FreeFlyCamera drawn_previous = camera;
            if (every > 0 && presented % static_cast<std::uint64_t>(every) == 0) {
                const auto d = [](const FreeFlyCamera& a, const FreeFlyCamera& b) {
                    return std::array<float, 2>{length(a.position - b.position), std::abs(std::remainder(a.yaw - b.yaw, 6.28318531f))};
                };
                const auto f = d(camera, drawn_previous);
                std::cout << "MOTION frame " << presented << " dt " << dt << " tick_previous "
                          << (params.has_motion_previous ? "yes" : "no");
                if (gameplay_camera_previous) { const auto t = d(camera, *gameplay_camera_previous); std::cout << " dpos " << t[0] << " dyaw " << t[1]; }
                std::cout << " | drawn_previous dpos " << f[0] << " dyaw " << f[1] << '\n';
            }
            drawn_previous = camera;
        }
        { // ==== g_fAnimationTime ==== Sk8::WorldPresentation::Update 0x82791628 (RECOVERED from its listing, research/UV_SCROLL_TICKER.md):
          // dT = render::world_presentation_step (the 15-frame cut, |((fraction - mPrevDelta) + d) / 60|); then g_fAnimationTime.x += dT
          // (vaddfp), .y = a world collection field (0xA5EBB314832D0BBB; no port program reads .y), mPrevFrame / mPrevDelta = this pair.
          // The same dT steps the PCA water (cPCAWaterAnimationData::Update 0x82791824). The frame pair is the presentation's data-system
          // time (Presentation+0x70, IDataSysClient; INFERRED: its time controller's 60 Hz sim frame + fraction). HOST: a host that never
          // sets a clock (the other viewers) keeps the old real-time step; once set, a frame without a new pair steps 0 (the world
          // presentation not updated). HOST: the first pair only sets the baseline (TU3's constructor value for mPrevFrame was not read).
          float step=0.f;
          cloth_step=0.f;
          if(presentation_clock){
              const float frame_f=render::presentation_frame_float(presentation_clock->first);
              if(presentation_clock_seen)step=render::world_presentation_step(frame_f,presentation_clock->second,clock_previous_frame,clock_previous_fraction);
              // ==== cloth / hair ==== 0x82782C48 (normal play): dt = |((frame - prev frame) + (fraction - prev fraction)) * 1/60|.
              if(presentation_clock_seen)cloth_step=std::fabs(((frame_f-clock_previous_frame)+(presentation_clock->second-clock_previous_fraction))*std::bit_cast<float>(0x3C888889u));
              presentation_clock_seen=true;clock_previous_frame=frame_f;clock_previous_fraction=presentation_clock->second;
              presentation_clock.reset();
          }else if(!presentation_clock_seen)step=dt,cloth_step=dt; // HOST: no host clock, the real frame time
          // ==== cloth / hair ==== the character-creator set (Create-A-Skater, the Free Play picker, Call Skater) and the trick guide
          // stage show a preview while the sim stands still: TU3's CACPresEntity steps its cloth by the frame's own time (0x82782C48
          // mode 3: the dt its caller passes, not the sim clock), so the set's cloth follows the preview's animation.
          if(options.live_character||options.shadow_location=="trick_guide")cloth_step=dt;
          water_time+=step;water_frame_time+=step;
          static const bool trace_clock=[]{char* v=nullptr;std::size_t n=0;const bool on=_dupenv_s(&v,&n,"SKATE3_ANIM_TIME_TRACE")==0&&v&&*v&&*v!='0';std::free(v);return on;}();
          if(trace_clock)std::cout<<"ANIM_TIME frame "<<presented<<" clock "<<clock_previous_frame<<'+'<<clock_previous_fraction<<" step "<<step<<" g_fAnimationTime "<<water_time<<'\n';
        }
        if(water_frame_time>1.f/30.f){water_frame_time-=1.f/30.f;++water_frame;}
        // g_fAnimationTime: x the accumulated time (water, the UV scroll, the tree sway); y the rendering / tree field 0xA5EBB314832D0BBB
        // (0x82791628 copies it every frame; treeanimate_defaultVS scales the noise uv's sway by it; research/TREE_ANIMATION.md); z / w
        // untouched by 0x82791628 and read by no port program, 0 here.
        params.water_time={water_time,world_lighting?world_lighting->animation_time_y:0.f,0.f,0.f};
        params.cas_graphics=cas_graphics;
        params.park_items=park_items;
        params.park_items.skatepark=world_skatepark; // RenderMan+0x34786: only 8279EBA0 writes it, from the world load (not the editor)
        if(world_lighting){const auto& l=*world_lighting;
            if(l.has_water)params.water_pca=l.water_frames[water_frame%30];const auto v=camera.forward();
            const float d=std::fma(l.direction[2],v.z,std::fma(l.direction[1],v.y,l.direction[0]*v.x));
            params.view_light={std::fma(d,l.response[1],l.response[0]),l.view_y,l.view_z,0}; // RECOVERED order, 828012D0 (was y/z swapped)
        }
        params.show_skater = has_skater;
        if (has_skater) {
            if (const BodyTransform* actor = body(options.skater_body_id))
                params.skater_view_projection = skater_view_projection(
                    params.view_projection, *actor, snapshot->conventions.quaternion_order, options.skater_scale);
            else params.show_skater = false;
        }
        params.show_board = has_board;
        if (has_board) {
            if (const BodyTransform* board = body(options.board_body_id))
                params.board_view_projection = skater_view_projection(
                    params.view_projection, *board, snapshot->conventions.quaternion_order, options.skater_scale);
            else params.show_board = false;
        }
        params.board_vertices = {};
        params.board_vertex_changes = {};
        params.board_vertex_changes_known = false;
        params.actor_instances = {};
        params.board_stream_includes_actor = false;
        params.skater_middle = {};
        params.shadows.enabled = false;
        params.deck_occlusion.enabled = false;
        if (rigid_board) {
            std::array<Mat4, 7> poses;
            bool complete = true;
            // Build world matrices from value-copy snapshots only. Inverse rest
            // frames are supplied by the host's constructor-derived profile.
            const Mat4 identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
            for (std::size_t i = 0; i < poses.size(); ++i) {
                const auto* part = body(options.board_part_body_ids[i]);
                if (!part) { complete = false; break; }
                poses[i] = skater_view_projection(identity, *part, snapshot->conventions.quaternion_order, 1.f);
            }
            // Without the player (a cutscene that leaves it out, the park editor) its board and body lie far below the world: the other
            // people are in the same stream.
            constexpr float below = -1.0e4f;
            params.show_board = complete || std::any_of(extra_actors.begin(), extra_actors.end(), [](const ExtraActor& a) { return !a.poses.empty(); });
            if (params.show_board) {
                if (!complete) poses.fill({0,0,0,0, 0,0,0,0, 0,0,0,0, 0,below,0,1});
                else if (rigid_board->board_rig) {
                    if (board_wobble_tilt != 0.f || board_wobble_squish != 0.f) {
                        // wobble.rs apply: deck x R_z(tilt), then along the rolled Y by the squish.
                        auto& deck = poses[6];
                        const float wobble_cos = std::cos(board_wobble_tilt), wobble_sin = std::sin(board_wobble_tilt);
                        const Mat4 roll{wobble_cos,wobble_sin,0,0, -wobble_sin,wobble_cos,0,0, 0,0,1,0, 0,0,0,1};
                        deck = multiply(deck, roll);
                        for (unsigned r = 0; r < 3; ++r) deck[12 + r] += deck[4 + r] * board_wobble_squish;
                    }
                    poses = board_skin_poses(*rigid_board->board_rig, poses, options.board_truck_frames,
                                            options.board_truck_rest_height, board_steering,
                                            board_wobble_tilt, board_wobble_squish, board_at_rest);
                }
                else for(std::size_t i=0;i<7;++i) poses[i]=multiply(poses[i],options.board_inverse_rest[i]);
                // ==== cheat codes ==== hoverboards (mcfly): TU3's pose pass 0x8278E270 sets the local scale of Truck_Front and
                // Truck_Back to (0, 0, 0, 1), and the wheels below them in the skater presentation hierarchy go with them. The port's
                // board is seven independent rigid bodies (0..3 wheels, 4 / 5 trucks, 6 deck), so the six non-deck bodies get the zero
                // scale about their own pose origin; the deck and the physics are untouched.
                if (board_trucks_hidden)
                    for (std::size_t i = 0; i < 6; ++i)
                        for (unsigned c = 0; c < 3; ++c) for (unsigned r = 0; r < 3; ++r) poses[i][c * 4 + r] = 0.f;
                // posed_board: [board | character | extra actors in instance order]. The board and the character are skinned into it every
                // frame; an extra actor keeps its slice until its poses change (`dirty`). Skinning writes in place (no per-frame vectors),
                // and the renderer is told which ranges changed (board_changes) so it copies only those into its frame buffers
                // (research/PERFORMANCE.md). The vertices are bit-identical to the old copy-out skinning.
                const auto skin_start = std::chrono::steady_clock::now();
                const std::size_t board_size = rigid_board->vertices.size();
                const bool body_posed = complete && character && character_poses.size() == character->skin->joint_names.size();
                const std::size_t body_size = character ? character->vertices.size() : 0;
                const std::size_t head = board_size + body_size;
                actor_offsets.resize(extra_actors.size());
                std::size_t total = head;
                for (std::size_t a = 0; a < extra_actors.size(); ++a) { actor_offsets[a] = total; total += extra_actors[a].model->vertices.size(); }
                bool all_changed = false;
                if (posed_board.size() != total || player_vertex_end != head) {
                    posed_board.resize(total);
                    for (auto& actor : extra_actors) actor.dirty = true;
                    all_changed = true;
                }
                { // the board and the posed character in fixed vertex chunks on the pool (independent vertices: the same words as one pass)
                    struct Chunk { bool body; std::size_t first, count; };
                    std::array<Chunk, 64> chunks{};
                    std::size_t n = 0;
                    const auto split = [&](bool body, std::size_t size) {
                        const std::size_t parts = std::clamp<std::size_t>(size / 1024, 1, 16);
                        for (std::size_t k = 0; k < parts && n < chunks.size(); ++k) chunks[n++] = {body, size * k / parts, size * (k + 1) / parts - size * k / parts};
                    };
                    split(false, board_size);
                    if (body_posed) split(true, body_size);
                    const std::span board(posed_board.data(), board_size);
                    const std::span body(posed_board.data() + board_size, body_size);
                    std::array<std::exception_ptr, 64> failed{};
                    std::for_each(std::execution::par, chunks.begin(), chunks.begin() + static_cast<std::ptrdiff_t>(n), [&](const Chunk& c) {
                        try {
                            if (c.body) skin_character_vertices_range(*character, character_poses, body, c.first, c.count, character_hand_curl);
                            else skin_rigid_vertices_range(*rigid_board, poses, board, c.first, c.count);
                        } catch (...) { failed[static_cast<std::size_t>(&c - chunks.data())] = std::current_exception(); }
                    });
                    for (std::size_t k = 0; k < n; ++k) if (failed[k]) std::rethrow_exception(failed[k]);
                }
                if (character) {
                    const std::span body(posed_board.data() + board_size, body_size);
                    if (body_posed) {
                        apply_character_cloth(body);
                    } else {
                        std::copy(character->vertices.begin(), character->vertices.end(), body.begin());
                        if (!complete) for (auto& v : body) { v.position[0] = 0.f; v.position[1] = below; v.position[2] = 0.f; }
                    }
                    params.board_stream_includes_actor = body_posed || !complete;
                    params.show_skater = false;
                }
                player_vertex_end = head;
                if (!all_changed) board_changes.push_back({0u, static_cast<std::uint32_t>(head)});
                if (!extra_actors.empty()) {
                    std::vector<std::size_t> order;
                    for (std::size_t a = 0; a < extra_actors.size(); ++a) {
                        auto& actor = extra_actors[a];
                        if (!actor.dirty) continue;
                        if (actor.hidden.empty()) {
                            actor.hidden = actor.model->vertices;
                            for (auto& v : actor.hidden) { v.position[0] = 0.f; v.position[1] = -1.0e4f; v.position[2] = 0.f; }
                        }
                        order.push_back(a);
                        actor.dirty = false;
                        if (!all_changed) board_changes.push_back({static_cast<std::uint32_t>(actor_offsets[a]), static_cast<std::uint32_t>(actor.model->vertices.size())});
                    }
                    // Each changed instance skins into its own slice, so they run in parallel.
                    std::for_each(std::execution::par, order.begin(), order.end(), [&](std::size_t a) {
                        auto& actor = extra_actors[a];
                        const std::size_t slots = actor.model->skin ? actor.model->skin->joint_names.size() : rigid_body_count(*actor.model);
                        const std::span out(posed_board.data() + actor_offsets[a], actor.model->vertices.size());
                        if (!actor.poses.empty() && actor.poses.size() == slots) {
                            if (actor.model->skin) skin_character_vertices_into(*actor.model, actor.poses, out);
                            else skin_rigid_vertices_into(*actor.model, actor.poses, out);
                            Vec3 lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
                            for (const auto& v : out) {
                                lo = {std::min(lo.x, v.position[0]), std::min(lo.y, v.position[1]), std::min(lo.z, v.position[2])};
                                hi = {std::max(hi.x, v.position[0]), std::max(hi.y, v.position[1]), std::max(hi.z, v.position[2])};
                            }
                            actor.box_min = lo;
                            actor.box_max = hi;
                            actor.slice_top = hi.y;
                        } else {
                            std::copy(actor.hidden.begin(), actor.hidden.end(), out.begin());
                            actor.slice_top = actor.hidden.empty() ? -INFINITY : -1.0e4f;
                        }
                    });
                    extra_actor_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - skin_start).count();
                    ++extra_actor_frames;
                }
                if (all_changed || board_changes.size() > 4096) { board_changes.clear(); board_changes_all = true; } // a long held presentation
                params.board_vertices = posed_board;
                params.board_vertex_changes_known = !board_changes_all;
                params.board_vertex_changes = board_changes;
                actor_views.resize(extra_actors.size());
                for (std::size_t a = 0; a < extra_actors.size(); ++a) {
                    const auto& actor = extra_actors[a];
                    const std::size_t slots = actor.model->skin ? actor.model->skin->joint_names.size() : rigid_body_count(*actor.model);
                    actor_views[a] = {!actor.poses.empty() && actor.poses.size() == slots, actor.box_min, actor.box_max};
                }
                params.actor_instances = actor_views;
                params.actor_looks = actor_looks;
                params.board_view_projection = params.view_projection;
                if (retail_shadows) apply_retail_shadows(poses[6], complete);
            }
        }

        { // HOST diagnostic (SKATE3_SKIN_HASH=1, research/PERFORMANCE.md): a hash of the skinned board / character / actor vertices,
          // logged when it changes, so optimisations of the skinning and the living world can be checked bit for bit between runs.
            static const bool skin_hash = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_SKIN_HASH") == 0 && v && *v == '1'; std::free(v); return on; }();
            if (skin_hash && !posed_board.empty()) {
                std::uint64_t h = 1469598103934665603ull;
                const auto* bytes = reinterpret_cast<const unsigned char*>(posed_board.data());
                const std::size_t count = posed_board.size() * sizeof(assets::SkateVertex);
                for (std::size_t i = 0; i + 8 <= count; i += 8) { std::uint64_t w; std::memcpy(&w, bytes + i, 8); h = (h ^ w) * 1099511628211ull; }
                static std::uint64_t logged = 0;
                if (h != logged) { logged = h; std::cout << "SKIN_HASH tick " << (snapshot ? snapshot->sim_tick : 0) << " vertices " << posed_board.size() << " player_end " << player_vertex_end << ' ' << std::hex << h << std::dec << '\n'; }
            }
        }
        if (auto_exposure.enabled) { // ==== auto exposure ==== ease toward the metered goal (damping as a time constant, INFERRED)
            params.world_exposure += (auto_exposure.goal - params.world_exposure) * (1.f - std::exp(-dt / std::max(auto_exposure.damping, .01f)));
            if (!pending_capture && presented >= auto_exposure.next_sample) {
                auto_exposure.next_sample = presented + 15;
                const float drawn = params.world_exposure * params.user_exposure; // the meter sees the scene without the HOST user offset
                pending_capture = [this, drawn](const Capture& c) { meter_exposure(c, drawn); };
                auto_exposure.metering = true;
            }
            static const bool trace = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_EXPOSURE_TRACE") == 0 && v; std::free(v); return on; }();
            if (trace && presented % 30 == 0) std::cout << "AUTO_EXPOSURE frame " << presented << " exposure " << params.world_exposure << " goal " << auto_exposure.goal << " scene " << auto_exposure.last_scene << "\n";
        }
        const bool last_frame = options.frames && presented + 1 >= *options.frames;
        if (last_frame && options.screenshot) pending_screenshot = options.screenshot;
        Capture capture;
        capture.window = options.screenshot_window && pending_screenshot && !pending_capture; // the portrait pass needs the internal image
        // Static world-shadow map (research/SHADOWS.md 8): 827F82F8 runs its block while 827FFFB0 left S+0 = 0, which outside
        // Create-A-Skater (RenderMan+0x20 null) means the world is not a skate.Park (S+0 = RenderMan+0x34786); the casters are drawn
        // while the location's use_world_onto_object_shadow is set (and RenderMan+0x34784 is clear: ReplayLook::scene). HOST: the
        // K key / --no-dynamic-shadows also turns it off. Same camera as the cascades.
        params.world_shadow = {};
        if (retail_shadows && options.dynamic_shadows) {
            params.world_shadow.pass = !world_skatepark;
            params.world_shadow.draw = retail_shadows->world_onto_object_shadow;
            params.world_shadow.settings = retail_shadows->world;
            params.world_shadow.sun = retail_shadows->sun;
            params.world_shadow.camera_row2 = gameplay_camera.forward();
            params.world_shadow.camera_position = gameplay_camera.position;
        }
        // Park-world set (research/SHADOWS.md 9): with S+0 = 1 the receivers read csm_park_edit's g_CSMExpBias and the world's shadow
        // colours, the near cascades take the characters only and 827F82F8 draws the far exponential set first. HOST: the K key /
        // --no-dynamic-shadows also turns the far set off (the receivers keep the S-block constants). Same camera as the cascades.
        params.park_shadow = {};
        if (retail_shadows) {
            params.park_shadow.park = park_shadow_world();
            params.park_shadow.draw = params.park_shadow.park && options.dynamic_shadows;
            params.park_shadow.settings = retail_shadows->park;
            params.park_shadow.centre_mask = retail_shadows->park_cascades.centre_mask;
            params.park_shadow.sun = retail_shadows->sun;
            params.park_shadow.camera_row2 = gameplay_camera.forward();
            params.park_shadow.camera_position = gameplay_camera.position;
            params.park_shadow.character_top = rigid_board ? character_top : -INFINITY;
        }
        // The characters' `skatepark` programs (research/SHADOWS.md 10): the world's projected lightmap and transform.
        if (world_lighting) {
            params.park_shadow.projected_texture = world_lighting->projected_texture;
            params.park_shadow.projected_rows = world_lighting->projected_rows;
        }
        if(!preview_visible){params.show_board=false;params.show_skater=false;params.shadows.enabled=false;params.deck_occlusion.enabled=false;}
        std::vector<FrameParams::ActorView> photo_hidden_actors;
        std::optional<FrameParams> photo_params;
        if (photo_frame) { // ==== skater photo ==== TU3 82790000 draws the skater entity's own draw list into the photo target:
            // no world, no UI, no post effects (bloom / scene multiplier / colour cube), after 82790158's clear + background
            // (research/CAS_SKATER_PHOTO.md 3). Shadows are off (P), the HOST user exposure is 1. A copy: `params` persists.
            auto& q = photo_params.emplace(params);
            q.show_map = false;
            q.show_collision = q.show_gizmos = false;
            q.debug_tested = {};
            q.debug_on_top = {};
            q.ribbons = {}; q.ribbon_batches = {}; q.ribbon_splines = {};
            q.park_gizmo = {}; q.park_labels = {};
            q.ui = {};
            q.screen_blur.enabled = false; q.park_items.blur.enabled = false;
            q.bloom.enabled = false; q.bloom.native_output = false;
            q.shadows.enabled = false; q.world_shadow.pass = q.world_shadow.draw = false; q.park_shadow.draw = false;
            q.deck_occlusion.enabled = false;
            q.user_exposure = 1.f;
            photo_hidden_actors.assign(q.actor_instances.size(), FrameParams::ActorView{});
            q.actor_instances = photo_hidden_actors;
            q.clear_colour = photo_frame->clear_colour;
            q.backdrop = photo_frame->backdrop;
        }
        if (!photo_frame && replay_look) { // ==== replay-camera-menu ==== the Replay Editor's look, this frame only (set_replay_look)
            const auto look = *std::exchange(replay_look, std::nullopt);
            auto& q = photo_params.emplace(params); // a copy: `params` persists
            q.ice_postfx = true; // PostFX 0x827F4D28: set 4414 while ICELITEManager::IsEditorOn
            // ==== cutscenes ==== a scene's take (research/PARTY_PLAY.md section 13). R: 4414's bits 0x20 / 0x1000 make sub_827EE180 draw
            // postfx_basictex_fisheyePS (the noise bit 0x80 stays off). I: f_Fisheye_Warp = postfx/main's warp, f_VignetteUVOffset
            // (0, 0.25, 0, 0) (row 0 of the 512 x 2 gradient, offset 0: the retail capture's black edge at r = 0.94), f_bTint
            // (0, 1, 0, 0) (PostFX+0xD66 = 1, as the uber pass's). Only for the hosts that ask (the Replay Editor's look keeps none).
            if (look.fisheye && lens_warp) {
                q.lens.enabled = true;
                q.lens.warp[0] = (*lens_warp)[0]; q.lens.warp[1] = (*lens_warp)[1]; q.lens.warp[2] = (*lens_warp)[2]; q.lens.warp[3] = 0.f;
                q.lens.vignette_uv_offset[0] = 0.f; q.lens.vignette_uv_offset[1] = 0.25f; q.lens.vignette_uv_offset[2] = 0.f; q.lens.vignette_uv_offset[3] = 0.f;
                q.lens.tint[0] = 0.f; q.lens.tint[1] = 1.f; q.lens.tint[2] = 0.f; q.lens.tint[3] = 0.f;
            }
            // The take's bloom (ICEUserChannelBloom 82678780 -> live +0x94 / +0x98; SetParameters' ICE branch reads them, its mapping onto
            // the bloom pass was not traced). HOST: the threshold moves the bloom collection's by the take's offset from the ICE default
            // 1.4 (the cuts' -0.23 makes the pass's threshold negative: the whole frame blooms, the retail white flash), and the
            // intensity scales the bloom's two contributions by its ratio to the ICE default 0.5.
            static const bool bloom_direct = [] { char* e = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&e, &n, "SKATE3_LENS_BLOOM_DIRECT") == 0 && e; std::free(e); return on; }(); // test aid (A / B): the take's threshold as the pass's
            // The offset's weight: SetParameters' ICE branch halves the live threshold (827F3D20: bloomThreshold * 0.5) before the bloom
            // setup 827EF1F0 (R factor; I that the port's pass takes it as an offset). Test aid SKATE3_LENS_BLOOM_K=<k> replaces 0.5.
            static const float bloom_k = [] { char* e = nullptr; std::size_t n = 0; float k = 0.5f; if (_dupenv_s(&e, &n, "SKATE3_LENS_BLOOM_K") == 0 && e) k = std::strtof(e, nullptr); std::free(e); return k; }();
            if (look.bloom_threshold) q.bloom.threshold = bloom_direct ? *look.bloom_threshold : params.bloom.threshold + bloom_k * (*look.bloom_threshold - 1.4f);
            if (look.bloom_intensity) { const float k = *look.bloom_intensity / 0.5f; q.bloom.medium = params.bloom.medium * k; q.bloom.fine = params.bloom.fine * k; }
            if (look.blur) { // SetParameters 0x827F4220: the far plane of 0x827F1158 and f_maxCoC, 0 in play. (Without a falloff TU3 divides by 0: a hard edge)
                const auto [from, full, amount] = *look.blur;
                q.park_postfx.visualfx[2] = {-1.f / std::max(full - from, .001f), from, 0.f, 0.f};
                q.park_postfx.visualfx[15] = {amount, 0.f, 0.f, 0.f};
            }
            if (look.scene) q.world_shadow.draw = false;
            if (look.green_screen) {
                // RenderMan +0x347AC: the set loses bloom ((set & ~0x17) | 2, 0x827F5038); SetParameters takes its default branch (the
                // keyed colours unused, sub_827E0E68 false); the draw predicate 0x827F9D40 skips every non-skater entity; 0x827FE8D8 fills
                // the scene target with opaque (0, 1, 0, 1) (INFERRED colour, one VMX register read as zero) before the views; the tint
                // quad needs +0x347AC == 0. INFERRED: the static world and the sky go through the same predicate (not traced).
                q.bloom.enabled = false;
                q.show_map = false;
                photo_hidden_actors.assign(q.actor_instances.size(), FrameParams::ActorView{}); // the port's actors are pedestrians / AI
                q.actor_instances = photo_hidden_actors;                                          // skaters it does not replay
                q.clear_colour = {0.f, 1.f, 0.f};
                q.world_shadow.pass = q.world_shadow.draw = false;
                q.park_shadow.draw = false;
            } else {
                // SetParameters' ICE branch 0x827F4194..: ApplyFX_NEW near (0x827F4364) and far (0x827F43A8) from the block the channels
                // override: contrast, midpoint, saturate = the NEAR intensity + 1 for both, brightness (one value, three channels),
                // modulate = the block's colour. The un-keyed values are post_fx/colour_matrix's, which the block's own (SetDefaults 0x827A73C8:
                // brightness 0, contrast 1 about 0.5, saturate 0, white) equal. Near goes over into far from 40 m to 150 m (its +0x84 / +0x80).
                auto n = colour_defaults[0], f = colour_defaults[1];
                const float s = look.saturate ? *look.saturate + 1.f : n.s;
                if (look.brightness_near) n.b = {*look.brightness_near, *look.brightness_near, *look.brightness_near, 0.f};
                if (look.brightness_far) f.b = {*look.brightness_far, *look.brightness_far, *look.brightness_far, 0.f};
                if (look.contrast_near) { n.c = *look.contrast_near; n.m = look.midpoint_near; }
                if (look.contrast_far) { f.c = *look.contrast_far; f.m = look.midpoint_far; }
                if (look.modulate_near) n.k = {(*look.modulate_near)[0], (*look.modulate_near)[1], (*look.modulate_near)[2], 0.f};
                if (look.modulate_far) f.k = {(*look.modulate_far)[0], (*look.modulate_far)[1], (*look.modulate_far)[2], 0.f};
                apply_fx(n.c, n.m, s, n.b, n.k, &q.park_postfx.visualfx[7]);
                apply_fx(f.c, f.m, s, f.b, f.k, &q.park_postfx.visualfx[10]);
                q.park_postfx.visualfx[13] = {-1.f / 110.f, 1.f / 110.f, 0.f, 0.f};
                q.park_postfx.visualfx[14] = {150.f / 110.f, -40.f / 110.f, 0.f, 0.f};
                if (look.tint && (*look.tint)[3] > 0.f) { // 0x827FE770: a full-screen quad, colour (R, G, B, A), alpha blended
                    replay_overlay.clear();
                    const float corners[6][2] = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}};
                    for (const auto& c : corners) {
                        render::RibbonVertex v{};
                        v.position[0] = c[0]; v.position[1] = c[1]; v.position[2] = 0.5f;
                        for (int i = 0; i < 4; ++i) v.colour[i] = (*look.tint)[static_cast<std::size_t>(i)];
                        v.texture = 0xFFFFFFFFu; // the white UI texture
                        replay_overlay.push_back(v);
                    }
                    q.scene_overlay = replay_overlay;
                }
            }
            if (!look.player_visible) { // RenderMan +0x347B4: the local player's skater. 0x827F9FE0 builds the frame's entity list with
                // the predicate (entity byte +321): a skipped entity has no draw at all. INFERRED: so no shadow either (the cascades'
                // caster lists were not traced); the port's dynamic casters are the board stream (skater, board, frozen actors).
                q.show_skater = false;
                q.show_board = false;
                q.shadows.enabled = false;
                q.deck_occlusion.enabled = false;
            }
        }
        // ==== cheat codes ==== zombie mode's picture (set_zombie_look): the Replay Editor's pass list with the zombie grade's rows,
        // near (7..9) and far (10..12), in place of the default grade's. Not over a skater photo or the Replay Editor's own look,
        // and not while the Kill It grade runs (VisualFX_Animation 0x827F5450 tests Kill It before the zombie bit).
        // ==== Hall of Meat ==== the bail's picture (set_hom_bail): the same pass list (post-effect set 0x193E) with the grade's rows blended
        // in from the default ones by the effect, the edge pinch and the red edge flash. 0x193E replaces the zombie set.
        const bool hom_picture = hom_bail && hom_colour && params.park_postfx.loaded && !photo_frame && params.killed_it_mix <= 0.f;
        if (hom_picture) {
            auto& q = photo_params ? *photo_params : photo_params.emplace(params); // a copy: `params` persists
            q.ice_postfx = true;
            for (std::size_t side = 0; side < 2; ++side) {
                const auto& in = (*hom_colour)[side];
                std::array<float, 4> rows[3];
                apply_fx(in.c, in.m, in.s, in.b, in.k, rows);
                for (std::size_t r = 0; r < 3; ++r)
                    for (std::size_t i = 0; i < 4; ++i) {
                        float& v = q.park_postfx.visualfx[7 + 3 * side + r][i];
                        v += (rows[r][i] - v) * hom_bail->effect;
                    }
            }
            q.park_postfx.uber[0] = hom_uber[0];
            q.park_postfx.uber[0][3] += hom_bail->flash;
            q.park_postfx.uber[1] = hom_uber[1];
        }
        if (zombie_look && !hom_picture && !photo_frame && !photo_params && params.killed_it_mix <= 0.f) {
            if (zombie_colour && params.park_postfx.loaded) {
                auto& q = photo_params.emplace(params); // a copy: `params` persists
                q.ice_postfx = true;
                const auto& n = (*zombie_colour)[0];
                const auto& f = (*zombie_colour)[1];
                apply_fx(n.c, n.m, n.s, n.b, n.k, &q.park_postfx.visualfx[7]);
                apply_fx(f.c, f.m, f.s, f.b, f.k, &q.park_postfx.visualfx[10]);
            }
            if (!std::exchange(zombie_look_logged, true)) {
                if (zombie_colour && params.park_postfx.loaded)
                    std::cout << "CHEAT zombie filter on: post_fx/colour_matrix_zombiemode near multiply " << (*zombie_colour)[0].k[0] << ',' << (*zombie_colour)[0].k[1] << ','
                              << (*zombie_colour)[0].k[2] << " saturation " << (*zombie_colour)[0].s << " contrast " << (*zombie_colour)[0].c << " / far " << (*zombie_colour)[1].c
                              << " far add " << (*zombie_colour)[1].b[0] << " (post-effect set 0x313E)\n";
                else std::cout << "CHEAT zombie filter unavailable: " << (zombie_colour ? "the post-fx data did not load" : "db.big has no post_fx/colour_matrix_zombiemode") << '\n';
            }
        } else if (!zombie_look) zombie_look_logged = false;
        // ==== cameraman ==== Game Settings > Cameraman (ProfileBackEnd +0xA5). R: PostFX 0x827F4D28 makes the post-effect set 4414 while
        // the byte is set, and 4414's bits 0x20 / 0x1000 make the final pass 827EE180 draw postfx_basictex_fisheyePS in play, with no NIS
        // (research/park_editor/remaining.md, post-effect set). The lens is the Party Play intro's above: f_Fisheye_Warp = postfx/main's
        // warp, the vignette_gradient edge, tint (0, 1, 0, 0). Not ported from 4414: its full uber and DOF / motion blur passes (the
        // port's post chain has no switch for them). Over the Replay Editor's or zombie look it adds the lens to that copy.
        if (cameraman && !photo_frame && lens_warp) {
            auto& q = photo_params ? *photo_params : photo_params.emplace(params); // a copy: `params` persists
            if (!q.lens.enabled) {
                q.lens.enabled = true;
                q.lens.warp[0] = (*lens_warp)[0]; q.lens.warp[1] = (*lens_warp)[1]; q.lens.warp[2] = (*lens_warp)[2]; q.lens.warp[3] = 0.f;
                q.lens.vignette_uv_offset[0] = 0.f; q.lens.vignette_uv_offset[1] = 0.25f; q.lens.vignette_uv_offset[2] = 0.f; q.lens.vignette_uv_offset[3] = 0.f;
                q.lens.tint[0] = 0.f; q.lens.tint[1] = 1.f; q.lens.tint[2] = 0.f; q.lens.tint[3] = 0.f;
            }
            if (!std::exchange(cameraman_logged, true)) std::cout << "CAMERAMAN fisheye lens on (Game Settings > Cameraman, post-effect set 4414)\n";
        } else if (cameraman && !lens_warp && !std::exchange(cameraman_logged, true)) std::cout << "CAMERAMAN no fisheye warp (postfx/main did not load)\n";
        else if (!cameraman) cameraman_logged = false;
        if(options.defer_character_presentation&&character&&character_poses.empty())return true;
        const auto stream_began = std::chrono::steady_clock::now();
        stream_world_textures();
        const double stream_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - stream_began).count();
        // HOST diagnostic (SKATE3_CULL_PROBE=1, research/RENDER_CULL_LOD.md): on the screenshot frame the same FrameParams are drawn three
        // times: the culled frame, the frame without any culling (map and living-world instances), the culled frame again; the log gives
        // the pixels that differ (culled vs unculled, and the culled repeat as the noise floor of drawing one frame twice).
        static const bool cull_probe = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_CULL_PROBE") == 0 && v && *v == '1'; std::free(v); return on; }();
        if (cull_probe && pending_screenshot && !capture.window) {
            Capture culled, unculled, again, no_curtains, no_actors, all_full;
            auto full_detail = params; // ==== proxy world ==== every Pres cell in full detail, no proxy
            full_detail.proxy_world = false;
            auto plain = params;
            plain.frustum_cull = false;
            plain.actor_instances = {};
            auto without_curtains = params; // the frustum and the instances culled, no anti-frustums
            without_curtains.curtain_radius = 0.f;
            auto without_actors = params;   // the map culled, every instance drawn
            without_actors.actor_instances = {};
            const bool drawn = renderer->draw_frame(params, &culled) && renderer->draw_frame(plain, &unculled) && renderer->draw_frame(params, &again) &&
                               renderer->draw_frame(without_curtains, &no_curtains) && renderer->draw_frame(without_actors, &no_actors) &&
                               renderer->draw_frame(full_detail, &all_full);
            const auto differ = [](const Capture& a, const Capture& b) {
                if (a.rgba.size() != b.rgba.size()) return std::size_t(-1);
                std::size_t n = 0;
                for (std::size_t i = 0; i + 3 < a.rgba.size(); i += 4)
                    n += a.rgba[i] != b.rgba[i] || a.rgba[i + 1] != b.rgba[i + 1] || a.rgba[i + 2] != b.rgba[i + 2];
                return n;
            };
            if (drawn)
                std::cout << "CULL_PROBE " << culled.width << 'x' << culled.height << " culled vs unculled " << differ(culled, unculled)
                          << " px, culled vs culled again " << differ(culled, again) << " px, without anti-frustums vs unculled "
                          << differ(no_curtains, unculled) << " px, instances drawn vs culled " << differ(no_actors, culled) << " px, proxy world vs all full detail "
                          << differ(culled, all_full) << " px; living-world instances " << params.actor_instances.size() << '\n';
            if (drawn && differ(culled, all_full)) { // the intended LOD switch, for inspection
                auto base = *pending_screenshot;
                base.replace_extension();
                write_png_rgba(base.string() + ".probe-full-detail.png", all_full.rgba, all_full.width, all_full.height);
            }
            if (drawn) { // where culled and unculled differ (bounding box), for the log
                int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
                for (std::uint32_t y = 0; y < culled.height; ++y)
                    for (std::uint32_t x = 0; x < culled.width; ++x) {
                        const std::size_t i = (std::size_t(y) * culled.width + x) * 4;
                        if (i + 3 < culled.rgba.size() && i + 3 < unculled.rgba.size() &&
                            (culled.rgba[i] != unculled.rgba[i] || culled.rgba[i + 1] != unculled.rgba[i + 1] || culled.rgba[i + 2] != unculled.rgba[i + 2])) {
                            x0 = std::min<int>(x0, int(x)); y0 = std::min<int>(y0, int(y)); x1 = std::max<int>(x1, int(x)); y1 = std::max<int>(y1, int(y));
                        }
                    }
                if (x1 >= 0) {
                    std::cout << "CULL_PROBE differences in x " << x0 << ".." << x1 << " y " << y0 << ".." << y1 << '\n';
                    auto base = *pending_screenshot;
                    base.replace_extension();
                    write_png_rgba(base.string() + ".probe-culled.png", culled.rgba, culled.width, culled.height);
                    write_png_rgba(base.string() + ".probe-unculled.png", unculled.rgba, unculled.width, unculled.height);
                }
            }
        }
        const bool dump_presented = !present_dump.folder.empty();
        if (pending_capture && capture_without_ui && !photo_frame && !presentation_held) { // the scene alone, this frame only
            auto& q = photo_params ? *photo_params : photo_params.emplace(params); // a copy: `params` persists
            q.ui = {};
            q.screen_blur.enabled = false;
        }
        // The renderer takes this frame's posed_board changes in every draw call below; a held presentation draws nothing and keeps them.
        const bool board_taken = (photo_frame && photo_params) || !presentation_held;
        struct TakeBoardChanges { Impl* v; bool taken; ~TakeBoardChanges() { if (taken) { v->board_changes.clear(); v->board_changes_all = false; } } } take_board_changes{this, board_taken};
        if (photo_frame && photo_params) { // ==== skater photo ==== its own off-screen target (TU3 RenderMan +664); nothing presented
            // (photo_params without photo_frame is the Replay Editor's look for this frame: drawn and presented below)
            Capture photo;
            const bool drawn = renderer->draw_offscreen(*photo_params, renderer->render_extent(), photo);
            auto done = std::move(photo_frame->done);
            photo_frame.reset();
            if (dump_presented) { ++present_dump.held; std::cout << "PRESENT_DUMP photo drawn off screen after presented frame " << presented << '\n'; }
            if (drawn && done) done(photo);
        } else if (presentation_held) {
            if (dump_presented) { ++present_dump.held; std::cout << "PRESENT_DUMP held after presented frame " << presented << '\n'; }
        } else if (render_thread_enabled() && !renderer_shared && !pending_screenshot && !pending_capture && !dump_presented && !frame_times && !last_frame) {
            launch_draw(photo_params ? *photo_params : params, tested, on_top); // ==== render thread ====
            ++presented;
            ++fps_frames;
        } else if (renderer->draw_frame(photo_params ? *photo_params : params, pending_screenshot || pending_capture || dump_presented ? &capture : nullptr)) {
            ++presented;
            if (dump_presented) {
                present_dump.frames.emplace_back(presented, capture);
                while (present_dump.frames.size() > present_dump.keep) present_dump.frames.pop_front();
            }
            if (frame_times) { // SKATE3_FRAME_TIMES: presented, interval ms, stream bytes uploaded this frame, streamed MB, loaded Tex cells
                const auto frame_now = std::chrono::steady_clock::now();
                const double ms = frame_times_last == std::chrono::steady_clock::time_point{} ? 0.0 : std::chrono::duration<double, std::milli>(frame_now - frame_times_last).count();
                frame_times_last = frame_now;
                const auto rs = renderer->streamed_texture_stats();
                std::fprintf(frame_times, "%s,%llu,%.3f,%.3f,%llu,%.2f,%zu,%.1f\n", options.map.stem().string().c_str(), static_cast<unsigned long long>(presented), ms, stream_ms,
                             static_cast<unsigned long long>(rs.uploaded_last_frame), rs.streamed_bytes / 1048576.0,
                             world_textures ? world_textures->stats().loaded_cells : std::size_t{0}, (rs.map_texture_bytes + rs.streamed_bytes) / 1048576.0);
                if (presented % 60 == 0) std::fflush(frame_times);
            }
            ++fps_frames;
            if (pending_screenshot) {
                write_png_rgba(*pending_screenshot, capture.rgba, capture.width, capture.height);
                std::cout << "SCREENSHOT " << pending_screenshot->string() << ' ' << capture.width << 'x' << capture.height << '\n';
                pending_screenshot.reset();
            }
            if (pending_capture) { capture_without_ui = false; std::exchange(pending_capture, {})(capture); }
            if (last_frame) window->close();
        }
        params.debug_tested = {};
        params.debug_on_top = {};
        debug.clear();

        if (const double elapsed = std::chrono::duration<double>(now - fps_start).count(); elapsed >= 0.5) {
            fps = static_cast<double>(fps_frames) / elapsed;
            fps_frames = 0;
            fps_start = now;
            if (options.print_fps) {
                std::cout << "FPS " << fps << " camera " << camera.position.x << ',' << camera.position.y << ',' << camera.position.z
                          << " yaw " << camera.yaw << " pitch " << camera.pitch;
                if (extra_actor_frames) std::cout << " actor_skin_ms " << extra_actor_ms / static_cast<double>(extra_actor_frames);
                std::cout << '\n';
            }
            extra_actor_ms = 0.0;
            extra_actor_frames = 0;
            // The title bar: the name, the render resolution and the frame rate only (user, 2026-11-14: "remove basically
            // everything from that top bar keep, res and framerate"). The camera / view state is in --print-fps' console line.
            char title[256];
            std::snprintf(title, sizeof title, "%s | %ux%u | %.0f fps", options.title.c_str(), internal.width, internal.height, fps);
            window->set_title(widen(title));
        }
        return true;
    }

    bool finish() {
        if (open) {
            open = false;
            join_render();
            renderer->wait_idle();
            flush_present_dump();
            std::cout << "SHUTDOWN clean presented=" << presented << " swapchain_recreations=" << renderer->swapchain_recreations()
                      << " validation_messages=" << renderer->validation_messages() << '\n';
        }
        return false;
    }
};

DebugViewer::DebugViewer(const DebugViewerOptions& options) : impl_(std::make_unique<Impl>()) {
    impl_->options = options;
    impl_->low_camera = options.low_camera;
    if(options.low_camera){impl_->follow_id=options.skater_body_id;impl_->last_follow_id=impl_->follow_id;}
    { // HOST diagnostic SKATE3_PRESENT_DUMP=<folder>[,<frames>] (Impl::PresentDump)
        static int viewers = 0;
        impl_->present_dump.scene = viewers++;
        char* v = nullptr; std::size_t n = 0;
        if (_dupenv_s(&v, &n, "SKATE3_PRESENT_DUMP") == 0 && v && *v) {
            std::string s = v;
            if (const auto comma = s.rfind(','); comma != std::string::npos && comma + 1 < s.size() &&
                std::all_of(s.begin() + static_cast<std::ptrdiff_t>(comma) + 1, s.end(), [](char c) { return c >= '0' && c <= '9'; })) {
                impl_->present_dump.keep = std::max<std::size_t>(1, std::stoul(s.substr(comma + 1)));
                s.resize(comma);
            }
            impl_->present_dump.folder = s;
        }
        std::free(v);
    }
    {
        char* v = nullptr; std::size_t n = 0;
        // ==== world streaming ==== per-frame timing log: map viewers only (the host's loading-screen viewer runs beside them), appended
        // (a run can load several maps) with a map column; shared read so the file can be followed while it runs
        if (!options.placeholder_world && _dupenv_s(&v, &n, "SKATE3_FRAME_TIMES") == 0 && v && *v) {
            impl_->frame_times = _wfsopen(skate3::io::long_path(v).c_str(), L"a", _SH_DENYNO);
            if (impl_->frame_times) {
                std::fseek(impl_->frame_times, 0, SEEK_END);
                if (std::ftell(impl_->frame_times) == 0)
                    std::fputs("map,presented,frame_ms,stream_ms,stream_upload_bytes,streamed_mb,tex_cells,texture_gpu_mb\n", impl_->frame_times);
            }
        }
        std::free(v);
    }
    impl_->load();
    if(options.low_camera)std::cout<<"CAMERA LOW (Skate 3 low follow), deck heading body="<<options.board_body_id<<'\n';
}
DebugViewer::~DebugViewer() {
    if (impl_) try { impl_->join_render(); } catch (...) {} // ==== render thread ====
    if (impl_ && impl_->renderer) impl_->finish();
    if (impl_ && impl_->frame_times) { std::fclose(impl_->frame_times); impl_->frame_times = nullptr; }
}
bool DebugViewer::frame() { return impl_->frame(); }
std::shared_ptr<void> DebugViewer::share_window() const { impl_->join_render(); return impl_->window; }
bool DebugViewer::pump_shared_window(const std::shared_ptr<void>& window) { Impl::join_render();
    return window && std::static_pointer_cast<Win32Window>(window)->pump();
}
std::shared_ptr<void> DebugViewer::share_renderer() const { impl_->join_render(); impl_->renderer_shared = true; return impl_->renderer; }
void DebugViewer::prepare_map_pipelines() { impl_->join_render(); if (impl_->renderer) impl_->renderer->prepare_map_pipelines(); }
DebugDraw& DebugViewer::draw() { return impl_->debug; }

bool DebugViewer::publish(const TransformSnapshot& s) {
    if (std::string error = validate_snapshot(s); !error.empty()) {
        if (error != impl_->snapshot_error) std::cerr << "SNAPSHOT rejected: " << error << '\n';
        impl_->snapshot_error = std::move(error);
        return false;
    }
    impl_->snapshot_error.clear();
    impl_->snapshot = s; // value copy; the host keeps ownership of its state
    return true;
}
const std::string& DebugViewer::last_snapshot_error() const { return impl_->snapshot_error; }
void DebugViewer::set_body_shape(std::uint32_t id, BodyShape shape) { impl_->shapes[id] = std::move(shape); }
void DebugViewer::set_body_debug_visible(bool visible) { impl_->body_debug_visible = visible; }
void DebugViewer::set_gizmos_visible(bool visible) { impl_->params.show_gizmos = visible; }
void DebugViewer::set_text_input(bool active) { impl_->text_input = active; impl_->window->set_text_keys(active); }
std::vector<assets::TextKey> DebugViewer::consume_text_keys() { return impl_->window->consume_text_keys(); }
assets::TextClipboard DebugViewer::text_clipboard() { return impl_->window->text_clipboard(); }
void DebugViewer::set_board_trucks_hidden(bool hidden) { impl_->board_trucks_hidden = hidden; }
void DebugViewer::clear_bodies() {
    impl_->snapshot.reset();
    impl_->follow_id.reset();
}
void DebugViewer::follow(std::optional<std::uint32_t> id) {
    impl_->follow_id = id;
    if (!id) impl_->low_camera = false;
    if (id) impl_->last_follow_id = id;
}
void DebugViewer::set_stream_focus(std::optional<std::array<float, 3>> focus) { impl_->stream_focus_override = focus; }
void DebugViewer::set_replay_stream_focus(std::optional<std::array<Vec3, 2>> points) { impl_->replay_stream_focus = points; }
void DebugViewer::set_gameplay_camera(const render::FreeFlyCamera& camera) {
    impl_->gameplay_camera = camera; impl_->host_gameplay_camera = true; impl_->gameplay_camera_previous.reset();
}
void DebugViewer::set_gameplay_camera_previous(const render::FreeFlyCamera& camera) { impl_->gameplay_camera_previous = camera; }
void DebugViewer::set_follow_speed(float speed) { impl_->follow_speed = std::max(0.f, speed); }
void DebugViewer::set_board_steering(std::array<float,2> radians) { impl_->board_steering=radians; }
void DebugViewer::set_board_wobble(float tilt,float squish) { impl_->board_wobble_tilt=tilt;impl_->board_wobble_squish=squish; }
void DebugViewer::set_board_at_rest(bool at_rest) { impl_->board_at_rest=at_rest; }
std::vector<std::string> DebugViewer::character_joint_names() const { return impl_->character ? impl_->character->skin->joint_names : std::vector<std::string>{}; }
std::vector<std::int32_t> DebugViewer::character_joint_parents() const { return impl_->character ? impl_->character->skin->joint_parents : std::vector<std::int32_t>{}; }
std::vector<Mat4> DebugViewer::character_joint_inverse_bind() const {
    if (!impl_->character) return {};
    return {impl_->character->skin->inverse_bind.begin(), impl_->character->skin->inverse_bind.end()};
}
void DebugViewer::set_character_joint_poses(std::vector<Mat4> poses) {
    // Joints added by replace_character after the host read the joint table ride on their nearest ancestor the host posed.
    if (const auto& c = impl_->character; c && !poses.empty() && poses.size() < c->skin->joint_names.size()) {
        const auto posed = poses.size();
        for (std::size_t j = posed; j < c->skin->joint_names.size(); ++j)
            poses.push_back(ride_on_posed_ancestor(c->skin->joint_parents, j, poses, posed));
    }
    impl_->character_poses = std::move(poses);
}
void DebugViewer::set_character_hand_curl(float radians) { impl_->character_hand_curl = radians; }
std::size_t DebugViewer::extra_actor_count() const { return impl_->extra_actors.size() - impl_->options.crowd_actors.size(); }
// Rigid bundles report one pose slot per body ("body0".."bodyN", no parents, identity binds).
std::vector<std::string> DebugViewer::extra_actor_joint_names(std::size_t i) const {
    const auto& model = *impl_->extra_actors.at(i).model;
    if (model.skin) return model.skin->joint_names;
    std::vector<std::string> names(rigid_body_count(model));
    for (std::size_t b = 0; b < names.size(); ++b) names[b] = "body" + std::to_string(b);
    return names;
}
std::vector<std::int32_t> DebugViewer::extra_actor_joint_parents(std::size_t i) const {
    const auto& model = *impl_->extra_actors.at(i).model;
    return model.skin ? model.skin->joint_parents : std::vector<std::int32_t>(rigid_body_count(model), -1);
}
std::vector<Mat4> DebugViewer::extra_actor_inverse_bind(std::size_t i) const {
    const auto& model = *impl_->extra_actors.at(i).model;
    if (!model.skin) return std::vector<Mat4>(rigid_body_count(model), Mat4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    return {model.skin->inverse_bind.begin(), model.skin->inverse_bind.end()};
}
std::array<float, 6> DebugViewer::extra_actor_bind_bounds(std::size_t i) const {
    const auto& model = *impl_->extra_actors.at(i).model;
    if (model.vertices.empty()) return {};
    std::array<float, 6> b{1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f};
    for (const auto& v : model.vertices)
        for (unsigned k = 0; k < 3; ++k) { b[k] = std::min(b[k], v.position[k]); b[3 + k] = std::max(b[3 + k], v.position[k]); }
    return b;
}
void DebugViewer::set_extra_actor_poses(std::size_t i, std::vector<Mat4> poses) {
    auto& actor = impl_->extra_actors.at(i);
    if (poses.empty() && actor.poses.empty()) return; // still hidden: its slice already holds the collapsed vertices
    actor.poses = std::move(poses);
    actor.dirty = true;
}
void DebugViewer::set_cas_graphics(const std::array<render::FrameParams::CasGraphic, 5>& graphics) { impl_->cas_graphics = graphics; }
bool DebugViewer::replace_character(assets::SkaterModel character, std::vector<assets::MaterialMap> maps, std::optional<assets::SkaterModel> board) { impl_->join_render();
    return impl_->replace_character(std::move(character), std::move(maps), std::move(board));
}
DebugViewer::CharacterSwap DebugViewer::load_character_swap(const std::filesystem::path& character, const std::optional<std::filesystem::path>& board,
                                                            const std::optional<std::filesystem::path>& material_maps,
                                                            const std::optional<std::filesystem::path>& native_maps) const {
    // ==== render thread ==== no join: this runs on the pickers' worker threads (Free Play / Swap Skater / Call Skater, Party Play)
    // and reads files alone (load_bundles: any thread); joining from there broke the host's draw order (join_render)
    const auto& o = impl_->options;
    auto b = load_bundles(board, character, material_maps, native_maps, o.world_textures && !model_textures_rgba(), o.game_big_dir);
    if (!b.character) throw std::runtime_error("no character read from " + character.string());
    return CharacterSwap{std::move(*b.character), std::move(b.board), std::move(b.maps)};
}
void DebugViewer::set_shadow_collection(std::string_view name) { impl_->join_render();
    auto& shadows = impl_->retail_shadows;
    if (!shadows) return;
    const auto found = shadows->named.find(name);
    shadows->cascades = found != shadows->named.end() ? found->second : shadows->base;
}
bool DebugViewer::set_character_positions(std::span<const std::array<float, 3>> positions) {
    if (!impl_->character || positions.size() != impl_->character->vertices.size()) return false;
    for (std::size_t i = 0; i < positions.size(); ++i)
        for (unsigned k = 0; k < 3; ++k) impl_->character->vertices[i].position[k] = positions[i][k];
    impl_->cloth_reset = true; // ==== cloth / hair ==== new body shape: the particles start again from their drivers
    return true;
}
void DebugViewer::set_extra_actor_look(std::size_t i, const std::array<float, 3>& red, const std::array<float, 3>& blue, float opacity) { impl_->join_render();
    const auto& actor = impl_->extra_actors.at(i);
    // An instance that is not drawn (no pose) leaves the bundle's shared look alone: a hidden sign-up / far pedestrian of the
    // same model wrote opacity 0 over the one on screen (user play 2026-11-20: the First Thrasher Photo photographer drew
    // only his shadow; two Attiba sign-ups share his model).
    if (actor.poses.empty()) return;
    const auto slot = actor.slot;
    if (slot) impl_->actor_looks[slot - 1] = {red[0], red[1], red[2], 0.f, blue[0], blue[1], blue[2], 0.f, opacity, 0.f, 0.f, 0.f};
}
const std::vector<Mat4>& DebugViewer::extra_actor_poses(std::size_t i) const { return impl_->extra_actors.at(i).poses; }
std::vector<std::array<float, 12>> DebugViewer::extra_actor_looks() const { impl_->join_render(); return impl_->actor_looks; }
void DebugViewer::set_extra_actor_looks(const std::vector<std::array<float, 12>>& looks) { impl_->join_render();
    if (looks.size() == impl_->actor_looks.size()) impl_->actor_looks = looks;
}
std::optional<float> DebugViewer::character_pose_min_y(const std::vector<Mat4>& poses) const {
    if(!impl_->character||poses.size()!=impl_->character->skin->joint_names.size())return {};
    const auto vertices=skin_character_vertices(*impl_->character,poses);
    std::optional<float> minimum;
    for(const auto& vertex:vertices)if(!minimum||vertex.position[1]<*minimum)minimum=vertex.position[1];
    return minimum;
}
std::optional<float> DebugViewer::board_pose_min_y(const TransformSnapshot& snapshot) const {
    if(!impl_->rigid_board)return {};
    std::array<Mat4,7> poses;
    const Mat4 identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    for(std::size_t i=0;i<7;++i){
        const auto id=impl_->options.board_part_body_ids[i];
        const auto part=std::find_if(snapshot.bodies.begin(),snapshot.bodies.end(),[&](const auto& b){return b.stable_id==id;});
        if(part==snapshot.bodies.end())return {};
        poses[i]=skater_view_projection(identity,*part,snapshot.conventions.quaternion_order,1.f);
    }
    if(impl_->rigid_board->board_rig)poses=board_skin_poses(*impl_->rigid_board->board_rig,poses,impl_->options.board_truck_frames,impl_->options.board_truck_rest_height,impl_->board_steering,0.f,0.f);
    else for(std::size_t i=0;i<7;++i)poses[i]=multiply(poses[i],impl_->options.board_inverse_rest[i]);
    const auto vertices=skin_rigid_vertices(*impl_->rigid_board,poses);std::optional<float> minimum;
    for(const auto& vertex:vertices)if(!minimum||vertex.position[1]<*minimum)minimum=vertex.position[1];
    return minimum;
}
std::optional<Mat4> DebugViewer::board_root_bind() const {
    if(!impl_->rigid_board||!impl_->rigid_board->board_rig)return {};
    return impl_->rigid_board->board_rig->bind[6];
}
std::optional<std::uint32_t> DebugViewer::followed() const { return impl_->follow_id; }
const FreeFlyCamera& DebugViewer::camera() const { return impl_->camera; }
void DebugViewer::set_camera(const FreeFlyCamera& c) { impl_->camera = c; }
const CollisionWorld& DebugViewer::collision() const { return *impl_->world; }
void DebugViewer::set_dynamic_props(std::span<const assets::SkateVertex> v, std::span<const std::uint32_t> i, std::size_t casters) { impl_->join_render();
    impl_->renderer->upload_dynamic_props(v, i, casters, std::exchange(impl_->pending_prop_ranges, render::DynamicPropRanges{}));
}
void DebugViewer::set_dynamic_prop_ranges(const render::DynamicPropRanges& r) { impl_->join_render(); impl_->pending_prop_ranges = r; }
bool DebugViewer::update_dynamic_prop_vertices(std::uint32_t first, std::span<const assets::SkateVertex> v) { impl_->join_render(); return impl_->renderer->update_dynamic_prop_vertices(first, v); }
void DebugViewer::set_park_items(const render::FrameParams::ParkItems& items) { impl_->park_items = items; }
void DebugViewer::set_world_skatepark(bool skatepark) { impl_->world_skatepark = skatepark; }
void DebugViewer::hold_collision_changes(std::function<void()> wait) { impl_->collision_readers.push_back(std::move(wait)); }
void DebugViewer::set_dynamic_collision(std::vector<Triangle> t, std::vector<std::pair<std::uint32_t, std::uint32_t>> bodies) { impl_->wait_collision_readers(); impl_->world->set_dynamic(std::move(t), std::move(bodies)); }
void DebugViewer::set_dynamic_collision(std::vector<Triangle> t, std::vector<std::pair<std::uint32_t, std::uint32_t>> bodies, const CollisionWorld::PrebuiltTree* prebuilt) {
    impl_->wait_collision_readers(); impl_->world->set_dynamic(std::move(t), std::move(bodies), prebuilt); }
bool DebugViewer::move_dynamic_collision(std::uint32_t first, std::span<const Triangle> t) { impl_->wait_collision_readers(); return impl_->world->move_dynamic(first, t); }
const assets::SkateMap* DebugViewer::park_model(std::uint64_t arena) const {
    const auto it = impl_->park_models.find(arena);
    return it == impl_->park_models.end() ? nullptr : &it->second;
}
std::optional<std::uint32_t> DebugViewer::park_material_base(std::uint64_t arena) const {
    const auto it = impl_->park_material_bases.find(arena);
    return it == impl_->park_material_bases.end() ? std::nullopt : std::optional<std::uint32_t>(it->second);
}
std::array<float, 2> DebugViewer::park_tint_uv(std::array<float, 3> tint) {
    const auto byte = [](float v) { return std::round(std::clamp(v, 0.f, 1.f) * 255.f); };
    return {byte(tint[0]) + 256.f * byte(tint[1]), byte(tint[2])};
}
const DebugViewer::MissionHull* DebugViewer::mission_hull(std::string_view group) const {
    const auto it = impl_->mission_hulls.find(group);
    return it == impl_->mission_hulls.end() ? nullptr : &it->second;
}
std::optional<std::uint32_t> DebugViewer::dropper_material_base(const std::string& name) const {
    const auto it = impl_->dropper_material_bases.find(name);
    return it == impl_->dropper_material_bases.end() ? std::nullopt : std::optional<std::uint32_t>(it->second);
}
const std::vector<assets::SkateRail>& DebugViewer::map_rails() const { return impl_->map_rails; }
const std::vector<assets::SkateExtension>& DebugViewer::map_grind_extensions() const { return impl_->map_grind_extensions; }
bool DebugViewer::key_pressed(int vk) const { return impl_->window->key_pressed(vk); }
bool DebugViewer::key_down(int vk) const { return impl_->window->key_down(vk); }
void DebugViewer::set_status(std::string s) { impl_->status = std::move(s); }
void DebugViewer::set_presentation_clock(std::uint32_t frame, float fraction) { impl_->presentation_clock = std::pair{frame, fraction}; }
void DebugViewer::set_user_exposure(float scale) { if (std::isfinite(scale) && scale > 0.f) impl_->params.user_exposure = scale; }
void DebugViewer::set_killed_it_effect(const std::array<std::array<float, 4>, 3>& rows, float mix) {
    impl_->params.killed_it_rows = rows;
    impl_->params.killed_it_mix = std::isfinite(mix) ? std::clamp(mix, 0.f, 1.f) : 0.f;
}
void DebugViewer::upload_ui_textures(std::span<const assets::SkateTexture> textures) { impl_->join_render(); impl_->renderer->upload_ui_textures(textures); }
void DebugViewer::set_screen_blur(const render::ScreenBlur& blur) { impl_->screen_blur = blur; }
void DebugViewer::set_world_ribbons(std::vector<RibbonVertex> vertices, std::vector<RibbonBatch> batches) { impl_->ribbon_vertices = std::move(vertices); impl_->ribbon_batches = std::move(batches); }
void DebugViewer::set_particles(std::vector<RibbonVertex> vertices, std::vector<RibbonBatch> batches) { impl_->particle_vertices = std::move(vertices); impl_->particle_batches = std::move(batches); }
void DebugViewer::set_park_gizmo(std::vector<RibbonVertex> vertices) { impl_->park_gizmo = std::move(vertices); }
void DebugViewer::set_ribbon_splines(std::vector<SplineBlock> blocks) { impl_->ribbon_splines = std::move(blocks); }
void DebugViewer::set_park_labels(std::vector<LabelVertex> vertices) { impl_->park_labels = std::move(vertices); }
void DebugViewer::set_ui_frame(std::vector<UiVertex> vertices, std::vector<UiBatch> batches) { impl_->ui_vertices = std::move(vertices); impl_->ui_batches = std::move(batches); }
void DebugViewer::set_preview_visible(bool value){impl_->preview_visible=value;}
bool DebugViewer::character_pose_ready() const {return !impl_->character || impl_->character_poses.size()==impl_->character->skin->joint_names.size();}
std::optional<RayHit> DebugViewer::last_pick() const { return impl_->pick; }
void DebugViewer::request_screenshot(std::filesystem::path p) { impl_->pending_screenshot = std::move(p); }
void DebugViewer::request_capture(std::function<void(const render::Capture&)> done, bool without_ui) {
    impl_->pending_capture = std::move(done);
    impl_->capture_without_ui = without_ui;
}
void DebugViewer::set_photo_frame(std::optional<PhotoFrame> photo) { impl_->photo_frame = std::move(photo); } // ==== skater photo ====
void DebugViewer::set_replay_look(std::optional<ReplayLook> look) { impl_->replay_look = std::move(look); } // ==== replay-camera-menu ====
void DebugViewer::set_cameraman(bool on) { impl_->cameraman = on; } // ==== cameraman ====
void DebugViewer::set_zombie_look(bool on) { impl_->zombie_look = on; } // ==== cheat codes ====
void DebugViewer::set_hom_bail(std::optional<HomBail> bail) { impl_->hom_bail = std::move(bail); } // ==== Hall of Meat ====
void DebugViewer::set_hom_skeleton(std::shared_ptr<const assets::SkaterModel> model, std::uint32_t texture) {
    if (model && (!model->skin || !model->native_frames)) throw std::invalid_argument("Hall of Meat bones without a native skin");
    impl_->hom_skeleton = std::move(model);
    impl_->hom_skeleton_texture = texture;
    impl_->hom_joint_map.clear();
}
void DebugViewer::set_presentation_held(bool held) { impl_->presentation_held = held; }
float DebugViewer::render_aspect() const { impl_->join_render();
    const auto e = impl_->renderer->render_extent();
    return e.height ? static_cast<float>(e.width) / static_cast<float>(e.height) : 16.f / 9.f;
}
void DebugViewer::update_ui_texture(std::uint32_t slot, const assets::SkateTexture& texture) { impl_->join_render(); impl_->renderer->update_ui_texture(slot, texture); }
void DebugViewer::request_close() { impl_->join_render(); impl_->window->close(); }
std::uint64_t DebugViewer::presented_frames() const { return impl_->presented; }
std::uint64_t DebugViewer::validation_messages() const { impl_->join_render(); return impl_->renderer->validation_messages(); }

} // namespace skate3::viewer

