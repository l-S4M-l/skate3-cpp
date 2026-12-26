#include "skate3/assets/crossbar_menu.hpp"
#include <algorithm>
#include <bit>
#include <utility>
#include <cmath>
#include <stdexcept>
#include <string_view>

namespace skate3::assets {
namespace {

// ---------------------------------------------------------------- image access
class Image {
public:
    Image(std::span<const std::uint8_t> bytes, std::uint32_t base) : bytes_(bytes), base_(base) {}
    std::uint32_t base() const { return base_; }
    std::uint32_t end() const { return base_ + static_cast<std::uint32_t>(bytes_.size()); }
    bool inside(std::uint32_t a) const { return a >= base_ && a < end(); }
    std::optional<std::uint32_t> word(std::uint32_t a) const {
        if (a < base_ || a - base_ + 4 > bytes_.size()) return std::nullopt;
        const auto* b = bytes_.data() + (a - base_);
        return (std::uint32_t{b[0]} << 24) | (std::uint32_t{b[1]} << 16) | (std::uint32_t{b[2]} << 8) | b[3];
    }
    std::optional<std::string> cstr(std::uint32_t a) const {
        if (!inside(a)) return std::nullopt;
        std::string s;
        for (std::uint32_t k = 0; k < 256 && inside(a + k); ++k) {
            const auto c = bytes_[a - base_ + k];
            if (!c) return s;
            if (c < 0x20 || c >= 0x7f) return std::nullopt;
            s.push_back(static_cast<char>(c));
        }
        return std::nullopt;
    }
    std::optional<std::string> string_at(std::uint32_t pointer) const {
        const auto p = word(pointer);
        return p ? cstr(*p) : std::nullopt;
    }
    std::vector<std::uint32_t> strings(std::string_view text) const {
        std::vector<std::uint32_t> found;
        const std::string needle = std::string(text) + '\0';
        const auto* data = reinterpret_cast<const char*>(bytes_.data());
        const std::string_view hay(data, bytes_.size());
        for (std::size_t at = hay.find(needle); at != std::string_view::npos; at = hay.find(needle, at + 1))
            if (at == 0 || bytes_[at - 1] == 0) found.push_back(base_ + static_cast<std::uint32_t>(at));
        return found;
    }
    std::vector<std::uint32_t> pointers_to(std::uint32_t value) const {
        std::vector<std::uint32_t> out;
        for (std::size_t i = 0; i + 4 <= bytes_.size(); i += 4)
            if (((std::uint32_t{bytes_[i]} << 24) | (std::uint32_t{bytes_[i + 1]} << 16) | (std::uint32_t{bytes_[i + 2]} << 8) | bytes_[i + 3]) == value)
                out.push_back(base_ + static_cast<std::uint32_t>(i));
        return out;
    }
    std::vector<std::uint32_t> pointers_to_string(std::string_view text) const {
        std::vector<std::uint32_t> out;
        for (auto s : strings(text)) for (auto p : pointers_to(s)) out.push_back(p);
        return out;
    }
    std::span<const std::uint8_t> bytes() const { return bytes_; }
private:
    std::span<const std::uint8_t> bytes_;
    std::uint32_t base_;
};

constexpr std::uint32_t item_record = 20, category_record = 12;
constexpr unsigned leaf_limit = 12, vtable_span = 9;
constexpr const char* challenge_title = "ID_CROSSBAR_SINGLE_PLAYER_CHALLENGE_MODE_TITLE"; // "Career Challenge"

std::optional<CrossbarItem> read_item(const Image& img, std::uint32_t at) {
    const auto kind = img.word(at + 12);
    if (!kind) return std::nullopt;
    const auto k = static_cast<std::int32_t>(*kind);
    if (k < -1 || k > 64) return std::nullopt;
    auto name = img.string_at(at), label = img.string_at(at + 4), icon = img.string_at(at + 8), help = img.string_at(at + 16);
    if (!name || !label || !icon || !help || name->empty() || label->empty()) return std::nullopt;
    return CrossbarItem{*name, *label, *icon, *help, k};
}

bool identifier(const std::string& s) {
    return !s.empty() && !s.starts_with("ID_") &&
           std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
}

std::optional<CrossbarCategory> read_category(const Image& img, std::uint32_t at) {
    auto name = img.string_at(at), label = img.string_at(at + 4), icon = img.string_at(at + 8);
    if (!name || !label || !icon) return std::nullopt;
    if (!identifier(*name) || !identifier(*icon) || !label->starts_with("ID_CROSSBAR_")) return std::nullopt;
    return CrossbarCategory{*name, *label, *icon};
}

// A tiny evaluator for the accessor leaf functions in the mode vtables.
struct Leaf { bool load = false; std::uint32_t value{}; };
std::optional<Leaf> leaf(const Image& img, std::uint32_t function, std::uint32_t r4, std::uint32_t r5) {
    std::array<std::optional<std::uint32_t>, 32> regs{};
    regs[4] = r4;
    regs[5] = r5;
    std::optional<std::pair<unsigned, std::uint32_t>> loaded;
    for (unsigned k = 0; k < leaf_limit; ++k) {
        const auto w = img.word(function + k * 4);
        if (!w) return std::nullopt;
        if (*w == 0x4e800020u) {
            if (loaded && loaded->first == 3) return Leaf{true, loaded->second};
            if (regs[3]) return Leaf{false, *regs[3]};
            return std::nullopt;
        }
        const unsigned op = *w >> 26, rd = (*w >> 21) & 31, ra = (*w >> 16) & 31, rb = (*w >> 11) & 31;
        const auto simm = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(*w & 0xffff)));
        auto base = [&]() -> std::optional<std::uint32_t> { return ra == 0 ? std::optional<std::uint32_t>(0u) : regs[ra]; };
        switch (op) {
        case 14: { const auto b = base(); if (!b) return std::nullopt; regs[rd] = *b + simm; break; }
        case 15: { const auto b = base(); if (!b) return std::nullopt; regs[rd] = *b + (simm << 16); break; }
        case 7: if (!regs[ra]) return std::nullopt; regs[rd] = *regs[ra] * simm; break;
        case 24: if (!regs[rd]) return std::nullopt; regs[ra] = *regs[rd] | (*w & 0xffff); break;
        case 21: {
            if (!regs[rd]) return std::nullopt;
            const unsigned sh = (*w >> 11) & 31, mb = (*w >> 6) & 31, me = (*w >> 1) & 31;
            const std::uint32_t mask = mb <= me ? ((0xffffffffu >> mb) & (0xffffffffu << (31 - me)))
                                                : ((0xffffffffu >> mb) | (0xffffffffu << (31 - me)));
            regs[ra] = std::rotl(*regs[rd], static_cast<int>(sh)) & mask;
            break;
        }
        case 31: {
            const unsigned xo = (*w >> 1) & 1023;
            if (xo == 266) { if (!regs[ra] || !regs[rb]) return std::nullopt; regs[rd] = *regs[ra] + *regs[rb]; }
            else if (xo == 23) {
                const auto b = base();
                if (!b || !regs[rb]) return std::nullopt;
                const auto address = *b + *regs[rb];
                loaded = std::make_pair(rd, address);
                regs[rd] = img.word(address);
            } else if (xo == 444 && rd == rb) regs[ra] = regs[rd];
            else return std::nullopt;
            break;
        }
        case 32: {
            const auto b = base();
            if (!b) return std::nullopt;
            const auto address = *b + simm;
            loaded = std::make_pair(rd, address);
            regs[rd] = img.word(address);
            break;
        }
        default: return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<std::pair<std::uint32_t, std::uint32_t>> accessor(const Image& img, std::uint32_t function, bool two_d) {
    const auto origin = leaf(img, function, 0, 0);
    if (!origin || !origin->load) return std::nullopt;
    if (two_d) {
        const auto next_slot = leaf(img, function, 0, 1), next_row = leaf(img, function, 1, 0);
        if (!next_slot || !next_slot->load || !next_row || !next_row->load) return std::nullopt;
        const auto stride = (next_row->value - origin->value) / 4;
        if (next_slot->value == origin->value + 4 && next_row->value > origin->value && stride >= 2 && stride <= 16)
            return std::make_pair(origin->value, stride);
        return std::nullopt;
    }
    const auto next = leaf(img, function, 1, 0);
    if (!next || !next->load || next->value != origin->value + 4) return std::nullopt;
    return std::make_pair(origin->value, 1u);
}

// An accessor that is no leaf still names its table with `lis` + `addi`; the shift of the tab gives the width of a row. (8261F5B0, the
// menu of a running challenge: its first list is made at every look, 8261F790.)
std::optional<std::pair<std::uint32_t, std::uint32_t>> table_in(const Image& img, std::uint32_t function) {
    std::array<std::uint32_t, 32> high{};
    std::uint32_t slots = 0;
    for (unsigned k = 0; k < 40; ++k) {
        const auto w = img.word(function + k * 4);
        if (!w || *w == 0x4e800020u) return std::nullopt;
        const unsigned op = *w >> 26, rd = (*w >> 21) & 31, ra = (*w >> 16) & 31, shift = (*w >> 11) & 31;
        if (op == 15 && ra == 0) high[rd] = *w << 16;
        else if (op == 21 && ((*w >> 6) & 31) == 0 && shift > 2) slots = 1u << (shift - 2);
        else if (op == 14 && high[ra] && slots) return std::make_pair(high[ra] + static_cast<std::uint32_t>(static_cast<std::int16_t>(*w & 0xffff)), slots);
    }
    return std::nullopt;
}

std::string mode_key(const CrossbarMode& mode) {
    auto main_has = [&](std::string_view name) {
        for (const auto& t : mode.tabs)
            if (t.category == "SinglePlayer" && std::find(t.items.begin(), t.items.end(), name) != t.items.end()) return true;
        return false;
    };
    if (mode.title == "ID_CROSSBAR_SINGLE_PLAYER_MODE_TITLE") return mode.slots == 9 ? "CareerPark" : "Career";
    if (mode.title == "ID_CROSSBAR_OFFLINE_FREESKATE_MODE_TITLE") {
        if (mode.slots == 9) return "FreePlayPark";
        return main_has("ResumeCareer") ? "FreePlay" : "FreeSkateRestricted";
    }
    std::string core = mode.title;
    if (core.starts_with("ID_CROSSBAR_")) core = core.substr(12);
    if (core.ends_with("_MODE_TITLE")) core.resize(core.size() - 11);
    return core;
}

} // namespace

CrossbarTables CrossbarTables::extract(std::span<const std::uint8_t> bytes, std::uint32_t base) {
    const Image img(bytes, base);
    CrossbarTables out;
    // Items: 20-byte records found through the pointer to "ReplayEditor".
    std::vector<std::uint32_t> anchors;
    for (auto p : img.pointers_to_string("ReplayEditor")) if (read_item(img, p)) anchors.push_back(p);
    if (anchors.size() != 1) throw std::runtime_error("crossbar items: " + std::to_string(anchors.size()) + " anchors");
    auto start = anchors[0];
    while (read_item(img, start - item_record)) start -= item_record;
    auto at = start;
    while (auto item = read_item(img, at)) { out.items.push_back(std::move(*item)); at += item_record; }
    // Categories sit right before the items (TU3) or right after them (disc).
    auto first = start;
    while (read_category(img, first - category_record)) first -= category_record;
    std::uint32_t last = start;
    if (first >= start) {
        first = at;
        last = at;
        while (read_category(img, last)) last += category_record;
    }
    for (auto a = first; a < last; a += category_record)
        if (auto c = read_category(img, a)) out.categories.push_back(std::move(*c));
    if (out.items.size() < 8 || out.categories.empty()) throw std::runtime_error("crossbar tables incomplete");
    out.items_address = start;
    out.categories_address = first;

    // Per-mode menus: vtables whose consecutive slots are a tab accessor and a row accessor.
    const auto words = bytes.size() / 4;
    auto word_at = [&](std::size_t i) { return *img.word(base + static_cast<std::uint32_t>(i * 4)); };
    auto code = [&](std::uint32_t w) { return w % 4 == 0 && img.inside(w); };
    for (std::size_t i = 0; i + vtable_span + 1 < words; ++i) {
        const auto tabs_fn = word_at(i), rows_fn = word_at(i + 1);
        if (!code(tabs_fn) || !code(rows_fn) || tabs_fn == rows_fn) continue;
        const auto tabs = accessor(img, tabs_fn, false);
        if (!tabs) continue;
        auto rows = accessor(img, rows_fn, true);
        std::optional<std::uint32_t> count;
        std::optional<std::string> title;
        for (std::size_t s = i + 2; s < i + 1 + vtable_span; ++s) {
            const auto slot = word_at(s);
            if (!code(slot)) continue;
            const bool short_fn = img.word(slot + 4) == 0x4e800020u || img.word(slot + 8) == 0x4e800020u;
            if (!short_fn) continue;
            const auto v = leaf(img, slot, 0, 0);
            if (!v || v->load) continue;
            if (v->value >= 1 && v->value <= 16) { if (!count) count = v->value; }
            else if (auto t = img.cstr(v->value); t && !t->empty() && !title) title = *t;
        }
        if (!rows && title == challenge_title) rows = table_in(img, rows_fn);
        if (!rows || !count || !title) continue;
        CrossbarMode mode;
        mode.title = *title;
        mode.slots = rows->second;
        mode.vtable = base + static_cast<std::uint32_t>(i * 4) - 4;
        bool ok = true;
        for (std::uint32_t t = 0; t < *count && ok; ++t) {
            const auto category = img.word(tabs->first + t * 4);
            if (!category || static_cast<std::int32_t>(*category) < 0 || *category >= out.categories.size()) { ok = false; break; }
            CrossbarTab tab{out.categories[*category].name, {}};
            for (std::uint32_t s = 0; s < mode.slots; ++s) {
                const auto v = img.word(rows->first + (t * mode.slots + s) * 4);
                if (!v) { ok = false; break; }
                if (static_cast<std::int32_t>(*v) == -1) break;
                if (*v >= out.items.size()) { ok = false; break; }
                tab.items.push_back(out.items[*v].name);
            }
            mode.tabs.push_back(std::move(tab));
        }
        if (!ok) continue;
        auto key = mode_key(mode);
        auto taken = [&](const std::string& k) { return std::any_of(out.modes.begin(), out.modes.end(), [&](const auto& m) { return m.key == k; }); };
        if (taken(key)) { for (int n = 2;; ++n) if (!taken(key + "_" + std::to_string(n))) { key += "_" + std::to_string(n); break; } }
        mode.key = key;
        out.modes.push_back(std::move(mode));
    }
    if (out.modes.empty()) throw std::runtime_error("no per-mode crossbar menus found");

    // Apt keys (menu_tables.rs `keys`): 20-byte records, the name pointer at +4.
    auto key_at = [&](std::uint32_t at) -> std::optional<std::pair<std::string, std::uint32_t>> {
        auto name = img.string_at(at + 4);
        const auto released = img.word(at + 12), kind = img.word(at + 16), code = img.word(at + 8);
        if (!name || !name->starts_with("Apt") || !released || *released > 1 || !kind || *kind > 16 || !code) return std::nullopt;
        return std::make_pair(*name, *code);
    };
    for (auto p : img.pointers_to_string("AptStart")) {
        auto record = p - 4;
        if (!key_at(record)) continue;
        while (key_at(record - 20)) record -= 20;
        out.apt_keys_address = record;
        for (; key_at(record); record += 20) { auto k = *key_at(record); out.apt_keys.emplace(std::move(k.first), k.second); }
        break;
    }
    // TU3 FrontEnd screen registry (screen_table in FE_MENU_REFERENCE): 16-byte records
    // {flag (0/1), -1, template-name pointer, SWF-path pointer}. Locate by the CrossBar
    // template's string pointer, then require its known path and neighboring ChallengeMap.
    const auto screen_at = [&](std::uint32_t address) -> std::optional<CrossbarScreenTemplate> {
        const auto flags = img.word(address), terminator = img.word(address + 4);
        if (!flags || (*flags != 0u && *flags != 1u) || !terminator || *terminator != 0xffffffffu) return std::nullopt;
        auto name = img.string_at(address + 8), movie = img.string_at(address + 12);
        if (!name || !movie || name->empty() || movie->find(".swf") == std::string::npos) return std::nullopt;
        return CrossbarScreenTemplate{*name, *movie};
    };
    for (const auto pointer : img.pointers_to_string("CrossBar")) {
        if (pointer < img.base() + 8) continue;
        const auto anchor = pointer - 8;
        const auto row = screen_at(anchor);
        if (!row || row->name != "CrossBar" || row->movie != "main/core_menu.swf") continue;
        auto screen_begin = anchor;
        while (screen_begin >= img.base() + 16 && screen_at(screen_begin - 16)) screen_begin -= 16;
        std::vector<CrossbarScreenTemplate> candidate;
        for (auto screen_record = screen_begin; const auto screen_item = screen_at(screen_record); screen_record += 16) {
            candidate.push_back(*screen_item);
            if (candidate.size() > 1024) break;
        }
        const auto has = [&](std::string_view name, std::string_view movie) {
            return std::any_of(candidate.begin(), candidate.end(), [&](const auto& entry) { return entry.name == name && entry.movie == movie; });
        };
        if (candidate.size() >= 10 && has("ChallengeMap", "map/challengemap.swf")) {
            out.screen_templates = std::move(candidate);
            out.screen_templates_address = screen_begin;
            break;
        }
    }

    // Sub-option labels / helper texts: one 6-pointer row per sub_option_kind the items use (null = no entry).
    int kinds = 0;
    for (const auto& item : out.items) if (item.sub_option_kind >= 0 && item.sub_option_kind < 16) kinds = std::max(kinds, item.sub_option_kind + 1);
    const auto sub_table = [&](std::string_view first, std::uint32_t& address) {
        std::vector<std::array<std::string, 6>> table;
        const auto anchors = img.pointers_to_string(first);
        if (anchors.size() != 1) return table;
        address = anchors[0];
        for (int kind = 0; kind < kinds; ++kind) {
            std::array<std::string, 6> row{};
            for (std::uint32_t slot = 0; slot < 6; ++slot) {
                const auto at = address + (static_cast<std::uint32_t>(kind) * 6 + slot) * 4;
                if (const auto w = img.word(at); w && *w) if (auto s = img.cstr(*w)) row[slot] = *s;
            }
            table.push_back(std::move(row));
        }
        return table;
    };
    out.sub_option_labels = sub_table("ID_CROSSBAR_NEW_PARK", out.sub_option_labels_address);
    out.sub_option_helpers = sub_table("ID_CROSSBAR_MY_PARKS_HELPER_TEXT", out.sub_option_helpers_address);

    // Options rows {id, widget} (8 bytes), the screens' 16-word row lists right after them, the screen titles right
    // before them followed by a -1 word (so titles end at rows - 8).
    const auto settings_row = [&](std::uint32_t at) -> std::optional<SettingsRow> {
        auto id = img.string_at(at), widget = img.string_at(at + 4);
        if (!id || !widget || (*widget != "option" && *widget != "slider" && *widget != "selector")) return std::nullopt;
        return SettingsRow{*id, *widget};
    };
    for (const auto p : img.pointers_to_string("ID_GAMESETTINGS_SFXVOLUME")) {
        const auto row = settings_row(p);
        if (!row || row->widget != "slider") continue;
        auto rows_begin = p;
        while (settings_row(rows_begin - 8)) rows_begin -= 8;
        auto end = rows_begin;
        while (settings_row(end)) { out.settings_rows.push_back(*settings_row(end)); end += 8; }
        if (img.word(rows_begin - 4) != 0xffffffffu) { out.settings_rows.clear(); continue; }
        std::vector<std::string> titles;
        for (auto t = rows_begin - 8; t > img.base(); t -= 4) {
            auto title = img.string_at(t);
            if (!title || !title->starts_with("ID_GAMESETTINGS")) break;
            titles.insert(titles.begin(), *title);
        }
        for (std::size_t s = 0; s < titles.size(); ++s) {
            SettingsScreen screen{titles[s], {}};
            for (std::uint32_t k = 0; k < 16; ++k) {
                const auto v = img.word(end + static_cast<std::uint32_t>(s) * 64 + k * 4);
                if (!v || !*v || *v >= out.settings_rows.size()) break;
                screen.rows.push_back(static_cast<int>(*v));
            }
            out.settings_screens.push_back(std::move(screen));
        }
        out.settings_rows_address = rows_begin;
        break;
    }
    return out;
}

const CrossbarMode* CrossbarTables::mode(std::string_view key) const {
    for (const auto& m : modes) if (m.key == key) return &m;
    return nullptr;
}
const CrossbarItem* CrossbarTables::item(std::string_view name) const {
    for (const auto& i : items) if (i.name == name) return &i;
    return nullptr;
}
const CrossbarCategory* CrossbarTables::category(std::string_view name) const {
    for (const auto& c : categories) if (c.name == name) return &c;
    return nullptr;
}

const CrossbarScreenTemplate* CrossbarTables::screen_template(std::string_view name) const {
    for (const auto& screen : screen_templates) if (screen.name == name) return &screen;
    return nullptr;
}

// ---------------------------------------------------------------- formatting

std::u16string format_number(std::int64_t value) {
    const bool negative = value < 0;
    auto digits = std::to_string(negative ? -value : value);
    std::u16string out;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out.push_back(u',');
        out.push_back(static_cast<char16_t>(digits[i]));
    }
    return negative ? u"-" + out : out;
}

std::u16string format_custom(const std::u16string& pattern, std::span<const std::u16string> arguments) {
    std::u16string out;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == u'{') {
            const auto close = pattern.find(u'}', i);
            if (close != std::u16string::npos && i + 1 < close && pattern[i + 1] >= u'0' && pattern[i + 1] <= u'9') {
                const auto index = static_cast<std::size_t>(pattern[i + 1] - u'0');
                if (index < arguments.size()) out += arguments[index];
                i = close;
                continue;
            }
        }
        out.push_back(pattern[i]);
    }
    return out;
}

