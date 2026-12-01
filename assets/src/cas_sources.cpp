// SPDX-License-Identifier: GPL-3.0-only
// ==== Create-A-Skater / DLC ==== the base createacharacter.big plus the DLC packs' bigs, and the cas_db TU3 picks from them
// (cas_sources.hpp has the TU3 evidence; side-session notes cas-dlc.md the data survey).
#include "skate3/assets/cas_sources.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/game_files.hpp"
#include "skate3/assets/native_unlock_save.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>

namespace skate3::assets {
namespace {

std::mutex g_mutex;
std::filesystem::path g_dlc_root, g_createacharacter, g_game_big;
bool g_dlc_root_set = false;

std::string normalized(std::string_view path) {
    std::string out(path);
    for (auto& c : out) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
std::string trim(std::string_view s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos) return {};
    const auto b = s.find_last_not_of(" \t\r\n");
    return std::string(s.substr(a, b - a + 1));
}
// The first existing `relative` from the working folder up ("" when none).
std::filesystem::path up(const std::filesystem::path& relative) {
    std::error_code ec;
    for (auto dir = std::filesystem::absolute(".", ec);; dir = dir.parent_path()) {
        if (skate3::io::exists(dir / relative, ec)) return dir / relative;
        if (dir == dir.parent_path()) return {};
    }
}
// The 13 category names LoadUnlocksFromFiles compares the line's first field with (0x8302CC7C, exact match).
constexpr std::array<const char*, unlock_category_count> kCategories{
    "LOCATIONS", "CHARACTERS", "REPLAY", "EGGS", "GESTURES", "CLOTHING_UNLOCK", "CLOTHING_SPONSOR", "SKATEPARK_SET", "ENTITLEMENTS",
    "WORLDS", "CHALLENGES", "MOVIE", "DLC_PRODUCT"};
// One .unlock file's "CATEGORY,name" lines: each known category's {category, FNV-1 name hash} and the trimmed name.
template <class F>
void each_unlock_line(std::string_view all, F&& f) {
    while (!all.empty()) {
        const auto nl = all.find('\n');
        const auto line = all.substr(0, nl);
        all = nl == std::string_view::npos ? std::string_view{} : all.substr(nl + 1);
        const auto comma = line.find(',');
        if (comma == std::string_view::npos) continue;
        const auto category = line.substr(0, comma);
        const auto value = trim(line.substr(comma + 1));
        const auto c = std::find(kCategories.begin(), kCategories.end(), category);
        if (c == kCategories.end() || value.empty()) continue;
        f(static_cast<std::uint32_t>(c - kCategories.begin()), value, category);
    }
}

} // namespace

bool dlc_unlock_granted(std::span<const std::filesystem::path> dlc_bigs, std::uint32_t category, std::string_view name) {
    const auto hash = native_unlock_name_hash(name);
    for (const auto& big : dlc_bigs) try {
        const BigArchive pack(big);
        for (const auto& e : pack.entries()) {
            const auto path = normalized(e.path);
            if (!path.starts_with("data/unlocks/") || !path.ends_with(".unlock")) continue;
            const auto text = pack.read(e);
            bool found = false;
            each_unlock_line(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()),
                             [&](std::uint32_t cat, const std::string& value, std::string_view) { found = found || (cat == category && native_unlock_name_hash(value) == hash); });
            if (found) return true;
        }
    } catch (const std::exception& e) {
        std::cerr << "DLC unlocks of " << big.string() << " unavailable: " << e.what() << '\n';
    }
    return false;
}

const char* unlock_category_name(std::uint32_t category) {
    return category < kCategories.size() ? kCategories[category] : "?";
}

void set_dlc_root(std::filesystem::path root) {
    std::lock_guard lock(g_mutex);
    g_dlc_root = std::move(root);
    g_dlc_root_set = true;
}

