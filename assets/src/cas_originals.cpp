// SPDX-License-Identifier: GPL-3.0-only
// See cas_originals.hpp.
#include "skate3/assets/cas_originals.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/xenos_texture.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <mutex>
#include <set>
#include <span>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <map>
#include <tuple>

namespace skate3::assets {
namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The cas_db channel a bundle texture was taken from: the albedo (kind 0 here) and kind 5 the diffuse, 6 normal, 7 specular, 8
// alpha, 9 decal. Kinds 1 / 2 / 3 (the HOST normal / specular / params maps of skater-materials.s3matx: derived, none matches
// a game texture), 4 (native bank) and 10 (blank decal2) are not game textures.
const char* channel_of(std::uint32_t kind) {
    switch (kind) {
    case 0: case 5: return "diffuse";
    case 6: return "normal";
    case 7: return "specular";
    case 8: return "alpha";
    case 9: return "decal";
    default: return nullptr;
    }
}

// The slot of a bundle material: "Retail_<slot>" (CAS, pros, AI skaters) or "<slot>:<type>" (the living-world converters).
std::string slot_of(std::string_view material) {
    std::string slot(material);
    if (slot.starts_with("Retail_")) slot = slot.substr(7);
    if (const auto colon = slot.find(':'); colon != std::string::npos) slot = slot.substr(0, colon);
    return lower(slot);
}

// The first block and the middle block of the candidate's level 0 against the bundle's texels there.
bool blocks_match(std::span<const std::uint8_t> rx2, const Rx2Texture& tx, const SkateTexture& t) {
    try {
        const auto first = decode_xenos_block(rx2, tx, 0, 0);
        std::uint32_t d = 1;
        while (std::size_t(d) * d * 4 < first.size()) ++d;
        const std::uint32_t wb = (t.width + d - 1) / d, hb = (t.height + d - 1) / d;
        const std::array<std::array<std::uint32_t, 2>, 2> probes{{{0, 0}, {wb / 2, hb / 2}}};
        for (const auto& [bx, by] : probes) {
            const auto px = (bx == 0 && by == 0) ? first : decode_xenos_block(rx2, tx, bx, by);
            for (std::uint32_t y = 0; y < d; ++y)
                for (std::uint32_t x = 0; x < d; ++x) {
                    const std::uint32_t X = bx * d + x, Y = by * d + y;
                    if (X >= t.width || Y >= t.height) continue;
                    if (std::memcmp(px.data() + (std::size_t(y) * d + x) * 4, t.rgba.data() + (std::size_t(Y) * t.width + X) * 4, 4) != 0) return false;
                }
        }
        return true;
    } catch (const std::exception&) { return false; }
}

struct Job { SkateTexture* texture; std::string material; const char* channel; std::vector<std::uint64_t> ids; };

// The bundle textures with a game channel (albedo per material, then the maps), each with the candidates `candidates_for` gives.
std::vector<Job> make_jobs(SkaterModel* model, std::vector<MaterialMap>* maps,
                           const std::function<std::vector<std::uint64_t>(const SkateTexture&, std::string_view material, const char* channel)>& candidates_for) {
    std::vector<Job> jobs;
    const auto add = [&](SkateTexture& t, std::string_view material, std::uint32_t kind) {
        const char* channel = channel_of(kind);
        if (!channel || t.original || t.width <= 1 || t.height <= 1 || t.rgba.size() != std::size_t(t.width) * t.height * 4) return;
        jobs.push_back({&t, std::string(material), channel, candidates_for(t, material, channel)});
    };
    if (model)
        for (const auto& m : model->materials)
            if (m.albedo && m.albedo <= model->textures.size()) add(model->textures[m.albedo - 1], m.name, 0);
    if (maps)
        for (auto& m : *maps) add(m.texture, m.material, m.kind);
    return jobs;
}

// ==== loading times ==== The match of one bundle texture is a pure function of the sources, its slot / channel / name (the
// candidates) and its level-0 RGBA (the comparison): every scene load (the character-creator set, each district return, each
// rebuilt skater) matched the same character and material maps again (0.45 - 1.4 s a load, 852 - 1388 candidate files). The
// result (the original, or none) is kept per process, keyed by the sources' identity, the job's candidate inputs and two
// independent 64-bit hashes of the RGBA; a later load with the same texture takes it without reading a candidate. HOST: the same
// originals are attached as the search attaches them (the search's first match in candidate order is deterministic).
struct MatchKey {
    std::string scope, material, channel, name;
    std::uint32_t width = 0, height = 0;
    std::uint64_t h1 = 0, h2 = 0;
    bool operator<(const MatchKey& o) const {
        return std::tie(scope, material, channel, name, width, height, h1, h2) < std::tie(o.scope, o.material, o.channel, o.name, o.width, o.height, o.h1, o.h2);
    }
};
struct MatchMemo {
    std::mutex mutex;
    std::map<MatchKey, std::shared_ptr<const GpuTexture>> results; // null: no original (the texture keeps its RGBA)
    std::uint64_t original_bytes = 0;
};
MatchMemo& match_memo() { static MatchMemo memo; return memo; }
constexpr std::uint64_t match_memo_limit = 1024ull << 20; // stored bytes of the originals kept; past it the memo starts again

std::pair<std::uint64_t, std::uint64_t> rgba_hashes(const std::vector<std::uint8_t>& rgba) {
    std::uint64_t a = 14695981039346656037ull, b = 0x9E3779B97F4A7C15ull ^ rgba.size();
    std::size_t i = 0;
    for (; i + 8 <= rgba.size(); i += 8) {
        std::uint64_t w;
        std::memcpy(&w, rgba.data() + i, 8);
        a = (a ^ w) * 1099511628211ull;
        b = (b + w) * 0xC2B2AE3D27D4EB4Full;
        b ^= b >> 29;
    }
    for (; i < rgba.size(); ++i) { a = (a ^ rgba[i]) * 1099511628211ull; b = (b + rgba[i]) * 0xC2B2AE3D27D4EB4Full; }
    return {a, b};
}

// Matches the jobs on worker threads: a candidate is read at most once per job and skipped once its sizes are known not to fit,
// two blocks are compared before the full level-0 comparison. `scope` (non-empty): the sources' identity for the match memo.
void run_jobs(std::vector<Job>& jobs, const std::function<std::optional<std::vector<std::uint8_t>>(std::uint64_t)>& read, CasOriginalStats& st,
              const std::string& scope = {}) {
    st.textures += jobs.size();
    std::vector<MatchKey> keys;
    if (!scope.empty()) { // ==== loading times ==== textures matched (or not) by an earlier load of this process
        auto& memo = match_memo();
        std::vector<Job> searched;
        std::vector<MatchKey> searched_keys;
        std::lock_guard lock(memo.mutex);
        for (auto& job : jobs) {
            SkateTexture& t = *job.texture;
            const auto [h1, h2] = rgba_hashes(t.rgba);
            MatchKey key{scope, job.material, job.channel, t.name, t.width, t.height, h1, h2};
            const auto found = memo.results.find(key);
            if (found == memo.results.end()) { searched.push_back(std::move(job)); searched_keys.push_back(std::move(key)); continue; }
            ++st.memo;
            if (!found->second) {
                st.unmatched.push_back(job.material + " " + job.channel + " " + std::to_string(t.width) + "x" + std::to_string(t.height));
                continue;
            }
            ++st.matched;
            st.rgba_bytes += t.rgba.size();
            st.original_bytes += found->second->data.size();
            t.original = found->second;
            t.rgba.clear();
            t.rgba.shrink_to_fit();
        }
        jobs = std::move(searched);
        keys = std::move(searched_keys);
    }
    std::mutex mutex; // guards `sizes` and the stats
    std::unordered_map<std::uint64_t, std::vector<std::array<std::uint32_t, 2>>> sizes; // candidate -> its 2D textures' sizes
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t j; (j = next++) < jobs.size();) {
            Job& job = jobs[j];
            SkateTexture& t = *job.texture;
            const std::array<std::uint32_t, 2> want{t.width, t.height};
            bool found = false;
            for (const auto id : job.ids) {
                {
                    std::lock_guard lock(mutex);
                    if (const auto known = sizes.find(id); known != sizes.end() &&
                        std::find(known->second.begin(), known->second.end(), want) == known->second.end()) continue;
                }
                const auto bytes = read(id);
                if (!bytes) { std::lock_guard lock(mutex); sizes[id]; continue; }
                Rx2Arena arena;
                try { arena = parse_rx2(*bytes); } catch (const std::exception&) { std::lock_guard lock(mutex); sizes[id]; continue; }
                {
                    std::lock_guard lock(mutex);
                    auto& dims = sizes[id];
                    if (dims.empty()) {
                        ++st.candidates;
                        for (const auto& tx : arena.textures) if (tx.dimension != 3) dims.push_back({tx.width, tx.height});
                    }
                }
                for (const auto& tx : arena.textures) {
                    if (tx.dimension == 3 || tx.width != t.width || tx.height != t.height) continue;
                    if (!blocks_match(*bytes, tx, t)) continue; // two blocks first: most candidates differ there
                    try {
                        auto g = std::make_shared<GpuTexture>(extract_xenos_texture(*bytes, tx));
                        const bool same = decode_texture_level(*g, 0) == t.rgba;
                        std::lock_guard lock(mutex);
                        ++st.decoded;
                        if (!same) continue;
                        ++st.matched;
                        st.rgba_bytes += t.rgba.size();
                        st.original_bytes += g->data.size();
                        t.original = std::move(g);
                        t.rgba.clear();
                        t.rgba.shrink_to_fit();
                        found = true;
                        break;
                    } catch (const std::exception&) {}
                }
                if (found) break;
            }
            if (!found) {
                std::lock_guard lock(mutex);
                st.unmatched.push_back(job.material + " " + job.channel + " " + std::to_string(want[0]) + "x" + std::to_string(want[1]));
            }
        }
    };
    const unsigned n = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned k = 1; k < n && k < jobs.size(); ++k) pool.emplace_back(work);
    work();
    for (auto& th : pool) th.join();
    if (!keys.empty()) {
        auto& memo = match_memo();
        std::lock_guard lock(memo.mutex);
        for (std::size_t j = 0; j < jobs.size(); ++j) {
            const auto& original = jobs[j].texture->original;
            if (original) memo.original_bytes += original->data.size();
            memo.results[std::move(keys[j])] = original;
        }
        if (memo.original_bytes > match_memo_limit) { memo.results.clear(); memo.original_bytes = 0; }
    }
    std::sort(st.unmatched.begin(), st.unmatched.end());
}