// ---------------------------------------------------------------- model

CrossbarMenuModel::CrossbarMenuModel(const CrossbarTables& tables, const AptLocalization* localization, std::string mode_key)
    : tables_(&tables), localization_(localization), mode_(tables.mode(mode_key)) {
    if (!mode_) throw std::runtime_error("crossbar mode not found: " + mode_key);
}

const CrossbarMode& CrossbarMenuModel::shown() const {
    const bool career = mode_->key == "Career" || mode_->key == "CareerPark";
    const auto* challenge = career && facts.challenge_active ? tables_->mode("SINGLE_PLAYER_CHALLENGE") : nullptr;
    return challenge ? *challenge : *mode_;
}

bool CrossbarMenuModel::set_mode(std::string_view key) {
    const auto* next = tables_->mode(key);
    if (!next) return false;
    mode_ = next;
    menu_ = option_ = 0;
    return true;
}

void CrossbarMenuModel::set_challenge_active(bool active, bool restart, bool objectives) {
    if (facts.challenge_active == active && restart_ == restart && objectives_ == objectives) return;
    facts.challenge_active = active;
    restart_ = restart;
    objectives_ = objectives;
    menu_ = option_ = 0;
    level_ = 1;
}

std::u16string CrossbarMenuModel::localize(std::string_view id) const {
    // "##text" is an untranslated literal (TU3's "##Party Play (Need Loc TODO)"); "#" is blank.
    if (id.starts_with("##")) {
        auto text = id.substr(2);
        if (const auto note = text.find(" ("); note != std::string_view::npos) text = text.substr(0, note);
        return std::u16string(text.begin(), text.end());
    }
    if (id == "#") return {};
    if (localization_) if (auto s = localization_->find(id)) return *s;
    return std::u16string(id.begin(), id.end());
}

