#include "skate3/assets/challenge_map.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/freeskate_options.hpp"
#include "skate3/assets/spawn_skater.hpp"
#include "skate3/assets/retail_screen.hpp"
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace skate3::assets {
namespace {

std::string utf8(const std::u16string& s) {
    std::string out;
    for (char16_t c : s) {
        if (c < 0x80) out.push_back(static_cast<char>(c));
        else if (c < 0x800) { out.push_back(static_cast<char>(0xc0 | (c >> 6))); out.push_back(static_cast<char>(0x80 | (c & 0x3f))); }
        else { out.push_back(static_cast<char>(0xe0 | (c >> 12))); out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3f))); out.push_back(static_cast<char>(0x80 | (c & 0x3f))); }
    }
    return out;
}

std::string sound_hash(std::uint32_t hash) {
    char b[24];
    std::snprintf(b, sizeof b, "FE sound 0x%08X", hash);
    return b;
}

// Native FE sound cues (sub_825C7300(hash)) the states play; names are not recovered.
constexpr std::uint32_t sound_back = 1288222744u, sound_legend = 2098979331u, sound_tab = 952178913u;
constexpr std::uint32_t sound_crossbar_leave = 0x83AD974Bu /* -2085775541: fe crossbar_out (key EFF5C21D'83AD974B); was mistyped 0x83ADA44B */;
constexpr std::uint32_t sound_crossbar_back = 0x4CC8B818u; // StartHub level 2 B (0x8261B560)

// challengemap.apt SetState codes; names from the kChallengeMap_* table (disc 0x82FCA1C0).
enum MapState {
    refresh_stuff_menu = 10, show_cic = 20, show_stuff_menu = 21, show_teammate_select = 22, show_activity_selector = 23,
    update_cic_difficulty = 24, load_default_map_texture = 33, refresh_map_texture = 34, show_stuff_title = 40,
    hide_stuff_title = 41, show_leaderboard = 50, update_leaderboard = 51, hide_info_component = 52, show_helper_text = 55,
    leave_map = 70, update_stuff_title = 80, update_district_title = 90, update_current_super_tab = 100, update_cursor = 110,
    show_legend = 120, hide_legend = 130, refresh_button_help = 140
};

AptValue array(std::vector<AptValue> items) { return AptValue::of(AptScript::make_array(std::move(items))); }

// The rows of a selected challenge or location (count 82648908, texts 82648468): it can only start with enough teammates.
std::vector<std::string> detail_rows(const ChallengeMapModel& model, const ChallengeMapModel::Item* item) {
    std::vector<std::string> rows;
    if (!item || item->mission_id.empty()) return rows;
    const bool starts = item->can_sign_up && model.teammates.size() >= static_cast<std::size_t>(std::max(0, item->teammate_slots));
    if (starts) rows.push_back(item->sign_up_label);
    if (item->can_travel) rows.push_back("ID_COMMON_TELEPORT");
    if (starts && item->pick_teammates) rows.push_back("ID_COMMON_PICK_TEAMMATES");
    return rows;
}

} // namespace

std::string challenge_map_location_image(const AttribDatabase& db, std::string_view record) {
    // 82648108: the RefSpec's class must be fe_locations (DDCD6BC2 3255E508), then GetData(786A2D24 F475342B) through the
    // collection (Attrib::Instance resolves the parents); the value is the string pointer the CIC copies (82640380).
    constexpr std::uint64_t image_field = 0x786A2D24F475342Bull;
    const auto* c = db.find_collection("fe_locations", record);
    if (!c) return {};
    const auto f = db.resolve_field(*c, image_field);
    return f && f->value && f->value->is_text() ? f->value->text() : std::string{};
}

ChallengeMapScreen::ChallengeMapScreen(std::shared_ptr<const AptMovieContext> movie, ChallengeMapModel& model,
                                       const CrossbarTables* tables, TextureLookup textures)
    : movie_(std::move(movie)), model_(model), tables_(tables), textures_(std::move(textures)) {
    if (!movie_) throw std::runtime_error("challenge map: challengemap movie missing");
}

ChallengeMapScreen::~ChallengeMapScreen() { screen_.reset(); }

void ChallengeMapScreen::open() {
    if (screen_) return;
    events_.push_back("ScreenManager.OpenScreen map/challengemap.swf");
    closing_ = destroy_pending_ = intro_complete_ = legend_ = details_ = false;
    provider_ready_=picking_=false;parent_listings_.clear();
    model_.teleport_request.clear();model_.signup_request=false;model_.replay=-1;model_.map_texture.clear();
    clock_ = 0.0;
    images_.clear();
    next_image_index_ = 0;
    screen_class_ = screen_clip_ = {};
    // OnEnter's MapListingManager refreshes (sub_82628EA8) reach ScreenManager before the
    // movie has loaded; INFERRED that they are dropped, the intro-complete sequence covers them.
    screen_ = std::make_unique<AptPlayer>(movie_, this);
    // OnLoaded is emitted during AptPlayer construction, before screen_ is
    // assigned. Finish its class initialization once the player can be called.
    if(!screen_class_.is_undefined())screen_->call_method(screen_class_,"OnLoaded",{});
    if(auto* clip=screen_clip_.clip())clip->goto_label("intro",true);
    screen_->flush_actions();
    initialize_listing();
}
void ChallengeMapScreen::initialize_listing(){
    set_screen_state(model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()&&!model_.items[static_cast<std::size_t>(model_.selected)].helper.empty()?show_helper_text:hide_info_component);
    for(int state:{refresh_stuff_menu,update_district_title,show_stuff_menu,load_default_map_texture,model_.sub_listing?show_stuff_title:hide_stuff_title,update_current_super_tab})set_screen_state(state);
    provider_ready_=true;
}

