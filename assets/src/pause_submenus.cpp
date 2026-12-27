// SPDX-License-Identifier: GPL-3.0-only
// Native sides of the pause crossbar's offline submenus (evidence: research/PAUSE_SUBMENUS.md).
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/cheat_codes.hpp"
#include "skate3/assets/profile_save.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/park_godhand.hpp"
#include "skate3/assets/save_hooks.hpp"
#include <algorithm>
#include <iostream>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <tuple>
namespace skate3::assets {
namespace {
std::vector<std::vector<std::string>> read_records(const std::filesystem::path& file) {
    std::vector<std::vector<std::string>> out;
    skate3::io::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::vector<std::string> fields;
        std::size_t start = 0;
        for (;;) {
            const auto tab = line.find('\t', start);
            fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
            if (tab == std::string::npos) break;
            start = tab + 1;
        }
        out.push_back(std::move(fields));
    }
    return out;
}
double arg_number(std::span<const AptValue> args, std::size_t i) { return i < args.size() ? args[i].to_number() : 0.0; }
// The D-pad on the pages that step through their items themselves (a list's picker plays its own).
const char* nav_sound(FeInput in) {
    return in == FeInput::up ? "FE_SOUND_CORE_NAV_UP" : in == FeInput::down ? "FE_SOUND_CORE_NAV_DOWN" : in == FeInput::left ? "FE_SOUND_CORE_NAV_LEFT" : "FE_SOUND_CORE_NAV_RIGHT";
}
std::string utf8(const std::u16string& s) {
    std::string out;
    for (char16_t c : s) {
        if (c < 0x80) out.push_back(static_cast<char>(c));
        else if (c < 0x800) { out.push_back(static_cast<char>(0xC0 | (c >> 6))); out.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        else { out.push_back(static_cast<char>(0xE0 | (c >> 12))); out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
    }
    return out;
}
} // namespace
// The characters TU3's keyboard state takes for masks 0 / 1: the accepted text is checked against the localized
// ALL_VALID_ALPHANUMERIC_CHARACTERS (0x82639590); a miss shows popup 0x107 (ID_COMMON_WARNING_TITLE /
// ID_VIRTUALKEYBOARD_ALPHA_NUMERIC_STRING_ERROR / ID_COMMON_OK) and the keyboard again. HOST: the entry popup checks each typed
// key against the set instead (TextEdit::valid_characters). Empty without that string: letters, digits and space.
std::string keyboard_characters(const std::function<std::u16string(std::string_view)>& localize) {
    constexpr std::string_view id = "ALL_VALID_ALPHANUMERIC_CHARACTERS";
    if (!localize) return {};
    const std::string set = utf8(localize(id));
    return set == id ? std::string() : set;
}
namespace {
// gFETrickGuideGestures (TU3 0x830273C8): the gesture_item symbol suffix per eSk8ControllerGesture; 58/59 map to "".
constexpr std::array<const char*, 58> kGestures{
    "", "grind_5_0_Grind", "grind_fs_5_0", "grind_fs_bluntslide", "grind_fs_boardslide", "grind_fs_crooks", "grind_fs_lipslide",
    "grind_fs_noseblunt", "grind_fs_overcrooks", "grind_fs_salad", "grind_fs_noseslide", "grind_fs_tailslide", "grind_nose_grind",
    "grind_fs_feeble", "grind_fs_smith", "grind_fs_willie", "grind_fs_overwillie", "nollie", "nollie_360_flip", "nollie_360_hardflip",
    "nollie_360_heelflip", "nollie_360_inward_heel", "nollie_360popshuvit", "nollie_fs_360popshuvit", "nollie_fs_popshuvit",
    "nollie_hardflip", "nollie_heelflip", "nollie_inward_heelflip", "nollie_kickflip", "nollie_popshuvit", "nollie_varial_flip",
    "nollie_varial_heelflip", "nollie_fs_popshuvit_late", "nollie_popshuvit_late", "nollie_underflip_shuv", "nollie_underflip_heelflip",
    "nollie_underflip_kickflip", "ollie", "ollie_360_flip", "ollie_360_hardflip", "ollie_360_heelflip", "ollie_360_inward_heelflip",
    "ollie_360popshuvit", "ollie_fs_360popshuvit", "ollie_fs_popshuvit", "ollie_hardflip", "ollie_heelflip", "ollie_inward_heelflip",
    "ollie_kickflip", "ollie_popshuvit", "ollie_varial_heelflip", "ollie_varial_kickflip", "ollie_underflip_kickflip",
    "ollie_underflip_shuv", "ollie_fs_popshuvit_late", "ollie_popshuvit_late", "ollie_underflip_heelflip", "revert"};
// off_83027350: the button_%s glyph per trick-guide button id (default layout, no swap).
constexpr std::array<const char*, 28> kButtons{
    "", "Back", "Start", "A", "B", "Y", "X", "R_Trigger", "L_Trigger", "L_Bumper", "R_Bumper", "L3_Click", "R3_Click", "Stick_Right_Up",
    "Stick_Right_Down", "Stick_Right_L", "Stick_Right_R", "Stick_Right", "DPad_Up", "DPad_Down", "DPad_Left", "DPad_Right",
    "Stick_Left_Up", "Stick_Left_Down", "Stick_Left_L", "Stick_Left_R", "Stick_Left", "DPad"};
constexpr std::array<const char*, 4> kConnectors{"", "Plus", "Arrow", "Or"};
} // namespace

TrickInputs trick_inputs(const AttribDatabase& db, const AttribCollection& record) {
    TrickInputs out{};
    const auto f = db.resolve_field(record, 0x03ACC9F200807B87ull);
    if (!f || !f->value || !f->value->array) return out;
    std::size_t k = 0;
    for (const auto& item : f->value->array->items) {
        for (std::size_t w = 0; w < 3 && k < 12 && item.size() >= 4 * (w + 1); ++w, ++k)
            out[k] = static_cast<int>(item[4 * w] << 24 | item[4 * w + 1] << 16 | item[4 * w + 2] << 8 | item[4 * w + 3]);
        if (k >= 12) break;
    }
    return out;
}
TrickInputs trick_inputs(const AttribDatabase& db, std::string_view name) {
    std::string key(name); // StringToLowerCaseKey
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto* record = db.find_collection("scoring_trick", key);
    if (!record) record = db.find_collection("scoring_tutorial", key);
    return record ? trick_inputs(db, *record) : TrickInputs{};
}
AptValue trick_input_row(const TrickInputs& inputs) {
    const auto name = [](const auto& names, int i) { return AptValue::of(i >= 0 && i < static_cast<int>(names.size()) ? names[static_cast<std::size_t>(i)] : ""); };
    std::vector<AptValue> out{AptValue::of(0)};
    int count = 0;
    for (std::size_t s = 0; s < inputs.size(); s += 3) {
        if (inputs[s] || inputs[s + 1]) ++count;
        out.push_back(name(kGestures, inputs[s]));
        out.push_back(name(kButtons, inputs[s + 1]));
        out.push_back(name(kConnectors, inputs[s + 2]));
    }
    out[0] = AptValue::of(count);
    return AptValue::of(AptScript::make_array(std::move(out)));
}

// ================================================================ Trick Guide
TrickGuideScreen::TrickGuideScreen(std::shared_ptr<const AptMovieContext> movie)
    : RetailScreen(std::move(movie), "TrickGuide", {"FETrickTutorial", "Tricks"}) {}
// ==== trick guide ==== the menu straight from the game's db.big (tools/menus/export_menu_data.py's export, done at run time):
// categories in gFETrickGuideCategories order (0x830274B0), each one's sub-category refs (Hash_57035D975F71D506), a sub-category's
// tricks = the scoring_trick collections whose MenuCategory names it, sorted by Hash_F9E5D2F69066E925 (then by key).
bool TrickGuideScreen::load_db() {
    std::error_code ec;
    if (db_big.empty() || !skate3::io::is_regular_file(db_big, ec)) return false;
    try {
        const auto db = load_attrib_database(db_big);
        constexpr std::uint64_t kTitle = 0x7296FFD6010D73EFull, kDesc = 0x273DF7D4EE7A4C1Cull, kSubs = 0x57035D975F71D506ull,
                                kHasTricks = 0xA990472B974734C3ull, kTrickTitle = 0x843613E915014627ull,
                                kTrickDesc = 0x4663ADFED2CD5EF7ull, kTrickSort = 0xF9E5D2F69066E925ull,
                                kAnim = 0x3B71EA27D53D7C4Full, kCamera = 0x3D3A79F16DCB54BBull, kTrack = 0xFB37E863C5C1700Dull;
        const auto field = [&](const AttribCollection& c, std::uint64_t key) -> const AttribValue* {
            const auto f = db.resolve_field(c, key);
            return f ? f->value : nullptr;
        };
        const auto text_of = [&](const AttribCollection& c, std::uint64_t key) {
            const auto* v = field(c, key);
            std::string s;
            if (v && v->is_text() && !v->array) s = v->text();
            return s == "#ATTRIB_MISSING_STRING" ? std::string() : s;
        };
        const auto int_of = [&](const AttribCollection& c, std::uint64_t key, int fallback) {
            const auto* v = field(c, key);
            if (!v || v->array || v->raw.empty()) return fallback;
            const auto& r = v->raw;
            if (v->def && v->def->size == 1) return static_cast<int>(r[0]);
            if (v->def && v->def->size == 2) return static_cast<int>(static_cast<std::int16_t>(r[0] << 8 | r[1]));
            return r.size() >= 4 ? v->as_int32() : fallback;
        };
        const std::uint64_t camera_class = attrib_hash64("trickbook_camera_tracks");
        const auto demo_of = [&](const AttribCollection& c, Item& item) { // SetNewTrickName: the clip and its camera track
            item.anim = text_of(c, kAnim);
            // Attrib::Gen::ClassRefSpec_trickbook_camera_tracks: 16 bytes {u64 key, u64}, the class implied by the type
            if (const auto* ref = field(c, kCamera); ref && !ref->array && ref->raw.size() >= 8) {
                std::uint64_t key = 0;
                for (std::size_t b = 0; b < 8; ++b) key = key << 8 | ref->raw[b];
                if (key)
                    if (const auto* tracks = db.find_collection(camera_class, key)) item.camera = int_of(*tracks, kTrack, -1);
            }
        };
        const std::uint64_t trick_class = attrib_hash64("scoring_trick"), menu_category = attrib_hash64("MenuCategory");
        std::vector<Item> categories;
        for (const char* name : {"flip_tricks", "air_tricks", "grinds", "manuals", "hall_of_meat", "other_tricks", "actions", "terminology"}) {
            const auto* cat = db.find_collection("scoring_trickcategory", name);
            if (!cat) continue;
            Item c{text_of(*cat, kTitle), text_of(*cat, kDesc)};
            if (const auto* subs = field(*cat, kSubs); subs && subs->array)
                for (const auto& ref : subs->array->items) {
                    if (ref.size() < 16) continue;
                    std::uint64_t class_key = 0, key = 0;
                    for (int b = 0; b < 8; ++b) { class_key = class_key << 8 | ref[static_cast<std::size_t>(b)]; key = key << 8 | ref[static_cast<std::size_t>(8 + b)]; }
                    const auto* sub = db.find_collection(class_key, key);
                    if (!sub) continue;
                    Item s{text_of(*sub, kTitle), text_of(*sub, kDesc)};
                    s.has_tricks = int_of(*sub, kHasTricks, 0) != 0;
                    s.slots = trick_inputs(db, *sub);
                    demo_of(*sub, s);
                    if (s.has_tricks) {
                        std::vector<std::tuple<int, std::uint64_t, const AttribCollection*>> tricks;
                        for (const auto& t : db.collections()) {
                            if (t.class_key != trick_class) continue;
                            const auto* mc = field(t, menu_category);
                            if (mc && !mc->array && mc->raw.size() >= 24 && mc->refspec().key == sub->key) tricks.emplace_back(int_of(t, kTrickSort, 0), t.key, &t);
                        }
                        std::sort(tricks.begin(), tricks.end(), [](const auto& a, const auto& b) {
                            return std::get<0>(a) != std::get<0>(b) ? std::get<0>(a) < std::get<0>(b) : std::get<1>(a) < std::get<1>(b);
                        });
                        for (const auto& [sort, key2, t] : tricks) {
                            Item ti{text_of(*t, kTrickTitle), text_of(*t, kTrickDesc)};
                            ti.slots = trick_inputs(db, *t);
                            demo_of(*t, ti);
                            s.children.push_back(std::move(ti));
                        }
                    }
                    c.children.push_back(std::move(s));
                }
            categories.push_back(std::move(c));
        }
        if (categories.empty()) return false;
        categories_ = std::move(categories);
        std::size_t tricks = 0;
        for (const auto& c : categories_) for (const auto& s : c.children) tricks += s.children.size();
        events.push_back("TrickGuide: " + std::to_string(categories_.size()) + " categories, " + std::to_string(tricks) + " tricks from " + db_big.string());
        return true;
    } catch (const std::exception& e) {
        events.push_back(std::string("TrickGuide: db.big unreadable: ") + e.what());
        return false;
    }
}
void TrickGuideScreen::load() {
    if (load_db()) return;
    for (const auto& r : read_records(data_dir / "trickguide.txt")) {
        if (r.size() < 3) continue;
        Item item{r[1], r[2]};
        auto slots_from = [&](std::size_t first) { for (std::size_t k = 0; k < 12 && first + k < r.size(); ++k) item.slots[k] = std::atoi(r[first + k].c_str()); };
        if (r[0] == "cat") categories_.push_back(std::move(item));
        else if (r[0] == "sub" && !categories_.empty()) { item.has_tricks = r.size() > 3 && r[3] == "1"; slots_from(4); categories_.back().children.push_back(std::move(item)); }
        else if (r[0] == "trick" && !categories_.empty() && !categories_.back().children.empty()) { slots_from(3); categories_.back().children.back().children.push_back(std::move(item)); }
    }
    if (categories_.empty()) events.push_back("TrickGuide: no db.big and no private/menu/trickguide.txt (run tools/menus/export_menu_data.py)");
    else events.push_back("TrickGuide: HOST fallback private/menu/trickguide.txt (no db.big): no demonstration clips");
}
void TrickGuideScreen::update(double seconds) { // OnUpdate_CC 0x82619A20 state 2: send a changed selection once the delay ran out
    RetailScreen::update(seconds);
    if (!is_open()) return;
    if (send_delay_ms_ > 0.0) send_delay_ms_ -= seconds * 1000.0;
    if (send_delay_ms_ <= 0.0 && !selected_.anim.empty() && selected_.anim != demo_.anim) { // StringCompare of the names only
        demo_.anim = selected_.anim;
        demo_.camera = selected_.camera;
        ++demo_.serial;
        send_delay_ms_ = 60.0;
    }
}
const std::vector<TrickGuideScreen::Item>* TrickGuideScreen::rows() const {
    if (level_ == 0) return &categories_;
    if (history_[0] < 0 || static_cast<std::size_t>(history_[0]) >= categories_.size()) return nullptr;
    const auto& cat = categories_[static_cast<std::size_t>(history_[0])];
    if (level_ == 1) return &cat.children;
    const auto sub = skipped_level1_ ? 0 : history_[1];
    return sub >= 0 && static_cast<std::size_t>(sub) < cat.children.size() ? &cat.children[static_cast<std::size_t>(sub)].children : nullptr;
}
const TrickGuideScreen::Item* TrickGuideScreen::highlighted() const {
    const auto* r = rows();
    return r && selection_ >= 0 && static_cast<std::size_t>(selection_) < r->size() ? &(*r)[static_cast<std::size_t>(selection_)] : nullptr;
}
bool TrickGuideScreen::has_sub_menu() const {
    if (level_ == 0) return true;
    if (level_ == 1) { const auto* item = highlighted(); return item && item->has_tricks; }
    return false;
}
void TrickGuideScreen::select(int index) { // OnMenuSelect 0x82618D98 -> PopulateMenuLevel 0x82619368
    const int previous_level = level_;
    const auto previous_history = history_;
    const bool previous_skip = skipped_level1_;
    if (level_ == 0) {
        history_[0] = index;
        const auto& cat = categories_.at(static_cast<std::size_t>(index));
        skipped_level1_ = cat.children.size() == 1 && cat.children[0].has_tricks; // manuals: straight to its tricks
        level_ = skipped_level1_ ? 2 : 1;
    } else if (level_ == 1) {
        const auto* item = rows() && static_cast<std::size_t>(index) < rows()->size() ? &(*rows())[static_cast<std::size_t>(index)] : nullptr;
        if (!item || !item->has_tricks) return; // a leaf sub-category shows its own gestures at level 1
        history_[1] = index;
        level_ = 2;
    } else return;
    selection_ = 0;
    if (!rows() || rows()->empty()) { level_ = previous_level; history_ = previous_history; skipped_level1_ = previous_skip; selection_ = index; return; }
    queue_state(1);
}
void TrickGuideScreen::on_open() {
    level_ = 0; selection_ = 0; history_ = {}; skipped_level1_ = false; slots_ = {};
    // OnEnter 0x82618A40: trickguide_fs_noseblunt_01 on camera track 1, the send delay 60
    selected_ = Demo{"trickguide_fs_noseblunt_01", 1, 0};
    demo_ = Demo{selected_.anim, selected_.camera, demo_.serial + 1};
    send_delay_ms_ = 60.0;
    queue_state(0);
    queue_state(10);
}
bool TrickGuideScreen::on_input(FeInput in) { // ReceiveInput 0x82618F38
    if (in == FeInput::back) {
        play_sound("FE_SOUND_CORE_B_BUTTON");
        if (level_ == 0) return true;
        if (level_ == 2 && !skipped_level1_) { level_ = 1; selection_ = history_[1]; }
        else { level_ = 0; selection_ = history_[0]; }
        queue_state(0);
        return false;
    }
    if (in == FeInput::select && !has_sub_menu()) return false; // a leaf: A is swallowed
    update_input(key_of(in));
    return false;
}
// GetString 0x826191B0 / GetStringByIndex 0x82619100 hand the movie the collections' Text as it is: "ID_TRICK_FLIP_KICKFLIP" for flip
// tricks, "GRIND_BS_50_50" for grinds. Both are keys of the retail english table (GRIND_BS_50_50 -> "BS 50-50"), so TU3's FE localizes
// keys without the ID_ prefix too (I). The port's FE text rule localizes only ID_ keys; the others are resolved here and passed as
// literal text ('#'), a key the table lacks stays as it is.
std::string TrickGuideScreen::shown(const std::string& key) const {
    if (key.empty() || key.front() == '#' || key.starts_with("ID_") || !localize) return key;
    return "#" + utf8(localize(key));
}
std::optional<AptValue> TrickGuideScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Game") {
        if (method == "GetMenuItems") { std::vector<AptValue> items; if (const auto* r = rows()) for (const auto& i : *r) items.push_back(AptValue::of(shown(i.title))); return array(std::move(items)); }
        if (method == "OnMenuGetItemEnabled") return AptValue::of(rows() && !rows()->empty());
        if (method == "OnMenuSelect") { select(static_cast<int>(arg_number(args, 1))); return AptValue{}; }
        if (method == "OnMenuHilight") { // 0x82618E98
            selection_ = static_cast<int>(arg_number(args, 1));
            const auto* item = highlighted();
            if (item && (level_ == 2 || (level_ == 1 && !item->has_tricks))) { // SetNewTrickName 0x82619D38
                slots_ = item->slots;
                if (!item->anim.empty()) { selected_.anim = item->anim; selected_.camera = item->camera; }
                queue_state(11);
            }
            else queue_state(10);
            return AptValue{};
        }
    }
    if (object == "FETrickTutorial") {
        if (method == "GetMenuItemData") { const auto* item = highlighted(); return array({AptValue::of(level_), AptValue::of(has_sub_menu()), AptValue::of(item && !item->desc.empty() ? shown(item->desc) : std::string("#"))}); }
        if (method == "GetCurrentMenuItem") return AptValue::of(selection_);
        if (method == "IsGoofy") return AptValue::of(false); // 0x825AEBF0 is a stub returning false
        if (method == "GetMenuItemGesturesButtons") return trick_input_row(slots_); // 0x825AE968
    }
    if (object == "Tricks" && method == "IsStanceTrickGesturesFlipped") return AptValue::of(false);
    return std::nullopt;
}

// ================================================================ Extras + Credits
namespace {
constexpr std::array<const char*, 7> kExtrasOptions{"ID_EXTRA_CHEAT_CODE", "ID_EXTRA_EMERICA_SHOE_CODE", "ID_EXTRA_ETNIES_SHOE_CODE",
                                                    "ID_EXTRA_PRE_SELL_CODE", "ID_EXTRA_CREDITS", "ID_EXTRA_LICENSES", "ID_SKATE_REEL_VIDEOS"};
constexpr std::array<const char*, 2> kVideos{"ID_ATTRACT_VIDEO", "ID_EXTRA_VIDEO_1"}; // fe_movie entries shown in Extras
} // namespace
ExtrasScreen::ExtrasScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "Extras", {}) {}
bool ExtrasScreen::is_open() const {
    return RetailScreen::is_open() || (credits_ && credits_->is_open()) || (code_popup && code_popup->is_open()) || accepted_code_;
}
void ExtrasScreen::close() { // the pause stack popped (Start) under the entry popup: it goes too, with nothing entered
    if (code_popup && code_popup->is_open() && !accepted_code_) code_popup->close();
    RetailScreen::close();
}
void ExtrasScreen::update(double seconds) {
    RetailScreen::update(seconds);
    if (credits_ && credits_->is_open()) credits_->update(seconds);
    if (code_popup && code_popup->is_open()) code_popup->update(seconds);
    if (accepted_code_ && !(code_popup && code_popup->is_open())) { // the keyboard state has popped: FE event 0x416E18F6
        const std::string code = std::move(*accepted_code_);
        accepted_code_.reset();
        run_code(code);
    }
}
void ExtrasScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (credits_ && credits_->is_open()) credits_->render(v, b); // state 25 replaces the extras screen
    else RetailScreen::render(v, b);
    if (code_popup && code_popup->is_open()) code_popup->render(v, b); // the keyboard stand-in, over this screen
}
// OnMenuSelect 0x826558E8 option 0 (RECOVERED): Keyboard::SetData(title = Localizer(hash33(GetOptionTitle 0x82655708 (0))), text =
// 0x820627D7 "", byte +0x64C = 1 (callbacks, not flow messages 124 / 125), accept = KeyboardAcceptCallback, cancel = 0, mask = 0,
// length = 0x200, byte +0x64D = 1 (an empty text is accepted)) and PushState(46). XboxKeyboard::Open 0x82639CD8 gives XShowKeyboardUI
// that title, no description and flags 1 for mask 0. The popup stands in for the console's keyboard (HOST): one line "<title>:
// <text>" with the caret, A = ID_COMMON_CONTINUE, B cancels.
void ExtrasScreen::open_code_entry() {
    if (!code_popup) { events.push_back("Extras cheat code: no popup/sk8popup movie, the code cannot be entered"); return; }
    code_popup->title_id = kExtrasOptions[0];
    code_popup->initial_text = nullptr;
    // HOST: the keyboard takes 0x200 characters and the callback keeps the first 32; a longer text never equals a code either way.
    code_popup->max_length = cheats::kMaxCodeLength;
    code_popup->valid_characters = keyboard_characters(localize); // mask 0
    code_popup->accepted = [this](const std::string& text) { accepted_code_ = text.substr(0, cheats::kMaxCodeLength); };
    accepted_code_.reset();
    code_popup->open();
    events.push_back("Extras cheat code: entry popup open (keyboard state 46)");
}
void ExtrasScreen::run_code(const std::string& code) { // KeyboardAcceptCallback 0x82655F98 -> event 0x416E18F6 -> 0x82655288 -> the compare 0x82656080
    if (on_code) {
        last_result.clear();
        events.push_back("Extras code '" + code + "' accepted (entry popup)");
        on_code(code);
        return;
    }
    cheats::State local;
    last_result = cheats::enter(code, true, local).text;
    events.push_back("Extras code '" + code + "': " + last_result + " (no host: free skate assumed, nothing applied)");
    if (!ready()) return;
    const AptValue args[] = {AptValue::of(last_result), AptValue::of("Normal")};
    call_on("mExtras.panel", "SetHeader", args);
}
bool ExtrasScreen::input(FeInput in) {
    if (credits_ && credits_->is_open()) { if (credits_->input(in)) credits_->close(); return false; }
    if (code_popup && code_popup->is_open()) { // A: the accepted text waits for the popup's outro; B: nothing changes (TU3: no cancel callback)
        if (code_popup->input(in)) { code_popup->close(); events.push_back(accepted_code_ ? "Extras cheat code: accepted" : "Extras cheat code: cancelled"); }
        return false;
    }
    if (accepted_code_ || !ready()) return false;
    if (in == FeInput::back && videos_) { videos_ = false; call_on("mExtras.mMenu", "Clear"); queue_state(10); flush_states(); return false; }
    return RetailScreen::input(in);
}
std::optional<AptValue> ExtrasScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object != "Game") return std::nullopt;
    if (method == "Extras_MenuTitle") return AptValue::of(videos_ ? "ID_SKATE_REEL_VIDEOS" : "ID_MAIN_MENU_EXTRAS"); // 0x825A6BD0
    if (method == "Extras_GetNumOptions") return AptValue::of(static_cast<int>(videos_ ? kVideos.size() : kExtrasOptions.size()));
    if (method == "Extras_GetOptionTitle") {
        const auto i = static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)));
        if (videos_) return AptValue::of(i < kVideos.size() ? kVideos[i] : "#");
        return AptValue::of(i < kExtrasOptions.size() ? kExtrasOptions[i] : "#");
    }
    if (method == "OnMenuSelect") { // 0x826557D0 / 0x826558E8
        const int option = static_cast<int>(arg_number(args, 1));
        if (videos_) { events.push_back("Extras video " + std::to_string(option) + ": not played (no VP6 movie player in the port)"); return AptValue{}; }
        switch (option) {
        case 0: open_code_entry(); break;
        case 1: case 2: case 3: events.push_back("Extras promo code: validated online in TU3 (Flow 134..136), not available offline"); break;
        case 4: if (credits_) credits_->open(); break;
        case 5: events.push_back("Extras licenses: the TOS text screen is not ported"); break;
        case 6: videos_ = true; call_on("mExtras.mMenu", "Clear"); queue_state(10); break;
        default: break;
        }
        return AptValue{};
    }
    return std::nullopt;
}