std::vector<const CrossbarItem*> CrossbarMenuModel::rows(int menu) const {
    std::vector<const CrossbarItem*> out;
    const auto& mode = shown();
    if (menu < 0 || static_cast<std::size_t>(menu) >= mode.tabs.size()) return out;
    const auto& tab = mode.tabs[static_cast<std::size_t>(menu)];
    auto names = tab.items;
    if (mode.title == challenge_title && tab.category == "SinglePlayer") { // 8261F790
        names.clear();
        if (restart_) names.push_back("RestartChallenge");
        if (objectives_) names.push_back("ChallengeObjectives");
        names.push_back("QuitChallenge");
    }
    for (const auto& name : names) {
        if (name == "Project10" && !facts.project10_unlocked) continue;
        if (const auto* item = tables_->item(name)) out.push_back(item);
    }
    return out;
}

int CrossbarMenuModel::num_menus() const { return static_cast<int>(shown().tabs.size()); }
std::string CrossbarMenuModel::menu_icon_name(int menu) const {
    const auto& tabs = shown().tabs;
    if (menu < 0 || static_cast<std::size_t>(menu) >= tabs.size()) return {};
    const auto* c = tables_->category(tabs[static_cast<std::size_t>(menu)].category);
    return c ? c->icon : std::string();
}
std::u16string CrossbarMenuModel::menu_name(int menu) const {
    const auto& tabs = shown().tabs;
    if (menu < 0 || static_cast<std::size_t>(menu) >= tabs.size()) return {};
    const auto* c = tables_->category(tabs[static_cast<std::size_t>(menu)].category);
    return c ? localize(c->label) : std::u16string();
}
int CrossbarMenuModel::num_options(int menu) const { return static_cast<int>(rows(menu).size()); }
std::u16string CrossbarMenuModel::option_name(int option, int menu) const {
    const auto r = rows(menu);
    return option >= 0 && static_cast<std::size_t>(option) < r.size() ? localize(r[static_cast<std::size_t>(option)]->label) : std::u16string();
}
std::string CrossbarMenuModel::option_icon_name(int option, int menu) const {
    const auto r = rows(menu);
    return option >= 0 && static_cast<std::size_t>(option) < r.size() ? r[static_cast<std::size_t>(option)]->icon : std::string();
}
bool CrossbarMenuModel::item_enabled(int option, int menu) const {
    const auto r = rows(menu);
    if (option < 0 || static_cast<std::size_t>(option) >= r.size()) return false;
    // Park IsItemEnabled (sub_8261FB18, per skate-core retail rules): SkateReel and SkateWith
    // are off in a park. Park save/rate/flag states are not tracked here yet.
    const bool park = mode_->key == "CareerPark" || mode_->key == "FreePlayPark";
    const auto& name = r[static_cast<std::size_t>(option)]->name;
    if (park && (name == "SkateReel" || name == "SkateWith")) return false;
    if (facts.skate_park_locked && name == "EnterSkatePark") return false;
    return true;
}
const CrossbarItem* CrossbarMenuModel::current_item() const {
    const auto r = rows(menu_);
    const auto o = current_option_index();
    return o >= 0 && static_cast<std::size_t>(o) < r.size() ? r[static_cast<std::size_t>(o)] : nullptr;
}
std::u16string CrossbarMenuModel::option_helper_description() const { // 0x8261E270
    const auto* item = current_item();
    if (level_ == 2) {
        const int kind = sub_option_kind();
        if (kind >= 0 && static_cast<std::size_t>(kind) < tables_->sub_option_helpers.size() && sub_option_ >= 0 && sub_option_ < 6)
            return localize(tables_->sub_option_helpers[static_cast<std::size_t>(kind)][static_cast<std::size_t>(sub_option_)]);
        return {};
    }
    return item ? localize(item->help) : std::u16string();
}
int CrossbarMenuModel::sub_option_kind() const {
    const auto* item = current_item();
    return item ? item->sub_option_kind : -1;
}
int CrossbarMenuModel::num_sub_options() const { // GetNumSubOptions 0x8261DB48: the kind's non-null labels
    const int kind = sub_option_kind();
    if (kind < 0 || static_cast<std::size_t>(kind) >= tables_->sub_option_labels.size()) return 0;
    int n = 0;
    for (const auto& label : tables_->sub_option_labels[static_cast<std::size_t>(kind)]) if (!label.empty()) ++n;
    // Kind 0 (skate.Park) drops the last entry (Tutorial) unless the game-mode word 0x830B7AE8 is 1.
    // INFERRED: mode 1 is the career game mode (crossbar mode "Career").
    if (kind == 0 && mode_->key != "Career") --n;
    return n;
}
std::u16string CrossbarMenuModel::sub_option_name(int index) const { // GetSubOptionName 0x8261DE88
    const int kind = sub_option_kind();
    if (kind < 0 || static_cast<std::size_t>(kind) >= tables_->sub_option_labels.size() || index < 0 || index >= 6) return {};
    if (kind == 4 && index == 0 && facts.trick_analyzer) return localize("ID_CROSSBAR_TRICK_ANALYZER_OFF");
    if (kind == 4 && index == 1 && facts.manual_meter) return localize("ID_CROSSBAR_MANUAL_METER_OFF");
    return localize(tables_->sub_option_labels[static_cast<std::size_t>(kind)][static_cast<std::size_t>(index)]);
}
bool CrossbarMenuModel::move_sub_option(int delta) { // StartHub ReceiveInput 0x8261B560, level 2: up/down wrap
    const int n = num_sub_options();
    if (n <= 1 || !delta) return false;
    const int next = ((sub_option_ + delta) % n + n) % n;
    if (next == sub_option_) return false;
    sub_option_ = next;
    return true;
}
std::u16string CrossbarMenuModel::mode_title() const { return localize(shown().title); }