std::vector<std::filesystem::path> dlc_bigs_in(const std::filesystem::path& given) {
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    if (given.empty() || !skate3::io::is_directory(given, ec)) return out;
    auto root = given;
    // a Xenia content folder above the packs: <content>/0000000000000000/454108E6/00000002 (title 454108E6, type 2 = marketplace)
    for (const auto* sub : {"0000000000000000/454108E6/00000002", "454108E6/00000002", "00000002"})
        if (skate3::io::is_directory(root / sub, ec)) { root /= sub; break; }
    const auto add_bigs = [&](const std::filesystem::path& dir) {
        std::error_code walk;
        for (skate3::io::directory_iterator it(dir, walk), end; !walk && it != end; it.increment(walk)) {
            std::error_code type;
            if (!it->is_regular_file(type)) continue;
            auto ext = it->path().extension().string();
            for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".big") out.push_back(dir / it->path().filename()); // the plain form (it->path() is the long one)
        }
    };
    add_bigs(root);
    std::error_code walk;
    for (skate3::io::directory_iterator it(root, walk), end; !walk && it != end; it.increment(walk)) {
        std::error_code type;
        if (it->is_directory(type)) add_bigs(root / it->path().filename());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::filesystem::path dlc_root() {
    {
        std::lock_guard lock(g_mutex);
        if (g_dlc_root_set) return g_dlc_root;
    }
    std::filesystem::path from_env;
#ifdef _MSC_VER
    char* env = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&env, &len, "SKATE3_DLC_DIR") == 0 && env && *env) from_env = env;
    std::free(env);
#else
    if (const char* env = std::getenv("SKATE3_DLC_DIR"); env && *env) from_env = env;
#endif
    if (!from_env.empty()) return from_env;
    // ==== dev setup ==== the DLC packs SETUP took out of the player's packages: skate 3 files/prepared/dlc/<package>/<name>.big
    if (const auto prepared = skate3::game_files::dlc_dir(); !prepared.empty() && !dlc_bigs_in(prepared).empty()) return prepared;
    // the player's own packs (game_data/dlc), the playtest bundle's copy (private/game-data/dlc, next to its db.big), a Xenia content folder
    for (const char* candidate : {"game_data/dlc", "private/game-data/dlc", "Skate_3_DLC_(Xenia)", "xbox modding/Skate_3_DLC_(Xenia)"}) {
        const auto found = up(candidate);
        if (!found.empty() && !dlc_bigs_in(found).empty()) return found;
    }
    return {};
}

std::vector<std::filesystem::path> find_dlc_bigs() { return dlc_bigs_in(dlc_root()); }

bool CasSources::dlc_owned(int dlc_id) const {
    if (dlc_id > version()) return false;
    return std::any_of(recipes.begin(), recipes.end(), [&](const Recipe& r) { return r.version == dlc_id; });
}
bool CasSources::dlc_granted(std::uint32_t category, std::uint32_t name_hash) const {
    return std::find(dlc_unlocks.begin(), dlc_unlocks.end(), std::pair{category, name_hash}) != dlc_unlocks.end();
}
const BigEntry* CasSources::find(std::string_view path, const BigArchive** in) const {
    const auto at = index.find(normalized(path));
    if (at == index.end()) return nullptr;
    if (in) *in = archives[at->second.first].get();
    return at->second.second;
}
std::optional<std::vector<std::uint8_t>> CasSources::read(std::string_view path) const {
    const BigArchive* in = nullptr;
    const auto* e = find(path, &in);
    if (!e) return std::nullopt;
    return in->read(*e);
}
std::optional<std::vector<std::uint8_t>> CasSources::read_dlc(std::string_view path) const {
    for (std::size_t a = 1; a < archives.size(); ++a)
        if (const auto* e = archives[a]->find(path)) return archives[a]->read(*e);
    return std::nullopt;
}
std::vector<std::filesystem::path> CasSources::dlc_paths() const {
    std::vector<std::filesystem::path> out;
    for (std::size_t a = 1; a < archives.size(); ++a) out.push_back(archives[a]->path());
    return out;
}