CreditsScreen::CreditsScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "Credits", {"FECredits"}) {}
// The port's own credits, rolled by the retail credits.swf in place of data/credits/credits.txt (cCreditsManager::ExtractCreditEntry
// 0x82D07C40). User, 2026-11-14: "change the credits so it just says S4M Drifty Wispp and claude with a special thanks to codex and
// Sam Altman", "make sure EA isnt mentioned"; later the same day: "change drifty to driifty i got it wrong". The retail file's
// sizes: 30 = title / blank rows, 24 = section heading, 18 = a name; "#" marks literal text (no localisation lookup).
void CreditsScreen::load() {
    lines_ = {
        {"#", 30, 2.f},          {"#", 30, 2.f},        {"#Skate 3", 30, 2.f}, {"#", 30, 2.f},
        {"#S4M", 18, 2.f},       {"#Driifty", 18, 2.f}, {"#Wispp", 18, 2.f},   {"#Claude", 18, 2.f},
        {"#", 30, 2.f},          {"#Special Thanks", 24, 2.f},
        {"#Codex", 18, 2.f},     {"#Sam Altman", 18, 2.f},
        {"#", 30, 2.f},          {"#", 30, 2.f},
    };
}
void CreditsScreen::on_open() { queue_state(1); } // OnUpdate 0x82608CE8: SetScreenState(1) once loaded
// HOST: the roll stops once the port's credits are on screen (user, 2026-11-14: "make it stop scrolling when it gets to the bottom
// of our text at minute it keeps going after our text"). credits.swf (as the --menu-trace tree shows) puts line i in the text field
// root.credit<i>, starts each line at stage y 750 (below the 720-line stage) and moves every started line up each tick; after
// the last line it rolls on into empty space (the retail credits.txt is thousands of lines long). Here, after the movie's ticks,
// the block from the first to the last line with text is held where it rests: centred on the stage, or with its bottom 60 units
// above the stage's bottom if it is taller than 600. Putting the started lines back each frame stops the roll; B still leaves.
void CreditsScreen::update(double seconds) {
    RetailScreen::update(seconds);
    if (!is_open() || !player()) return;
    std::size_t first = lines_.size(), last = 0;
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        if (lines_[i].text.size() <= 1) continue; // "#" alone: a blank row
        if (first == lines_.size()) first = i;
        last = i;
    }
    if (first == lines_.size()) return;
    AptInstance& root = player()->root();
    const AptInstance* top = root.child("credit" + std::to_string(first));
    const AptInstance* bottom = root.child("credit" + std::to_string(last));
    if (!top || !bottom) return;
    constexpr float stage_height = 720.f, bottom_margin = 60.f;
    // Until the last line starts it waits below the stage, so the block measured to it cannot reach its rest place early.
    const float block = bottom->y() + bottom->height() - top->y();
    const float rest_top = block <= stage_height - 2.f * bottom_margin ? (stage_height - block) / 2.f : stage_height - bottom_margin - block;
    const float back = rest_top - top->y();
    if (back <= 0.f) return;
    for (std::size_t i = 0; i <= last; ++i)
        if (AptInstance* line = root.child("credit" + std::to_string(i))) line->set_y(line->y() + back);
}
std::optional<AptValue> CreditsScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object != "FECredits") return std::nullopt;
    const auto i = static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)));
    if (method == "GetNumCredits") return AptValue::of(static_cast<int>(lines_.size()));
    if (method == "GetLine") return AptValue::of(i < lines_.size() ? lines_[i].text : std::string("#"));
    if (method == "GetFontSize") return AptValue::of(i < lines_.size() ? lines_[i].size : 18);
    if (method == "GetLineSpacing") return AptValue::of(static_cast<double>(i < lines_.size() ? lines_[i].spacing : 2.f));
    if (method == "GetLineOffset") return AptValue::of(0);
    if (method == "ExitCredits") { close(); return AptValue{}; }
    return std::nullopt;
}

// ================================================================ Profile: Career
ProfileScreen::ProfileScreen(std::shared_ptr<const AptMovieContext> movie, ProfileSave& profile, ProfileProgression progression)
    : RetailScreen(std::move(movie), "SkateProfileOffline", {"Progression", "Stats"}),
      profile_(profile), progression_(std::move(progression)) {}

void ProfileScreen::on_prepare() {
    board_sales_ = 0;
    if (const auto* rewards = profile_.leaf(save_tag::career_group, kSaveRewardDataTag); rewards && rewards->version == 1) {
        try { board_sales_ = decode_save_reward_data(*rewards).total_board_sales(); }
        catch (const std::exception& error) { events.push_back(error.what()); }
    }
    status_.reset();
    try { status_ = profile_.challenge_status(); }
    catch (const std::exception& error) { events.push_back(error.what()); }

    milestones_.clear();
    groups_.clear();
    std::optional<NativeUnlockChunk> unlocks;
    try { unlocks = profile_.unlocks(); }
    catch (const std::exception& error) { events.push_back(error.what()); }
    const auto sources = cas_sources();
    for (const auto& row : progression_.rows) {
        if (row.unlock) {
            const auto& [category, name] = *row.unlock;
            const auto id = native_unlock_name_hash(name);
            const bool admitted = (unlocks && unlocks->contains(category, id)) || (sources && sources->dlc_granted(category, id));
            if (!admitted) continue;
        }
        (row.milestone ? milestones_ : groups_).push_back(&row);
    }
}
void ProfileScreen::on_open() { tab_ = 0; queue_state(5); }
bool ProfileScreen::on_input(FeInput in) { // ReceiveInput 0x8264C608
    if (in == FeInput::back) { play_sound("FE_SOUND_CORE_B_BUTTON"); return true; }
    if (in == FeInput::up || in == FeInput::down) play_sound("FE_SOUND_PROFILE_CAREER_SCROLL");
    if (in == FeInput::tab_next || in == FeInput::tab_previous) {
        play_sound("FE_SOUND_CORE_TAB"); // (at the first and the last page too)
        tab_ = std::clamp(tab_ + (in == FeInput::tab_next ? 1 : -1), 0, 2);
        queue_state(30);
        queue_state(tab_ == 0 ? 5 : tab_ == 1 ? 10 : 20);
        return false;
    }
    if (in == FeInput::legend || in == FeInput::option) return false; // gamer card / achievements (Xbox LIVE UI)
    update_input(key_of(in));
    return false;
}
std::optional<AptValue> ProfileScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Progression") {
        const auto challenge = [&](const ProfileProgression::Row& row) {
            const auto count = row.counts(status_ ? &*status_ : nullptr);
            return array({AptValue::of(row.title), AptValue::of(row.icon), AptValue::of(count.total),
                          AptValue::of(count.completed), AptValue::of(count.killable), AptValue::of(count.killed)});
        };
        const auto milestone = [&](const ProfileProgression::Row& row, bool locked) {
            return array({AptValue::of(row.title), AptValue::of(row.icon), AptValue::of(static_cast<double>(board_sales_)),
                          AptValue::of(static_cast<double>(row.target)), AptValue::of(row.icons[0]), AptValue::of(row.icons[1]),
                          AptValue::of(row.icons[2]), AptValue::of(locked)});
        };
        if (method == "GetSummaryGroupData") { // 825B0AC0
            std::vector<AptValue> milestones, challenges;
            for (std::size_t i = 0; i < milestones_.size(); ++i) {
                // Current milestone follows the saved board sales here. TU3 also consults Observatory action state.
                const bool locked = i > 0 && board_sales_ < milestones_[i - 1]->target;
                milestones.push_back(milestone(*milestones_[i], locked));
            }
            for (const auto* row : groups_) challenges.push_back(challenge(*row));
            return array({array(std::move(milestones)), array(std::move(challenges))});
        }
        if (method == "GetOverallCareerData") return milestone(progression_.overall_career, false);
        if (method == "GetOverallChallengeData") return challenge(progression_.overall_challenges);
        if (method == "GetMilestoneDotData") {
            std::vector<AptValue> dots;
            for (std::size_t i = 0; i < milestones_.size(); ++i) {
                const auto position = static_cast<float>(i + 1) / static_cast<float>(milestones_.size());
                dots.push_back(array({AptValue::of(static_cast<double>(position)), AptValue::of(static_cast<double>(milestones_[i]->target))}));
            }
            return array(std::move(dots));
        }
    }
    if (object == "Stats") {
        if (method == "GetStatsChunk" || method == "GetPersonalBestChunk") {
            std::vector<AptValue> rows;
            if (statistics) for (const auto& [title, value] : statistics(method == "GetPersonalBestChunk"))
                rows.push_back(array({AptValue::of(title), AptValue::of("#" + value)}));
            return array(std::move(rows));
        }
        if (method == "GetCareerProfileSelectedTab") return AptValue::of(tab_);
    }
    if (object == "ScreenManager" && method == "CalculateFontHeight") return AptValue::of(24);
    if (object == "FELanguage" && method == "GetLocalizedFormatNumberString") return text(format_number(static_cast<std::int64_t>(arg_number(args, 0)))); // the movie prepends '#'
    return std::nullopt;
}

// ================================================================ Music Player
// TU3 MusicPlayerCmdTranslator (Initialize 825AC8B8; the IDA sMethod_* names are off by one in the middle, the
// behaviours below are what each native does) over the FE data block: +136 volume, +208 current index, +212 mode,
// +248 playlist ids, +648 count = GameSettings music_*. The playlist holds every song once; slots [0, count) are the
// enabled ones in play order (SetNumSongsInPlaylist refills the rest with the missing songs).
namespace {
// Song ids cross into the movie as AptInteger (AptInteger::Create in GetDefaultSongList 825AD250 and friends): signed
// 32-bit, so ids from 0x80000000 up are negative there. Back from the movie they are converted the same way.
AptValue song_value(std::uint32_t id) { return AptValue::of(static_cast<double>(static_cast<std::int32_t>(id))); }
std::uint32_t song_id(double v) { return static_cast<std::uint32_t>(static_cast<std::int64_t>(v)); }
}
MusicPlayerScreen::MusicPlayerScreen(std::shared_ptr<const AptMovieContext> movie, GameSettings& settings, const MusicPlayerBackend* backend)
    : RetailScreen(std::move(movie), "MusicPlayer", {"MusicPlayer"}), settings_(settings), backend_(backend) {}
void MusicPlayerScreen::load() {
    loaded_ = true;
    songs.clear();
    if (backend_ && backend_->default_songs) songs = backend_->default_songs();
    if (songs.empty())
        for (const auto& r : read_records(data_dir / "music.txt"))
            if (r.size() >= 2 && r[0] == "song") songs.push_back(static_cast<std::uint32_t>(std::stoul(r[1], nullptr, 16)));
    // A playlist that is not a permutation of the songs (none yet, or another soundtrack) starts from the default.
    auto sorted = settings_.music_playlist, all = songs;
    std::sort(sorted.begin(), sorted.end()); std::sort(all.begin(), all.end());
    if (sorted != all || settings_.music_count <= 0 || settings_.music_count > static_cast<int>(songs.size())) restore();
}
bool MusicPlayerScreen::enabled(std::size_t song) const {
    if (song >= songs.size()) return false;
    const auto end = settings_.music_playlist.begin() + std::min<std::ptrdiff_t>(settings_.music_count, static_cast<std::ptrdiff_t>(settings_.music_playlist.size()));
    return std::find(settings_.music_playlist.begin(), end, songs[song]) != end;
}
void MusicPlayerScreen::restore() {
    settings_.music_playlist = songs;
    settings_.music_count = static_cast<int>(songs.size());
    settings_.music_song_index = 0;
}
void MusicPlayerScreen::toggle(std::size_t song) {
    if (song >= songs.size()) return;
    auto& list = settings_.music_playlist;
    const auto it = std::find(list.begin(), list.end(), songs[song]);
    if (it == list.end()) return;
    const auto at = static_cast<int>(it - list.begin());
    if (at < settings_.music_count) {
        if (settings_.music_count <= 1) return; // the last enabled song stays on
        std::rotate(it, it + 1, list.begin() + settings_.music_count); // to the end of the enabled slots
        --settings_.music_count;
    } else {
        std::rotate(list.begin() + settings_.music_count, it, it + 1); // to the first disabled slot
        ++settings_.music_count;
    }
}
void MusicPlayerScreen::on_open() { // intro-complete hook 0x8260B498
    edit_ = false;
    if (settings_.music_mode == 2) { tab_ = 1; queue_state(1); queue_state(63); }
    else { tab_ = 0; queue_state(0); }
}
bool MusicPlayerScreen::on_input(FeInput in) { // ReceiveInput 0x8260B6F0
    switch (in) {
    // FE cues (GlobalFEPlaySound, fe key low halves): core_b_button 0x4CC8B818, core_x_button 0x55E36C95, core_tab
    // 0x38C118E1, core_music_volume_left / _right 0x8D5597BC / 0x06CEC261 (sounds-fe-coverage F; the list's own
    // navigation sounds come from the movie).
    case FeInput::back: // keycode 3: leave edit mode (8260BC50) and then always the exit path 8260BCF8
        play_sound("FE sound 0x4CC8B818");
        if (edit_) { edit_ = false; queue_state(tab_ == 0 ? 61 : 60); }
        return true;
    case FeInput::tab_previous: if (tab_ != 0) play_sound("FE sound 0x38C118E1"); edit_ = false; settings_.music_mode = 1; tab_ = 0; queue_state(0); return false;
    case FeInput::tab_next: if (tab_ == 1) return false; play_sound("FE sound 0x38C118E1"); edit_ = false; settings_.music_mode = 2; tab_ = 1; queue_state(1); queue_state(63); return false;
    case FeInput::left: case FeInput::right: {
        // keycodes 14 / 15 change the volume only outside edit mode on a row whose 83026E70[tab * 4 + row] entry is 2:
        // {2,0,0,0, 2,1,0,0}, i.e. row 0 of either tab.
        static constexpr std::array<std::array<int, 4>, 2> kRowKind{{{2, 0, 0, 0}, {2, 1, 0, 0}}};
        if (edit_ || highlighted_ < 0 || highlighted_ > 3 || kRowKind[static_cast<std::size_t>(tab_ != 0)][static_cast<std::size_t>(highlighted_)] != 2) return false;
        play_sound(in == FeInput::right ? "FE sound 0x06CEC261" : "FE sound 0x8D5597BC");
    }
        settings_.music_volume = std::clamp(settings_.music_volume + (in == FeInput::right ? 0.1f : -0.1f), 0.f, 1.f);
        if (settings_.music_volume < 0.05f) settings_.music_volume = 0.f;
        queue_state(tab_ == 0 ? 61 : 60);
        return false;
    case FeInput::select: // A on a song: Play (825E44F8)
        if (tab_ == 1 && edit_ && highlighted_ >= 0 && static_cast<std::size_t>(highlighted_) < songs.size()) {
            const auto id = songs[static_cast<std::size_t>(highlighted_)];
            const auto& list = settings_.music_playlist;
            if (const auto it = std::find(list.begin(), list.end(), id); it != list.end()) settings_.music_song_index = static_cast<int>(it - list.begin());
            if (backend_ && backend_->play) backend_->play(id);
            queue_state(63);
        }
        return false;
    case FeInput::option: // X: ToggleSongInPlayList 0x8260B5D0 (the last enabled song stays on)
        if (tab_ == 1 && edit_ && highlighted_ >= 0) {
            play_sound("FE sound 0x55E36C95");
            toggle(static_cast<std::size_t>(highlighted_));
            update_input(keys("AptMisc")); // the movie refreshes the row's checkbox on AptMisc
            queue_state(63);
        }
        return false;
    default:
        update_input(key_of(in));
        return false;
    }
}
std::optional<AptValue> MusicPlayerScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    const auto info = [&](std::uint32_t id) {
        std::array<std::u16string, 3> s{u"Unknown Artist", u"Unknown Title", u"Unknown Album"};
        if (backend_ && backend_->song_info) s = backend_->song_info(id);
        return array({AptValue::of("#" + utf8(s[0])), AptValue::of("#" + utf8(s[1])), AptValue::of("#" + utf8(s[2]))});
    };
    const auto current_id = [&]() -> std::uint32_t { return backend_ && backend_->current_song ? backend_->current_song() : 0u; };
    const auto playlist = [&] {
        std::vector<AptValue> ids;
        for (int i = 0; i < settings_.music_count && i < static_cast<int>(settings_.music_playlist.size()); ++i)
            ids.push_back(song_value(settings_.music_playlist[static_cast<std::size_t>(i)]));
        return array(std::move(ids));
    };
    if (object == "MusicPlayer") {
        if (method == "GetDefaultSongList") { std::vector<AptValue> ids; for (auto s : songs) ids.push_back(song_value(s)); return array(std::move(ids)); }
        if (method == "GetSongInfo") return info(song_id(arg_number(args, 0))); // [artist, title, album]
        if (method == "GetCurrentSongInfo") return info(current_id());
        if (method == "IsSongInPlayList") return AptValue::of(enabled(static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)))));
        if (method == "ToggleSongInPlayList") { toggle(static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)))); return AptValue{}; }
        if (method == "SetEditMode") { edit_ = args.size() && args[0].to_boolean(); queue_state(edit_ ? 2 : (tab_ == 0 ? 61 : 60)); return AptValue{}; }
        if (method == "GetMusicPlayerSong" || method == "GetCurrentSongId") return song_value(current_id());
        if (method == "GetMusicVolume") return AptValue::of(static_cast<double>(settings_.music_volume));
        if (method == "SetMusicVolume") { settings_.music_volume = static_cast<float>(std::clamp(arg_number(args, 0), 0.0, 1.0)); return AptValue{}; }
        if (method == "GetCurrentSongIndex") return AptValue::of(settings_.music_song_index);
        if (method == "GetPlaylist" || method == "GetPlayList") return playlist();
        if (method == "GetNumPlaylists") return AptValue::of(1);       // constant 1 (5 profile slots, one used)
        if (method == "GetCurrentPlaylistId") return AptValue::of(0);
        if (method == "SetPlaylistOrder") { // (slot, id)
            const auto slot = static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)));
            const auto id = song_id(arg_number(args, 1));
            auto& list = settings_.music_playlist;
            if (slot < list.size()) if (const auto it = std::find(list.begin(), list.end(), id); it != list.end()) std::iter_swap(list.begin() + static_cast<std::ptrdiff_t>(slot), it);
            return AptValue{};
        }
        if (method == "SetNumSongsInPlaylist") { settings_.music_count = std::clamp(static_cast<int>(arg_number(args, 0)), 1, static_cast<int>(settings_.music_playlist.size())); return AptValue{}; }
        if (method == "SetMusicMode") { settings_.music_mode = std::clamp(static_cast<int>(arg_number(args, 0)), 0, 2); return AptValue{}; }
        if (method == "GetIsShuffle") return AptValue::of(settings_.music_shuffle);
        if (method == "SetIsShuffle") { settings_.music_shuffle = args.size() && args[0].to_boolean(); return AptValue{}; }
        if (method == "RestorePlaylist") { restore(); return AptValue{}; }
        if (method == "Play") {
            const auto id = song_id(arg_number(args, 0));
            const auto& list = settings_.music_playlist;
            if (const auto it = std::find(list.begin(), list.end(), id); it != list.end()) settings_.music_song_index = static_cast<int>(it - list.begin());
            if (backend_ && backend_->play) backend_->play(id);
            return AptValue{};
        }
        if (method == "PlayPlaylist") { if (backend_ && backend_->play && !settings_.music_playlist.empty()) backend_->play(settings_.music_playlist[static_cast<std::size_t>(std::clamp(settings_.music_song_index, 0, static_cast<int>(settings_.music_playlist.size()) - 1))]); return AptValue{}; }
        if (method == "PlayNextSong") { if (backend_ && backend_->step) backend_->step(+1); return AptValue{}; }
        if (method == "PlayPrevSong") { if (backend_ && backend_->step) backend_->step(-1); return AptValue{}; }
        if (method == "Stop") return AptValue{};
    }
    if (object == "Game" && method == "OnMenuHilight") { highlighted_ = static_cast<int>(arg_number(args, 1)); return AptValue{}; }
    return std::nullopt;
}

// ================================================================ Game Settings
namespace {
// Settings rows by TU3 index (CrossbarTables::settings_rows; research/PAUSE_SUBMENUS.md has the table).
enum SettingsRowId {
    row_difficulty_settings = 2, row_audio_settings = 3, row_video_settings = 4, row_control_settings = 5, row_online_settings = 6,
    row_sfx_volume = 7, row_dialog_volume = 8, row_music_volume = 9, row_sfx_pack = 10, row_camera_angle = 11, row_offboard_y = 12,
    row_offboard_x = 13, row_subtitles = 14, row_minimap = 15, row_hud = 16, row_cameraman = 17, row_vibration = 19, row_auto_sign_in = 21,
    row_units = 24, row_video_calibration = 25, row_transparency = 26, row_difficulty = 28, row_hom_mode = 29,
    row_skatefeed_bootflow = 30, row_skatefeed_status = 34, row_skatefeed_settings = 35};
constexpr std::array<const char*, 5> kDifficulty{"ID_GAMESETTINGS_DIFFICULTY_EASY", "ID_GAMESETTINGS_DIFFICULTY_NORMAL", "ID_GAMESETTINGS_DIFFICULTY_HARDCORE",
                                                 "ID_GAMESETTINGS_DIFFICULTY_MOTORIZED", "ID_GAMESETTINGS_DIFFICULTY_TEST"};
const char* on_off(bool v) { return v ? "ID_COMMON_ON" : "ID_COMMON_OFF"; }
} // namespace