bool CrossbarMenuModel::settle_option(int step) {
    const int n = num_options(menu_);
    if (option_ >= n) option_ = 0;
    for (int tried = 0; tried < n; ++tried, option_ = ((option_ + step) % n + n) % n)
        if (item_enabled(option_, menu_)) return true;
    option_ = 0;
    return false;
}
bool CrossbarMenuModel::move_menu(int delta) {
    const int n = num_menus();
    if (n < 1 || !delta) return false;
    menu_ = ((menu_ + delta) % n + n) % n;
    option_ = 0; // 8261D9F8
    settle_option();
    return true;
}
bool CrossbarMenuModel::move_option(int delta) {
    const int n = num_options(menu_);
    if (n < 1 || !delta) return false;
    option_ = ((option_ + delta) % n + n) % n;
    return settle_option(delta);
}

// ---------------------------------------------------------------- class ports

namespace {

struct NativeClass { virtual ~NativeClass() = default; };

// menu_part_glow.apt `glow` (__Packages.menu_part_glow, init action 0x38e0).
struct Glow final : NativeClass {
    AptInstance& self;
    static constexpr float dimmed_alpha = 70.f; // kDIMMED_ALPHA
    explicit Glow(AptInstance& s) : self(s) {}
    void set_length(float len) { // setLength, 0x3941
        auto* outer = self.child("mOuterGlow");
        auto* base = self.find("mGlowBase.mBase");
        auto* edge_left = self.find("mGlowBase.mEdgeLeft");
        auto* edge_right = self.find("mGlowBase.mEdgeRight");
        auto set_x = [](AptInstance* i, const char* path, float v) { if (i) if (auto* c = i->find(path)) c->set_x(v); };
        auto get_x = [](AptInstance* i, const char* path) { auto* c = i ? i->find(path) : nullptr; return c ? c->x() : 0.f; };
        auto set_visible = [](AptInstance* i, const char* path, bool v) { if (i) if (auto* c = i->find(path)) c->set_visible(v); };
        auto set_width = [](AptInstance* i, const char* path, float v) { if (i) if (auto* c = i->find(path)) c->set_width(v); };
        if (len > 32.f) {
            if (outer) outer->set_alpha(100.f);
            set_x(outer, "mLeft", -len / 2.f);
            set_x(outer, "mRight", len / 2.f);
            set_x(outer, "mFill", get_x(outer, "mLeft") + 12.f);
            set_width(outer, "mFill", len - 24.f);
            set_visible(outer, "mFill", true);
            if (base) base->set_alpha(100.f);
            set_x(base, "mLeft", -len / 2.f);
            set_x(base, "mRight", len / 2.f);
            set_x(base, "mFill", get_x(base, "mLeft") + 8.f);
            set_width(base, "mFill", len - 16.f);
            set_visible(base, "mFill", true);
            const float edge = len > 64.f ? 100.f : 100.f * (len - 32.f) / 32.f;
            if (edge_left) edge_left->set_alpha(edge);
            if (edge_right) edge_right->set_alpha(edge);
        } else {
            if (outer) outer->set_alpha(dimmed_alpha + (100.f - dimmed_alpha) / 2.f);
            set_x(outer, "mLeft", -12.f);
            set_x(outer, "mRight", 12.f);
            set_visible(outer, "mFill", false);
            if (base) base->set_alpha(dimmed_alpha);
            set_x(base, "mLeft", -8.f);
            set_x(base, "mRight", 8.f);
            set_visible(base, "mFill", false);
            if (edge_left) edge_left->set_alpha(0.f);
            if (edge_right) edge_right->set_alpha(0.f);
        }
        if (outer) outer->set_x(len / 2.f);
        if (base) base->set_x(len / 2.f);
        if (edge_right) edge_right->set_x(len);
    }
};

// menu_part_text_hilite.apt `HighlightText` (__Packages.menu_part_text_hilite, 0x73d4).
struct HighlightText final : NativeClass {
    AptInstance& self;
    std::string script;
    bool coop = false, coop_complete = false;
    static constexpr std::uint32_t on_colour = 7388159, off_colour = 3691888, disabled_colour = 5592405, highlight_colour = 13678973;
    explicit HighlightText(AptInstance& s) : self(s) {
        for (auto* label : labels()) { label->set_text(std::string_view("#TBD TITLE")); label->set_auto_size_left(true); }
        set_state("unselected");
    }
    std::array<AptInstance*, 3> labels() {
        return {self.find("mTitle.TEXTLABEL"), self.find("mInnerGlow.mFlicker.TEXTLABEL"), self.find("mOuterGlow.mFlicker.TEXTLABEL")};
    }
    void set_title(const std::u16string& str) { // SetTitle, 0x7481
        for (auto* label : labels()) if (label) label->set_text(str);
        const auto* title = self.find("mTitle.TEXTLABEL");
        const float width = title ? title->width() : 0.f;
        if (auto* glow = self.child("mGlow"); glow && glow->native)
            if (auto* g = dynamic_cast<Glow*>(static_cast<NativeClass*>(glow->native.get()))) g->set_length(width);
        if (auto* c = self.find("mIcons.mCoop")) c->set_x(width);
    }
    void set_coop(bool selected) { // SetCoop, 0x75c8
        auto* c = self.find("mIcons.mCoop");
        if (!c) return;
        if (!coop) c->goto_label("none", true);
        else if (coop_complete) c->goto_label(selected ? "check_on" : "check_off", true);
        else c->goto_label(selected ? "coop_on" : "coop_off", true);
    }
    void set_state(std::string_view s) { // SetState, 0x76b0
        script = std::string(s);
        const bool selected = s == "selected";
        std::uint32_t colour = off_colour;
        if (s == "selected") colour = on_colour;
        else if (s == "unselected") colour = off_colour;
        else if (s == "disabled") colour = disabled_colour;
        else if (s == "highlight") colour = highlight_colour;
        else return;
        self.goto_label(s, true);
        set_coop(selected);
        for (const char* icon : {"mIcons.mCheck", "mIcons.mOwned", "mIcons.mKilled"})
            if (auto* i = self.find(icon)) i->goto_label(selected ? "selected" : "unselected", true);
        if (auto* title = self.find("mTitle.TEXTLABEL")) title->set_text_colour(colour);
        for (const char* glow : {"mGlow", "mOuterGlow", "mInnerGlow"})
            if (auto* g = self.child(glow)) g->set_visible(selected);
    }
};

HighlightText* highlight(AptInstance* i) {
    return i && i->native ? dynamic_cast<HighlightText*>(static_cast<NativeClass*>(i->native.get())) : nullptr;
}

// FECrossBarScreenMode_* constants in the order the executable registers them (0x830274f0).
enum ScreenMode { refresh_menu, refresh_option, initialise_menu, initialise_sub_option, init_sub_option_online_team, refresh_dlc_banner };
constexpr std::array<std::string_view, 6> screen_mode_names{
    "FECrossBarScreenMode_RefreshMenu", "FECrossBarScreenMode_RefreshOption", "FECrossBarScreenMode_InitialiseMenu",
    "FECrossBarScreenMode_InitialiseSubOption", "FECrossBarScreenMode_InitSubOptionOnlineTeam", "FECrossBarScreenMode_RefreshDLCBanner"};

} // namespace

