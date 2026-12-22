#pragma once
// ==== missions ==== a challenge's recorded AI lines, read straight from the user's retail data (no prepared file).
//
// RECOVERED (TU3; research/FTL_LEADER.md): challenge AI lines are `content\aipaths\AIPATH_Challenge_<challenge>.rx2`
// (824597B8 loads them as AIPathID class 1 "challenge" paths into Sk8::AIPath::PathManager). The retail files sit in
// data/big/miscload.big as data/content/aipaths/AIPATH_Challenge_ch_<mission id>.rx2. Each is an RW4 arena (big endian:
// record count at 0x20, directory offset at 0x30, 24-byte entries (offset, ?, size, ?, ?, type id)) holding one
// pegasus::tAIPathData record (type 0x00EB0014), the same layout as the district Sim streams (the full format is in the
// tools/livingworld/aipath_data.py docstring: 96-byte paths, 44-byte nodes, 40-byte ext nodes, relative pointers).
//
// INFERRED (data shape, ftl_univ_02 / ftl_univ_01 / ftl_indu_*): a challenge's paths carry no branch tables; each path
// starts within centimetres of another's last node, so they form one chain. The route is that chain from its head (the
// path no other path feeds); PathController::FindNewPath 8246C7F8 at a line's end picks the line with a node near the
// skater, which on this data is the next link. The trick class of the nodes (TU3 scorable table) is not read here, so a
// leader's tricks are not animated (PROVISIONAL; the ambient lines get it from tools/livingworld/pack_aipaths.py).
#include "living_world.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/big_archive.hpp"

#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <unordered_map>