OptionsScreen::OptionsScreen(std::shared_ptr<const AptMovieContext> movie, const CrossbarTables& tables, GameSettings& settings)
    : RetailScreen(std::move(movie), "GameSettings", {}), tables_(tables), settings_(settings) {
    if (tables_.settings_rows.empty() || tables_.settings_screens.empty()) events.push_back("GameSettings: no settings tables in the executable image");
}
bool OptionsScreen::is_open() const { return RetailScreen::is_open() || (calibration_ && calibration_->is_open()); }
void OptionsScreen::update(double seconds) { RetailScreen::update(seconds); if (calibration_ && calibration_->is_open()) calibration_->update(seconds); }
void OptionsScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (calibration_ && calibration_->is_open()) calibration_->render(v, b); // state 51 is pushed over Options
    else RetailScreen::render(v, b);
}
bool OptionsScreen::input(FeInput in) {
    if (calibration_ && calibration_->is_open()) { if (calibration_->input(in)) calibration_->close(); return false; }
    return RetailScreen::input(in);
}
int OptionsScreen::row_at(int index) const {
    if (screen_ < 0 || static_cast<std::size_t>(screen_) >= tables_.settings_screens.size()) return -1;
    const auto& rows = tables_.settings_screens[static_cast<std::size_t>(screen_)].rows;
    return index >= 0 && static_cast<std::size_t>(index) < rows.size() ? rows[static_cast<std::size_t>(index)] : -1;
}
void OptionsScreen::on_open() { // OnEnter 0x8260BF58 (+68 = 0) and intro complete 0x8260C010: SetScreenState(1)
    alone_ = std::exchange(play_mode_only, false);
    screen_ = alone_ ? 2 : 0;
    selection_ = -1;
    queue_state(1);
}
void OptionsScreen::change(int row, int direction) { // ReceiveInput 0x8260C258, left / right on the highlighted row
    auto toggle = [](bool& v) { v = !v; };
    auto slider = [&](float& v) { v = std::clamp(v + 0.1f * static_cast<float>(direction), 0.f, 1.f); if (v < 0.05f) v = 0.f; };
    switch (row) {
    case row_sfx_volume: slider(settings_.sfx_volume); break;
    case row_dialog_volume: slider(settings_.dialog_volume); break;
    case row_music_volume: slider(settings_.music_volume); break;
    case row_camera_angle: settings_.camera_angle = settings_.camera_angle ? 0 : 1; break;
    case row_offboard_y: toggle(settings_.invert_y); break;
    case row_offboard_x: toggle(settings_.invert_x); break;
    case row_subtitles: toggle(settings_.subtitles); break;
    case row_minimap: toggle(settings_.minimap); break;
    case row_hud: toggle(settings_.hud); break; // TU3 also applies it at once (0x825DA2A0): the host's `changed`
    case row_cameraman: toggle(settings_.cameraman); break;
    case row_vibration: toggle(settings_.vibration); break; // TU3 pulses the pad (0.5 / 0.5) when turned on (0x8260DF40)
    case row_auto_sign_in: toggle(settings_.auto_sign_in); break; // off: a warning popup (0x8260E068) not shown here
    case row_units: settings_.units = settings_.units ? 0 : 1; break;
    case row_transparency: toggle(settings_.grind_transparency); break;
    case row_difficulty: settings_.difficulty = ((settings_.difficulty + direction) % 3 + 3) % 3; break; // 0 Easy, 1 Normal, 2 Hardcore
    case row_hom_mode: settings_.hom_mode = settings_.hom_mode ? 0 : 1; break;
    default:
        if (row >= row_skatefeed_bootflow && row <= row_skatefeed_status) toggle(settings_.skatefeed[static_cast<std::size_t>(row - row_skatefeed_bootflow)]);
        else return;
    }
    events.push_back("GameSettings row " + std::to_string(row) + " changed");
    if (changed) changed(row);
    queue_state(50);
}
bool OptionsScreen::on_input(FeInput in) {
    const int row = row_at(selection_);
    switch (in) {
    case FeInput::back:
        play_sound("FE sound 0x4CC8B818");
        if (screen_ >= 2 && !alone_) { screen_ = 1; queue_state(1); return false; } // back to the top list (in game: screen 1)
        return true; // exit path 0x8260D158: the settings already live in GameSettings
    case FeInput::left: case FeInput::right:
        if (row >= 0) {
            // GlobalFEPlaySound in the settings input (TU3 8260C258 / 8260D290; fe key low halves): the volume rows have their
            // own left / right cues, every other row core_nav_left / core_nav_right.
            const bool right = in == FeInput::right;
            const char* cue = row == row_sfx_volume ? (right ? "FE sound 0x1F0CEFF2" : "FE sound 0x69301FB5")
                            : row == row_dialog_volume ? (right ? "FE sound 0x45849A99" : "FE sound 0x4FE39DFF")
                            : row == row_music_volume ? (right ? "FE sound 0x06CEC261" : "FE sound 0x8D5597BC")
                            : (right ? "FE sound 0x1C45EA28" : "FE sound 0xB4997B49");
            play_sound(cue);
            change(row, right ? 1 : -1);
        }
        return false;
    default:
        if (row == row_difficulty && (in == FeInput::select || in == FeInput::up || in == FeInput::down)) return false; // Play Mode swallows them
        update_input(key_of(in));
        return false;
    }
}
std::optional<AptValue> OptionsScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object != "Game") return std::nullopt;
    const int index = static_cast<int>(arg_number(args, method.starts_with("OnMenu") ? 1 : 0));
    const int row = row_at(index);
    const auto& rows = tables_.settings_rows;
    if (method == "GameSettings_GetNumOptions") { // 0x825A6F70: stops before the SFX pack row while SfxPackCount() <= 1
        int n = 0;
        while (row_at(n) >= 0 && row_at(n) != row_sfx_pack) ++n; // aud_sound_sets has one ("default") collection: count 1
        return AptValue::of(n);
    }
    if (method == "GameSettings_GetScreenTitle")
        return AptValue::of(screen_ >= 0 && static_cast<std::size_t>(screen_) < tables_.settings_screens.size() ? tables_.settings_screens[static_cast<std::size_t>(screen_)].title : std::string("#"));
    if (method == "GameSettings_GetOptionType") return AptValue::of(row >= 0 && static_cast<std::size_t>(row) < rows.size() ? rows[static_cast<std::size_t>(row)].widget : std::string("option"));
    if (method == "GameSettings_GetOptionTitle") { // 0x8260D718
        if (row == row_skatefeed_status) return text(u"#Show \u00ABFeed status messages"); // the TU3 literal (no localization id)
        return AptValue::of(row >= 0 && static_cast<std::size_t>(row) < rows.size() ? rows[static_cast<std::size_t>(row)].id : std::string("#"));
    }
    if (method == "GameSettings_GetIntegerValue") { // 0x8260D7E8: volume rows, floor(v * 10 + 0.5)
        const float v = row == row_sfx_volume ? settings_.sfx_volume : row == row_dialog_volume ? settings_.dialog_volume : row == row_music_volume ? settings_.music_volume : 0.f;
        return AptValue::of(static_cast<int>(std::floor(v * 10.f + 0.5f)));
    }
    if (method == "GameSettings_GetStringValue") { // 0x8260D968
        switch (row) {
        case row_camera_angle: return AptValue::of(settings_.camera_angle ? "ID_GAMESETTINGS_CAMERA_HIGH" : "ID_GAMESETTINGS_CAMERA_LOW");
        case row_offboard_y: return AptValue::of(settings_.invert_y ? "ID_GAMESETTINGS_AXIS_INVERTED" : "ID_GAMESETTINGS_AXIS_NORMAL");
        case row_offboard_x: return AptValue::of(settings_.invert_x ? "ID_GAMESETTINGS_AXIS_INVERTED" : "ID_GAMESETTINGS_AXIS_NORMAL");
        case row_subtitles: return AptValue::of(on_off(settings_.subtitles));
        case row_minimap: return AptValue::of(on_off(settings_.minimap));
        case row_hud: return AptValue::of(on_off(settings_.hud));
        case row_cameraman: return AptValue::of(on_off(settings_.cameraman));
        case row_vibration: return AptValue::of(on_off(settings_.vibration));
        case row_auto_sign_in: return AptValue::of(on_off(settings_.auto_sign_in));
        case row_transparency: return AptValue::of(on_off(settings_.grind_transparency));
        case row_hom_mode: return AptValue::of(on_off(settings_.hom_mode != 0));
        case row_difficulty: return AptValue::of(kDifficulty[static_cast<std::size_t>(std::clamp(settings_.difficulty, 0, 4))]);
        default:
            if (row >= row_skatefeed_bootflow && row <= row_skatefeed_status) return AptValue::of(on_off(settings_.skatefeed[static_cast<std::size_t>(row - row_skatefeed_bootflow)]));
            return AptValue::of("#NOT IMPLEMENTED");
        }
    }
    if (method == "GameSettings_GetValueDescription") { // 0x825A6E88: the Play Mode row only
        if (row != row_difficulty) return AptValue::of("#");
        static constexpr std::array<const char*, 5> kDescriptions{"ID_GAMESETTINGS_DIFFICULTY_DESCRIPTION_EASY", "ID_GAMESETTINGS_DIFFICULTY_DESCRIPTION_NORMAL",
            "ID_GAMESETTINGS_DIFFICULTY_DESCRIPTION_HARDCORE", "ID_GAMESETTINGS_DIFFICULTY_DESCRIPTION_MOTORIZED", "ID_GAMESETTINGS_DIFFICULTY_DESCRIPTION_TEST"};
        return AptValue::of(kDescriptions[static_cast<std::size_t>(std::clamp(settings_.difficulty, 0, 4))]);
    }
    if (method == "GameSettings_GetButtonHelpTextA") return AptValue::of(row >= 0 && static_cast<std::size_t>(row) < rows.size() && rows[static_cast<std::size_t>(row)].widget == "option" ? "ID_COMMON_SELECT" : "#");
    if (method == "GameSettings_GetButtonHelpTextB") return AptValue::of("ID_COMMON_BACK");
    if (method == "OnMenuGetItemEnabled") // 0x8260D648 offline: the Difficulty row is on, «Feed Settings needs the online status, no SFX packs
        return AptValue::of(row != row_skatefeed_settings && row != row_sfx_pack);
    if (method == "OnMenuHilight") { selection_ = index; return AptValue{}; } // 0x8260D710
    if (method == "OnMenuSelect") { // 0x8260D290
        int next = -1;
        switch (row) {
        case row_difficulty_settings: next = 2; break;
        case row_audio_settings: next = 3; break;
        case row_video_settings: next = free_play ? 6 : 4; break; // offline: career 4, free skate 6
        case row_control_settings: next = 9; break;
        case row_online_settings: next = 10; break;
        case row_skatefeed_settings: next = 11; break;
        case row_video_calibration:
            if (calibration_) { calibration_->open(); events.push_back("GameSettings push VideoCalibration"); }
            return AptValue{};
        default: return AptValue{};
        }
        screen_ = next;
        queue_state(1);
        return AptValue{};
    }
    return std::nullopt;
}

VideoCalibrationScreen::VideoCalibrationScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "VideoCalibration", {}) {}
void VideoCalibrationScreen::on_open() { step_ = 0; queue_state(step_++); } // intro complete -> ShowNextCalibrationStep 0x8260E950
bool VideoCalibrationScreen::on_input(FeInput in) { // ReceiveInput 0x8260E890 (the movie's UpdateInput only traces)
    if (in == FeInput::select) {
        play_sound("FE_SOUND_CORE_A_BUTTON");
        // Step 3: the "Video calibration complete" Yes / No popup (0x8260EA48); it is not ported, so A finishes as Yes would.
        if (step_ >= 3) return true;
        queue_state(step_++);
        return false;
    }
    if (in == FeInput::back) {
        play_sound("FE_SOUND_CORE_B_BUTTON");
        if (step_ >= 2) { queue_state(step_ - 2); --step_; return false; }
        return true;
    }
    return false;
}

// Create > Replay Editor: replay_editor.cpp (ReplayEditorScreen).

// ================================================================ Edit Skaters (team management)
TeamManagementScreen::TeamManagementScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "MyCareerTeam", {"TeamManagement"}) {}
namespace {
constexpr int team_show_teammates = 10, team_update_teammate = 11, team_show_logos = 20, team_update_info = 21, team_first_logo = 30; // the movie's State_*
}
void TeamManagementScreen::on_prepare() {
    if (logos_.empty())
        for (const auto& r : read_records(data_dir / "teamlogos.txt"))
            if (r[0] == "logo" && r.size() >= 3) logos_.push_back({r[1], r[2]});
    mates_.clear();
    if (!first_logo_) {
        read_save();
        if (teammate_names) mates_ = teammate_names();
    }
    selected_ = std::clamp(selected_, 0, static_cast<int>(mates_.size()));
}
void TeamManagementScreen::read_save() {
    for (const auto& r : read_records(save_path)) { // the port's team save: name / logo / player
        if (r.size() < 2) continue;
        if (r[0] == "name") team_name_ = r[1];
        else if (r[0] == "logo") logo_asset_ = r[1];
        else if (r[0] == "player") player_name = r[1];
    }
    if (profile) try { // ==== saves ==== the career save's team (Progression::TeamData) and profile name win
        if (const auto team = save_hooks::read_team(*profile)) {
            team_name_ = team->team_name;
            if (!team->player_name.empty()) player_name = team->player_name;
            for (const auto& logo : logos_)
                if (attrib_hash64(logo.name) == team->logo) logo_asset_ = logo.asset;
        }
    } catch (const std::exception& e) {
        events.push_back(std::string("TeamManagement: the profile's team is not used: ") + e.what());
    }
}
void TeamManagementScreen::save() const {
    std::error_code ec;
    skate3::io::create_directories(save_path.parent_path(), ec);
    skate3::io::ofstream out(save_path, std::ios::trunc);
    out << "name\t" << team_name_ << "\nlogo\t" << logo_asset_ << "\nplayer\t" << player_name << '\n';
    if (!profile) return;
    try {
        save_hooks::TeamProfile team{team_name_, player_name, 0};
        for (const auto& logo : logos_)
            if (logo.asset == logo_asset_) team.logo = attrib_hash64(logo.name);
        save_hooks::collect_team(team, *profile);
        profile->write();
    } catch (const std::exception& e) {
        std::cout << "TeamManagement: not written to the profile save: " << e.what() << '\n';
    }
}
void TeamManagementScreen::on_open() { // OnEnter 0x82651900: mode 0, ShowTeammates, then UpdateTeammateInfo
    mode_ = 0;
    if (first_logo_) { queue_state(team_first_logo); return; }
    queue_state(team_show_teammates);
    queue_state(team_update_teammate);
    if (team_name_.empty() && nameless) nameless(); // 82651A48
}
bool TeamManagementScreen::is_open() const {
    return RetailScreen::is_open() || (name_popup && name_popup->is_open());
}
void TeamManagementScreen::close() { // the pause stack popped (Start) under the entry popup: it goes too, the name unchanged
    if (name_popup && name_popup->is_open()) name_popup->close();
    RetailScreen::close();
}
void TeamManagementScreen::update(double seconds) {
    RetailScreen::update(seconds);
    if (name_popup && name_popup->is_open()) name_popup->update(seconds);
}
void TeamManagementScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (!import_ || !import_->is_open()) RetailScreen::render(v, b); // (state 68 replaces the team screen)
    if (name_popup && name_popup->is_open()) name_popup->render(v, b); // the keyboard stand-in, over this screen
}
bool TeamManagementScreen::input(FeInput in) {
    if (name_popup && name_popup->is_open()) { // the keyboard owns the pad: A accepts, B cancels
        if (name_popup->input(in)) name_popup->close();
        return false;
    }
    return RetailScreen::input(in);
}
// The keyboard state 46 for the team's name (X, 0x82652118) or the selected teammate's (Change Name, 0x82651C70), RECOVERED:
// Keyboard::SetData(title = Localizer(hash33(id)), text = the current name, callbacks 0x826521E0 / 0x826522A0, mask 0, length 0x10,
// "an empty text is accepted"), PushState(46). HOST: the entry popup; an empty name keeps the old one.
bool TeamManagementScreen::open_new_teammate_name_entry(std::function<void(const std::string&)> accepted) {
    if (!name_popup) return false;
    name_popup->title_id = "ID_TEAM_MANAGEMENT_ENTER_NEW_TEAMMATE_NAME";
    name_popup->initial_text = [] { return std::string(); };
    name_popup->max_length = kMaxName;
    name_popup->valid_characters = keyboard_characters(localize); // mask 0
    name_popup->accepted = std::move(accepted);
    name_popup->open();
    return true;
}
void TeamManagementScreen::open_name_entry(bool team) {
    if (!name_popup) { events.push_back("TeamManagement: no popup/sk8popup movie, the name cannot be changed"); return; }
    name_popup->title_id = team ? "ID_TEAM_MANAGEMENT_ENTER_NEW_TEAM_NAME" : "ID_TEAM_MANAGEMENT_ENTER_NEW_TEAMMATE_NAME";
    name_popup->initial_text = [this, team] { return team ? team_name_ : selected_name(); };
    name_popup->max_length = kMaxName;
    name_popup->valid_characters = keyboard_characters(localize); // mask 0
    name_popup->accepted = [this, team](const std::string& name) {
        auto& kept = team ? team_name_ : selected_name(); // (the card cannot change under the keyboard)
        if (!name.empty()) kept = name;
        if (team || selected_ == 0) save();
        else if (name_teammate) name_teammate(selected_, kept);
        queue_state(team ? team_update_info : team_update_teammate);
        events.push_back(std::string("TeamManagement: ") + (team ? "team" : "teammate") + " name '" + name + "' accepted (entry popup)");
    };
    name_popup->open();
    events.push_back(std::string("TeamManagement: ") + (team ? "team" : "teammate") + " name entry popup open (keyboard state 46)");
}
bool TeamManagementScreen::on_input(FeInput in) { // ReceiveInput 0x82651EE0
    if (first_logo_ && (in == FeInput::back || in == FeInput::legend || in == FeInput::option)) return false; // the grid and A only
    switch (in) {
    case FeInput::back:
        play_sound("FE_SOUND_CORE_B_BUTTON");
        if (mode_ == 1) { mode_ = 0; queue_state(team_show_teammates); queue_state(team_update_teammate); return false; }
        return true;
    case FeInput::legend: // Y: the logo grid
        if (mode_ == 0) { play_sound("FE_SOUND_CORE_Y_BUTTON"); mode_ = 1; queue_state(team_show_logos); }
        return false;
    case FeInput::option: // X: a new team name (0x82652118, ID_TEAM_MANAGEMENT_ENTER_NEW_TEAM_NAME)
        if (mode_ == 0) open_name_entry(true);
        return false;
    default:
        update_input(key_of(in)); // the cards / Edit Skater menu, or the logo grid (A -> SelectLogo)
        return false;
    }
}
std::optional<AptValue> TeamManagementScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "coremenu" && method == "GetIsMarketingDemo") return AptValue::of(false);
    if (object == "Game" && method == "OnMenuHilight") { // 0x82651E50: from card to card, round the signed ones (menu 1 = the Edit Skater menu)
        if (mode_ == 0 && static_cast<int>(arg_number(args, 0)) != 1) {
            const int cards = 1 + static_cast<int>(mates_.size()), card = static_cast<int>(arg_number(args, 1));
            selected_ = card < 0 ? cards - 1 : card >= cards ? 0 : card;
            queue_state(team_update_teammate);
        }
        return AptValue{};
    }
    if (object == "Game" && method == "OnMenuSelect") { // menu 1 = the Edit Skater menu (kEditSkaterMenuId), 0x82651C70
        const auto option = static_cast<int>(arg_number(args, 1));
        if (option == 0 && edit_skater) edit_skater(selected_);
        else if (option == 1) open_name_entry(false); // ID_TEAM_MANAGEMENT_ENTER_NEW_TEAMMATE_NAME
        else if (option == 2 && import_skater) import_skater(selected_); // state 68 for the selected slot (+744)
        return AptValue{};
    }
    if (object != "TeamManagement") return std::nullopt;
    if (method == "GetTeamData") { // 825C36B0: [members, team name, logo asset id, a photo per member] (the movie adds '#')
        std::vector<AptValue> data{AptValue::of(1 + static_cast<int>(mates_.size())), AptValue::of(team_name_), AptValue::of(logo_asset_.empty() ? std::string("0") : logo_asset_)};
        for (std::size_t slot = 0; slot <= mates_.size(); ++slot) data.push_back(AptValue::of("portrait:" + std::to_string(slot)));
        return array(std::move(data));
    }
    if (method == "GetSelectedTeammateData") // 825C38F0
        return array({AptValue::of(selected_), AptValue::of(selected_name())});
    if (method == "GetEditSkaterOptions") // 825C39E8: the option ids at 0x83025ECC
        return array({AptValue::of(3), AptValue::of("ID_CAC_EDITSKATER_TITLE"), AptValue::of("ID_TEAM_MANAGEMENT_CHANGE_NAME"), AptValue::of("ID_TEAM_MANAGEMENT_IMPORT_SKATER")});
    if (method == "GetNumTeamLogos") return AptValue::of(static_cast<int>(logos_.size())); // 825C3BA0
    if (method == "GetLogoAssetID") { // 825C3BC0: out of range -> the current logo
        const int i = static_cast<int>(arg_number(args, 0));
        return AptValue::of(i >= 0 && i < static_cast<int>(logos_.size()) ? logos_[static_cast<std::size_t>(i)].asset : logo_asset_);
    }
    if (method == "SelectLogo") { // 825C3C48 -> 0x826524B8: the team takes the logo, UpdateTeamInfo (the grid stays until B)
        const int i = static_cast<int>(arg_number(args, 0));
        if (i >= 0 && i < static_cast<int>(logos_.size())) {
            const auto& logo = logos_[static_cast<std::size_t>(i)];
            logo_asset_ = logo.asset;
            if (!first_logo_) save();
            else if (args.size() > 1 && !args[1].to_boolean()) first_logo_(logo.name); // (true: the highlight moved onto it)
            queue_state(team_update_info);
        }
        return AptValue{};
    }
    if (method == "Unlock_GetTeammateToEdit") return AptValue{};
    if (method == "GetNewTeamState" || method == "GetIsUnlockScreenInTransition") return AptValue::of(false);
    return std::nullopt;
}