// core_menu.apt `__Packages.core_menu` (init action 0xbfb4).
struct CrossbarScreen::CoreMenu final : NativeClass {
    static constexpr int max_subcats = 8, max_cats = 11, null_item = 1, max_sub_options = 6; // GetMaxSubOptions 0x825B7238
    static constexpr float submenu_linespacing = 30.f, submenu_spacing = 50.f;
    static constexpr float column_y = 225.f, max_fill = 462.f, base_spacing = 44.f, select_margin = 9.f;

    CrossbarScreen& owner;
    AptInstance& screen;
    CrossbarMenuModel& model;
    int menu_index = 0, option_index = 0, state = 0, button_presses = 0;
    float category_x = 0.f;
    bool initialised = false;

    CoreMenu(CrossbarScreen& o, AptInstance& s, CrossbarMenuModel& m) : owner(o), screen(s), model(m) {}

    AptInstance* at(std::string_view path) { return screen.find(path); }
    AptInstance* sub(int i) { return at("mColumnAnim.mColumn.mSubcat" + std::to_string(i)); }
    AptInstance* cat(int i) { return screen.child("cat" + std::to_string(i)); }

    // Constructor body (0xbfcf).
    void construct() {
        screen.stop();
        if (auto* label = at("mDLC.textLabel")) {
            label->set_auto_size_left(true);
            if (label->width() > 280.f) {
                const float k = 280.f / label->width();
                label->set_xscale(100.f * k);
                label->set_yscale(100.f * k);
                label->set_y(81.f + label->height() * (1.f - k) / 2.f);
            }
        }
        if (model.facts.demo) if (auto* dlc = at("mDLC")) dlc->set_visible(false);
        // mSubColumn (menu_picker) is hidden until a sub-option list opens: GetMaxSubOptions() = 6, SetItemOffset(30),
        // SetNumOptions(6 - NULL_ITEM).
        if (auto* column = at("mColumnAnim.mSubColumn")) column->set_visible(false);
        picker_allocate(max_sub_options - null_item);
        progression();
        register_screen();
    }