void ChallengeMapScreen::close() {
    if (!screen_ || closing_) return;
    // HOST: the model back on its top list at the row it was on (user 2026-12-16: "the challenge map doesnt reset its selection"). The
    // career map's model is not filled again on the next open, so one closed inside a list (Start, a teleport) came back there with no
    // list above it: B could not reach the districts again. (The list on screen is not refreshed: the outro is unchanged.)
    if (!parent_listings_.empty()) { model_.items = std::move(parent_listings_.front().items); model_.selected = parent_listings_.front().selected; }
    parent_listings_.clear(); model_.sub_listing = false; model_.stuff_title.clear();
    set_screen_state(leave_map);
    closing_ = true;
    events_.push_back("ScreenManager.CloseScreen");
    screen_->root().goto_label("outro", true); // CloseScreen (screenmanager.apt 0x40b)
    screen_->flush_actions();
}

void ChallengeMapScreen::set_screen_state(int state) {
    events_.push_back("ScreenManager.SetScreenState " + std::to_string(state));
    if (!screen_ || screen_class_.is_undefined()) return;
    const AptValue args[1] = {AptValue::of(state)};
    screen_->call_method(screen_class_, "SetState", args); // SetScreenState (0x5d5): Class.SetState(state)
}

void ChallengeMapScreen::update_input(const char* name) {
    // ScreenManager.UpdateInput (0x60c): Class.UpdateInput(keycode, controller) with the Apt key codes.
    if (!tables_ || screen_class_.is_undefined()) return;
    const auto key = tables_->apt_keys.find(name);
    if (key == tables_->apt_keys.end()) return;
    const AptValue args[2] = {AptValue::of(static_cast<double>(key->second)), AptValue::of(0)};
    screen_->call_method(screen_class_, "UpdateInput", args);
}

bool ChallengeMapScreen::input(FeInput input) {
    if (!ready()) return false;
    auto refresh = [&] {
        // sub_826294A8 / sub_8262A250 / sub_8262D110 / sub_8262CE40, reduced to the states an
        // empty listing reaches (the per-listing branches need MapListing data).
        set_screen_state(model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()&&!model_.items[static_cast<std::size_t>(model_.selected)].helper.empty()?show_helper_text:hide_info_component);
        set_screen_state(refresh_stuff_menu);
        set_screen_state(show_stuff_menu);
        set_screen_state(update_current_super_tab);
        set_screen_state(update_district_title);
        set_screen_state(model_.sub_listing ? show_stuff_title : hide_stuff_title);
        refresh_map_picture();
        refresh_map_cursor();
        set_screen_state(update_cursor);
    };
    switch (input) {
    case FeInput::select:
        if(legend_ || model_.selected<0 || static_cast<std::size_t>(model_.selected)>=model_.items.size())return false;
        if(!details_&&!model_.items[static_cast<std::size_t>(model_.selected)].children.empty()){
            const auto row=model_.items[static_cast<std::size_t>(model_.selected)];parent_listings_.push_back({model_.items,model_.selected});
            const auto first=std::find_if(row.children.begin(),row.children.end(),[](const auto& child){return child.selectable;}); // (82D0D100: not a heading)
            model_.items=row.children;model_.selected=first==row.children.end()?0:static_cast<int>(first-row.children.begin());model_.sub_listing=true;model_.stuff_title=row.text;refresh();return false;
        }
        if(const auto& item=model_.items[static_cast<std::size_t>(model_.selected)];item.selectable&&!item.mission_id.empty()){
            if(picking_){
                update_input("AptNext"); // the control's Game.OnMenuSelect takes the highlighted teammate
                if(picks_.size()>=static_cast<std::size_t>(item.teammate_slots)){ // every place is filled: the details again, with these names
                    picking_=false;model_.team_picks=picks_;model_.team_pick_id=item.mission_id;set_screen_state(show_cic);}
            }
            else if(details_){
                const auto rows=detail_rows(model_,&item);if(rows.empty())return false;
                double option=0;if(auto* picker=screen_->root().find("mcChallengeInfo.mMenuPicker"))option=screen_->call_method(AptValue::of(picker),"GetValue",{}).to_number();
                const auto& row=rows[option>0?std::min(static_cast<std::size_t>(option),rows.size()-1):0];
                if(row=="ID_COMMON_PICK_TEAMMATES"){picking_=true;picks_.clear();set_screen_state(show_teammate_select);return false;}
                model_.signup_request=row!="ID_COMMON_TELEPORT";model_.replay=-1;model_.teleport_request=item.mission_id;
                events_.push_back(std::string(model_.signup_request?"mission signup ":"mission teleport ")+item.mission_id);
            }
            else {details_=true;model_.team_picks.clear();model_.team_pick_id.clear();set_screen_state(show_cic);set_screen_state(refresh_button_help);} // (8256D4F0: the choice starts over)
        }
        return false;
    case FeInput::back:
        if (legend_) {
            set_screen_state(hide_legend);
            legend_ = false;
            sounds_.push_back(sound_hash(sound_back));
            return false;
        }
        sounds_.push_back(sound_hash(sound_back));
        if(picking_){ // the last pick is taken back (the control looks at the count after any key); without one the details are back
            if(picks_.empty()){picking_=false;set_screen_state(show_cic);}
            else{picks_.pop_back();update_input("AptPrevious");}
            return false;
        }
        if(details_){details_=false;refresh();return false;}
        if (model_.sub_listing) { if(!parent_listings_.empty()){auto parent=std::move(parent_listings_.back());parent_listings_.pop_back();model_.items=std::move(parent.items);model_.selected=parent.selected;}model_.sub_listing=!parent_listings_.empty();refresh();return false; } // sub_82CE2610 pops the listing
        return true;                                                                     // sub_82CE1898 + FE pop
    case FeInput::legend:
        if (!legend_ && !picking_) { set_screen_state(show_legend); legend_ = true; sounds_.push_back(sound_hash(sound_legend)); }
        return false;
    case FeInput::option:
        if (!legend_ && !picking_) set_screen_state(update_cic_difficulty);
        return false;
    case FeInput::tab_next: case FeInput::tab_previous: { // sub_8262A680
        if (legend_ || picking_) return false;
        const int count = static_cast<int>(model_.super_categories.size());
        const int next = model_.super_category + (input == FeInput::tab_next ? 1 : -1);
        if (next >= 0 && next < count) {
            if(!model_.listings.empty()){
                model_.listings.at(static_cast<std::size_t>(model_.super_category)).selected=parent_listings_.empty()?model_.selected:parent_listings_.front().selected;
                const auto& listing=model_.listings.at(static_cast<std::size_t>(next));model_.items=listing.items;model_.selected=listing.selected;
            }
            parent_listings_.clear();model_.sub_listing=false;details_=false;model_.super_category=next;refresh();
        }
        sounds_.push_back(sound_hash(sound_tab));
        return false;
    }
    case FeInput::up: case FeInput::down: {
        if (legend_) return false;
        update_input(input == FeInput::up ? "AptUp" : "AptDown");
        // Same rule as when the screen opens/refreshes: the helper box exists only while the highlighted row has helper text
        // (a category header with none keeps the box hidden instead of showing an empty one).
        if(!details_)set_screen_state(model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()&&!model_.items[static_cast<std::size_t>(model_.selected)].helper.empty()?show_helper_text:hide_info_component);
        return false;
    }
    default: return false;
    }
}