// ================================================================ Import Skater / Preset Skaters
ImportSkaterScreen::ImportSkaterScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "ImportSkater", {"ImportSkaters", "Game"}) {}
void ImportSkaterScreen::on_open() { queue_state(10); } // kState_UpdateSkaters
bool ImportSkaterScreen::on_input(FeInput in) { // ReceiveInput 0x82654270: B pops when nothing is loading
    if (in == FeInput::back) { play_sound("FE_SOUND_CORE_B_BUTTON"); return true; }
    update_input(key_of(in));
    return false;
}
std::optional<AptValue> ImportSkaterScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Game" && method == "OnMenuSelect") { // (menu, value, text)
        if (const int row = static_cast<int>(arg_number(args, 1)); row >= 1 && row <= 10 && chosen) chosen(row - 1); // (row 0 is the header)
        return AptValue{};
    }
    if (object != "ImportSkaters") return std::nullopt;
    if (method == "GetSkaters") { // [count, names, isHeader]
        std::vector<AptValue> names{AptValue::of("ID_PRESET_LISTING_TITLE")}, header{AptValue::of(true)};
        for (int p = 1; p <= 10; ++p) {
            char id[32];
            std::snprintf(id, sizeof id, "ID_TEAMMATE_PRESET_%02d", p);
            names.push_back(AptValue::of(id));
            header.push_back(AptValue::of(false));
        }
        return array({AptValue::of(11), array(std::move(names)), array(std::move(header))});
    }
    if (method == "IsPreviewPhotoLoaded") return AptValue::of(false);
    if (method == "GetPreviewPhotoAssetId") return AptValue::of("0");
    return std::nullopt;
}

// ================================================================ skate.Park: ParkSetup
ParkSetupScreen::ParkSetupScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "ParkSetup", {"SkatePark"}) {}
void ParkSetupScreen::on_prepare() {
    if (!lots_.empty() && !records) return;
    lots_.clear(); // the host's records are read again (the DLC packs' lots join once their vaults are loaded)
    for (const auto& r : records ? records() : read_records(data_dir / "parks.txt")) {
        if (r[0] == "lot" && r.size() >= 4) lots_.push_back({r[1], r[2], r[3], {}, r.size() >= 5 ? static_cast<std::uint32_t>(std::stoul(r[4])) : 0});
        else if (r[0] == "template" && r.size() >= 6 && !lots_.empty()) lots_.back().templates.push_back({r[2], r[3], r[4], r[5]});
    }
    if (lots_.empty()) events.push_back("ParkSetup: no private/menu/parks.txt (run tools/menus/export_menu_data.py)");
}
void ParkSetupScreen::on_open() { if (records) on_prepare(); bar_ = lot_ = template_ = 0; queue_state(0); } // OnEnter 0x825D1BF8: indices 0, then the refresh
bool ParkSetupScreen::on_input(FeInput in) { // ReceiveInput 0x825D28C0 (the movie has no UpdateInput)
    const int lots = static_cast<int>(lots_.size());
    const int templates = lots ? static_cast<int>(lots_[static_cast<std::size_t>(lot_)].templates.size()) : 0;
    switch (in) {
    case FeInput::back: play_sound("FE_SOUND_CORE_B_BUTTON"); return true; // PopState
    case FeInput::up: case FeInput::down: play_sound(nav_sound(in)); bar_ = std::clamp(bar_ + (in == FeInput::down ? 1 : -1), 0, 1); break;
    case FeInput::left: case FeInput::right: {
        play_sound(nav_sound(in));
        const int step = in == FeInput::right ? 1 : -1;
        if (bar_ == 0) { lot_ = std::clamp(lot_ + step, 0, std::max(0, lots - 1)); template_ = 0; } // a lot change resets the template
        else template_ = std::clamp(template_ + step, 0, std::max(0, templates - 1));
        break; // INFERRED: the refresh (vt+52) clamps the indices
    }
    case FeInput::select:
        // 0x825D2588 first asks to discard an unsaved park (ID_SKATEPARK_DIRTY_*): not asked here.
        if (!lots || !templates) return false;
        if (const auto& lot = lots_[static_cast<std::size_t>(lot_)]; unlocked && !unlocked(lot)) { if (locked_chosen) locked_chosen(); }
        else { play_sound("FE_SOUND_CORE_A_BUTTON"); if (start_park) start_park(lot, lot.templates[static_cast<std::size_t>(template_)]); }
        return false;
    default: return false;
    }
    queue_state(0);
    return false;
}
std::optional<AptValue> ParkSetupScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object != "SkatePark") return std::nullopt;
    const Lot* lot = lot_ < static_cast<int>(lots_.size()) ? &lots_[static_cast<std::size_t>(lot_)] : nullptr;
    const Template* tmpl = lot && template_ < static_cast<int>(lot->templates.size()) ? &lot->templates[static_cast<std::size_t>(template_)] : nullptr;
    if (method == "ParkSetup_GetSelectedName") { // 0x825D2D90: 0 the lot, 1 the template (their titles)
        const int which = static_cast<int>(arg_number(args, 0));
        if (which == 0 && lot) return AptValue::of(lot->title);
        if (which == 1 && tmpl) return AptValue::of(tmpl->title);
        return AptValue::of("#");
    }
    if (method == "ParkSetup_GetSelectedThumbnail") return AptValue::of(tmpl ? "fe\\source\\images\\skatepark\\" + tmpl->thumbnail : std::string()); // 0x825D2CC0
    if (method == "ParkSetup_GetSelectedBar") return AptValue::of(bar_);
    if (method == "ParkSetup_IsSelectedParkUnlocked") return AptValue::of(!lot || !unlocked || unlocked(*lot));
    if (method == "AreWeInSkatePark") return AptValue::of(false);
    return std::nullopt;
}

// ================================================================ Party Play
PartyPlayScreen::PartyPlayScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "PartyPlay", {"FEPartyPlay"}) {}
void PartyPlayScreen::on_prepare() {
    if (!skaters_.empty()) return;
    if (load_skaters) for (auto& s : load_skaters()) { skaters_.push_back(std::move(s.name_id)); recipes_.push_back(std::move(s.recipe)); }
    bool have_locations = false;
    if (load_locations) {
        locations_ = load_locations();
        for (const auto& l : locations_) have_locations = have_locations || !l.empty();
    }
    if (!skaters_.empty() && have_locations) return;
    events.push_back("PartyPlay: the game data gave no " + std::string(skaters_.empty() ? "skaters" : "locations") +
                     ": the converted menu data (partyplay.txt)");
    const bool want_skaters = skaters_.empty();
    for (const auto& r : read_records(data_dir / "partyplay.txt")) {
        if (r[0] == "skater" && r.size() >= 3 && want_skaters) { skaters_.push_back(r[2]); recipes_.push_back(r[1]); }
        else if (r[0] == "location" && r.size() >= 5 && !have_locations) {
            const int event = std::atoi(r[1].c_str());
            if (event >= 0 && event < 4) locations_[static_cast<std::size_t>(event)].push_back({r[2], r[3], r[4], r.size() > 5 ? r[5] : std::string()});
        }
    }
    if (skaters_.empty()) events.push_back("PartyPlay: no skaters (no db.big and no converted partyplay.txt)");
}
void PartyPlayScreen::on_open() { // OnEnter 0x8260EAB8: 2 players, editing player 0, every skater index 0, event 0, location 0
    page_ = player_ = event_ = location_ = 0;
    players_ = 2;
    skater_ = {};
    started_ = false;
    queue_state(1); // page 0's setup (0x8260EB78): SelectPlayers
}
bool PartyPlayScreen::on_input(FeInput in) { // ReceiveInput 0x8260F0B8 (the movie's UpdateInput is empty)
    if (started_) return false;
    const auto wrap = [](int value, int count) { return count > 0 ? (value % count + count) % count : 0; };
    const int step = in == FeInput::right || in == FeInput::down ? 1 : -1;
    switch (page_) {
    case 0: // the player count, 2..4 (no wrap)
        if (in == FeInput::select) { page_ = 1; queue_state(3); }
        else if (in == FeInput::back) return true; // restores the saved game mode and pops
        else if ((in == FeInput::left && players_ > 2) || (in == FeInput::right && players_ < 4)) { players_ += step; queue_state(2); }
        break;
    case 1: // each player's skater: up / down the player, left / right the skater (0x8260FBC8 / 0x8260FAB0 skip unusable ones)
        if (in == FeInput::select) { page_ = 2; queue_state(6); }
        else if (in == FeInput::back) { page_ = 0; queue_state(1); }
        else if (in == FeInput::up || in == FeInput::down) { player_ = wrap(player_ + step, players_); queue_state(5); }
        else if (in == FeInput::left || in == FeInput::right) {
            auto& skater = skater_[static_cast<std::size_t>(player_)];
            skater = wrap(skater + step, static_cast<int>(skaters_.size()));
            queue_state(4);
        }
        break;
    case 2: // the event, wrapping over Spot Battle / S.K.A.T.E. / Hall of Meat / 1-Up
        if (in == FeInput::select) { page_ = 3; location_ = 0; queue_state(8); } // 0x82518E50 takes that event's list
        else if (in == FeInput::back) { queue_state(3); page_ = 1; queue_state(3); }
        else if (in == FeInput::left || in == FeInput::right) { event_ = wrap(event_ + step, 4); queue_state(7); }
        break;
    case 3: // the location
        if (in == FeInput::select) {
            // 0x8260EB78 page 4: input stops (+124), the screen fades and 0x8260F838 starts the challenge as GM_PartyPlay.
            if (location_ < static_cast<int>(locations().size())) {
                started_ = true;
                if (start) start(locations()[static_cast<std::size_t>(location_)], players_);
            }
        }
        else if (in == FeInput::back) { page_ = 2; queue_state(6); }
        else if (in == FeInput::left || in == FeInput::right) { location_ = wrap(location_ + step, static_cast<int>(locations().size())); queue_state(9); }
        break;
    default: break;
    }
    return false;
}
std::vector<std::string> PartyPlayScreen::player_recipes() const {
    std::vector<std::string> out;
    for (int p = 0; p < players_; ++p) {
        const int index = skater_[static_cast<std::size_t>(p)];
        out.push_back(recipes_.empty() ? std::string() : recipes_[static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(recipes_.size()) - 1))]);
    }
    return out;
}
std::optional<AptValue> PartyPlayScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object != "FEPartyPlay") return std::nullopt;
    const auto name = [&](int player) -> std::string { // 0x8260FCE0: the marquee's name id, "#" when there are none; -1 = the edited player
        if (skaters_.empty()) return "#";
        const int index = skater_[static_cast<std::size_t>(std::clamp(player < 0 ? player_ : player, 0, 3))];
        return skaters_[static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(skaters_.size()) - 1))];
    };
    if (method == "GetPlayerCount") return AptValue::of(players_);
    if (method == "GetPlayerIndex") return AptValue::of(player_);
    if (method == "GetPlayerName") return AptValue::of(name(static_cast<int>(arg_number(args, 0))));
    if (method == "GetActivePlayerName") return AptValue::of(name(-1));
    if (method == "GetPartyPlayChallenge") return AptValue::of(event_);
    if (method == "GetPartyPlayLocation") // PartyPlayBackEnd::GetPartyPlayName 0x825BAB78: the challenge's Title
        return AptValue::of(location_ < static_cast<int>(locations().size()) ? locations()[static_cast<std::size_t>(location_)].title : std::string("#Invalid Title"));
    return std::nullopt; // GetPartyPlayLargeImage (SetState 10) is not registered by TU3 and TU3 never sends 10
}

// ================================================================ Party Play ready screen (FE state 32)
PartyPlayStartScreen::PartyPlayStartScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "PartyPlayPress_Start", {"FEPartyPlay"}) {
    // FE state 32's OnEnter 0x8260FD88 sets the screen (SetScreen 68) on every entry, so the movie starts fresh and reads
    // GetRoundText / GetPlayerReadyText again; a kept player showed the first turn's "Player 1 ready!" on every turn.
    rebuild_each_open_ = true;
}
bool PartyPlayStartScreen::on_input(FeInput in) {
    if (in != FeInput::select) return false;
    accepted_ = true;
    return true;
}
std::optional<AptValue> PartyPlayStartScreen::native(std::string_view object, std::string_view method, std::span<const AptValue>) {
    if (object != "FEPartyPlay") return std::nullopt;
    if (method == "GetRoundText") return AptValue::of("#" + (format ? format("ID_PARTY_PLAY_ROUND", round_) : "Round " + std::to_string(round_)));
    if (method == "GetPlayerReadyText") return AptValue::of("#" + (format ? format("ID_PARTY_PLAY_PLAYER_READY", player_) : "Player " + std::to_string(player_)));
    return std::nullopt;
}

// ================================================================ CommonBrowser: My Parks, skate.Reel My Replays / My Photos
namespace {
constexpr int browser_wait_for_data = 0, browser_update_selected_thumb = 9;
constexpr int browser_window = 8; // MAX_THUMBNAILS (the movie) and the state's window step (0x82621B50)
}
CommonBrowserScreen::CommonBrowserScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "CommonBrowser", {"CommonBrowser"}) {}
AptValue CommonBrowserScreen::global(std::string_view name) {
    static constexpr std::array<std::string_view, 11> kModes{"WaitForData", "OnlineDataReady", "LocalPhotoDataReady", "LocalVideoDataReady",
        "LocalSkateParkDataReady", "SetupFilterTabs", "UpdateSelectedTopTab", "UpdateSelectedBottomTab", "UpdateAvailableSpace",
        "UpdateSelectedMediaThumb", "CareerPhotoDataReady"};
    constexpr std::string_view prefix = "FECommonBrowserMode_";
    if (name.starts_with(prefix))
        for (std::size_t i = 0; i < kModes.size(); ++i) if (name.substr(prefix.size()) == kModes[i]) return AptValue::of(static_cast<int>(i));
    return RetailScreen::global(name);
}
int CommonBrowserScreen::data_ready_mode() const { return content_ == Content::photos ? 2 : content_ == Content::videos ? 3 : 4; }
void CommonBrowserScreen::on_prepare() { // the saved parks, read again on every open (the editor and Save Park write them)
    parks_.clear();
    if (content_ != Content::parks) return; // HOST: the port saves no replays or photos
    if (list_parks) { parks_ = list_parks(); return; }
    for (const auto& r : read_records(data_dir / "parks.txt")) {
        if (r[0] != "lot" || r.size() < 4) continue;
        const auto stem = r[3].starts_with("DIST_") ? r[3].substr(5) : r[3];
        const auto layout = parks_dir / (stem + ".layout"), saved = parks_dir / (stem + ".name");
        std::error_code ec;
        const bool named = skate3::io::exists(saved, ec);
        if (!named && (!skate3::io::exists(layout, ec) || skate3::io::file_size(layout, ec) == 0)) continue;
        // [13] the saved date (0x825B7AF0: gmtime of the save, month / day / year outside Europe)
        const auto& dated = named ? saved : layout;
        const auto written = std::chrono::clock_cast<std::chrono::system_clock>(skate3::io::last_write_time(dated, ec));
        const std::chrono::year_month_day day{std::chrono::floor<std::chrono::days>(written)};
        char date[32];
        std::snprintf(date, sizeof date, "%u/%u/%d", static_cast<unsigned>(day.month()), static_cast<unsigned>(day.day()), static_cast<int>(day.year()));
        std::string name;
        if (named) std::getline(skate3::io::ifstream(saved) >> std::ws, name);
        parks_.push_back({r[1], r[2], r[3], date, name});
    }
}
void CommonBrowserScreen::refresh() {
    on_prepare();
    index_ = std::clamp(index_, 0, std::max(0, static_cast<int>(parks_.size()) - 1));
    window_ = index_ / 8 * 8;
    queue_state(data_ready_mode());
}
void CommonBrowserScreen::on_open() { // OnEnter 0x826211F8: selection 0, then the local provider's data arrives
    if (list_parks) on_prepare(); // the container's records as they are now (Save Park / delete change them)
    index_ = window_ = 0;
    queue_state(browser_wait_for_data);
    queue_state(data_ready_mode());
}
bool CommonBrowserScreen::on_input(FeInput in) { // ReceiveInput 0x82621778
    const int count = static_cast<int>(parks_.size());
    int step = 0;
    switch (in) {
    case FeInput::back: play_sound("FE_SOUND_CORE_B_BUTTON"); return true; // PopState(59)
    case FeInput::up: step = -4; break;
    case FeInput::down: step = 4; break;
    case FeInput::left: step = -1; break;
    case FeInput::right: step = 1; break;
    default: return RetailScreen::on_input(in); // A: the movie's UpdateInput -> OnMediaThumbSelected
    }
    if (count > 0) play_sound(nav_sound(in));
    // 0x82621B50 / 0x82621D10: forward stops at the last item, back stays put past the first; a new window of 8 refills the thumbs
    const int next = step > 0 ? std::min(index_ + step, std::max(0, count - 1)) : (index_ + step >= 0 ? index_ + step : index_);
    if (next == index_) return false;
    index_ = next;
    const int window = index_ / browser_window;
    queue_state(window != window_ ? data_ready_mode() : browser_update_selected_thumb);
    window_ = window;
    return false;
}
std::optional<AptValue> CommonBrowserScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Game" && method == "ImageRenderer_MemcardLoad") { // image_renderer.LoadMemcardTexture(10, id): the item's .H thumbnail
        const auto id = static_cast<std::uint32_t>(arg_number(args, args.size() >= 3 ? args.size() - 2 : 1));
        const auto index = args.empty() ? AptValue{} : args.back();
        if (memcard_texture) if (const auto name = memcard_texture(id); !name.empty())
            return invoke(AptValue::of("Game"), "ImageRenderer_Load", std::array{AptValue::of(name), index});
        return AptValue{};
    }
    if (object != "CommonBrowser") return std::nullopt;
    const int count = static_cast<int>(parks_.size());
    if (method == "GetTitle") // INFERRED: the provider's title (vt+24) is not traced; the crossbar label of the entry
        return AptValue::of(content_ == Content::parks ? "ID_CROSSBAR_MY_PARKS" : content_ == Content::videos ? "ID_CROSSBAR_SKATEREEL_MY_REPLAYS"
                                                                                                                : "ID_CROSSBAR_SKATEREEL_MY_PHOTOS");
    if (method == "GetNumItems" || method == "GetNumItemsForScrollBar") return AptValue::of(count);
    if (method == "GetCurrentMediaThumbIndex") return AptValue::of(index_);
    if (method == "GetCurrentWindowIndex") return AptValue::of(window_);
    if (method == "GetCurrentContentType") return AptValue::of(static_cast<int>(content_)); // 0 photo, 1 video ('reel'), else 'park'
    if (method == "GetMediaThumbData") { // 0x825B7AF0: the fields the movie reads ([2] thumbnail, [5] owner, [9] location, [13] date, [18] park name)
        const int i = static_cast<int>(arg_number(args, 0));
        if (i < 0 || i >= count) return AptValue{};
        const auto& park = parks_[static_cast<std::size_t>(i)];
        const std::string name = !park.name.empty() ? park.name : localize ? utf8(localize(park.title)) : park.title;
        return array({AptValue::of(name), AptValue::of("0.00"), AptValue::of(static_cast<int>(park.id)), AptValue::of(0), AptValue::of(false), AptValue::of(""),
                      AptValue::of(0), AptValue::of(""), AptValue::of(0), AptValue::of(park.title), AptValue::of("ID_TAG_NONE"), AptValue::of(""),
                      AptValue::of(""), AptValue::of(park.date), AptValue::of(0), AptValue::of(0), AptValue::of(false), AptValue::of(0.0),
                      AptValue::of(name), AptValue::of(park.author), AptValue::of(false)});
    }
    if (method == "OnMediaThumbSelected") { // TU3 loads the park (asking first when the current one has unsaved changes)
        const int i = static_cast<int>(arg_number(args, 0));
        if (i >= 0 && i < count && load_park) load_park(parks_[static_cast<std::size_t>(i)]);
        return AptValue{};
    }
    if (method == "GetSelectedTopLevelTabIndex" || method == "GetSelectedBottomLevelTabIndex") return AptValue::of(0);
    if (method == "GetTopLevelTabNames" || method == "GetBottomLevelTabNames" || method == "GetBottomLevelTabIconNames") return array({});
    if (method == "GetSpaceAvailableText") return AptValue::of("");
    if (method == "ShowSelectButton") return AptValue::of(count > 0);
    if (method == "ShowDeleteButton") return AptValue::of(count > 0 && static_cast<bool>(delete_park)); // local parks can be deleted
    if (method == "OnMediaThumbDelete") {
        const int i = static_cast<int>(arg_number(args, 0));
        if (i >= 0 && i < count && delete_park) delete_park(parks_[static_cast<std::size_t>(i)]);
        return AptValue{};
    }
    if (method == "ShouldShowSpaceAvailableText" || method == "ShowDeleteBookmarkButton" || method == "ShowBookmarkButton" ||
        method == "ShowUploadButton" || method == "ShowFeatureButton" || method == "ShowPlayerFeatureButton" || method == "IsOnline" ||
        method == "GetIsFromWebKit" || method == "GetHasOnlineContentError")
        return AptValue::of(false); // HOST: no delete (the layout files are the port's saves), nothing online
    if (method == "SignInToOnline" || method == "OnMediaThumbUpload" || method == "OnMediaThumbBookmark" ||
        method == "OnMediaThumbFeature")
        return AptValue{};
    return std::nullopt;
}

// ================================================================ The keyboard stand-in (popup/sk8popup)
TextEntryPopup::TextEntryPopup(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "Popup", {"Popup"}) {}
void TextEntryPopup::on_open() { // SetState 0: Refresh (the description and the button row)
    edit_.max_length = max_length;
    edit_.valid_characters = valid_characters;
    edit_.set(initial_text ? initial_text() : std::string()); // the caret after it
    done_ = false;
    queue_state(0);
    // The movie hides its clip in the constructor; the popup manager shows it with ScreenManager.ShowScreen(id, 'true')
    // (screenmanager.apt 0x678: the loaded clip's _visible), which the port does here.
    if (auto* p = player()) p->root().set_visible(true);
}
void TextEntryPopup::key(const TextKey& key, const TextClipboard& clipboard) {
    if (entering() && edit_.apply(key, clipboard)) queue_state(1); // the description again
}
bool TextEntryPopup::on_input(FeInput in) {
    if (in == FeInput::select) { // the keyboard's accept (an empty name keeps the old one)
        done_ = true;
        if (accepted) accepted(edit_.text()); // message 124: the host keeps the old name for an empty entry, then saves
        return true;
    }
    if (in != FeInput::back) return false;
    done_ = true; // cancel
    return true;
}
std::optional<AptValue> TextEntryPopup::native(std::string_view object, std::string_view method, std::span<const AptValue>) {
    if (object != "Popup") return std::nullopt;
    if (method == "GetDescription") { // one line: the movie spaces its rows by body.maxscroll, 1 for an autosized field here
        std::string title = localize ? utf8(localize(title_id)) : title_id;
        while (title.ends_with(':') || title.ends_with(' ')) title.pop_back(); // (some of the titles bring their own)
        return AptValue::of("#" + title + ": " + edit_.display()); // the caret / the selection marked (TextEdit::display)
    }
    if (method == "GetNumOptions") return AptValue::of(1); // one option: the A button reads Continue
    if (method == "GetOption") return AptValue::of("ID_COMMON_CONTINUE");
    if (method == "IsPopupCancelable") return AptValue::of(true);
    return std::nullopt;
}