    void progression() { // 0xc0c6
        auto* panel = at("mProgressionPanel");
        if (!panel) return;
        const auto& p = model.progression.values;
        auto label = [&](const char* path) { return panel->find(path); };
        auto boards = [&](std::int64_t v) { return u"#" + format_number(v); };
        if (p[0] < 0) { panel->goto_label("welcome", true); return; }
        if (p[0] < 6) {
            panel->goto_label("progress", true);
            if (auto* t = label("mTitle.titleText")) {
                const std::u16string args[2] = {format_number(p[0] + 1), format_number(p[1])};
                t->set_text(format_custom(model.localize("ID_CROSSBAR_BOARD_SALES_MILESTONE"), args));
            }
            auto place = [&](const char* name, std::int64_t value, bool right) {
                auto* clip = panel->child(name);
                auto* text = label((std::string(name) + ".textLabel").c_str());
                if (!clip || !text) return;
                text->set_auto_size_left(true);
                text->set_text(boards(value));
                if (right) clip->set_x(492.f - text->width() - 21.f);
            };
            place("mBoardsales", p[4], true);
            place("mStart", p[2], false);
            place("mGoal", p[3], true);
            auto* arrow = panel->child("mMilestoneArrow");
            auto* goal = panel->child("mGoal");
            if (arrow && goal) {
                arrow->set_x(goal->x() - 12.f);
                const auto* start_text = label("mStart.textLabel");
                if (auto* core = arrow->child("mCore")) core->set_width(arrow->x() - (start_text ? start_text->width() : 0.f) - 74.f);
            }
            if (auto* fill = label("mBar.mFill")) {
                const double span = static_cast<double>(p[3]) - p[2];
                const auto ratio = static_cast<float>(span != 0.0 ? (static_cast<double>(p[4]) - p[2]) / span : 0.0);
                const float target = ratio * fill->width();
                fill->set_width(max_fill > target ? target : max_fill);
            }
            return;
        }
        panel->goto_label("finish", true);
        auto* sales = panel->child("mBoardsales");
        auto* text = label("mBoardsales.textLabel");
        if (sales && text) {
            text->set_auto_size_left(true);
            text->set_text(boards(p[4]));
            sales->set_x(492.f - text->width() - 21.f);
            if (auto* arrow = panel->child("mFinishArrow")) arrow->set_x(sales->x() - 12.f);
        }
    }

    void register_screen() { // RegisterScreen 0xc2f5 -> ScreenManager.OnLoaded (screenmanager.apt 0x289)
        owner.events_.push_back("Game.OnScreenLoaded");
        screen.goto_label("intro", true);
    }

    void set_state(int s) { // SetState 0xc35a
        state = s;
        switch (s) {
        case refresh_menu: set_category(); break;
        case refresh_option: set_index(); break;
        case initialise_menu: initialize_menu(); break;
        case initialise_sub_option: initialize_sub_option(); break;
        case init_sub_option_online_team: button_presses++; initialize_sub_option(); break;
        case refresh_dlc_banner: update_dlc_banner(); break;
        default: break;
        }
        update_helper_text();
    }

    void initialize_menu() { // InitializeMenu 0xc42f
        if (!model.facts.dlc_enabled) { if (auto* dlc = at("mDLC")) dlc->set_visible(false); }
        else update_dlc_banner();
        auto* mode_label = at("mTitle.mMode.textLabel");
        if (mode_label) {
            mode_label->set_auto_size_left(true);
            mode_label->set_text(model.mode_title());
            const float w = mode_label->width();
            if (auto* column = at("mTitle.mColumn")) column->set_x(w + 23.f);
            if (auto* arrow = at("mTitle.mArrow")) arrow->set_x(w + 3.f);
        }
        const int menus = model.num_menus();
        if (auto* c0 = cat(0)) category_x = c0->x();
        for (int i = 0; i < max_cats; ++i) {
            auto* c = cat(i);
            if (!c) continue;
            if (i < menus) {
                const auto icon = model.menu_icon_name(i);
                c->goto_label(i == 0 ? "selected" : "stopunselected", true);
                if (auto* s = c->child("mIconSelected")) s->goto_label(icon, true);
                if (auto* u = c->child("mIconUnselected")) u->goto_label(icon, true);
            } else {
                c->set_visible(false);
            }
        }
        set_index();
        set_category();
        screen.goto_label("animatein", true);
        initialised = true;
    }

    void update_column(int category) { // UpdateColumn 0xc5dc
        const int options = model.num_options(category);
        option_index = model.current_option_index();
        if (auto* t = at("mTitle.mColumn.textLabel")) t->set_text(model.menu_name(category));
        if (auto* title = at("mTitle")) title->goto_label("bounce", true);
        for (int i = 0; i < max_subcats; ++i) {
            auto* row = sub(i);
            if (!row) continue;
            if (i >= options) { row->set_visible(false); continue; }
            row->set_visible(true);
            auto* text = highlight(row->child("mText"));
            if (!model.item_enabled(i, category)) { row->goto_label("disabled", true); if (text) text->set_state("disabled"); }
            else if (i == option_index) { row->goto_label("selected", true); if (text) text->set_state("selected"); }
            else { row->goto_label("stopunselected", false); if (text) text->set_state("unselected"); }
            if (text) text->set_title(model.option_name(i, category));
            if (auto* icon = row->child("mIcon")) icon->goto_label(model.option_icon_name(i, category), true);
        }
        if (auto* column = at("mColumnAnim.mColumn"))
            if (auto* c = cat(category)) column->set_x(c->x());
        position_column();
    }

    void set_category() { // SetCategory 0xc7c5
        if (auto* c = cat(menu_index)) c->goto_label("unselected", true);
        menu_index = model.current_menu_index();
        if (auto* c = cat(menu_index)) c->goto_label("selected", true);
        update_column(menu_index);
    }

    void set_index() { // SetIndex 0xc826
        if (auto* row = sub(option_index)) {
            auto* text = highlight(row->child("mText"));
            const bool enabled = model.item_enabled(option_index, menu_index);
            row->goto_label(enabled ? "unselected" : "disabled", true);
            if (text) text->set_state(enabled ? "unselected" : "disabled");
        }
        option_index = model.current_option_index();
        if (auto* row = sub(option_index)) {
            row->goto_label("selected", true);
            if (auto* text = highlight(row->child("mText"))) text->set_state("selected");
        }
        position_column();
    }