void ChallengeMapScreen::update(double seconds) {
    if (screen_) {
        const double frame = std::max(1u, screen_->milliseconds_per_frame()) / 1000.0;
        clock_ += seconds;
        for (int steps = 0; clock_ >= frame && steps < 16; ++steps) {
            clock_ -= frame;
            screen_->advance();
            if (destroy_pending_) break;
        }
        if (clock_ > frame * 16) clock_ = 0.0;
    }
    if (screen_ && anchor_moved_ && ready()) { anchor_moved_ = false; refresh_map_cursor(); set_screen_state(update_cursor); }
    if(screen_&&details_&&!(model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()&&model_.items[static_cast<std::size_t>(model_.selected)].rewards_shown)){ // (fed rewards: InitRewards sets these)
        for(const char* path:{"mcChallengeInfo.mBoards","mcChallengeInfo.mOnlineBonus"})if(auto* c=screen_->root().find(path))c->set_visible(false);
        for(const char* group:{"mOwnedObjectives","mKilledObjectives"})for(const char* part:{"mBoardtext","mBoardIcon","titleText"})
            if(auto* c=screen_->root().find(std::string("mcChallengeInfo.mObjectives.")+group+"."+part))c->set_visible(false);
    }
    if (destroy_pending_) {
        // DestroyScreen (0x449): Class.Destroy(), unloadClip.
        if (screen_ && !screen_class_.is_undefined()) screen_->call_method(screen_class_, "Destroy", {});
        screen_.reset();
        screen_class_ = screen_clip_ = {};
        images_.clear();
        destroy_pending_ = closing_ = intro_complete_ = false;
        events_.push_back("ScreenManager.DestroyScreen");
    }
}

void ChallengeMapScreen::render(std::vector<render::UiVertex>& vertices, std::vector<render::UiBatch>& batches) const {
    // Providers initialize before intro starts; authored alpha keyframes remain visible.
    if (screen_ && provider_ready_) screen_->render(vertices, batches);
}

void ChallengeMapScreen::refresh_map_cursor() {
    const auto* row = model_.selected >= 0 && static_cast<std::size_t>(model_.selected) < model_.items.size()
                          ? &model_.items[static_cast<std::size_t>(model_.selected)] : nullptr;
    model_.cursor_visible = row && row->map_offset && map_anchor_;
    if (model_.cursor_visible)
        for (int k = 0; k < 2; ++k) model_.cursor[k] = (*map_anchor_)[static_cast<std::size_t>(k)] + (*row->map_offset)[static_cast<std::size_t>(k)];
}

void ChallengeMapScreen::refresh_map_picture() {
    const auto* row = model_.selected >= 0 && static_cast<std::size_t>(model_.selected) < model_.items.size()
                          ? &model_.items[static_cast<std::size_t>(model_.selected)] : nullptr;
    const auto picture = row ? row->map_texture : std::string();
    if (picture == model_.map_texture) return;
    model_.map_texture = picture;
    model_.map_is_skatepark = row && row->map_park;
    set_screen_state(refresh_map_texture);
}

// 82649CD8, sub_8264A2A0 (AddIcon 0x8268D408): the icons of the highlighted row's group, its own last (on top) and alone on its details page.
std::vector<AptHost::MapIcon> ChallengeMapScreen::map_icons(float anchor_x, float anchor_y) const {
    if (!map_anchor_ || (*map_anchor_)[0] != anchor_x || (*map_anchor_)[1] != anchor_y) {
        map_anchor_ = std::array<float, 2>{anchor_x, anchor_y};
        anchor_moved_ = true;
    }
    std::vector<MapIcon> out;
    if (!textures_ || model_.selected < 0 || static_cast<std::size_t>(model_.selected) >= model_.items.size()) return out;
    const auto add = [&](const ChallengeMapModel::Item& row) {
        if (row.map_offset && !row.map_icon.empty())
            out.push_back({textures_("map_icon:" + row.map_icon), anchor_x + (*row.map_offset)[0], anchor_y + (*row.map_offset)[1], 32.f});
    };
    const auto& on = model_.items[static_cast<std::size_t>(model_.selected)];
    if (!details_ && !on.map_park)
        for (const auto& row : model_.items)
            if (&row != &on && row.map_group == on.map_group && row.map_world == on.map_world) add(row);
    add(on);
    return out;
}

std::vector<std::string> ChallengeMapScreen::take_sounds() { return std::exchange(sounds_, {}); }
std::vector<std::string> ChallengeMapScreen::warnings() const { return screen_ ? screen_->warnings() : std::vector<std::string>{}; }
void ChallengeMapScreen::trace(std::string_view text) { traces_.emplace_back(text); }