// ================================================================ Option popups (popup/sk8popup)
ChoicePopup::ChoicePopup(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "Popup", {"Popup"}) { waits_for_intro_ = false; }
void ChoicePopup::on_open() { // FrontEndState_Popup::OnEnter 825EF440
    play_sound("FE_SOUND_CORE_POPUP");
    index_ = std::clamp(default_option, 0, std::max(0, static_cast<int>(options.size()) - 1));
    pending_moves_ = 0;
    shown_ = false;
    queue_state(0);
    if (auto* p = player()) p->root().set_visible(true); // ScreenManager.ShowScreen(id, 'true'), as TextEntryPopup
}
void ChoicePopup::update(double seconds) {
    if (!shown_ && is_open() && !closing()) { // (one answered on its open frame is already playing its outro)
        if (auto* p = player()) {
            for (int n = 0; n < 64 && !intro_complete(); ++n) p->advance();
            flush_states();
        }
        shown_ = true;
    }
    RetailScreen::update(seconds);
    if (pending_moves_ == 0 || !intro_complete() || !ready()) return;
    const auto key = key_of(pending_moves_ > 0 ? FeInput::down : FeInput::up);
    for (int k = std::abs(pending_moves_); k > 0; --k) update_input(key);
    pending_moves_ = 0;
}
bool ChoicePopup::on_input(FeInput in) {
    const int n = static_cast<int>(options.size());
    if (in == FeInput::up || in == FeInput::down) {
        const int before = index_;
        if (in == FeInput::up && index_ > 0) --index_;
        else if (in == FeInput::down && index_ + 1 < n) ++index_;
        if (!intro_complete()) { pending_moves_ += index_ - before; return false; } // the picker is not up yet: replayed in update
        // sk8popup UpdateInput (0x17E3 in the movie): any key but a cancelling AptPrevious goes to mcPanel.mMenuPicker.UpdateInput, which
        // moves the highlight and answers Game.OnMenuHilight (native below). Without it the highlight never moved (Party Play's Exit /
        // Restart confirmations, 2026-11-15).
        update_input(key_of(in));
        return false;
    }
    if (in == FeInput::select && n > 0) { play_sound("FE_SOUND_CORE_A_BUTTON"); if (chosen) chosen(index_); return true; }
    else if (in == FeInput::back && cancelable) { play_sound("FE_SOUND_CORE_B_BUTTON"); if (cancelled) cancelled(); return true; }
    return false;
}
std::optional<AptValue> ChoicePopup::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Game" && method == "OnMenuHilight") { // the picker's row (menu, row), as the other menu_picker screens read it
        const int row = static_cast<int>(arg_number(args, 1));
        // (during the intro the picker announces its starting row: the option a move before it was up chose stays)
        if (row >= 0 && row < static_cast<int>(options.size()) && intro_complete() && pending_moves_ == 0) index_ = row;
        return AptValue{};
    }
    if (object != "Popup") return std::nullopt;
    // TU3's Popup.GetDescription / GetTitle hand over the template's string id and its FE localizes any key the language table has
    // (the boot's autosave warning: MC_AUTOSAVE_WARNING2_PS3, in LANGUAGE_<Name>_Global); the port's text rule localizes only ID_
    // keys, so another key is passed resolved, as literal text (as TrickGuideScreen::shown does).
    const auto shown = [&](const std::string& key) -> std::string {
        if (key.empty() || key.front() == '#' || key.starts_with("ID_") || !localize) return key;
        const auto text = localize(key);
        return text.empty() ? key : "#" + utf8(text);
    };
    if (method == "GetDescription") return AptValue::of(shown(description_id));
    if (method == "GetTitle") return AptValue::of(shown(title_id));
    if (method == "GetNumOptions") return AptValue::of(static_cast<int>(options.size()));
    if (method == "GetOption") {
        const auto i = static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)));
        return AptValue::of(i < options.size() ? options[i] : std::string("#"));
    }
    if (method == "IsPopupCancelable") return AptValue::of(cancelable);
    return std::nullopt;
}

Challenge101Screen::Challenge101Screen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "Challenge101", {"Mission"}) {}
void Challenge101Screen::on_open() { play_sound("FE sound 0xA4ACF4FA"); } // fe skate_101_screen
bool Challenge101Screen::on_input(FeInput in) {
    if (in != FeInput::select) return false;
    play_sound("FE sound 0xEA167A71"); // fe core_a_button
    if (closed) closed();
    return true;
}
std::optional<AptValue> Challenge101Screen::native(std::string_view object, std::string_view method, std::span<const AptValue>) {
    if (object == "Mission" && method == "GetChallenge101DescriptionString") return AptValue::of(description_id);
    return std::nullopt;
}

// Create-A-Skater: assets/src/create_skater.cpp.