    // ---- mSubColumn: the subset of menu_picker.apt (Menu_Picker_Component) core_menu uses. CreateItemMovieClips attaches
    // ITEMLABEL "Item"+i, HEADER "Header"+i, CHECKITEM "Check"+i (depths 3i..3i+2, _y = mLineSpacing*i) into
    // mMenuPicker.mItemGroup; UpdateText titles the standard items; SetTextState is the item's mText.SetState.
    int picker_clips = 0;
    AptInstance* picker_group() { return at("mColumnAnim.mSubColumn.mMenuPicker.mItemGroup"); }
    void picker_allocate(int n) {
        if (auto* picker = at("mColumnAnim.mSubColumn.mMenuPicker"))
            for (int i = 0; i < 8; ++i) if (auto* dummy = picker->child("dummy" + std::to_string(i))) dummy->set_visible(false); // HideDummyDisplay
        auto* group = picker_group();
        if (!group) { owner.events_.push_back("core_menu: no mSubColumn.mMenuPicker.mItemGroup"); return; }
        int depth = 0;
        for (int i = 0; i < n; ++i)
            for (const auto& [linkage, prefix] : {std::pair<const char*, const char*>{"ITEMLABEL", "Item"}, {"HEADER", "Header"}, {"CHECKITEM", "Check"}})
                if (auto* clip = group->player().attach(*group, linkage, prefix + std::to_string(i), depth++)) {
                    clip->set_y(submenu_linespacing * static_cast<float>(i));
                    clip->set_visible(false);
                }
        picker_clips = n;
    }
    void picker_update(const std::vector<std::u16string>& items, int value) { // Clear + AddItem* + SetValue + Update (UpdateText)
        auto* group = picker_group();
        if (!group) return;
        for (int i = 0; i < picker_clips; ++i) {
            const auto index = std::to_string(i);
            if (auto* header = group->child("Header" + index)) header->set_visible(false);
            if (auto* check = group->child("Check" + index)) check->set_visible(false);
            auto* item = group->child("Item" + index);
            if (!item) continue;
            const bool used = i < static_cast<int>(items.size());
            item->set_visible(used);
            if (!used) continue;
            item->set_x(0.f);
            if (auto* text = highlight(item->child("mText"))) {
                text->set_title(items[static_cast<std::size_t>(i)]);
                text->set_state(i == value ? "selected" : "unselected"); // OnMenuGetItemEnabled is true for every row
            }
        }
    }
    void initialize_sub_option() { // InitializeSubOption 0xc8ff
        std::vector<std::u16string> items;
        const int n = model.num_sub_options();
        for (int i = 0; i < n; ++i) items.push_back(model.sub_option_name(i));
        picker_update(items, model.sub_option());
        auto* column = at("mColumnAnim.mSubColumn");
        auto* main_column = at("mColumnAnim.mColumn");
        if (column && main_column) {
            if (auto* c = cat(menu_index)) column->set_x(c->x() + submenu_spacing);
            const auto* row = sub(option_index);
            const float y = main_column->y() + (row ? row->y() : 0.f) - (submenu_linespacing * static_cast<float>(n) / 2.f + 6.f);
            column->set_y(y < main_column->y() ? main_column->y() : y);
        }
        for (int i = 0; i < max_subcats; ++i)
            if (auto* row = sub(i)) {
                if (auto* t = row->child("mText")) t->set_visible(false);
                if (auto* h = row->child("mHelptext")) h->set_visible(false);
            }
        if (column) column->set_visible(true);
    }
    void move_sub_option() { // the picker's PrevValue / NextValue -> SetValue (UpdateHelperText first, as UpdateInput does)
        update_helper_text();
        std::vector<std::u16string> items;
        for (int i = 0, n = model.num_sub_options(); i < n; ++i) items.push_back(model.sub_option_name(i));
        picker_update(items, model.sub_option());
    }
    void close_sub_option() { // UpdateInput 0xccb9, level 1 + AptPrevious
        button_presses = 0;
        state = refresh_option;
        if (auto* column = at("mColumnAnim.mSubColumn")) column->set_visible(false);
        update_helper_text();
        for (int i = 0; i < max_subcats; ++i)
            if (auto* row = sub(i)) {
                if (auto* t = row->child("mText")) t->set_visible(true);
                if (auto* h = row->child("mHelptext")) h->set_visible(true);
            }
    }

    void update_dlc_banner() { // UpdateDLCBanner 0xcae1: image_renderer.LoadRX2Texture, not ported
        if (auto* image = at("mDLC.dlcImage")) image->set_visible(true);
        owner.events_.push_back("core_menu.UpdateDLCBanner (image_renderer not ported)");
    }

    void update_helper_text() { // UpdateHelperText 0xcb62
        if (auto* help = at("mColumnAnim.mColumn.mSubcat" + std::to_string(option_index) + ".mHelptext.labelText"))
            help->set_text(model.option_helper_description());
    }

    void position_column() { // PositionColumn 0xcbc5
        auto* column = at("mColumnAnim.mColumn");
        if (!column) return;
        column->set_y(option_index == 0 ? column_y + select_margin : column_y);
        for (int i = 1; i < max_subcats; ++i) {
            auto* row = sub(i);
            auto* previous = sub(i - 1);
            if (!row || !previous) continue;
            float y = previous->y() + base_spacing;
            if (i == option_index || i == option_index + 1) y += select_margin;
            row->set_y(y);
        }
    }
};

// ---------------------------------------------------------------- FE background blur

void FeBlur::request(bool on, bool reset) { // sub_825C6C28
    if (requested == on || !on) { requested = on; return; }
    requested = true;
    if (reset) { tint[0] = tint[1] = tint[2] = 255; radius[0] = radius[1] = 0.f; }
}

void FeBlur::update() { // sub_825C08B0
    constexpr float step = 0.8f, max_radius = 8.f;
    constexpr int tint_step = 15;
    if (requested) {
        for (int& c : tint) c -= tint_step;
        for (float& r : radius) r += step;
        const int floors[3] = {dark ? 30 : 90, dark ? 30 : 85, dark ? 30 : 81};
        for (int i = 0; i < 3; ++i) if (tint[i] <= floors[i]) tint[i] = floors[i];
        for (float& r : radius) if (r >= max_radius) r = max_radius;
        enabled = true;
        return;
    }
    if (lit) { // flag B: the radius ramps, the tint is put back to 255 (no darkening)
        for (int& c : tint) c = 255;
        for (float& r : radius) r = std::min(r + step, max_radius);
        enabled = true;
        return;
    }
    for (int& c : tint) c += tint_step;
    for (float& r : radius) r -= step;
    for (int& c : tint) if (c >= 255) c = 255;
    for (float& r : radius) if (r <= 0.f) r = 0.f;
    if (radius[0] <= 0.f && radius[1] <= 0.f && tint[0] >= 255 && tint[1] >= 255) enabled = false;
}

// ---------------------------------------------------------------- screen manager

CrossbarScreen::CrossbarScreen(Movies movies, CrossbarMenuModel& model) : movies_(std::move(movies)), model_(model) {
    if (!movies_.core_menu) throw std::runtime_error("crossbar: core_menu movie missing");
}

CrossbarScreen::~CrossbarScreen() {
    screen_.reset();
    dimmer_.reset();
}

void CrossbarScreen::open(bool pause_blur) {
    if (screen_) return;
    play_native_sound("FE_SOUND_CROSSBAR_IN"); // StartHub OnEnter 8261B1F0: also when a page over it closes
    model_.close_sub_options(); // StartHub OnEnter: menu level 1
    model_.settle_option();
    events_.push_back("ScreenManager.OpenScreen main/core_menu.swf");
    closing_ = destroy_pending_ = false;
    screen_clock_ = {};
    screen_ = std::make_unique<AptPlayer>(movies_.core_menu, this);
    if (pause_blur) { blur_.dark = false; blur_.request(true, false); }
    if (use_dimmer) call(AptValue::path("_global.ScreenManager"), "ActivateDimmer", std::array<AptValue, 1>{AptValue::of(true)});
}

bool CrossbarScreen::ready() const { return core_ && core_->initialised && !closing_; }

void CrossbarScreen::close(bool pause_blur) {
    if (!screen_ || closing_) return;
    closing_ = true;
    play_native_sound("FE_SOUND_CROSSBAR_OUT"); // OnLeave 8261B000: also when a page opens over it
    events_.push_back("ScreenManager.CloseScreen");
    screen_->root().goto_label("outro", true);
    screen_->flush_actions();
    if (pause_blur) blur_.request(false, false);
    if (use_dimmer) call(AptValue::path("_global.ScreenManager"), "ActivateDimmer", std::array<AptValue, 1>{AptValue::of(false)});
}