std::shared_ptr<const CasSources> open_cas_sources(const std::filesystem::path& createacharacter,
                                                    std::span<const std::filesystem::path> dlc_bigs) {
    auto s = std::make_shared<CasSources>();
    s->archives.push_back(std::make_shared<BigArchive>(createacharacter));
    for (const auto& big : dlc_bigs) {
        try { s->archives.push_back(std::make_shared<BigArchive>(big)); }
        catch (const std::exception& e) { std::cout << "CAS_SOURCES skipped " << big.string() << ": " << e.what() << '\n'; }
    }
    constexpr std::string_view dir = "data/content/recipe/createacharacter/";
    for (std::size_t a = 0; a < s->archives.size(); ++a)
        for (const auto& e : s->archives[a]->entries()) {
            const auto path = normalized(e.path);
            s->index.try_emplace(path, a, &e);
            // cas_db*.recipe: cas_db_x<hash>_<version> (sub_82580410: the field after the first '_', hex after an 'x';
            // sub_82580578: the number after the second '_')
            if (!path.starts_with(dir) || !path.ends_with(".recipe")) continue;
            const auto name = path.substr(dir.size(), path.size() - dir.size() - 7);
            if (!name.starts_with("cas_db") || name.find('/') != std::string::npos) continue;
            const auto first = name.find('_', 6), second = first == std::string::npos ? first : name.find('_', first + 1);
            if (second == std::string::npos) continue;
            CasSources::Recipe r{name, 0, 0, a};
            const auto field = name.substr(first + 1, second - first - 1);
            r.hash = field.starts_with('x') ? static_cast<std::uint32_t>(std::strtoul(field.c_str() + 1, nullptr, 16))
                                            : static_cast<std::uint32_t>(std::strtoul(field.c_str(), nullptr, 10));
            r.version = std::atoi(name.c_str() + second + 1);
            s->recipes.push_back(std::move(r));
        }
    std::stable_sort(s->recipes.begin(), s->recipes.end(), [](const CasSources::Recipe& x, const CasSources::Recipe& y) { return x.version < y.version; });
    if (s->recipes.empty()) throw std::runtime_error("no cas_db recipe in " + createacharacter.string());
    // the newest when every file agrees on one hash, else the first (sub_8257F9B8; INFERRED: its Attrib version guard, class
    // 0xD8A1C3B6, is not modelled - no DLC vault in the 9 packs needs it)
    const bool one_hash = std::all_of(s->recipes.begin(), s->recipes.end(), [&](const CasSources::Recipe& r) { return r.hash == s->recipes.front().hash; });
    s->chosen = one_hash ? static_cast<int>(s->recipes.size()) - 1 : 0;
    const auto& pick = s->recipes[static_cast<std::size_t>(s->chosen)];
    const std::string xml_path = std::string(dir) + pick.name + ".xml";
    const BigEntry* xml = s->archives[pick.archive]->find(xml_path);
    const BigArchive* xml_in = s->archives[pick.archive].get();
    if (!xml) xml = s->find(xml_path, &xml_in);
    if (!xml) throw std::runtime_error("cas_db " + pick.name + " has no .xml twin");
    const auto bytes = xml_in->read(*xml);
    s->db = std::make_shared<const CasDb>(parse_cas_db(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size())));
    if (const BigEntry* recipe = s->archives[pick.archive]->find(std::string(dir) + pick.name + ".recipe"))
        s->part_recipe = std::make_shared<const std::vector<std::uint8_t>>(s->archives[pick.archive]->read(*recipe));
    // the DLC's unlock grants (LoadUnlocksFromFiles: data\unlocks\*.unlock on every device; the base data has none)
    for (std::size_t a = 1; a < s->archives.size(); ++a)
        for (const auto& e : s->archives[a]->entries()) {
            const auto path = normalized(e.path);
            if (!path.starts_with("data/unlocks/") || !path.ends_with(".unlock")) continue;
            const auto text = s->archives[a]->read(e);
            each_unlock_line(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()),
                             [&](std::uint32_t cat, const std::string& value, std::string_view category) {
                s->dlc_unlocks.emplace_back(cat, native_unlock_name_hash(value));
                s->dlc_unlock_lines.push_back(s->archives[a]->path().filename().string() + ": " + std::string(category) + "," + value);
            });
        }
    std::cout << "CAS_SOURCES " << s->archives.size() - 1 << " DLC packs; cas_db";
    for (const auto& r : s->recipes) std::cout << ' ' << r.name << (s->archives.size() > 1 && r.archive ? "(dlc)" : "");
    std::cout << "; loaded " << pick.name << ": " << s->db->models.size() << " models, " << s->db->materials.size() << " materials; "
              << s->dlc_unlocks.size() << " DLC unlock grants\n";
    return s;
}