// ================================================================ skate.Park editor (object dropper)
namespace {
// FEObjectDropperScreenMode_* (registered from the 30-name table at 0x8302C440; INFERRED: value = index).
enum DropperState {
    dropper_free_cam = 0, dropper_catalog = 1, dropper_manipulate = 2, dropper_refresh = 3, dropper_next_category = 4, dropper_previous_category = 5,
    dropper_next_sub = 6, dropper_previous_sub = 7, dropper_next_item = 8, dropper_previous_item = 9, dropper_refresh_info = 27,
    dropper_goto_subs = 28, dropper_goto_items = 29};
std::string upper(std::string s) { for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return s; }
} // namespace
const ParkEditModel::Item* ParkEditModel::current_item() const {
    if (super_index < 0 || static_cast<std::size_t>(super_index) >= supers.size()) return nullptr;
    const auto& subs = supers[static_cast<std::size_t>(super_index)].subs;
    if (sub_index < 0 || static_cast<std::size_t>(sub_index) >= subs.size()) return nullptr;
    const auto& items = subs[static_cast<std::size_t>(sub_index)].items;
    return item_index >= 0 && static_cast<std::size_t>(item_index) < items.size() ? &items[static_cast<std::size_t>(item_index)] : nullptr;
}
// ---- the catalogue preview (research/park_editor/remaining.md 1.4 Port, RECOVERED) ----
// 825D1480 RefreshItem (after an item move, entering the items, a size / style change, SetMode 2 with E+719 / S+89 == 0): when the
// (super, sub) has items: an item other than cat+100 drops the held one (8288D330); cat+96 = the item, cat+104 = terrain, the model
// queued for streaming (Cm+32 / +44, max 2, Cm+40 = 1), cat+108 = 1.
void ParkEditModel::refresh_item() {
    const auto* item = current_item();
    if (!item || !sim) return;
    if (item->asset != preview_asset && sim->cancel) sim->cancel();
    preview_asset = item->asset;
    stream_asset = item->asset; // Cm+32 (read by 0x8288F048 while G+5965)
    preview_pending = true;
}
// 825D10A8 (leaving the catalogue, not to the quick menu / a popup): unless cat+16 (A kept it) 8288D330 and cat+96..108 = 0.
void ParkEditModel::leave_catalogue() {
    if (preview_kept) return;
    if (sim && sim->cancel) sim->cancel();
    preview_asset.clear();
    preview_pending = false;
}
// OnUpdate 825C84A8 (state 53, E+68 == 2) / 825C6058 (state 55, S+60 == 2), both while G+6014: 825D15C8 creates the requested
// preview once 8287F178 reports the model set streamed (HOST: the port's model library loads synchronously, so the next update):
// 82882060 of the current (super, sub, item) -> G+6049, the held item via the Sim hook; cat+108 = 0. State 53 then sends RefreshInfo
// (27) once E+700 is set and nothing is pending (E+700 = 0). The quick menu's OnUpdate 825CE320 runs 825D15C8 too while G+6048
// (opened from the catalogue: E+68 = 6, E+528 = 2), e.g. after its style change re-requested the item (825CCA18).
void ParkEditModel::preview_tick() {
    if (!sim || !(fe_mode == 2 || (!world_spawner && fe_mode == 6 && resume_mode == 2))) return;
    if (preview_pending) {
        const auto* item = current_item();
        const bool unlocked = item ? unlock_state(*item).unlocked : true;
        if (sim->preview && !preview_asset.empty()) sim->preview(preview_asset, unlocked);
        preview_pending = false;
    }
    if (!world_spawner && fe_mode == 2 && info_pending && !preview_pending) {
        info_pending = false;
        if (send_state) send_state(27);
    }
}
// 82881C00 (manipulate X with exactly one held record, before 8288D398): the catalogue's size filter Cm+256 = the model's size class
// (when non-zero), its visual type Cm+248 = the model's style (when not -1), rebuilt (8287FE88 + 82880708) when either changed;
// then every (super, sub) is searched for the model (first item index in a sub; the LAST (super, sub) holding it wins); found ->
// E+104 / +112 / +120 (E+128 = the style index, 825D0EF8 recount). INFERRED: matched by recipe name (TU3 compares the model id's
// low word, record +68).
bool ParkEditModel::find_in_catalogue(std::string_view name) {
    const int size = size_of(name), style = style_of(name);
    if (size != 0) size_filter = size;
    if (style != -1) style_index = style;
    if (size != 0 || style != -1) refilter();
    bool found = false;
    for (std::size_t s = 0; s < supers.size(); ++s)
        for (std::size_t b = 0; b < supers[s].subs.size(); ++b) {
            const auto& items = supers[s].subs[b].items;
            for (std::size_t i = 0; i < items.size(); ++i)
                if (items[i].name == name) {
                    super_index = static_cast<int>(s); sub_index = static_cast<int>(b); item_index = static_cast<int>(i);
                    found = true;
                    break;
                }
        }
    return found;
}
ParkEditModel::UnlockState ParkEditModel::unlock_state(const Item& item) const {
    if (item.unlock.empty() || !sim || !sim->unlock_state) return {}; // no tag: unlocked, no lock reason (82882060 / 82881F40 / ...)
    return sim->unlock_state(item.unlock);
}
// Popup templates (FrontEndManager::OpenPopup 825DECD8, 14-dword records at 0x83028050 + id * 0x38, RECOVERED in the IDA copy
// sk83_tu3-pe-preview.i64): +4 title, +8 text, +0x10 option count, +0x18.. options; +0 style, +0xC cancellable and +0x14 default 0.
// The EA Nation rows (sk83_tu3-pe-store.i64, research/private/tu3/symbols/pe-store/pop1/popups.txt): 0x26 is cancellable (B) with no
// option (825DEDD8 adds the 30 s timeout 826EF690); the others are style 0, not cancellable, default 0.
const ParkEditModel::PopupTemplate* ParkEditModel::popup_template(int id) {
    struct Row { int id; PopupTemplate t; };
    static constexpr std::array<Row, 14> kRows{{
        {0x26, {"ID_EANATION", "ID_ONLINE_SIGNING_IN", {"", ""}, 0}},
        {0x2A, {"ID_EANATION", "ID_ONLINE_SIGNIN_CANCELLED", {"ID_COMMON_OK", ""}, 1}},
        {0x4A, {"ID_EANATION", "ID_ONLINE_DISCONNECT_FROM_EA_SERVER", {"ID_COMMON_OK", ""}, 1}},
        {0x50, {"ID_EANATION", "ID_ONLINE_DISCONNECT_NO_NETWORK_CABLE", {"ID_COMMON_OK", ""}, 1}},
        {0x55, {"ID_EANATION", "ID_ONLINE_DISCONNECT_FROM_XBL_SP", {"ID_COMMON_OK", ""}, 1}},
        {0x7E, {"ID_EANATION", "ID_ONLINE_SIGNIN_FAILED_EA_SERVER", {"ID_COMMON_OK", ""}, 1}},
        {0x83, {"ID_EANATION", "ID_ONLINE_INVALID_GAMERTAG", {"ID_COMMON_OK", ""}, 1}},
        {0xBC, {"ID_ERROR_SKATE_PARK", "ID_SKATEPARK_PROGRESSION_LOCKED", {"ID_COMMON_YES", "ID_COMMON_NO"}, 2}},
        {0xBD, {"ID_ERROR_SKATE_PARK", "ID_SKATEPARK_BUYTHEDLC", {"ID_COMMON_YES", "ID_COMMON_NO"}, 2}},
        {0xBE, {"ID_ERROR_SKATE_PARK", "ID_SKATEPARK_DRPEPPERLOCK", {"ID_COMMON_OK", ""}, 1}},
        {0xBF, {"ID_ERROR_SKATE_PARK", "ID_SKATEPARK_DLCPROGRESSIONLOCK", {"ID_COMMON_OK", ""}, 1}},
        {0xC0, {"ID_ERROR_SKATE_PARK", "ID_SKATEPARK_ASSET_PROGRESSION_LOCKED", {"ID_COMMON_YES", "ID_COMMON_NO"}, 2}},
        {0xC1, {"ID_ERROR_SKATE_PARK", "ID_SKATEPARK_ASSET_DLC_LOCKED", {"ID_COMMON_YES", "ID_COMMON_NO"}, 2}},
        {0xC2, {"ID_ERROR_SKATE_PARK", "ID_SKATEPARK_DRPEPPERLOCKEDASSET", {"ID_COMMON_OK", ""}, 1}}}};
    for (const auto& r : kRows) if (r.id == id) return &r.t;
    return nullptr;
}
// YES on 0xC0 / 0xC1 (825CAB28 / 825CAA38, state 55: 825C6378 / 825C6280) sends flow message 95; 82700940 runs the purchase only when
// the Plasma (EA Nation) state is 11, else StateOnlineSignIn::DoSignIn(1): popup 0x26 and the connect (event 11 -> HandleConnect
// 8272D378 -> the Plasma connect -> Blaze ConnectionManager 82A0B140: state 6, NetConnConnect 82A1BCF0). Without a network address
// (no gateway / DNS: NetConnUpdateIspStatus 82A1AAE8 never reports '+isp') the connection's idle 82A0B7B8 leaves state 6 for 3 with
// 0x40060000 after 2000 ms (silent: its own timer; not silent: NetConn state 2's 2000 ms wait -> '-svc'), the dispatcher 829967B8
// passes (old 6, new 3) to the Sk8 listener 82739288 -> Sk8AppMan::ThrowError(6, 156, 0x40060000); the sign-in's update 826EEF80
// closes 0x26 and opens 82505868(BE, 6, 156, ..) (82505E54: IsCurrentUserSignedIn(toLive) ? (link ? 0x7E : 0x50) : 0x83).
int ParkEditModel::store_flow_offline_popup(bool signed_in_to_live, bool ethernet_link) {
    if (!signed_in_to_live) return 0x83; // ID_ONLINE_INVALID_GAMERTAG ("You need to be signed into Xbox LIVE ...")
    return ethernet_link ? 0x7E : 0x50;  // ID_ONLINE_SIGNIN_FAILED_EA_SERVER / ID_ONLINE_DISCONNECT_NO_NETWORK_CABLE
}
// 826EF690 (0x26 still shown after 30000 ms, Plasma not logged in): signed in to LIVE with a link ? (3, 52) : (6, 100, -1). This is
// 82505868's answer to (6, 100) (case 'd', 82743FC0 == 0): LIVE ? (link ? 0x4A : 0x50) : 0x55.
int ParkEditModel::store_flow_timeout_popup(bool signed_in_to_live, bool ethernet_link) {
    if (!signed_in_to_live) return 0x55; // ID_ONLINE_DISCONNECT_FROM_XBL_SP
    return ethernet_link ? 0x4A : 0x50;  // ID_ONLINE_DISCONNECT_FROM_EA_SERVER / ID_ONLINE_DISCONNECT_NO_NETWORK_CABLE
}
void ParkEditModel::locked_popup_choice(int id, int option) {
    if (option == 0 && (id == 0xC0 || id == 0xC1)) input_on = false; // 825CAB58 / 825CAA60 (S+90: 825C63A8 / 825C62AC); E+52 kept
    else fe_paused = false;                                            // 825CABEC / 825CAB14 / 825CAC0C: E+52 (S+52) = 0
}
std::optional<std::array<float, 2>> ObjectDropperScreen::feng_shui_bar(bool dynamic) const {
    if (!model_.sim) return std::nullopt; // FE states 53 and 55 (the spawner's movie draws the props bar only)
    return dynamic ? model_.smackable_bar : model_.terrain_bar;
}
int ParkEditModel::size_of(std::string_view name) { // the THIRD token ("ba_bigstairs_lrg_Downtown" -> "lrg")
    if (name.size() < 4 || name[2] != '_') return 0;
    const auto second = name.find('_', 3);
    if (second == std::string_view::npos) return 0;
    const auto third = name.find('_', second + 1);
    std::string t(name.substr(second + 1, third == std::string_view::npos ? std::string_view::npos : third - second - 1));
    for (auto& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return t == "sm" || t == "sml" ? 1 : t == "md" || t == "med" ? 2 : t == "lg" || t == "lrg" ? 3 : 0;
}
int ParkEditModel::style_of(std::string_view name) const {
    const auto at = name.rfind('_');
    if (at == std::string_view::npos) return -1;
    std::string suffix(name.substr(at + 1));
    for (auto& c : suffix) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (std::size_t i = 0; i < visual_types.size(); ++i) {
        std::string s = visual_types[i].style;
        for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (s == suffix) return static_cast<int>(i);
    }
    return -1;
}
void ParkEditModel::refilter() {
    supers.clear();
    const int style = visual_types.empty() ? -1 : style_index;
    for (const auto& sp : catalog) {
        Super out{sp.name, sp.label, sp.icon, {}};
        for (const auto& sb : sp.subs) {
            Sub kept{sb.name, sb.label, sb.icon, {}};
            for (const auto& it : sb.items) {
                const int s = style_of(it.name), z = size_of(it.name);
                if ((style == -1 || s == -1 || s == style) && (size_filter == 0 || z == 0 || z == size_filter)) kept.items.push_back(it);
            }
            if (!kept.items.empty()) out.subs.push_back(std::move(kept));
        }
        if (!out.subs.empty()) supers.push_back(std::move(out));
    }
    const auto clamp = [](int v, std::size_t n) { return n ? std::clamp(v, 0, static_cast<int>(n) - 1) : 0; };
    super_index = clamp(super_index, supers.size());
    const auto* subs = supers.empty() ? nullptr : &supers[static_cast<std::size_t>(super_index)].subs;
    sub_index = clamp(sub_index, subs ? subs->size() : 0);
    item_index = clamp(item_index, subs && !subs->empty() ? (*subs)[static_cast<std::size_t>(sub_index)].items.size() : 0);
}
ObjectDropperScreen::ObjectDropperScreen(std::shared_ptr<const AptMovieContext> movie, ParkEditModel& model)
    : RetailScreen(std::move(movie), "ObjectDropper", {"SkatePark"}), model_(model) {}
AptValue ObjectDropperScreen::global(std::string_view name) {
    // The state registers its 30 mode names (table 0x8302C440, FrontEnd vt+28 in 0x825C79B0) as globals; INFERRED value = index.
    static constexpr std::array<std::string_view, 30> kModes{"FreeCam", "Catalog", "Manipulate", "Refresh", "NextCategory", "PreviousCategory",
        "NextSubCategory", "PreviousSubCategory", "NextItem", "PreviousItem", "NextType", "PreviousType", "SnapObject", "MoveOnLockedAxis",
        "RotateObject", "GroupSelect", "HideSelection", "ShowSelection", "Delete", "RefreshFengShui", "EnableUI", "DisableUI", "RefreshDuplicate",
        "RefreshFineTune", "RefreshSize", "ShowLockAxis", "ShowRotate", "RefreshInfo", "GotoSubCategories", "GotoItems"};
    constexpr std::string_view prefix = "FEObjectDropperScreenMode_";
    if (name.starts_with(prefix))
        for (std::size_t i = 0; i < kModes.size(); ++i) if (name.substr(prefix.size()) == kModes[i]) return AptValue::of(static_cast<int>(i));
    return RetailScreen::global(name);
}
void ObjectDropperScreen::on_prepare() {
    if (!model_.supers.empty() || model_.sim) return; // park worlds: the host builds the catalogue from the game data
    for (const auto& r : read_records(data_dir / "park_catalog.txt")) {
        if (r[0] == "super" && r.size() >= 4) model_.supers.push_back({r[1], r[2], r[3], {}});
        else if (r[0] == "sub" && r.size() >= 5 && !model_.supers.empty()) model_.supers.back().subs.push_back({r[2], r[3], r[4], {}});
        else if (r[0] == "item" && r.size() >= 4)
            for (auto& s : model_.supers) for (auto& sub : s.subs) if (sub.name == r[1]) sub.items.push_back({r[2], r[3]});
    }
    if (model_.supers.empty()) events.push_back("ObjectDropper: no private/menu/park_catalog.txt (run tools/park/convert_park_objects.py, then tools/menus/export_menu_data.py)");
}
void ObjectDropperScreen::on_open() {
    model_.send_state = [this](int state) { queue_state(state); };
    if (model_.sim && model_.world_spawner) { // FE state 55: OnEnter 825C5AF8 -> 825C5B78, screen loaded 825C6168, then SetMode(1) (825C6018)
        if (std::exchange(model_.spawner_resume, false)) { // HOST: back from a popup (no overlay popups in the port): S+60 resumes
            const int mode = model_.fe_mode;
            model_.fe_mode = 0;
            model_.set_spawner_mode(mode >= 1 && mode <= 3 ? mode : 1);
            return;
        }
        model_.fe_paused = false; model_.input_on = true; // UpdateOnEnter 82D09998: S+52 = 0; OnEnter 825C5AF8: S+90 = 1
        model_.fe_mode = 0; model_.duplicate = false; model_.hint = 0; model_.control = 2;   // S+88 = 0, S+76 = 0, S+68 = 2 (825C5B78)
        model_.preview_asset.clear(); model_.preview_pending = model_.preview_kept = false;
        model_.selecting_sub = false; // S+89: not reset by 825C5B78 (ctor NF); the screen opens on GotoItems (INFERRED: the items list)
        queue_state(29);              // 825C6168: S+52 = 0, S+90 = 1, SetState(29 GotoItems)
        model_.set_spawner_mode(1);
        return;
    }
    if (model_.sim && !model_.world_spawner) { // OnEnter 825C79E0, then SetMode(1). (A popup or the quick menu over the editor
        // does not come through here: the movie stays open under it, PauseFrontEnd::push_overlay.)
        model_.fe_paused = false; model_.input_on = true; // UpdateOnEnter 82D09998: E+52 = 0; OnEnter 825C79E0: E+708 = 1 (825C7A24)
        model_.preview_asset.clear(); model_.preview_pending = model_.preview_kept = model_.info_pending = false; // G.Leave dropped it
        model_.fe_mode = 0; model_.control = 2; model_.hint = 0; model_.duplicate = model_.fine_tune = model_.a_armed = false;
        model_.picked_from_park = model_.y_deleting = false; model_.group_hold = 0; model_.lockout_ms = 0.f;
        model_.set_fe_mode(1);
        return;
    }
    model_.mode = ParkEditModel::Mode::free_cam;
    model_.held.clear();
    model_.cursor.reset();
    queue_state(dropper_free_cam);
}
// ---- the TU3 editor (park worlds), research notes park-editor-fe.md 1.2 / 2.1-2.4 ----
namespace {
constexpr std::uint64_t snd(std::uint32_t high) { return std::uint64_t(high) << 32; } // GlobalFEPlaySound key: hash << 32
}
void ParkEditModel::set_fe_mode(int next) { // SetMode 825CC4F8
    if (next == fe_mode || !sim) return;
    const int old = fe_mode;
    lockout_ms = 0.f;
    if (old == 2 && next != 5 && next != 6) { // leaving the catalog: 8288DBC8(1, 0), 8288DB00(0), G+5965 = G+5864 = 0, 825D10A8, B 300 ms
        if (sim->set_validity) sim->set_validity(true, false);
        if (sim->set_preview) sim->set_preview(false);
        if (sim->set_catalogue_budget) sim->set_catalogue_budget(false); // G+5965 = 0
        if (sim->set_fixed_camera) sim->set_fixed_camera(false);
        leave_catalogue();
        lockout_ms = 300.f;
    }
    if (old == 3) { if (next != 5 && next != 6) picked_from_park = false; control = 2; if (sim->set_tuning) sim->set_tuning(0); }
    if (old == 4) { if (sim->set_tuning) sim->set_tuning(0); if (next != 6 && sim->end_group) sim->end_group(); group_hold = 0; }
    if (old == 1 && sim->set_tuning) sim->set_tuning(0);
    if (old == 5 || old == 6) lockout_ms = 300.f;
    if (next == 5 || next == 6) resume_mode = old;
    fe_mode = next;
    const auto send = [&](int s) { if (send_state) send_state(s); };
    switch (next) {
    case 1: a_held_ms = 0.f; a_armed = y_deleting = false; send(0); if (sim->set_mode) sim->set_mode(1); if (sim->set_tuning) sim->set_tuning(1); break;
    case 2: // E+700 = 1; G.SetMode(0); 8288DBC8(0, 0); 8288DB00(1); G+5965 = 1, G+5840 = G+5844 = 0, G+5864 = 1; 825D0EF8; cat+16 = 0;
            // sound; E+719 (kept from before: TU3 does not reset it here) ? 8288D330 + cat+96..108 = 0 : 825D1480; SetState(1)
        info_pending = true;
        if (sim->set_mode) sim->set_mode(0);
        if (sim->set_validity) sim->set_validity(false, false);
        if (sim->set_preview) sim->set_preview(true);
        if (sim->set_catalogue_budget) sim->set_catalogue_budget(true); // G+5965 = 1
        if (sim->set_fixed_camera) sim->set_fixed_camera(true);
        preview_kept = false;
        if (sim->sound) sim->sound(snd(0x06D5C284));
        if (selecting_sub) { if (sim->cancel) sim->cancel(); preview_asset.clear(); preview_pending = false; }
        else refresh_item();
        send(1);
        break;
    case 3: hint = 0; send(2); if (sim->set_mode) sim->set_mode(1); if (sim->set_tuning) sim->set_tuning(2); break;
    case 4: if (sim->set_mode) sim->set_mode(1); if (sim->set_tuning) sim->set_tuning(1);
            if (old == 6) break; // back from the quick menu: the group picked so far stays
            send(15); if (sim->sound) sim->sound(snd(0x946E6B4A)); if (sim->begin_group) sim->begin_group(); group_hold = 1; break;
    case 5: case 6: if (duplicate) { duplicate = false; send(22); } if (sim->set_mode) sim->set_mode(0); break;
    default: if (sim->set_mode) sim->set_mode(0); break;
    }
}
std::uint32_t ParkEditModel::hand_locks() const {
    std::uint32_t lock = 0;
    if (filtered(20)) lock |= kGodHandLockElevate;
    if (filtered(5)) lock |= kGodHandLockRotate;
    if (filtered(34)) lock |= kGodHandLockModifier;
    if (control == 1) { // RB held: the two axes have their own names
        if (filtered(6)) lock |= kGodHandLockLeftRight;
        if (filtered(7)) lock |= kGodHandLockForwardBack;
    } else if (filtered(19)) lock |= kGodHandLockLeftRight | kGodHandLockForwardBack;
    return lock;
}
// ==== career story ==== the E+536 input filter per mode and key (825CBB18, 825CAC18, 825CA178, 825C9818; research/park_editor/fe.md 2.1-2.4): true =
// the key does nothing. A key that is only partly blocked (A let go, A and X with LB held, RB and RT with their hints) is asked where it acts; LB, LT and
// the other releases never are.
static bool dropper_key_filtered(const ParkEditModel& m, int key) {
    if (!m.input_filter && !m.in_challenge) return false;
    const auto f = [&](int bit) { return m.filtered(bit); };
    switch (m.fe_mode) {
    case 1: // free cam
        switch (key) {
        case 3: return f(0);
        case 1: return f(1);
        case 4: return f(2);
        case 5: return f(3);
        case 2: return f(12) && f(13) && f(14);
        }
        return false;
    case 2: // catalogue
        switch (key) {
        case 3: return f(0);
        case 1: return f(1);
        case 2: return f(11);
        }
        return f(10); // X, the tabs and up / down
    case 3: // manipulate
        switch (key) {
        case 3: return f(0);
        case 1: return f(1);
        case 4: return f(2);
        case 5: return f(3);
        case 2: return f(4) && (f(9) || !m.lb_held);
        case 11: return f(8);
        }
        return false;
    case 4: // group select
        switch (key) {
        case 3: return f(0);
        case 1: return f(1);
        case 2: return f(16);
        case 4: return f(17);
        case 5: return f(15) && (f(18) || !m.lb_held);
        }
        return false;
    }
    return false;
}
static bool dropper_tu3_input(ParkEditModel& m, int key, const std::function<void(int)>& send) {
    auto& s = *m.sim;
    if (key == 0 && m.in_challenge) { m.challenge_question = true; return false; }
    if (dropper_key_filtered(m, key)) {
        if (m.trace_keys) std::cout << "PARK_EDITOR key " << key << " filtered (mode " << m.fe_mode << ", E+536 0x" << std::hex << m.input_filter << std::dec << ")\n";
        return false;
    }
    const auto sound = [&](std::uint32_t h) { if (s.sound) s.sound(snd(h)); };
    const auto call = [](const std::function<bool()>& f) { return f && f(); };
    const int supers = static_cast<int>(m.supers.size());
    const int subs = supers ? static_cast<int>(m.supers[static_cast<std::size_t>(m.super_index)].subs.size()) : 0;
    const int items = subs ? static_cast<int>(m.supers[static_cast<std::size_t>(m.super_index)].subs[static_cast<std::size_t>(m.sub_index)].items.size()) : 0;
    const auto wrap = [](int v, int n) { return n > 0 ? ((v % n) + n) % n : 0; };
    switch (m.fe_mode) {
    case 1: // free cam 825CBB18
        switch (key) {
        case 9: if (call(s.has_hover)) { sound(0x1DAA5144); m.duplicate = true; send(22); } break;
        case 53: if (m.duplicate) { m.duplicate = false; send(22); } break;
        // 825CB440(E, toPause, flow, pop): both keys leave the editor (the screen closes); the host's leave(to_pause) decides where
        // to: Start -> the pause menu (E+709 = 1: slot 12 825C8410 pushes state 56), B -> the game (Flow message 119, no pause menu)
        case 0: sound(0x1A5383D3); sound(0x90D2BCB8); if (s.leave) s.leave(true); m.set_fe_mode(0); return true;
        case 3: if (m.lockout_ms > 0.f) break; sound(0x90D2BCB8); if (s.leave) s.leave(false); m.set_fe_mode(0); return true;
        case 1: if (s.open_quick_menu) { sound(0x31D866E5); s.open_quick_menu(); } break;
        case 5: if (!call(s.has_hover) || !m.lb_held) m.set_fe_mode(2); break;
        case 4:
            if (call(s.has_hover)) {
                if (!m.y_deleting) { if (s.snapshot) s.snapshot(); m.y_deleting = true; m.y_repeat_ticks = 60; m.y_ticks = 0; }
                if (call(s.delete_hover)) { m.dirty = true; send(19); sound(0xB388FC9B); send(18); }
            }
            break;
        case 2: m.a_armed = true; break; // over nothing too: held it starts a group (825C84A8; the original only asks whether there is any piece)
        case 48: m.y_deleting = false; send(0); break;
        case 46:
            if (!m.a_armed) break;
            m.a_armed = false; m.a_held_ms = 0.f;
            if (!call(s.has_hover)) break;
            if (m.lb_held && !m.filtered(14)) { // clone what is highlighted (FreeCam_Clone)
                if (call(s.clone_hover)) { sound(0x608EAD63); m.set_fe_mode(3); }
                else if (s.object_limit_popup) s.object_limit_popup();
            } else if (!m.filtered(12)) { // FreeCam_PickUp
                if (s.snapshot) s.snapshot();
                if (call(s.pick_up)) { m.picked_from_park = true; sound(0xBF67C43D); m.set_fe_mode(3); }
            }
            break;
        }
        return false;
    case 2: // catalog 825CAC18
        switch (key) {
        case 3:
            sound(0x9886E6FF);
            if (m.selecting_sub) m.set_fe_mode(1);
            else { // 8288D330 (the preview dropped), cat+96 = (1, 0), cat+104 = cat+108 = 0, E+719 = 1, GotoSubCategories
                if (s.cancel) s.cancel();
                m.preview_asset.clear(); m.preview_pending = false;
                m.selecting_sub = true; send(28);
            }
            break;
        case 1: // the quick menu from the items list when the current item is unlocked (82882060)
            if (const auto* item = m.current_item(); !m.selecting_sub && item && m.unlock_state(*item).unlocked && s.open_quick_menu) s.open_quick_menu();
            break;
        case 2:
            if (m.selecting_sub) { if (items) { sound(0xEA167A71); m.selecting_sub = false; m.item_index = 0; m.refresh_item(); send(29); } }
            else if (const auto* item = m.current_item(); item && !m.preview_pending) { // E+188 == 0
                const auto lock = m.unlock_state(*item);
                if (lock.unlocked) { // 8288EE08 (CanPlace of cat+100), then the held preview is the manipulated item (cat+16 = 1)
                    if (s.preview_budget && !s.preview_budget(item->asset)) { if (s.object_limit_popup) s.object_limit_popup(); break; } // 825C8E20
                    m.dirty = true; m.preview_kept = true; sound(0xAAC64840);
                    m.set_fe_mode(3);
                    if (s.auto_zoom) s.auto_zoom(); // 8288D488
                    std::cout << "PARK_EDITOR catalogue A: " << item->name << " held from the preview\n";
                } else if (lock.drpepper) { if (s.locked_popup) { m.fe_paused = true; s.locked_popup(0xC2); } } // 82881F40: E+52 = 1 (825CAE8C), ID_SKATEPARK_DRPEPPERLOCKEDASSET
                else if (lock.withheld) { sound(0x2F2CAED4); std::cout << "PARK_EDITOR locked item " << item->name << ": withheld (sound 0x2F2CAED4, no popup)\n"; } // 82881D90
                else if (s.locked_popup) { m.fe_paused = true; s.locked_popup(lock.dlc ? 0xC1 : 0xC0); } // 82881E68: DLC offer, else progression (E+52 = 1, 825CAF18)
            }
            break;
        case 5: // X: RefreshSize 825D1948, only when the selected item has a size class
            if (const auto* it = m.current_item(); it && !m.selecting_sub && ParkEditModel::size_of(it->name) == 0)
                std::cout << "PARK_EDITOR catalogue size unchanged: " << it->name << " has no size class\n";
            if (const auto* it = m.current_item(); it && !m.selecting_sub && ParkEditModel::size_of(it->name) != 0) {
                m.info_pending = true; // E+700
                if (m.size_filter >= 1 && m.size_filter <= 3) m.size_filter = m.size_filter % 3 + 1;
                m.refilter();
                std::size_t shown = 0;
                for (const auto& sp : m.supers) for (const auto& sb : sp.subs) shown += sb.items.size();
                std::cout << "PARK_EDITOR catalogue size " << m.size_filter << ": " << shown << " items\n";
                m.refresh_item(); // 825D1948 and 825CCA18 both end in 825D1480
                sound(0x19562DCD);
                send(24);
            }
            break;
        case 7: case 10: // 825D11C0 / 825D1108; from the items list E+719 = 1 and the preview dropped (8288D330)
            if (supers > 1) {
                m.info_pending = true;
                m.super_index = wrap(m.super_index + (key == 7 ? 1 : -1), supers);
                m.sub_index = m.item_index = 0;
                if (!m.selecting_sub) { if (s.cancel) s.cancel(); m.preview_asset.clear(); m.preview_pending = false; }
                m.selecting_sub = true;
                send(key == 7 ? 4 : 5);
            }
            break;
        case 12: // 825D1280 (sub) / 825D13A8 (item -> 825D1480)
            m.info_pending = true;
            if (m.selecting_sub) { m.sub_index = wrap(m.sub_index - 1, subs); m.item_index = 0; send(7); }
            else { m.item_index = wrap(m.item_index - 1, items); m.refresh_item(); sound(0x19562DCD); send(9); }
            break;
        case 13: // 825D1310 (sub) / 825D1410 (item -> 825D1480)
            m.info_pending = true;
            if (m.selecting_sub) { m.sub_index = wrap(m.sub_index + 1, subs); m.item_index = 0; send(6); }
            else if (items > 1) { m.item_index = wrap(m.item_index + 1, items); m.refresh_item(); sound(0x19562DCD); send(8); }
            break;
        }
        return false;
    case 3: // manipulate 825CA178 (+ 825CA030)
        switch (key) {
        case 9: if (call(s.holding)) { sound(0x1DAA5144); m.duplicate = true; send(22); } else m.duplicate = false; break;
        case 53: m.duplicate = false; send(22); break;
        case 10: sound(0x9AFAF6AB); m.fine_tune = true; send(23); break;
        case 54: m.fine_tune = false; send(23); break;
        case 6: // RB: lock axis (stepped move); its hint also comes while a lesson blocks the move
            if (m.hint == 0) { m.hint = 1; sound(0x9AFAF6AB); send(25); }
            if (m.control == 2 && !(m.filtered(6) && m.filtered(7))) { sound(0x37220C22); send(13); if (s.set_mode) s.set_mode(3); m.control = 1; }
            break;
        case 7: // RT: rotate
            if (m.hint == 0) { m.hint = 2; send(26); }
            if (m.control == 2 && !m.filtered(5)) { sound(0xD170DA55); send(14); if (s.set_mode) s.set_mode(2); m.control = 0; }
            break;
        case 50: if (m.hint == 1) { m.hint = 0; send(2); } if (m.control == 1) { send(2); if (s.set_mode) s.set_mode(1); m.control = 2; } break;
        case 51: if (m.hint == 2) { m.hint = 0; send(2); } if (m.control == 0) { send(2); if (s.set_mode) s.set_mode(1); m.control = 2; } break;
        case 3:
            if (m.lockout_ms > 0.f) break;
            sound(0x9886E6FF);
            if (s.cancel) s.cancel();
            if (m.picked_from_park) { m.picked_from_park = false; if (s.restore_snapshot) s.restore_snapshot(); }
            m.set_fe_mode(1); send(19);
            break;
        case 4: if (call(s.delete_held)) { m.dirty = true; sound(0xB388FC9B); m.set_fe_mode(1); send(18); } break;
        case 5: // put it away, back to the catalogue: one held record first sets the catalogue to it (82881C00), then 8288D398
            if (m.hint == 0 && call(s.holding)) {
                if (s.held_name)
                    if (const auto name = s.held_name(); !name.empty()) {
                        const bool found = m.find_in_catalogue(name);
                        std::cout << "PARK_EDITOR catalogue follows " << name << ": size " << m.size_filter << ", style " << m.style_index
                                  << (found ? ", found at " + std::to_string(m.super_index) + "/" + std::to_string(m.sub_index) + "/" + std::to_string(m.item_index) : std::string(", not listed")) << '\n';
                    }
                if (call(s.delete_held)) m.set_fe_mode(2);
            }
            break;
        case 2:
            if (call(s.place)) {
                sound(0x409E5DDA); m.dirty = true;
                if (m.lb_held && !m.filtered(9) && call(s.clone_hover)) {} // place and clone: stay holding the clones (PROVISIONAL list)
                else m.set_fe_mode(1);
                send(19);
            } else { sound(0x9A81F2E6); send(19); }
            break;
        case 11: // P1+661 = 1, 82888DA8 when an item is held, sound 0x773962FD
            m.dirty = true;
            if (call(s.holding) && s.reset_held) s.reset_held();
            sound(0x773962FD);
            break;
        case 1: if (s.open_quick_menu) s.open_quick_menu(); break;
        }
        return false;
    case 4: // group select 825C9818
        switch (key) {
        case 3: if (m.lockout_ms <= 0.f) { sound(0x9886E6FF); m.set_fe_mode(1); } break;
        case 4: sound(0xC23E714F); m.group_hold = 2; break;
        case 2: sound(0xEA167A71); m.group_hold = 1; break;
        case 46: case 48: m.group_hold = 0; break;
        case 5: // an empty group: nothing
            if (!call(s.has_selection)) break;
            if (m.lb_held && !m.filtered(18)) { if (call(s.clone_hover)) { m.dirty = true; m.set_fe_mode(3); } else if (s.object_limit_popup) s.object_limit_popup(); }
            else { if (s.snapshot) s.snapshot(); if (call(s.group_pick_up)) { sound(0xBF67C43D); m.picked_from_park = true; m.set_fe_mode(3); } }
            break;
        case 1: if (s.open_quick_menu) s.open_quick_menu(); break;
        }
        return false;
    }
    return false;
}

// ---- FE state 55: the open-world spawner (vtable 0x82301A58), research/park_editor/entry_exit.md 5.5 / 5.6 (RECOVERED) ----
void ParkEditModel::set_spawner_mode(int next) { // SetMode 825C7480: S+60 is written before the entry actions; the same mode does nothing
    if (next == fe_mode || !sim) return;
    const int old = fe_mode;
    fe_mode = next;
    const auto send = [&](int s) { if (send_state) send_state(s); };
    const auto g_mode = [&](int g) { if (sim->set_mode) sim->set_mode(g); };
    const auto tuning = [&](int k) { if (sim->set_tuning) sim->set_tuning(k); };
    const auto validity = [&](bool colouring, bool check_always) { if (sim->set_validity) sim->set_validity(colouring, check_always); };
    switch (old) { // leaving
    case 1: validity(true, false); tuning(0); break;                                                // 8288DBC8(1, 0), default tuning
    case 2: // + 8288DB00(0), G+5965 = 0 (stb at 0x825C7530), 825D10A8
        validity(true, false); if (sim->set_preview) sim->set_preview(false); if (sim->set_catalogue_budget) sim->set_catalogue_budget(false); leave_catalogue(); break;
    case 3: hint = 0; validity(true, false); tuning(0); control = 2; break;                         // S+76 = 0, S+68 = 2
    }
    switch (next) {
    case 0: g_mode(0); break;
    case 1: send(0); g_mode(1); validity(false, false); tuning(0); break;                            // FreeCam
    case 2: // Catalog: 825D0EF8 (recount), cat+16 = 0; S+89 set -> the preview dropped (8288D330), else 825D1480 (the items)
        preview_kept = false;
        if (selecting_sub) { if (sim->cancel) sim->cancel(); preview_asset.clear(); preview_pending = false; }
        else refresh_item();
        if (sim->sound) sim->sound(snd(0x06D5C284));
        g_mode(0); validity(false, false); if (sim->set_preview) sim->set_preview(true);
        if (sim->set_catalogue_budget) sim->set_catalogue_budget(true); // G+5965 = 1 (stb at 0x825C76AC)
        send(1);
        break;
    case 3: send(2); validity(false, true); g_mode(1); tuning(2); break;                             // Manipulate, manipulate tuning
    }
}
// ReceiveInput 825C61F8 -> 825C70E0 (free cam) / 825C6C68 (catalogue) / 825C66D8 (manipulate). Returns true to close the screen.
static bool spawner_tu3_input(ParkEditModel& m, int key, const std::function<void(int)>& send) {
    auto& s = *m.sim;
    const auto sound = [&](std::uint32_t h) { if (s.sound) s.sound(snd(h)); };
    const auto call = [](const std::function<bool()>& f) { return f && f(); };
    const int supers = static_cast<int>(m.supers.size());
    const int subs = supers ? static_cast<int>(m.supers[static_cast<std::size_t>(m.super_index)].subs.size()) : 0;
    const int items = subs ? static_cast<int>(m.supers[static_cast<std::size_t>(m.super_index)].subs[static_cast<std::size_t>(m.sub_index)].items.size()) : 0;
    const auto wrap = [](int v, int n) { return n > 0 ? ((v % n) + n) % n : 0; };
    const auto popup = [&] { sound(0x9A81F2E6); if (s.object_limit_popup) s.object_limit_popup(); }; // 825C6458
    switch (m.fe_mode) {
    case 1: // 825C70E0
        switch (key) {
        case 9: if (call(s.has_hover)) { sound(0x1DAA5144); m.duplicate = true; send(22); } break;   // S+88 (RefreshDuplicate)
        case 53: m.duplicate = false; send(22); break;
        case 0: m.set_spawner_mode(0); if (s.leave) s.leave(true); return true;                       // 82D0AFA0(56): the pause menu (HOST: 55 closes)
        case 3: sound(0x90D2BCB8); m.set_spawner_mode(0); if (s.leave) s.leave(false); break;         // LoadScreen(6, 825C5B50 PopState)
        case 5: m.set_spawner_mode(2); break;
        case 2:
            if (m.lb_held) { // S+72: a copy of the hovered prop (825C9780(.., 1, 0) -> 8288EF58 -> 8288D1F0(G, L, 1))
                if (!call(s.has_hover)) break;
                if (call(s.clone_hover)) m.set_spawner_mode(3);
                else popup();
            } else if (call(s.pick_up)) { sound(0xBF67C43D); m.set_spawner_mode(3); }              // 8288D418
            break;
        case 4: if (call(s.has_hover)) { if (call(s.delete_hover)) { send(19); sound(0xB388FC9B); } send(18); } break; // 8288D798
        case 1: if (m.hint == 0 && !m.duplicate && s.reset_all_popup) s.reset_all_popup(); break;   // 825C6548 Reset All Objects
        }
        return false;
    case 2: // 825C6C68 (E's catalogue rules with S+89; no X size cycling, no Back)
        switch (key) {
        case 3:
            sound(0x9886E6FF);
            if (m.selecting_sub) m.set_spawner_mode(1);
            else { // 8288D330, cat+96 = (1, 0), cat+104 = cat+108 = 0, S+89 = 1, GotoSubCategories
                if (s.cancel) s.cancel();
                m.preview_asset.clear(); m.preview_pending = false;
                m.selecting_sub = true; send(28);
            }
            break;
        case 2:
            if (m.selecting_sub) { if (items) { sound(0xEA167A71); m.selecting_sub = false; m.item_index = 0; m.refresh_item(); send(29); } }
            else if (const auto* item = m.current_item(); item && !m.preview_pending) { // cat+108 == 0
                const auto lock = m.unlock_state(*item);
                if (lock.unlocked) { // 8288EE08 (CanPlace of cat+100), then the preview is the held item (cat+16 = 1)
                    if (s.preview_budget && !s.preview_budget(item->asset)) { popup(); break; } // 825C6458
                    m.preview_kept = true; sound(0xAAC64840); m.set_spawner_mode(3);
                    std::cout << "WORLD_SPAWNER catalogue A: " << item->name << " held from the preview\n";
                } else if (lock.dlc) { if (s.locked_popup) { m.fe_paused = true; s.locked_popup(0xC1); } }   // 82881E68 first in state 55 (S+52 = 1, 825C6DD0 / 825C6E1C; callback 825C6278 "od_dlc")
                else if (s.locked_popup) { m.fe_paused = true; s.locked_popup(lock.drpepper ? 0xC2 : 0xC0); } // 82881F40, else 0xC0 (825C6378 "CCF0003" / "od_prg")
            }
            break;
        case 7: case 10: // next / previous super category (cat+20 > 1): 825D11C0 / 825D1108, into the sub-category list
            if (supers > 1) {
                sound(0xA7189991);
                m.super_index = wrap(m.super_index + (key == 7 ? 1 : -1), supers);
                m.sub_index = m.item_index = 0;
                if (!m.selecting_sub) { if (s.cancel) s.cancel(); m.preview_asset.clear(); m.preview_pending = false; m.selecting_sub = true; }
                send(key == 7 ? 4 : 5);
            }
            break;
        case 12:
            if (m.selecting_sub) { m.sub_index = wrap(m.sub_index - 1, subs); m.item_index = 0; send(7); }
            else { m.item_index = wrap(m.item_index - 1, items); m.refresh_item(); sound(0x19562DCD); send(9); }
            break;
        case 13:
            if (m.selecting_sub) { m.sub_index = wrap(m.sub_index + 1, subs); m.item_index = 0; send(6); }
            else if (items > 1) { m.item_index = wrap(m.item_index + 1, items); m.refresh_item(); sound(0x19562DCD); send(8); }
            break;
        }
        return false;
    case 3: // 825C66D8 (no RB lock axis, no snap, no fine tune)
        switch (key) {
        case 9: if (call(s.has_hover)) { sound(0x1DAA5144); m.duplicate = true; send(22); } break;
        case 53: m.duplicate = false; send(22); break;
        case 7:
            if (m.hint == 0) { m.hint = 2; send(26); }                                                  // ShowRotate
            if (m.control == 2) { sound(0xD170DA55); send(14); if (s.set_mode) s.set_mode(2); m.control = 0; } // RotateObject
            break;
        case 51:
            if (m.hint == 2) { m.hint = 0; send(2); }
            if (m.control == 0) { send(2); if (s.set_mode) s.set_mode(1); m.control = 2; }
            break;
        case 3: sound(0xB388FC9B); if (s.cancel) s.cancel(); m.set_spawner_mode(1); send(19); break; // 8288D330
        case 4: if (call(s.delete_held)) { sound(0xB388FC9B); m.set_spawner_mode(1); send(18); } break; // 8288D398
        case 5: if (m.control == 2 && call(s.delete_held)) m.set_spawner_mode(2); break;               // put it away, the catalogue
        case 2: // place: 8288EF58(H) then 8288D280; LB held (S+72): the copies (825C9780(.., 1, 0)) are held again
            if (!call(s.held_within_budget)) { popup(); break; }
            if (call(s.place)) {
                sound(0x409E5DDA);
                if (!(m.lb_held && call(s.clone_hover))) m.set_spawner_mode(1);
            } else sound(0x9A81F2E6);
            send(19);
            break;
        case 11: sound(0x773962FD); if (call(s.holding) && s.reset_held) s.reset_held(); break;       // 82888DA8 when held
        case 1: if (m.hint == 0 && s.reset_all_popup) s.reset_all_popup(); break;                     // 825C6548
        }
        return false;
    }
    return false;
}

bool ParkEditModel::tu3_key(int key, const std::function<void(int)>& send) {
    if (!sim) return false;
    const std::function<void(int)> out = send ? send : [](int) {};
    return world_spawner ? spawner_tu3_input(*this, key, out) : dropper_tu3_input(*this, key, out);
}

bool ObjectDropperScreen::on_input(FeInput in) {
    using Mode = ParkEditModel::Mode;
    auto& m = model_;
    if (m.sim && (m.fe_paused || !m.input_on)) { // 825EC0E8: no ReceiveInput / SetScreenInput while +52; 825C8D38 / 825C61F8: none without E+708 / S+90
        std::cout << (m.world_spawner ? "WORLD_SPAWNER" : "PARK_EDITOR") << " key " << static_cast<int>(in) << " dropped: "
                  << (m.fe_paused ? (m.world_spawner ? "S+52 = 1 (825EC0E8 skips the state and its movie)" : "E+52 = 1 (825EC0E8 skips the state and its movie)")
                                  : (m.world_spawner ? "S+90 = 0 (ReceiveInput 825C61F8)" : "E+708 = 0 (ReceiveInput 825C8D38)"))
                  << '\n';
        return false;
    }
    if (m.sim && m.trace_keys) { // the controls tests: the key, then the FE fields and the states it sent
        std::vector<int> sent;
        const bool r = m.world_spawner ? spawner_tu3_input(m, static_cast<int>(in), [this, &sent](int s) { sent.push_back(s); queue_state(s); })
                                       : dropper_tu3_input(m, static_cast<int>(in), [this, &sent](int s) { sent.push_back(s); queue_state(s); });
        std::cout << (m.world_spawner ? "WORLD_SPAWNER" : "PARK_EDITOR") << " key " << static_cast<int>(in) << ": mode " << m.fe_mode << ", control " << m.control
                  << ", hint " << m.hint << ", duplicate " << m.duplicate << ", fine tune " << m.fine_tune << ", LB " << m.lb_held << ", states";
        for (const int s : sent) std::cout << ' ' << s;
        std::cout << '\n';
        return r;
    }
    if (m.sim && m.world_spawner) return spawner_tu3_input(m, static_cast<int>(in), [this](int s) { queue_state(s); }); // FE state 55
    if (m.sim && !m.world_spawner) return dropper_tu3_input(m, static_cast<int>(in), [this](int s) { queue_state(s); });
    const int supers = static_cast<int>(m.supers.size());
    const int subs = supers ? static_cast<int>(m.supers[static_cast<std::size_t>(m.super_index)].subs.size()) : 0;
    const int items = subs ? static_cast<int>(m.supers[static_cast<std::size_t>(m.super_index)].subs[static_cast<std::size_t>(m.sub_index)].items.size()) : 0;
    const auto wrap = [](int v, int n) { return n > 0 ? ((v % n) + n) % n : 0; };
    switch (m.mode) {
    case Mode::free_cam: // the HUD's hints: X / A new object (the catalogue), Y deletes the object nearest the cursor, B leaves
        if (in == FeInput::back) return true;
        if (in == FeInput::select && m.pick_available) { m.pick_request = true; m.mode = Mode::manipulate; queue_state(dropper_manipulate); return false; }
        if (in == FeInput::select || in == FeInput::option) { m.mode = Mode::catalog; m.selecting_sub = true; queue_state(dropper_catalog); }
        if (in == FeInput::legend) m.delete_request = true;
        return false;
    case Mode::catalog:
        if (in == FeInput::tab_next || in == FeInput::tab_previous) { // LB / RB: the super category tabs
            m.super_index = wrap(m.super_index + (in == FeInput::tab_next ? 1 : -1), supers);
            m.sub_index = m.item_index = 0;
            m.selecting_sub = true;
            queue_state(in == FeInput::tab_next ? dropper_next_category : dropper_previous_category);
        } else if (in == FeInput::up || in == FeInput::down) {
            const int step = in == FeInput::down ? 1 : -1;
            if (m.selecting_sub) { m.sub_index = wrap(m.sub_index + step, subs); m.item_index = 0; queue_state(step > 0 ? dropper_next_sub : dropper_previous_sub); }
            else { m.item_index = wrap(m.item_index + step, items); queue_state(step > 0 ? dropper_next_item : dropper_previous_item); }
        } else if (in == FeInput::select) {
            if (m.selecting_sub) { if (items) { m.selecting_sub = false; m.item_index = 0; queue_state(dropper_goto_items); } }
            else if (const auto* item = m.current_item()) { m.held = item->asset; m.yaw = 0.f; m.distance = 4.f; m.mode = Mode::manipulate; queue_state(dropper_manipulate); }
        } else if (in == FeInput::back) {
            if (!m.selecting_sub) { m.selecting_sub = true; queue_state(dropper_goto_subs); }
            else { m.mode = Mode::free_cam; queue_state(dropper_free_cam); }
        }
        return false;
    case Mode::manipulate: // HOST: left / right turn 45 degrees, up / down move it 0.5 m, A places
        if (in == FeInput::left || in == FeInput::right) m.yaw += (in == FeInput::right ? -1.f : 1.f) * 0.785398163f;
        else if (in == FeInput::up || in == FeInput::down) m.distance = std::clamp(m.distance + (in == FeInput::up ? 0.5f : -0.5f), 1.f, 20.f);
        else if (in == FeInput::select) { m.place_request = true; m.mode = Mode::free_cam; queue_state(dropper_free_cam); }
        else if (in == FeInput::back || in == FeInput::option) { m.held.clear(); m.mode = Mode::catalog; queue_state(dropper_catalog); } // B / X: another object
        else if (in == FeInput::legend) { m.held.clear(); m.mode = Mode::free_cam; queue_state(dropper_free_cam); }             // Y: drop it
        return false;
    }
    return false;
}
std::optional<AptValue> ObjectDropperScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object != "SkatePark") return std::nullopt;
    auto& m = model_;
    const auto* super = m.super_index >= 0 && static_cast<std::size_t>(m.super_index) < m.supers.size() ? &m.supers[static_cast<std::size_t>(m.super_index)] : nullptr;
    const auto* sub = super && m.sub_index >= 0 && static_cast<std::size_t>(m.sub_index) < super->subs.size() ? &super->subs[static_cast<std::size_t>(m.sub_index)] : nullptr;
    const auto* item = m.current_item();
    const auto category_id = [](const std::string& label) { return "ID_SKATEPARK_CATEGORY_" + upper(label); };
    // The item's string key (RECOVERED, GetItems 825B4E70 / GetCurrentItemName 825B5520): 825CCB38(E) (the CURRENT item is terrain,
    // as IsCurrentItemTerrain) picks 82881750 for every row, else 82881860. Both: an empty name -> "ID_STRING_MISSING"; the model name's
    // first '_' not at index 2 -> "#" + name (a literal); else "ID_SKATEPARK_OBJECT_" + upper(token): terrain 82881750 = the text from
    // index 3 to the next '_' (find 82891C88 from 3; to the end without one), DMO 82881860 = the text after the LAST '_' (find_last_of
    // 82891D30). E.g. ab_DMO_GLBL_ConstructionBarrier -> ID_SKATEPARK_OBJECT_CONSTRUCTIONBARRIER. The movie localises the key.
    const bool terrain_rows = !m.world_spawner && super && super->name != "dmo1"; // 825CCB38, as IsCurrentItemTerrain below
    const auto item_name = [&](const std::string& name) -> std::string {
        if (name.empty()) return "ID_STRING_MISSING";
        if (name.find('_') != 2) return "#" + name;
        std::string token;
        if (terrain_rows) { const auto end = name.find('_', 3); token = name.substr(3, end == std::string::npos ? std::string::npos : end - 3); }
        else token = name.substr(name.find_last_of('_') + 1);
        return upper("ID_SKATEPARK_OBJECT_" + token);
    };
    if (method == "IsWorldSpawner" || method == "IsSpawnerPresent" || method == "IsFengShuiShowingWarning" || method == "IsDuplicateModeAllowed" ||
        method == "IsDuplicateModeEnabled" || method == "IsFineTuneModeEnabled" || method == "IsItemSelected" || method == "IsAnyItemHighlightedSelected" ||
        method == "GetCurrentSnapState" || method == "GetCurrentCollisionState" || method == "GetCurrentInvertXAxisState" || method == "GetCurrentInvertYAxisState" ||
        method == "IsCollisionUnlocked" || method == "AreWeInSkatePark")
    {
        if (method == "IsWorldSpawner") return AptValue::of(m.world_spawner);
        if (method == "AreWeInSkatePark") return AptValue::of(!m.world_spawner);
        if (m.sim) { // 825B3CE0 handlers over E / G (park-editor-fe.md section 3); IsStateInStack(55) = world_spawner (entry_exit.md 5.6)
            const auto call = [](const std::function<bool()>& f) { return f && f(); };
            if (method == "IsDuplicateModeEnabled") return AptValue::of(m.duplicate);              // E+716 / S+88
            if (method == "IsFineTuneModeEnabled") return AptValue::of(!m.world_spawner && m.fine_tune); // E+717; false in state 55
            if (method == "IsItemSelected") return AptValue::of(call(m.sim->holding));             // G.held
            if (method == "IsAnyItemHighlightedSelected") return AptValue::of(call(m.sim->holding) || call(m.sim->has_hover));
            if (method == "IsDuplicateModeAllowed") return AptValue::of(m.world_spawner || call(m.sim->holding) || call(m.sim->has_hover) || call(m.sim->has_selection)); // true in 55
            if (method == "GetCurrentSnapState") return AptValue::of((m.options & 0x80) != 0);     // G+6060 bit 7
            if (method == "GetCurrentCollisionState") return AptValue::of((m.options & 0x40) != 0); // bit 6
            if (method == "GetCurrentInvertXAxisState") return AptValue::of((m.options & 0x20) != 0);
            if (method == "GetCurrentInvertYAxisState") return AptValue::of((m.options & 0x10) != 0);
            if (method == "IsCollisionUnlocked") return AptValue::of(true);                         // 825B6290: always true
            if (method == "IsSpawnerPresent") return AptValue::of(call(m.sim->spawner_selected));
            if (method == "IsFengShuiShowingWarning") return AptValue::of(m.feng_shui_warning);              // G+0x174C
        }
        return AptValue::of(method == "GetCurrentCollisionState" || method == "IsCollisionUnlocked");
    }
    // ==== career story ==== a challenge's HideObjectDropperUI (54, E+552 = 0) / HideObjectDropperCursor (69)
    if (method == "IsUIEnabled") return AptValue::of(m.ui_enabled);
    if (method == "IsCursorVisible" && !m.cursor_shown) return AptValue::of(false);
    if (method == "IsCursorVisible" && m.sim && m.sim->cursor_visible) return AptValue::of(m.sim->cursor_visible()); // G mailbox +112 (53 / 55)
    if (method == "IsCursorVisible" || method == "IsObjectDropperEnabled") return AptValue::of(true);
    if (method == "GetSuperCategories" || method == "GetTopLevelIconTabs") {
        std::vector<AptValue> out;
        for (const auto& s : m.supers) out.push_back(AptValue::of(method == "GetTopLevelIconTabs" ? s.icon : category_id(s.label)));
        return array(std::move(out));
    }
    if (method == "GetCurrentSuperCategoryIndex") return AptValue::of(m.super_index);
    // 825CCAB0: the unlocked items of a sub-category (82882060 per item)
    const auto unlocked_in = [&](const ParkEditModel::Sub& s) {
        int n = 0;
        for (const auto& it : s.items) n += m.unlock_state(it).unlocked ? 1 : 0;
        return n;
    };
    if (method == "GetSubCategories" || method == "GetBottomLevelIconTabs") {
        // GetBottomLevelIconTabs 825B59C8 (RECOVERED): "new" when any item of the sub-category is newly unlocked (82882140), else its
        // icon (82881A98) when any item is unlocked (82882060), else "locked"
        const auto newly_in = [&](const ParkEditModel::Sub& s) {
            for (const auto& it : s.items) if (m.unlock_state(it).newly) return true;
            return false;
        };
        // GetSubCategories 825B4988 (RECOVERED): Snprintf("%s (%d)", Localizer FormatString(upper("ID_SKATEPARK_CATEGORY_" + name)),
        // the sub-category's unlocked item count 825CCAB0): already localised text, e.g. "Premade (14)".
        const auto sub_text = [&](const ParkEditModel::Sub& s) {
            const auto key = category_id(s.label);
            return (localize ? utf8(localize(key)) : key) + " (" + std::to_string(unlocked_in(s)) + ")";
        };
        std::vector<AptValue> out;
        if (super) for (const auto& s : super->subs)
            out.push_back(AptValue::of(method == "GetBottomLevelIconTabs" ? (newly_in(s) ? std::string("new") : unlocked_in(s) ? s.icon : std::string("locked"))
                                                                          : sub_text(s)));
        return array(std::move(out));
    }
    if (method == "GetNumSubCategories") return AptValue::of(super ? static_cast<int>(super->subs.size()) : 0);
    if (method == "GetCurrentSubCategoryIndex") return AptValue::of(m.sub_index);
    if (method == "GetSubCategoryName") {
        const auto i = static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)));
        return AptValue::of(super && i < super->subs.size() ? category_id(super->subs[i].label) : std::string("#"));
    }
    if (method == "GetSubCategoryDescription") { // 825B4D10: upper("ID_SKATEPARK_CATEGORY_" + name + "_DESCRIPTION")
        const auto i = static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)));
        return AptValue::of(super && i < super->subs.size() ? upper("ID_SKATEPARK_CATEGORY_" + super->subs[i].label + "_DESCRIPTION") : std::string("#"));
    }
    if (method == "GetTotalItemsUnlockedForSubCategory") {
        const auto i = static_cast<std::size_t>(std::max(0.0, arg_number(args, 0)));
        return AptValue::of(super && i < super->subs.size() ? unlocked_in(super->subs[i]) : 0); // 825B4E20 -> 825CCAB0
    }
    if (method == "IsSelectingSubCategory") return AptValue::of(m.selecting_sub);
    if (method == "GetItems" || method == "GetItemsUnlocked" || method == "GetItemsNewlyUnlocked") {
        // GetItemsUnlocked 825B5180: 82882060 per item (the profile's / the DLC packs' unlocks, Sim::unlock_state; open without it);
        // GetItemsNewlyUnlocked 825B5320 (RECOVERED): 82882140 per item = a cap.Unlock tag whose unlock record (category 7) has mIsNew
        // set (UnlockablesBackEndCore 82503B60; the byte SKATER.P stores per record); cleared by 82511688 when a park world unloads
        std::vector<AptValue> out;
        if (sub) for (const auto& i : sub->items) {
            if (method == "GetItems") out.push_back(AptValue::of(item_name(i.name)));
            else if (method == "GetItemsUnlocked") out.push_back(AptValue::of(m.unlock_state(i).unlocked));
            else out.push_back(AptValue::of(m.unlock_state(i).newly));
        }
        return array(std::move(out));
    }
    if (method == "GetCurrentItemIndex") return AptValue::of(m.item_index);
    if (method == "GetCurrentItemName") return AptValue::of(item ? item_name(item->name) : std::string("#"));
    if (method == "GetUnlockString") return AptValue::of(item && !item->unlock.empty() ? upper("ID_" + item->unlock) : std::string("ID_STRING_MISSING")); // 825B5FA8
    if (method == "GetCurrentItemSizeInfo") { // 825B64E0: format(localise("ID_SKATEPARK_ITEM_SIZE"), held extents x, y, z (0 when nothing held))
        std::array<float, 3> e{};
        if (m.sim && m.sim->held_size) e = m.sim->held_size();
        std::u16string text = localize ? localize("ID_SKATEPARK_ITEM_SIZE") : std::u16string();
        std::string out;
        for (const char16_t c : text) out += static_cast<char>(c < 0x80 ? c : '?');
        for (std::size_t k = 0; k < 3; ++k) { // {k:distance.1}: metres as feet with one decimal (the port's distance format, mission_host.hpp)
            const std::string token = "{" + std::to_string(k) + ":distance.1}";
            char value[32];
            std::snprintf(value, sizeof value, "%.1f ft", static_cast<double>(e[k]) * 3.0);
            if (const auto at = out.find(token); at != std::string::npos) out.replace(at, token.size(), value);
        }
        static std::string last;
        if (out != last) { last = out; std::cout << "PARK_EDITOR size info '" << out << "' (" << text.size() << " chars localized; not drawn: no '#', see below)\n"; }
        // What the player sees (RECOVERED): 825B64E0 returns CreateString(FormatString(..)) with NO leading '#'. The movie's
        // RefreshInfo (objectdropper.apt SetState) puts it in mScaleText.scaleText.text and shows the clip, and the text field
        // renderer 82CA14D0 draws a string that does not start with '#' as the localizer id it hashes to (33 h + c from -1 ->
        // GetPackedString 8290C1C0): "Width:18.0 ft ..." is no id, so it gets LocalizerManager::mDefaultStringFormat, " ". The
        // retail game therefore never shows the size line (its native forgot the '#'). The port returns TU3's string as it is:
        // this screen's text fields follow TU3's rule (strict_field_text, AptInstance::set_field_text), which draws the blank.
        return AptValue::of(out);
    }
    // GetSize 825B60C8 / 8287EBA8: the model name's third token when the first '_' is at index 2: sm/sml 1, md/med 2, lg/lrg 3, else 0
    const auto token3 = [&]() -> std::string {
        if (!item || item->name.size() < 4 || item->name[2] != '_') return {};
        std::vector<std::string> parts; std::string cur;
        for (const char c : item->name) { if (c == '_') { parts.push_back(cur); cur.clear(); } else cur += static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
        parts.push_back(cur);
        return parts.size() > 2 ? parts[2] : std::string();
    };
    if (method == "GetSize") { (void)token3; return AptValue::of(item ? ParkEditModel::size_of(item->name) : 0); }
    if (method == "GetStyle") { // 825B6170: the style of the model name's suffix (industrial / uni / downtown; INFERRED: by name, TU3 compares an FNV hash)
        std::string n = item ? item->name : std::string();
        for (auto& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return AptValue::of(n.ends_with("_industrial") ? "industrial" : n.ends_with("_university") || n.ends_with("_uni") ? "uni" : n.ends_with("_downtown") ? "downtown" : "invalid");
    }
    if (method == "GetColour") { // 825B62B8: the selected piece's palette colour as 0..255 ints
        std::array<float, 3> c{1.f, 1.f, 1.f};
        if (m.sim && m.sim->selection_tint) if (const auto t = m.sim->selection_tint()) c = *t;
        return array({AptValue::of(static_cast<int>(c[0] * 255.f)), AptValue::of(static_cast<int>(c[1] * 255.f)), AptValue::of(static_cast<int>(c[2] * 255.f))});
    }
    if (method == "IsCurrentItemTerrain") return AptValue::of(!m.world_spawner && super && super->name != "dmo1");
    if (method == "GetCurrentCursorSpeed") return AptValue::of(std::clamp(static_cast<int>((m.cursor_speed - 0.4999f) * 10.f), 0, 10)); // 825B5730
    if (method == "ItemSelectionReady") return AptValue{};
    if (method.starts_with("QuickMenu_")) return AptValue::of(false);
    return std::nullopt;
}

// ================================================================ skate.Park editor quick menu (state 54)
ObjectQuickMenuScreen::ObjectQuickMenuScreen(std::shared_ptr<const AptMovieContext> movie, ParkEditModel& model)
    : RetailScreen(std::move(movie), "ObjectQuickMenu", {"SkatePark", "Game"}), model_(model) {}
AptValue ObjectQuickMenuScreen::global(std::string_view name) {
    static constexpr std::array<std::string_view, 26> kModes{"EnableColor", "EnableBranding", "EnableStyle", "EnableOptions", "EnableCopy", "EnablePaste",
        "EnableUndo", "EnableRedo", "ActivateOptionsMenu", "ActivateQuickMenu", "ActivateColorMenu", "ActivateStyleMenu", "ActivateBrandingMenu",
        "RefreshSnap", "RefreshCollision", "RefreshInvertYAxis", "RefreshInvertXAxis", "RefreshCursorSpeed", "EnableSnap", "EnableCollision",
        "EnableInvertYAxis", "EnableInvertXAxis", "EnableCursor", "RefreshCursor", "RefreshColourMenuButtonCallouts", "RefreshPropertiesMenuButtonCallouts"};
    constexpr std::string_view prefix = "FEObjectQuickMenuScreenMode_";
    if (name.starts_with(prefix))
        for (std::size_t i = 0; i < kModes.size(); ++i) if (name.substr(prefix.size()) == kModes[i]) return AptValue::of(static_cast<int>(i));
    return RetailScreen::global(name);
}
bool ObjectQuickMenuScreen::row_enabled(int i) const { // 825D02C0
    static constexpr std::array<int, 8> kFilter{21, 29, 28, 22, 23, 24, 25, 26}; // the challenge's input filter (E+536): QuickMenu_Color, _Branding, _Style, _Options, ...
    if (!model_.sim || (i >= 0 && i < 8 && model_.filtered(kFilter[static_cast<std::size_t>(i)]))) return false;
    const auto& s = *model_.sim;
    const auto call = [](const std::function<bool()>& f) { return f && f(); };
    switch (i) {
    case 0: return model_.resume_mode != 2 || (s.selection_tint && s.selection_tint().has_value()); // from the catalogue: a tintable piece (825D0D18)
    case 1: return true;
    case 2: return model_.resume_mode == 2 ? call(s.style_allowed) : !model_.visual_types.empty(); // G+0x17A0 ? 825D0BA8 : mask clear
    case 3: return true;
    case 4: return !call(s.holding) && call(s.has_selection);
    case 5: return !call(s.holding) && call(s.has_clipboard);
    case 6: return !call(s.holding) && call(s.can_undo);
    case 7: return !call(s.holding) && call(s.can_redo);
    default: return true;
    }
}
void ObjectQuickMenuScreen::send_row() { queue_state(row_); }                    // EnableX = the row index
void ObjectQuickMenuScreen::send_option() { static constexpr int k[5]{18, 20, 21, 22, 19}; queue_state(k[std::clamp(option_, 0, 4)]); }
void ObjectQuickMenuScreen::on_open() { // OnEnter 825CDF30: the editor goes to mode 6, the main menu, row 0
    sub_ = 0; row_ = 0; option_ = 0;
    model_.set_fe_mode(6);
    colour_ = 0;
    if (model_.sim && model_.sim->selection_tint)
        if (const auto t = model_.sim->selection_tint())
            for (std::size_t i = 0; i < model_.sim->palette.size(); ++i) {
                const auto& c = model_.sim->palette[i];
                if (std::fabs(c[0] - (*t)[0]) < 0.002f && std::fabs(c[1] - (*t)[1]) < 0.002f && std::fabs(c[2] - (*t)[2]) < 0.002f) { colour_ = static_cast<int>(i); break; }
            }
    while (row_ < 8 && !row_enabled(row_)) ++row_;
    if (row_ >= 8) row_ = 0; // 825CE380
    queue_state(9);  // ActivateQuickMenu
    send_row();
}
bool ObjectQuickMenuScreen::on_input(FeInput in) { // ReceiveInput 825CFEE8
    if (!model_.sim) return in == FeInput::back;
    auto& s = *model_.sim;
    const auto sound = [&](std::uint32_t h) { if (s.sound) s.sound(std::uint64_t(h) << 32); };
    const auto close = [&] { if (closed) closed(); return true; }; // PopState; the editor's SetMode(E+528)
    const int key = static_cast<int>(in);
    const int n = static_cast<int>(s.palette.size());
    switch (sub_) {
    case 0: // main 825CF360
        if (key == 12 || key == 13) {
            const int step = key == 12 ? -1 : 1;
            for (int tries = 0; tries < 8; ++tries) { row_ = ((row_ + step) % 8 + 8) % 8; if (row_enabled(row_)) break; }
            sound(key == 12 ? 0xFE21DBE9 : 0x64259AC2); send_row();
        } else if (key == 3 && !model_.filtered(27)) { sound(0x4CC8B818); return close(); }
        else if (key == 2 && row_enabled(row_)) {
            switch (row_) {
            case 0: sound(0xEA167A71); if (!(s.holding && s.holding()) && s.snapshot) s.snapshot();
                    sub_ = 2; colour_saved_ = colour_; if (s.keep_looks) s.keep_looks(); queue_state(10); queue_state(23); break;
            case 1: if (s.snapshot) s.snapshot(); sub_ = 3; picker_armed_ = false; brand_saved_ = brand_ = s.brand ? s.brand() : 0; queue_state(12); break;
            case 2: // the style menu: Q+136 = the selection's visual type (the catalogue's when opened from it), Q+140 = saved
                    sound(0xEA167A71);
                    if (!(s.holding && s.holding()) && s.snapshot && model_.resume_mode != 2) s.snapshot();
                    style_ = model_.resume_mode == 2 ? model_.style_index : std::max(0, s.selection_style ? s.selection_style() : 0);
                    style_saved_ = style_; if (s.keep_looks) s.keep_looks(); sub_ = 4; picker_armed_ = false; queue_state(11); break;
            case 3: sub_ = 1; queue_state(8); send_option(); break;
            case 4: if (s.copy) s.copy(); return close();
            case 5: if (s.paste && s.paste()) return close();
                    if (s.object_limit_popup) s.object_limit_popup(); return close();
            case 6: sound(0xEA167A71); if (s.cancel) s.cancel(); if (s.undo) s.undo(); return close();
            case 7: sound(0xEA167A71); if (s.cancel) s.cancel(); if (s.redo) s.redo(); return close();
            }
        }
        return false;
    case 1: { // options 825CE7E0: 0 snap, 1 invert Y, 2 invert X, 3 cursor speed, 4 collision
        if (key == 12 || key == 13) { option_ = ((option_ + (key == 12 ? -1 : 1)) % 5 + 5) % 5; sound(key == 12 ? 0xFE21DBE9 : 0x64259AC2); send_option(); }
        else if (key == 3) { sound(0x4CC8B818); sub_ = 0; queue_state(9); send_row(); }
        else if (key == 14 || key == 15) {
            sound(0xB4997B49);
            static constexpr std::uint8_t bit[5]{0x80, 0x10, 0x20, 0, 0x40};
            static constexpr int refresh[5]{13, 15, 16, 17, 14};
            if (option_ == 3) model_.cursor_speed = std::clamp(model_.cursor_speed + (key == 14 ? -0.1f : 0.1f), 0.5f, 1.5f);
            else model_.options ^= bit[option_];
            if (s.set_options) s.set_options(model_.options, model_.cursor_speed);
            queue_state(refresh[option_]);
        }
        return false;
    }
    case 2: { // colour 825CEAF8: an 8-wide grid of the palette, previewed live on the selection
        const auto preview = [&](bool all) {
            if (n && s.apply_tint) { const auto& c = s.palette[static_cast<std::size_t>(colour_)]; s.apply_tint({c[0], c[1], c[2]}, all); }
            queue_state(23);
        };
        if (model_.filtered(key == 2 ? 31 : key == 3 ? 32 : key == 5 ? 33 : 30)) return false; // ColorMenu_Apply, _Back, _ApplyAll, _Select
        if (key == 2) { sound(0xEA167A71); preview(false); sub_ = 0; queue_state(9); send_row(); }
        else if (key == 3) { // back: the colours before
            sound(0x4CC8B818); colour_ = colour_saved_;
            if (s.restore_looks) s.restore_looks();
            sub_ = 0; queue_state(9); send_row();
        } else if (key == 5) {
            sound(0x55E36C95);
            if ((s.holding && s.holding()) && !model_.picked_from_park && s.snapshot) s.snapshot(); // HOST: a fresh piece in hand took no Undo step (row 0), the whole park needs one
            preview(true); confirm_all();
        }
        else if (n && (key == 12 || key == 13) && n > 8) { colour_ = ((colour_ + (key == 12 ? -8 : 8)) % n + n) % n; sound(key == 12 ? 0xFE21DBE9 : 0x64259AC2); preview(false); }
        else if (n && (key == 14 || key == 15)) { colour_ = ((colour_ + (key == 14 ? -1 : 1)) % n + n) % n; sound(key == 14 ? 0xB4997B49 : 0x1C45EA28); preview(false); }
        return false;
    }
    case 3: // branding (inline in 825CFEE8, RECOVERED): rows 0 off, 1 local (2..6 need the online service). Only A and B are the
        // state's; ReceiveInput returns 0 for every other key, which then reaches the movie: its UpdateInput hands it to the
        // list's menu_picker (mbAllowMenuPickerInput), which moves the highlight and reports the row (menu_hilight below).
        if (key == 2) { sound(0xEA167A71); if (s.set_brand) s.set_brand(brand_); sub_ = 0; queue_state(9); send_row(); }
        else if (key == 3) { brand_ = brand_saved_; if (s.set_brand) s.set_brand(brand_); sound(0x4CC8B818); sub_ = 0; queue_state(9); send_row(); }
        else { picker_armed_ = true; update_input(key_of(in)); }
        return false;
    case 4: { // style (825CFEE8's default case, RECOVERED): only B and X are the state's. Every other key goes on to the movie
        // (ReceiveInput returns 0): the list is its menu_picker, which moves the highlight and reports it: a highlighted row
        // previews the style (menu_hilight 825D0288), A on a row applies it and returns to the main menu (menu_select
        // 825D0120). B restores the styles before; X applies Q+136 to every terrain piece of the park, from the catalogue too.
        if (key == 3) {
            sound(0x4CC8B818);
            if (model_.resume_mode != 2) { if (s.restore_looks) s.restore_looks(); }
            else if (style_ != style_saved_) apply_style(style_saved_);
            style_ = style_saved_;
            sub_ = 0; queue_state(9); send_row();
        } else if (key == 5) { // (never true from here: the host pops the screen on it without closed(), the "apply to all" softlock)
            if ((model_.resume_mode == 2 || ((s.holding && s.holding()) && !model_.picked_from_park)) && s.snapshot) s.snapshot(); // HOST: as Colour; from the catalogue the list took none
            if (s.apply_style) s.apply_style(style_, true);
            confirm_all();
        }
        else { picker_armed_ = true; update_input(key_of(in)); }
        return false;
    }
    default: sub_ = 0; return false;
    }
}
// 825D0B20 (RECOVERED): opened from the catalogue (G+0x17A0) the catalogue's visual type 825CCA18 (-> 825D1480, the previewed
// item is re-requested), else 825D0A98 on the selection.
void ObjectQuickMenuScreen::apply_style(int type) {
    if (!model_.sim) return;
    if (model_.resume_mode == 2) { model_.style_index = type; model_.refilter(); model_.refresh_item(); return; }
    if (model_.sim->apply_style) model_.sim->apply_style(type, false);
}
// X, "apply to all" (825CFEE8): the park shows the choice already and the question comes over the list. Yes keeps it (the main list again), No
// puts every piece back as the list opened (825CFE88); the choice stays previewed on the selection (HOST: menu_select skips a row that is applied).
void ObjectQuickMenuScreen::confirm_all() {
    if (!model_.sim->confirm_all) return;
    model_.sim->confirm_all(sub_ == 2, [this](bool yes) {
        if (!is_open() || !model_.sim) return;
        const auto& s = *model_.sim;
        if (yes) { // HOST: cancelling a piece held meanwhile no longer brings back the park of its pick-up (that is the Undo step)
            model_.picked_from_park = false;
            sub_ = 0; queue_state(9); send_row(); return;
        }
        if (s.restore_looks) s.restore_looks();
        if (sub_ == 4) { if (model_.resume_mode != 2) apply_style(style_); }
        else if (s.apply_tint && colour_ < static_cast<int>(s.palette.size())) {
            const auto& c = s.palette[static_cast<std::size_t>(colour_)];
            s.apply_tint({c[0], c[1], c[2]}, false);
        }
    });
}
// Game.OnMenuHilight -> state vtable 82301C58 slot 17 = 825D0288 (RECOVERED): Q+112 == 3: Q+148 = row, *(P1+2780) = row,
// 82515708(); Q+112 == 4: Q+136 = row, 825D0B20(Q). The highlighted brand / style is applied at once.
void ObjectQuickMenuScreen::menu_hilight(int row) {
    if (!model_.sim || !picker_armed_) return;
    if (sub_ == 3) { brand_ = row; if (model_.sim->set_brand) model_.sim->set_brand(brand_); }
    else if (sub_ == 4 && row >= 0 && row < static_cast<int>(model_.visual_types.size()) && row != style_) { style_ = row; apply_style(style_); }
}
// Game.OnMenuSelect -> slot 16 = 825D0120 (RECOVERED): Q+112 == 4 and 825D0BA8(): sound EA167A71, Q+136 = row, 825D0B20(Q),
// Q+112 = 0, SetState(9), 825CE5E0(Q). HOST: a row that is already applied is not applied again.
void ObjectQuickMenuScreen::menu_select(int row) {
    if (!model_.sim || sub_ != 4 || !picker_armed_) return;
    auto& s = *model_.sim;
    if (!(model_.resume_mode == 2 || (s.style_allowed && s.style_allowed()))) return; // 825D0BA8
    if (s.sound) s.sound(std::uint64_t(0xEA167A71) << 32);
    if (row >= 0 && row < static_cast<int>(model_.visual_types.size()) && row != style_) { style_ = row; apply_style(style_); }
    sub_ = 0; queue_state(9); send_row();
}
std::optional<AptValue> ObjectQuickMenuScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    const auto i = static_cast<int>(std::max(0.0, arg_number(args, 0)));
    if (object == "Game") {
        // the lists' menu_picker (controls/menu_picker: Game.OnMenuGetItemEnabled / OnMenuHilight / OnMenuSelect(menu, row))
        if (method == "OnMenuHilight") { menu_hilight(static_cast<int>(arg_number(args, 1))); return AptValue{}; }
        if (method == "OnMenuSelect") { menu_select(static_cast<int>(arg_number(args, 1))); return AptValue{}; }
        if (method == "OnMenuGetItemEnabled") { // slot 18 = 825D01C8 (RECOVERED): Q+112 != 3 or row < 2 or row >= 7 -> 1;
            // brands 2..6 need 8245A2D0() (the online service; the port has none: HOST false)
            const int row = static_cast<int>(arg_number(args, 1));
            return AptValue::of(!(sub_ == 3 && row >= 2 && row < 7));
        }
        if (!model_.sim) return std::nullopt;
        if (method == "ColourPicker_GetColourIndex") return AptValue::of(colour_);
        if (method == "ColourPicker_GetNumColours") return AptValue::of(std::min(64, static_cast<int>(model_.sim->palette.size())));
        if (method == "ColourPicker_GetColours") {
            std::vector<AptValue> out;
            for (const auto& c : model_.sim->palette) for (int k = 0; k < 3; ++k) out.push_back(AptValue::of(static_cast<int>(255.f * c[static_cast<std::size_t>(k)])));
            return array(std::move(out));
        }
        return std::nullopt;
    }
    if (object != "SkatePark") return std::nullopt;
    if (method == "QuickMenu_IsQuickMenuItemEnabled") return AptValue::of(row_enabled(i));
    if (method == "QuickMenu_IsOptionItemEnabled") return AptValue::of(true);
    if (method == "GetCurrentSnapState") return AptValue::of((model_.options & 0x80) != 0);
    if (method == "GetCurrentCollisionState") return AptValue::of((model_.options & 0x40) != 0);
    if (method == "GetCurrentInvertXAxisState") return AptValue::of((model_.options & 0x20) != 0);
    if (method == "GetCurrentInvertYAxisState") return AptValue::of((model_.options & 0x10) != 0);
    if (method == "GetCurrentCursorSpeed") return AptValue::of(std::clamp(static_cast<int>((model_.cursor_speed - 0.4999f) * 10.f), 0, 10));
    if (method == "IsCollisionUnlocked") return AptValue::of(true);
    if (method == "GetNumBrands") return AptValue::of(7);                       // 825B5D40
    if (method == "GetCurrentBrand") return AptValue::of(brand_);
    if (method == "GetBrandName") {                                              // 825B5BE8
        static constexpr std::array<std::string_view, 7> kBrands{"ID_SKATEPARK_BRAND_OFF", "ID_SKATEPARK_BRAND_LOCAL", "ID_SKATEPARK_BRAND_ONLINE",
            "ID_SKATEPARK_BRAND_USERCREATED1", "ID_SKATEPARK_BRAND_USERCREATED2", "ID_SKATEPARK_BRAND_USERCREATED3", "ID_SKATEPARK_BRAND_USERCREATED4"};
        return AptValue::of(i < 7 ? std::string(kBrands[static_cast<std::size_t>(i)]) : std::string("#N/A"));
    }
    if (method == "GetNumVisualTypes") return AptValue::of(static_cast<int>(model_.visual_types.size())); // 825B5D78 / 0x82877828
    if (method == "GetCurrentVisualTypeIndex") return AptValue::of(style_);                                // Q+136
    if (method == "GetVisualTypeName")                                                                     // 825B5DD8 / 0x82877998
        return AptValue::of(i < static_cast<int>(model_.visual_types.size()) ? model_.visual_types[static_cast<std::size_t>(i)].label : std::string("ID_STRING_MISSING"));
    if (method == "IsColorChangeApplyAllowed") return AptValue::of(model_.sim->selection_tint && model_.sim->selection_tint().has_value()); // 825D0D18
    if (method == "IsColorChangeApplyAllAllowed") return AptValue::of(!model_.filtered(33)); // 825B65E8, 825B6638, 825B66B0, 825B66F8
    if (method == "IsColorChangeBackAllowed") return AptValue::of(!model_.filtered(32));
    if (method == "IsPropertiesMenuAcceptButtonAllowed") return AptValue::of(!model_.filtered(21));
    if (method == "IsPropertiesMenuBackButtonAllowed") return AptValue::of(!model_.filtered(27));
    if (method == "IsStyleChangeAllowed") return AptValue::of(model_.resume_mode == 2 || (model_.sim->style_allowed && model_.sim->style_allowed())); // 825D0BA8
    return std::nullopt;
}