void CrossbarScreen::set_screen_state(int state) {
    events_.push_back("ScreenManager.SetScreenState " + std::string(screen_mode_names[static_cast<std::size_t>(state)]));
    if (core_) core_->set_state(state);
    if (screen_) screen_->flush_actions();
}

void CrossbarScreen::navigate_menu(int delta) {
    if (!core_ || !core_->initialised || closing_) return;
    if (model_.move_menu(delta)) {
        // RECOVERED (TU3 StartHub ReceiveInput 8261B560, keys 14 / 15): GlobalFEPlaySound fe crossbar_left (key low half
        // 0x5DF24641) / crossbar_right (0x4D8283E0) on a section change; core_menu itself plays nothing here.
        play_native_sound(delta < 0 ? "FE sound 0x5DF24641" : "FE sound 0x4D8283E0");
        set_screen_state(refresh_menu);
    }
}

void CrossbarScreen::navigate_option(int delta) {
    if (!core_ || !core_->initialised || closing_) return;
    if (model_.move_option(delta)) {
        // 8261B560, keys 12 / 13: these rows are the state's own, not a menu_picker (the sub-options below are one).
        play_native_sound(delta < 0 ? "FE_SOUND_CROSSBAR_UP" : "FE_SOUND_CROSSBAR_DOWN");
        set_screen_state(refresh_option);
    }
}

void CrossbarScreen::open_sub_options() { // 0x8261DA58: level 2, sub-option 0, SetScreenState(InitialiseSubOption)
    if (!core_ || !core_->initialised || closing_) return;
    model_.open_sub_options();
    set_screen_state(initialise_sub_option);
}

void CrossbarScreen::navigate_sub_option(int delta) {
    if (!core_ || !core_->initialised || closing_ || model_.menu_level() != 2) return;
    if (!model_.move_sub_option(delta)) return;
    // The sub-column uses the same retail Menu_Picker_Component as the main
    // option list; native input must publish its value-change sound as well.
    play_native_sound(delta < 0 ? "FE_SOUND_CORE_NAV_UP" : "FE_SOUND_CORE_NAV_DOWN");
    core_->move_sub_option();
    if (screen_) screen_->flush_actions();
}

void CrossbarScreen::close_sub_options() {
    if (!core_ || model_.menu_level() != 2) return;
    model_.close_sub_options();
    core_->close_sub_option();
    if (screen_) screen_->flush_actions();
}

void CrossbarScreen::tick(AptPlayer& player, Clock& clock, double seconds) {
    const double frame = std::max(1u, player.milliseconds_per_frame()) / 1000.0;
    clock.carry += seconds;
    for (int steps = 0; clock.carry >= frame && steps < 16; ++steps) {
        clock.carry -= frame;
        player.advance();
        if (destroy_pending_) break;
    }
    if (clock.carry > frame * 16) clock.carry = 0.0;
}

void CrossbarScreen::update(double seconds) {
    if (screen_) tick(*screen_, screen_clock_, seconds);
    if (destroy_pending_) {
        // ScreenManager.OutroComplete -> DestroyScreen: core_menu.Destroy, unloadClip.
        screen_.reset();
        core_.reset();
        destroy_pending_ = closing_ = false;
        events_.push_back("ScreenManager.DestroyScreen");
    }
    if (dimmer_) tick(*dimmer_, dimmer_clock_, seconds);
    // INFERRED: the FE manager updates once per 30 Hz game frame.
    constexpr double fe_update = 1.0 / 30.0;
    blur_clock_.carry = std::min(blur_clock_.carry + seconds, fe_update * 16);
    while (blur_clock_.carry >= fe_update) { blur_clock_.carry -= fe_update; blur_.update(); }
}

void CrossbarScreen::render(std::vector<render::UiVertex>& vertices, std::vector<render::UiBatch>& batches) const {
    // main.apt places gDimmer below the screen layer, so the dimmer composites first.
    if (dimmer_) dimmer_->render(vertices, batches);
    if (screen_) screen_->render(vertices, batches);
}

std::vector<std::string> CrossbarScreen::take_sounds() { return std::exchange(sounds_, {}); }

std::vector<std::string> CrossbarScreen::warnings() const {
    std::vector<std::string> out;
    if (screen_) out = screen_->warnings();
    if (dimmer_) out.insert(out.end(), dimmer_->warnings().begin(), dimmer_->warnings().end());
    return out;
}

bool CrossbarScreen::construct(AptInstance& instance, std::string_view export_name) {
    if (export_name == "HighlightText") {
        instance.native = std::static_pointer_cast<void>(std::shared_ptr<NativeClass>(std::make_shared<HighlightText>(instance)));
        return true;
    }
    if (export_name == "glow") {
        instance.native = std::static_pointer_cast<void>(std::shared_ptr<NativeClass>(std::make_shared<Glow>(instance)));
        return true;
    }
    events_.push_back("class not ported: " + std::string(export_name));
    return true; // keep the crossbar on its native ports; its movies' class code is not run
}

// Every `_global` member resolves to a host path or constant, as before the ActionScript
// runtime existed, so the crossbar movies' own class definitions are skipped.
AptValue CrossbarScreen::global(std::string_view name) { return get(AptValue::path("_global"), name); }

AptValue CrossbarScreen::new_object(AptInstance& caller, std::string_view class_name, std::span<const AptValue>) {
    if (class_name != "core_menu") { events_.push_back("new " + std::string(class_name) + " (not ported)"); return AptValue::null_value(); }
    core_ = std::make_shared<CoreMenu>(*this, caller, model_);
    caller.native = std::static_pointer_cast<void>(std::shared_ptr<NativeClass>(core_));
    core_->construct();
    return AptValue::path("screen");
}

AptValue CrossbarScreen::get(const AptValue& object, std::string_view member) {
    if (object.kind == AptValue::Kind::path && object.text == "_global")
        for (std::size_t i = 0; i < screen_mode_names.size(); ++i)
            if (member == screen_mode_names[i]) return AptValue::of(static_cast<double>(i));
    if (object.kind == AptValue::Kind::path && object.text == "screen" && member == "Id") return AptValue::of(0.0);
    return AptHost::get(object, member);
}

void CrossbarScreen::call(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.kind != AptValue::Kind::path) return;
    if (object.text == "_global.ScreenManager") {
        if (method == "IntroComplete") {
            events_.push_back("Game.OnScreenIntroComplete");
            set_screen_state(initialise_menu);
        } else if (method == "OutroComplete") {
            events_.push_back("Game.OnScreenOutroComplete");
            destroy_pending_ = true;
        } else if (method == "ActivateDimmer") { // screenmanager.apt 0x4e9
            const bool enable = !args.empty() && args[0].kind == AptValue::Kind::boolean && args[0].boolean;
            if (enable == dimmer_enabled_ || !movies_.dimmer) return;
            if (!dimmer_) { dimmer_ = std::make_unique<AptPlayer>(movies_.dimmer, this); dimmer_clock_ = {}; }
            dimmer_->root().goto_label(enable ? "intro" : "outro", true);
            dimmer_->flush_actions();
            dimmer_enabled_ = enable;
            events_.push_back(std::string("ScreenManager.ActivateDimmer ") + (enable ? "true" : "false"));
        } else {
            events_.push_back("ScreenManager." + std::string(method));
        }
        return;
    }
    if (object.text == "_global.Audio" && method == "PlaySound") {
        sounds_.push_back(args.empty() ? std::string() : args[0].to_string());
        return;
    }
    events_.push_back("unhandled call " + object.text + "." + std::string(method));
}

} // namespace skate3::assets