const AptTextureBinding* ChallengeMapScreen::image_texture(std::string_view name) const {
    const auto it = images_.find(name);
    if (it != images_.end()) return it->second;
    // CustomButton glyphs ("button_A.Texture" ...) come from the shared buttons.rx2.
    return name.starts_with("button_") && textures_ ? textures_(name) : nullptr;
}

AptValue ChallengeMapScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "Game", "Audio", "FEChallengeMap", "FELanguage", "CIC", "Mission", "TeammateSelect"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (tables_)
        if (const auto key = tables_->apt_keys.find(name); key != tables_->apt_keys.end()) return AptValue::of(static_cast<double>(key->second));
    // INFERRED: the FE_SOUND_* globals name the cue that Audio.PlaySound receives.
    if (name.starts_with("FE_SOUND_")) return AptValue::of(std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_screen_edge_offset()); // widescreen: main.apt's value for this screen
    return {};
}

AptValue ChallengeMapScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    auto arg = [&](std::size_t i) { return i < args.size() ? args[i] : AptValue{}; };
    const auto& path = object.text;
    if (path == "_global.ScreenManager") {
        if (method == "OnLoaded") { // screenmanager.apt 0x289: Id from the clip name, Class, OnLoaded, intro
            screen_clip_ = arg(0);
            screen_class_ = arg(1);
            // Id is the clip's "Screen_<depth>" suffix; one screen per player here.
            if (screen_class_.kind == AptValue::Kind::object && screen_class_.object) screen_class_.object->props["Id"] = AptValue::of(1);
            if (screen_) screen_->call_method(screen_class_, "OnLoaded", {});
            events_.push_back("Game.OnScreenLoaded");
            if (auto* clip = screen_clip_.clip()) clip->goto_label("intro", true);
            return {};
        }
        if (method == "IntroComplete") {
            events_.push_back("Game.OnScreenIntroComplete");
            intro_complete_ = true;
            // FrontEndState_ChallengeMap vt[27] sub_82629870 (INFERRED: the intro-complete handler).
            if(!provider_ready_)initialize_listing();
            return {};
        }
        if (method == "OutroComplete") { events_.push_back("Game.OnScreenOutroComplete"); destroy_pending_ = true; return {}; }
        events_.push_back("ScreenManager." + std::string(method));
        return {};
    }
    if (path == "_global.FEChallengeMap") return fe_challenge_map(method, args);
    if (path == "_global.CIC") { // ChallengeInfo component natives (registered by 82640290)
        if(method=="RefreshData"){if(!args.empty()&&arg(0).to_boolean())refresh_cic();return {};} // 82640380: nothing unless param 0 is true
        if(method=="IsImageEnabled")return AptValue::of(cic_image_);                       // 826404D8
        if(method=="GetImage")return AptValue::of(cic_image_name_);                         // 826404E8
        if(method=="IsDescriptionEnabled")return AptValue::of(cic_description_);           // 826404F8
        if(method=="GetDescription")return AptValue::of(cic_description_text_);             // 82640508
    }
    if(path=="_global.Mission"){
        if(method=="IsObjectivesEnabled")return AptValue::of(model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()&&!model_.items[static_cast<std::size_t>(model_.selected)].objectives.empty());
        if(method=="IsChallengeKillable"||method=="IsChallengeOwned"||method=="IsChallengeKilled"){ // ==== career story ==== the selected row's standing
            const auto* item=model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()?&model_.items[static_cast<std::size_t>(model_.selected)]:nullptr;
            if(!item)return AptValue::of(false);
            return AptValue::of(method=="IsChallengeKillable"?item->killable&&!item->killed_objectives.empty():method=="IsChallengeOwned"?item->owned:item->killed);}
        if(method=="AreRewardsShownForChallenge"||method=="GetBoardSalesReward"||method=="GetCoopBoardSaleBonusReward"){ // the selected row's reward lines
            const auto* item=model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()?&model_.items[static_cast<std::size_t>(model_.selected)]:nullptr;
            if(method=="AreRewardsShownForChallenge")return AptValue::of(item&&item->rewards_shown);
            if(method=="GetCoopBoardSaleBonusReward"||!item)return AptValue::of(0.);
            return AptValue::of(static_cast<double>(args.size()>1&&args[1].to_boolean()?item->killed_reward:item->owned_reward));} // (isMap, killedBlock)
        if(method=="ShowCareerTeammates"||method=="HasUnlockedEnoughTeammatesForChallenge"){ // ==== career story ==== the selected row's teammates
            const auto* item=model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()?&model_.items[static_cast<std::size_t>(model_.selected)]:nullptr;
            const int slots=item?item->teammate_slots:0;
            if(method=="ShowCareerTeammates")return AptValue::of(slots>0&&!model_.teammates.empty());
            return AptValue::of(slots<=0||model_.teammates.size()>=static_cast<std::size_t>(slots));}
        if(method=="GetTeammateSelectionIndex")return AptValue::of(static_cast<int>(picking_?picks_.size():0));
        if(method=="SetTeammateMenuIndex")return AptValue{};
    }
    if(path=="_global.TeammateSelect"){ // [count, name ...]; 1 or 2 slots; the team's name
        const auto* item=model_.selected>=0&&static_cast<std::size_t>(model_.selected)<model_.items.size()?&model_.items[static_cast<std::size_t>(model_.selected)]:nullptr;
        const std::size_t slots=static_cast<std::size_t>(std::clamp(item?item->teammate_slots:0,0,2));
        if(method=="GetSelectedTeammates"||method=="GetAvailableTeammates"){
            std::vector<AptValue> items;const auto add=[&](std::size_t place){if(place<model_.teammates.size())items.push_back(AptValue::of(model_.teammates[place]));};
            const bool selected=method=="GetSelectedTeammates",chosen=picking_||(item&&!item->mission_id.empty()&&model_.team_pick_id==item->mission_id);
            if(selected&&item&&!item->side.empty())for(const auto& name:item->side)items.push_back(AptValue::of(name));
            else if(selected&&chosen)for(const int pick:picking_?picks_:model_.team_picks)add(static_cast<std::size_t>(pick));
            else for(std::size_t i=0;i<(selected?slots:model_.teammates.size());++i)add(i); // (nobody chosen: the first of the roster)
            items.insert(items.begin(),AptValue::of(static_cast<int>(items.size())));
            return array(std::move(items));}
        if(method=="GetNumTeammatesForChallenge")return AptValue::of(static_cast<int>((std::max)(std::size_t{1},slots)));
        if(method=="GetTeamName")return AptValue::of(model_.team_name);
    }
    if (path == "_global.Game") return game(method, args);
    if (path == "_global.Audio") {
        if (method == "PlaySound") sounds_.push_back(arg(0).to_string());
        return {};
    }
    if (path == "_global.FELanguage" && method == "GetLocalizedFormatNumberString")
        return AptValue::of(utf8(format_number(static_cast<std::int64_t>(arg(0).to_number()))));
    events_.push_back("unhandled call " + path + "." + std::string(method));
    return {};
}