// ================================================================ On Screen Help HUDs
ManualMeterHud::ManualMeterHud(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "ManualMeter", {}) { waits_for_intro_ = false; }
void ManualMeterHud::set_enabled(bool on) {
    if (on == enabled_ || !is_open()) return;
    enabled_ = on;
    set_state(on ? 7 : 6);
    sent_ = -1;
}
void ManualMeterHud::feed(float balance, bool in_manual, bool on_ground, double dt) {
    if (!enabled_ || !is_open()) return;
    const float magnitude = std::fabs(balance);
    int state = 0; // producer 0x8255E080
    if (in_manual) {
        if (magnitude < 0.9f) {
            if (state_ == 0 || state_ == 3) { state = 1; timer_ = 0.0; }
            else if (state_ == 1) { timer_ += dt; state = timer_ > 0.2 ? 2 : 1; } // accumulates 1/60 s per tick; > 0.2 s -> 2
            else state = state_;
        }
    } else if (on_ground && magnitude > 0.f && magnitude < 0.9f) state = 3;
    if (state != 1) timer_ = 0.0;
    if (state_ == 1 && state == 2) play_sound("FE_SOUND_MANUAL_GOOD");
    else if (state_ == 2 && state == 0 && in_manual) play_sound("FE_SOUND_MANUAL_BAD"); // leaned too far
    state_ = state;
    int screen_state = 1; // Tick 0x8266A310
    if (state == 1) screen_state = balance >= 0.f ? 4 : 2;     // TailRollover / NoseRollover
    else if (state >= 2) screen_state = balance >= 0.f ? 5 : 3; // TailOn / NoseOn
    if (screen_state != sent_) { set_state(screen_state); sent_ = screen_state; }
    // _global.MeterForManualing.Update(String(int(balance * 100))) (native call index 56)
    const AptValue value[] = {AptValue::of(std::to_string(static_cast<int>(balance * 100.f)))};
    if (player()) { if (const auto meter = player()->global_member("MeterForManualing"); meter.kind == AptValue::Kind::object) player()->call_method(meter, "Update", value); }
}