// "..._<16 hex>_..." in a texture name (the living-world converters name a texture by its id): the id, else 0.
std::uint64_t id_in_name(std::string_view name) {
    for (std::size_t at = 0; at + 16 <= name.size(); ++at) {
        if (at > 0 && name[at - 1] != '_' && name[at - 1] != 'x') continue;
        if (at + 16 < name.size() && name[at + 16] != '_' && name[at + 16] != '.') continue;
        std::uint64_t v = 0;
        const auto r = std::from_chars(name.data() + at, name.data() + at + 16, v, 16);
        if (r.ec == std::errc() && r.ptr == name.data() + at + 16) return v;
    }
    return 0;
}

} // namespace

CasOriginalStats attach_cas_originals(const CasSources& src, SkaterModel* model, std::vector<MaterialMap>* maps) {
    const auto began = std::chrono::steady_clock::now();
    CasOriginalStats st;
    if (!src.db) return st;
    // slot -> channel -> candidate texture ids (every material variant the slot's models allow)
    std::unordered_map<std::string, std::unordered_map<std::string, std::set<std::uint64_t>>> candidates;
    for (const auto& [asset, m] : src.db->models)
        for (const auto& loop : m.material_loops)
            for (const auto variant : loop) {
                const auto mat = src.db->materials.find(variant);
                if (mat == src.db->materials.end()) continue;
                for (const auto& [channel, texture] : mat->second.textures) candidates[lower(m.slot)][lower(channel)].insert(texture);
            }
    auto jobs = make_jobs(model, maps, [&](const SkateTexture&, std::string_view material, const char* channel) {
        std::vector<std::uint64_t> ids;
        if (const auto s = candidates.find(slot_of(material)); s != candidates.end())
            if (const auto c = s->second.find(channel); c != s->second.end()) ids.assign(c->second.begin(), c->second.end());
        return ids;
    });
    char scope[48];
    std::snprintf(scope, sizeof scope, "cas:%p", static_cast<const void*>(&src));
    static const bool ab_old = [] { // SKATE3_LOADING_AB=old (HOST A/B): every load searches again, as before
        char* v = nullptr; std::size_t n = 0;
        const bool old = _dupenv_s(&v, &n, "SKATE3_LOADING_AB") == 0 && v && std::strcmp(v, "old") == 0;
        std::free(v);
        return old;
    }();
    if (ab_old) scope[0] = '\0';
    run_jobs(jobs, [&](std::uint64_t id) { return src.read(cas_texture_path(id)); }, st, scope);
    st.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    return st;
}