// CIC.RefreshData(true), 82640380: the current listing node (the selected row once its details are shown) is asked for its
// image (node vt+0xC 82D0D4D8 -> handler vt+0xC 82648108: fe_locations only) and its description (node vt+8 82D0D4A0 ->
// handler 826480A0 -> 826448D8: a challenge's localized Description, an fe_locations Description id; false for other classes).
// An image is enabled when the handler returns a name; the description flag is GetDescription's result.
void ChallengeMapScreen::refresh_cic() {
    cic_image_ = cic_description_ = false;
    cic_image_name_.clear();
    cic_description_text_.clear();
    if (model_.selected < 0 || static_cast<std::size_t>(model_.selected) >= model_.items.size()) return;
    const auto& item = model_.items[static_cast<std::size_t>(model_.selected)];
    cic_image_name_ = !item.image.empty() ? item.image : location_image ? location_image(item.mission_id) : std::string{};
    if (cic_image_name_.size() > 255) cic_image_name_.resize(255); // byte_830B88B1: 256 bytes
    cic_image_ = !cic_image_name_.empty();
    // byte_830B89B2 holds 400 bytes of the string id (fe_locations) or localized text (challenges); the port's rows carry the
    // localized text, so it is not cut here.
    cic_description_text_ = utf8(item.description);
    cic_description_ = !cic_description_text_.empty();
    if (cic_image_) events_.push_back("CIC image " + cic_image_name_);
}

AptValue ChallengeMapScreen::fe_challenge_map(std::string_view method, std::span<const AptValue> args) {
    auto arg = [&](std::size_t i) { return i < args.size() ? args[i] : AptValue{}; };
    const auto& m = model_;
    const auto count = m.items.size();
    const auto* selected_item=m.selected>=0&&static_cast<std::size_t>(m.selected)<count?&m.items[static_cast<std::size_t>(m.selected)]:nullptr;
    if(method=="GetChallengeTitle")return AptValue::of(selected_item?utf8(selected_item->text):std::string{});
    if(method=="GetChallengeNumObjectives")return AptValue::of(selected_item?static_cast<double>((arg(0).to_boolean()?selected_item->killed_objectives:selected_item->objectives).size()):0.);
    if(method=="GetChallengeObjectiveTitle"){
        const int index=static_cast<int>(arg(0).to_number());
        const auto* rows=selected_item?&(arg(1).to_boolean()?selected_item->killed_objectives:selected_item->objectives):nullptr; // (index, killed)
        return AptValue::of(rows&&index>=0&&static_cast<std::size_t>(index)<rows->size()?utf8((*rows)[static_cast<std::size_t>(index)]):std::string{});
    }
    if(method=="GetChallengeComponentNumOptions")return AptValue::of(static_cast<int>(detail_rows(m,selected_item).size()));
    if(method=="GetChallengeComponentOption"){
        const auto rows=detail_rows(m,selected_item);const auto row=static_cast<std::size_t>(std::max(0.,arg(0).to_number()));
        return AptValue::of(row<rows.size()?rows[row]:std::string{});
    }
    if (method == "GetStuffMenuItems") { // sub_8262E040
        std::vector<AptValue> text, header, icon, second;
        for (const auto& item : m.items) {
            auto label=item.text;
            if(!item.children.empty()){
                if(movie_->localization)if(auto translated=movie_->localization->find(utf8(label)))label=*translated;
                const auto rows=std::count_if(item.children.begin(),item.children.end(),[](const auto& child){return child.selectable;}); // 82D0D678
                text.push_back(AptValue::of(utf8(label)+" ("+std::to_string(rows)+")"));
            }else text.push_back(AptValue::of(utf8(label)));
            header.push_back(AptValue::of(item.header));
            icon.push_back(AptValue::of(item.icon));
            second.push_back(AptValue::of(item.second_icon));
        }
        if (!count) { // an empty listing hands one `false` per column
            text = header = icon = second = {AptValue::of(false)};
        }
        return array({AptValue::of(static_cast<double>(count)), AptValue::of(m.selected), array(std::move(text)), array(std::move(header)),
                      array(std::move(icon)), array(std::move(second))});
    }
    if (method == "GetStuffMenuChallengeFilterType") return AptValue::of(1);  // sub_8262E4D8
    if (method == "GetStuffTitleText") return AptValue::of(utf8(m.stuff_title)); // sub_8262E4E0
    if (method == "GetMapDistrictText") return AptValue::of("#GetMapDistrictText"); // sub_8262E598: a literal in retail
    if (method == "IsUsingDefaultMap") return AptValue::of(m.map_texture.empty()); // sub_8262E5A8
    if (method == "GetDefaultMapTexture") return AptValue::of(m.default_map);   // sub_8262E5C8
    if (method == "GetMapTexture") // sub_8262E5D8
        return array({AptValue::of(m.map_texture.empty() ? std::string("map_missing") : m.map_texture), AptValue::of(m.map_is_rx2),
                      AptValue::of(m.map_is_skatepark)});
    if (method == "IsCursorVisible") return AptValue::of(m.cursor_visible); // sub_8262E690
    if (method == "GetCursorCoordinates") // sub_8262E6A8: truncated to int
        return array({AptValue::of(static_cast<double>(static_cast<int>(m.cursor[0]))), AptValue::of(static_cast<double>(static_cast<int>(m.cursor[1])))});
    if (method == "IsSelectAvailable") // sub_8262E778
        return AptValue::of(selected_item&&selected_item->selectable&&(!details_||!detail_rows(m,selected_item).empty()));
    // 8264BB10: the current node's row (vt+0x2C) -> HasHelper (node vt+0x34 82D0D5A8 -> handler 826485A0: true only for map_filter
    // / map_listing rows) -> GetHelper (82D0D5D8 -> 82648608: helper field 5FBB2C3F59FC6F1A), else "#". Challenge and location
    // rows have no helper (Item::helper empty).
    if (method == "GetMapHelperInfoString") {
        if (m.selected >= 0 && static_cast<std::size_t>(m.selected) < count && !m.items[static_cast<std::size_t>(m.selected)].helper.empty())
            return AptValue::of(utf8(m.items[static_cast<std::size_t>(m.selected)].helper));
        return AptValue::of("#");
    }
    if (method == "GetSuperCategories") { // sub_8262F328
        std::vector<AptValue> names;
        for (const auto& n : m.super_categories) names.push_back(AptValue::of(utf8(n)));
        return array(std::move(names));
    }
    if (method == "GetCurrentSuperCategoryIndex") return AptValue::of(m.super_category); // sub_8262F510
    if (method == "HasOnlineDifficultySelector" || method == "IsChallengeTeamChallenge" || method == "IsPropertyOwned") return AptValue::of(false);
    if (method == "GetCurrentOnlineDifficultyName") return AptValue::of("#");
    if (method == "GetPropertyPriceOrPaid") return AptValue::of(0);
    if (method == "GetChallengeFriendsLeaderboardData") return array({AptValue::of(0), AptValue::of(false)});
    events_.push_back("FEChallengeMap." + std::string(method) + " (not recovered)");
    (void)arg;
    return {};
}