TrickAnalyzerHud::TrickAnalyzerHud(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "TrickAnalyzer", {"HUDComponents"}) { waits_for_intro_ = false; }
std::string TrickAnalyzerHud::gesture_name(int input) { return input > 0 && input < static_cast<int>(kGestures.size()) ? kGestures[static_cast<std::size_t>(input)] : ""; }
void TrickAnalyzerHud::set_enabled(bool on) {
    if (on == enabled_ || !is_open()) return;
    enabled_ = on;
    set_state(on ? 1 : 2); // the movie's Show(true / false): mBacker, mTrickAnalyzer (the trail's control) and mGestureAnim
    revealed_ = 1; phase_ = 0; done_ = false; drawn_ = 0; // OnShow 0x82669878 / OnHide 0x826698D8: + 56 = 0, + 52 = 1, + 60 = 0
}
void TrickAnalyzerHud::set_trick(std::span<const std::array<float, 2>> samples, std::optional<std::string> gesture, bool regular) {
    regular_ = regular;                       // + 24 = a4 (82693EA0: cMsgTrickBegun +28 == 0)
    if (gesture) gesture_ = std::move(*gesture); // + 20 = gFETrickGuideGestures[TrickButtonInputs[0]] when the scoring_trick exists
    if (samples.size() > 1) quads_ = trick_analyzer_quads(samples);
    dirty_ = true;                            // vtable + 16 MakeDirty
}
void TrickAnalyzerHud::reset_data() {
    quads_.clear(); gesture_.clear(); regular_ = false; // 0x8266B4D8 (its own vtable + 12 clears the dirty flag)
    dirty_ = true;                                      // 82694A30 then calls MakeDirty
}
void TrickAnalyzerHud::set_colour(const std::array<float, 3>& c) {
    constexpr float k = 0.003921569f; // 0x82140F5C = 1 / 255
    colour_ = std::array<float, 4>{c[0] * k, c[1] * k, c[2] * k, 1.f};
}
void TrickAnalyzerHud::game_tick() {
    if (!is_open()) return;
    // Tick 0x82669950: only while shown, when the data is dirty.
    if (enabled_ && dirty_) {
        if (done_) set_state(3); // the previous trail was drawn completely: UpdateGesture now (the new gesture, or gestureOff)
        phase_ = 0; revealed_ = 1; done_ = false; drawn_ = 0;
        dirty_ = false;          // vtable + 12
    }
    // One TU3 frame per game tick: the device presents every vblank (PresentationInterval 1 at 60 Hz, XBox2GraphicsMan::Init
    // 0x8280A200) and the simulation runs one fixed 1/60 tick per presented frame without catch-up (TU3Trace recordings), so
    // 0x82669A08 runs once per tick: one more quad every second tick.
    if (enabled_) render_frame();
}
void TrickAnalyzerHud::render_frame() {
    // 0x82669A08, per rendered frame of the custom control: nothing without a trail (data + 16 null).
    if (quads_.empty()) { drawn_ = 0; return; }
    if (phase_ >= 1) { phase_ = 0; ++revealed_; } else ++phase_;
    const std::size_t count = quads_.size();
    std::size_t n = 4u * static_cast<std::size_t>(revealed_);
    if (n == count) { done_ = true; set_state(3); } // the whole trail is drawn: SetScreenState(42, 3) -> UpdateGesture
    drawn_ = std::min(n, count);
}
bool TrickAnalyzerHud::custom_control(std::string_view type, const CustomControlDraw& d) const {
    // CustomControlRender 0x825D4828: `trickanalyzer` -> the HUD instance's component vtable + 20 (0x82669A08) with the Apt
    // VertexMatrix, so the vertices are the control's local units; nothing at all while ColourScale.a <= 0. The component draws
    // Draw_QuadList 0x824FA4A0 (PRIMTYPE_QUAD_LIST, non-indexed) in one colour, alpha 1.0, not scaled by the movie's alpha.
    // The control's placeholder shape is never drawn (the custom control replaces the sprite).
    if (type != "trickanalyzer") return false;
    if (d.alpha <= 0.f || drawn_ < 4) return true;
    const std::array<float, 4> c = colour_.value_or(std::array<float, 4>{0.f, 0.f, 0.f, 1.f}); // flt_830D0850 (0, 0, 0)
    constexpr std::uint32_t untextured = 0xFFFFFFFFu;
    const auto first = static_cast<std::uint32_t>(d.vertices.size());
    const auto put = [&](const std::array<float, 4>& p) {
        render::UiVertex v;
        d.place(p[0], p[1], v);
        v.uv[0] = v.uv[1] = 0.f;
        for (std::size_t k = 0; k < 4; ++k) v.colour[k] = c[k];
        v.texture = untextured;
        d.vertices.push_back(v);
    };
    // Each quad (v0, v1, v2, v3) as the triangles (v0, v1, v2) and (v0, v2, v3) (INFERRED: Xenos quad list as Xenia expands it).
    for (std::size_t q = 0; q + 3 < drawn_; q += 4) {
        put(quads_[q]); put(quads_[q + 1]); put(quads_[q + 2]);
        put(quads_[q]); put(quads_[q + 2]); put(quads_[q + 3]);
    }
    d.batches.push_back({first, static_cast<std::uint32_t>(d.vertices.size()) - first, false});
    return true;
}
std::optional<AptValue> TrickAnalyzerHud::native(std::string_view object, std::string_view method, std::span<const AptValue>) {
    if (object == "HUDComponents" && method == "TrickAnalyzer_GetTrickData") return array({AptValue::of(gesture_), AptValue::of(regular_)}); // 0x82663350
    return std::nullopt;
}

} // namespace skate3::assets