CasOriginalStats attach_archive_originals(std::span<const BigArchive* const> archives, std::string_view character, SkaterModel* model,
                                          std::vector<MaterialMap>* maps) {
    const auto began = std::chrono::steady_clock::now();
    CasOriginalStats st;
    // every data/content/<kind>/texture/0x<id>.rx2 by id, and the character's part models data/content/<kind>/model/<character>/<slot>/
    std::unordered_map<std::uint64_t, std::pair<const BigArchive*, const BigEntry*>> textures;
    std::unordered_map<std::string, std::vector<std::pair<const BigArchive*, const BigEntry*>>> parts; // slot -> models
    const std::string folder = "/model/" + lower(character) + "/";
    for (const auto* big : archives) {
        if (!big) continue;
        for (const auto& e : big->entries()) {
            std::string p = lower(e.path);
            std::replace(p.begin(), p.end(), '\\', '/');
            if (!p.starts_with("data/content/") || !p.ends_with(".rx2")) continue;
            if (const auto t = p.find("/texture/0x"); t != std::string::npos) {
                std::uint64_t id = 0;
                const auto at = p.data() + t + 11;
                if (std::from_chars(at, p.data() + p.size() - 4, id, 16).ec == std::errc()) textures.try_emplace(id, big, &e);
            } else if (const auto m = p.find(folder); !character.empty() && m != std::string::npos) {
                const auto slot_end = p.find('/', m + folder.size());
                if (slot_end != std::string::npos) parts[p.substr(m + folder.size(), slot_end - m - folder.size())].push_back({big, &e});
            }
        }
    }
    // the part models' material texture references, per slot (read once per slot)
    std::unordered_map<std::string, std::vector<std::uint64_t>> referenced;
    for (const auto& [slot, models] : parts) {
        std::set<std::uint64_t> ids;
        for (const auto& [big, entry] : models)
            try {
                for (const auto& m : parse_rx2(big->read(*entry)).materials)
                    for (const auto& [name, id] : m.texture_refs) if (textures.count(id)) ids.insert(id);
            } catch (const std::exception&) {}
        referenced[slot].assign(ids.begin(), ids.end());
    }
    auto jobs = make_jobs(model, maps, [&](const SkateTexture& t, std::string_view material, const char*) {
        if (const auto id = id_in_name(t.name); id && textures.count(id)) return std::vector<std::uint64_t>{id};
        if (const auto r = referenced.find(slot_of(material)); r != referenced.end()) return r->second;
        return std::vector<std::uint64_t>{};
    });
    run_jobs(jobs, [&](std::uint64_t id) -> std::optional<std::vector<std::uint8_t>> {
        const auto it = textures.find(id);
        if (it == textures.end()) return std::nullopt;
        try { return it->second.first->read(*it->second.second); } catch (const std::exception&) { return std::nullopt; }
    }, st);
    st.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    return st;
}

} // namespace skate3::assets