AptValue ChallengeMapScreen::game(std::string_view method, std::span<const AptValue> args) {
    auto arg = [&](std::size_t i) { return i < args.size() ? args[i] : AptValue{}; };
    if (method == "ImageRenderer_ReserveNextFreeIndex") return AptValue::of(next_image_index_++);
    if (method == "ImageRenderer_Load" || method == "ImageRenderer_LoadAssetByName") {
        // image_renderer.apt 0x4cf: ImageRenderer_Load(assetName, ImageIndex).
        const auto name = arg(0).to_string();
        const auto index = AptScript::number_to_string(arg(1).to_number());
        const auto* texture = textures_ ? textures_(name) : nullptr;
        if (texture) images_[index] = texture;
        else events_.push_back("image not available: " + name);
        events_.push_back("Game." + std::string(method) + " " + index + " " + name);
        return {};
    }
    if (method == "ImageRenderer_Unload" || method == "ImageRenderer_FreeImageIndex") {
        images_.erase(AptScript::number_to_string(arg(0).to_number()));
        return {};
    }
    if (method == "ImageRenderer_LockAspectRatio") return {};
    if(method=="OnMenuHilight"){
        const auto index=static_cast<int>(arg(1).to_number());
        if(!details_&&index>=0&&static_cast<std::size_t>(index)<model_.items.size())model_.selected=index;
        refresh_map_picture();refresh_map_cursor();set_screen_state(update_cursor); // 826477D8 -> RefreshMapIcons 82649CD8 -> SetScreenState(110)
        return {};
    }
    // The teammate chooser's rows: 0 the team's name, then the roster. Neither the first nor one already taken can be chosen (82646D18).
    if (method == "OnMenuGetItemEnabled" || (method == "OnMenuSelect" && picking_)) {
        const int teammate = static_cast<int>(arg(1).to_number()) - 1;
        const bool free = !picking_ || (teammate >= 0 && static_cast<std::size_t>(teammate) < model_.teammates.size() && std::find(picks_.begin(), picks_.end(), teammate) == picks_.end());
        if (method == "OnMenuGetItemEnabled") return AptValue::of(free);
        if (free) picks_.push_back(teammate);
        return {};
    }
    events_.push_back("Game." + std::string(method));
    return {};
}

// ---------------------------------------------------------------- pause front end

PauseFrontEnd::PauseFrontEnd(CrossbarScreen& crossbar, ChallengeMapScreen* map) : crossbar_(crossbar), map_(map) {}

bool PauseFrontEnd::active() const {
    for (const auto& [row, screen] : screens_) if (screen && screen->is_open()) return true;
    return state_ != State::closed || crossbar_.is_open() || (map_ && map_->is_open());
}

void PauseFrontEnd::open_spawn_picker() {
    if (!picker_) return;
    picker_->open();
    picker_in_set_ = true;
    state_ = State::spawn_skater;
    events.push_back("FE push spawn skater (scene)");
}

bool PauseFrontEnd::open_screen(std::string_view row) {
    const auto found = screens_.find(row);
    if (found == screens_.end() || !found->second) return false;
    if (crossbar_.is_open()) crossbar_.leave(sound_hash(sound_crossbar_leave));
    current_ = found->second;
    current_->open();
    screen_over_set_ = false;
    under_.clear();
    pop_to_world_ = false;
    state_ = State::screen;
    events.push_back("FE push " + std::string(row));
    return true;
}

bool PauseFrontEnd::open_screen_alone(std::string_view row) {
    const auto found = screens_.find(row);
    if (found == screens_.end() || !found->second) return false;
    current_ = found->second;
    current_->open();
    screen_over_set_ = false;
    under_.clear();
    pop_to_world_ = false;
    state_ = State::screen;
    events.push_back("FE push " + std::string(row) + " (no crossbar)");
    return true;
}