void set_cas_createacharacter(std::filesystem::path createacharacter) {
    std::lock_guard lock(g_mutex);
    if (g_createacharacter.empty()) g_createacharacter = std::move(createacharacter);
}

std::filesystem::path find_createacharacter_big(const std::filesystem::path& game_data) {
    std::error_code ec;
    std::vector<std::filesystem::path> candidates;
    if (!game_data.empty()) {
        candidates.push_back(game_data / "content/createacharacter.big");
        candidates.push_back(game_data.parent_path() / "content/createacharacter.big"); // game_data = the big/ folder
    }
    if (const auto prepared = skate3::game_files::data_dir(); !prepared.empty()) // ==== dev setup ==== skate 3 files/prepared
        candidates.push_back(prepared / "content/createacharacter.big");
    for (const char* c : {"../game_data/content/createacharacter.big", "../game_data/createacharacter.big", "private/game-data/content/createacharacter.big"})
        candidates.emplace_back(c);
    candidates.push_back(up("skate 3 data/game/data/content/createacharacter.big"));
    for (const auto& c : candidates)
        if (!c.empty() && skate3::io::exists(c, ec)) return c;
    return {};
}

void set_cas_game_data(std::filesystem::path big_dir) {
    std::lock_guard lock(g_mutex);
    if (g_game_big.empty()) g_game_big = std::move(big_dir);
}

std::filesystem::path find_cas_game_file(std::string_view relative, const std::filesystem::path& big_dir) {
    std::filesystem::path given, cac;
    {
        std::lock_guard lock(g_mutex);
        given = g_game_big;
        cac = g_createacharacter;
    }
    std::vector<std::filesystem::path> roots;
    if (!big_dir.empty()) roots.push_back(big_dir.parent_path());
    if (!given.empty()) roots.push_back(given.parent_path());
    if (!cac.empty()) roots.push_back(cac.parent_path().parent_path()); // <data>/content/createacharacter.big
    if (const auto prepared = skate3::game_files::data_dir(); !prepared.empty()) roots.push_back(prepared); // ==== dev setup ====
    for (const char* r : {"private/game-data", "../game_data", "../game_data/data", "../data"}) roots.emplace_back(r);
    if (const auto raw = up("skate 3 data/game/data"); !raw.empty()) roots.push_back(raw);
    std::error_code ec;
    for (const auto& root : roots)
        if (!root.empty() && skate3::io::is_regular_file(root / relative, ec)) return root / relative;
    return {};
}

std::shared_ptr<const CasSources> cas_sources() {
    static std::mutex open_mutex;
    static bool tried = false;
    static std::shared_ptr<const CasSources> sources;
    std::lock_guard open_lock(open_mutex);
    if (tried) return sources;
    tried = true;
    std::filesystem::path cac;
    {
        std::lock_guard lock(g_mutex);
        cac = g_createacharacter;
    }
    std::error_code ec;
    if (cac.empty() || !skate3::io::exists(cac, ec)) cac = find_createacharacter_big();
    if (cac.empty()) { std::cout << "CAS_SOURCES no createacharacter.big found\n"; return nullptr; }
    try {
        const auto root = dlc_root();
        const auto bigs = dlc_bigs_in(root);
        if (!root.empty()) std::cout << "CAS_SOURCES DLC root " << root.string() << " (" << bigs.size() << " .big)\n";
        sources = open_cas_sources(cac, bigs);
    } catch (const std::exception& e) {
        std::cout << "CAS_SOURCES unavailable: " << e.what() << '\n';
    }
    return sources;
}

} // namespace skate3::assets