namespace skate3::viewer::living_world {

struct ChallengeLines {
    std::string entry;                 // the archive entry
    AiPaths lines;                     // every path of the record, in record order
    std::vector<std::uint16_t> serials; // AIPathID serial (bytes 14..15) of each path
    std::vector<std::uint64_t> masks;   // the skater profiles that may use each path (+0x48, tested by TU3 82456970)
    std::vector<std::size_t> route;    // the chain, head first (indices into lines.paths)
    // ==== career story ==== every chain (one per un-fed head), longest first: each opponent of a race takes one (which path TU3
    // gives which racer is not recovered: AI.FilterPaths / the PathManager skater mask).
    std::vector<std::vector<std::size_t>> routes;
};

namespace challenge_lines_detail {
inline std::uint32_t be32(const std::vector<std::uint8_t>& b, std::size_t at) {
    if (at + 4 > b.size()) throw std::runtime_error("challenge AI lines: read outside the arena");
    return (std::uint32_t{b[at]} << 24) | (std::uint32_t{b[at + 1]} << 16) | (std::uint32_t{b[at + 2]} << 8) | b[at + 3];
}
inline float bef(const std::vector<std::uint8_t>& b, std::size_t at) { return std::bit_cast<float>(be32(b, at)); }
// CompressedQuaternion (TU3 82459BF0): q_i = byte_i / 127.5 - 1, normalised; (x, y, z, w).
inline std::array<float, 4> quat(const std::vector<std::uint8_t>& b, std::size_t at) {
    std::array<float, 4> q{};
    float n = 0.f;
    for (unsigned k = 0; k < 4; ++k) { q[k] = static_cast<float>(b.at(at + k)) * (1.f / 127.5f) - 1.f; n += q[k] * q[k]; }
    n = n > 0.f ? 1.f / std::sqrt(n) : 1.f;
    for (auto& v : q) v *= n;
    return q;
}
} // namespace challenge_lines_detail

// nullopt when the archive has no AI lines for this challenge (most challenge types have none).
inline std::optional<ChallengeLines> load_challenge_lines(const std::filesystem::path& big_dir, std::string_view challenge) {
    using namespace challenge_lines_detail;
    const assets::BigArchive archive(big_dir / "miscload.big");
    ChallengeLines out;
    out.entry = "data/content/aipaths/AIPATH_Challenge_ch_" + std::string(challenge) + ".rx2";
    const auto* entry = archive.find(out.entry);
    if (!entry) return std::nullopt;
    const auto arena = archive.read(*entry);
    const std::uint32_t count = be32(arena, 0x20), directory = be32(arena, 0x30);
    std::size_t record = 0, record_size = 0;
    for (std::uint32_t i = 0; i < count; ++i)
        if (be32(arena, directory + 24 * i + 20) == 0x00EB0014u) { record = be32(arena, directory + 24 * i); record_size = be32(arena, directory + 24 * i + 8); break; }
    if (!record_size || record + record_size > arena.size()) throw std::runtime_error("challenge AI lines: no tAIPathData record in " + out.entry);
    const std::uint32_t path_count = be32(arena, record), paths = static_cast<std::uint32_t>(record) + be32(arena, record + 4);
    out.lines.paths.resize(path_count);
    for (std::uint32_t pi = 0; pi < path_count; ++pi) {
        const std::size_t pb = paths + 96u * pi;
        auto& p = out.lines.paths[pi];
        for (unsigned k = 0; k < 3; ++k) { p.aabb_min[k] = bef(arena, pb + 4 * k); p.aabb_max[k] = bef(arena, pb + 16 + 4 * k); }
        out.serials.push_back(static_cast<std::uint16_t>((arena.at(pb + 32 + 14) << 8) | arena.at(pb + 32 + 15)));
        out.masks.push_back((std::uint64_t{be32(arena, pb + 0x48)} << 32) | be32(arena, pb + 0x4C));
        const std::size_t nodes = pb + be32(arena, pb + 0x30);
        const std::uint32_t node_count = be32(arena, pb + 0x34);
        float t = 0.f;
        for (std::uint32_t ni = 0; ni < node_count; ++ni) {
            const std::size_t nb = nodes + 44u * ni;
            AiPathNode n;
            for (unsigned k = 0; k < 3; ++k) { n.position[k] = bef(arena, nb + 4 * k); n.velocity[k] = bef(arena, nb + 12 + 4 * k); }
            n.board = quat(arena, nb + 24);
            n.skater = quat(arena, nb + 28);
            const std::uint32_t ext = be32(arena, nb + 32);
            n.frames = arena.at(nb + 36);
            n.width = static_cast<std::uint16_t>(arena.at(nb + 37) | (arena.at(nb + 38) << 8)); // width_left | width_right << 8 (1/50 m each)
            n.event = arena.at(nb + 39);
            n.flags = arena.at(nb + 40);
            if (ext) n.trick = static_cast<std::int16_t>((arena.at(nb + ext + 36) << 8) | arena.at(nb + ext + 37));
            t += static_cast<float>(n.frames) / 60.f;
            p.nodes.push_back(n);
            p.time.push_back(t);
        }
    }
    // The chain: a link's first node lies on another path's last node. TU3's FindNewPath (8246C7F8) searches the paths within the
    // ai_skater path search radius of 4 m (LIVING_WORLD.md R7); the retail challenge files' joins are up to ~3 m apart (ftl_indu_01 2.3-2.8 m,
    // ftl_dwtn_01 up to ~3.7 m), so the earlier 2 m threshold split those routes (indu_01 played 1 of 7 paths, dwtn_01 had 7 heads;
    // research/follow_mission_animation/21 L-16). The nearest unused path within the radius is taken, every un-fed head is tried and the
    // longest chain wins (ftl_indu_02's extra paths belong to another skater profile: skater mask, PathManager 82456970).
    constexpr float join_radius = 4.f;
    const auto gap2 = [&](std::size_t from, std::size_t to) {
        const auto& a = out.lines.paths[from].nodes.back().position;
        const auto& b = out.lines.paths[to].nodes.front().position;
        const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
        return dx * dx + dy * dy + dz * dz;
    };
    const auto joined = [&](std::size_t from, std::size_t to) { return gap2(from, to) < join_radius * join_radius; };
    const auto usable = [&](std::size_t i) { return out.lines.paths[i].nodes.size() >= 2; };
    const auto chain_from = [&](std::size_t head) {
        std::vector<std::size_t> chain;
        std::vector<bool> used(path_count, false);
        for (std::optional<std::size_t> at = head; at;) {
            chain.push_back(*at);
            used[*at] = true;
            std::optional<std::size_t> next;
            float best = 0.f;
            for (std::size_t j = 0; j < path_count; ++j)
                if (!used[j] && usable(j) && joined(*at, j) && (!next || gap2(*at, j) < best)) { next = j; best = gap2(*at, j); }
            at = next;
        }
        return chain;
    };
    float best_seconds = -1.f;
    std::vector<std::pair<float, std::vector<std::size_t>>> chains;
    for (std::size_t i = 0; i < path_count; ++i) {
        if (!usable(i)) continue;
        bool fed = false;
        for (std::size_t j = 0; j < path_count; ++j) fed = fed || (j != i && usable(j) && joined(j, i));
        if (fed) continue;
        auto chain = chain_from(i);
        float seconds = 0.f;
        for (const auto k : chain) seconds += out.lines.paths[k].seconds();
        chains.emplace_back(seconds, chain);
        if (seconds > best_seconds) { best_seconds = seconds; out.route = std::move(chain); }
    }
    // ==== career story ==== a file whose paths all feed one another has no head (1up_univ_01: the pro's lines end near one
    // another's starts, so the search above found no route and the pro never rode): each path is then a route of its own
    // (HOST: a 1-Up line = one recorded path; which line TU3's FindNewPath gives the pro each turn is not recovered).
    if (chains.empty())
        for (std::size_t i = 0; i < path_count; ++i)
            if (usable(i)) {
                chains.emplace_back(out.lines.paths[i].seconds(), std::vector<std::size_t>{i});
                if (out.lines.paths[i].seconds() > best_seconds) { best_seconds = out.lines.paths[i].seconds(); out.route = {i}; }
            }
    std::stable_sort(chains.begin(), chains.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (auto& chain : chains) out.routes.push_back(std::move(chain.second));
    return out;
}

// The line of the challenge's other skater (ftl_indu_02's Deerman, whose paths carry a mask of his own): from the path that begins
// nearest to his start slot on to the least ridden path in reach, for `seconds`, since such a file's paths are a loop (one way back,
// three ways up). Empty when every path is the leader's. HOST order: TU3's PickBestPath 8246C1C8 takes the lowest of 573 x the turn in
// radians + a random 0..400 (its terms for other skaters and the player hang on a manager flag, +608), and refuses a turn over
// 50 degrees. How he turns round at the end of these paths (they end facing away from the next one) is not recovered.
inline std::vector<std::size_t> other_skater_route(const ChallengeLines& c, const std::array<float, 16>& slot, float seconds = 600.f) {
    std::vector<std::size_t> route;
    if (c.route.empty()) return route;
    std::array<float, 3> at{slot[12], slot[13], slot[14]};
    float reach = std::numeric_limits<float>::max(), ridden = 0.f;
    std::vector<int> uses(c.lines.paths.size());
    while (ridden < seconds) {
        std::optional<std::size_t> next;
        float best = reach;
        for (std::size_t i = 0; i < uses.size(); ++i) {
            const auto& p = c.lines.paths[i];
            if ((c.masks[i] & c.masks[c.route.front()]) != 0 || p.nodes.size() < 2 || p.seconds() <= 0.f || (!route.empty() && route.back() == i)) continue;
            const auto& h = p.nodes.front().position;
            const float dx = h[0] - at[0], dy = h[1] - at[1], dz = h[2] - at[2], d = dx * dx + dy * dy + dz * dz;
            if (d < reach && (!next || uses[i] < uses[*next] || (uses[i] == uses[*next] && d < best))) { next = i; best = d; }
        }
        if (!next) break;
        route.push_back(*next);
        ++uses[*next];
        ridden += c.lines.paths[*next].seconds();
        at = c.lines.paths[*next].nodes.back().position;
        reach = 16.f; // FindNewPath's 4 m
    }
    return route;
}

// The TU3 scorable table (332 x 24 bytes at 0x820862A8: u32 id, +12 category, +16 class, +20 name pointer), RECOVERED
// (tools/livingworld/aipath_data.py load_scorables), read from the user's TU3 image (the game maps default.xex + TU3 at
// run time, retail_tu3.cpp). Empty when the image does not hold the table.
struct Scorable { std::uint32_t category = 0, cls = 0; std::string name; };
inline std::unordered_map<int, Scorable> load_scorables(std::span<const std::uint8_t> d) {
    std::unordered_map<int, Scorable> out;
    constexpr std::uint32_t base = 0x82000000u, table = 0x820862A8u;
    const auto u32 = [&](std::uint32_t a) -> std::optional<std::uint32_t> {
        if (a < base || a - base + 4 > d.size()) return std::nullopt;
        const auto i = a - base;
        return (std::uint32_t{d[i]} << 24) | (std::uint32_t{d[i + 1]} << 16) | (std::uint32_t{d[i + 2]} << 8) | d[i + 3];
    };
    for (std::uint32_t k = 0; k < 332; ++k) {
        const std::uint32_t e = table + 24 * k;
        const auto id = u32(e), category = u32(e + 12), cls = u32(e + 16), name = u32(e + 20);
        if (!id || *id != k || !category || !cls || !name) return {}; // not this image's layout
        Scorable s{*category, *cls, {}};
        for (std::uint32_t a = *name; a >= base && a - base < d.size() && d[a - base]; ++a) s.name.push_back(static_cast<char>(d[a - base]));
        out[static_cast<int>(k)] = std::move(s);
    }
    return out;
}
// The same from an image file (research tools and tests). Empty when the file is missing.
inline std::unordered_map<int, Scorable> load_scorables(const std::filesystem::path& image) {
    skate3::io::ifstream in(image, std::ios::binary);
    if (!in) return {};
    const std::vector<std::uint8_t> d = skate3::io::read_rest(in);
    return load_scorables(std::span<const std::uint8_t>(d));
}
// Each node's trick class / variant from its scorable (the rules of tools/livingworld/pack_aipaths.py trick_bytes).
inline std::size_t apply_scorables(ChallengeLines& lines, const std::unordered_map<int, Scorable>& scorables) {
    std::size_t resolved = 0;
    for (auto& p : lines.lines.paths)
        for (auto& n : p.nodes) {
            if (n.trick < 0) continue;
            const auto i = scorables.find(n.trick);
            if (i == scorables.end()) continue;
            const auto& name = i->second.name;
            n.trick_class = static_cast<std::uint8_t>(i->second.cls & 0xFF);
            n.trick_variant = name == "nollie" || name.rfind("n_", 0) == 0 ? 0x80 : 0;
            if (n.trick_class == 4) {
                static constexpr std::pair<const char*, int> kinds[]{{"gnd_", 127}, {"seatbelt", 6}, {"stale", 5}, {"tail", 4}, {"nose", 3}, {"mute", 2}, {"fs", 1}, {"bs", 0}};
                for (const auto& [prefix, kind] : kinds)
                    if (name.rfind(prefix, 0) == 0 || name.find(prefix) != std::string::npos) { n.trick_variant |= static_cast<std::uint8_t>(kind); break; }
            }
            ++resolved;
        }
    return resolved;
}

} // namespace skate3::viewer::living_world