bool PauseFrontEnd::push_overlay(std::string_view row) {
    const auto found = screens_.find(row);
    if (found == screens_.end() || !found->second || state_ != State::screen || !current_) return false;
    if (current_ != found->second) under_.push_back(current_); // the same overlay again keeps what it was pushed over
    current_ = found->second;
    current_->open();
    events.push_back("FE push " + std::string(row) + " (overlay)");
    return true;
}

bool PauseFrontEnd::push_crossbar_popup(std::string_view row) {
    const auto found = screens_.find(row);
    if (found == screens_.end() || !found->second || (state_ != State::crossbar && state_ != State::challenge_map)) return false;
    crossbar_popup_ = found->second;
    crossbar_popup_->open();
    events.push_back("FE popup " + std::string(row) + (state_ == State::crossbar ? " (over the crossbar)" : " (over the Challenge Map)"));
    return true;
}

bool PauseFrontEnd::open_screen_over_set(std::string_view row) {
    if (!open_screen_alone(row)) return false;
    screen_over_set_ = true;
    events.back() += " over the set";
    return true;
}

void PauseFrontEnd::toggle() {
    if (crossbar_popup_ && !crossbar_.closing()) { crossbar_popup_->close(); crossbar_popup_ = nullptr; } // a host-driven close takes the popup with it
    switch (state_) {
    case State::screen:
        if (current_) current_->close();
        for (auto* screen : under_) if (screen) screen->close(); // the screens under an overlay leave with it
        under_.clear();
        pop_to_world_ = false;
        screen_over_set_ = false;
        crossbar_.release_blur();
        state_ = State::closed;
        events.push_back("FE pop all");
        break;
    case State::closed:
        if (crossbar_.is_open()) return; // still playing its outro
        crossbar_.open();
        state_ = State::crossbar;
        events.push_back("FE push crossbar");
        break;
    case State::crossbar:
        if (crossbar_.closing()) return;
        crossbar_.close();
        state_ = State::closed;
        events.push_back("FE pop crossbar");
        break;
    case State::spawn_skater:
        if (picker_) picker_->close();
        picker_in_set_ = false;
        crossbar_.release_blur();
        state_ = State::closed;
        events.push_back("FE pop all");
        break;
    case State::free_skate_options:
        if (options_) options_->close();
        crossbar_.release_blur();
        state_ = State::closed;
        events.push_back("FE pop all");
        break;
    case State::challenge_map:
        // INFERRED: Start leaves the whole pause stack (the map state does not handle it).
        if (map_) map_->close();
        crossbar_.release_blur();
        state_ = State::closed;
        events.push_back("FE pop all");
        break;
    }
}

void PauseFrontEnd::input(FeInput input) {
    if (crossbar_popup_) { // the popup list takes the input before the state under it (push_crossbar_popup)
        if (state_ != State::crossbar && state_ != State::challenge_map) crossbar_popup_ = nullptr;
        else {
            if (crossbar_popup_->input(input)) {
                crossbar_popup_->close();
                crossbar_popup_ = nullptr;
                events.push_back("FE popup closed (the screen under it is current again)");
            }
            return;
        }
    }
    if (state_ == State::crossbar && crossbar_.model().menu_level() == 2) { // StartHub ReceiveInput 0x8261B560, sub-option level
        switch (input) {
        case FeInput::up: crossbar_.navigate_sub_option(-1); return;
        case FeInput::down: crossbar_.navigate_sub_option(1); return;
        case FeInput::back:
            crossbar_.play_native_sound(sound_hash(sound_crossbar_back));
            crossbar_.close_sub_options();
            return;
        case FeInput::select: { // the movie's picker -> Game.OnMenuSelect(0, sub) -> StartHub OnMenuSelect 0x8261E4A0
            const auto* item = crossbar_.selected_item();
            const int sub = crossbar_.model().sub_option();
            events.push_back("crossbar sub-option " + (item ? item->name : std::string("?")) + " " + std::to_string(sub));
            if (item && sub_option_selected && sub_option_selected(*item, sub)) { // PopToState(0): the pause menu closes
                crossbar_.close();
                state_ = State::closed;
                events.push_back("FE pop all");
            }
            return;
        }
        default: return;
        }
    }
    if (state_ == State::crossbar) {
        switch (input) {
        case FeInput::select: {
            const auto* item = crossbar_.selected_item();
            if (!item || !crossbar_.ready() || !crossbar_.selected_item_enabled()) return;
            // core_menu's menu_picker.OnMenuSelect plays this exact FE record
            // when mEnableSelectSound is set (true by default). Route through
            // the named cue path so the pause-menu audio host can resolve it.
            crossbar_.play_native_sound("FE_SOUND_CORE_A_BUTTON");
            if (item->name == "ChallengeMap" && map_) { // Host route: original ChallengeMap screen; native dispatch address unresolved.
                crossbar_.leave(sound_hash(sound_crossbar_leave)); // OnLeave sub_825FF880
                map_->open();                                     // OnEnter sub_82628B28
                state_ = State::challenge_map;
                events.push_back("FE push challenge map");
            } else if ((item->name == "SoloFreeskate" || item->name == "SoloFreeskateOptions") && (picker_ || options_)) { // Career Free Play: the skater picker (X = Settings, A = Go Skate!)
                crossbar_.leave(sound_hash(sound_crossbar_leave));
                if (picker_) { picker_->open(); picker_in_set_ = false; state_ = State::spawn_skater; events.push_back("FE push spawn skater"); }
                else { options_->open(); state_ = State::free_skate_options; events.push_back("FE push free skate options"); }
            } else if(item->name=="ResumeCareer"){
                resume_career_=true;crossbar_.close();state_=State::closed;
                events.push_back("FE resume career requested");
            } else if(item->name=="RestartChallenge"||item->name=="QuitChallenge"||item->name=="ExitPartyPlay"){
                // A running challenge's rows and the "#Party Play" ones ask first (0x8261C0E4 / 0x8261C19C / 0x8261C5AC open a No / Yes popup
                // over the crossbar, research/PARTY_PLAY.md section 13): the crossbar stays up and the host shows it (confirm_crossbar_row).
                challenge_action_=item->name;
                events.push_back("FE challenge action "+item->name+" (asks first)");
            } else if (item->sub_option_kind >= 0 && crossbar_.model().num_sub_options() > 0) { // row select 0x8261BC30 -> 0x8261DA58
                crossbar_.open_sub_options();
                events.push_back("crossbar sub-options " + item->name);
            } else if (const auto found = screens_.find(item->name); found != screens_.end() && found->second) {
                crossbar_.leave(sound_hash(sound_crossbar_leave));
                current_ = found->second;
                current_->open();
                screen_over_set_ = false;
                state_ = State::screen;
                events.push_back("FE push " + item->name);
            } else {
                events.push_back("crossbar select " + item->name + " (state not ported)");
            }
            return;
        }
        case FeInput::back: // StartHub ReceiveInput 8261B560 case 3: fe core_b_button, then the crossbar closes
            if (crossbar_.ready()) { crossbar_.play_native_sound(sound_hash(sound_crossbar_back)); crossbar_.close(); state_ = State::closed; events.push_back("FE pop crossbar"); }
            return;
        case FeInput::up: crossbar_.navigate_option(-1); return;
        case FeInput::down: crossbar_.navigate_option(1); return;
        case FeInput::left: crossbar_.navigate_menu(-1); return;
        case FeInput::right: crossbar_.navigate_menu(1); return;
        default: return;
        }
    }
    if (state_ == State::spawn_skater && picker_) {
        // The movie's button help: A = Go Skate! (ID_FREEPLAY_ACTION), X = Settings (opens freeskate_options), B = Back.
        if (input == FeInput::option && options_ && picker_->ready()) {
            picker_->close();
            options_from_picker_ = true;
            options_->open();
            state_ = State::free_skate_options;
            events.push_back("FE push free skate options");
            return;
        }
        if (picker_->input(input)) {
            if (input == FeInput::select) {
                crossbar_.release_blur(); state_ = State::closed; events.push_back("FE go skate");
                // INFERRED from the row help ("Disable career mode and play using custom options"): Go Skate! from the Career
                // Free Play row leaves career mode, so the crossbar becomes the FreePlay mode's (ResumeCareer goes back).
                if (crossbar_.model().mode().key == "Career" && crossbar_.model().set_mode("FreePlay")) events.push_back("FE crossbar mode FreePlay");
                picker_in_set_ = false;
            }
            else { // B: 8264DF18 key 3 (any mode but 300) plays 0x4CC8B818, then 8264E3A8 sends Flow message 140 (827064D8 pops state 62)
                crossbar_.play_native_sound(sound_hash(sound_crossbar_back));
                if (picker_in_set_) { // the crossbar re-enters over the world, not over the set (see open_spawn_picker)
                    picker_in_set_ = false;
                    state_ = State::closed;
                    events.push_back("FE pop spawn skater (set): leaving the set for the crossbar");
                }
                else { crossbar_.open(false); state_ = State::crossbar; events.push_back("FE pop spawn skater"); }
            }
        }
        return;
    }
    if (state_ == State::free_skate_options && options_) {
        if (options_->input(input)) {
            if (picker_ && (picker_->is_open() || options_from_picker_)) { picker_->open(); state_ = State::spawn_skater; events.push_back("FE pop free skate options to spawn skater"); }
            else { crossbar_.open(false); state_ = State::crossbar; events.push_back("FE pop free skate options"); }
        }
        return;
    }
    if (state_ == State::screen && current_) {
        if (current_->input(input)) {
            current_->close();
            if (!under_.empty()) { // ==== skate.Park editor ==== an overlay: the screen under it stayed open and is current again
                current_ = under_.back();
                under_.pop_back();
                pop_to_world_ = false;
                events.push_back("FE pop overlay");
                return;
            }
            if (std::exchange(pop_to_world_, false)) { // pushed over the game: back to it, no crossbar (TU3 state 53's B)
                screen_over_set_ = false;
                crossbar_.release_blur();
                state_ = State::closed;
                events.push_back("FE pop screen (to the world)");
                return;
            }
            if (screen_over_set_) { // ==== Call Skater ==== the host leaves the set for the world, where the crossbar re-enters
                screen_over_set_ = false;
                state_ = State::closed;
                events.push_back("FE pop screen (set): leaving the set for the crossbar");
                return;
            }
            crossbar_.open(false); // the pause blur stays up
            state_ = State::crossbar;
            events.push_back("FE pop screen");
        } else {
            pop_to_world_ = false; // asked for, but the screen stayed open: the request does not outlive that input
        }
        return;
    }
    if (state_ == State::challenge_map && map_ && map_->input(input)) {
        map_->close();             // OnExit sub_82629AF0
        crossbar_.open(false);     // crossbar OnEnter sub_825FF570; the pause blur stays up
        state_ = State::crossbar;
        events.push_back("FE pop challenge map");
    }
}

void PauseFrontEnd::update(double seconds) {
    crossbar_.update(seconds);
    if (map_) map_->update(seconds);
    if (options_ && options_->is_open()) options_->update(seconds);
    if (picker_ && picker_->is_open()) picker_->update(seconds);
    for (auto& [row, screen] : screens_) if (screen && screen->is_open()) screen->update(seconds);
}

void PauseFrontEnd::render(std::vector<render::UiVertex>& vertices, std::vector<render::UiBatch>& batches) const {
    crossbar_.render(vertices, batches);
    // INFERRED: ChallengeMap's template registers after CrossBar, so its screen clip is deeper.
    if (map_) map_->render(vertices, batches);
    if (options_ && options_->is_open()) options_->render(vertices, batches);
    if (picker_ && picker_->is_open()) picker_->render(vertices, batches);
    for (const auto& [row, screen] : screens_) if (screen && screen->is_open()) screen->render(vertices, batches);
}

} // namespace skate3::assets
