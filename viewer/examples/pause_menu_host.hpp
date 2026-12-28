#pragma once
// HOST: retail pause frontend (core_menu crossbar + Challenge Map) driven from an
// XInput button word and composited by a DebugViewer. Shared by the kinematic
// playtest and the deck viewer; presentation and FE state only, never simulation.
#include "skate3/viewer/debug_viewer.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/game_files.hpp"
#ifdef SKATE3_HAS_XEX_READER
#include "skate3/xex/xex_image.hpp"
#endif
#include "skate3/assets/apt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/apt_renderer.hpp"
#include "skate3/assets/crossbar_menu.hpp"
#include "skate3/assets/challenge_map.hpp"
#include "skate3/assets/mission_entry.hpp"
#include "skate3/assets/loading_screen.hpp"
#include "skate3/assets/retail_frontend_files.hpp"
#include "skate3/assets/trick_display.hpp"
#include "skate3/assets/hud_central.hpp"
#include "skate3/assets/end_challenge.hpp"
#include "skate3/assets/fe_format.hpp"
#include "skate3/assets/reward_summary.hpp"
#include "skate3/assets/hud_timer.hpp"
#include "skate3/assets/hud_countdown.hpp"
#include "skate3/assets/hud_spotfound.hpp"
#include "skate3/assets/nis_overlay.hpp"
#include "skate3/assets/subtitles.hpp"
#include "skate3/assets/hud_leaderboard.hpp"
#include "skate3/assets/hud_abd.hpp"
#include "skate3/assets/hud_party.hpp"
#include "skate3/assets/hud_dpo.hpp" // ==== career story ==== DpoHudScreen (contest_dpo_)
#include "skate3/assets/hud_minimap.hpp"
#include "skate3/assets/freeskate_options.hpp"
#include "park_session.hpp" // ==== skate.Park ==== the park backend (SPARK_SKATER saves)
#include "skate3/assets/jpeg.hpp"
#include "skate3/assets/phone_list.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/assets/create_skater.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/profile_save.hpp"
#include "skate3/assets/save_hooks.hpp"
#include "skate3/assets/save_components.hpp" // ==== Call Skater ==== TeamData
#include "skate3/assets/save_indicator.hpp"
#include "skate3/assets/retail_screen.hpp"
#include "skate3/assets/welcome_setup.hpp"
#include "skate3/assets/spawn_skater.hpp"
#include "skate3/assets/rx2_ui_textures.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/object_dropper.hpp"
#include "skate3/assets/replay_editor.hpp"
#include "replay_host.hpp"
#include "new_career_flow.hpp" // ==== career story ==== the pages of a new career's first start
#include "skate3/camera_sweep.hpp"
#include "../src/startup_fe_sound.hpp"
#include <windows.h>
#include <Xinput.h>
#include <algorithm>
#include <array>
#include <bit>
#include <span>
#include <chrono>
#include <cmath>
#include <deque>
#include <cctype>
#include <cstdlib>
#include <thread>
#include <filesystem>
#include <fstream>
#include "skate3/assets/native_unlock_save.hpp"
#include "../src/mixmap_runtime.hpp"
#include "../src/rwac/fe_hud.hpp"
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace skate3::viewer::host {

// Looks next to the request first, then up to eight parents of the executable.
inline std::filesystem::path resolve_demo_asset(const std::filesystem::path& requested) {
    if (skate3::io::exists(requested)) return std::filesystem::absolute(requested);
    std::array<wchar_t, 32768> exe{};
    const DWORD length=GetModuleFileNameW(nullptr,exe.data(),static_cast<DWORD>(exe.size()));
    if(length && length<exe.size()) {
        auto dir=std::filesystem::path(std::wstring(exe.data(),length)).parent_path();
        for(unsigned depth=0;depth<8&&!dir.empty();++depth,dir=dir.parent_path()) {
            const auto candidate=dir/requested;
            if(skate3::io::exists(candidate)) return candidate;
        }
    }
    return requested;
}

// ==== retail direct ==== the cache the game builds from the player's db.big / miscload.big at start (tools/retail_cache: the host
// sets this once skate3::retail_cache::ensure returned), and the Free Play roster in it (db.big characters_marquee; the converted
// private/menu/freeplay-roster.txt only when there is no cache).
inline std::filesystem::path& retail_cache_root() { static std::filesystem::path root; return root; }
inline std::filesystem::path freeplay_roster_path() {
    if (const auto& root = retail_cache_root(); !root.empty() && skate3::io::exists(root / "freeplay-roster.txt")) return root / "freeplay-roster.txt";
    return resolve_demo_asset("private/menu/freeplay-roster.txt");
}

struct PauseMenuOptions {
    std::filesystem::path exe_image;                // Legacy explicit mapped image override
    std::shared_ptr<const std::vector<std::uint8_t>> retail_executable;
    std::string crossbar_mode="Career";
    assets::CrossbarProgression career_progress;
    bool mission_entries=false;
    bool trace_screens=false; // ==== pause submenus ==== log the submenu movies' trace() output (--menu-trace)
    assets::GameSettings settings; // ==== pause submenus ==== the profile settings block (carried across district reloads)
    bool goofy=false;              // ==== pause submenus ==== the player's stance (--camera-goofy): gesture art mirroring
    std::string map_stem;          // ==== pause submenus ==== the loaded map (e.g. IndustrialSkatePark): Save Park's park
    bool setup_resources=false; // Explicit startup/setup host only; no gameplay reload overhead.
    bool boot_screens=false; // ==== startup sequence ==== load bootflow/esrb and bootflow/pressstart (main.cpp's boot before play)
    bool new_career=false; // ==== career story ==== load the pages of a new career's first start (new_career_flow.hpp)
    bool all_skaters=false; // Explicit content inspection only; never normal new-profile admission.
    std::vector<std::string> unlocked_skater_recipes; // Profile producer supplies genuine later unlocks; empty starts from native seeds.
    std::optional<std::filesystem::path> game_big_dir;
    std::filesystem::path decoded_fe_audio;
    float audio_volume=1.f;
    bool mute_audio=false;
};

// Gates come from native Observatory reward references, never NPC spawn lists.
inline std::vector<std::string> completion_character_unlocks(const std::filesystem::path& path,const std::set<std::string>& completed){
    skate3::io::ifstream input(path);std::set<std::string> earned;
    for(std::string line;std::getline(input,line);){
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        const auto split=line.find('|');
        if(split==std::string::npos||split==0||split+1==line.size())throw std::runtime_error("Invalid original character reward gate");
        if(completed.contains(line.substr(0,split)))earned.insert(line.substr(split+1));
    }
    return {earned.begin(),earned.end()};
}

// The roster recipes the profile has unlocked (CHARACTERS records of its UnlockablesBackEnd chunk) and, with `dlc`, the ones a
// mounted DLC pack grants: UnlockablesBackEnd::LoadUnlocksFromFiles 0x82505220 reads data\unlocks\*.unlock from every device
// (Time is Money's unlckall_attrib.unlock lists 36 roster recipes) and IsUnlocked 0x82503AE0 (fromDLC 1) admits them, as the
// park editor's catalogue and the Profile screen already do here (assets::CasSources::dlc_granted).
inline std::vector<std::string> saved_character_unlocks(const assets::NativeUnlockChunk& chunk,const std::filesystem::path& roster,
                                                        const assets::CasSources* dlc=nullptr){
    skate3::io::ifstream input(roster);std::set<std::string> names;
    for(std::string line;std::getline(input,line);){
        std::istringstream row(line);std::string group,recipe;
        if(!std::getline(row,group,'|')||!std::getline(row,recipe,'|'))continue;
        const auto id=assets::native_unlock_name_hash(recipe);
        if(chunk.contains(assets::unlock_characters,id)||(dlc&&dlc->dlc_granted(assets::unlock_characters,id)))names.insert(recipe);
    }
    return {names.begin(),names.end()};
}

// ==== startup sequence ==== one boot screen movie (bootflow/esrb, bootflow/pressstart) run as the FE ScreenManager runs it
// (RetailScreen: OnLoaded, intro, IntroComplete); the boot host (main.cpp) sends its SetState values and closes it (the outro).
class BootScreen : public assets::RetailScreen {
public:
    BootScreen(std::shared_ptr<const assets::AptMovieContext> movie, std::string name) : RetailScreen(std::move(movie), std::move(name), {}) {}
    void send_state(int state) { set_state(state); }
protected:
    bool on_input(assets::FeInput) override { return false; } // the boot host reads the pad itself
};
// ==== startup sequence ==== the loading tag alone over the boot's and a challenge's black screens (ScreenManager EnableLoadingTag(true)
// = autosave.Load_EnableTag(true): the control's loadtag.SetLoadingVisible(true)), as the loading screen plays it.
class BootWheel final : public assets::AptHost {
public:
    explicit BootWheel(std::shared_ptr<const assets::AptMovieContext> context) : context_(std::move(context)) {
        player_ = std::make_unique<assets::AptPlayer>(context_, this);
        const assets::AptValue tag = player_->variable(player_->root(), "loadtag");
        const assets::AptValue args[] = {assets::AptValue::of(true)};
        player_->call_method(tag, "SetLoadingVisible", args);
        player_->flush_actions();
    }
    void update(double seconds) {
        const double step = std::max(1u, player_->milliseconds_per_frame()) / 1000.0;
        clock_ += seconds;
        for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
    }
    void render(std::vector<render::UiVertex>& vertices, std::vector<render::UiBatch>& batches) const { player_->render(vertices, batches); }
    assets::AptValue global(std::string_view name) override {
        if (name == "Screen_EdgeOffset") return assets::AptValue::of(assets::apt_screen_edge_offset());
        for (const char* object : {"ScreenManager", "Game", "Audio"}) if (name == object) return assets::AptValue::path("_global." + std::string(name));
        return {};
    }
    assets::AptValue invoke(const assets::AptValue&, std::string_view method, std::span<const assets::AptValue>) override {
        if (method == "GetPlatform") return assets::AptValue::path("_global.Platform_XBOX360"); // the control's Xbox 360 wheel
        return {};
    }
private:
    std::shared_ptr<const assets::AptMovieContext> context_;
    std::unique_ptr<assets::AptPlayer> player_;
    double clock_ = 0;
};

class PauseMenuHost {
public:
    // A native Sk8::FE::GlobalFEPlaySound cue (one 32-bit half of its `fe` record key, see fe_sound_by_hash), played
    // through the sk8_menu bank on the next frame, e.g. the session marker's cellphone_place_marker 0xB91C828F.
    // ==== music ==== the music system behind the Music Player screen (set by the gameplay host; empty = settings only).
    assets::MusicPlayerBackend music_backend;
    // ==== music ==== Chyron::Display (the now-playing popup), strings as "#literal" text.
    void show_now_playing(const std::u16string& title,const std::u16string& artist,const std::u16string& album){
        if(chyron){chyron->display(title,artist,album);std::cout<<"CHYRON display (state "<<static_cast<int>(chyron->state())<<")"<<std::endl;}}
    void queue_fe_sound(std::uint32_t hash){char b[24];std::snprintf(b,sizeof b,"FE sound 0x%08X",hash);native_sounds_.emplace_back(b);}
    // ==== startup sequence ==== an fe sound record by name (e.g. titlescreen_start), through the FE sound queue
    void queue_fe_record(std::string_view record){std::string cue="FE_SOUND_";for(const char c:record)cue+=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));native_sounds_.push_back(std::move(cue));}
    // ==== startup sequence ==== the boot screens (PauseMenuOptions::boot_screens; null when not loaded) and the black screen
    // they are drawn on, over everything but a movie (the game's world and HUD are not shown during the boot)
    BootScreen* boot_screen(bool press_start)const{return press_start?boot_press_.get():boot_legal_.get();}
    BootScreen* boot_language()const{return boot_language_.get();}       // FE state 47 (languages/languageselect)
    assets::ChoicePopup* boot_warning()const{return boot_warning_.get();} // popup template 0x17 (popup/save_warning)
    assets::ChoicePopup* boot_scan()const{return boot_scan_.get();}       // the DLC scan's popup (sk8popup, ID_DLC_REGISTERING)
    void set_boot_wheel(bool on){boot_wheel_on_=on;}                      // EnableLoadingTag: the blue loading wheel, bottom right
    void set_boot_black(bool on){boot_black_=on;}
    bool boot_black()const{return boot_black_;}
    // ==== career story ==== a new career's pages (PauseMenuOptions::new_career; drawn, and given the pad, while the boot's black is up)
    // and the two pictures of the camera question's films, which main.cpp plays
    NewCareerFlow* new_career_flow()const{return new_career_.get();}
    const std::optional<std::array<std::uint32_t,2>>& camera_preview_slots()const{return camera_preview_slots_;}
    void show_camera_previews(bool on){camera_previews_=on;}
    // Returns null when no core_menu movie is available (the host runs without a menu).
    static std::unique_ptr<PauseMenuHost> load(PauseMenuOptions o) {
        auto big_dir = o.game_big_dir.value_or(resolve_demo_asset("private/game-data/big/fedata.big").parent_path());
        if (!o.game_big_dir && !skate3::io::is_regular_file(big_dir / "fedata.big"))
            big_dir = resolve_demo_asset("../data/big/fedata.big").parent_path();
        // No --game-data and neither of those layouts: the game data wherever this tree keeps it (assets::find_cas_game_file: the
        // playtest's game_data, "skate 3 data/game/data" up the tree), so a host opened with default options (the UI tests) finds it.
        if (!o.game_big_dir && !skate3::io::is_regular_file(big_dir / "fedata.big"))
            if (const auto found = assets::find_cas_game_file("big/fedata.big"); !found.empty()) big_dir = found.parent_path();
        if (!skate3::io::is_regular_file(big_dir / "fedata.big")) return {};
        const assets::RetailFrontendFiles frontend_files(big_dir);
        if (!frontend_files.contains("data/fe/source/screens/main/core_menu.apt")) return {};
        auto host=std::unique_ptr<PauseMenuHost>(new PauseMenuHost);
        host->db_path_ = big_dir / "db.big";
        host->build(o, frontend_files);
        return host;
    }

    const assets::ProfileProgression& career_progression() {
        if (!career_progression_) career_progression_ = assets::ProfileProgression::load(db_path_);
        return *career_progression_;
    }
    assets::WelcomeSetupScreen* welcome_setup_screen() const {return welcome_setup.get();}
    assets::WelcomeSetupModel& welcome_setup_model() {return welcome_model;}
    void upload(DebugViewer& viewer) const {
        viewer.upload_ui_textures(pause_textures);
        for(auto& s:map_photo_slots_)s.name.clear(); // ==== challenge map panel ==== the photo slots are blank again
    }
    std::size_t texture_count() const { return pause_textures.size(); }
    // ==== skate.Park ==== the ribbon labels' font (cFont, 0x82809168 by fe_fonts FileName) and text (LocalizerManager::FormatString):
    // the FE font loaded below by its family / AptName (bmpFont metrics, atlas slot in this table, fe_fonts layout), and a label's
    // localised string (nullopt when the key is missing).
    // ==== career story ==== for the magazine picture (magazine_cover.hpp): the pixels of a named FE image, the player's
    // team logo image name ("" when none), and the native font of a text layer (TU3 827E41C0: word1 2 = futuraoverprint,
    // else futuraheavy; 3 = the debug font, which the port does not have: futuraheavy stands in).
    const assets::SkateTexture* fe_image_pixels(std::string_view name)const{const auto* binding=fe_image(name);return binding?ui_texture(binding->slot):nullptr;}
    std::string player_team_logo(){return team_logo(0,"own");} // (with any name: without one it is the red side of a challenge that names no teams)
    const assets::AptFontBinding* magazine_font(std::uint32_t word1)const{
        const auto bank=pause_fonts.find(word1==2?"Futura Overprint":"Futura Std Medium");
        if(bank==pause_fonts.end())return nullptr;
        for(const auto& [alias,binding]:pause_fonts)if(binding.native_layout&&binding.atlas.slot==bank->second.atlas.slot)return &binding;
        return &bank->second;}
    // The CPU copy of a UI texture (a font atlas, a team logo ...): for pictures the host composes itself.
    const assets::SkateTexture* ui_texture(std::uint32_t slot) const { return slot<pause_textures.size()?&pause_textures[slot]:nullptr; }
    const assets::AptFontBinding* fe_font(std::string_view name) const { const auto it=pause_fonts.find(std::string(name)); return it==pause_fonts.end()?nullptr:&it->second; }
    std::optional<std::u16string> localize(std::string_view key) const { return pause_localization?pause_localization->find(key):std::nullopt; }
    // A texture for world passes that share the APT table (visual-indicator ribbons); by name, added once. If this
    // extends an already-uploaded table, the caller must upload the changed table before drawing it.
    std::uint32_t add_texture(assets::SkateTexture texture) {
        for (std::size_t i = 0; i < pause_textures.size(); ++i) if (pause_textures[i].name == texture.name) return static_cast<std::uint32_t>(i);
        pause_textures.push_back(std::move(texture));
        return static_cast<std::uint32_t>(pause_textures.size() - 1);
    }
    bool same_ui_textures(const PauseMenuHost& other) const {
        if(pause_textures.size()!=other.pause_textures.size())return false;
        for(std::size_t i=0;i<pause_textures.size();++i){const auto& a=pause_textures[i];const auto& b=other.pause_textures[i];
            if(a.name!=b.name||a.width!=b.width||a.height!=b.height||a.rgba!=b.rgba)return false;
        }
        return true;
    }
    assets::TrickDisplayScreen* trick_display_screen()const{return trick_display.get();}
    assets::HudCentralScreen* hud_central_screen()const{return hud_central.get();}
    assets::KilledItScreen* killed_it_screen()const{return killed_it_.get();} // ==== career chain ==== KilledItHUD (screens/challenge/killedit)
    assets::KilledItScreen* owned_it_screen()const{return owned_it_.get();}   // ==== career story ==== OwnedItHUD (screens/challenge/ownthespot)
    assets::KilledItScreen* photo_treatment_screen()const{return photo_treatment_.get();} // ==== career story ==== hudComponents/phototreatment
    // ==== career story ==== the story's map tutorial (Events type 68 ShowMapTutorial -> FE state 71 FrontEndState_MapTutorial ->
    // screen 99 FMV_tutorial_map = tutorial_videos/map_tutorial, RECOVERED in menu-tutorial-tsm-report.md): a timed Challenge Map
    // walkthrough with no input (its UpdateInput is empty); it ends at ScreenManager.OutroComplete (frame 1395). False: no movie.
    bool start_map_tutorial(){if(!map_tutorial_)return false;map_tutorial_->show();map_tutorial_on_=true;map_tutorial_seconds_=0.;
        std::cout<<"MAP_TUTORIAL started (tutorial_videos/map_tutorial SetState 0, 1)"<<std::endl;return true;}
    bool map_tutorial_running()const{return map_tutorial_on_;}
    // ==== career chain ==== the running challenge's tutorial callout: its text (nullopt = none) and the name of its picture
    void set_callout(const std::optional<std::string>& text,const std::string& picture){
        if(!hud_tutorial_)return;
        if(picture!=callout_picture_){callout_picture_=picture;callout_inputs_=sound_db?assets::trick_inputs(*sound_db,picture):assets::TrickInputs{};}
        hud_tutorial_->regular_stance=!goofy_;
        hud_tutorial_->set(text,callout_inputs_);}
    // ==== missions ==== the end-of-challenge screen (hudComponents/endchallenge_small).
    // A loss opens hudComponents/challengefailed_small instead (FrontEndState_EndChallengeOptions screens 42 / 45; same
    // Mission natives, ID_CHALLENGE_FAILED_COMMENT0..4).
    // `tables`: the graph's results tables; a WIN with at least two rows opens the standings screen (TU3
    // FrontEndState_EndChallengeOptions::OnEnter 825F0CE8: screen 33 hudComponents/endchallengeoptions), which holds the buttons.
    // `throwdown` 1 (a 1-Up) / 2 (S.K.A.T.E.): the result is challenge/throwdownresults (screen 24), won or lost.
    // `photos` >= 0: the photo picker challenge/photoselect (screen 89) with that many shots (FrontEnd.OpenPhotoSelection).
    // `teams`: a team challenge's result, hudComponents/endchallenge_teams (screen 35: TU3 opens it for every dialog of a team
    // activity, won or lost, a round's or the final one). `lit`: the script has locked the presentation, the world behind the page is blurred.
    bool open_end_challenge(std::vector<assets::EndMissionOption> slots,bool won,bool killed_it,std::vector<assets::EndChallengeTable> tables={},int throwdown=0,int photos=-1,
                            std::optional<assets::EndChallengeTeams> teams=std::nullopt,bool lit=true){
        if(photos<0&&end_photo_&&end_photo_->is_open()){end_photo_->close();magazine_wait_=false;} // (a photo that is no cover: its end page takes the picker's place)
        const std::string_view sound=photos<0?assets::end_page_sound(won,tables,teams):std::string_view{};
        auto* screen=won?end_challenge_.get():end_failed_.get();
        if(teams&&end_teams_){screen=end_teams_.get();end_teams_->set_team_results(std::move(*teams));}
        else if(photos>=0&&end_photo_){screen=end_photo_.get();end_photo_->set_photo_selection(photos,photos>=2,magazine_state_);
            photo_slots_=slots;photo_won_=won;magazine_wait_=false;magazine_capture_=false;}
        else if(throwdown&&end_throwdown_&&!tables.empty()){screen=end_throwdown_.get();end_throwdown_->set_tables(std::move(tables));end_throwdown_->set_throwdown(throwdown);}
        else if(won&&end_table_&&!tables.empty()&&tables.front().rows.size()>=2){screen=end_table_.get();end_table_->set_tables(std::move(tables));}
        if(!screen)return false;
        end_lit_=lit;
        if(hud_central)hud_central->hide_all(); // EndChallengeOptions::OnEnter 825F0CE8 clears the central HUD (SetState 5)
        if(!sound.empty())queue_fe_record(sound);
        screen->units=settings_.units;
        screen->setup(std::move(slots),won,killed_it);screen->open();return true;}
    assets::EndChallengeScreen* open_end_screen()const{
        if(end_challenge_&&end_challenge_->is_open())return end_challenge_.get();
        if(end_table_&&end_table_->is_open())return end_table_.get();
        if(end_throwdown_&&end_throwdown_->is_open())return end_throwdown_.get();
        if(end_photo_&&end_photo_->is_open())return end_photo_.get();
        if(end_magazine_&&end_magazine_->is_open())return end_magazine_.get();
        if(end_teams_&&end_teams_->is_open())return end_teams_.get();
        if(end_failed_&&end_failed_->is_open())return end_failed_.get();return nullptr;}
    // ==== peds ==== Sk8::FE::ChaseArrowMan (Render 825E2B80, the HUD pass): the arrows over the pedestrians angry at the player, screen
    // sprites the gameplay host places each frame. (x, y): the anchor in UI NDC (y down); `size`: the 64 px quad's side in NDC y units;
    // `angle`: radians the sprite turns about the anchor (0 on screen; off screen it points at the pedestrian); `aspect` width / height.
    struct ChaseArrowSprite { float x = 0.f, y = 0.f, size = 0.f, angle = 0.f, aspect = 16.f / 9.f; std::uint32_t texture = 0; };
    void set_chase_arrows(std::vector<ChaseArrowSprite> sprites){chase_arrows_=std::move(sprites);}
    std::vector<ChaseArrowSprite> chase_arrows_;
    bool end_challenge_active()const{return open_end_screen()!=nullptr;}
    bool take_final_standings(){return end_table_&&end_table_->take_final_shown();} // ==== career story ==== a round's results page has turned to the final standings
    bool presentation_locked()const{return presentation_lock_;} // ==== challenge result ==== Progression.LockForPresentation: the game is paused
    bool presentation_lock_=false,end_lit_=true;
    // ==== Party Play ==== the versus results (challenge/throwdownresults): rows, letters / ranks and the party's end options.
    bool open_throwdown_results(std::vector<assets::EndMissionOption> slots,int type,std::string title,std::vector<assets::ThrowdownRow> rows,bool won){
        if(!throwdown_results_)return false;throwdown_results_->setup(std::move(slots),type,std::move(title),std::move(rows),won);
        if(throwdown_results_->is_open())throwdown_results_->close();throwdown_results_->open();
        {char* e=nullptr;std::size_t n=0;const bool trace=_dupenv_s(&e,&n,"SKATE3_TRACE_THROWDOWN")==0&&e;std::free(e);
         if(trace&&throwdown_results_->player()){ // test aid: the letter strips' frames / labels after FillData
            std::function<void(const assets::AptInstance&,int)> walk=[&](const assets::AptInstance& i,int depth){
                if(i.name().starts_with("mcSkate")||i.name().starts_with("mc1Up")||i.name().starts_with("mcStrip")){
                    std::string labels;for(const char* l:{"0","1","2","3","4","5","empty","skate","1up"})if(const auto f=i.frame_of_label(l))labels+=std::string(" ")+l+"="+std::to_string(*f);
                    std::cerr<<"THROWDOWN clip "<<i.name()<<" frame "<<i.current_frame()<<"/"<<i.frame_count()<<" labels"<<labels<<std::endl;}
                if(depth<8)i.for_each_child([&](const assets::AptInstance& c){walk(c,depth+1);});};
            walk(throwdown_results_->player()->root(),0);}}
        return true;}
    bool throwdown_results_active()const{return throwdown_results_&&throwdown_results_->is_open();}
    std::optional<assets::EndMissionOption> throwdown_results_input(assets::FeInput input){
        if(!throwdown_results_active())return std::nullopt;
        if(throwdown_results_->input(input)){throwdown_results_->close();return throwdown_results_->take_choice();}
        return std::nullopt;}
    assets::ThrowdownResultsScreen* throwdown_results()const{return throwdown_results_.get();}
    // ==== career story ==== the profile's teammates' names in roster order (TeamData member record t - 1 is teammate t's
    // name, TU3 8255A038); empty without a team in the save.
    std::vector<std::string> teammate_names(){
        std::vector<std::string> out;
        try{auto& profile=profile_save();
            if(const auto* t=profile.leaf(assets::save_tag::career_group,assets::kSaveTeamDataTag)){
                const auto team=assets::decode_save_team_data(*t);
                int active=0;for(const auto& member:team.members)active+=member.active?1:0; // GetNumActiveMembers 827CAEE8 (the player counts)
                for(int i=0;i+1<active;++i)out.push_back(assets::SaveTeamData::text(team.members[static_cast<std::size_t>(i)].name));}}
        catch(const std::exception&){}
        // Test hook (hidden runs cannot type in the name popup): SKATE3_TEST_TEAMMATE_NAMES=a,b names the unnamed teammates.
        {char* test=nullptr;std::size_t test_size=0;
            if(_dupenv_s(&test,&test_size,"SKATE3_TEST_TEAMMATE_NAMES")==0&&test&&*test){
                std::string_view rest(test);
                for(auto& name:out){const auto comma=rest.find(',');if(name.empty())name=std::string(rest.substr(0,comma));if(comma==std::string_view::npos)break;rest.remove_prefix(comma+1);}}
            std::free(test);}
        return out;}
    // ==== career story ==== teammate 1..4's name into TeamData member record t - 1: Edit Skaters' Change Name (826522A0) and the name typed on
    // the New Teammate page (state 66 OnUpdate 8264F750), both only when it differs.
    static void name_teammate(int t,const std::string& name){
        using namespace assets;
        auto& profile=profile_save();
        if(t<1||t>4||profile.path().empty())return;
        try{
            auto& leaf=profile.ensure_component(save_tag::career_group,kSaveTeamDataTag,8);
            auto team=std::make_unique<SaveTeamData>(leaf.tuples.empty()?SaveTeamData{}:decode_save_team_data(leaf));
            auto& record=team->members[static_cast<std::size_t>(t-1)].name;
            if(SaveTeamData::text(record)==name)return;
            SaveTeamData::set_text(record,name);
            encode_save_team_data(*team,leaf);profile.mark_dirty();profile.write();
            std::cout<<"CAREER_TEAM teammate "<<t<<" named '"<<name<<"' (TeamData member record "<<t-1<<")"<<std::endl;
        }catch(const std::exception& error){std::cout<<"CAREER_TEAM teammate "<<t<<" name not written: "<<error.what()<<std::endl;}}
    // ==== career story ==== the photo picker's shot (0-based) while it is open: the held photo scene shows that shot.
    // (also while the magazine page of that photo is up: the held scene stays behind it)
    std::optional<int> photo_index()const{return end_photo_&&(end_photo_->is_open()||magazine_open())?std::optional<int>(end_photo_->photo_index()):std::nullopt;}
    // ==== career story ==== the magazine page after the photo picker (TU3: the picker's confirm 82617FE8 pushes FE state 69
    // FrontEndState_MagazinePromo for a cover challenge). `state` = the page (the movie's SetState 0..6), -1 = the challenge
    // is no cover: the picker's A is the choice at once, and the picker stays until the end page opens
    // (open_end_challenge). With a page: A in the picker holds the choice, the host takes the
    // photo (take_magazine_capture -> a frame without UI -> the "photo:career" image), then show_magazine() swaps the
    // picker for the page; the page's A / B are the picker's option slots 0 / 1, its Y goes back to the picker (edit_magazine_photo).
    void set_magazine_page(int state){magazine_state_=state;}
    bool magazine_open()const{return end_magazine_&&end_magazine_->is_open();}
    bool magazine_waiting()const{return magazine_wait_;}
    bool take_magazine_capture(){return std::exchange(magazine_capture_,false);}
    static constexpr std::uint32_t kCareerPhotoWidth=1280,kCareerPhotoHeight=1280; // (stretched to the page clip: 560:720 .. 1280:648 crops)
    std::optional<std::uint32_t> career_photo_slot()const{return career_photo_slot_;}
    void show_magazine(){
        if(!magazine_wait_||!end_magazine_)return;
        magazine_wait_=false;
        if(end_photo_&&end_photo_->is_open())end_photo_->close();
        end_magazine_->set_magazine(magazine_state_,"photo:career");
        end_magazine_->setup(photo_slots_,photo_won_,false);end_magazine_->open();
        queue_fe_sound(0x93A305B8u); // the page appears (FrontEndState_MagazinePromo update 8264E778, phase 2 -> 3)
        std::cout<<"MISSION_END_SCREEN magazine page "<<magazine_state_<<std::endl;}
    void edit_magazine_photo(){ // the page's Y (8264EA88 -> 8264E9E8): the picker again, as it was left
        if(!end_magazine_||!end_magazine_->ready()||!end_photo_)return;
        end_magazine_->close();end_photo_->open();queue_fe_sound(0xC23E714Fu);
        std::cout<<"MISSION_END_SCREEN the photo again"<<std::endl;}
    // ==== career chain ==== the rewards overlay (screens/unlock/unlockoverlay, FERewardSummary) after the result screen's Continue.
    bool open_reward_summary(const assets::RewardSummaryModel& model){if(!reward_summary_)return false;reward_summary_->setup(model);reward_summary_->open();return true;}
    bool reward_summary_active()const{return reward_summary_&&reward_summary_->is_open();}
    // A pad input for the open rewards overlay; true once it closes.
    bool reward_summary_input(assets::FeInput input){
        if(!reward_summary_active())return false;reward_summary_->input(input);
        if(reward_summary_->done()){reward_summary_->close();return true;}return false;}
    assets::RewardSummaryScreen* reward_summary()const{return reward_summary_.get();}
    // ==== career story ==== the milestone unlock screen (FE state 65): opened after the rewards overlay when the progression
    // saved rewards to show; A pages it and closes it after the last page (true then).
    bool open_milestone_unlock(const assets::MilestoneUnlockModel& model){if(!milestone_unlock_||model.names.empty())return false;milestone_unlock_->setup(model);milestone_unlock_->open();return true;}
    bool milestone_unlock_active()const{return milestone_unlock_&&milestone_unlock_->is_open();}
    bool milestone_unlock_input(assets::FeInput input){
        if(!milestone_unlock_active())return false;milestone_unlock_->input(input);
        if(milestone_unlock_->done()){milestone_unlock_->close();return true;}return false;}
    assets::MilestoneUnlockScreen* milestone_unlock()const{return milestone_unlock_.get();}
    // ==== career story ==== the teammate unlock screen (FE state 66), after the milestone pages; A on any row leaves (true then). `named`: it is
    // back after Customize Teammate or Preset Skaters, so A runs the row at once (no keyboard).
    bool open_teammate_unlock(assets::TeammateUnlockModel model,bool named=false){
        if(!teammate_unlock_)return false;
        if(team_){model.team_name=team_->team_name();model.logo_asset=team_->logo_asset();}
        teammate_index_=model.index;teammate_named_=teammate_row_ran_=named;teammate_name_.reset();
        teammate_unlock_->setup(std::move(model));teammate_unlock_->open();return true;}
    int teammate_chosen_row()const{return teammate_unlock_?teammate_unlock_->chosen():-1;} // 0 Customize, 1 Preset Skaters, 2 Continue
    int teammate_index()const{return teammate_index_;}
    // ==== career story ==== Preset Skaters: ImportSkater (FE 68) over the game; teammate_presets_open is false once the list has left (Yes on a
    // preset, or B), then take_teammate_preset gives the chosen one (0..9)
    bool open_teammate_presets(){
        if(!import_skater_)return false;
        teammate_preset_.reset();
        teammate_presets_=pause_fe->open_screen_alone("ImportSkater");
        if(teammate_presets_)ask_preset("ID_CONFIRM_USE_PRESET",[this](int preset){teammate_preset_=preset;});
        return teammate_presets_;}
    bool teammate_presets_open()const{return teammate_presets_&&import_skater_&&import_skater_->is_open();}
    // each frame while the list is open: leaving it goes back to the game (pop_to_world lasts one input), not the pause menu
    void keep_presets_over_world(){if(teammate_presets_open())pause_fe->pop_to_world();}
    bool teammate_presets_running()const{return teammate_presets_;}
    std::optional<int> take_teammate_preset(){teammate_presets_=false;return std::exchange(teammate_preset_,std::nullopt);}
    // The list's A asks first (popups 291 / 293: No is marked, B does nothing); Yes leaves the list as B does.
    void ask_preset(const char* question,std::function<void(int)> taken){
        import_skater_->chosen=[this,question,taken=std::move(taken)](int preset){
            const auto take=[this,taken,preset]{if(pause_fe->current_screen()==import_skater_.get())pause_fe->input(assets::FeInput::back);taken(preset);};
            if(has_park_popup())show_park_popup(question,{"ID_COMMON_NO","ID_COMMON_YES"},0,[take](int i){if(i==1)take();});
            else deferred_.push_back(take);};}
    bool teammate_unlock_active()const{return teammate_unlock_&&teammate_unlock_->is_open();}
    // A result or reward page is up. Each is an FE state of its own: Start opens no pause menu over it, Back no replay editor (825EB998).
    bool result_or_reward_active()const{return end_challenge_active()||throwdown_results_active()||reward_summary_active()||milestone_unlock_active()||teammate_unlock_active();}
    // TU3 OnMenuSelect 8264FB90: every row, Continue too, first asks the teammate's name with the keyboard (the entry popup,
    // text_entry framework); the row runs once a name is accepted (HOST: every row continues), B on the keyboard stays on the
    // menu. teammate_name_prompt off (scripted hidden runs): the row runs at once and no name is written.
    bool teammate_name_prompt=true;
    bool teammate_unlock_input(assets::FeInput input){
        if(!teammate_unlock_active())return false;
        if(name_entry_&&name_entry_->is_open()){ // the keyboard owns the pad: A accepts, B cancels (teammate_unlock_poll runs the row)
            if(name_entry_->input(input))name_entry_->close();
            return false;
        }else if(input==assets::FeInput::select&&teammate_name_prompt&&!teammate_named_&&team_
                 &&team_->open_new_teammate_name_entry([this](const std::string& name){teammate_name_=name;teammate_named_=true;}))return false;
        teammate_unlock_->input(input);
        if(teammate_unlock_->done()){teammate_unlock_->close();return true;}return false;}
    // Each frame while the screen is open: once a name was accepted and the keyboard has left, the chosen row runs (TU3 OnUpdate
    // 8264F750: +132 "row ready"). True when the screen closed.
    bool teammate_unlock_poll(){
        if(!teammate_unlock_active()||!teammate_named_||teammate_row_ran_)return false;
        if(name_entry_&&name_entry_->is_open()){if(name_entry_->entering())return false;name_entry_->close();}
        teammate_row_ran_=true;teammate_unlock_->input(assets::FeInput::select);
        if(teammate_unlock_->done()){teammate_unlock_->close();return true;}return false;}
    // The name typed for the teammate the screen was showing (his index 1..4), once.
    std::optional<std::pair<int,std::string>> take_teammate_name(){
        if(!teammate_name_)return std::nullopt;
        auto out=std::make_pair(teammate_index_,std::move(*teammate_name_));teammate_name_.reset();return out;}
    assets::TeammateUnlockScreen* teammate_unlock()const{return teammate_unlock_.get();}
    assets::HudTimerScreen* hud_timer_screen()const{return hud_timer_.get();}
    assets::HudCountdownScreen* hud_countdown_screen()const{return hud_countdown_.get();} // ==== Party Play ==== 3-2-1-GO
    assets::HudSpotFoundScreen* hud_spotfound_screen()const{return hud_spotfound_.get();} // ==== Party Play ==== the spot intro's event banner
    assets::HudLeaderboardScreen* hud_leaderboard_screen()const{return hud_leaderboard_.get();} // ==== Party Play ==== leaderboard
    assets::HudAbdScreen* hud_abd_screen()const{return hud_abd_.get();} // ==== Party Play ==== S.K.A.T.E.'s already-been-done / set / copy column
    assets::HudThrowMesScreen* hud_throwmes_screen()const{return hud_throwmes_.get();} // ==== Party Play ==== S.K.A.T.E. / 1-Up letters
    assets::HudDpoScreen* hud_dpo_screen()const{return hud_dpo_.get();} // ==== Party Play ==== 1-Up's score to beat, Session Spot's score
    assets::HudMiniMapScreen* hud_minimap_screen()const{return hud_minimap_.get();} // ==== career story ==== the round minimap
    assets::HudHomScoringScreen* hud_homscoring_screen()const{return hud_homscoring_.get();} // ==== Party Play ==== Hall of Meat's bail score
    // ==== Party Play ==== HUD2.Show('main', TrickDisplayHUD, on): S.K.A.T.E. hides the trick display (trick text, score, multiplier)
    // for the whole game; its movie neither updates nor draws while hidden (the component's update stops, research/PARTY_PLAY.md 14)
    void set_trick_display_hidden(bool hidden){trick_display_hidden_=hidden;}
    // ==== Party Play ==== the gFETrickGuideGestures name of a scoring_trick's first input (TrickButtonInputs Hash_03ACC9F200807B87
    // [0], 58 / 59 -> none), read from db.big at run time; "" when the trick or the field is missing
    std::string trick_gesture(std::string_view identifier){
        if(identifier.empty())return {};
        if(const auto it=trick_gestures_.find(identifier);it!=trick_gestures_.end())return it->second;
        const auto input=trick_first_input(identifier);
        const std::string out=input?assets::TrickAnalyzerHud::gesture_name(*input):std::string();
        trick_gestures_.emplace(std::string(identifier),out);
        return out;}
    // A scoring_trick's first input (TrickButtonInputs Hash_03ACC9F200807B87 [0], 58 / 59 -> 0) from db.big; nullopt when the trick or
    // the field is missing (==== retail direct ==== the trick analyzer's converted private/menu/analyzer.txt held the same values)
    std::optional<int> trick_first_input(std::string_view identifier) const{
        if(identifier.empty()||!sound_db)return std::nullopt;
        try{const auto& db=*sound_db;
            const auto* c=db.find_collection("scoring_trick",identifier);
            if(!c){std::string low(identifier);for(auto& ch:low)ch=static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));c=db.find_collection("scoring_trick",low);}
            if(c)if(const auto f=db.resolve_field(*c,0x03ACC9F200807B87ull);f&&f->value&&f->value->array&&!f->value->array->items.empty()&&f->value->array->items.front().size()>=4){
                const auto& b=f->value->array->items.front();
                const int input=static_cast<int>(std::uint32_t{b[0]}<<24|std::uint32_t{b[1]}<<16|std::uint32_t{b[2]}<<8|b[3]);
                return input==58||input==59?0:input;}
        }catch(const std::exception&){}
        return std::nullopt;}
    assets::LeaderboardHudScreen* contest_leaderboard_screen()const{return contest_leaderboard_.get();} // ==== career story ==== hud2/leaderboardhud
    assets::DpoHudScreen* contest_dpo_screen()const{return contest_dpo_.get();}                         // ==== career story ==== hud2/dpo
    // A pad input for the open end screen; the resolved choice once it is made (the screen then closes).
    std::optional<assets::EndMissionOption> end_challenge_input(assets::FeInput input){
        auto* screen=open_end_screen();if(!screen)return std::nullopt;
        if(magazine_wait_)return std::nullopt; // the photo is picked: the picker takes nothing more
        if(screen==end_magazine_.get()&&input==assets::FeInput::select)queue_fe_sound(0xEA167A71u); // FrontEndState_MagazinePromo input 8264EA88
        if(screen->input(input)){
            if(screen==end_photo_.get()){
                magazine_wait_=true;
                if(magazine_state_>=0&&end_magazine_&&career_photo_slot_){(void)screen->take_choice();magazine_capture_=true;return std::nullopt;} // the page first
                return screen->take_choice();}
            screen->close();return screen->take_choice();}
        return std::nullopt;}
    // ==== Party Play ==== the option a button would pick on the open end options (throwdown results or end challenge), unpicked.
    std::optional<assets::EndMissionOption> end_option_for(assets::FeInput input)const{
        if(throwdown_results_active())return throwdown_results_->option_for(input);
        if(const auto* screen=open_end_screen())return screen->option_for(input);
        return std::nullopt;}
    // FrontEndState_EndChallengeOptions::PlayCorrectButtonSound 825F11B0: an option is picked with its button's own sound (the photo
    // picker and the magazine page are other states).
    void end_button_sound(assets::FeInput input){
        if(const auto* screen=open_end_screen();screen&&(screen==end_photo_.get()||screen==end_magazine_.get()))return;
        queue_fe_sound(input==assets::FeInput::select?0xEA167A71u:input==assets::FeInput::back?0x4CC8B818u:0x55E36C95u);}
    // FrontEndState_EndChallengeOptions::OptionSelect 0x825F13F8 (R): Exit Party Play (16) always opens popup 0xD5 and Retry /
    // Rematch (1 / 2) popup 0xD9 when the state's +61 is set (OpenContinueRetryDialog's first argument, the graphs' "won"), both
    // WARNING / description / No, Yes (templates at 0x8302804C + 56 n); only Yes (1) runs the option (sub_825F1B08 / sub_825F1A08),
    // No closes the popup and the end options stay (the state is not popped). B does nothing (the templates' +12 is 0).
    bool open_end_popup(std::string description){
        if(!end_popup_)return false;
        end_popup_->title_id="ID_COMMON_WARNING_TITLE";end_popup_->description_id=std::move(description);
        end_popup_->options={"ID_COMMON_NO","ID_COMMON_YES"};end_popup_->default_option=0;
        end_popup_answer_.reset();
        end_popup_->chosen=[this](int i){end_popup_answer_=i==1;};
        if(end_popup_->is_open())end_popup_->close();
        if(magazine_open())queue_fe_sound(0x4CC8B818u); // (the magazine page's B, 8264EA88)
        end_popup_->open();std::cout<<"END_POPUP "<<end_popup_->description_id<<'\n';return true;}
    bool end_popup_active()const{return end_popup_&&end_popup_->is_open()&&!end_popup_answer_;}
    // A pad input for the popup; the answer (true = Yes) once it closes.
    std::optional<bool> end_popup_input(assets::FeInput input){
        if(!end_popup_active())return std::nullopt;
        if(end_popup_->input(input))end_popup_->close();
        return std::exchange(end_popup_answer_,std::nullopt);}
    // Yes: the end options leave with the chosen option (the state pops).
    void close_end_screens(){
        if(throwdown_results_active())throwdown_results_->close();
        if(auto* screen=open_end_screen())screen->close();}
    assets::HudObjectiveScreen* hud_objective_screen()const{return hud_objective.get();}
    assets::HudDistanceScreen* hud_distance_screen()const{return hud_distance.get();}
    assets::FreeSkateOptionsScreen* freeskate_options_screen()const{return freeskate_options.get();}
    assets::FreeSkateOptionsModel& freeskate_options_model(){return freeskate_model;}
    // ==== session marker ==== the LB quick menu (hud2/hudphonelist) and its model; the host opens / closes it.
    assets::PhoneListScreen* phone_list_screen()const{return phone_list.get();}
    assets::PhoneListModel& phone_list_model(){return phone_list_model_;}
    // HOST stand-in for TU3's teleport static. TU3: cMsgTeleportEffectAmount 0xFAF37902 (the hold progress 0..1, then 1.0 for
    // 3 ticks) -> VDManager handler 827A9C60 -> VDReader slot 1 (no smoothing) -> PostFX::SetNoiseParameters 827EDE58 mixes the
    // scene and a per-frame noise pass by (1 - t, t); off on the first tick without a post (research/SESSION_MARKER.md, "The noise
    // pass"). Drawn by the renderer's last FE blur pass (render::ScreenBlur::noise) while the pause menu is closed.
    void set_teleport_progress(float progress){teleport_progress=progress;}
    // PostFX::SetNoiseParameters 827EDE58, once per drawn frame: phases +0.045 / +0.06 wrapping at 4 become the f_NoiseDotP1 /
    // f_NoiseDotP2 weights (phase p in [k, k+1): k+1 - p on channel k, p - k on channel k+1, channel 3 fading into 0); f_NoiseScroll
    // = four RandomImpl values / 65536 (HOST: a 32-bit LCG in place of rw::math::RandomImpl); f_NoiseFade = (1 - t, t).
    static void noise_weights(float phase,float out[4]){
        for(int c=0;c<4;++c)out[c]=0.f;
        const int k=static_cast<int>(phase); const float f=phase-static_cast<float>(k);
        out[k&3]=1.f-f; out[(k+1)&3]=f;
    }
    void marker_noise(render::ScreenBlur& blur,float t){
        noise_phase[0]+=0.045f; noise_phase[1]+=0.06f;
        for(float& p:noise_phase) if(p>=4.f) p-=4.f;
        noise_weights(noise_phase[0],blur.noise_p1); noise_weights(noise_phase[1],blur.noise_p2);
        for(float& s:blur.noise_scroll){
            noise_seed=noise_seed*1664525u+1013904223u;
            s=static_cast<float>(noise_seed>>16)*(1.f/65536.f);
        }
        blur.noise_fade[0]=1.f-t; blur.noise_fade[1]=t;
    }
    // ==== pause submenus ==== the crossbar rows' screens (retail movies run by RetailScreen subclasses).
    bool open_screen(std::string_view row){return pause_fe->open_screen(row);}
    // The lost screen's Change Difficulty (825F13F8 case 19): FE state 45 on its Play Mode page; the result is there again after it.
    bool open_difficulty(){if(!options_)return false;options_->play_mode_only=true;return pause_fe->open_screen_over_set("GameSettings");}
    // 825C9F88: FE state 54 pushed OVER the editor (state 53), which stays open under it and is the current screen again when 54
    // pops (PopState, then the editor's SetMode(E+528)): no pause menu in between.
    bool open_quick_menu(){return quick_menu_&&(pause_fe->push_overlay("ObjectQuickMenu")||pause_fe->open_screen("ObjectQuickMenu"));}
    // ==== career chain ==== the park editor's quick menu while it is open: its submenu (0 main, 1 options, 2 colour, 3 branding, 4 style), else -1.
    int park_quick_menu_sub()const{return quick_menu_&&quick_menu_->is_open()?quick_menu_->submenu():-1;}
    // ==== skate.Park ==== set by the host each world load / once
    bool in_park_world=false;                                                                  // sub_82511168(world)
    std::function<bool(std::uint32_t unlock)> park_unlocked;                                   // a lot's Unlock (WORLDS) has been given
    const assets::AttribDatabase* park_db=nullptr;                                             // db.big + the DLC vaults (park_session::database)
    std::array<BYTE,2> pad_triggers{};                                                         // left / right trigger (0..255), set before frame()
    std::function<std::pair<std::string,std::string>(std::uint64_t)> park_world_lookup;       // template id -> (world stream, title id)
    // Save Park's images: capture a frame and hand back (screenshot JPEG <= 153600 B, 160 x 90 thumbnail JPEG <= 15360 B).
    std::function<void(std::function<void(std::vector<std::uint8_t>,std::vector<std::uint8_t>)>)> park_capture;
    // A TU3 popup (title, description, options) on popup/sk8popup; chosen(index) runs after it closes. A popup queued from another
    // popup's choice (the park editor's store flow: 0xC0 YES -> 0x26 -> 0x83 / 0x2A, remaining.md 1.6) holds open_object_dropper back
    // until it closes. wait: B cancels a cancellable popup (cancelled() after it closes); elapsed() runs once after after_ms of frames
    // while it is the shown screen (the owner's update closing it, e.g. 826EEF80 replacing 0x26 by the sign-in's error popup).
    bool has_park_popup()const{return park_popup_!=nullptr;} // ==== world spawner ==== (without it show_park_popup answers the default at once)
    void show_park_popup(std::string description,std::vector<std::string> options,int default_option,std::function<void(int)> chosen,
                         std::string title="ID_COMMON_WARNING_TITLE",assets::PopupWait wait={}){
        ++park_popups_queued_;
        deferred_.push_back([this,description=std::move(description),options=std::move(options),default_option,chosen=std::move(chosen),title=std::move(title),wait=std::move(wait)]{
            --park_popups_queued_;
            if(!park_popup_){if(chosen)chosen(default_option);return;}
            park_popup_->title_id=title;park_popup_->description_id=description;park_popup_->options=options;park_popup_->default_option=default_option;
            park_popup_->cancelable=wait.cancelable;
            // Asked in play (no screen up): play goes on after it, no pause menu (TU3: a popup over the world pops back to the world).
            const bool from_play=pause_fe->closed()||(park_popup_from_play_&&pause_fe->current_screen()==park_popup_.get()); // (or in such a one's place)
            park_popup_from_play_=from_play;
            park_popup_->chosen=[this,chosen,from_play](int i){if(from_play)pause_fe->pop_to_world();park_popup_elapsed_=nullptr;if(chosen)deferred_.push_back([chosen,i]{chosen(i);});};
            park_popup_->cancelled=[this,cancelled=wait.cancelled,from_play]{if(from_play)pause_fe->pop_to_world();park_popup_elapsed_=nullptr;if(cancelled)deferred_.push_back(cancelled);};
            park_popup_wait_ms_=wait.after_ms;park_popup_elapsed_=wait.elapsed;
            // ==== skate.Park editor ==== over the TU3 editor (FE state 53 / 55, or its quick menu) the popup is an overlay: the
            // editor's movie stays under it and is the current screen again after the choice, with no pause menu in between (TU3:
            // StateManagerFrontEnd's popup list over the state, E+52 / S+52 = 1 until the callback). So it is over every other screen (My
            // Parks, Extras, Edit Skaters): replaced by the popup, one stayed open without the pad and held the game (2026-12-24).
            // ==== Party Play ==== over the crossbar (a "#Party Play" row's confirmation) or the Challenge Map it is TU3's popup over that
            // state, which stays drawn under it and is current again after the choice.
            if(pause_fe->push_crossbar_popup("ParkPopup")){}
            else if(!pause_fe->push_overlay("ParkPopup"))pause_fe->open_screen("ParkPopup"); // (no screen up: from play)
            std::cout<<"PARK_POPUP "<<description<<(wait.cancelable?" (B cancels)":"")<<'\n';
        });
    }
    // ==== career story ==== the note after a Skate School lesson; `closed` runs once A has taken it away, and play goes on.
    void show_challenge_101(std::string description,std::function<void()> closed){
        deferred_.push_back([this,description=std::move(description),closed=std::move(closed)]{
            if(!challenge_101_){closed();return;}
            challenge_101_->description_id=description;
            challenge_101_->closed=[this,closed]{pause_fe->pop_to_world();deferred_.push_back(closed);};
            pause_fe->open_screen("Challenge101");
            std::cout<<"CHALLENGE_101 "<<description<<'\n';
        });
    }
    // ==== Party Play ==== a "#Party Play" crossbar row's confirmation (RECOVERED, research/PARTY_PLAY.md section 13): Exit Party Play
    // (row 48, 0x8261C5AC) opens WARNING / ID_QUIT_GAME_MESSAGE_NO_DATA_LOSS, Restart Challenge (row 6, 0x8261C0E4) popup 0x10C WARNING /
    // ID_OPTIONS_MENU_RETRY_CHALLENGE, both No / Yes over the crossbar. No closes the popup and the crossbar is back (B does nothing); Yes (option
    // 1) runs the row's action and then sub_8261AFA0 unpauses and pops the crossbar: here the front end closes, then `yes` runs.
    void confirm_crossbar_row(std::string description,std::function<void()> yes){
        show_park_popup(std::move(description),{"ID_COMMON_NO","ID_COMMON_YES"},0,[this,yes=std::move(yes)](int i){
            if(i!=1)return;
            if(pause_fe->active()&&!pause_fe->closed())pause_fe->toggle();
            if(yes)yes();});
    }
    // 0x8270A398 event 0: the duplicate-name check, then sub_82511FC0 (new file or overwrite) with TU3's popups.
    void save_park_checked(){
        const auto write=[this](std::optional<std::uint32_t> overwrite,std::vector<std::uint8_t> screenshot,std::vector<std::uint8_t> thumbnail){
            std::string error;
            const auto result=park_session::save(overwrite,std::move(screenshot),std::move(thumbnail),&error);
            if(result==park_session::SaveResult::full) // RequestSave(4) with 100 parks: [Skate.Reel browser, continue without saving]
                show_park_popup("ID_MEMCARD_MAX_SLOTS_REACHED_SKATEPARK",{"ID_SKATE_REEL_BROWSER","ID_COMMON_CONTINUE_NO_SAVE"},0,[this](int i){
                    if(i==0&&my_parks_){my_parks_->set_content(assets::CommonBrowserScreen::Content::parks);pause_fe->open_screen("CommonBrowser");}});
            else if(result==park_session::SaveResult::failed) // Sk8IFEMemcard::OnSaveFailed
                show_park_popup("ID_SAVE_FAILED_OPTIONS_DESC",{"ID_COMMON_CONTINUE_NO_SAVE"},0,{});
        };
        const auto save=[this,write](std::optional<std::uint32_t> overwrite){ // the save flow 0x827165C8: capture (state 1..2), then write
            if(!park_capture){write(overwrite,{},{});return;}
            park_capture([this,write,overwrite](std::vector<std::uint8_t> screenshot,std::vector<std::uint8_t> thumbnail){
                deferred_.push_back([write,overwrite,screenshot=std::move(screenshot),thumbnail=std::move(thumbnail)]()mutable{write(overwrite,std::move(screenshot),std::move(thumbnail));});});
        };
        const int idx=park_session::find_local_by_name(park_session::park.record.name);
        if(idx<0){save(std::nullopt);return;}
        const auto list=park_session::list_saved();
        const auto id=list[static_cast<std::size_t>(idx)].id;
        show_park_popup("ID_SKATEPARK_ALREADY_EXISTS",{"ID_COMMON_YES","ID_COMMON_NO"},0,[this,save,id](int i){ // callback 0x82709F60
            if(i!=0){pause_fe->open_screen("SavePark");return;}                                         // NO: the keyboard again
            show_park_popup("ID_MEMCARD_PROMPT_OVERWRITE_SKATEPARK",{"ID_COMMON_NO","ID_COMMON_YES"},0,[save,id](int j){ // OverwriteConfirmation 0x825237B8
                if(j==1)save(id);});
        });
    }
    std::string crossbar_mode()const{return crossbar_model->mode().key;} // carried to the next district's menu
    void set_challenge_active(bool active,bool restart=true,bool objectives=true){crossbar_model->set_challenge_active(active,restart,objectives);}
    void set_skate_park_locked(bool locked){crossbar_model->facts.skate_park_locked=locked;}
    void set_career_progress(const std::array<std::int32_t,5>& values){crossbar_model->progression.values=values;} // the panel with the board sales goal
    assets::MissionEntryModel& challenge_objectives_model(){return challenge_objectives_model_;} // what its "Challenge Objectives" page shows
    // ==== Call Skater ==== the called skaters (recipes; a teammate is its characters_marquee name teammate_0N) shown as spawned;
    // the host reads skate_with_model().chosen / dismissed. The list is rebuilt each time the screen opens (build_call_skater_rows).
    assets::SpawnSkaterModel& skate_with_model(){return called_model_;}
    void set_called_skaters(const std::vector<std::string>& recipes){
        called_=recipes;
        if(skate_with)skate_with->called=static_cast<int>(recipes.size());
        for(auto& r:called_model_.rows)r.spawned=!r.header&&std::find(recipes.begin(),recipes.end(),r.recipe)!=recipes.end();}
    assets::SkateWithScreen* skate_with_screen()const{return skate_with.get();}
    bool front_end_closed()const{return pause_fe->closed();} // no FE state pushed (a screen may still be playing its outro)
    bool in_skate_with()const{return skate_with&&skate_with->is_open()&&pause_fe->current_screen()==skate_with.get();}
    // In the character-creator set (TU3: state 62 over StateCAC's picker sub-state): the screen with row `highlight` selected,
    // no crossbar under it; it closes the front end when A / X / B leave (skate_with_screen()->left()).
    bool open_skate_with_over_set(int highlight){
        if(!skate_with)return false;
        called_model_.highlight=highlight;keep_skate_with_highlight_=true;
        const bool opened=pause_fe->open_screen_over_set("SkateWith");
        keep_skate_with_highlight_=false;
        return opened;
    }
    // The CAC slot of a teammate row (teammate_0N's characters_marquee 0xF31C8877 byte), -1 for a pro.
    int call_skater_slot(const std::string& recipe)const{const auto f=teammate_slots_.find(recipe);return f==teammate_slots_.end()?-1:f->second;}
    const std::vector<std::unique_ptr<assets::RetailScreen>>& submenus()const{return submenus_;}
    // ==== text entry ==== Every typed entry of the front end is a TextEntryPopup on popup/sk8popup over the screen that asked
    // (TU3 pushes the keyboard state 46): Extras' cheat code, Edit Skaters' team / teammate name, Save Park's name. typing() is
    // the one taking keys now (null: none); the host feeds it the window's key queue (TextEntryPopup::key). A new typed entry
    // goes in this list, not into its own key handling.
    assets::TextEntryPopup* typing()const{
        for(auto* entry:{cheat_entry_.get(),name_entry_.get(),save_park_.get(),new_career_?&new_career_->keyboard():nullptr})if(entry&&entry->entering())return entry;
        return nullptr;}
    // Extras > Enter Cheat Code: the accepted text reaches extras_screen()->on_code.
    assets::ExtrasScreen* extras_screen()const{return extras_;}
    assets::TextEntryPopup* code_entry()const{return cheat_entry_.get();}
    assets::TeamManagementScreen* team_screen()const{return team_;}
    // ==== trick guide ==== (FE state 14, research/TRICK_GUIDE.md) Learn > Trick Guide opened over the world asks main.cpp to carry
    // the window to the trick guide stage (take_trick_guide_enter; the pause stack is popped first); there open_trick_guide runs the
    // screen alone, main.cpp plays its demo() on the stage, and trick_guide_closed reports the screen backing out (back to the map).
    bool trick_guide_scene=false; // main.cpp: this host runs on the trick guide stage
    bool trick_guide_stage=false; // main.cpp: the game data holds the stage (else the screen runs over the map, no demonstration)
    bool take_trick_guide_enter(){
        if(trick_guide_scene||!trick_guide_stage||!trick_guide_||!trick_guide_->is_open())return false;
        pause_fe->toggle(); // FE pop all: the stage opens the screen again on its own
        return true;
    }
    bool open_trick_guide(){
        // a reused host's prepare_mode reopens the crossbar while the screen's close outro still plays (active()): pop it first
        if(pause_fe->active()&&!pause_fe->current_screen())pause_fe->toggle();
        trick_guide_was_open_=pause_fe->open_screen_alone("TrickGuide");return trick_guide_was_open_;}
    bool trick_guide_closed(){
        if(!trick_guide_scene||!trick_guide_||!trick_guide_was_open_||trick_guide_->is_open())return false;
        trick_guide_was_open_=false; // the screen popped to the crossbar (FadeComplete 0x82618EF0 PopState): the map keeps it up
        keep_crossbar_=pause_fe->in_crossbar(); // (Start popped the whole stack: the map opens the crossbar afresh)
        return true;
    }
    const assets::TrickGuideScreen* trick_guide()const{return trick_guide_;}
    assets::TextEntryPopup* text_entry()const{return save_park_.get();} // Save Park's name
    // Edit Skaters: the UI slots of the cards' portraits (kPortraitWidth x kPortraitHeight RGBA; member 0 the player), filled by the host.
    static constexpr std::uint32_t kPortraitWidth=128,kPortraitHeight=256,kTeamSize=5;
    std::optional<std::uint32_t> portrait_slot(int member=0)const{return portrait_slot_?std::optional(*portrait_slot_+static_cast<std::uint32_t>(member)):std::nullopt;}
    // ==== story movies ==== the movie picture's texture slot and the full-screen overlay that shows it over everything
    // (black, then the picture fitted to the screen by its aspect; HOST stand-in for FrontEndState_MoviePlayer, FE state 24)
    static constexpr std::uint32_t kMovieWidth=1280,kMovieHeight=720;
    std::optional<std::uint32_t> movie_slot()const{return movie_slot_;}
    void set_movie_overlay(bool on,float movie_aspect=16.f/9.f,float screen_aspect=16.f/9.f){
        movie_overlay_=on;movie_aspect_=movie_aspect;movie_screen_aspect_=screen_aspect;if(film_prompt_)film_prompt_->shown=false;}
    bool movie_overlay()const{return movie_overlay_;}
    // The newly pressed buttons over a story film that has run `seconds`: true = skip it. HOST: TU3 never lets five of them be skipped (82D90FC57883ACCB = 0).
    bool film_skip(WORD pressed,double seconds){
        for(const auto& [button,in]:{std::pair{XINPUT_GAMEPAD_B,assets::FeInput::back},std::pair{XINPUT_GAMEPAD_A,assets::FeInput::select},std::pair{XINPUT_GAMEPAD_START,assets::FeInput::start}})
            if((pressed&button)!=0&&film_prompt_&&film_prompt_->press(in,seconds)){queue_fe_sound(0xEA167A71u);return true;}
        return false;}
    // ==== cutscenes ==== while an in-engine cutscene plays the HUD is not drawn (TU3: the Scene takes the HUD; the menus still are)
    void set_cutscene(bool on){cutscene_=on;}
    // ==== cutscenes ==== the black screen fade (TU3 ColorFadeTransitionEffect: a full-screen colour + alpha), 0 = none. Under a story movie.
    // `white`: TU3's BLOOM_TO_WHITE transition (RunReplayNIS 0x8285ECE4 BeginTransition 6 -> presentation 0x82795428: the replay /
    // photo scenes) as a white quad (HOST: TU3 ramps the post-FX bloom); otherwise BLACK_FADE.
    void set_screen_fade(float alpha,bool white=false){screen_fade_=alpha<0.f?0.f:alpha>1.f?1.f:alpha;screen_fade_white_=white;}
    // ==== career story ==== the running challenge's own black (Managers::fade), its static outside the boundary (Managers::out_of_bounds;
    // cMsgOutOfBoundaryAmount reaches the noise pass as the teleport's does, 827A9C60) and whether a fade has taken the HUD away. The black is a
    // grade of the game's picture (827F6150): it stands under everything 2D, and a cutscene's own grade takes its place (827F3D20).
    void set_challenge_effects(float black,float grain,bool no_hud,float screen){challenge_fade_=black;challenge_grain_=grain;challenge_no_hud_=no_hud;challenge_screen_=screen;}
    bool cutscene()const{return cutscene_;}
    // ==== subtitles ==== the cutscene or film on show and how far it is ("" none); the name of a recording that begins to speak ("" it is over)
    void follow_subtitles(std::string_view scene,double seconds){if(subtitles_)subtitles_->follow(scene,seconds);}
    void say_subtitle(std::string recording){
        for(char& c:recording)c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const auto text=recording.empty()||!pause_localization?std::nullopt:pause_localization->find("SPEECH_SCRIPTED_"+recording); // 82481FE8
        if(subtitles_&&(recording.empty()||text))subtitles_->say(text?assets::fe_utf8(*text):std::string());}
    // What the running scene has on screen (assets/nis_overlay.hpp; 0: nothing). The old one closes as the new one opens.
    void set_nis_overlay(int id,const std::string& title={},const std::array<std::string,2>& teams={}){
        if(id==nis_overlay_)return;
        const auto screen=[&](int of)->assets::NisOverlayScreen*{
            const auto known=assets::nis_overlay(of);const auto at=known?nis_overlays_.find(known->movie):nis_overlays_.end();
            return at==nis_overlays_.end()?nullptr:at->second.get();};
        if(hud_spotfound_&&assets::nis_overlay_spot_found(nis_overlay_))hud_spotfound_->hide();
        if(auto* old=screen(nis_overlay_))old->close();
        nis_overlay_=id;
        if(hud_spotfound_&&assets::nis_overlay_spot_found(id))hud_spotfound_->show(title,false);
        if(auto* opened=screen(id)){opened->state=assets::nis_overlay(id)->state;opened->teams=teams;opened->open();}
    }
    std::optional<std::uint32_t> photo_backdrop_slot()const{return photo_backdrop_slot_;} // ==== skater photo ==== same size
    // ==== pause submenus ==== the profile settings block (Game Settings, Music Player, On Screen Help); main.cpp carries it
    // across reloads and applies Play Mode as --physics-mode.
    assets::GameSettings& game_settings(){return settings_;}
    // The block as the profile keeps it: the player's own Play Mode where this scene only lends another (a party's Normal, a replayed script's).
    int play_mode=0,own_play_mode=0; // main.cpp: the one in use, the player's own
    assets::GameSettings profile_settings()const{auto s=settings_;if(s.difficulty==play_mode)s.difficulty=own_play_mode;return s;}
    // ==== skate.Park ==== ParkSetup's A: the park world (WorldStream, e.g. DIST_StartPark) and template the host travels to.
    struct ParkRequest{std::string world_stream,template_name,park_file,spawn;}; // spawn: "locator:NAME" (Tutorial), else the park's own
    // ==== skate.Park editor ==== LB + B in a park; the host places / deletes (park_edit()) and reloads once it closes with changes.
    // ==== Create-A-Skater ==== (FE state 15, assets/create_skater.hpp). Edit Skaters > Edit Skater asks main.cpp to carry the
    // window to the character-creator set (take_cas_enter); there open_cas runs the screen, cas_analog feeds OnUpdate's held
    // inputs, the session (process lifetime, so it survives the set's reloads) says what to build and show, and take_cas_exit
    // reports the confirmed Finish (the record is saved).
    // ==== DLC ==== its part database is the game's own with the installed DLC packs (assets::cas_sources(), opened at the first
    // ensure_loaded; main.cpp's --dlc-dir / SKATE3_DLC_DIR / the folders cas_sources.hpp lists); without one Edit Skater does not
    // open. Its Attrib collections come from the game's db.big (assets::find_cas_game_file).
    static assets::CasSession& cas_session(){static assets::CasSession s=[]{assets::CasSession c;c.open_sources=[]{return assets::cas_sources();};return c;}();return s;}
    // ==== saves ==== the player's profile, one real SKATER.P (assets/profile_save.hpp); main.cpp opens it once (--profile-dir)
    static assets::ProfileSave& profile_save(){static assets::ProfileSave s;return s;}
    struct CasEnter{int slot;std::optional<int> preset;bool photo;}; // whose skater (CAC slot: 0 the player, 1..4 the teammates); with a preset (0..9) that one becomes it; photo: the set only takes its pictures
    std::optional<CasEnter> take_cas_enter(){return std::exchange(cas_enter_request_,std::nullopt);}
    void request_cas_enter(int slot=0,std::optional<int> preset=std::nullopt,bool photo=false){cas_enter_request_=CasEnter{slot,preset,photo||preset};}
    bool take_cas_exit(){return std::exchange(cas_exit_request_,false);}
    // Edit Skater runs as its own FE state (FrontEndState_CaC): no crossbar opens or plays its leave under it (that showed through
    // the createskater intro whenever the set loaded)
    bool open_cas(bool resume){if(!create_skater_)return false;create_skater_->resume=resume;return pause_fe->open_screen_alone("CreateSkater");}
    bool cas_open()const{return create_skater_&&create_skater_->is_open();}
    assets::CreateSkaterScreen* create_skater(){return create_skater_.get();}
    void cas_analog(float left_x,float dpad_x,float left_trigger,float right_trigger,float left_y=0.f,float right_x=0.f,float right_y=0.f,float shoulders=0.f){
        if(cas_open())create_skater_->analog(left_x,dpad_x,left_trigger,right_trigger,left_y,right_x,right_y,shoulders);}
    // cXenonPadDevice::MapStateToButtons 0x8296D5F8: a stick's radial dead zone (0.25, the rest rescaled to 0..1), as every
    // FE stick read sees it.
    static std::array<float,2> fe_stick(SHORT x,SHORT y){
        const float fx=static_cast<float>(x)/32768.f,fy=static_cast<float>(y)/32768.f,m=std::sqrt(fx*fx+fy*fy);
        const float s=m<.001f?0.f:std::clamp((m-.25f)*1.4285715f,0.f,1.f)/m;
        return {fx*s,fy*s};
    }
    void set_left_stick(SHORT x,SHORT y){left_stick_=fe_stick(x,y);}
    bool open_object_dropper(){
        if(object_dropper_&&park_popups_queued_>0){std::cout<<"FE ObjectDropper held: a queued popup opens first\n";return true;} // reopened after its choice
        return object_dropper_&&pause_fe->open_screen("ObjectDropper");}
    bool object_dropper_open()const{return object_dropper_&&object_dropper_->is_open();}
    // ==== skate.Park editor ==== where the TU3 editor (FE state 53, or 55 in the open world) is on the FE stack: its movie is
    // the current screen, or it is under its quick menu (state 54) / a popup. While it is on the stack every key is the stack's:
    // Start reaches only the editor's ReceiveInput (825C8D38: free cam leaves to the pause menu, the other modes ignore it, in a
    // challenge every mode asks Restart / Quit); the
    // quick menu (825CFEE8) handles no Start and a popup takes the input alone. So the pause menu never opens over the editor.
    bool park_editor_on_top()const{return object_dropper_&&park_edit_.sim&&pause_fe->current_screen()==object_dropper_.get();}
    bool park_editor_under_overlay()const{return object_dropper_&&park_edit_.sim&&pause_fe->overlay_base()==object_dropper_.get();}
    // 825CB440(toPause = 0), the editor's B: state 53 pops back to the game (Flow message 119), no pause menu. Called while the
    // editor handles that key; its screen then closes without the crossbar.
    void park_editor_leave_to_world(){pause_fe->pop_to_world();}
    assets::ParkEditModel& park_edit(){return park_edit_;}
    // ==== object dropper ==== (research/OBJECT_DROPPER.md) the open-world catalogue straight from retail data when no exported
    // park_catalog.txt filled it: super / sub categories = db.big fe_park_categories (super flag Hash_24F106C93466A143, label
    // Hash_551FA5F0841F22A9, icon, sort Hash_EBF090FD5D04A1C6, as tools/menus/export_menu_data.py reads them), items = the
    // parkassets.big dynamic recipe's <comp n=sub><mod>, asset "dmo:<mod name>". Only supers with items are kept (open world: the
    // DMO family). Returns the item count.
    // ==== skate.Park editor ==== the park worlds' catalogue at run time (replaces private/menu/park_catalog.txt): the same
    // fe_park_categories tree, items = every visible <mod> of the newest static and dynamic recipes (recipe order, <comp n> = sub,
    // IsHidden skipped), asset = the model's arena id ("0x..."), as the exporter wrote it. Returns the item count.
    // ==== skate.Park editor ==== the catalogue build's row filter (82880708 / 828803D8: park_editor::catalogue_row_hidden; "" = listed),
    // set by the host before set_park_catalog / set_dropper_catalog. Unset = every row.
    std::function<std::string(const assets::DropperCatalogItem&)> catalogue_row_hidden;
    // 828803D8 ends each component with eastl::sort(82894A70) by 8287FAA0 = StringNoCaseCompare(row ModelName (slot 11), ..) < 0, so a
    // sub-category lists its items by model name, case-insensitive (RECOVERED). The categories sort by EBF090FD5D04A1C6 (8287FD60,
    // signed a < b) and a component reaches the sub-category whose E110094B3121CE36 text equals its name, case-insensitive (828800C8).
    // 8287FD60 (RECOVERED, remaining.md 1.5): eastl::quick_sort's comparator over fe_park_categories collection keys, run twice in each
    // build 82880708: the supers (24F106C93466A143 set, in AttribSysUtils::GetCollections order) at 0x82880A60, then per super its
    // children (parent key low word == the super's) at 0x82880BA0; the key's Int32 (0 when absent) compared signed. quick_sort is not
    // stable, but every sibling list of the user's data has distinct keys (10 / 20 / 30; 100 .. 700), so this stable sort gives TU3's order.
    static void sort_catalogue_items(std::vector<assets::ParkEditModel::Item>& items){
        const auto lower=[](unsigned char c){return static_cast<unsigned char>(std::tolower(c));};
        std::stable_sort(items.begin(),items.end(),[&](const auto& a,const auto& b){
            return std::lexicographical_compare(a.name.begin(),a.name.end(),b.name.begin(),b.name.end(),[&](char x,char y){return lower(static_cast<unsigned char>(x))<lower(static_cast<unsigned char>(y));});});
    }
    // `force`: build it again (a challenge's SetCatalogFilter changed the rows; ==== career story ====)
    std::size_t set_park_catalog(const std::vector<assets::DropperCatalogItem>& recipes,bool force=false){
        if(catalog_is_park_&&!park_edit_.supers.empty()&&!force)return 0;
        park_edit_.supers.clear();park_edit_.catalog.clear();park_edit_.super_index=park_edit_.sub_index=park_edit_.item_index=0;catalog_is_park_=true;
        const auto* db_=park_db?park_db:sound_db.get();
        if(!db_)return 0;
        struct Row{std::string name,label,icon,component;std::uint64_t key{},parent{};bool super{};int sort{};};
        std::vector<Row> rows;
        const auto cls=assets::attrib_hash64("fe_park_categories");
        const auto text=[&](const assets::AttribCollection& c,std::uint64_t f){const auto r=db_->resolve_field(c,f);return r&&r->value?r->value->text():std::string();};
        const auto lowered=[](std::string s){for(auto& ch:s)ch=static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));return s;};
        std::map<std::string,std::size_t> hidden_why;std::size_t hidden=0;
        for(const auto& c:db_->collections()){
            if(c.class_key!=cls)continue;
            Row r;r.key=c.key;r.parent=c.parent;r.name=db_->name(c.key);r.component=lowered(text(c,0xE110094B3121CE36ull));
            r.label=text(c,0x551FA5F0841F22A9ull);r.icon=text(c,assets::attrib_hash64("icon"));
            if(const auto f=db_->resolve_field(c,0x24F106C93466A143ull);f&&f->value)for(const auto b:f->value->raw)r.super|=b!=0;
            if(const auto f=db_->resolve_field(c,0xEBF090FD5D04A1C6ull);f&&f->value&&f->value->raw.size()>=4)r.sort=f->value->as_int32();
            rows.push_back(std::move(r));
        }
        std::stable_sort(rows.begin(),rows.end(),[](const Row& a,const Row& b){return a.sort<b.sort;});
        std::size_t total=0;
        for(const auto& sr:rows){
            if(!sr.super)continue;
            assets::ParkEditModel::Super super{sr.name,sr.label,sr.icon,{}};
            for(const auto& cr:rows){
                if(cr.parent!=sr.key)continue;
                assets::ParkEditModel::Sub sub{cr.name,cr.label,cr.icon,{}};
                for(const auto& item:recipes){
                    if(cr.component.empty()||lowered(item.category)!=cr.component||!item.arena_id)continue;
                    if(lowered(item.category)=="spawner")continue; // 82880708: the "Spawner" group is never listed (its first row -> Cm+208)
                    if(catalogue_row_hidden)if(const auto why=catalogue_row_hidden(item);!why.empty()){++hidden;++hidden_why[why.substr(0,why.find(" ("))];continue;}
                    if(item.hidden==1)++hidden_why["IsHidden set, listed (828803D8 does not read it)"]; // the port used to skip these
                    char asset[24];std::snprintf(asset,sizeof asset,"0x%016llx",static_cast<unsigned long long>(item.arena_id));
                    sub.items.push_back({item.name,asset,item.unlock});
                }
                sort_catalogue_items(sub.items);
                total+=sub.items.size();
                if(!sub.items.empty())super.subs.push_back(std::move(sub));
            }
            if(!super.subs.empty())park_edit_.catalog.push_back(std::move(super));
        }
        // the catalogue manager's filters (ctor 0x8287FB38: the first visual type, size 1), then the filtered lists the movie reads
        park_edit_.visual_types=park_session::visual_types(*db_);park_edit_.style_index=0;park_edit_.size_filter=1;park_edit_.refilter();
        std::size_t shown=0;for(const auto& s:park_edit_.supers)for(const auto& b:s.subs)shown+=b.items.size();
        {std::cout<<"PARK_EDITOR catalogue map:";for(std::size_t i=0;i<park_edit_.supers.size();++i){std::cout<<" ["<<i<<' '<<park_edit_.supers[i].name<<':';
            for(std::size_t j=0;j<park_edit_.supers[i].subs.size();++j)std::cout<<' '<<j<<'='<<park_edit_.supers[i].subs[j].name<<'('<<park_edit_.supers[i].subs[j].items.size()<<')';std::cout<<']';}
         std::cout<<'\n';}
        std::cout<<"PARK_EDITOR catalogue: "<<park_edit_.supers.size()<<" super categories, "<<total<<" items from db.big fe_park_categories + the recipes, "<<shown
                 <<" shown ("<<park_edit_.visual_types.size()<<" visual types, style "<<(park_edit_.visual_types.empty()?std::string("-"):park_edit_.visual_types.front().style)<<", size 1); "
                 <<hidden<<" rows hidden by 828803D8";
        for(const auto& [why,n]:hidden_why)std::cout<<", "<<why<<' '<<n;
        std::cout<<'\n';
        return total;
    }
    // with_locked (FE state 55 over the GodHand): the items with a cap.Unlock tag are listed too, with it (GetItemsUnlocked / the
    // locked-item popups answer from the unlocks); the HOST spawner keeps leaving them out.
    std::size_t set_dropper_catalog(const std::vector<assets::DropperCatalogItem>& items,bool with_locked=false){
        if(catalog_is_park_){park_edit_.supers.clear();catalog_is_park_=false;}
        if(!park_edit_.supers.empty()||!sound_db)return 0;
        // ==== bug-scan ==== a rebuilt list starts at its first entry (as set_park_catalog): indices left from the park
        // catalogue indexed past the dropper's smaller lists in the key handlers
        park_edit_.super_index=park_edit_.sub_index=park_edit_.item_index=0;
        struct Row{std::string name,label,icon,component;std::uint64_t key{},parent{};bool super{};int sort{};};
        std::vector<Row> rows;
        const auto cls=assets::attrib_hash64("fe_park_categories");
        const auto text=[&](const assets::AttribCollection& c,std::uint64_t f){const auto r=sound_db->resolve_field(c,f);return r&&r->value?r->value->text():std::string();};
        const auto lowered=[](std::string s){for(auto& ch:s)ch=static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));return s;};
        std::map<std::string,std::size_t> hidden_why;std::size_t hidden=0;
        for(const auto& c:sound_db->collections()){
            if(c.class_key!=cls)continue;
            Row r;r.key=c.key;r.parent=c.parent;r.name=sound_db->name(c.key);r.component=lowered(text(c,0xE110094B3121CE36ull)); // 828800C8
            r.label=text(c,0x551FA5F0841F22A9ull);r.icon=text(c,assets::attrib_hash64("icon"));
            if(const auto f=sound_db->resolve_field(c,0x24F106C93466A143ull);f&&f->value)for(const auto b:f->value->raw)r.super|=b!=0;
            if(const auto f=sound_db->resolve_field(c,0xEBF090FD5D04A1C6ull);f&&f->value&&f->value->raw.size()>=4)r.sort=f->value->as_int32();
            rows.push_back(std::move(r));
        }
        std::stable_sort(rows.begin(),rows.end(),[](const Row& a,const Row& b){return a.sort<b.sort;});
        std::size_t total=0;
        for(const auto& sr:rows){
            if(!sr.super)continue;
            assets::ParkEditModel::Super super{sr.name,sr.label,sr.icon,{}};
            for(const auto& cr:rows){
                if(cr.parent!=sr.key)continue;
                assets::ParkEditModel::Sub sub{cr.name,cr.label,cr.icon,{}};
                for(const auto& item:items){
                    if(cr.component.empty()||lowered(item.category)!=cr.component||!(with_locked||item.unlock.empty()))continue;
                    if(catalogue_row_hidden)if(const auto why=catalogue_row_hidden(item);!why.empty()){++hidden;++hidden_why[why.substr(0,why.find(" ("))];continue;}
                    sub.items.push_back({item.name,"dmo:"+item.name,item.unlock});}
                sort_catalogue_items(sub.items); // 82894A70 / 8287FAA0
                total+=sub.items.size();
                if(!sub.items.empty())super.subs.push_back(std::move(sub));
            }
            for(const auto& sub:super.subs){std::cout<<"DROPPER menu sub "<<sub.name<<" '"<<sub.label<<"' "<<sub.items.size()<<" items:";for(const auto& it:sub.items)std::cout<<' '<<it.name;std::cout<<std::endl;}
            if(!super.subs.empty())park_edit_.supers.push_back(std::move(super));
        }
        std::cout<<"DROPPER menu catalogue: "<<park_edit_.supers.size()<<" super categories, "<<total<<" items (fe_park_categories "<<rows.size()<<" rows), "
                 <<hidden<<" rows hidden by 828803D8";
        for(const auto& [why,n]:hidden_why)std::cout<<", "<<why<<' '<<n;
        std::cout<<'\n';
        return total;
    }
    bool park_edit_finished(){
        const bool open=object_dropper_open(),closed=dropper_was_open_&&!open;dropper_was_open_=open;
        if(!closed||(!park_edit_.placed&&!park_edit_.deleted))return false;
        park_edit_.placed=park_edit_.deleted=0;return true;
    }
    // ==== Party Play ==== A on a location: the challenge whose district and start the host travels to (the pause stack closes).
    std::optional<assets::PartyPlayScreen::Location> take_party_play_request(){
        if(party_play_request_)pause_fe->toggle();
        return std::exchange(party_play_request_,std::nullopt);}
    const std::vector<std::string>& party_play_recipes()const{return party_play_recipes_;} // each player's pro (the request's)
    // The party's locations per event, from the game data (the deck viewer's challenge database and missions.big locators).
    std::function<std::array<std::vector<assets::PartyPlayScreen::Location>,4>()> party_play_locations;
    // A localization key as UTF-8 (the base strings, then the DLC packs'); the key itself when nothing has it.
    std::string localize_utf8(std::string_view key)const{const auto t=crossbar_model->localize(key);return t.empty()?std::string(key):assets::fe_utf8(t);}
    // ==== Party Play ==== a pro's natural stance: the regular flag (Hash A43E91B7F8380244) of his characters_marquee leaf, the
    // field the Free Play / Call Skater rows read. The party lists name a pro by its collection (load_skaters), the rows by the
    // recipe field: either matches. nullopt without db.big or for an unknown name.
    std::optional<bool> marquee_regular_stance(std::string_view name)const{
        if(!sound_db)return std::nullopt;
        const auto& db=*sound_db;
        const auto* root=db.find_collection("characters_marquee","default");
        if(!root)return std::nullopt;
        const auto recipe_field=assets::attrib_hash64("recipe");
        for(const auto& c:db.collections()){
            if(c.class_key!=root->class_key)continue;
            try{
                bool match=db.name(c.key)==name;
                if(!match){const auto f=db.resolve_field(c,recipe_field);match=f&&f->value&&f->value->text()==name;}
                if(!match)continue;
                const auto r=db.resolve_field(c,0xA43E91B7F8380244ull);
                return r&&r->value&&std::any_of(r->value->raw.begin(),r->value->raw.end(),[](std::uint8_t b){return b!=0;});
            }catch(const std::exception&){}
        }
        return std::nullopt;}
    // ==== Party Play ==== the ready screen between turns (partyplay/partyplay_start, FE state 32): FrontEnd.OpenPressADialog.
    bool open_party_start(int player,int round){if(!party_start_)return false;party_start_->setup(player,round);if(party_start_->is_open())party_start_->close();party_start_->open();return true;}
    // ==== Party Play ==== this frame's fades (party_play_host.hpp, sm::ChallengeFades), set every frame a party runs: `world` = the
    // challenge effect fade, under the HUD (the retail capture keeps the event banner up over a black world); `screen` = the FE
    // loading fader, over the HUD and (INFERRED) under the ready / end screens.
    void set_party_fade(float world,float screen){party_fade_={std::clamp(world,0.f,1.f),std::clamp(screen,0.f,1.f)};}
    // ==== Party Play ==== an NIS plays this frame: the in-game HUD is off (its event banner, challenge/spotfound, stays)
    void set_party_nis(bool on){party_nis_=on;}
    bool party_start_active()const{return party_start_&&party_start_->is_open();}
    void close_party_start(){if(party_start_&&party_start_->is_open())party_start_->close();}
    // A pad input for the open ready screen; true once A accepted it (the screen closes).
    bool party_start_input(assets::FeInput input){
        if(!party_start_active())return false;
        if(party_start_->input(input)||party_start_->take_accepted()){party_start_->close();return true;}
        return false;
    }
    std::optional<ParkRequest> take_park_request(){
        if(park_request_)pause_fe->toggle(); // the pause stack closes for the travel
        return std::exchange(park_request_,std::nullopt);
    }
    // ==== replay editor ==== (replay_host.hpp, research/REPLAY_EDITOR.md) The recording runs while the game runs: one sample of
    // the presentation per sim tick, stamped with its presentation time (TU3 DataSysMan, 5400 frames).
    // `actors_from`: the viewer whose living-world actors (as drawn this frame) go into the sample too (replay_host.hpp record_actors).
    // True when the recording runs (the game is not held).
    bool replay_capture(double time,bool cut,const render::TransformSnapshot& snapshot,const std::vector<render::Mat4>& joints,const std::optional<render::FreeFlyCamera>& camera,Vec3 hips,const DebugViewer* actors_from=nullptr){
        if(pause_fe->active())return false; // the sim is held (PauseMan) while a pause screen is up
        replay_rec_.capture(time,cut,snapshot,joints,camera,hips,actors_from);
        replay_model_.seconds=replay_rec_.seconds();
        return true;
    }
    void clear_replay(){replay_rec_.clear();replay_model_.seconds=0.0;}
    bool replay_active()const{return replay_screen_&&replay_screen_->is_open();}
    // ==== career story ==== the recording under a highlight reel's scenes (the game replays the run, main.cpp): its last
    // presentation time, the presentation at a time (clamped to the recording), and the spans the reels still need
    bool replay_recorded()const{return !replay_rec_.empty();}
    double replay_last_time()const{return replay_rec_.first()+replay_rec_.seconds();}
    double replay_shown_time()const{return replay_shown_time_;} // the editor's playhead, on the same clock
    ReplaySample replay_sample_at(double time)const{return replay_rec_.sample(time);}
    void replay_keep(std::vector<std::array<double,2>> spans){replay_rec_.keep(std::move(spans));}
    // Back (AptSelect, FE keycode 1 = Back.pressed; PS Select through the controller layer) opens the editor from play. TU3: not an FE
    // state's input but the FE state manager's global pre-handler 0x825EB998 (called by StateManagerFrontEnd::ReceiveInput 0x825EC0E8
    // before the active state), which sends the Start hub row's Flow message 144. Its refusals, in the port's terms; nullptr = open.
    // Not checked by TU3 (so allowed): on / off board, bail, air, challenges, free skate, the session marker. Not ported (no port
    // state): teleport countdown (FEMgr+0x1C4 / +0x1C0), SaveLoadManager busy, online session (MP type 22 only), Flow state-type 20,
    // the FEMgr mode word and dword_83085418+0x58C list in 0x8250B8F8.
    const char* back_replay_refusal(WORD buttons)const{
        if(!replay_screen_)return "no replay editor movie";
        if(replay_active())return "the editor is open (SM+0x82 latch)";                                   // G6
        if(loading_outro)return "loading screen / fade";                                                   // G1 ScreenHider fade, G7 LoadScreenManager
        if(pause_fe->active())return "an FE screen is up (Start hub, popup or pushed state)";              // G8 popups, G9 active state / hub screenState != 0
        if(freeskate_options&&freeskate_options->is_open())return "free skate options screen";            // G9
        if(entry_model.view==assets::MissionEntryModel::View::confirmation)return "challenge poster";      // G9 (ChallengeInfo state)
        if(result_or_reward_active())return "end of challenge or reward screen";                           // G9 (FrontEndState_EndChallengeOptions ...)
        // INFERRED: the LB quick menu (hud2/hudphonelist) is the HUD-popup state 825EC0E8 sends input to alone (Back never reaches
        // 0x825EB998); its Back row is Reset All Props (main.cpp).
        if((buttons&XINPUT_GAMEPAD_LEFT_SHOULDER)!=0||(phone_list&&phone_list->is_open()))return "LB quick menu";
        if(replay_rec_.size()<150)return "fewer than 150 recorded frames (0x8250B8F8)";                    // G11: DataSysMan frames >= 0x96
        return nullptr;
    }
    // One rendered frame with the editor open: the pad (FE ReceiveInput + OnUpdate, BE updates) then the take at the playhead,
    // presented at display rate between the two recorded samples around it, through the editor's ICE camera.
    void replay_frame(DebugViewer& viewer,const XINPUT_GAMEPAD& g,bool has_pad,double seconds){
        if(!replay_active())return;
        replay_viewer_=&viewer;
        assets::ReplayPad pad{};
        if(has_pad)pad={g.wButtons,g.bLeftTrigger,g.bRightTrigger,g.sThumbLX,g.sThumbLY,g.sThumbRX,g.sThumbRY};
        if(!replay_pad_seeded_){replay_screen_->hold_buttons(pad);replay_pad_seeded_=true;} // the button that opened it (Back / A) is still down
        replay_screen_->pad(pad,seconds);
        if(replay_exit_){replay_exit_=false;clear_replay();if(pause_fe->active())pause_fe->toggle();return;} // Flow 145, ResetSystem
        if(replay_rec_.empty())return;
        const auto& take=replay_screen_->take();
        replay_shown_time_=replay_rec_.first()+take.param*take.length;
        const auto s=replay_rec_.sample(replay_shown_time_);
        viewer.publish(s.snapshot);
        viewer.set_character_joint_poses(s.joints);
        ReplayRecorder::apply_actors(viewer,s.actors); // ==== living world in replays ==== the recorded pedestrians / traffic / AI skaters
        const auto av=replay_rec_.avatars(s);
        const auto pose=replay_screen_->camera_pose(av);
        const auto eye=replay_screen_->resolve_collision(pose,av);
        const auto c=replay_camera(pose,eye,take.shake.value(take.param),take.param*take.length,replay_screen_->shake_takes);
        viewer.set_gameplay_camera(c);
        viewer.set_replay_stream_focus(std::array<Vec3,2>{c.position,s.hips}); // the world's detail around the camera and the recorded skater
        { // ==== replay-camera-menu ==== the editor's look: the ICELITE user channels' UpdateFrameEnd at the playhead (a value counts only
          // while its interval's *_OVERRIDE is on: 0x82686DF0 / 0x82687FD8 / 0x826888B8 / 0x82688E78) and the Replay Mode flags
            DebugViewer::ReplayLook look;
            const double p=take.param;
            const auto on=[&](const auto& ch){return ch.intervals[static_cast<std::size_t>(ch.at(p))].selectors.on!=0;};
            if(on(take.brightness)){const auto k=take.brightness.value(p);look.brightness_near=k.near_value;look.brightness_far=k.far_value;}
            if(on(take.contrast)){const auto k=take.contrast.value(p);look.contrast_near=k.near_value;look.contrast_far=k.far_value;}
            if(on(take.saturation))look.saturate=take.saturation.value(p).near_value;
            if(on(take.tint)){const auto k=take.tint.value(p);look.tint=std::array<float,4>{k.near_x,k.near_y,k.far_y,k.far_x};} // 65 66 69 68
            const auto& mode=replay_screen_->replay_mode_flags();
            look.green_screen=mode[0];look.player_visible=mode[1]; // [2] skaters visible: the recorded AI skaters are drawn whatever it says (MISSING: not wired)
            viewer.set_replay_look(look);
        }
        ++replay_frames_;
        if(replay_trace_&&replay_frames_==1)std::cout<<"REPLAY_RECORDING "<<replay_rec_.size()<<" frames, "<<replay_rec_.seconds()<<" s, actors "<<(replay_rec_.actor_bytes()>>10)<<" KB, in time order "<<(replay_rec_.ordered()?"yes":"NO")<<'\n';
        if(replay_trace_){
            std::cout<<"REPLAY_FRAME "<<replay_frames_<<" dt "<<seconds<<" param "<<take.param<<" t "<<(s.time-replay_rec_.first())<<" actors "<<s.actors.shown.size()<<" mode "<<replay_screen_->mode()
                <<" clips "<<take.camera.count()<<" cam "<<static_cast<int>(assets::replay::camera_type(take.camera.intervals[static_cast<std::size_t>(take.camera.at(take.param))].selectors))
                <<" scale "<<take.time.value(take.param).scale<<" shake "<<take.shake.value(take.param).type<<" heads "<<take.start_head<<','<<take.end_head
                <<" popup "<<(replay_popup_&&replay_popup_->is_open())<<" help "<<(replay_help_&&replay_help_->is_open())<<" edit "<<replay_screen_->camera_edit_active()
                <<" eye "<<c.position.x<<','<<c.position.y<<','<<c.position.z<<" yaw "<<c.yaw<<" pitch "<<c.pitch<<" roll "<<c.roll<<" fov "<<c.fov_y
                <<" hips "<<s.hips.x<<','<<s.hips.y<<','<<s.hips.z;
            const auto still=replay_camera(pose,eye,{},0.,{}); // the same frame without the clip's shake
            const Vec3 fa=c.forward(),fb=still.forward();
            std::cout<<" shake_deg "<<std::acos(std::clamp(fa.x*fb.x+fa.y*fb.y+fa.z*fb.z,-1.f,1.f))*57.29578f
                <<" shake_m "<<std::sqrt((c.position.x-still.position.x)*(c.position.x-still.position.x)+(c.position.y-still.position.y)*(c.position.y-still.position.y)
                                         +(c.position.z-still.position.z)*(c.position.z-still.position.z))<<'\n';}
        // Test hook (scripted runs): SKATE3_REPLAY_SHOTS="DIR|N,N,..." saves a screenshot at those editor frames (counted from 1 per run).
        if(replay_frames_==1){replay_shots_.clear();char* e=nullptr;std::size_t n=0;
            if(_dupenv_s(&e,&n,"SKATE3_REPLAY_SHOTS")==0&&e){const std::string v=e;const auto bar=v.find('|');
                if(bar!=std::string::npos){replay_shot_dir_=v.substr(0,bar);std::istringstream in(v.substr(bar+1));std::string f;while(std::getline(in,f,','))if(!f.empty())replay_shots_.push_back(std::stoull(f));}}
            std::free(e);}
        if(std::find(replay_shots_.begin(),replay_shots_.end(),replay_frames_)!=replay_shots_.end()){
            char name[48];std::snprintf(name,sizeof name,"replay_%05llu.png",static_cast<unsigned long long>(replay_frames_));
            viewer.request_screenshot(std::filesystem::path(replay_shot_dir_)/name);std::cout<<"REPLAY_SHOT "<<name<<'\n';}
    }
    bool replay_trace_=false; // --replay-trace: one line per presented editor frame
    bool replay_pad_seeded_=false; // replay_frame has handed the editor the pad it opened with (reset while the editor is closed)
    double replay_shown_time_=0.0;
    std::uint64_t replay_frames_=0;std::vector<std::uint64_t> replay_shots_;std::string replay_shot_dir_;

    // ==== pause submenus ==== On Screen Help feeds: the Manual Meter per game frame (balance = -right stick Y).
    void manual_meter_tick(float balance,bool in_manual,bool on_ground,double dt){if(manual_meter_)manual_meter_->feed(balance,in_manual,on_ground,dt);}
    // ==== trick analyzer ==== TU3's Trick Analyzer (assets/trick_analyzer.hpp, research/TRICK_ANALYZER.md), fed once per game tick:
    // 1. trick_analyzer_input: GameInputManager::Update 82696030 for the UI player: the right stick as the recognisers saw it
    //    (UpdateInput 826962D8 history) and their matches (the 16 slots), the 180-tick clear; a reset clears the HUD data.
    // 2. trick_analyzer_begun for each scorable that began this tick (cMsgTrickBegun, GenerateScoringMessages 82DF0878 -> 82693EA0).
    // 3. trick_analyzer_tick: the HUD component (Tick 0x82669950, the trail reveal of 0x82669A08).
    void trick_analyzer_input(const std::array<float,2>& sample,std::span<const std::string> matches){
        if(trace_analyzer_)for(const auto& m:matches)std::cout<<"TRICK_ANALYZER match "<<m<<" tick "<<analyzer_input_.now()+1<<(settings_.trick_analyzer?"":" (analyzer off)")<<'\n';
        if(analyzer_input_.tick(sample,matches,settings_.trick_analyzer)&&trick_analyzer_){trick_analyzer_->reset_data();
            if(trace_analyzer_)std::cout<<"TRICK_ANALYZER reset tick "<<analyzer_input_.now()<<'\n';}
    }
    // `identifier`: the begun scorable's native trick identifier (= its scoring_trick name); `regular_stance`: the skater's
    // is_regular_stance (animation PhysOut +0x9E); `started_switched`: the scorable's switched flag (+0xB3); `maps`: does a
    // gesture pattern map to that trick in any GestureTrickMapping group.
    void trick_analyzer_begun(std::string_view identifier,bool regular_stance,bool started_switched,const assets::TrickAnalyzerInput::Maps& maps){
        const auto samples=analyzer_input_.trick_begun(identifier,maps,settings_.trick_analyzer);
        if(trace_analyzer_&&!samples)std::cout<<"TRICK_ANALYZER begun "<<identifier<<" tick "<<analyzer_input_.now()<<": no recorded gesture maps to it\n";
        if(!samples||!trick_analyzer_)return;
        // SetTrick 8266B560: TrickScoringSettings(trick) -> scoring_trick TrickButtonInputs[0] (58 / 59 -> 0) -> gFETrickGuideGestures;
        // a trick without a scoring_trick record keeps the previous art.
        std::optional<std::string> gesture;
        if(const auto input=trick_first_input(identifier))gesture=assets::TrickAnalyzerHud::gesture_name(*input);
        // cMsgTrickBegun +28 = is_regular_stance ? started_switched : !started_switched (82DF0B78..0B9C); 82693EA0 passes
        // isRegular = (+28 == 0) to SetTrick: the art follows the effective stance (regular XOR switch); fakie does not change
        // it (nollie tricks carry their own gesture).
        const bool flag28=regular_stance?started_switched:!started_switched;
        trick_analyzer_->set_trick(*samples,gesture,!flag28);
        if(trace_analyzer_){
            std::cout<<"TRICK_ANALYZER trick "<<identifier<<" tick "<<analyzer_input_.now()<<" samples "<<samples->size()<<" vertices "
                     <<trick_analyzer_->trail_vertices()<<" gesture "<<(trick_analyzer_->gesture().empty()?"-":trick_analyzer_->gesture())
                     <<" regular_stance "<<regular_stance<<" switched "<<started_switched<<" isRegular "<<!flag28;
            if(!samples->empty())std::cout<<" oldest "<<samples->back()[0]<<','<<samples->back()[1]<<" newest "<<samples->front()[0]<<','<<samples->front()[1];
            std::cout<<'\n';}
    }
    void trick_analyzer_tick(){
        if(!trick_analyzer_)return;
        const bool was=trick_analyzer_->trail_complete();
        trick_analyzer_->game_tick();
        if(trace_analyzer_&&trick_analyzer_->trail_complete()&&!was)std::cout<<"TRICK_ANALYZER drawn "<<trick_analyzer_->trail_vertices()<<" vertices, gesture "
            <<(trick_analyzer_->gesture().empty()?"-":trick_analyzer_->gesture())<<" isRegular "<<trick_analyzer_->regular()<<" tick "<<analyzer_input_.now()<<'\n';
    }
    void set_trick_analyzer_trace(bool on){trace_analyzer_=on;}
    const assets::GameSettings& game_settings()const{return settings_;}
    // ==== career story ==== a lesson's events 37 / 38 and 41 / 42 (82579FD0) write the player's own On Screen Help, as the pause menu does: the
    // trick analyzer / the manual meter on, in place of the other, or off.
    void show_meter(std::uint32_t event){
        if(event==37u||event==38u){settings_.trick_analyzer=event==37u;if(event==37u)settings_.manual_meter=false;}
        else{settings_.manual_meter=event==41u;if(event==41u)settings_.trick_analyzer=false;}
        std::cout<<"ON_SCREEN_HELP trick_analyzer="<<settings_.trick_analyzer<<" manual_meter="<<settings_.manual_meter<<" (the challenge)\n";
    }
    void report_submenus()const{
        auto report=[](const assets::RetailScreen& s){std::cout<<"SUBMENU "<<s.name()<<" missing native calls:";for(const auto& m:s.missing())std::cout<<' '<<m;std::cout<<'\n';
            for(const auto& e:s.events)std::cout<<"SUBMENU "<<s.name()<<" event "<<e<<'\n';
            if(s.player())for(const auto& w:s.player()->warnings())std::cout<<"SUBMENU "<<s.name()<<" warning "<<w<<'\n';
            if(s.trace_log&&s.is_open())for(const auto& t:s.tree())std::cout<<"SUBMENU "<<s.name()<<" tree "<<t<<'\n';};
        for(const auto& s:submenus_)report(*s);
        if(credits_)report(*credits_);
        if(calibration_)report(*calibration_);
        if(manual_meter_)report(*manual_meter_);
        if(trick_analyzer_)report(*trick_analyzer_);
        if(object_dropper_)report(*object_dropper_);
        if(park_setup_)report(*park_setup_);
        if(party_play_)report(*party_play_);
        if(my_parks_)report(*my_parks_);
        if(save_park_)report(*save_park_);
        if(cheat_entry_)report(*cheat_entry_);
        if(name_entry_)report(*name_entry_);
        if(import_skater_)report(*import_skater_);
        if(create_skater_)report(*create_skater_);
        if(new_career_)for(const auto* screen:new_career_->screens())report(*screen);
    }
    bool can_reuse_for(const PauseMenuOptions& o)const{return (!o.mission_entries||bool(entry_screen))&&(!o.new_career||bool(new_career_))&&roster_unlocks_==o.unlocked_skater_recipes&&roster_all_==o.all_skaters;}
    void prepare_mode(std::string_view mode){
        // ==== Call Skater ==== only a stack that is up: a screen still playing its outro (Call Skater leaving the set) left the
        // front end closed, where toggle() would open the crossbar (and the arrival's --menu-open toggle then closed it again)
        if(std::exchange(keep_crossbar_,false))pause_fe->hold_pause_blur(); // ==== trick guide ==== a Trick Guide return keeps the crossbar (blurred again)
        else if(pause_fe->active()&&!pause_fe->closed())pause_fe->toggle();
        if(crossbar_model->mode().key!=mode){
            const auto progress=crossbar_model->progression;const auto facts=crossbar_model->facts;
            *crossbar_model=assets::CrossbarMenuModel(*crossbar_tables,pause_localization.get(),std::string(mode));
            crossbar_model->progression=progress;crossbar_model->facts=facts;
        }
        loading_outro=false;previous_buttons=0;
        trick_display_hidden_=false;if(hud_abd_)hud_abd_->show(false); // ==== Party Play ==== a party's HUD switches end with its scene
        if(hud_throwmes_)hud_throwmes_->reset();if(hud_dpo_)hud_dpo_->show(false);if(hud_homscoring_)hud_homscoring_->show(false);
    }
    assets::SpawnSkaterScreen* spawn_skater_screen()const{return spawn_skater.get();}
    assets::SpawnSkaterModel& spawn_skater_model(){return spawn_model;}
    // ==== cheat codes ==== a character unlocked while this menu is up (deadspacetoo: Unlock(1, "z_legend")): its roster row joins the
    // Spawn Skater list in its group, by name, as the load-time build above would place it (TU3 rebuilds the list from the unlocks
    // whenever the picker opens). False when it is already listed or not in the roster.
    bool add_unlocked_skater(const std::string& recipe){
        for(const auto& r:spawn_model.rows)if(!r.header&&r.recipe==recipe)return false;
        skate3::io::ifstream roster(freeplay_roster_path());
        for(std::string line;std::getline(roster,line);){
            if(!line.empty()&&line.back()=='\r')line.pop_back();
            std::vector<std::string> fields;std::istringstream stream(line);for(std::string field;std::getline(stream,field,'|');)fields.push_back(std::move(field));
            if(fields.size()!=6||fields[1]!=recipe)continue;
            std::u16string fallback;for(char c:fields[1])fallback.push_back(static_cast<char16_t>(static_cast<unsigned char>(c)));
            assets::SpawnSkaterModel::Row row;row.recipe=fields[1];row.regular_stance=fields[4]=="1";
            row.name=pause_localization?pause_localization->find(fields[2]).value_or(fallback):fallback;
            row.enabled=skate3::io::exists(resolve_demo_asset(std::filesystem::path("private/npcs/pros_f")/(row.recipe+".s3skater")));
            // ==== smaller exe ==== no converted bundle (the playtest no longer packs private/npcs/pros_f): his marquee.big recipe, as
            // the load-time rows test it (the deck viewer builds him from it)
            if(!row.enabled&&!call_skater_marquee_path_.empty()){
                if(!call_skater_marquee_)try{call_skater_marquee_=std::make_unique<assets::BigArchive>(call_skater_marquee_path_);}
                    catch(const std::exception& e){std::cout<<"FREEPLAY_ROSTER marquee.big unreadable: "<<e.what()<<'\n';}
                row.enabled=call_skater_marquee_&&call_skater_marquee_->find("data/content/recipe/marquee/"+row.recipe+".xml");
            }
            const std::u16string title=fields[0]=="pro"?u"Pro Skaters:":u"Other Skaters:";
            auto& rows=spawn_model.rows;
            auto header=std::find_if(rows.begin(),rows.end(),[&](const auto& r){return r.header&&r.name==title;});
            if(header==rows.end()){ // a new group: pros before others
                auto at=rows.end();
                if(fields[0]=="pro")at=std::find_if(rows.begin(),rows.end(),[](const auto& r){return r.header&&r.name==u"Other Skaters:";});
                at=rows.insert(at,{"",title,true,false});
                rows.insert(at+1,std::move(row));
            } else {
                auto at=header+1;
                while(at!=rows.end()&&!at->header&&at->name<row.name)++at;
                rows.insert(at,std::move(row));
            }
            // the same sorted list saved_character_unlocks gives the next load (can_reuse_for compares them)
            if(const auto at=std::lower_bound(roster_unlocks_.begin(),roster_unlocks_.end(),recipe);at==roster_unlocks_.end()||*at!=recipe)roster_unlocks_.insert(at,recipe);
            return true;
        }
        return false;
    }
    bool take_resume_career_request(){return pause_fe->take_resume_career_request();}
    void request_resume_career(){pause_fe->request_resume_career();} // test hook (SKATE3_SCENE_INPUT resume_career)
    std::string take_challenge_action(){return pause_fe->take_challenge_action();} // ==== career chain ====
    bool in_spawn_skater()const{return pause_fe->in_spawn_skater();}
    bool in_crossbar()const{return pause_fe->in_crossbar();}
    void open_spawn_picker(){pause_fe->open_spawn_picker();}
    void toggle() { pause_fe->toggle(); }
    void update_for_test(double seconds){run_deferred();pause_fe->update(seconds);}
    void input(assets::FeInput key){pause_fe->input(key); }
    assets::MissionEntryModel& mission_entry_model(){return entry_model;}
    // An Apt key table code (CrossbarTables::apt_keys: AptUp, AptDown, AptNext ...); 0 when the table has no such key.
    std::uint32_t apt_key(std::string_view name)const{
        if(!crossbar_tables)return 0u;
        const auto found=crossbar_tables->apt_keys.find(name);
        return found==crossbar_tables->apt_keys.end()?0u:found->second;}
    assets::MissionEntryScreen* mission_entry_screen(){return entry_screen.get();}
    const assets::MissionEntryScreen* mission_entry_screen()const{return entry_screen.get();}
    bool active() const { return pause_fe->active(); }
    assets::ChallengeMapModel& mission_map_model(){return challenge_map_model;}
    assets::ChallengeMapScreen* mission_map_screen(){return challenge_map.get();}
    bool in_challenge_map() const { return pause_fe->in_challenge_map(); }
    std::string selected_crossbar_item()const{const auto* i=crossbar->selected_item();return i?i->name:std::string{};}
    bool in_free_skate_options()const{return pause_fe->in_free_skate_options();}
    bool freeskate_open() const { return freeskate_options&&freeskate_options->is_open()&&!pause_fe->active(); }

    // One frame: Start opens/leaves the pause menu; A, B, Y, X, the shoulders and the D-pad / left stick
    // are the FE input events the crossbar and challenge map states handle.
    void frame(DebugViewer& viewer, WORD buttons, double dt) {
        using assets::FeInput;
        run_deferred();
        if(park_popup_elapsed_&&park_popup_&&pause_fe->current_screen()==park_popup_.get()){ // PopupWait::elapsed (the owner closes it)
            park_popup_wait_ms_-=dt*1000.0;
            if(park_popup_wait_ms_<=0.0){auto f=std::move(park_popup_elapsed_);park_popup_elapsed_=nullptr;f();}
        }
        const auto pressed=[&](WORD b){return (buttons&b)!=0&&(previous_buttons&b)==0;};
        const auto directions=fe_directions(buttons,dt);
        // The sign-up page (FE state 27) takes the D-pad and the stick as every page does; HOST: not the D-pad up that opened it.
        if(entry_model.view!=assets::MissionEntryModel::View::confirmation)poster_input_=false;
        else if((buttons&(XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_DPAD_DOWN))==0)poster_input_=true;
        if(poster_input_&&!entry_model.pick_key)
            for(const auto d:directions)if(d==FeInput::up||d==FeInput::down)entry_model.pick_key=apt_key(d==FeInput::up?"AptUp":"AptDown");
        const bool tu3_editor=park_editor_on_top(); // FE state 53 or 55 (world spawner)
        const bool editor_overlay=park_editor_under_overlay(); // its quick menu (state 54) or a popup is up: Start is not a pause
        if(new_career_&&boot_black_&&new_career().running()){ // ==== career story ==== a new career's pages have the pad
            for(const auto& [button,key]:{std::pair{XINPUT_GAMEPAD_A,FeInput::select},std::pair{XINPUT_GAMEPAD_B,FeInput::back},std::pair{XINPUT_GAMEPAD_START,FeInput::start}})if(pressed(static_cast<WORD>(button)))new_career_->input(key);
            for(const auto d:directions)new_career_->input(d);
            previous_buttons=buttons;
        } else
        if (freeskate_options&&freeskate_options->is_open()&&!pause_fe->active()) { // opened without the pause menu (--freeskate-options): the pad drives only this screen
            if (pressed(XINPUT_GAMEPAD_B)) freeskate_options->input(FeInput::back);
            for (const auto d : directions) freeskate_options->input(d);
            previous_buttons=buttons;
        } else
        if (tu3_editor) { // ==== skate.Park editor ==== FE state 53's ReceiveInput gets TU3's key codes, presses and releases
            using K=FeInput;
            const auto released=[&](WORD b){return (buttons&b)==0&&(previous_buttons&b)!=0;};
            const auto trigger=[](BYTE v){return v>30;};
            const std::pair<WORD,std::pair<K,std::optional<K>>> map[]={
                {XINPUT_GAMEPAD_START,{K::start,std::nullopt}},{XINPUT_GAMEPAD_BACK,{K::quick_menu,std::nullopt}},
                {XINPUT_GAMEPAD_A,{K::select,K::a_released}},{XINPUT_GAMEPAD_B,{K::back,K::b_released}},{XINPUT_GAMEPAD_Y,{K::legend,K::y_released}},
                {XINPUT_GAMEPAD_X,{K::option,K::x_released}},{XINPUT_GAMEPAD_RIGHT_SHOULDER,{K::rb,K::rb_released}},
                {XINPUT_GAMEPAD_LEFT_SHOULDER,{K::lb,K::lb_released}},{XINPUT_GAMEPAD_LEFT_THUMB,{K::lclick,std::nullopt}},
                {XINPUT_GAMEPAD_RIGHT_THUMB,{K::rclick,std::nullopt}}};
            park_edit_.lb_held=(buttons&XINPUT_GAMEPAD_LEFT_SHOULDER)!=0; // E+554 / S+72: cInputMap 29 TopLeftShoulderHeld (LB), the clone modifier
            for(const auto& [bit,keys]:map){if(pressed(bit))pause_fe->input(keys.first);if(keys.second&&released(bit))pause_fe->input(*keys.second);}
            const bool lt=trigger(pad_triggers[0]),rt=trigger(pad_triggers[1]);
            if(lt&&!lt_down)pause_fe->input(K::lt);if(!lt&&lt_down)pause_fe->input(K::lt_released);
            if(rt&&!rt_down)pause_fe->input(K::rt);if(!rt&&rt_down)pause_fe->input(K::rt_released);
            lt_down=lt;rt_down=rt;
            if(park_edit_.fe_mode==2)for(const auto d:directions)pause_fe->input(d); // the catalogue lists (the sticks drive the cursor elsewhere)
            previous_buttons=buttons;
        } else
        if (pressed(XINPUT_GAMEPAD_START)&&!editor_overlay&&!result_or_reward_active()&&!pause_fe->crossbar_popup_open()&&entry_model.view!=assets::MissionEntryModel::View::confirmation&&!cas_open()&&!replay_active()){
            if(!pause_fe->active())queue_fe_sound(0x69374FA0u); // TU3 FE pre-handler 825EB998: fe pause_menu, then the Start hub (state 56)
            pause_fe->toggle();} // the replay editor reads Start itself (help) // Edit Skater: Start is not a pause // the park editor's quick menu / popups: Start is ignored (825CFEE8, the popup list)
        if(!replay_active())replay_pad_seeded_=false;
        if(!tu3_editor&&pressed(XINPUT_GAMEPAD_BACK)){ // ==== replay editor ==== Back during play (research/REPLAY_EDITOR.md "Back")
            if(const char* refused=back_replay_refusal(buttons)){if(replay_trace_)std::cout<<"BACK_REPLAY refused: "<<refused<<'\n';}
            else if(pause_fe->open_screen_alone("ReplayEditor")){ // Flow message 144 -> StateReplay -> FE state 12, no Start hub under it
                queue_fe_sound(0x394015B6u); // fe editor_select (key 394015B6'8783BE9E)
                std::cout<<"BACK_REPLAY open (Flow message 144, FE state 12 alone; FE sound editor_select; "
                         <<replay_rec_.size()<<" recorded frames)\n";}
        }
        if (!tu3_editor&&pause_fe->active()&&!replay_active()) { // the replay editor reads the pad itself (replay_frame)
            if (pressed(XINPUT_GAMEPAD_A)) pause_fe->input(FeInput::select);
            if (pressed(XINPUT_GAMEPAD_B)) pause_fe->input(FeInput::back);
            if (pressed(XINPUT_GAMEPAD_Y)) pause_fe->input(FeInput::legend);
            if (pressed(XINPUT_GAMEPAD_X)) pause_fe->input(FeInput::option);
            if (pressed(XINPUT_GAMEPAD_RIGHT_SHOULDER)) pause_fe->input(FeInput::tab_next);
            if (pressed(XINPUT_GAMEPAD_LEFT_SHOULDER)) pause_fe->input(FeInput::tab_previous);
            for (const auto d : directions) pause_fe->input(d);
        }
        previous_buttons=buttons;
        crossbar_model->facts.trick_analyzer=settings_.trick_analyzer; // On Screen Help labels (Enable / Disable)
        crossbar_model->facts.manual_meter=settings_.manual_meter;
        if(options_)options_->free_play=crossbar_model->mode().key.starts_with("FreePlay");
        pause_fe->update(dt);
        hom_sound_wait-=static_cast<float>(dt);
        if(fe_engine){ // UpdateFEHudSplices once per frame: vol = level x Master output 0 / 1 (MixMap 0x40000020) x the sliders
            auto& engine=viewer::audio::rwac::AudioEngine::get();auto guard=engine.lock();
            const auto m0=mixmap_audio?mixmap_audio->level(viewer::audio::mixmap_keys::master,0):14568;
            const auto m1=mixmap_audio?mixmap_audio->level(viewer::audio::mixmap_keys::master,1):14568;
            engine.frame();fe_hud.update(engine,static_cast<float>(dt),m0,m1,audio_volume*settings_.sfx_volume);}
        auto dispatch_sound=[&](const std::string& cue){
            if((!frontend_sound&&!fe_engine)||!sound_db||mute_audio)return;
            std::string record;const assets::AttribCollection* c=nullptr;
            if(cue.starts_with("FE_SOUND_")){
                record=cue.substr(9);std::transform(record.begin(),record.end(),record.begin(),[](unsigned char ch){return static_cast<char>(std::tolower(ch));});
                c=sound_db->find_collection("fe",record);
            }else if(cue.starts_with("FE sound 0x")){c=fe_sound_by_hash(static_cast<std::uint32_t>(std::stoul(cue.substr(11),nullptr,16)));if(c)record=sound_db->name(c->key);else record=cue;}
            else return;
            if(!c){std::cout<<"FE_SOUND_NO_RECORD "<<record<<'\n';return;}
            const auto id=sound_db->resolve_field(*c,0x8FCC7EF9B9208858ull),level=sound_db->resolve_field(*c,0x875BA75341DC8391ull);
            if(!id||!id->value||!level||!level->value){std::cerr<<"FE_SOUND_INVALID_RECORD "<<record<<'\n';return;}
            const auto sample=id->value->as_int32();const float gain=level->value->as_float();if(gain<=0.f)return;
            // ==== Hall of Meat ==== TU3 824955B8: beside its menu sound a record can have one of the Hall of Meat bank's (HOMTrigger, slot
            // 2: the bones' cracks), not before the last one's own wait (ms) has passed
            const auto hom=sound_db->resolve_field(*c,0x845A10052522A2FBull),wait=sound_db->resolve_field(*c,0x9DAD777AFEA4E73Cull);
            if(const int trigger=hom&&hom->value?hom->value->as_int32():0;trigger&&fe_engine&&hom_sound_wait<=0.f){
                hom_sound_wait=wait&&wait->value?static_cast<float>(wait->value->as_int32())*0.001f:0.f;
                auto& engine=viewer::audio::rwac::AudioEngine::get();auto guard=engine.lock();
                const bool queued=fe_hud.play(0,2,trigger,gain);
                std::cout<<"FE_SOUND_PLAY "<<record<<" hall of meat sample="<<trigger<<" level="<<gain<<" engine="<<(queued?"queued":"no free slot")<<'\n';}
            if(sample<1)return;
            const float master_gain=mixmap_audio?static_cast<float>(mixmap_audio->level(viewer::audio::mixmap_keys::master,0))/32767.f:14568.f/32767.f;
            if(fe_engine){ // PlayFEHudSplice: bank 5 (sk8_menu), the record's sound and level
                auto& engine=viewer::audio::rwac::AudioEngine::get();auto guard=engine.lock();
                const bool queued=fe_hud.play(0,5,sample,gain);
                std::cout<<"FE_SOUND_PLAY "<<record<<" sample="<<sample<<" level="<<gain<<" engine="<<(queued?"queued":"no free slot")<<'\n';
                return;}
            frontend_sound->render(static_cast<std::uint32_t>(sample),gain*master_gain*audio_volume*settings_.sfx_volume);
            const auto& pcm=frontend_sound->pcm();
            std::size_t nonzero=0;std::int32_t peak=0;
            for(const auto value:pcm){const auto magnitude=std::abs(static_cast<std::int32_t>(value));nonzero+=magnitude!=0;peak=std::max(peak,magnitude);}
            frontend_sound->play();
            std::cout<<"FE_SOUND_PLAY "<<record<<" sample="<<sample<<" frames="<<pcm.size()/6
                     <<" nonzero_samples="<<nonzero<<" peak="<<peak<<'\n';
        };
        for(const auto& cue:std::exchange(native_sounds_,{}))dispatch_sound(cue);
        for(const auto& cue:crossbar->take_sounds())dispatch_sound(cue);
        if(challenge_map)for(const auto& cue:challenge_map->take_sounds())dispatch_sound(cue);
        if(hud_central){for(const auto& cue:hud_central->sounds)dispatch_sound(cue);hud_central->sounds.clear();}
        if(chyron){for(const auto& cue:chyron->sounds)dispatch_sound(cue);chyron->sounds.clear();}
        if(hud_objective){for(const auto& cue:hud_objective->sounds)dispatch_sound(cue);hud_objective->sounds.clear();}
        if(owned_it_){for(const auto& cue:owned_it_->sounds)dispatch_sound(cue);owned_it_->sounds.clear();owned_it_->requests.clear();}
        if(photo_treatment_){for(const auto& cue:photo_treatment_->sounds)dispatch_sound(cue);photo_treatment_->sounds.clear();photo_treatment_->requests.clear();}
        if(killed_it_){for(const auto& cue:killed_it_->sounds)dispatch_sound(cue);killed_it_->sounds.clear();
            for(const auto& r:killed_it_->requests)std::cout<<"KILLED_IT movie request "<<r<<" (render effect not ported)\n";killed_it_->requests.clear();}
        for(auto* screen:{end_challenge_.get(),end_failed_.get(),end_table_.get(),end_throwdown_.get(),end_photo_.get(),end_teams_.get(),end_magazine_.get()})if(screen){for(const auto& cue:screen->sounds)dispatch_sound(cue);screen->sounds.clear();}
        if(reward_summary_){for(const auto& cue:reward_summary_->sounds)dispatch_sound(cue);reward_summary_->sounds.clear();}
        if(milestone_unlock_){for(const auto& cue:milestone_unlock_->sounds)dispatch_sound(cue);milestone_unlock_->sounds.clear();}
        if(teammate_unlock_){for(const auto& cue:teammate_unlock_->sounds)dispatch_sound(cue);teammate_unlock_->sounds.clear();}
        pause_vertices.clear(); pause_batches.clear();
        // Game Settings > HUD (+0xA4): free skate hides the trick display (StartInGame 0x825D99C8 / 0x825DA2A0); other modes always show it.
        const bool free_play=crossbar_model->mode().key.starts_with("FreePlay"),hud=settings_.hud||!free_play;
        // The in-game HUD is off while an FE state is up over the game: the pause stack, and (INFERRED from the retail capture: no
        // leaderboard behind "Player 2 ready!" though spot_battle never hides it) Party Play's ready screen, FE state 32.
        // The end-of-challenge result too (FrontEnd.OpenContinueRetryDialog -> PushState(4) FrontEndState_EndChallengeOptions, OnEnter
        // 825F0CE8 clears the central HUD; the retail capture has no objective card, timer or trick display under the card).
        // The object dropper / park editor and its quick menu leave the HUD on in a challenge: the park lessons' goals (FE states 53 / 54, 825C79E0).
        const bool building=object_dropper_open()&&park_edit_.in_challenge;
        const bool hud_off=(pause_fe->active()&&!building)||(party_start_&&party_start_->is_open())||std::exchange(party_nis_,false)||end_challenge_active()||challenge_no_hud_;
        if(!loading_outro){party_black(party_fade_[0]);party_black(challenge_fade_);} // the challenge effect fade, under the HUD (set_party_fade, set_challenge_effects)
        const auto hud_vertices=static_cast<std::ptrdiff_t>(pause_vertices.size()),hud_batches=static_cast<std::ptrdiff_t>(pause_batches.size());
        if(trick_display&&hud&&!hud_off&&!loading_outro){trick_display->update(dt);if(!trick_display_hidden_)trick_display->render(pause_vertices,pause_batches);} // (hidden, it still runs: no old trick when it is back)
        if(hud_central&&!hud_off&&!loading_outro){hud_central->update(dt);hud_central->render(pause_vertices,pause_batches);} // central challenge messages
        if(killed_it_&&!hud_off&&!loading_outro){killed_it_->update(dt);killed_it_->render(pause_vertices,pause_batches);} // ==== career chain ==== KILLED IT stamp
        if(owned_it_&&!hud_off&&!loading_outro){owned_it_->update(dt);owned_it_->render(pause_vertices,pause_batches);} // ==== career story ==== OWNED crest
        if(hud_objective&&!loading_outro){hud_objective->update(dt);if(!hud_off)hud_objective->render(pause_vertices,pause_batches);} // original bottom-right challenge objective card
        if(hud_distance&&!hud_off&&!loading_outro){hud_distance->update(dt);hud_distance->render(pause_vertices,pause_batches);} // original distance meter movie
        if(hud_timer_){if(!hud_off&&!loading_outro){hud_timer_->update(dt);hud_timer_->render(pause_vertices,pause_batches);} // original challenge timer movie
            for(const auto& cue:std::exchange(hud_timer_->sounds,{}))dispatch_sound(cue);}
        if(hud_leaderboard_&&!hud_off&&!loading_outro){hud_leaderboard_->update(dt);hud_leaderboard_->render(pause_vertices,pause_batches);} // ==== Party Play ==== leaderboard
        if(contest_leaderboard_&&!hud_off&&!loading_outro){contest_leaderboard_->update(dt);contest_leaderboard_->render(pause_vertices,pause_batches);} // ==== career story ==== the standings box
        if(contest_dpo_&&!hud_off&&!loading_outro){contest_dpo_->update(dt);contest_dpo_->render(pause_vertices,pause_batches);} // ==== career story ==== the DPO box
        // the round minimap: in Free Play by Game Settings > Mini-map (+0x9E) too; no front-end page has it
        if(hud_minimap_&&hud_minimap_->showing()&&hud&&(settings_.minimap||!free_play)&&!hud_off&&!loading_outro&&!result_or_reward_active()&&!map_tutorial_on_){hud_minimap_->update(dt);hud_minimap_->render(pause_vertices,pause_batches);}
        if(hud_abd_&&hud_abd_->showing()&&!hud_off&&!loading_outro){hud_abd_->update(dt);hud_abd_->render(pause_vertices,pause_batches);} // ==== Party Play ==== S.K.A.T.E. column
        if(hud_dpo_&&hud_dpo_->showing()&&!hud_off&&!loading_outro){hud_dpo_->update(dt);hud_dpo_->render(pause_vertices,pause_batches);} // ==== Party Play ==== DPO bar
        if(hud_homscoring_&&!hud_off&&!loading_outro){hud_homscoring_->update(dt);hud_homscoring_->render(pause_vertices,pause_batches);} // ==== Party Play ==== HoM score (plays its outro)
        if(hud_throwmes_&&!hud_off&&!loading_outro){hud_throwmes_->update(dt);hud_throwmes_->render(pause_vertices,pause_batches);} // ==== Party Play ==== letters (the movie hides itself)
        if(hud_countdown_){if(!hud_off&&!loading_outro){hud_countdown_->update(dt);hud_countdown_->render(pause_vertices,pause_batches);} // ==== Party Play ==== 3-2-1-GO
            for(const auto& cue:std::exchange(hud_countdown_->sounds,{}))dispatch_sound(cue);}
        if(hud_spotfound_){if(!pause_fe->active()&&!loading_outro){hud_spotfound_->update(dt);hud_spotfound_->render(pause_vertices,pause_batches);} // ==== Party Play ==== spot intro banner
            for(const auto& cue:std::exchange(hud_spotfound_->sounds,{}))dispatch_sound(cue);}
        if(hud_tutorial_&&!hud_off&&!building&&!loading_outro){hud_tutorial_->update(dt);hud_tutorial_->render(pause_vertices,pause_batches);} // ==== career chain ==== tutorial callout
        // Nothing of the HUD beside the open LB quick menu (82668A40: HUDManager2's group filter, +796 = "phonelist") nor on the pages that are
        // no part of the pause menu (the front end's bit of its +24): a sign-up poster, the rewards, a new teammate, the map tutorial. It all runs on.
        const bool quick_menu=phone_list&&phone_list->is_open();
        const bool page=reward_summary_active()||milestone_unlock_active()||teammate_unlock_active()||map_tutorial_on_||entry_model.view==assets::MissionEntryModel::View::confirmation;
        if(quick_menu||page){pause_vertices.erase(pause_vertices.begin()+hud_vertices,pause_vertices.end());pause_batches.erase(pause_batches.begin()+hud_batches,pause_batches.end());}
        if(!hud_off&&!loading_outro)for(const auto& a:chase_arrows_){ // ==== peds ==== ChaseArrowMan: RenderOnScreenArrow 825E31F8 / RenderOffScreenArrow 825E2DF0
            // the quad hangs below its anchor, its corners turned by pi (RotatePoint): the picture upside down (uv turned over)
            const float hw=a.size*.5f,h=a.size,c=std::cos(a.angle),s=std::sin(a.angle);
            const float corners[6][4]={{-hw,0.f,1.f,1.f},{hw,0.f,0.f,1.f},{hw,h,0.f,0.f},{-hw,0.f,1.f,1.f},{hw,h,0.f,0.f},{-hw,h,1.f,0.f}};
            const auto first=static_cast<std::uint32_t>(pause_vertices.size());
            for(const auto& k:corners){render::UiVertex v;const float rx=k[0]*c-k[1]*s,ry=k[0]*s+k[1]*c;
                v.position[0]=a.x+rx/a.aspect;v.position[1]=a.y+ry;v.uv[0]=k[2];v.uv[1]=k[3];
                v.colour[0]=v.colour[1]=v.colour[2]=v.colour[3]=1.f;v.texture=a.texture;pause_vertices.push_back(v);}
            pause_batches.push_back(render::UiBatch{first,6u,false});
        }
        if(!loading_outro)party_black(party_fade_[1]); // ==== Party Play ==== the FE loading fader (set_party_fade), over the HUD
        party_fade_={0.f,0.f};
        for(auto* screen:{end_challenge_.get(),end_failed_.get(),end_table_.get(),end_throwdown_.get(),end_photo_.get(),end_teams_.get(),end_magazine_.get()})if(screen&&screen->is_open()){screen->update(dt);if(!pause_fe->active()&&!loading_outro)screen->render(pause_vertices,pause_batches);} // end-of-challenge result
        { // ==== challenge result ==== Progression.LockForPresentation (the result graph's end_options [9016fb36] -> 82838708 -> sub_827CFBA8,
          // before OpenContinueRetryDialog): PauseMan::Push(6) pauses the game (main.cpp holds its ticks on presentation_locked()) and FE blur
          // flag B blurs the frozen frame without darkening it (sub_825D8E68). Not for the photo picker, and not for a contest's round results: the
          // page itself (FE state 4) holds the game there, and its script never locks. UnlockFromPresentation (827CFC58)
          // comes with a retry or with the challenge's exit after the reward / teammate screens (827CD298 ...): HOST, while those screens are open.
            // Nor over a celebration, which opens its results itself: there the graph locks with the answer.
            const bool result_up=end_challenge_active()&&!cutscene_&&!(end_photo_&&end_photo_->is_open()),after=reward_summary_active()||milestone_unlock_active()||teammate_unlock_active();
            const bool lock=result_up||after,lit=after||(result_up&&end_lit_);
            pause_fe->hold_lit_blur(lit);
            if(lock!=presentation_lock_){presentation_lock_=lock;std::cout<<"PRESENTATION "<<(lock?lit?"locked (game paused, lit blur)":"locked (game paused)":"unlocked")<<'\n';}
        }
        if(party_start_){ // ==== Party Play ==== the ready screen (partyplay/partyplay_start, FE state 32)
            // The world behind it is the FE background blur at its normal floors (tint 90 / 85 / 81, FeBlur sub_825C08B0, the tint in
            // both blur passes: x0.125 / 0.111 / 0.101). The retail capture (60 fps, research/PARTY_PLAY.md 11) fades down in equal
            // steps on every channel (tint 240, 195, 165, 135, 105: 15 per FE update) and then splits R > G > B at x0.114 / 0.100 / 0.080,
            // which only the normal floors do (the dark flag's 30 / 30 / 30 is x0.014, grey). FE state 32 asks for it itself (byte 4 of its row).
            if(party_start_->is_open()){if(!pause_fe->active())pause_fe->hold_pause_blur(false);party_blur_=true;}
            else if(std::exchange(party_blur_,false)&&!pause_fe->active())pause_fe->release_pause_blur();
        }
        if(party_start_&&party_start_->is_open()){party_start_->update(dt);if(!pause_fe->active()&&!loading_outro)party_start_->render(pause_vertices,pause_batches);} // ==== Party Play ==== ready screen
        if(throwdown_results_&&throwdown_results_->is_open()){ // ==== Party Play ==== results
            static const bool td_trace=[]{char* e=nullptr;std::size_t n=0;const bool on=_dupenv_s(&e,&n,"SKATE3_TRACE_THROWDOWN")==0&&e;std::free(e);return on;}();
            if(td_trace)std::cerr<<"THROWDOWN update"<<std::endl;
            throwdown_results_->update(dt);
            if(td_trace)std::cerr<<"THROWDOWN render"<<std::endl;
            if(!pause_fe->active()&&!loading_outro)throwdown_results_->render(pause_vertices,pause_batches);
            if(td_trace)std::cerr<<"THROWDOWN done"<<std::endl;}
        if(throwdown_results_){for(const auto& cue:throwdown_results_->sounds)dispatch_sound(cue);throwdown_results_->sounds.clear();}
        if(end_popup_&&end_popup_->is_open()){end_popup_->update(dt);if(!pause_fe->active()&&!loading_outro)end_popup_->render(pause_vertices,pause_batches);} // ==== Party Play ==== 0xD5 / 0xD9
        if(reward_summary_&&reward_summary_->is_open()){reward_summary_->update(dt);if(!pause_fe->active()&&!loading_outro)reward_summary_->render(pause_vertices,pause_batches);} // ==== career chain ==== rewards
        if(milestone_unlock_&&milestone_unlock_->is_open()){milestone_unlock_->update(dt);if(!pause_fe->active()&&!loading_outro)milestone_unlock_->render(pause_vertices,pause_batches);} // ==== career story ==== milestone unlock
        if(teammate_unlock_&&teammate_unlock_->is_open()){teammate_unlock_->update(dt);if(!pause_fe->active()&&!loading_outro)teammate_unlock_->render(pause_vertices,pause_batches);
            if(name_entry_&&name_entry_->is_open()){name_entry_->update(dt);if(!pause_fe->active()&&!loading_outro)name_entry_->render(pause_vertices,pause_batches);}} // ==== career story ==== teammate unlock + its name keyboard
        // On Screen Help (HUDManager2::Update 0x82C0F870: visible &= IsEnabled, OnShow / OnHide on change).
        for(auto* overlay:std::initializer_list<assets::RetailScreen*>{manual_meter_.get(),trick_analyzer_.get()}){
            if(!overlay)continue;
            const bool flag=overlay==manual_meter_.get()?settings_.manual_meter:settings_.trick_analyzer;
            if(overlay==manual_meter_.get())manual_meter_->set_enabled(flag&&hud);else trick_analyzer_->set_enabled(flag&&hud);
            overlay->update(dt);
            if(!pause_fe->active()&&!loading_outro&&flag&&hud&&!challenge_no_hud_&&!quick_menu&&!page)overlay->render(pause_vertices,pause_batches);
        }
        if(phone_list){if(pause_fe->active())phone_list->close();else if(!loading_outro){phone_list->update(dt);phone_list->render(pause_vertices,pause_batches);}}
        // (the sign-up prompt stays under the reward screens: not drawn while one is open)
        if(entry_screen){entry_screen->update(dt);if(!pause_fe->active()&&!reward_summary_active()&&!milestone_unlock_active()&&!teammate_unlock_active()&&!challenge_no_hud_&&!quick_menu)entry_screen->render(pause_vertices,pause_batches);}
        // ==== career story ==== the front end's black round a challenge's start is over the poster too, with the loading wheel in it (825E69A0)
        party_black(challenge_screen_);
        if(challenge_screen_>=.9f&&boot_wheel_&&!loading_outro&&!(save_indicator_&&save_indicator_->visible())){boot_wheel_->update(dt);boot_wheel_->render(pause_vertices,pause_batches);}
        if(cutscene_){ // ==== cutscenes ==== nothing of the HUD above but what the scene itself has put up: a spot's title, its results
            pause_vertices.clear();pause_batches.clear();
            if(!pause_fe->active()&&!loading_outro){
                if(hud_spotfound_)hud_spotfound_->render(pause_vertices,pause_batches);
                if(const auto* screen=open_end_screen())screen->render(pause_vertices,pause_batches);
                if(end_popup_&&end_popup_->is_open())end_popup_->render(pause_vertices,pause_batches);}}
        for(const auto& [movie,screen]:nis_overlays_)if(screen->is_open()){screen->update(dt);if(!pause_fe->active()&&!loading_outro)screen->render(pause_vertices,pause_batches);} // (closing, also after the scene)
        // ==== career story ==== the photo scene's snapshot (FrontEndState_NIS's PhotoTreatment screen: part of the scene, over it)
        if(photo_treatment_&&!loading_outro){photo_treatment_->update(dt);photo_treatment_->render(pause_vertices,pause_batches);}
        if(map_tutorial_on_&&map_tutorial_){ // ==== career story ==== the map tutorial over the game (FE state 71)
            map_tutorial_->update(dt);map_tutorial_seconds_+=dt;
            // the world behind it: the FE background blur at its normal floors, dark (the user's retail clip of the tutorial after
            // First Thrasher Photo shows the blurred, darkened game behind the menus; as Party Play's FE state 32)
            if(!pause_fe->active())pause_fe->hold_pause_blur(false);
            map_tutorial_->render(pause_vertices,pause_batches);
            for(const auto& cue:map_tutorial_->sounds)dispatch_sound(cue);map_tutorial_->sounds.clear();
            for(const auto& r:map_tutorial_->requests)std::cout<<"MAP_TUTORIAL request "<<r<<std::endl;map_tutorial_->requests.clear();
            if(map_tutorial_->outro_complete()||map_tutorial_seconds_>60.){ // (60 s: a safety net; the movie is ~1400 frames, ~22 s)
                std::cout<<"MAP_TUTORIAL ended at frame "<<map_tutorial_->root_frame()<<" after "<<map_tutorial_seconds_<<" s"<<(map_tutorial_->outro_complete()?" (OutroComplete)":" (timeout)")<<std::endl;
                for(const auto& m:map_tutorial_->missing())std::cout<<"MAP_TUTORIAL native not answered: "<<m<<std::endl;
                map_tutorial_->hide();map_tutorial_on_=false;if(!pause_fe->active())pause_fe->release_pause_blur();}}
        pause_fe->render(pause_vertices,pause_batches);
        // ==== career story ==== a challenge's tutorial callout is over the object dropper's own screen (DIY Skate Park: "Create a new ramp",
        // "Select the ramp" with the button glyphs while the dropper's own legend is hidden; user play 2026-11-25)
        if(hud_tutorial_&&building&&!loading_outro){hud_tutorial_->update(dt);hud_tutorial_->render(pause_vertices,pause_batches);}
        if(chyron&&!loading_outro){chyron->update(dt);chyron->render(pause_vertices,pause_batches);} // ==== music ==== now playing, over the menus too
        if(subtitles_){subtitles_->update(dt);if(settings_.subtitles&&!movie_overlay_&&!loading_outro)subtitles_->render(pause_vertices,pause_batches);} // ==== subtitles ==== over every page
        watch_save_screens();
        update_save_indicator(dt);
        if(loading_outro&&loading_screen){
            if(compact_loading_){if(viewer.character_pose_ready())loading_outro=false;else{loading_screen->update(dt);loading_screen->render_black_transition(pause_vertices,pause_batches);}}
            else{loading_screen->update(dt);loading_screen->render(pause_vertices,pause_batches);if(loading_screen->outro_complete())loading_outro=false;}
        }
        render_save_indicator();save_icon_shot_frame(viewer);
        // ==== cutscenes ==== the black fade over the HUD and the menus
        if(const float alpha=screen_fade_;alpha>0.f&&movie_slot_){const bool white=screen_fade_white_;
            const auto first=static_cast<std::uint32_t>(pause_vertices.size());
            const float corners[6][2]={{-1.f,-1.f},{1.f,-1.f},{1.f,1.f},{-1.f,-1.f},{1.f,1.f},{-1.f,1.f}};
            for(const auto& c:corners){render::UiVertex v;v.position[0]=c[0];v.position[1]=c[1];v.uv[0]=v.uv[1]=.5f;
                v.colour[0]=v.colour[1]=v.colour[2]=white?1.f:0.f;v.colour[3]=alpha;v.texture=white?0xffffffffu:*movie_slot_;pause_vertices.push_back(v);}
            pause_batches.push_back(render::UiBatch{first,6u,false});
        }
        if(boot_black_){ // ==== startup sequence ==== black, then the open boot screen; nothing of the game's own UI under it
            pause_vertices.clear();pause_batches.clear();
            if(movie_slot_){
                const auto first=static_cast<std::uint32_t>(pause_vertices.size());
                const float corners[6][2]={{-1.f,-1.f},{1.f,-1.f},{1.f,1.f},{-1.f,-1.f},{1.f,1.f},{-1.f,1.f}};
                for(const auto& c:corners){render::UiVertex v;v.position[0]=c[0];v.position[1]=c[1];v.uv[0]=v.uv[1]=.5f;
                    v.colour[0]=v.colour[1]=v.colour[2]=0.f;v.colour[3]=1.f;v.texture=*movie_slot_;pause_vertices.push_back(v);}
                pause_batches.push_back(render::UiBatch{first,6u,false});
            }
            const bool past_title=boot_wheel_on_||(boot_warning_&&boot_warning_->is_open())||(boot_scan_&&boot_scan_->is_open()); // FE 22 popped: its outro is cut
            for(auto* screen:std::initializer_list<assets::RetailScreen*>{boot_language_.get(),boot_legal_.get(),boot_press_.get(),boot_warning_.get(),boot_scan_.get()})
                if(screen&&screen->is_open()){screen->update(dt);if(!(past_title&&screen==boot_press_.get()))screen->render(pause_vertices,pause_batches);}
            if(new_career_&&new_career().running()){
                new_career_->update(dt);new_career_->render(pause_vertices,pause_batches);
                if(new_career_->choosing_camera()&&camera_previews_){ // the low and the high camera's film (82609F30), 256 x 144 around (504, 420) and (776, 420)
                    const float wide=(16.f/9.f)/viewer.render_aspect();
                    for(std::size_t k=0;k<2;++k){
                        const auto first=static_cast<std::uint32_t>(pause_vertices.size());
                        constexpr float corners[6][2]={{0.f,0.f},{1.f,0.f},{1.f,1.f},{0.f,0.f},{1.f,1.f},{0.f,1.f}};
                        for(const auto& c:corners){render::UiVertex v;v.position[0]=(((k?776.f:504.f)-128.f+c[0]*256.f)/640.f-1.f)*wide;v.position[1]=(348.f+c[1]*144.f)/360.f-1.f;
                            v.uv[0]=c[0];v.uv[1]=c[1];v.colour[0]=v.colour[1]=v.colour[2]=v.colour[3]=1.f;v.texture=(*camera_preview_slots_)[k];pause_vertices.push_back(v);}
                        pause_batches.push_back(render::UiBatch{first,6u,false});
                    }
                }
            }
            if(boot_wheel_&&boot_wheel_on_){boot_wheel_->update(dt);boot_wheel_->render(pause_vertices,pause_batches);}
        }
        if(movie_overlay_&&movie_slot_){ // ==== story movies ==== last, over the HUD and the menus
            const auto quad=[&](float half_w,float half_h,float shade){
                const auto first=static_cast<std::uint32_t>(pause_vertices.size());
                const float corners[6][4]={{-half_w,-half_h,0.f,0.f},{half_w,-half_h,1.f,0.f},{half_w,half_h,1.f,1.f},{-half_w,-half_h,0.f,0.f},{half_w,half_h,1.f,1.f},{-half_w,half_h,0.f,1.f}};
                for(const auto& c:corners){render::UiVertex v;v.position[0]=c[0];v.position[1]=c[1];v.uv[0]=c[2];v.uv[1]=c[3];
                    v.colour[0]=v.colour[1]=v.colour[2]=shade;v.colour[3]=1.f;v.texture=*movie_slot_;pause_vertices.push_back(v);}
                pause_batches.push_back(render::UiBatch{first,6u,false});};
            quad(1.f,1.f,0.f); // black behind the picture (its texels are opaque; the colour takes them to black)
            const float fit=movie_screen_aspect_>0.f?movie_aspect_/movie_screen_aspect_:1.f;
            quad(fit<1.f?fit:1.f,fit<1.f?1.f:1.f/fit,1.f);
            if(subtitles_&&settings_.subtitles)subtitles_->render(pause_vertices,pause_batches);
            if(new_career_)new_career_->render_prompt(pause_vertices,pause_batches);
            if(film_prompt_&&film_prompt_->shown){film_prompt_->update(dt);film_prompt_->render(pause_vertices,pause_batches);}
        }
        viewer.set_ui_frame(pause_vertices,pause_batches);
        const auto& fe_blur=pause_fe->blur();
        render::ScreenBlur screen_blur;
        screen_blur.enabled=fe_blur.enabled;
        screen_blur.radius[0]=fe_blur.radius[0]; screen_blur.radius[1]=fe_blur.radius[1];
        for(int c=0;c<3;++c) screen_blur.tint[c]=static_cast<float>(fe_blur.tint[c])/255.f;
        screen_blur.tint[3]=0.f;
        if(replay_active()||object_dropper_open()||cas_open())screen_blur.enabled=false; // replay editor / park editor / Create-A-Skater: the world shows unblurred
        for(auto& [slot,texture]:cas_thumb_uploads_)viewer.update_ui_texture(slot,texture);
        cas_thumb_uploads_.clear();
        if(const float grain=(std::max)(teleport_progress,challenge_grain_);!pause_fe->active()&&grain>0.f){ // the teleport static (see set_teleport_progress)
            // TU3's noise pass with no blur: the FE blur passes at radius 0 and tint 1 copy the scene, the last one adds the grain.
            screen_blur=render::ScreenBlur{};
            screen_blur.enabled=true;screen_blur.noise=true;
            marker_noise(screen_blur,(std::min)(grain,1.f)); // (std::min): windows.h min macro in the UI tests
        }
        viewer.set_screen_blur(screen_blur);
        const auto& events=crossbar->events();
        for(;logged_events<events.size();++logged_events) std::cout << "FE " << events[logged_events] << "\n";
        for(;logged_fe_events<pause_fe->events.size();++logged_fe_events) std::cout << "FE " << pause_fe->events[logged_fe_events] << "\n";
        if (challenge_map) {
            const auto& map_events=challenge_map->events();
            if (map_events.size() < logged_map_events) logged_map_events = 0;
            for(;logged_map_events<map_events.size();++logged_map_events) std::cout << "FE map " << map_events[logged_map_events] << "\n";
        }
    }
    // ---- Original loading screen (screens/main/tiploader + the autosave wheel) ----
    void compact_loading(bool value){compact_loading_=value;}
    bool has_loading_screen() const { return static_cast<bool>(loading_screen); }
    void begin_loading() { if(loading_screen) { refresh_loading_stats();loading_screen->restart(); loading_clock = std::chrono::steady_clock::now();loading_frames=0;loading_max_gap=0; } }
    // One animated loading frame on `viewer` (a placeholder viewer that owns the window). Returns false once the window was closed.
    bool tick_loading(DebugViewer& viewer) {
        if(!loading_screen) return true;
        const auto now=std::chrono::steady_clock::now();
        const double elapsed=std::chrono::duration<double>(now-loading_clock).count();
        loading_max_gap=(std::max)(loading_max_gap,elapsed);++loading_frames;
        const double dt=(std::min)(0.1,elapsed);
        loading_clock=now;
        loading_screen->update(dt);
        pause_vertices.clear(); pause_batches.clear();
        update_save_indicator(dt);
        if(compact_loading_)loading_screen->render_black_transition(pause_vertices,pause_batches);else loading_screen->render(pause_vertices,pause_batches);
        render_save_indicator();save_icon_shot_frame(viewer);
        // ==== loading tips ==== test hooks: SKATE3_TEST_LOADING_SHOT=<png> captures the populated loading picture 15 frames after
        // the intro; with SKATE3_TEST_LOADING_HOLD=<seconds> the first load holds that long (TU3 loads take far longer) and
        // <png stem>-<second>.png is captured every second.
        static const std::string loading_shot=[]{char* e=nullptr;std::size_t n=0;std::string s;if(_dupenv_s(&e,&n,"SKATE3_TEST_LOADING_SHOT")==0&&e)s=e;std::free(e);return s;}();
        static const int loading_hold=[]{char* e=nullptr;std::size_t n=0;int s=0;if(_dupenv_s(&e,&n,"SKATE3_TEST_LOADING_HOLD")==0&&e)s=std::atoi(e);std::free(e);return s;}();
        static int after_intro=-1;static bool holding=false,held=false;static std::chrono::steady_clock::time_point hold_start;static int hold_shot=-1;
        if(!loading_shot.empty()&&loading_screen->intro_complete()){
            ++after_intro;
            if(loading_hold<=0&&after_intro==15){viewer.request_screenshot(loading_shot);std::cout<<"LOADING_SHOT "<<loading_shot<<'\n';}
            if(holding){const int second=static_cast<int>(std::chrono::duration<double>(now-hold_start).count());
                if(second>hold_shot){hold_shot=second;auto p=std::filesystem::path(loading_shot);p.replace_filename(p.stem().string()+"-"+std::to_string(second)+".png");
                    viewer.request_screenshot(p);std::cout<<"LOADING_SHOT "<<p.string()<<'\n';}}
        }
        viewer.set_ui_frame(pause_vertices,pause_batches);
        viewer.set_screen_blur(render::ScreenBlur{});
        const bool open=viewer.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        if(open&&loading_hold>0&&!loading_shot.empty()&&!holding&&!held&&after_intro>=0){
            holding=true;hold_start=std::chrono::steady_clock::now();
            while(std::chrono::steady_clock::now()-hold_start<std::chrono::seconds(loading_hold))if(!tick_loading(viewer))break;
            holding=false;held=true;
        }
        return open;
    }
    // Fade the loading screen out over the world that just finished loading (its own outro timeline).
    void begin_loading_outro() { if(compact_loading_){loading_outro=true;return;} if(loading_screen) { loading_screen->begin_outro(); loading_outro=true; } }
    void adopt_loading(PauseMenuHost& other) { compact_loading_=other.compact_loading_;loading_screen=std::move(other.loading_screen);loading_clock=other.loading_clock;loading_frames=other.loading_frames;loading_max_gap=other.loading_max_gap;
        if(other.save_indicator_){save_indicator_=std::move(other.save_indicator_);seen_writes_=other.seen_writes_;} } // the save icon keeps its time across the reload
    // ==== saves ==== a host that does not adopt the loading screen (other UI resources) still takes over the save icon: it stays
    // up for TU3's 3.0 s at the same place (save_indicator.hpp State), and writes the old host had not shown yet are not lost
    void adopt_save_icon(PauseMenuHost& other){
        if(&other==this)return;
        seen_writes_=other.seen_writes_;
        if(save_indicator_&&other.save_indicator_)save_indicator_->restore(other.save_indicator_->state());
    }
    void report_loading() const { std::cout<<"LOADING presentation frames="<<loading_frames<<" max_gap_ms="<<loading_max_gap*1000.0;
        if(loading_screen){std::cout<<" modules=";for(std::size_t i=0;i<loading_screen->shown_modules().size();++i)std::cout<<(i?",":"")<<loading_screen->shown_modules()[i];
            std::cout<<" coach_frank="<<(loading_screen->last_coach_frank().empty()?"-":loading_screen->last_coach_frank())<<" hint="<<(loading_screen->last_hint().empty()?"-":loading_screen->last_hint());}
        std::cout<<'\n'; }
    // Legacy blocking presentation (kept for reference): plays the intro for at least `minimum_frames` presented frames.
    bool show_loading(DebugViewer& viewer, unsigned minimum_frames = 72) {
        if(!loading_screen) return true;
        refresh_loading_stats();
        loading_screen->restart();
        render::ScreenBlur no_blur;
        for(unsigned n=0;n<300&&(n<minimum_frames||!loading_screen->intro_complete());++n) {
            loading_screen->update(1.0/60.0);
            pause_vertices.clear(); pause_batches.clear();
            if(compact_loading_)loading_screen->render_black_transition(pause_vertices,pause_batches);else loading_screen->render(pause_vertices,pause_batches);
            viewer.set_ui_frame(pause_vertices,pause_batches);
            viewer.set_screen_blur(no_blur);
            if(!viewer.frame()) return false;
        }
        std::cout << "LOADING screen shown (original tiploader movie)\n";
        for(const auto& m:loading_screen->missing())std::cout<<"LOADING unhandled host call "<<m<<"\n";
        for(const auto& w:loading_screen->warnings())std::cout<<"LOADING warning "<<w<<"\n";
        return true;
    }
    const char* status() const {
        return pause_fe->active()?(pause_fe->in_challenge_map()?"PAUSED | Challenge Map | B back, Y legend":"PAUSED | Start resumes"):"";
    }

private:
    std::vector<std::string> roster_unlocks_;
    bool roster_all_=false;
    assets::WelcomeSetupModel welcome_model;
    std::unique_ptr<assets::WelcomeSetupScreen> welcome_setup;
    PauseMenuHost()=default;

    static std::vector<std::uint8_t> read(const std::filesystem::path& path) {
        skate3::io::ifstream f(path, std::ios::binary);
        if (!f) throw std::runtime_error("cannot open menu asset: " + path.string());
        return skate3::io::read_rest(f);
    }

    std::filesystem::path db_path_;
    std::optional<assets::ProfileProgression> career_progression_;

    // The FE strings of `language` (LanguageManager::LoadLanguage 82D083D8: data\fe\languages\<language>\LANGUAGE_<Name>_Global /
    // _HISTOGRAM_skate3ng.BIN from miscboot.big), then every installed DLC pack's strings in that language as fallbacks.
    static std::shared_ptr<assets::AptLocalization> build_localization(const assets::RetailFrontendFiles& frontend_files,const std::string& language){
        const auto [global_bytes,histogram_bytes]=frontend_files.language(language);
        auto localization=std::make_shared<assets::AptLocalization>(assets::AptLocalization::parse(global_bytes,histogram_bytes));
        std::vector<std::shared_ptr<assets::AptLocalization>> dlc_strings;
        // ==== DLC ==== every installed pack's strings (TU3 loads dlcbig:data\fe\languages\<lang>\*.BIN, sub_826DAB98), e.g.
        // the DLC clothing names Edit Skater shows (ID_CAC_PART_...): LANGUAGE_English_<x>_skate3ng-dlc_<x>.BIN + its HISTOGRAM
        const std::string folder="data/fe/languages/"+language+"/";
        for(const auto& big:assets::find_dlc_bigs())try{
            const assets::BigArchive pack(big);
            const assets::BigEntry* category=nullptr;const assets::BigEntry* histogram=nullptr;
            for(const auto& e:pack.entries()){
                std::string p=e.path;for(auto& c:p)c=c=='\\'?'/':static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if(!p.starts_with(folder)||!p.ends_with(".bin"))continue;
                (p.find("_histogram_")!=std::string::npos?histogram:category)=&e;
            }
            if(category&&histogram)dlc_strings.push_back(std::make_shared<assets::AptLocalization>(assets::AptLocalization::parse(pack.read(*category),pack.read(*histogram))));
        }catch(const std::exception& e){std::cerr<<"DLC strings of "<<big.string()<<" unavailable: "<<e.what()<<'\n';}
        for(std::size_t k=dlc_strings.size();k-->1;)dlc_strings[k-1]->set_fallback(dlc_strings[k]);
        if(!dlc_strings.empty())localization->set_fallback(dlc_strings.front());
        return localization;
    }
public:
    // ==== startup sequence ==== FrontEndManager::ChangeLanguage 825DF1B8 (the boot's language select): the strings of every screen
    // reloaded in place (the screens keep the pointer), the crossbar's rows named again. Audio and movies stay English (TU3's other
    // folders are not traced).
    void set_language(const std::string& language){
        if(language==assets::apt_language())return;
        try{
            const assets::RetailFrontendFiles files(db_path_.parent_path());
            auto fresh=build_localization(files,language);
            assets::set_apt_language(language);
            if(pause_localization)*pause_localization=std::move(*fresh);else pause_localization=fresh;
            if(crossbar_model&&crossbar_tables){
                const auto progress=crossbar_model->progression;const auto facts=crossbar_model->facts;const auto mode=crossbar_model->mode().key;
                *crossbar_model=assets::CrossbarMenuModel(*crossbar_tables,pause_localization.get(),mode);
                crossbar_model->progression=progress;crossbar_model->facts=facts;
            }
            if(new_career().active())settings_.subtitles=language=="italian"||language=="spanish"||language=="dutch"; // a new profile's option: these have no voices of their own
            std::cout<<"LANGUAGE "<<language<<" (the front end's strings reloaded)\n";
        }catch(const std::exception& e){std::cout<<"LANGUAGE "<<language<<" not loaded: "<<e.what()<<" (kept "<<assets::apt_language()<<")\n";}
    }
private:
    void build(PauseMenuOptions& o, const assets::RetailFrontendFiles& frontend_files) {
        roster_unlocks_=o.unlocked_skater_recipes;roster_all_=o.all_skaters;
        audio_volume=std::clamp(o.audio_volume,0.f,1.f);mute_audio=o.mute_audio;
        const auto& db_path = db_path_;
        if(skate3::io::is_regular_file(db_path)){try{sound_db=assets::shared_attrib_database(db_path);}catch(const std::exception& e){std::cerr<<"FE_AUDIO database unavailable: "<<e.what()<<'\n';}}
        // ==== retail direct ==== Options > Music Player's song list (GetDefaultSongList, the static IPOD order): aud_playlists
        // `ipod_playlist`'s IPodSongInfo entries {u32 song id, f32 volume, i32} from db.big, as the music system reads them
        // (viewer/src/music_system.hpp load_playlist_from), entries 1..N: GetMusicPlayerSongIDFromIndex reads element i + 1
        // (tools/menus/export_menu_data.py; the converted private/menu/music.txt held the same 45 ids).
        if(sound_db&&!music_backend.default_songs)try{
            std::vector<std::uint32_t> ids;
            if(const auto* list=sound_db->find_collection("aud_playlists","ipod_playlist"))
                for(const auto& f:sound_db->resolve_all(*list))
                    if(f.value&&f.value->array&&sound_db->name(f.value->type)=="Sk8::Audio::IPodSongInfo")
                        for(const auto& item:f.value->array->items)
                            if(item.size()>=12)ids.push_back(std::uint32_t(item[0])<<24|std::uint32_t(item[1])<<16|std::uint32_t(item[2])<<8|item[3]);
            if(!ids.empty())ids.erase(ids.begin()); // element 0 is not a player song (index i reads element i + 1)
            if(!ids.empty()){
                char first[16];std::snprintf(first,sizeof first,"%08X",ids.front());
                std::cout<<"MUSIC_PLAYER "<<ids.size()<<" songs from db.big aud_playlists ipod_playlist (first "<<first<<")\n";
                music_backend.default_songs=[ids]{return ids;};
            }
        }catch(const std::exception& e){std::cerr<<"MUSIC_PLAYER song list unavailable: "<<e.what()<<'\n';}
        auto audio_big=o.game_big_dir?o.game_big_dir->parent_path()/"audio/audiofiles.big":resolve_demo_asset("../data/audio/audiofiles.big");
        // tools/prepare_audio.py (step "startup") writes the decoded sk8_menu bank to private/startup-audio/sk8_menu.
        if(o.decoded_fe_audio.empty()){const auto prepared=resolve_demo_asset("private/startup-audio/sk8_menu");if(skate3::io::is_directory(prepared))o.decoded_fe_audio=prepared;}
        // FE sounds play on the audio engine (rwac/fe_hud.hpp, TU3 UpdateFEHudSplices 824958F0) straight from the retail
        // sk8_menu bank (SpliceManager slot 5); the decoded WAV folder is no longer needed.
        if(sound_db&&!mute_audio&&skate3::io::is_regular_file(audio_big)){auto& engine=viewer::audio::rwac::AudioEngine::get();
            {auto guard=engine.lock();fe_engine=engine.open_game_audio(audio_big)&&engine.splice_bank(5,"data/audio/sk8_menu.bnk");if(fe_engine)engine.hom_bank();}
            if(fe_engine){engine.start_output();std::cout<<"FE_AUDIO engine bank="<<audio_big.string()<<" (sk8_menu slot 5) volume="<<audio_volume<<'\n';}
            else std::cerr<<"FE_AUDIO engine: sk8_menu bank unavailable"<<'\n';}
        else if(sound_db&&skate3::io::is_regular_file(audio_big)&&skate3::io::is_directory(o.decoded_fe_audio)){try{frontend_sound=std::make_unique<viewer::FrontendSound>(audio_big,o.decoded_fe_audio);std::cout<<"FE_AUDIO ready bank="<<audio_big.string()<<" samples="<<o.decoded_fe_audio.string()<<" volume="<<audio_volume<<'\n';}catch(const std::exception& e){std::cerr<<"FE_AUDIO unavailable: "<<e.what()<<'\n';}}else std::cout<<"FE_AUDIO unavailable: need db.big, audiofiles.big, and decoded sk8_menu WAVs"<<'\n';
        const auto mixmap_path=o.game_big_dir?o.game_big_dir->parent_path()/"audio/MixMapSK8.mxb":resolve_demo_asset("../data/audio/MixMapSK8.mxb");
        if(skate3::io::is_regular_file(mixmap_path)){
            try{
                mixmap_audio=std::make_unique<viewer::audio::MixMapRuntime>(viewer::audio::MixMapFile::parse(read(mixmap_path)));
                for(std::size_t input=1;input<=4;++input)mixmap_audio->set_input(viewer::audio::mixmap_keys::master,input,32767);
                for(int frame=0;frame<5;++frame)mixmap_audio->tick(1.f/60.f);
                std::cout<<"FE_MIXMAP ready file="<<mixmap_path.string()<<" master="<<mixmap_audio->level(viewer::audio::mixmap_keys::master,0)<<'\n';
            }catch(const std::exception& e){std::cerr<<"FE_MIXMAP unavailable: "<<e.what()<<'\n';mixmap_audio.reset();}
        }else std::cout<<"FE_MIXMAP unavailable: retail MixMapSK8.mxb not found; using recovered free-skate master default\n";
        const std::filesystem::path authored_root="data/fe";
        const std::filesystem::path buttons_path=authored_root/"source/images/buttons/xbox360/buttons.rx2";
        pause_localization=build_localization(frontend_files,assets::apt_language());
        // data/fe/fonts/*.bmpFont, bound by their Family field.
        for(const char* font_stem:{"futuraheavy","futurashadow","futuraoverprint","futuraglow"}) {
            const auto metrics_path=std::filesystem::path("data/fe/fonts")/(std::string(font_stem)+".bmpFont");
            const auto atlas_path=std::filesystem::path("data/fe/fonts")/(std::string(font_stem)+".rx2");
            if(!frontend_files.contains(metrics_path.generic_string())||!frontend_files.contains(atlas_path.generic_string())) continue;
            const auto metrics_bytes=frontend_files.read(metrics_path.generic_string()),atlas_bytes=frontend_files.read(atlas_path.generic_string());
            const auto atlas_meta=assets::parse_rx2(atlas_bytes,atlas_path.string());
            auto decoded=assets::decode_rx2_ui_textures(atlas_bytes,atlas_path.string());
            if(atlas_meta.textures.empty()||decoded.empty()) continue;
            const std::string text(metrics_bytes.begin(),metrics_bytes.end());
            const auto family_at=text.find("Family:");
            if(family_at==std::string::npos) continue;
            auto family=text.substr(family_at+7,text.find_first_of("\r\n",family_at)-family_at-7);
            family.erase(0,family.find_first_not_of(' '));
            const auto slot=static_cast<std::uint32_t>(pause_textures.size());
            const auto texture_info=atlas_meta.textures.front();
            pause_textures.insert(pause_textures.end(),std::make_move_iterator(decoded.begin()),std::make_move_iterator(decoded.end()));
            pause_fonts.emplace(family,assets::AptFontBinding{assets::parse_apt_bitmap_font(metrics_bytes),{slot,texture_info.width,texture_info.height}});
        }
        // Native fe_fonts rows supply APT aliases and scales. Bitmap Family/Size
        // alone do not describe the runtime font (notably FuturaOuterGlow).
        auto font_db=db_path;
        if(skate3::io::is_regular_file(font_db)){
            const auto database_shared = assets::shared_attrib_database(font_db); const auto& database = *database_shared;
            for(const char* file:{"futuraheavy","futurashadow","futuraoverprint","futuraglow","futuraouterglow"}){
                const auto* row=database.find_collection("fe_fonts",file);if(!row)continue;
                const auto value=[&](std::string_view field){auto f=database.resolve_field(*row,field);if(!f)throw std::runtime_error("Missing native font field "+std::string(field));return *f->value;};
                const auto source=value("FileName").text();
                const auto bank=std::string(source=="futuraheavy"?"Futura Std Medium":source=="futurashadow"?"Futura Shadow":source=="futuraoverprint"?"Futura Overprint":"Futura Glow");
                const auto found=pause_fonts.find(bank);if(found==pause_fonts.end())continue;
                auto binding=found->second;
                binding.native_layout=assets::AptFontLayout{value("ScaleX").as_float(),value("ScaleY").as_float(),value("OffsetX").as_float(),value("OffsetY").as_float()};
                pause_fonts.insert_or_assign(value("AptName").text(),std::move(binding));
            }
        }
        std::unordered_map<std::string,std::shared_ptr<assets::AptMovieContext>> movie_cache;
        std::function<std::shared_ptr<assets::AptMovieContext>(const std::string&)> load_movie;
        // ==== replay-camera-menu ==== a movie the base front end does not have is read straight from the installed DLC packs'
        // .big files at run time (TU3 mounts each pack under dlcbig:, Sk8::DLC::Manager::EnumerateContent 0x825810B0): e.g. the
        // Skate.Create pack's data/fe/source/screens/replay2/replay_editor3 / replay_help2 (screens 71 / 74). Nothing is copied.
        std::vector<std::shared_ptr<const assets::BigArchive>> dlc_fe_packs;
        bool dlc_fe_opened=false;
        const auto dlc_fe_file=[&](const std::string& entry)->std::optional<std::pair<std::vector<std::uint8_t>,std::string>>{
            if(!dlc_fe_opened){
                dlc_fe_opened=true;
                for(const auto& big:assets::find_dlc_bigs())try{dlc_fe_packs.push_back(std::make_shared<const assets::BigArchive>(big));}
                    catch(const std::exception& e){std::cerr<<"DLC pack "<<big.string()<<" unavailable for the front end: "<<e.what()<<'\n';}
            }
            for(const auto& pack:dlc_fe_packs)if(const auto* e=pack->find(entry))try{return std::pair{pack->read(*e),pack->path().string()+":"+entry};}
                catch(const std::exception& ex){std::cerr<<"DLC FE file "<<entry<<" unreadable: "<<ex.what()<<'\n';}
            return std::nullopt;
        };
        load_movie=[&](const std::string& key)->std::shared_ptr<assets::AptMovieContext>{
            const auto normalized=std::filesystem::path(key).generic_string();
            if(const auto it=movie_cache.find(normalized);it!=movie_cache.end()) return it->second;
            auto apt_path=authored_root/std::filesystem::path(normalized); apt_path.replace_extension(".apt");
            auto const_path=apt_path; const_path.replace_extension(".const");
            auto geo_path=apt_path; geo_path.replace_extension(".geo");
            auto rx2_path=apt_path; rx2_path.replace_extension(".rx2");
            std::optional<std::vector<std::uint8_t>> dlc_geo,dlc_rx2;std::string dlc_source;
            std::shared_ptr<assets::AptAsset> asset;
            if(frontend_files.contains(apt_path.generic_string())&&frontend_files.contains(const_path.generic_string()))
                asset=std::make_shared<assets::AptAsset>(assets::parse_apt(frontend_files.read(apt_path.generic_string()),frontend_files.read(const_path.generic_string()),apt_path.string()));
            else if(const auto apt=dlc_fe_file("data/fe/"+normalized+".apt")){
                const auto constants=dlc_fe_file("data/fe/"+normalized+".const");
                if(!constants)return {};
                asset=std::make_shared<assets::AptAsset>(assets::parse_apt(apt->first,constants->first,apt->second));
                if(auto g=dlc_fe_file("data/fe/"+normalized+".geo"))dlc_geo=std::move(g->first);
                if(auto t=dlc_fe_file("data/fe/"+normalized+".rx2")){dlc_rx2=std::move(t->first);dlc_source=t->second;}
                std::cout<<"FE movie "<<normalized<<" from DLC "<<apt->second<<'\n';
            }else return {};
            auto context=std::make_shared<assets::AptMovieContext>();
            context->asset=std::move(asset);
            if(dlc_geo) context->geometry=std::make_shared<assets::AptGeometry>(assets::parse_apt_geo(*dlc_geo));
            else if(frontend_files.contains(geo_path.generic_string())) context->geometry=std::make_shared<assets::AptGeometry>(assets::parse_apt_geo(frontend_files.read(geo_path.generic_string())));
            else context->geometry=std::make_shared<assets::AptGeometry>();
            context->fonts=pause_fonts;
            context->fallback_font="Futura Std Medium";
            context->localization_owner=pause_localization;
            context->localization=pause_localization.get();
            movie_cache.emplace(normalized,context);
            if(dlc_rx2||frontend_files.contains(rx2_path.generic_string())) {
                const auto rx2_bytes=dlc_rx2?std::move(*dlc_rx2):frontend_files.read(rx2_path.generic_string());
                const auto rx2_name=dlc_rx2?dlc_source:rx2_path.string();
                const auto rx2=assets::parse_rx2(rx2_bytes,rx2_name);
                auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,rx2_name);
                const auto slot_base=static_cast<std::uint32_t>(pause_textures.size());
                pause_textures.insert(pause_textures.end(),std::make_move_iterator(decoded.begin()),std::make_move_iterator(decoded.end()));
                for(std::size_t i=0;i<rx2.textures.size()&&i<decoded.size();++i) {
                    const auto& texture=rx2.textures[i];
                    const auto slash=texture.name.find_last_of("/\\");
                    const auto stem=texture.name.substr(slash==std::string::npos?0:slash+1);
                    const auto dot=stem.find(".Texture");
                    if(dot==std::string::npos) continue;
                    try { context->texture_slots[std::stoi(stem.substr(0,dot))]={slot_base+static_cast<std::uint32_t>(i),texture.width,texture.height}; } catch(...) {}
                }
            }
            for(const auto& imported:context->asset->imports) {
                auto child=load_movie(std::filesystem::path(imported.file).generic_string());
                if(!child) { std::cerr << "Unresolved APT import " << imported.file << " (" << imported.name << ")\n"; continue; }
                const auto target=std::find_if(child->asset->exports.begin(),child->asset->exports.end(),[&](const auto& e){return e.name==imported.name;});
                if(target==child->asset->exports.end()) { std::cerr << "Missing APT export " << imported.name << " in " << imported.file << "\n"; continue; }
                context->imports[imported.character_id]={child,target->character_id};
            }
            return context;
        };
        // The crossbar rows come from the executable's tables (TU3 memory image, see docs/rendering/PAUSE_MENU.md).
        // ==== xex reader ==== The game hands over the image it maps from your own default.xex + TU3 (retail_tu3.cpp). A host
        // that hands over none (tests, tools) gets SETUP.cmd's prepared default.xex + default.xexp mapped here; --exe-image is
        // for research viewers that hold an image file.
        std::vector<std::uint8_t> fallback;
        if(!o.retail_executable){
            if(!o.exe_image.empty()&&skate3::io::exists(o.exe_image))fallback=read(o.exe_image);
#ifdef SKATE3_HAS_XEX_READER
            else if(const auto xex=skate3::game_files::default_xex(),xexp=skate3::game_files::default_xexp();
                    !xex.empty()&&!xexp.empty()&&skate3::io::is_regular_file(xex)&&skate3::io::is_regular_file(xexp))
                fallback=skate3::xex::map_xex(read(xex),read(xexp)).bytes;
#endif
            else throw std::runtime_error("Crossbar needs your default.xex + TU3 (--retail-xex / --title-update, or SETUP.cmd's prepared files), or --exe-image");
        }
        const std::span<const std::uint8_t> executable_bytes=o.retail_executable?*o.retail_executable:fallback;
        crossbar_tables=std::make_unique<assets::CrossbarTables>(assets::CrossbarTables::extract(executable_bytes,0x82000000u));
        if(!profile_save().statistics().configured())profile_save().configure_statistics(assets::StatsDefinitions::from_tu3(executable_bytes));
        crossbar_model=std::make_unique<assets::CrossbarMenuModel>(*crossbar_tables,pause_localization.get(),o.crossbar_mode);
        crossbar_model->progression=o.career_progress;
        settings_=o.settings;
        goofy_=o.goofy;
        trace_screens_=o.trace_screens;
        if(trace_screens_)for(const auto& mode:crossbar_tables->modes)for(const auto& tab:mode.tabs){ // --menu-trace: every TU3 crossbar mode's rows
            std::cout<<"CROSSBAR_MODE "<<mode.key<<" | "<<tab.category<<" |";
            for(const auto& item:tab.items)std::cout<<' '<<item;
            std::cout<<'\n';
        }
        const auto root_context=load_movie("source/screens/main/core_menu");
        const auto dimmer_context=load_movie("source/screens/main/dimmer");
        if(!root_context) throw std::runtime_error("core_menu movie not found under "+authored_root.string());
        crossbar=std::make_unique<assets::CrossbarScreen>(assets::CrossbarScreen::Movies{root_context,dimmer_context},*crossbar_model);
        // Career > Main > Challenge Map: map/challengemap.swf and the RX2 images it loads by name
        // (image_renderer LoadRX2Texture "fe\source\images\map\<GetDefaultMapTexture>").
        if(const auto map_context=load_movie("source/screens/map/challengemap")) {
            for(const char* image:{"map/map1024"}) {
                const auto rx2_path=authored_root/"source/images"/(std::string(image)+".rx2");
                if(!frontend_files.contains(rx2_path.generic_string())) { std::cerr << "Missing FE image " << rx2_path << "\n"; continue; }
                const auto rx2_bytes=frontend_files.read(rx2_path.generic_string());
                const auto rx2=assets::parse_rx2(rx2_bytes,rx2_path.string());
                auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,rx2_path.string());
                if(decoded.empty()||rx2.textures.empty()) continue;
                std::string key=std::string("fe\\source\\images\\")+image;
                std::replace(key.begin(),key.end(),'/','\\');
                fe_images[key]={static_cast<std::uint32_t>(pause_textures.size()),rx2.textures.front().width,rx2.textures.front().height};
                pause_textures.push_back(std::move(decoded.front()));
            }
            // The icons of the Challenge Map and of the round minimap (fe_map_icons records name them): "map_icon:<name>".
            const auto icons_path=authored_root/"source/images/icons/minimap.rx2";
            if(frontend_files.contains(icons_path.generic_string())) {
                const auto rx2_bytes=frontend_files.read(icons_path.generic_string());
                const auto rx2=assets::parse_rx2(rx2_bytes,icons_path.string());
                auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,icons_path.string());
                for(std::size_t t=0;t<decoded.size()&&t<rx2.textures.size();++t) {
                    const auto& name=rx2.textures[t].name;
                    fe_images["map_icon:"+name.substr(0,name.rfind(".Texture"))]={static_cast<std::uint32_t>(pause_textures.size()),rx2.textures[t].width,rx2.textures[t].height};
                    pause_textures.push_back(std::move(decoded[t]));
                }
            } else std::cerr << "Missing map icons " << icons_path << "\n";
            // ==== replay editor ==== the timeline marker glyphs (DrawMarkers 0x82509298: fe/source/images/icons/<name>.rx2), "replay:<name>".
            for(const char* icon:{"marker_default","marker_glow","key_default","key_glow"}) {
                const auto rx2_path=authored_root/"source/images/icons"/(std::string(icon)+".rx2");
                if(!frontend_files.contains(rx2_path.generic_string())) { std::cerr << "Missing replay marker " << rx2_path << "\n"; continue; }
                const auto rx2_bytes=frontend_files.read(rx2_path.generic_string());
                const auto rx2=assets::parse_rx2(rx2_bytes,rx2_path.string());
                auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,rx2_path.string());
                if(decoded.empty()||rx2.textures.empty()) continue;
                fe_images[std::string("replay:")+icon]={static_cast<std::uint32_t>(pause_textures.size()),rx2.textures.front().width,rx2.textures.front().height};
                pause_textures.push_back(std::move(decoded.front()));
            }
            // Controller glyphs for CustomButton components ("button_%s.Texture").
            if(frontend_files.contains(buttons_path.generic_string())) {
                const auto rx2_bytes=frontend_files.read(buttons_path.generic_string());
                const auto rx2=assets::parse_rx2(rx2_bytes,buttons_path.string());
                auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,buttons_path.string());
                for(std::size_t t=0;t<decoded.size()&&t<rx2.textures.size();++t) {
                    const auto& name=rx2.textures[t].name;
                    fe_images[name.substr(name.find_last_of("/\\")+1)]={static_cast<std::uint32_t>(pause_textures.size()),rx2.textures[t].width,rx2.textures[t].height};
                    pause_textures.push_back(std::move(decoded[t]));
                }
            }
            // ==== challenge map panel ==== CIC.GetImage names (a location's photo, "fe\source\images\locations\<name>") are read
            // from the retail archives at run time into the photo pool (map_photo); the rest from the preloaded FE images.
            challenge_map=std::make_unique<assets::ChallengeMapScreen>(map_context,challenge_map_model,crossbar_tables.get(),
                [this](std::string_view path)->const assets::AptTextureBinding* {
                    const auto it=fe_images.find(path); return it==fe_images.end()?map_photo(path):&it->second; });
            map_game_big_dir_=o.game_big_dir;
            challenge_map->location_image=[this](std::string_view id)->std::string{ // fe:<record> rows: the record's image field
                if(!id.starts_with("fe:"))return {};
                const auto* db=map_database();
                return db?assets::challenge_map_location_image(*db,id.substr(3)):std::string{};
            };
        }
        if(o.mission_entries){
            const auto overlay=load_movie("source/screens/hud2/actionoverlay2");
            const auto poster=load_movie("source/screens/challenge/challenge_signup");
            entry_screen=std::make_unique<assets::MissionEntryScreen>(overlay,poster,entry_model,[this](std::string_view name)->const assets::AptTextureBinding*{const auto i=fe_images.find(name);return i==fe_images.end()?nullptr:&i->second;});
            if(crossbar_tables)entry_screen->set_apt_keys(crossbar_tables->apt_keys); // the chooser menu compares UpdateInput with AptUp / AptDown / AptNext
            entry_screen->sound_sink=[this](const std::string& cue){native_sounds_.push_back(cue);};
        }
        if(const auto hud=load_movie("source/screens/hud2/trickdisplay2"))trick_display=std::make_unique<assets::TrickDisplayScreen>(hud);
        if(const auto movie=load_movie("source/screens/main/chyron"))try{chyron=std::make_unique<assets::ChyronScreen>(movie);}catch(const std::exception& e){std::cout<<"CHYRON unavailable: "<<e.what()<<"\n";}
        if(const auto killed=load_movie("source/screens/challenge/killedit"))try{killed_it_=std::make_unique<assets::KilledItScreen>(killed);}catch(const std::exception& e){std::cout<<"KILLED_IT unavailable: "<<e.what()<<"\n";}
        if(const auto owned=load_movie("source/screens/challenge/ownthespot"))try{owned_it_=std::make_unique<assets::KilledItScreen>(owned,"ownthespot");}catch(const std::exception& e){std::cout<<"OWNED_IT unavailable: "<<e.what()<<"\n";}
        // ==== career story ==== the photo scene's snapshot (screen 39 PhotoTreatment): SetState(1) = FE_SOUND_PHOTO_FLYTHROUGH + the
        // `snapshot` flash with the viewfinder frame (photo-viewfinder-report.md)
        if(const auto photo=load_movie("source/screens/hudComponents/phototreatment"))try{photo_treatment_=std::make_unique<assets::KilledItScreen>(photo,"phototreatment");}catch(const std::exception& e){std::cout<<"PHOTO_TREATMENT unavailable: "<<e.what()<<"\n";}
        if(const auto tutorial=load_movie("source/screens/tutorial_videos/map_tutorial"))try{map_tutorial_=std::make_unique<assets::KilledItScreen>(tutorial,"map_tutorial");}catch(const std::exception& e){std::cout<<"MAP_TUTORIAL unavailable: "<<e.what()<<"\n";}
        if(const auto central=load_movie("source/screens/hud2/hudcentral"))try{hud_central=std::make_unique<assets::HudCentralScreen>(central);
                hud_central->textures=[this](std::string_view name){return fe_image(name);};
                hud_central->team_logo=[this](int team,const std::string& name){return team_logo(team,name);};}catch(const std::exception& e){std::cout<<"HUD_CENTRAL unavailable: "<<e.what()<<"\n";}
        if(const auto tutorial=load_movie("source/screens/hud2/hudtutorial"))try{hud_tutorial_=std::make_unique<assets::HudTutorialScreen>(tutorial);
                hud_tutorial_->dpo_height=[this]{return contest_dpo_?contest_dpo_->height():0.f;};
                hud_tutorial_->leaderboard_height=[this]{return contest_leaderboard_?contest_leaderboard_->height():0.f;};
                hud_tutorial_->textures=[this](std::string_view path)->const assets::AptTextureBinding*{const auto it=fe_images.find(path);return it==fe_images.end()?nullptr:&it->second;};}catch(const std::exception& e){std::cout<<"HUD_TUTORIAL unavailable: "<<e.what()<<"\n";}
        if(const auto objective=load_movie("source/screens/hud2/hudobjective2")){
            try{hud_objective=std::make_unique<assets::HudObjectiveScreen>(objective);}catch(const std::exception& e){std::cout<<"HUD_OBJECTIVE unavailable: "<<e.what()<<"\n";}
        }else std::cout<<"HUD_OBJECTIVE source movie missing\n";
        if(const auto distance=load_movie("source/screens/hud2/huddistance")){
            try{hud_distance=std::make_unique<assets::HudDistanceScreen>(distance);}catch(const std::exception& e){std::cout<<"HUD_DISTANCE unavailable: "<<e.what()<<"\n";}
        }else std::cout<<"HUD_DISTANCE source movie missing\n";
        // Controller glyphs for CustomButton components ("button_%s.Texture"), when the challenge map did not load them.
        if(frontend_files.contains(buttons_path.generic_string())&&fe_images.find("button_DPad_Up_hud.Texture")==fe_images.end()) {
            const auto rx2_bytes=frontend_files.read(buttons_path.generic_string());
            const auto rx2=assets::parse_rx2(rx2_bytes,buttons_path.string());
            auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,buttons_path.string());
            for(std::size_t t=0;t<decoded.size()&&t<rx2.textures.size();++t) {
                const auto& name=rx2.textures[t].name;
                fe_images.try_emplace(name.substr(name.find_last_of("/\\")+1),assets::AptTextureBinding{static_cast<std::uint32_t>(pause_textures.size()),rx2.textures[t].width,rx2.textures[t].height});
                pause_textures.push_back(std::move(decoded[t]));
            }
        }
        // ==== pause submenus ==== each remaining offline crossbar row and the FE screen template it pushes (the registry in
        // the TU3 image: Options = options/options.swf, TrickTutorial = tricks/trickguide.swf, MusicPlayer =
        // musicplayer/musicplayertest.swf, Extras = main/extras.swf, OfflineProfile = profile/offline_skateProfile.swf,
        // TeamManagement = TeamSkater_Selection/team_management.swf, Replay2 = replay2/replay_editor2.swf, Replay3 =
        // replay2/replay_editor3.swf, ParkSetup = skatepark/parksetup.swf).
        // ==== replay-camera-menu ==== FE state 12 OnEnter 0x826102A8 loads screen 71 (replay_editor3, the Skate.Create pack's
        // movie) when sub_82518AD0(.., "CCF0007") holds, else 72 (replay_editor2); the help 0x82616AD0 74 / 73 the same way.
        // CCF0007 is the pack's DLC_PRODUCT unlock (data/unlocks/creator0_product00000000.unlock); retail TU3 with the pack shows
        // the "Camera" panel the playtest of 654014 lacked.
        const bool skate_create=[&]{try{return assets::dlc_unlock_granted(assets::find_dlc_bigs(),assets::unlock_dlc_product,"CCF0007");}
                                   catch(const std::exception&){return false;}}();
        const char* replay_movie=skate_create?"source/screens/replay2/replay_editor3":"source/screens/replay2/replay_editor2";
        std::cout<<"REPLAY_EDITOR "<<(skate_create?"Skate.Create (CCF0007) granted: replay_editor3 + replay_help2":"stock: replay_editor2 + replay_help")<<'\n';
        for(const auto& [row,movie]:std::initializer_list<std::pair<const char*,const char*>>{
                {"GameSettings","source/screens/options/options"},{"TrickGuide","source/screens/tricks/trickguide"},
                {"MusicPlayer","source/screens/musicplayer/musicplayertest"},{"Extras","source/screens/main/extras"},
                {"SkateProfileOffline","source/screens/profile/offline_skateProfile"},{"MyCareerTeam","source/screens/TeamSkater_Selection/team_management"},
                {"ReplayEditor",replay_movie},{"EnterSkatePark","source/screens/skatepark/parksetup"},
                {"ChallengeObjectives","source/screens/challenge/challenge_objectives"}}){
            const auto context=load_movie(movie);
            if(!context){std::cerr<<"Missing FE movie "<<movie<<" ("<<row<<")\n";continue;}
            try{
                std::unique_ptr<assets::RetailScreen> screen;
                const std::string_view name=row;
                if(name=="TrickGuide"){auto guide=std::make_unique<assets::TrickGuideScreen>(context);trick_guide_=guide.get(); // ==== trick guide ====
                    if(o.game_big_dir)guide->db_big=*o.game_big_dir/"db.big";screen=std::move(guide);}
                else if(name=="MusicPlayer"){auto player=std::make_unique<assets::MusicPlayerScreen>(context,settings_,&music_backend);music_player_screen_=player.get();screen=std::move(player);}
                else if(name=="GameSettings"){auto options=std::make_unique<assets::OptionsScreen>(context,*crossbar_tables,settings_);options_=options.get();screen=std::move(options);}
                else if(name=="SkateProfileOffline"){
                    auto profile = std::make_unique<assets::ProfileScreen>(context, profile_save(), career_progression());
                    profile->statistics=[this](bool bests){return profile_save().statistics().rows(bests,settings_.units);};
                    screen=std::move(profile);
                }
                else if(name=="Extras"){auto extras=std::make_unique<assets::ExtrasScreen>(context);extras_=extras.get();screen=std::move(extras);}
                else if(name=="MyCareerTeam"){auto team=std::make_unique<assets::TeamManagementScreen>(context);team_=team.get();screen=std::move(team);}
                else if(name=="ReplayEditor"){auto replay=std::make_unique<assets::ReplayEditorScreen>(context,replay_model_,skate_create);replay_screen_=replay.get();screen=std::move(replay);}
                else if(name=="ChallengeObjectives")screen=std::make_unique<assets::ChallengeObjectivesScreen>(context,challenge_objectives_model_);
                else screen=std::make_unique<assets::RetailScreen>(context,row,std::vector<std::string>{});
                configure_screen(*screen);
                submenus_.push_back(std::move(screen));
            }catch(const std::exception& e){std::cerr<<"FE screen "<<row<<" unavailable: "<<e.what()<<'\n';}
        }
        if(replay_screen_){ // ==== replay editor ==== FE state 13 help, popups, marker glyphs, shake takes, the recording
            replay_screen_->marker_textures=replay_screen_->textures;
            if(const auto help=load_movie(replay_screen_->skate_create?"source/screens/replay2/replay_help2":"source/screens/replay2/replay_help"))try{
                replay_help_=std::make_unique<assets::ReplayHelpScreen>(help);configure_screen(*replay_help_);
                replay_help_->help_mode=[this]{return replay_screen_->help_mode_value();};replay_screen_->help_screen=replay_help_.get();
            }catch(const std::exception& e){std::cerr<<"FE screen ReplayHelp unavailable: "<<e.what()<<'\n';}
            if(const auto popup=load_movie("source/screens/popup/sk8popup"))try{
                replay_popup_=std::make_unique<assets::ConfirmPopup>(popup);configure_screen(*replay_popup_);replay_screen_->popup_screen=replay_popup_.get();
            }catch(const std::exception& e){std::cerr<<"Replay popup unavailable: "<<e.what()<<'\n';}
            if(o.game_big_dir)replay_screen_->shake_takes=assets::replay::load_shake_takes(*o.game_big_dir/"scene.big"); // ICELite.bin context 1000
            {std::size_t takes=0,frames=0;for(const auto& s:replay_screen_->shake_takes)if(!s.frames.empty()){++takes;frames+=s.frames.size();}
             if(takes==0)std::cerr<<"Replay Editor: no camera shake takes (needs --game-data: big/scene.big data/scene/ICELite.bin)\n";
             else std::cout<<"REPLAY shake takes "<<takes<<" ("<<frames<<" frames) from scene.big\n";}
            replay_model_.avatars=[this](double param){return replay_rec_.avatars(replay_rec_.sample(replay_rec_.first()+param*replay_rec_.seconds()));};
            replay_model_.sweep=[this](assets::replay::V3 from,assets::replay::V3 to,float radius)->std::optional<assets::ReplaySweepHit>{
                // HandleCollision 0x82682D80 line tests: the TU3 camera fat-line query (swept sphere vs the world triangles).
                if(!replay_viewer_)return std::nullopt;
                const auto hit=research::fat_line_query(replay_viewer_->collision(),replay_math::skate(from),replay_math::skate(to),radius);
                if(!hit)return std::nullopt;
                return assets::ReplaySweepHit{hit->fraction,replay_math::ice(hit->normal)};};
            replay_model_.exit_editor=[this]{replay_exit_=true;};
        }
        if(const auto board=load_movie("source/screens/hud2/leaderboardhud"))try{hud_leaderboard_=std::make_unique<assets::HudLeaderboardScreen>(board); // ==== Party Play ====
            hud_leaderboard_->localize=[this](std::string_view id){return localize_utf8(id);};}
            catch(const std::exception& e){std::cerr<<"HUD Leaderboard unavailable: "<<e.what()<<std::endl;}
        if(const auto abd=load_movie("source/screens/hud2/hudabd"))try{hud_abd_=std::make_unique<assets::HudAbdScreen>(abd);configure_screen(*hud_abd_);hud_abd_->open();} // ==== Party Play ==== S.K.A.T.E.
            catch(const std::exception& e){std::cerr<<"HUD ABD unavailable: "<<e.what()<<std::endl;}
        // ==== Party Play ==== the S.K.A.T.E. / 1-Up letters, 1-Up's score to beat, Hall of Meat's bail score (research/PARTY_PLAY.md 15)
        if(const auto m=load_movie("source/screens/hud2/hudthrowmes"))try{hud_throwmes_=std::make_unique<assets::HudThrowMesScreen>(m);configure_screen(*hud_throwmes_);hud_throwmes_->open();}
            catch(const std::exception& e){std::cerr<<"HUD ThrowDownMessage unavailable: "<<e.what()<<std::endl;}
        if(const auto m=load_movie("source/screens/hud2/dpo"))try{hud_dpo_=std::make_unique<assets::HudDpoScreen>(m);configure_screen(*hud_dpo_);hud_dpo_->open();
            hud_dpo_->leaderboard_height=[this]{ // TU3's one _global: the leaderboard movie stores its height there (leaderboardhud 0x8C10)
                return hud_leaderboard_&&hud_leaderboard_->player()?hud_leaderboard_->player()->global_member("LeaderboardHUD_Height").to_number():0.0;};}
            catch(const std::exception& e){std::cerr<<"HUD DPO unavailable: "<<e.what()<<std::endl;}
        if(const auto m=load_movie("source/screens/hud2/homscoring"))try{hud_homscoring_=std::make_unique<assets::HudHomScoringScreen>(m);configure_screen(*hud_homscoring_);hud_homscoring_->open();}
            catch(const std::exception& e){std::cerr<<"HUD HOMScoring unavailable: "<<e.what()<<std::endl;}
        if(const auto m=load_movie("source/screens/hud2/hudminimap"))try{hud_minimap_=std::make_unique<assets::HudMiniMapScreen>(m);configure_screen(*hud_minimap_);hud_minimap_->open();} // ==== career story ====
            catch(const std::exception& e){std::cerr<<"HUD MiniMap unavailable: "<<e.what()<<std::endl;}
        if(const auto countdown=load_movie("source/screens/hud2/hudcountdown"))try{hud_countdown_=std::make_unique<assets::HudCountdownScreen>(countdown);} // ==== Party Play ====
            catch(const std::exception& e){std::cerr<<"HUD Countdown unavailable: "<<e.what()<<std::endl;}
        if(const auto banner=load_movie("source/screens/challenge/spotfound"))try{hud_spotfound_=std::make_unique<assets::HudSpotFoundScreen>(banner);} // ==== Party Play ====
            catch(const std::exception& e){std::cerr<<"HUD SpotFound unavailable: "<<e.what()<<std::endl;}
        if(const auto box=load_movie("source/screens/main/subtitle"))try{ // ==== subtitles ====
                subtitles_=std::make_unique<assets::SubtitleScreen>(box);configure_screen(*subtitles_);
                subtitles_->list=[archive=std::make_shared<const assets::BigArchive>(db_path_.parent_path().parent_path()/"fe"/"subtitles"/"subtitles.big")](std::string_view scene){
                    const auto* file=archive->find(std::string(scene)+".sub");return file?archive->read(*file):std::vector<std::uint8_t>{};};
                subtitles_->words=[this](std::uint32_t text){const auto t=pause_localization?pause_localization->find(text):std::nullopt;return t?assets::fe_utf8(*t):std::string();};
                subtitles_->open();}
            catch(const std::exception& e){subtitles_.reset();std::cerr<<"Subtitles unavailable: "<<e.what()<<std::endl;}
        for(const auto movie:assets::kNisOverlayMovies)if(const auto context=load_movie("source/screens/"+std::string(movie)))try{ // ==== cutscenes ====
                auto screen=std::make_unique<assets::NisOverlayScreen>(context,std::string(movie));configure_screen(*screen);
                screen->textures=[this](std::string_view name)->const assets::AptTextureBinding*{if(const auto* logo=sponsor_logo(name))return logo;return fe_image(name);};
                screen->team_logo=[this](int team,const std::string& name){return team_logo(team,name);};
                nis_overlays_.emplace(movie,std::move(screen));}
            catch(const std::exception& e){std::cerr<<"Cutscene overlay "<<movie<<" unavailable: "<<e.what()<<std::endl;}
        if(const auto dpo=load_movie("source/screens/hud2/dpo"))try{contest_dpo_=std::make_unique<assets::DpoHudScreen>(dpo); // ==== career story ====
                contest_dpo_->leaderboard_height=[this]{return contest_leaderboard_?contest_leaderboard_->height():0.f;};}
            catch(const std::exception& error){std::cout<<"HUD dpo movie unavailable: "<<error.what()<<'\n';}
        if(const auto standings=load_movie("source/screens/hud2/leaderboardhud"))try{contest_leaderboard_=std::make_unique<assets::LeaderboardHudScreen>(standings);} // ==== career story ====
            catch(const std::exception& error){std::cout<<"HUD leaderboardhud movie unavailable: "<<error.what()<<'\n';}
        if(const auto timer=load_movie("source/screens/hud2/hudtimer"))try{hud_timer_=std::make_unique<assets::HudTimerScreen>(timer);} // ==== missions ====
            catch(const std::exception& e){std::cerr<<"HUD Timer unavailable: "<<e.what()<<'\n';}
        if(const auto context=load_movie("source/screens/hudComponents/challengefailed_small")){
            try{end_failed_=std::make_unique<assets::EndChallengeScreen>(context);configure_screen(*end_failed_);}
            catch(const std::exception& e){std::cerr<<"HUD ChallengeFailed unavailable: "<<e.what()<<'\n';}
        }
        if(const auto context=load_movie("source/screens/unlock/unlockoverlay")){ // ==== career chain ==== the rewards overlay
            try{reward_summary_=std::make_unique<assets::RewardSummaryScreen>(context);configure_screen(*reward_summary_);reward_summary_->trace_log=true;
                // the unlock icons are read on demand into the pooled photo slots (prepare_map_images reserves their sizes)
                reward_summary_->textures=[this](std::string_view name)->const assets::AptTextureBinding*{if(const auto* image=fe_image(name))return image;return map_photo(name);};}
            catch(const std::exception& e){std::cerr<<"Reward summary unavailable: "<<e.what()<<'\n';}
        }
        if(const auto context=load_movie("source/screens/unlock/unlock_milestone")){ // ==== career story ==== the milestone unlock pages
            try{milestone_unlock_=std::make_unique<assets::MilestoneUnlockScreen>(context);configure_screen(*milestone_unlock_);milestone_unlock_->trace_log=true;
                milestone_unlock_->textures=[this](std::string_view name)->const assets::AptTextureBinding*{if(const auto* image=fe_image(name))return image;return map_photo(name);};}
            catch(const std::exception& e){std::cerr<<"Milestone unlock screen unavailable: "<<e.what()<<'\n';}
        }
        if(const auto context=load_movie("source/screens/unlock/unlock_teammate")){ // ==== career story ==== a new teammate
            try{teammate_unlock_=std::make_unique<assets::TeammateUnlockScreen>(context);configure_screen(*teammate_unlock_);teammate_unlock_->trace_log=true;}
            catch(const std::exception& e){std::cerr<<"Teammate unlock screen unavailable: "<<e.what()<<'\n';}
        }
        if(const auto context=load_movie("source/screens/hudComponents/endchallenge_teams")){ // ==== career story ==== the team result
            try{end_teams_=std::make_unique<assets::EndChallengeScreen>(context,"EndChallengeTeams");configure_screen(*end_teams_);
                end_teams_->team_logo=[this](int team,const std::string& shown){return team_logo(team,shown);};}
            catch(const std::exception& error){std::cout<<"MISSION_END_SCREEN team result movie unavailable: "<<error.what()<<'\n';}}
        if(const auto context=load_movie("source/screens/challenge/photoselect")){ // ==== career story ==== the photo picker
            try{end_photo_=std::make_unique<assets::EndChallengeScreen>(context,"PhotoSelect");configure_screen(*end_photo_);}
            catch(const std::exception& error){std::cout<<"MISSION_END_SCREEN photo picker movie unavailable: "<<error.what()<<'\n';}}
        if(const auto context=load_movie("source/screens/mags_promo/mags_promo")){ // ==== career story ==== the magazine page (screen 115)
            try{end_magazine_=std::make_unique<assets::EndChallengeScreen>(context,"MagazinePromo");configure_screen(*end_magazine_);}
            catch(const std::exception& error){std::cout<<"MISSION_END_SCREEN magazine movie unavailable: "<<error.what()<<std::endl;}}
        else std::cout<<"MISSION_END_SCREEN magazine movie not found"<<std::endl;
        if(const auto context=load_movie("source/screens/challenge/throwdownresults")){ // ==== career story ==== the 1-Up result
            try{end_throwdown_=std::make_unique<assets::EndChallengeScreen>(context,"ThrowDownEndChallengeOptions");configure_screen(*end_throwdown_);}
            catch(const std::exception& error){std::cout<<"MISSION_END_SCREEN throw-down movie unavailable: "<<error.what()<<'\n';}}
        if(const auto context=load_movie("source/screens/hudComponents/endchallengeoptions")){ // ==== career story ==== the standings table + buttons
            try{end_table_=std::make_unique<assets::EndChallengeScreen>(context,"EndChallengeOptions");configure_screen(*end_table_);}
            catch(const std::exception& error){std::cout<<"MISSION_END_SCREEN standings movie unavailable: "<<error.what()<<'\n';}}
        if(const auto context=load_movie("source/screens/hudComponents/endchallenge_small")){ // ==== missions ==== end-of-challenge result
            try{end_challenge_=std::make_unique<assets::EndChallengeScreen>(context);configure_screen(*end_challenge_);}
            catch(const std::exception& e){std::cerr<<"HUD EndChallenge unavailable: "<<e.what()<<'\n';}
        }
        // Learn > On Screen Help overlays (HUD screens 43 / 42), open for the whole session and shown by the settings flags.
        if(const auto context=load_movie("source/screens/hud2/manualmeter")){
            try{manual_meter_=std::make_unique<assets::ManualMeterHud>(context);configure_screen(*manual_meter_);manual_meter_->open();}
            catch(const std::exception& e){std::cerr<<"HUD ManualMeter unavailable: "<<e.what()<<'\n';}
        }
        if(const auto context=load_movie("source/screens/hud2/trickanalyser")){
            try{trick_analyzer_=std::make_unique<assets::TrickAnalyzerHud>(context);configure_screen(*trick_analyzer_);trick_analyzer_->open();}
            catch(const std::exception& e){std::cerr<<"HUD TrickAnalyzer unavailable: "<<e.what()<<'\n';}
            // ==== trick analyzer ==== the trail colour (component ctor 0x82669700): db.big player_tool_colours (class 0x0058105591BB96CB)
            // trick_analyzer_user_gesture (0x9C94534A5628B11F) Hash_5CCF6D6EB3511F3D, a Vector3 0..255 (retail: 248, 148, 28).
            if(trick_analyzer_&&sound_db)if(const auto* c=sound_db->find_collection(0x0058105591BB96CBull,0x9C94534A5628B11Full))
                if(const auto f=sound_db->resolve_field(*c,0x5CCF6D6EB3511F3Dull);f&&f->value&&f->value->raw.size()>=12){
                    std::array<float,3> rgb{};
                    for(std::size_t k=0;k<3;++k){const auto* q=f->value->raw.data()+4*k;
                        rgb[k]=std::bit_cast<float>(std::uint32_t(q[0])<<24|std::uint32_t(q[1])<<16|std::uint32_t(q[2])<<8|std::uint32_t(q[3]));}
                    trick_analyzer_->set_colour(rgb);
                }
        }
        // skate.Park > New Park (FE state 58, skatepark/parksetup) and its thumbnails (LoadRX2Texture "fe\\source\\images\\skatepark\\<name>").
        if(const auto context=load_movie("source/screens/skatepark/parksetup")){
            try{
                park_setup_=std::make_unique<assets::ParkSetupScreen>(context);configure_screen(*park_setup_);
                // ==== skate.Park ==== OnEnter 0x825D1BF8 from the game's db.big: lots = `world` children of default_skateparks with
                // Hash_0C54AD24155E3220 set, templates = each lot's children with Hash_FC96AC5110FA08F6 set, both by Hash_E69A80EE0520102D.
                park_setup_->records=[this]{
                    std::vector<std::vector<std::string>> out;
                    const auto* db_=park_db?park_db:sound_db.get();
                    if(!db_)return out;
                    const auto cls=assets::attrib_hash64("world");
                    const auto text=[&](const assets::AttribCollection& c,std::uint64_t f){const auto r=db_->resolve_field(c,f);return r&&r->value?r->value->text():std::string();};
                    const auto flag=[&](const assets::AttribCollection& c,std::uint64_t f){const auto r=db_->resolve_field(c,f);bool on=false;if(r&&r->value)for(const auto b:r->value->raw)on|=b!=0;return on;};
                    const auto children=[&](std::uint64_t parent,std::uint64_t f){
                        std::vector<std::pair<int,const assets::AttribCollection*>> v;
                        for(const auto& c:db_->collections())
                            if(c.class_key==cls&&c.parent==parent&&flag(c,f)){
                                int sort=0;if(const auto r=db_->resolve_field(c,0xE69A80EE0520102Dull);r&&r->value&&r->value->raw.size()>=4)sort=r->value->as_int32();
                                v.emplace_back(sort,&c);}
                        std::stable_sort(v.begin(),v.end(),[](const auto& a,const auto& b){return a.first<b.first;});
                        return v;};
                    const auto stream=[&](const assets::AttribCollection& c){const auto r=db_->resolve_field(c,"WorldStream");return r&&r->value?r->value->text():std::string();};
                    const auto unlock=[&](const assets::AttribCollection& c){ // Unlock {category 9, id}
                        std::uint32_t id=0;if(const auto r=db_->resolve_field(c,0x3A3029D4DCA2E714ull);r&&r->value&&r->value->raw.size()>=8)for(std::size_t i=4;i<8;++i)id=id<<8|r->value->raw[i];
                        return std::to_string(id);};
                    for(const auto& [ls,lot]:children(assets::attrib_hash64("default_skateparks"),0x0C54AD24155E3220ull)){
                        const auto lot_name=db_->name(lot->key);
                        out.push_back({"lot",lot_name,text(*lot,0x095E1D9778F0C6F4ull),stream(*lot),unlock(*lot)});
                        for(const auto& [ts,t]:children(lot->key,0xFC96AC5110FA08F6ull))
                            out.push_back({"template",lot_name,db_->name(t->key),text(*t,0x095E1D9778F0C6F4ull),text(*t,0x6327D79EE89200D8ull),text(*t,0x79B248E8469DC5DAull)});
                    }
                    std::cout<<"PARK_SETUP lots and templates from db.big: "<<out.size()<<" records\n";
                    if(out.size()!=park_setup_logged_){ // each template's picture name and whether an archive had it (once per record set)
                        park_setup_logged_=out.size();
                        for(const auto& r:out)if(r[0]=="template")
                            std::cout<<"PARK_SETUP template "<<r[2]<<" picture fe\\source\\images\\skatepark\\"<<r[4]
                                     <<(fe_image("fe\\source\\images\\skatepark\\"+r[4])?" loaded":" MISSING")<<'\n';
                    }
                    return out;
                };
                park_setup_->start_park=[this](const assets::ParkSetupScreen::Lot& lot,const assets::ParkSetupScreen::Template& t){
                    park_request_=ParkRequest{lot.world_stream,t.name,t.park_file};
                    std::cout<<"PARK_SETUP start "<<lot.name<<" / "<<t.name<<" (world "<<lot.world_stream<<", "<<t.park_file<<")\n";
                };
                park_setup_->unlocked=[this](const assets::ParkSetupScreen::Lot& lot){return !lot.unlock||!park_unlocked||park_unlocked(lot.unlock);};
                park_setup_->locked_chosen=[this]{ // popup 0xBA (0xBB for a lot of a pack that is not there never comes up: the pack brings the lot)
                    show_park_popup("ID_SKATEPARK_NEWPARK_PROGRESSION_LOCKED",{"ID_COMMON_YES","ID_COMMON_NO"},0,{},"ID_ERROR_SKATE_PARK");}; // YES is the store: HOST nothing
                load_park_setup_pictures(o.game_big_dir);
            }catch(const std::exception& e){std::cerr<<"FE screen ParkSetup unavailable: "<<e.what()<<'\n';}
        }
        // skate.Park > My Parks and skate.Reel > My Replays / My Photos (FE state 59, browser/browser): the saved parks (A travels
        // there, as New Park does); the port saves no replays or photos.
        if(const auto context=load_movie("source/screens/browser/browser")){
            try{
                my_parks_=std::make_unique<assets::CommonBrowserScreen>(context);configure_screen(*my_parks_);
                my_parks_->parks_dir=resolve_demo_asset("private/parks");
                // ==== skate.Park ==== the saved parks of the profile's SPARK_SKATER container (park_session.hpp)
                // Thumbnails (Game.ImageRenderer_MemcardLoad, the item's .H JPEG): decoded into reserved 160 x 90 UI slots on demand.
                for(std::size_t k=0;k<park_thumb_bindings_.size();++k){
                    park_thumb_bindings_[k]={static_cast<std::uint32_t>(pause_textures.size()),160,90};
                    assets::SkateTexture blank;blank.name="park_thumb_"+std::to_string(k);blank.width=160;blank.height=90;blank.rgba.assign(160u*90u*4u,0);
                    pause_textures.push_back(std::move(blank));
                }
                park_thumb_ids_.fill(~0u);
                my_parks_->memcard_texture=[this](std::uint32_t id)->std::string{
                    const auto name="memcard:park:"+std::to_string(id);
                    for(std::size_t k=0;k<park_thumb_ids_.size();++k)if(park_thumb_ids_[k]==id){fe_images[name]=park_thumb_bindings_[k];return name;}
                    const auto jpeg=park_session::thumbnail(id);
                    if(jpeg.empty())return {};
                    try{
                        auto image=assets::decode_jpeg(jpeg);
                        if(image.width!=160||image.height!=90)image=assets::resize_bilinear(image,160,90);
                        const auto k=park_thumb_next_++%park_thumb_ids_.size();
                        if(park_thumb_ids_[k]!=~0u)fe_images.erase("memcard:park:"+std::to_string(park_thumb_ids_[k]));
                        park_thumb_ids_[k]=id;
                        assets::SkateTexture t;t.name="park_thumb_"+std::to_string(k);t.width=160;t.height=90;t.rgba=std::move(image.rgba);
                        cas_thumb_uploads_.emplace_back(park_thumb_bindings_[k].slot,std::move(t));
                        fe_images[name]=park_thumb_bindings_[k];
                        std::cout<<"MY_PARKS thumbnail item "<<id<<" -> slot "<<park_thumb_bindings_[k].slot<<'\n';
                        return name;
                    }catch(const std::exception& e){std::cout<<"MY_PARKS thumbnail item "<<id<<" unreadable: "<<e.what()<<'\n';return {};}
                };
                my_parks_->list_parks=[this]{
                    for(std::size_t k=0;k<park_thumb_ids_.size();++k)if(park_thumb_ids_[k]!=~0u){fe_images.erase("memcard:park:"+std::to_string(park_thumb_ids_[k]));park_thumb_ids_[k]=~0u;} // re-read (a save may reuse an id)
                    std::vector<assets::CommonBrowserScreen::Park> out;
                    for(const auto& e:park_session::list_saved()){
                        assets::CommonBrowserScreen::Park p;p.id=e.id;p.name=e.info.name;p.author=e.info.author;
                        const auto& lookup=park_world_lookup?park_world_lookup:park_session::world_lookup;
                        if(lookup){const auto [stream,title]=lookup(e.info.template_id);p.world_stream=stream;p.title=title;}
                        std::cout<<"MY_PARKS item "<<e.id<<" '"<<e.info.name<<"' template "<<std::hex<<e.info.template_id<<std::dec<<" -> world stream '"<<p.world_stream
                                 <<"'"<<(lookup?"":" (no lookup yet)")<<'\n';
                        const auto written=std::chrono::clock_cast<std::chrono::system_clock>(e.written);
                        const std::chrono::year_month_day day{std::chrono::floor<std::chrono::days>(written)};
                        char date[32];std::snprintf(date,sizeof date,"%u/%u/%d",static_cast<unsigned>(day.month()),static_cast<unsigned>(day.day()),static_cast<int>(day.year()));
                        p.date=date;out.push_back(std::move(p));}
                    return out;
                };
                my_parks_->load_park=[this](const assets::CommonBrowserScreen::Park& park){
                    const auto go=[this,park]{ // 0x8262BD38: message 117 (load the body, travel to its world), PopToState(0)
                        if(park.world_stream.empty()||!park_session::stage_load(park.id)){std::cout<<"MY_PARKS cannot load item "<<park.id<<'\n';return;}
                        park_request_=ParkRequest{park.world_stream,"",""};
                        std::cout<<"MY_PARKS load '"<<park.name<<"' (item "<<park.id<<", world "<<park.world_stream<<")\n";
                    };
                    // 0x8262A570: inside a skate.Park world the game asks first (no dirty check on this path)
                    if(in_park_world)show_park_popup("ID_SKATEPARK_LOAD_PARK_CONFIRM",{"ID_COMMON_YES","ID_COMMON_NO"},0,[go](int i){if(i==0)go();},"");
                    else go();
                };
                my_parks_->delete_park=[this](const assets::CommonBrowserScreen::Park& park){ // ID_MEMCARD_PROMPT_DELETE_SKATEPARK [NO, YES]
                    show_park_popup("ID_MEMCARD_PROMPT_DELETE_SKATEPARK",{"ID_COMMON_NO","ID_COMMON_YES"},0,[this,id=park.id](int i){
                        if(i!=1)return;
                        park_session::remove_saved(id);std::cout<<"MY_PARKS deleted item "<<id<<'\n';
                        show_park_popup("ID_COMMON_DELETE_DATA_FINISHED",{"ID_COMMON_OK"},0,[this](int){if(my_parks_&&my_parks_->is_open())my_parks_->refresh();},"");
                    });
                };
            }catch(const std::exception& e){std::cerr<<"FE screen CommonBrowser unavailable: "<<e.what()<<'\n';}
        }
        // Create > Save Park (park modes; flow 0x8270A278): name the park with the keyboard (ID_SKATEPARK_NAME_PARK, its current
        // name), then save. The port's park save: the name in private/parks/<park>.name beside the layout My Parks lists.
        if(const auto context=load_movie("source/screens/popup/sk8popup")){
            try{end_popup_=std::make_unique<assets::ChoicePopup>(context);configure_screen(*end_popup_);} // ==== Party Play ==== over the end options
            catch(const std::exception& e){std::cerr<<"FE screen Popup (end options) unavailable: "<<e.what()<<'\n';}
            try{park_popup_=std::make_unique<assets::ChoicePopup>(context);configure_screen(*park_popup_);} // ==== world spawner ==== the option
            catch(const std::exception& e){std::cerr<<"FE screen Popup unavailable: "<<e.what()<<'\n';}       // popups in the open world too (825C6548)
            if(extras_)try{ // ==== cheat codes ==== Extras > Enter Cheat Code: the keyboard stand-in, drawn over Extras by the screen itself
                cheat_entry_=std::make_unique<assets::TextEntryPopup>(context);configure_screen(*cheat_entry_);extras_->code_popup=cheat_entry_.get();
            }catch(const std::exception& e){std::cerr<<"FE screen Popup (cheat code entry) unavailable: "<<e.what()<<'\n';}
            if(team_)try{ // ==== text entry ==== Edit Skaters > team / teammate name: the same stand-in, drawn over the team screen
                name_entry_=std::make_unique<assets::TextEntryPopup>(context);configure_screen(*name_entry_);team_->name_popup=name_entry_.get();
            }catch(const std::exception& e){std::cerr<<"FE screen Popup (name entry) unavailable: "<<e.what()<<'\n';}
            if(!o.map_stem.empty())try{
                save_park_=std::make_unique<assets::TextEntryPopup>(context);configure_screen(*save_park_);
                save_park_->title_id="ID_SKATEPARK_NAME_PARK";
                // 0x8270A278: the keyboard shows the CURRENT park's name (P+592 +0x3A; empty for a new or template park), 16 characters.
                save_park_->initial_text=[]{return park_session::park.record.name;};
                save_park_->accepted=[this](const std::string& name){ // message 124 (an empty entry keeps the old name), then 0x8270A398
                    if(!name.empty())park_session::park.record.name=name.substr(0,16);
                    deferred_.push_back([this]{save_park_checked();});
                };
            }catch(const std::exception& e){std::cerr<<"FE screen Popup unavailable: "<<e.what()<<'\n';}
        }
        if(const auto context=load_movie("source/screens/tutorials/skate101"))try{challenge_101_=std::make_unique<assets::Challenge101Screen>(context);configure_screen(*challenge_101_);} // ==== career story ==== FE state 30
            catch(const std::exception& e){std::cerr<<"FE screen Challenge101 unavailable: "<<e.what()<<'\n';}
        // SinglePlayer > Party Play (FE state 31, partyplay/partyplay from the DLC data). A on a location: TU3 starts that challenge
        // as GM_PartyPlay; the host reloads at the challenge's start locator and the deck viewer runs its rounds (party_play_host.hpp).
        if(const auto context=load_movie("source/screens/partyplay/partyplay_start")){ // ==== Party Play ==== FE state 32 (PartyPlayPress_Start)
            try{party_start_=std::make_unique<assets::PartyPlayStartScreen>(context);configure_screen(*party_start_);
                party_start_->format=[this](std::string_view key,int value){return assets::fe_format(localize_utf8(key),{std::to_string(value)});};}
            catch(const std::exception& e){std::cerr<<"FE screen PartyPlayPress_Start unavailable: "<<e.what()<<'\n';}
        }
        if(const auto context=load_movie("source/screens/challenge/throwdownresults")){ // ==== Party Play ==== versus results
            try{throwdown_results_=std::make_unique<assets::ThrowdownResultsScreen>(context);configure_screen(*throwdown_results_);}
            catch(const std::exception& e){std::cerr<<"FE screen ThrowdownResults unavailable: "<<e.what()<<std::endl;}
        }
        if(const auto context=load_movie("source/screens/partyplay/partyplay")){
            try{
                party_play_=std::make_unique<assets::PartyPlayScreen>(context);configure_screen(*party_play_);
                party_play_->start=[this](const assets::PartyPlayScreen::Location& at,int players){
                    party_play_request_=at;party_play_recipes_=party_play_->player_recipes();
                    std::cout<<"PARTY_PLAY start "<<at.challenge<<" ("<<at.world<<" at "<<at.start<<", "<<players<<" players)\n";
                };
                // The characters from db.big at run time. RECOVERED (export_menu_data.py's notes): the marquee list 0x830C1220 =
                // every leaf characters_marquee (0x82C2BCB8), offered when Hash_95E4332C22316FF9 (layout +8, 0x8260FA08) and
                // Hash_9A19F602E62EC9E0 (+9, 0x82461550) are set; the label Hash_174B301910A902C9 (+4, 0x8260FCE0); collection order.
                party_play_->load_skaters=[this]{
                    std::vector<assets::PartyPlayScreen::Skater> out;
                    if(!sound_db)return out;
                    const auto& db=*sound_db;
                    const auto* root=db.find_collection("characters_marquee","default");
                    if(!root)return out;
                    std::unordered_set<std::uint64_t> parents;
                    for(const auto& c:db.collections())if(c.class_key==root->class_key)parents.insert(c.parent);
                    const auto set=[&](const assets::AttribCollection& c,std::uint64_t field){const auto f=db.resolve_field(c,field);
                        return f&&f->value&&std::any_of(f->value->raw.begin(),f->value->raw.end(),[](std::uint8_t b){return b!=0;});};
                    std::unordered_set<std::uint64_t> seen;
                    // Ascending collection key: the retail capture opens on John Rattray (01E75E70D00E5847, the lowest key) for
                    // every player (OnEnter sets each index to 0). INFERRED: the Attrib class table walk gives that order.
                    std::vector<std::pair<std::uint64_t,assets::PartyPlayScreen::Skater>> keyed;
                    for(const auto& c:db.collections()){
                        if(c.class_key!=root->class_key||parents.contains(c.key)||!seen.insert(c.key).second)continue;
                        try{
                            if(!set(c,0x95E4332C22316FF9ull)||!set(c,0x9A19F602E62EC9E0ull))continue;
                            const auto label=db.resolve_field(c,0x174B301910A902C9ull);
                            keyed.push_back({c.key,{db.name(c.key),label&&label->value?label->value->text():std::string()}});
                        }catch(const std::exception&){}
                    }
                    std::stable_sort(keyed.begin(),keyed.end(),[](const auto& a,const auto& b){return a.first<b.first;});
                    for(auto& k:keyed)out.push_back(std::move(k.second));
                    std::cout<<"PARTY_PLAY "<<out.size()<<" skaters from db.big characters_marquee\n";
                    return out;};
                party_play_->load_locations=[this]{
                    auto lists=party_play_locations?party_play_locations():std::array<std::vector<assets::PartyPlayScreen::Location>,4>{};
                    char* trace=nullptr;std::size_t trace_n=0;const bool traced=_dupenv_s(&trace,&trace_n,"SKATE3_PARTY_TRACE")==0&&trace;std::free(trace);
                    if(traced)for(std::size_t e=0;e<lists.size();++e)for(std::size_t i=0;i<lists[e].size();++i) // test aid: the lists in menu order
                        std::cout<<"PARTY_PLAY list "<<e<<' '<<i<<' '<<lists[e][i].challenge<<" \""<<localize_utf8(lists[e][i].title)<<"\"\n";
                    return lists;};
            }catch(const std::exception& e){std::cerr<<"FE screen PartyPlay unavailable: "<<e.what()<<'\n';}
        }
        // Edit Skaters > Edit Skater: Create-A-Skater (FE state 15, cas/createskater).
        if(const auto context=load_movie("source/screens/cas/createskater")){
            try{
                create_skater_=std::make_unique<assets::CreateSkaterScreen>(context,cas_session());configure_screen(*create_skater_);
                if(const auto popup=load_movie("source/screens/popup/sk8popup")){ // Edit Skater's confirmations (OpenPopup)
                    cas_popup_=std::make_unique<assets::ConfirmPopup>(popup);configure_screen(*cas_popup_);create_skater_->popup_screen=cas_popup_.get();}
                // Colour swatches (SwatchRenderer_SetColour): solid 4x4 UI textures, one reserved slot per distinct colour on show.
                ensure_swatch_pool();
                create_skater_->solid_texture=[this](std::uint32_t rgba){return swatch_texture(rgba);};
                cas_session().data_dir=resolve_demo_asset("private/menu/cas");cas_session().record_path=resolve_demo_asset("private/cas")/"record.txt";
                create_skater_->finished=[this]{cas_exit_request_=true;std::cout<<"CAS record saved ("<<cas_session().record_path.string()<<")\n";};
                // Thumbnails (GetThumbnailFileName "fe\\cas\\..."): the fe/cas RX2s are streamed into a few reserved UI slots on demand,
                // read at run time from the retail big/fedynamic.big (data/fe/cas/<name>.rx2), then the DLC packs (cas_image_bytes).
                try{
                    cas_fe_big_=open_cas_fe_big(o.game_big_dir);
                    cas_thumb_dir_=cas_fe_big_->path()/"data/fe/cas"; // the pool's identity (cas_image_bytes reads through the archive)
                    std::cout<<"CAS_THUMBS from "<<cas_fe_big_->path().string()<<" data/fe/cas\n";
                    std::vector<std::uint8_t> probe;
                    if(!cas_image_bytes(cas_thumb_dir_,"general/remove",probe))throw std::runtime_error("no data/fe/cas/general/remove.rx2 in "+cas_fe_big_->path().string());
                    auto decoded=assets::decode_rx2_ui_textures(probe,"remove.rx2");
                    if(!decoded.empty()){
                        for(std::size_t k=0;k<cas_thumb_bindings_.size();++k){
                            cas_thumb_bindings_[k]={static_cast<std::uint32_t>(pause_textures.size()),decoded.front().width,decoded.front().height};
                            auto blank=decoded.front();blank.name="cas_thumb_"+std::to_string(k);std::fill(blank.rgba.begin(),blank.rgba.end(),std::uint8_t{0});
                            pause_textures.push_back(std::move(blank));
                        }
                        // ==== retail direct ==== the sponsor logos from the same archive (data/fe/source/images/sponsor_logos), not the
                        // converted work/retail-ui copy (cas_image_bytes reads them through the archive, then the DLC packs)
                        cas_logo_dir_=cas_fe_big_->path()/"data/fe/source/images/sponsor_logos";
                        std::vector<std::uint8_t> logo_bytes;
                        if(!cas_image_bytes(cas_logo_dir_,"default",logo_bytes))throw std::runtime_error("no data/fe/source/images/sponsor_logos/default.rx2 in "+cas_fe_big_->path().string());
                        if(const auto logo=assets::decode_rx2_ui_textures(logo_bytes,"default.rx2");!logo.empty())
                            for(std::size_t k=0;k<cas_logo_bindings_.size();++k){
                                cas_logo_bindings_[k]={static_cast<std::uint32_t>(pause_textures.size()),logo.front().width,logo.front().height};
                                auto blank=logo.front();blank.name="cas_logo_"+std::to_string(k);std::fill(blank.rgba.begin(),blank.rgba.end(),std::uint8_t{0});
                                pause_textures.push_back(std::move(blank));
                            }
                        const auto plain=create_skater_->textures;
                        create_skater_->textures=[this,plain](std::string_view name)->const assets::AptTextureBinding*{
                            if(name.size()>7&&(name.starts_with("fe\\cas\\")||name.starts_with("fe/cas/")))return cas_thumbnail(name.substr(7));
                            if(const auto* logo=sponsor_logo(name))return logo;
                            return plain?plain(name):nullptr;};
                    }
                }catch(const std::exception& e){std::cerr<<"CAS thumbnails unavailable: "<<e.what()<<'\n';}
            }catch(const std::exception& e){std::cerr<<"FE screen CreateSkater unavailable: "<<e.what()<<'\n';}
        }
        // skate.Park editor (FE state 53, objectdropper/objectdropper), opened with LB + B in a park.
        if(const auto context=load_movie("source/screens/objectdropper/objectdropper")){
            try{object_dropper_=std::make_unique<assets::ObjectDropperScreen>(context,park_edit_);configure_screen(*object_dropper_);
                // the Properties box's Color swatch (mAppearance.mSwatch, swatch_renderer.apt): the selected piece's colour
                ensure_swatch_pool();
                object_dropper_->solid_texture=[this](std::uint32_t rgba){return swatch_texture(rgba);};}
            catch(const std::exception& e){std::cerr<<"FE screen ObjectDropper unavailable: "<<e.what()<<'\n';}
        }
        if(const auto context=load_movie("source/screens/objectdropper/objectquickmenu")){ // ==== skate.Park editor ==== the quick menu (state 54)
            try{quick_menu_=std::make_unique<assets::ObjectQuickMenuScreen>(context,park_edit_);configure_screen(*quick_menu_);
                quick_menu_->closed=[this]{park_edit_.set_fe_mode(park_edit_.resume_mode);};
                // the Color grid (mColorGrid: one swatch_renderer per palette colour, Game.SwatchRenderer_SetColour each)
                ensure_swatch_pool();
                quick_menu_->solid_texture=[this](std::uint32_t rgba){return swatch_texture(rgba);};}
            catch(const std::exception& e){std::cerr<<"FE screen ObjectQuickMenu unavailable: "<<e.what()<<'\n';}
        }
        // Game Settings > Video Calibration (FE state 51, options/videocal.swf), pushed by the Options screen.
        if(const auto context=load_movie("source/screens/options/videocal");context&&options_){
            try{calibration_=std::make_unique<assets::VideoCalibrationScreen>(context);configure_screen(*calibration_);options_->set_video_calibration(calibration_.get());}
            catch(const std::exception& e){std::cerr<<"FE screen VideoCalibration unavailable: "<<e.what()<<'\n';}
        }
        // Extras > Credits (FE state 25, extras/credits.swf), pushed by the Extras screen.
        if(const auto context=load_movie("source/screens/extras/credits");context&&extras_){
            try{credits_=std::make_unique<assets::CreditsScreen>(context);configure_screen(*credits_);extras_->set_credits(credits_.get());}
            catch(const std::exception& e){std::cerr<<"FE screen Credits unavailable: "<<e.what()<<'\n';}
        }
        if(const auto quick=load_movie("source/screens/hud2/hudphonelist")){
            phone_list=std::make_unique<assets::PhoneListScreen>(quick,phone_list_model_);
            phone_list->textures=[this](std::string_view name)->const assets::AptTextureBinding*{const auto i=fe_images.find(name);return i==fe_images.end()?nullptr:&i->second;};
        }
        if(o.setup_resources){if(const auto welcome=load_movie("source/screens/bootflow/welcomescreen"))welcome_setup=std::make_unique<assets::WelcomeSetupScreen>(welcome,welcome_model);}
        if(o.boot_screens){ // ==== startup sequence ==== the retail boot screens, read from the game's front end like every other movie
            if(const auto legal=load_movie("source/screens/bootflow/esrb")){boot_legal_=std::make_unique<BootScreen>(legal,"ESRB");configure_screen(*boot_legal_);}
            else std::cout<<"BOOT no bootflow/esrb movie in the front end\n";
            if(const auto press=load_movie("source/screens/bootflow/pressstart")){boot_press_=std::make_unique<BootScreen>(press,"PressStart");configure_screen(*boot_press_);}
            else std::cout<<"BOOT no bootflow/pressstart movie in the front end\n";
            // FE state 47 FrontEndState_LanguageSelect (screen 94), the autosave warning (popup template 0x17, style 1 = screen 4
            // Sk8AutoSavePopup), the DLC scan's option-less sk8popup (StateDLCFlow::EnumerateDLC 82702428) and the loading tag.
            if(const auto language=load_movie("source/screens/languages/languageselect")){boot_language_=std::make_unique<BootScreen>(language,"LanguageSelect");configure_screen(*boot_language_);}
            else std::cout<<"BOOT no languages/languageselect movie in the front end\n";
            if(const auto warning=load_movie("source/screens/popup/save_warning"))try{
                boot_warning_=std::make_unique<assets::ChoicePopup>(warning);configure_screen(*boot_warning_);
                boot_warning_->title_id="ID_COMMON_WARNING_TITLE";boot_warning_->description_id="MC_AUTOSAVE_WARNING2_PS3";boot_warning_->options={"ID_COMMON_OK"};boot_warning_->cancelable=false;
            }catch(const std::exception& e){std::cout<<"BOOT autosave warning unavailable: "<<e.what()<<'\n';}
            if(const auto scan=load_movie("source/screens/popup/sk8popup"))try{
                boot_scan_=std::make_unique<assets::ChoicePopup>(scan);configure_screen(*boot_scan_);
                boot_scan_->title_id="ID_MAIN_MENU_DOWNLOADABLE_CONTENT";boot_scan_->description_id="ID_DLC_REGISTERING";boot_scan_->options={};boot_scan_->cancelable=false;
            }catch(const std::exception& e){std::cout<<"BOOT DLC scan popup unavailable: "<<e.what()<<'\n';}
        }
        if(const auto wheel=load_movie("source/controls/autosave"))try{boot_wheel_=std::make_unique<BootWheel>(wheel);}
            catch(const std::exception& e){std::cout<<"BOOT loading tag unavailable: "<<e.what()<<'\n';}
        if(const auto fso=load_movie("source/screens/main/freeskate_options"))freeskate_options=std::make_unique<assets::FreeSkateOptionsScreen>(fso,freeskate_model);
        if(const auto autosave=load_movie("source/controls/autosave"))try{save_indicator_=std::make_unique<assets::SaveIndicator>(autosave);} // ==== saves ==== the save icon
            catch(const std::exception& error){std::cerr<<"SAVE_ICON "<<error.what()<<'\n';}
        if(const auto loading_context=load_movie("source/screens/main/tiploader")){loading_screen=std::make_unique<assets::LoadingScreen>(loading_context,load_movie("source/controls/autosave"));
            // ==== loading tips ==== the Coach Frank lines and hints the tiploader movie asks TipsLoader for (db.big tips_loader / default)
            if(skate3::io::is_regular_file(db_path_))try{const auto db=assets::shared_attrib_database(db_path_);loading_screen->set_tips(assets::read_loading_tips(*db));}
                catch(const std::exception& e){std::cerr<<"LOADING_TIPS unavailable: "<<e.what()<<'\n';}
        }
        pause_fe=std::make_unique<assets::PauseFrontEnd>(*crossbar,challenge_map.get());
        const auto fe_lookup=[this](std::string_view name)->const assets::AptTextureBinding*{const auto i=fe_images.find(name);return i==fe_images.end()?nullptr:&i->second;};
        if(welcome_setup){welcome_setup->textures=fe_lookup;
            welcome_setup->key_up=static_cast<int>(crossbar_tables->apt_keys.at("AptUp"));
            welcome_setup->key_down=static_cast<int>(crossbar_tables->apt_keys.at("AptDown"));
        }
        if(freeskate_options)freeskate_options->textures=fe_lookup;
        pause_fe->set_free_skate_options(freeskate_options.get());
        for(const auto& s:submenus_)pause_fe->add_screen(s->name(),s.get());
        // Crossbar sub-options (StartHub OnMenuSelect 0x8261E4A0). Learn > On Screen Help (kind 4): sub 0 toggles the Trick
        // Analyzer (+0x9F) and turns the Manual Meter (+0xA1) off, sub 1 the reverse; then PopToState(0) closes the pause menu.
        if(park_setup_)pause_fe->add_screen("ParkSetup",park_setup_.get());
        if(party_play_)pause_fe->add_screen("PartyPlay",party_play_.get()); // the crossbar row (0x8261C57C pushes state 31)
        if(my_parks_)pause_fe->add_screen("CommonBrowser",my_parks_.get()); // skate.Park > My Parks, skate.Reel > My Replays / My Photos (state 59)
        if(save_park_)pause_fe->add_screen("SavePark",save_park_.get());   // Create > Save Park (park modes)
        if(park_popup_)pause_fe->add_screen("ParkPopup",park_popup_.get()); // the park flows' option popups
        if(challenge_101_)pause_fe->add_screen("Challenge101",challenge_101_.get());
        if(quick_menu_)pause_fe->add_screen("ObjectQuickMenu",quick_menu_.get()); // the park editor's quick menu (state 54)
        if(object_dropper_)pause_fe->add_screen("ObjectDropper",object_dropper_.get());
        if(create_skater_){
            pause_fe->add_screen("CreateSkater",create_skater_.get());
            if(team_)team_->edit_skater=[this](int slot){team_->close();request_cas_enter(slot);}; // StateCAC: the set loads, then the screen opens
        }
        // Edit Skaters: the team save, the logo art (Game.ImageRenderer_Load "teamlogo:<asset id>") and Import Skater (state 68).
        if(team_){
            team_->save_path=resolve_demo_asset("private/cas")/"team.txt";
            team_->profile=&profile_save(); // ==== saves ==== team name / logo / player name in SKATER.P (TeamData, ProfileData)
            team_->teammate_names=[this]{return teammate_names();};
            team_->name_teammate=name_teammate;
            team_->nameless=[this]{show_park_popup("ID_TEAM_MANAGEMENT_EMPTY_TEAM_NAME",{"ID_COMMON_OK"},0,[this](int){team_->open_name_entry(true);});}; // popup 302, then the keyboard (82652278)
            // ==== skater photo ==== the cards' portraits (FrontEndState_TeamManagement_Profile_<member>.Texture, 82640EB0 from TeamData slot
            // 2 x member + 1): reserved slots the host fills with the saved photos, and with a new one when Edit Skater ends (main.cpp
            // "skater photo"); blank (transparent) without a photo, as TU3 registers no texture then. One more reserved slot holds the
            // photo's background while one is taken (research/CAS_SKATER_PHOTO.md).
            portrait_slot_=static_cast<std::uint32_t>(pause_textures.size());
            assets::SkateTexture blank;blank.width=kPortraitWidth;blank.height=kPortraitHeight;
            blank.rgba.assign(static_cast<std::size_t>(kPortraitWidth)*kPortraitHeight*4,0);
            for(std::uint32_t member=0;member<kTeamSize;++member){
                blank.name="portrait:"+std::to_string(member);
                fe_images[blank.name]={*portrait_slot_+member,kPortraitWidth,kPortraitHeight};
                pause_textures.push_back(blank);}
            photo_backdrop_slot_=static_cast<std::uint32_t>(pause_textures.size());
            blank.name="photo:backdrop";
            pause_textures.push_back(blank);
            // ==== story movies ==== one reserved slot for the picture of a movie the story plays in the game (kMovieWidth x
            // kMovieHeight; the frames are fitted to it)
            movie_slot_=static_cast<std::uint32_t>(pause_textures.size());
            blank.name="movie:frame";blank.width=kMovieWidth;blank.height=kMovieHeight;
            blank.rgba.assign(static_cast<std::size_t>(kMovieWidth)*kMovieHeight*4,0);
            for(std::size_t texel=3;texel<blank.rgba.size();texel+=4)blank.rgba[texel]=255; // opaque black: the screen fade draws it before any movie played
            pause_textures.push_back(std::move(blank));
            if(const auto prompt=load_movie("source/screens/main/fmv_popup")){film_prompt_=std::make_unique<FilmSkipPrompt>(prompt);configure_screen(*film_prompt_);}
            // ==== career story ==== the photo of a magazine cover challenge (the page's picture: MagazinePromo.GetPhotoMemcardAsset)
            {assets::SkateTexture photo;photo.name="photo:career";photo.width=kCareerPhotoWidth;photo.height=kCareerPhotoHeight;
                photo.rgba.assign(static_cast<std::size_t>(kCareerPhotoWidth)*kCareerPhotoHeight*4,255);
                career_photo_slot_=static_cast<std::uint32_t>(pause_textures.size());
                fe_images["photo:career"]={*career_photo_slot_,kCareerPhotoWidth,kCareerPhotoHeight};
                pause_textures.push_back(std::move(photo));}
            // ==== career story ==== the team logos from the GAME: the choices are the children of db.big's
            // challenge_team_logos/predefined (name `logo_<x>`, asset id text in field C25F26D48CEABD7C) and each picture is
            // data/fe/cas/logos/logo_object_team_logo_<x>_mat.rx2 of fedynamic.big (as the start-up preview reads them). The
            // converted private/menu/teamlogos list is only the fallback when the archives are not there.
            if(const auto* logo_db=park_db?park_db:sound_db.get();logo_db&&o.game_big_dir&&skate3::io::is_regular_file(*o.game_big_dir/"fedynamic.big"))try{
                if(const auto* predefined=logo_db->find_collection("challenge_team_logos","predefined")){
                    const assets::BigArchive frontend(*o.game_big_dir/"fedynamic.big");
                    for(const auto& collection:logo_db->collections()){
                        if(collection.class_key!=predefined->class_key||collection.parent!=predefined->key)continue;
                        const auto field=logo_db->resolve_field(collection,0xC25F26D48CEABD7Cull);
                        auto name=logo_db->name(collection.key);
                        if(!field||!field->value||!field->value->is_text()||!name.starts_with("logo_"))continue;
                        char asset[32];std::snprintf(asset,sizeof asset,"0x%016llx",std::stoull(field->value->text(),nullptr,0));
                        const std::string file="data/fe/cas/logos/logo_object_team_logo_"+name.substr(5)+"_mat.rx2";
                        const auto* entry=frontend.find(file);if(!entry)continue;
                        const auto rx2_bytes=frontend.read(*entry);
                        const auto rx2=assets::parse_rx2(rx2_bytes,file);
                        auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,file);
                        if(decoded.empty()||rx2.textures.empty())continue;
                        fe_images[std::string("teamlogo:")+asset]={static_cast<std::uint32_t>(pause_textures.size()),rx2.textures.front().width,rx2.textures.front().height};
                        pause_textures.push_back(std::move(decoded.front()));
                        retail_logos_.push_back({name,asset});}
                    std::size_t brands=0; // the opposing teams' brand logos (the team result screen)
                    constexpr std::string_view kBrand="data/fe/cas/logos/logo_object_team_brand_logo_";
                    for(const auto& entry:frontend.entries()){
                        if(!entry.path.starts_with(kBrand)||!entry.path.ends_with("_mat.rx2"))continue;
                        const std::string brand=entry.path.substr(kBrand.size(),entry.path.size()-kBrand.size()-8);
                        const auto rx2_bytes=frontend.read(entry);
                        const auto rx2=assets::parse_rx2(rx2_bytes,entry.path);
                        auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,entry.path);
                        if(decoded.empty()||rx2.textures.empty())continue;
                        fe_images["teamlogo:brand_"+brand]={static_cast<std::uint32_t>(pause_textures.size()),rx2.textures.front().width,rx2.textures.front().height};
                        pause_textures.push_back(std::move(decoded.front()));++brands;}
                    if(!retail_logos_.empty()){std::cout<<"TEAM_LOGOS "<<retail_logos_.size()<<" logos + "<<brands<<" brand logos from db.big + fedynamic.big\n";if(team_)team_->set_logos(retail_logos_);}}
            }catch(const std::exception& e){std::cout<<"TEAM_LOGOS not read from the game ("<<e.what()<<"): the converted list\n";retail_logos_.clear();}
            skate3::io::ifstream logos(retail_logos_.empty()?resolve_demo_asset("private/menu/teamlogos.txt"):std::filesystem::path{});
            const auto logo_dir=resolve_demo_asset("private/menu/teamlogos");
            for(std::string line;retail_logos_.empty()&&std::getline(logos,line);){
                std::istringstream in(line);std::string tag,name,asset,file;
                if(!(in>>tag>>name>>asset>>file)||tag!="logo")continue;
                try{
                    const auto rx2_bytes=read(logo_dir/file);
                    const auto rx2=assets::parse_rx2(rx2_bytes,file);
                    auto decoded=assets::decode_rx2_ui_textures(rx2_bytes,file);
                    if(decoded.empty()||rx2.textures.empty())continue;
                    fe_images["teamlogo:"+asset]={static_cast<std::uint32_t>(pause_textures.size()),rx2.textures.front().width,rx2.textures.front().height};
                    pause_textures.push_back(std::move(decoded.front()));
                }catch(const std::exception& e){std::cerr<<"team logo "<<file<<" unavailable: "<<e.what()<<'\n';}
            }
            team_->read_save(); // ==== career story ==== the New Teammate screen, the standings, posters and magazines show these names before Edit Skaters is ever opened
            if(const auto context=load_movie("source/screens/TeamSkater_Selection/import_skater")){
                try{
                    import_skater_=std::make_unique<assets::ImportSkaterScreen>(context);configure_screen(*import_skater_);
                    team_->set_import(import_skater_.get());
                    pause_fe->add_screen("ImportSkater",import_skater_.get());
                    team_->import_skater=[this](int slot){if(pause_fe->push_overlay("ImportSkater"))ask_preset("ID_IMPORT_SKATER_CONFIRM_IMPORT",[this,slot](int preset){team_->close();request_cas_enter(slot,preset);});};
                }catch(const std::exception& e){std::cerr<<"FE screen ImportSkater unavailable: "<<e.what()<<'\n';}
            }
            if(o.new_career)try{ // ==== career story ==== the pages of a new career's first start: their own copies of the movies, nothing here is saved
                const NewCareerFlow::Movies movies{load_movie("source/screens/bootflow/welcomescreen"),load_movie("source/screens/TeamSkater_Selection/team_management"),
                    load_movie("source/screens/TeamSkater_Selection/team_management_boot"),load_movie("source/screens/TeamSkater_Selection/import_skater"),load_movie("source/screens/popup/sk8popup"),
                    load_movie("source/screens/bootflow/coachfrank"),load_movie("source/screens/main/fmv_popup")};
                new_career_=std::make_unique<NewCareerFlow>(movies,NewCareerFlow::Host{[this](assets::RetailScreen& screen){configure_screen(screen);},retail_logos_,
                    [this](std::string_view name){return fe_image(name);},[this](const std::string& cue){native_sounds_.push_back(cue);},[this](std::uint32_t hash){queue_fe_sound(hash);},
                    static_cast<int>(crossbar_tables->apt_keys.at("AptUp")),static_cast<int>(crossbar_tables->apt_keys.at("AptDown"))});
                camera_preview_slots_.emplace();
                for(auto& slot:*camera_preview_slots_){
                    slot=static_cast<std::uint32_t>(pause_textures.size());
                    assets::SkateTexture black;black.name="camera:preview";black.width=256;black.height=144;black.rgba.assign(256u*144u*4u,0);
                    for(std::size_t texel=3;texel<black.rgba.size();texel+=4)black.rgba[texel]=255;
                    pause_textures.push_back(std::move(black));
                }
            }catch(const std::exception& e){std::cout<<"NEW_CAREER pages unavailable: "<<e.what()<<'\n';new_career_.reset();}
        }
        pause_fe->sub_option_selected=[this](const assets::CrossbarItem& item,int sub){
            if(item.sub_option_kind==0){ // skate.Park (0x8261E564): 0 New Park pushes ParkSetup (state 58); 1 My Parks a browser of saved parks
                // (state 59); 2 Community Parks is online; 3 Tutorial starts the tut_park_01 challenge.
                if(sub==0&&park_setup_){pause_fe->open_screen("ParkSetup");return false;}
                if(sub==1&&my_parks_){my_parks_->set_content(assets::CommonBrowserScreen::Content::parks);pause_fe->open_screen("CommonBrowser");return false;}
                if(sub==3){ // 0x8261E68C: teleport to tut_park_01_challengelocator_01 (the tut_skpk_01 sign-up in StartPark), close the menu
                    park_request_=ParkRequest{"DIST_StartPark","","","locator:tut_park_01_challengelocator_01"};
                    return false;
                }
                std::cout<<"SKATE_PARK sub-option "<<sub<<" Community Parks: online\n";
                return false;
            }
            if(item.sub_option_kind==3){ // skate.Reel: 0 My Replays, 1 My Photos (local CommonBrowser lists); 2 / 3 community (online)
                if(sub<=1&&my_parks_){my_parks_->set_content(sub==0?assets::CommonBrowserScreen::Content::videos:assets::CommonBrowserScreen::Content::photos);pause_fe->open_screen("CommonBrowser");return false;}
                std::cout<<"SKATE_REEL sub-option "<<sub<<" community: online\n";
                return false;
            }
            if(item.sub_option_kind==4){
                if(sub==0){settings_.trick_analyzer=!settings_.trick_analyzer;if(settings_.trick_analyzer)settings_.manual_meter=false;}
                else if(sub==1){settings_.manual_meter=!settings_.manual_meter;if(settings_.manual_meter)settings_.trick_analyzer=false;}
                std::cout<<"ON_SCREEN_HELP trick_analyzer="<<settings_.trick_analyzer<<" manual_meter="<<settings_.manual_meter<<'\n';
                return true;
            }
            return false;
        };
        // Free Play skater picker (cas/spawnskater). HOST rows: private/menu/skater-roster.txt (tools/skater_roster.py).
        if(const auto picker=load_movie("source/screens/cas/spawnskater")){
            skate3::io::ifstream roster(freeplay_roster_path());
            const auto text16=[](std::string_view s){std::u16string out;for(char c:s)out.push_back(static_cast<char16_t>(static_cast<unsigned char>(c)));return out;};
            // Retail capture: header 'You' / the player's skater 'The Legend' / header 'Pro Skaters:' / the pros alphabetically.
            // HOST: the strings are literal (their FE label ids are not recovered).
            spawn_model.rows.push_back({"",text16("You"),true,false});
            spawn_model.rows.push_back({"player",text16("The Legend"),false,false});
            std::vector<assets::SpawnSkaterModel::Row> pros,others;
            std::optional<assets::BigArchive> marquee; // ==== Free Play characters ==== the game's marquee.big (its recipes enable rows)
            {std::error_code ec;std::filesystem::path path=o.game_big_dir?o.game_big_dir->parent_path()/"content/marquee.big":std::filesystem::path{};
                if(path.empty()||!skate3::io::exists(path,ec))path=resolve_demo_asset("skate 3 data/game/data/content/marquee.big");
                try{if(skate3::io::exists(path,ec)){marquee.emplace(path);call_skater_marquee_path_=path;}}catch(const std::exception& e){std::cout<<"FREEPLAY_ROSTER marquee.big unreadable: "<<e.what()<<'\n';}}
            for(std::string line;std::getline(roster,line);){
                if(!line.empty()&&line.back()=='\r')line.pop_back();
                std::vector<std::string> fields;std::istringstream stream(line);for(std::string field;std::getline(stream,field,'|');)fields.push_back(std::move(field));
                if(fields.size()!=6)throw std::runtime_error("Invalid original FreePlay roster; regenerate tools/cas/export_freeplay_roster.py");
                if(fields[3]=="1")roster_initial_.insert(fields[1]); // ==== Call Skater ==== the native seeds (build_call_skater_rows)
                const bool unlocked=fields[3]=="1"||o.all_skaters||std::find(o.unlocked_skater_recipes.begin(),o.unlocked_skater_recipes.end(),fields[1])!=o.unlocked_skater_recipes.end();
                if(!unlocked)continue;
                assets::SpawnSkaterModel::Row row;row.recipe=fields[1];row.regular_stance=fields[4]=="1";
                row.name=pause_localization->find(fields[2]).value_or(text16(fields[1]));
                const auto native=resolve_demo_asset(std::filesystem::path("private/npcs/pros_f")/(row.recipe+".s3skater"));
                // ==== Free Play characters ==== a skater the game can build: his marquee recipe (the deck viewer builds him from
                // marquee.big, marquee_skater.hpp), else a converted bundle. Never another character in his place.
                row.enabled=skate3::io::exists(native)||(marquee&&marquee->find("data/content/recipe/marquee/"+row.recipe+".xml"));
                if(fields[0]=="pro")pros.push_back(std::move(row));else if(fields[0]=="other")others.push_back(std::move(row));
            }
            const auto append_group=[&](auto& rows,std::u16string title){if(rows.empty())return;std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){return a.name<b.name;});spawn_model.rows.push_back({"",std::move(title),true,false});for(auto& row:rows)spawn_model.rows.push_back(std::move(row));};
            append_group(pros,u"Pro Skaters:");append_group(others,u"Other Skaters:");
            if(!roster.is_open())std::cerr<<"FREEPLAY_ROSTER original inputs missing; only player available (export_freeplay_roster.py)\n";
            spawn_model.highlight=1; // 'The Legend'
            if(spawn_model.rows.size()>1){
                spawn_skater=std::make_unique<assets::SpawnSkaterScreen>(picker,spawn_model);
                spawn_skater->textures=fe_lookup;
                if(const auto up=crossbar_tables->apt_keys.find("AptUp");up!=crossbar_tables->apt_keys.end())spawn_skater->key_up=up->second;
                if(const auto down=crossbar_tables->apt_keys.find("AptDown");down!=crossbar_tables->apt_keys.end())spawn_skater->key_down=down->second;
                pause_fe->set_spawn_skater(spawn_skater.get());
                // ==== Call Skater ==== the same movie in SkateWith mode (100); its rows: build_call_skater_rows, on every open.
                build_call_skater_rows(called_model_);
                skate_with=std::make_unique<assets::SkateWithScreen>(picker,called_model_);
                skate_with->screen().textures=fe_lookup;skate_with->screen().key_up=spawn_skater->key_up;skate_with->screen().key_down=spawn_skater->key_down;
                skate_with->refresh=[this](assets::SpawnSkaterModel& m){build_call_skater_rows(m);};
                if(const auto popup=load_movie("source/screens/popup/sk8popup"))try{ // OnMenuSelect 8264DB30: OpenPopup
                    skate_with_popup_=std::make_unique<assets::ChoicePopup>(popup);configure_screen(*skate_with_popup_);skate_with->popup=skate_with_popup_.get();
                }catch(const std::exception& e){std::cerr<<"FE screen Call Skater popup unavailable: "<<e.what()<<'\n';}
                pause_fe->add_screen("SkateWith",skate_with.get());
            }
        }
        std::cout << "FrontEnd screen registry: " << crossbar_tables->screen_templates.size() << " templates";
        for(const auto& screen : crossbar_tables->screen_templates) if(screen.name=="TeamManagement"||screen.name=="OfflineProfile"||screen.name=="FreeSkateOption"||screen.name=="PartyPlay") std::cout << " [" << screen.name << "=" << screen.movie << "]";
        std::cout << std::endl;
        std::cout << "Crossbar: mode " << crossbar_model->mode().key << " (" << crossbar_tables->items.size() << " items) movies="
                  << movie_cache.size() << " textures=" << pause_textures.size() << (challenge_map?" challenge map ready":"") << "\n";
    }

    assets::MissionEntryModel entry_model;bool poster_input_=false;
    std::shared_ptr<assets::AptLocalization> pause_localization;
    std::vector<assets::SkateTexture> pause_textures;
    std::map<std::string,assets::AptFontBinding> pause_fonts;
    std::vector<render::UiVertex> pause_vertices;
    std::vector<render::UiBatch> pause_batches;
    std::unique_ptr<assets::CrossbarTables> crossbar_tables;
    std::unique_ptr<assets::CrossbarMenuModel> crossbar_model;
    std::unique_ptr<assets::CrossbarScreen> crossbar;
    assets::ChallengeMapModel challenge_map_model;
    std::map<std::string,assets::AptTextureBinding,std::less<>> fe_images; // fe\source\images\... -> UI texture slot
    std::unique_ptr<assets::ChallengeMapScreen> challenge_map;
    std::unique_ptr<assets::PauseFrontEnd> pause_fe;
    std::unique_ptr<assets::MissionEntryScreen> entry_screen;
    void refresh_loading_stats(){
        const auto seed=static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        loading_screen->set_stats(profile_save().statistics().loading_rows(16,settings_.units,seed));
        loading_screen->seed_tips(seed^0x9E3779B9u); // ==== loading tips ==== the pick (TU3: the profile RNG, +244)
    }
    std::unique_ptr<assets::LoadingScreen> loading_screen;
    // ==== saves ==== the game's save icon (autosave control's save tag), shown for each memcard write (profile and content saves
    // call save_icon::notify_write) at the place TU3's FrontEndManager+0x1A0 gave it then: the centre (Edit Skater's Finish) or
    // the bottom-right corner (assets/save_icon_state.hpp, research/SAVE_ICON.md)
    std::unique_ptr<assets::SaveIndicator> save_indicator_;
    std::uint64_t seen_writes_=assets::save_icon::last_request().serial;
    // ==== saves ==== the pause screens that save (research/BUGFIX_NOV20B.md 5, RECOVERED): leaving Options (8260D158, changed byte
    // +80 from the compare 8260E388) or the Music Player (8260BCF8, +84) after a change requests a profile save, as does leaving the
    // team screen (82651B40, +72) after an edit; the corner icon (Options' OnLeave clears FrontEndManager+0x1A0 first). No other
    // pause screen saves, and nothing saves when the pause menu closes. Only with a profile save in use (mbIsUsingSavedProfile).
    const assets::FeScreen* save_watch_screen_=nullptr;
    assets::GameSettings save_watch_settings_{};
    std::uint64_t save_watch_writes_=0;
    assets::MusicPlayerScreen* music_player_screen_=nullptr;
    void watch_save_screens(){
        const assets::FeScreen* now=pause_fe->current_screen();
        if(now==save_watch_screen_)return;
        const assets::FeScreen* left=save_watch_screen_;
        const bool settings_screen=left&&(left==static_cast<const assets::FeScreen*>(options_)||left==static_cast<const assets::FeScreen*>(music_player_screen_));
        auto& profile=profile_save();
        auto before=save_watch_settings_;before.music_song_index=settings_.music_song_index; // (the song moving on by itself is no change)
        if(settings_screen&&!(before==settings_)&&!profile.path().empty()){
            assets::save_icon::set_central(false);
            try{assets::save_hooks::collect_settings(profile_settings(),profile);profile.write();}catch(const std::exception& e){std::cerr<<"PROFILE_SAVE settings not written: "<<e.what()<<'\n';}
            assets::save_icon::notify_write();
            std::cout<<"AUTOSAVE "<<(left==static_cast<const assets::FeScreen*>(options_)?"Options":"Music Player")<<" left with a change\n";
        }else if(left&&left==static_cast<const assets::FeScreen*>(team_)&&assets::ProfileSave::write_count()!=save_watch_writes_&&!profile.path().empty()){
            assets::save_icon::notify_write();
            std::cout<<"AUTOSAVE team screen left with a change\n";
        }
        save_watch_screen_=now;save_watch_settings_=settings_;save_watch_writes_=assets::ProfileSave::write_count();
    }
    void update_save_indicator(double dt){ // before the loading screen draws: the console hides the loading wheel under the save icon
        if(!save_indicator_)return;
        if(const auto request=assets::save_icon::last_request();request.serial!=seen_writes_){
            seen_writes_=request.serial;save_indicator_->show(request.central);
            std::cout<<"SAVE_ICON shown "<<(request.central?"central":"corner")<<'\n';}
        const bool was_visible=save_indicator_->visible();
        save_indicator_->update(dt);
        if(was_visible&&!save_indicator_->visible())std::cout<<"SAVE_ICON hidden\n";
        // EnableLoadingTag does nothing while the save tag is on; EnableAutoSaveTag(false) re-enables the load tag (825DF4F8)
        if(loading_screen)loading_screen->set_wheel_visible(!save_indicator_->visible());
    }
    void render_save_indicator(){if(save_indicator_)save_indicator_->render(pause_vertices,pause_batches);} // on top of everything
public:
    // HOST capture hook (--save-icon-shot PATH): PNGs of the presented frames 10 and 60 frames after each save icon appears
    // (PATH-1.png, PATH-2.png, ...), in a scene or on the loading screen. Process-wide, so it follows the icon across reloads.
    static std::filesystem::path& save_icon_shot(){static std::filesystem::path p;return p;}
private:
    void save_icon_shot_frame(DebugViewer& viewer){
        static std::uint64_t serial=assets::save_icon::last_request().serial;static int age=-1,taken=0;
        if(save_icon_shot().empty()||!save_indicator_)return;
        if(const auto r=assets::save_icon::last_request();r.serial!=serial){serial=r.serial;age=0;}
        if(age>=0&&++age>60)age=-1;
        if((age==10||age==60)&&save_indicator_->visible()){
            auto path=save_icon_shot();path.replace_filename(path.stem().string()+"-"+std::to_string(++taken)+".png");
            viewer.request_screenshot(path);
            std::cout<<"SAVE_ICON_SHOT "<<(save_indicator_->central()?"central":"corner")<<" -> "<<path.string()<<'\n';
        }
    }
    std::unique_ptr<assets::TrickDisplayScreen> trick_display;
    std::unique_ptr<assets::HudCentralScreen> hud_central;
    std::unique_ptr<assets::ChyronScreen> chyron; // ==== music ==== main/chyron: the now-playing popup
    std::unique_ptr<assets::KilledItScreen> killed_it_;
    std::unique_ptr<assets::KilledItScreen> owned_it_; // ==== career story ==== OwnedItHUD (screens/challenge/ownthespot)
    std::unique_ptr<assets::KilledItScreen> photo_treatment_; // ==== career story ==== PhotoTreatment (hudComponents/phototreatment)
    std::unique_ptr<assets::KilledItScreen> map_tutorial_;    // ==== career story ==== FMV_tutorial_map (tutorial_videos/map_tutorial)
    bool map_tutorial_on_=false;double map_tutorial_seconds_=0.;
    std::unique_ptr<assets::HudTutorialScreen> hud_tutorial_;
    std::string callout_picture_;assets::TrickInputs callout_inputs_{};
    std::unique_ptr<assets::HudObjectiveScreen> hud_objective;
    std::unique_ptr<assets::HudDistanceScreen> hud_distance;
    assets::FreeSkateOptionsModel freeskate_model;
    std::unique_ptr<assets::FreeSkateOptionsScreen> freeskate_options;
    std::vector<std::unique_ptr<assets::RetailScreen>> submenus_;
    std::unique_ptr<assets::CreditsScreen> credits_;
    std::unique_ptr<assets::VideoCalibrationScreen> calibration_;
    std::unique_ptr<assets::ParkSetupScreen> park_setup_;
    std::size_t park_setup_logged_=0; // the record count whose template pictures were last logged
    std::unique_ptr<assets::PartyPlayScreen> party_play_;
    std::unique_ptr<assets::CommonBrowserScreen> my_parks_;
    std::array<assets::AptTextureBinding,8> park_thumb_bindings_{}; // My Parks thumbnails (memcard_texture)
    std::array<std::uint32_t,8> park_thumb_ids_{};
    std::size_t park_thumb_next_=0;
    std::unique_ptr<assets::TextEntryPopup> save_park_;
    std::unique_ptr<assets::TextEntryPopup> cheat_entry_; // ==== cheat codes ==== owned here, opened and drawn by ExtrasScreen (code_popup)
    int teammate_index_=1;bool teammate_named_=false,teammate_row_ran_=false;std::optional<std::string> teammate_name_; // ==== career story ==== the New Teammate screen's typed name
    std::unique_ptr<assets::TextEntryPopup> name_entry_;  // ==== text entry ==== the team / teammate name, TeamManagementScreen::name_popup
    std::unique_ptr<assets::ChoicePopup> park_popup_;     // ==== skate.Park ==== the TU3 option popups of the park flows
    std::unique_ptr<assets::Challenge101Screen> challenge_101_; // ==== career story ==== the note after a Skate School lesson
    std::unique_ptr<assets::ChoicePopup> end_popup_;      // ==== Party Play ==== 0xD5 / 0xD9 over the end options (open_end_popup)
    std::optional<bool> end_popup_answer_;
    std::unique_ptr<assets::ObjectQuickMenuScreen> quick_menu_; // ==== skate.Park editor ==== FE state 54 (objectdropper/objectquickmenu)
    bool catalog_is_park_=false;                          // the dropper catalogue holds the park worlds' (terrain + DMO) items
    bool lt_down=false,rt_down=false;                     // the triggers as the editor last saw them (LT 10 / 54, RT 7 / 51)
    std::vector<std::function<void()>> deferred_;         // run at the next frame (a popup chained from another popup's choice)
    void run_deferred(){if(deferred_.empty())return;auto run=std::move(deferred_);deferred_.clear();for(auto& f:run)f();}
    int park_popups_queued_=0;                            // show_park_popup calls whose popup has not opened yet (open_object_dropper waits)
    bool park_popup_from_play_=false;                     // the popup up was asked in play: its close goes back to play
    double park_popup_wait_ms_=-1.0;                      // PopupWait::after_ms left while the popup is shown
    std::function<void()> park_popup_elapsed_;            // PopupWait::elapsed (cleared when the popup is chosen / cancelled)
    std::unique_ptr<assets::ImportSkaterScreen> import_skater_;
    std::optional<int> teammate_preset_;bool teammate_presets_=false;
    std::optional<std::uint32_t> portrait_slot_;
    bool cutscene_=false;float screen_fade_=0.f,challenge_fade_=0.f,challenge_grain_=0.f,challenge_screen_=0.f;bool screen_fade_white_=false,challenge_no_hud_=false;
    std::unique_ptr<BootScreen> boot_legal_,boot_press_;bool boot_black_=false; // ==== startup sequence ====
    std::unique_ptr<NewCareerFlow> new_career_;std::optional<std::array<std::uint32_t,2>> camera_preview_slots_;bool camera_previews_=false; // ==== career story ====
    std::unique_ptr<BootScreen> boot_language_;std::unique_ptr<assets::ChoicePopup> boot_warning_,boot_scan_;std::unique_ptr<BootWheel> boot_wheel_;bool boot_wheel_on_=false;
    std::optional<std::uint32_t> movie_slot_;bool movie_overlay_=false;float movie_aspect_=16.f/9.f,movie_screen_aspect_=16.f/9.f;
    std::unique_ptr<FilmSkipPrompt> film_prompt_;
    std::optional<std::uint32_t> photo_backdrop_slot_; // ==== skater photo ==== the photo's background (kPortraitWidth x kPortraitHeight)
    std::unique_ptr<assets::ObjectDropperScreen> object_dropper_;
    std::unique_ptr<assets::CreateSkaterScreen> create_skater_;
    std::unique_ptr<assets::ConfirmPopup> cas_popup_;
    assets::TeamManagementScreen* team_=nullptr;
    assets::TrickGuideScreen* trick_guide_=nullptr;bool trick_guide_was_open_=false,keep_crossbar_=false; // ==== trick guide ====
    std::optional<CasEnter> cas_enter_request_;bool cas_exit_request_=false;
    std::filesystem::path cas_thumb_dir_;
    std::shared_ptr<const assets::BigArchive> cas_fe_big_; // the retail big/fedynamic.big (part thumbnails)
    std::array<assets::AptTextureBinding,40> cas_thumb_bindings_{};
    std::array<std::string,40> cas_thumb_names_;
    std::array<assets::AptTextureBinding,96> cas_swatch_bindings_{};
    std::array<std::uint32_t,96> cas_swatch_colour_{};
    std::array<std::uint64_t,96> cas_swatch_used_{};
    bool swatch_pool_ready_=false;
    // The swatch pool (RetailScreen::solid_texture): 96 reserved 4x4 UI textures, shared by Create-A-Skater's colour rows, the
    // park editor's Properties box and its quick menu's Color grid (up to 64 colours on screen at once: a slot showing a colour
    // must not be refilled while that colour is still drawn). Reserved once while the menu's textures are being collected
    // (before their upload).
    void ensure_swatch_pool(){
        if(std::exchange(swatch_pool_ready_,true))return;
        for(std::size_t k=0;k<cas_swatch_bindings_.size();++k){
            cas_swatch_bindings_[k]={static_cast<std::uint32_t>(pause_textures.size()),4,4};
            assets::SkateTexture blank;blank.name="cas_swatch_"+std::to_string(k);blank.width=blank.height=4;blank.rgba.assign(64,0);
            pause_textures.push_back(std::move(blank));
        }
    }
    // A slot holding `rgba` (0xRRGGBBAA): the one already showing it, else the least recently used one, refilled.
    const assets::AptTextureBinding* swatch_texture(std::uint32_t rgba){
        if(!swatch_pool_ready_)return nullptr;
        std::size_t pick=0;
        for(std::size_t k=0;k<cas_swatch_colour_.size();++k){
            if(cas_swatch_used_[k]&&cas_swatch_colour_[k]==rgba){cas_swatch_used_[k]=++cas_thumb_clock_;return &cas_swatch_bindings_[k];}
            if(cas_swatch_used_[k]<cas_swatch_used_[pick])pick=k;
        }
        cas_swatch_colour_[pick]=rgba;cas_swatch_used_[pick]=++cas_thumb_clock_;
        assets::SkateTexture t;t.width=t.height=4;t.rgba.resize(64);
        for(std::size_t i=0;i<16;++i){t.rgba[i*4]=static_cast<std::uint8_t>(rgba>>24);t.rgba[i*4+1]=static_cast<std::uint8_t>(rgba>>16);t.rgba[i*4+2]=static_cast<std::uint8_t>(rgba>>8);t.rgba[i*4+3]=static_cast<std::uint8_t>(rgba);}
        cas_thumb_uploads_.emplace_back(cas_swatch_bindings_[pick].slot,std::move(t));
        return &cas_swatch_bindings_[pick];
    }
    std::array<std::uint64_t,40> cas_thumb_used_{};
    std::uint64_t cas_thumb_clock_=0;
    std::vector<std::pair<std::uint32_t,assets::SkateTexture>> cas_thumb_uploads_;
    std::unordered_set<std::string> cas_thumb_failed_; // pictures that threw: logged once, not read again
    // "fe\source\images\sponsor_logos\<brand>": Create-A-Skater's rows and a pro's name card
    const assets::AptTextureBinding* sponsor_logo(std::string_view name){
        static constexpr std::string_view logos="fe\\source\\images\\sponsor_logos\\";
        return name.starts_with(logos)?cas_pooled_image(cas_logo_dir_,cas_logo_bindings_,cas_logo_names_,cas_logo_used_,name.substr(logos.size())):nullptr;}
    // the least recently used slot of a pool takes a new image (same size as the pool's probe)
    template<std::size_t N> const assets::AptTextureBinding* cas_pooled_image(const std::filesystem::path& dir,std::array<assets::AptTextureBinding,N>& slots,
                                                                             std::array<std::string,N>& names,std::array<std::uint64_t,N>& used,std::string_view name){
        std::string key(name);for(auto& c:key)c=c=='\\'?'/':static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::size_t pick=0;
        for(std::size_t k=0;k<N;++k){
            if(names[k]==key){used[k]=++cas_thumb_clock_;return &slots[k];}
            if(used[k]<used[pick])pick=k;
        }
        if(slots[pick].width==0||cas_thumb_failed_.contains(key))return nullptr;
        // (user 2026-12-17: a damaged DLC pack's thumbnail closed the game from the Hoodies list) a bad picture leaves its slot empty
        std::vector<assets::SkateTexture> decoded;
        try{std::vector<std::uint8_t> bytes;if(!cas_image_bytes(dir,key,bytes))return nullptr;decoded=assets::decode_rx2_ui_textures(bytes,key);}
        catch(const std::exception& e){std::cerr<<"CAS thumbnail "<<key<<" unreadable: "<<e.what()<<'\n';cas_thumb_failed_.insert(key);return nullptr;}
        if(decoded.empty()||decoded.front().width!=slots[pick].width||decoded.front().height!=slots[pick].height)return nullptr;
        names[pick]=key;used[pick]=++cas_thumb_clock_;
        cas_thumb_uploads_.emplace_back(slots[pick].slot,std::move(decoded.front()));
        return &slots[pick];
    }
    // ==== skate.Park ==== New Park's picture (FE state 58): ParkSetup_GetSelectedThumbnail 825B4638 answers
    // "fe\source\images\skatepark\" + the selected template's Hash_6327D79EE89200D8 (825D2CC0), and the movie's image_renderer hands
    // that to Game.ImageRenderer_Load 825A5D08 -> FEImageRenderer::AddTexture 825E1B50 -> FETextureData::Load 825E37F0, which loads
    // "data\" + name + ".rx2" through the game's asset manager (assman::FilenameToAssetID + cAssetLoader::LoadAsset): the file comes
    // from whichever mounted archive holds it. The base templates' pictures are in big/fedynamic.big; a DLC lot's are in its pack's
    // .big (dlcbig:, Sk8::DLC::Manager::EnumerateContent 0x825810B0), e.g. play_00000000.big screen_zen_park{,_empty}.rx2 (Zen Plaza)
    // and creator_00000000.big screen_backlot_park* / screen_dtnight_park*. Read here at run time from those retail archives, the
    // base game first, then the packs in path order (the first archive holding a name wins, as CasSources does), every picture of
    // the folder when the screen is built (HOST: the UI texture table is uploaded once per scene, so none is loaded on selection).
    // Keys are lower case; the lookup lower-cases a name it does not find as given (an Xbox file name has no case).
    void load_park_setup_pictures(const std::optional<std::filesystem::path>& game_big_dir){
        static constexpr std::string_view folder="data/fe/source/images/skatepark/";
        std::vector<std::filesystem::path> archives;
        if(const auto base=assets::find_cas_game_file("big/fedynamic.big",game_big_dir?*game_big_dir:std::filesystem::path{});!base.empty())archives.push_back(base);
        else std::cerr<<"PARK_SETUP pictures: the game's big/fedynamic.big was not found\n";
        try{for(const auto& big:assets::find_dlc_bigs())archives.push_back(big);}catch(const std::exception&){}
        for(const auto& path:archives)try{
            const assets::BigArchive archive(path);
            std::size_t loaded=0;
            for(const auto& e:archive.entries()){
                std::string p=e.path;for(auto& c:p)c=c=='\\'?'/':static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if(!p.starts_with(folder)||!p.ends_with(".rx2"))continue;
                const auto stem=p.substr(folder.size(),p.size()-folder.size()-4);
                if(stem.empty()||stem.find('/')!=std::string::npos)continue;
                const auto key="fe\\source\\images\\skatepark\\"+stem;
                if(fe_images.contains(key))continue; // an earlier archive has it
                const auto bytes=archive.read(e);
                const auto rx2=assets::parse_rx2(bytes,p);
                auto decoded=assets::decode_rx2_ui_textures(bytes,p);
                if(decoded.empty()||rx2.textures.empty())continue;
                fe_images[key]={static_cast<std::uint32_t>(pause_textures.size()),rx2.textures.front().width,rx2.textures.front().height};
                pause_textures.push_back(std::move(decoded.front()));
                ++loaded;
            }
            if(loaded)std::cout<<"PARK_SETUP pictures: "<<loaded<<" from "<<path.string()<<" "<<folder<<'\n';
        }catch(const std::exception& e){std::cerr<<"PARK_SETUP pictures of "<<path.string()<<" unavailable: "<<e.what()<<'\n';}
    }
    // The retail big/fedynamic.big the part thumbnails are read from: the game's data folder as the CAS finds it
    // (assets::find_cas_game_file: --game-data, the createacharacter.big's folder, the playtest's game data, ...). Throws when none.
    static std::shared_ptr<const assets::BigArchive> open_cas_fe_big(const std::optional<std::filesystem::path>& game_big_dir){
        const auto path=assets::find_cas_game_file("big/fedynamic.big",game_big_dir?*game_big_dir:std::filesystem::path{});
        if(path.empty())throw std::runtime_error("the game's big/fedynamic.big was not found");
        return std::make_shared<const assets::BigArchive>(path);
    }
    // An image of the pool: the part thumbnails from the retail fedynamic.big's data/fe/cas, and a part thumbnail the base game lacks
    // from the DLC packs' data/fe/cas (==== DLC ==== TU3 loads "fe\cas\..." through every mounted device, the DLC bigs included);
    // the sponsor logos the same way from data/fe/source/images/sponsor_logos (==== retail direct ====).
    bool cas_image_bytes(const std::filesystem::path& dir,const std::string& key,std::vector<std::uint8_t>& bytes){
        const char* folder=dir==cas_thumb_dir_?"data/fe/cas/":dir==cas_logo_dir_?"data/fe/source/images/sponsor_logos/":nullptr;
        if(!folder){try{bytes=read(dir/(key+".rx2"));return true;}catch(const std::exception&){}return false;}
        const std::string entry=folder+key+".rx2";
        if(cas_fe_big_)try{if(const auto* e=cas_fe_big_->find(entry)){bytes=cas_fe_big_->read(*e);return true;}}catch(const std::exception&){}
        const auto& sources=cas_session().sources;
        if(!sources)return false;
        try{if(auto dlc=sources->read_dlc(entry)){bytes=std::move(*dlc);return true;}}catch(const std::exception&){}
        return false;
    }
    const assets::AptTextureBinding* cas_thumbnail(std::string_view name){return cas_pooled_image(cas_thumb_dir_,cas_thumb_bindings_,cas_thumb_names_,cas_thumb_used_,name);}
    template<std::size_t N> void cas_repool(const std::filesystem::path& dir,const std::array<assets::AptTextureBinding,N>& slots,std::array<std::string,N>& names){
        for(std::size_t k=0;k<N;++k){
            if(names[k].empty())continue;
            std::vector<std::uint8_t> bytes;
            if(cas_image_bytes(dir,names[k],bytes))try{auto decoded=assets::decode_rx2_ui_textures(bytes,names[k]);
                if(!decoded.empty()&&decoded.front().width==slots[k].width&&decoded.front().height==slots[k].height){cas_thumb_uploads_.emplace_back(slots[k].slot,std::move(decoded.front()));continue;}}
            catch(const std::exception&){}
            names[k].clear();
        }
    }
    // ==== challenge map panel ==== the location photos (CIC.GetImage -> image_renderer LoadRX2Texture -> Game.ImageRenderer_Load
    // -> FEImageRenderer::AddTexture 825E1B50 -> FETextureData::Load 825E37F0: Snprintf("%s%s%s", "data\\", name, ".rx2"), '/' ->
    // '\\', loaded by asset id from the mounted archives). Read at run time from the retail big/fedynamic.big
    // (data/fe/source/images/locations/*.rx2), then the DLC packs (their own DLC_location_* photos); decoded into a few UI slots
    // reserved per image size by prepare_map_images (UI slots have a fixed size), least recently used first.
    struct MapPhotoSlot{assets::AptTextureBinding binding;std::string name;std::uint64_t used=0;};
    mutable std::vector<MapPhotoSlot> map_photo_slots_; // upload() (const) blanks them
    bool map_photos_prepared_=false;
    std::optional<std::filesystem::path> map_game_big_dir_;
    std::shared_ptr<const assets::BigArchive> map_fe_big_;                 // big/fedynamic.big
    std::optional<std::vector<std::shared_ptr<const assets::BigArchive>>> map_dlc_bigs_; // opened on first DLC lookup
    // db.big with the DLC packs' vaults (the DLC fe_locations records live there), else db.big alone.
    const assets::AttribDatabase* map_database(){
        if(park_db)return park_db;
        if(map_game_big_dir_)if(const auto* merged=park_session::database(map_game_big_dir_))return merged;
        return sound_db.get();
    }
    static std::string map_photo_key(std::string_view name){
        std::string key(name);for(auto& c:key)c=c=='\\'?'/':static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return key;
    }
    static std::string map_picture_key(const std::string& picture){return map_photo_key("fe\\source\\images\\map\\"+picture);}
    bool map_photo_bytes(std::string_view name,std::vector<std::uint8_t>& bytes){
        const auto path="data/"+map_photo_key(name)+".rx2";
        try{
            if(!map_fe_big_)map_fe_big_=open_cas_fe_big(map_game_big_dir_);
            if(const auto* e=map_fe_big_->find(path)){bytes=map_fe_big_->read(*e);return true;}
        }catch(const std::exception& e){std::cerr<<"MAP_PHOTO fedynamic.big unavailable: "<<e.what()<<'\n';}
        if(!map_dlc_bigs_){
            map_dlc_bigs_.emplace();
            try{for(const auto& big:assets::find_dlc_bigs())try{map_dlc_bigs_->push_back(std::make_shared<const assets::BigArchive>(big));}catch(const std::exception&){}}
            catch(const std::exception&){}
        }
        for(const auto& big:*map_dlc_bigs_)try{if(const auto* e=big->find(path)){bytes=big->read(*e);return true;}}catch(const std::exception&){}
        return false;
    }
    const assets::AptTextureBinding* map_photo(std::string_view name){
        if(map_photo_slots_.empty()||!(name.starts_with("fe\\")||name.starts_with("fe/")))return nullptr;
        const auto key=map_photo_key(name);
        for(auto& s:map_photo_slots_)if(s.name==key){s.used=++cas_thumb_clock_;return &s.binding;}
        std::vector<std::uint8_t> bytes;
        if(!map_photo_bytes(name,bytes)){std::cout<<"MAP_PHOTO not found: data/"<<key<<".rx2\n";return nullptr;}
        std::vector<assets::SkateTexture> decoded;
        try{decoded=assets::decode_rx2_ui_textures(bytes,key);}catch(const std::exception& e){std::cout<<"MAP_PHOTO undecodable "<<key<<": "<<e.what()<<'\n';return nullptr;}
        if(decoded.empty())return nullptr;
        MapPhotoSlot* pick=nullptr;const auto under=map_picture_key(challenge_map_model.map_texture); // (the world's picture stays on show behind a photo)
        for(auto& s:map_photo_slots_)if(s.binding.width==decoded.front().width&&s.binding.height==decoded.front().height&&s.name!=under&&(!pick||s.used<pick->used))pick=&s;
        if(!pick){std::cout<<"MAP_PHOTO no slot of "<<decoded.front().width<<'x'<<decoded.front().height<<" for "<<key<<'\n';return nullptr;}
        pick->name=key;pick->used=++cas_thumb_clock_;
        cas_thumb_uploads_.emplace_back(pick->binding.slot,std::move(decoded.front()));
        std::cout<<"MAP_PHOTO "<<key<<" -> slot "<<pick->binding.slot<<'\n';
        return &pick->binding;
    }
public:
    // ==== challenge map panel ==== reserves the photo slots before the UI textures are uploaded: the images the map's rows name
    // (CIC.GetImage), read once for their sizes, two slots per size (the shown photo and the one being replaced). Run once per host.
    void prepare_map_images(){
        if(map_photos_prepared_||!challenge_map)return;
        map_photos_prepared_=true;
        std::set<std::string> names,pictures; // the rows' photos, the worlds' pictures
        const std::function<void(const std::vector<assets::ChallengeMapModel::Item>&)> walk=[&](const auto& items){
            for(const auto& item:items){
                const auto name=!item.image.empty()?item.image:challenge_map->location_image?challenge_map->location_image(item.mission_id):std::string{};
                if(!name.empty())names.insert(map_photo_key(name));
                walk(item.children);
            }
        };
        for(const auto& listing:challenge_map_model.listings)walk(listing.items);
        walk(challenge_map_model.items);
        for(const auto& picture:challenge_map_model.map_textures)if(picture!="map_portcarverton")pictures.insert(map_picture_key(picture));
        std::map<std::pair<std::uint32_t,std::uint32_t>,int> sizes,picture_sizes;std::size_t found=0;
        for(const bool photo:{true,false})for(const auto& name:photo?names:pictures){
            std::vector<std::uint8_t> bytes;
            if(!map_photo_bytes(name,bytes)){std::cout<<"MAP_PHOTO not found: data/"<<name<<".rx2\n";continue;}
            try{const auto rx2=assets::parse_rx2(bytes,name);if(!rx2.textures.empty()){++(photo?sizes:picture_sizes)[{rx2.textures.front().width,rx2.textures.front().height}];++found;}}
            catch(const std::exception& e){std::cout<<"MAP_PHOTO unreadable "<<name<<": "<<e.what()<<'\n';}
        }
        // ==== career story ==== the reward screens' icons (progression_rewards Icon: "fe\\source\\images\\unlocks\\<name>", read
        // on demand like the photos): every icon the reward records name is read once for its size, two slots per size.
        std::size_t icons=0;
        if(const auto* db=map_database()){
            std::set<std::string> icon_names;
            const auto reward_class=assets::attrib_hash64("progression_rewards");
            for(const auto& c:db->collections())if(c.class_key==reward_class)
                if(const auto r=db->resolve_field(c,"Icon");r&&r->value&&!r->value->array&&r->value->is_text()){
                    const auto name=r->value->text();
                    if(name.starts_with("fe\\")||name.starts_with("fe/"))icon_names.insert(map_photo_key(name));}
            std::map<std::pair<std::uint32_t,std::uint32_t>,int> icon_sizes;
            for(const auto& name:icon_names){
                if(names.contains(name))continue;
                std::vector<std::uint8_t> bytes;
                if(!map_photo_bytes(name,bytes))continue;
                try{const auto rx2=assets::parse_rx2(bytes,name);if(!rx2.textures.empty()){++icon_sizes[{rx2.textures.front().width,rx2.textures.front().height}];++icons;}}
                catch(const std::exception&){}
            }
            for(const auto& [size,count]:icon_sizes)sizes[size]=std::max(sizes[size],std::min(count,2));
            std::cout<<"REWARD_ICONS "<<icons<<" of "<<icon_names.size()<<" reward icons in the retail archives, "<<icon_sizes.size()<<" size(s)\n";
        }
        for(auto& [size,count]:sizes)count=std::min(count,2);
        for(const auto& [size,count]:picture_sizes)sizes[size]+=std::min(count,2);
        for(const auto& [size,count]:sizes)for(int k=0;k<count;++k){
            assets::SkateTexture blank;blank.width=size.first;blank.height=size.second;blank.name="map_photo_"+std::to_string(map_photo_slots_.size());
            blank.rgba.assign(std::size_t(size.first)*size.second*4,0);
            map_photo_slots_.push_back({{static_cast<std::uint32_t>(pause_textures.size()),size.first,size.second},{},0});
            pause_textures.push_back(std::move(blank));
        }
        std::cout<<"MAP_PHOTO "<<found<<" of "<<names.size()+pictures.size()<<" row and world images in the retail archives, "<<map_photo_slots_.size()<<" slots\n";
    }
    // ==== Create-A-Skater ==== a host carried into another scene (a rebuilt skater, the set's reloads): the new scene's UI
    // slots hold their placeholders again while the open screen keeps its slot bindings, so the pooled thumbnails, sponsor
    // logos and colour swatches are put back into the same slots.
    void reupload_cas_images(){
        for(auto& s:map_photo_slots_)s.name.clear(); // ==== challenge map panel ==== reloaded on the next request
        cas_repool(cas_thumb_dir_,cas_thumb_bindings_,cas_thumb_names_);
        cas_repool(cas_logo_dir_,cas_logo_bindings_,cas_logo_names_);
        for(std::size_t k=0;k<cas_swatch_colour_.size();++k){
            if(!cas_swatch_used_[k])continue;
            const auto rgba=cas_swatch_colour_[k];assets::SkateTexture t;t.width=t.height=4;t.rgba.resize(64);
            for(std::size_t i=0;i<16;++i){t.rgba[i*4]=static_cast<std::uint8_t>(rgba>>24);t.rgba[i*4+1]=static_cast<std::uint8_t>(rgba>>16);t.rgba[i*4+2]=static_cast<std::uint8_t>(rgba>>8);t.rgba[i*4+3]=static_cast<std::uint8_t>(rgba);}
            cas_thumb_uploads_.emplace_back(cas_swatch_bindings_[k].slot,std::move(t));
        }
    }
private:
    std::filesystem::path cas_logo_dir_; // GetSponsorLogoFileName "fe\source\images\sponsor_logos\<brand>": one shown at a time
    std::array<assets::AptTextureBinding,2> cas_logo_bindings_{};
    std::array<std::string,2> cas_logo_names_;
    std::array<std::uint64_t,2> cas_logo_used_{};
    assets::ParkEditModel park_edit_;
    bool dropper_was_open_=false;
    ReplayRecorder replay_rec_;
    std::vector<std::pair<std::string,std::string>> retail_logos_; // ==== career story ==== (logo name, asset id text) read from the game
    assets::ReplayModel replay_model_;
    assets::ReplayEditorScreen* replay_screen_=nullptr;
    std::unique_ptr<assets::ReplayHelpScreen> replay_help_;
    std::unique_ptr<assets::ConfirmPopup> replay_popup_;
    DebugViewer* replay_viewer_=nullptr;
    bool replay_exit_=false;
    std::optional<ParkRequest> park_request_;
    std::optional<assets::PartyPlayScreen::Location> party_play_request_;
    std::vector<std::string> party_play_recipes_;
    std::unique_ptr<assets::PartyPlayStartScreen> party_start_; // ==== Party Play ==== ready screen
    std::array<float,2> party_fade_{}; bool party_blur_=false,party_nis_=false; // ==== Party Play ==== set_party_fade; the ready screen holds the dark FE blur
    void party_black(float alpha){ // one full-screen black quad (untextured UI vertices, as LoadingScreen::render_black_transition)
        if(alpha<=0.f)return;
        pause_batches.push_back({static_cast<std::uint32_t>(pause_vertices.size()),6,false});
        for(const auto xy:std::array<std::array<float,2>,6>{{{-1,-1},{1,-1},{1,1},{-1,-1},{1,1},{-1,1}}}){
            render::UiVertex v;v.position[0]=xy[0];v.position[1]=xy[1];v.colour[0]=v.colour[1]=v.colour[2]=0.f;v.colour[3]=alpha;v.texture=0xffffffffu;pause_vertices.push_back(v);}
    }
    std::unique_ptr<assets::ThrowdownResultsScreen> throwdown_results_; // ==== Party Play ==== versus results
    std::unique_ptr<assets::ManualMeterHud> manual_meter_;
    std::unique_ptr<assets::EndChallengeScreen> end_challenge_,end_failed_; // ==== missions ==== won / lost
    std::unique_ptr<assets::EndChallengeScreen> end_table_;                  // ==== career story ==== the standings table (screen 33)
    std::unique_ptr<assets::EndChallengeScreen> end_throwdown_;              // ==== career story ==== the 1-Up result (screen 24)
    std::unique_ptr<assets::EndChallengeScreen> end_photo_;                  // ==== career story ==== the photo picker (screen 89)
    std::unique_ptr<assets::EndChallengeScreen> end_magazine_;               // ==== career story ==== the magazine page (screen 115)
    std::vector<assets::EndMissionOption> photo_slots_;bool photo_won_=true; // the picker's options, for the page after it
    int magazine_state_=-1;bool magazine_wait_=false,magazine_capture_=false;
    std::optional<std::uint32_t> career_photo_slot_;
    std::unique_ptr<assets::EndChallengeScreen> end_teams_;                  // ==== career story ==== the team result (screen 35)
    std::unique_ptr<assets::RewardSummaryScreen> reward_summary_; // ==== career chain ==== unlockoverlay
    std::unique_ptr<assets::MilestoneUnlockScreen> milestone_unlock_; // ==== career story ==== unlock_milestone
    std::unique_ptr<assets::TeammateUnlockScreen> teammate_unlock_;   // ==== career story ==== unlock_teammate
    std::unique_ptr<assets::HudTimerScreen> hud_timer_;
    std::unique_ptr<assets::HudCountdownScreen> hud_countdown_;
    std::unique_ptr<assets::HudSpotFoundScreen> hud_spotfound_; // ==== Party Play ==== challenge/spotfound
    std::map<std::string,std::unique_ptr<assets::NisOverlayScreen>,std::less<>> nis_overlays_; // ==== cutscenes ==== by movie
    int nis_overlay_=0;
    std::unique_ptr<assets::SubtitleScreen> subtitles_;
    std::unique_ptr<assets::HudLeaderboardScreen> hud_leaderboard_;
    std::unique_ptr<assets::HudAbdScreen> hud_abd_;              // ==== Party Play ==== hud2/hudabd
    std::unique_ptr<assets::HudThrowMesScreen> hud_throwmes_;    // ==== Party Play ==== hud2/hudthrowmes
    std::unique_ptr<assets::HudDpoScreen> hud_dpo_;              // ==== Party Play ==== hud2/dpo
    std::unique_ptr<assets::HudMiniMapScreen> hud_minimap_;      // ==== career story ==== hud2/hudminimap
    std::unique_ptr<assets::HudHomScoringScreen> hud_homscoring_; // ==== Party Play ==== hud2/homscoring
    bool trick_display_hidden_=false;                            // ==== Party Play ==== HUD2.Show('main', TrickDisplayHUD, false)
    std::map<std::string,std::string,std::less<>> trick_gestures_; // ==== Party Play ==== trick_gesture's cache
    std::unique_ptr<assets::LeaderboardHudScreen> contest_leaderboard_; // ==== career story ====
    std::unique_ptr<assets::DpoHudScreen> contest_dpo_; // ==== career story ====
    std::unique_ptr<assets::TrickAnalyzerHud> trick_analyzer_;
    assets::TrickAnalyzerInput analyzer_input_; // ==== trick analyzer ==== GameInputManager + 112
    bool trace_analyzer_=false;
    assets::OptionsScreen* options_=nullptr;
    assets::GameSettings settings_;
    bool trace_screens_=false,goofy_=false;
    assets::ExtrasScreen* extras_=nullptr;
    // ==== career story ==== a team's logo (Game.ImageRenderer_LoadTeamLogo 825A5B20) on the result screen and the cutscenes' team cards.
    // Team 0: the player's own (TeamData logo = attrib_hash64 of a challenge_team_logos name; the images are the ones the team screens
    // registered). The other one is named by the challenge (challenge_local_data E10D67CDC096505D), and in all of them it is the brand
    // logo of the team's name: looked up by that here. A challenge that names no teams (a 1-Up) shows one of the eight red or blue ones.
    std::string team_logo(int team,const std::string& shown){
        if(shown.empty()){
            static std::mt19937 draw(std::random_device{}());
            const auto wanted=(team==0?"logo_team_red_":"logo_team_blue_")+std::to_string(draw()%8+1);
            for(const auto& [name,asset]:retail_logos_)if(name==wanted)return "teamlogo:"+asset;
            return {};}
        if(team!=0){
            std::string brand;
            for(std::size_t i=0;i<shown.size();++i){const auto c=static_cast<unsigned char>(shown[i]);
                if(std::isalnum(c))brand.push_back(static_cast<char>(std::tolower(c)));
                else if(c==0xC3&&i+1<shown.size()&&(static_cast<unsigned char>(shown[i+1])==0xA9||static_cast<unsigned char>(shown[i+1])==0x89)){brand.push_back('e');++i;}} // e acute (Cliche)
            return fe_images.contains("teamlogo:brand_"+brand)?"teamlogo:brand_"+brand:std::string{};}
        try{auto& profile=profile_save();
            const auto* leaf=profile.leaf(assets::save_tag::career_group,assets::kSaveTeamDataTag);
            if(!leaf)return {};
            const auto logo=assets::decode_save_team_data(*leaf).logo;
            for(const auto& [name,asset]:retail_logos_)if(assets::attrib_hash64(name)==logo)return fe_images.contains("teamlogo:"+asset)?"teamlogo:"+asset:std::string{};
            skate3::io::ifstream list(retail_logos_.empty()?resolve_demo_asset("private/menu/teamlogos.txt"):std::filesystem::path{});
            for(std::string line;retail_logos_.empty()&&std::getline(list,line);){
                std::istringstream in(line);std::string tag,name,asset;
                if(!(in>>tag>>name>>asset)||tag!="logo"||assets::attrib_hash64(name)!=logo)continue;
                return fe_images.contains("teamlogo:"+asset)?"teamlogo:"+asset:std::string{};}}
        catch(const std::exception&){}
        return {};}
    // An FE image by the name a movie asks for, else by that name in lower case (the archive-read pictures' keys, e.g. skatepark).
    const assets::AptTextureBinding* fe_image(std::string_view name)const{
        if(const auto i=fe_images.find(name);i!=fe_images.end())return &i->second;
        std::string lower(name);for(auto& c:lower)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto i=fe_images.find(lower);return i==fe_images.end()?nullptr:&i->second;
    }
    void configure_screen(assets::RetailScreen& screen){
        screen.has_subtitles=[this]{return settings_.subtitles;};
        screen.textures=[this](std::string_view name)->const assets::AptTextureBinding*{return fe_image(name);};
        screen.keys.codes=crossbar_tables->apt_keys;
        screen.localize=[this](std::string_view id){return crossbar_model->localize(id);};
        screen.data_dir=resolve_demo_asset("private/menu");
        screen.trace_log=trace_screens_;
        screen.regular_stance=!goofy_;
        screen.sound_sink=[this](const std::string& cue){native_sounds_.push_back(cue);}; // Audio.PlaySound -> dispatch_sound next frame
    }
    assets::MissionEntryModel challenge_objectives_model_;
    assets::PhoneListModel phone_list_model_;
    std::unique_ptr<assets::PhoneListScreen> phone_list;
    float teleport_progress=0.f;
    float noise_phase[2]{}; // SetNoiseParameters' two scroll phases (TU3 statics)
    std::uint32_t noise_seed=0x12345678u; // HOST RandomImpl stand-in
    assets::SpawnSkaterModel spawn_model;
    std::unique_ptr<assets::SpawnSkaterScreen> spawn_skater;
    assets::SpawnSkaterModel called_model_;
    std::unique_ptr<assets::SkateWithScreen> skate_with;
    std::unique_ptr<assets::ChoicePopup> skate_with_popup_;  // ==== Call Skater ==== ID_CALL_SKATER_LIMIT_REACHED
    std::vector<std::string> called_;                        // the living world's called skaters (--lw-skate-with)
    std::set<std::string> roster_initial_;                   // the native new-profile character seeds (freeplay-roster.txt)
    std::map<std::string,int> teammate_slots_;               // teammate_0N -> its CAC slot
    std::filesystem::path call_skater_marquee_path_;         // the game's marquee.big (the Free Play roster's), opened by build_call_skater_rows
    std::unique_ptr<assets::BigArchive> call_skater_marquee_; // its recipes enable the pro / IP rows
    bool keep_skate_with_highlight_=false;                   // open_skate_with_over_set keeps the row it was given
    // ==== Call Skater ==== the SkateWith list, read from the game data at run time (research/CALL_SKATER.md):
    // cSpawnableSkaterManager 82558438 builds six groups, eScreenMode_SkateWith's OnEnter 8264D958 clears group 0 (You,
    // ID_FREESKATE_YOU_HEADER) and 5 (presets), and group 2 (community skaters) without Xbox LIVE (8245A2D0); the others list
    // characters_marquee leaves of db.big, headings only for a group with rows (GetSkatersData 825B8FE8):
    //   1 ID_CIC_TEAMMATES (82559EB8): team members 0 .. GetNumActiveMembers - 2 (827CAEE8), member i = teammate_0<i+1> (keys
    //     827CACF8), CAC slot = its 0xF31C8877 byte; label member i's name as typed (82559D10, "#" literal), ordered by the name of
    //     member [slot] (8255A160, case-insensitive). Listed without the mode's predicate (82559EB8 takes none).
    //   3 ID_CIC_PRO_SKATERS (82559970) / 4 ID_CIC_IP_SKATERS (82559560): leaves of pro_skaters / ip passing 8264D4C8: flag
    //     0x1B05CA19 (under pro_skaters also the recipe's character unlock, FNV-1 category 1, or the all-characters unlock), or
    //     flag 0x1EE6C5AC; ordered by the localized label, case-insensitive (82558C90).
    // HOST: a row is enabled when its model can be had (a pro's converted private/npcs model, a teammate's valid CAC record).
    void build_call_skater_rows(assets::SpawnSkaterModel& m){
        const int keep=m.highlight;
        m.rows.clear();teammate_slots_.clear();
        const auto text16=[](std::string_view s){std::u16string out;for(char c:s)out.push_back(static_cast<char16_t>(static_cast<unsigned char>(c)));return out;};
        const auto lower=[](std::u16string s){for(auto& c:s)if(c<128)c=static_cast<char16_t>(std::tolower(static_cast<int>(c)));return s;};
        const auto heading=[&](std::string_view id,std::u16string_view fallback){
            auto text=localize(id);
            if(!text)std::cout<<"CALL_SKATER "<<id<<" is not in the localisation: HOST heading\n";
            m.rows.push_back({"",text.value_or(std::u16string(fallback)),true,false});};
        if(!sound_db){ // no db.big: the Free Play roster's groups without You (the old list)
            for(std::size_t r=2;r<spawn_model.rows.size();++r)m.rows.push_back(spawn_model.rows[r]);
        }else{
            const auto& db=*sound_db;
            const auto flag=[&](const assets::AttribCollection& c,std::uint64_t field){
                const auto f=db.resolve_field(c,field);if(!f||!f->value)return false;
                return std::any_of(f->value->raw.begin(),f->value->raw.end(),[](std::uint8_t b){return b!=0;});};
            const auto text=[&](const assets::AttribCollection& c,std::uint64_t field){const auto f=db.resolve_field(c,field);return f&&f->value?f->value->text():std::string();};
            constexpr std::uint64_t kLabel=0x174B301910A902C9ull,kListed=0xCABC362B1B05CA19ull,kAlways=0x31A41CDD1EE6C5ACull,
                                    kSlot=0x337CF781F31C8877ull,kRegular=0xA43E91B7F8380244ull;
            const auto marquee=assets::attrib_hash64("characters_marquee");
            // 1: the teammates (the profile's TeamData members and CAC records)
            std::optional<assets::SaveTeamData> team;std::optional<assets::CacBackEndData> cac;
            try{auto& profile=profile_save();
                if(const auto* t=profile.leaf(assets::save_tag::career_group,assets::kSaveTeamDataTag))team=assets::decode_save_team_data(*t);
                cac=profile.skaters();}
            catch(const std::exception& e){std::cerr<<"CALL_SKATER the profile's team is unreadable: "<<e.what()<<'\n';}
            if(team){
                int active=0;for(const auto& member:team->members)active+=member.active?1:0; // GetNumActiveMembers 827CAEE8
                std::vector<std::pair<std::u16string,assets::SpawnSkaterModel::Row>> mates;
                for(int i=0;i+1<active;++i){
                    const std::string key="teammate_0"+std::to_string(i+1);
                    const auto* c=db.find_collection(marquee,assets::attrib_hash64(key));
                    if(!c)continue;
                    const auto slot_field=db.resolve_field(*c,kSlot);
                    const int slot=slot_field&&slot_field->value&&!slot_field->value->raw.empty()?slot_field->value->raw[0]:0;
                    assets::SpawnSkaterModel::Row row;row.recipe=key;
                    row.name=text16(assets::SaveTeamData::text(team->members[static_cast<std::size_t>(i)].name)); // 82559D10
                    const auto& rec=cac&&slot>=0&&slot<5?cac->records[static_cast<std::size_t>(slot)]:std::optional<assets::CacRecordData>{};
                    row.enabled=rec&&rec->unparsed.empty()&&assets::cac_record_valid(*rec);
                    row.regular_stance=rec?rec->stance==1:true;
                    teammate_slots_[key]=slot;
                    const auto& order=team->members[static_cast<std::size_t>(slot>=0&&slot<5?slot:0)].name; // 8255A160
                    mates.emplace_back(lower(text16(assets::SaveTeamData::text(order))),std::move(row));
                }
                std::stable_sort(mates.begin(),mates.end(),[](const auto& a,const auto& b){return a.first<b.first;});
                if(!mates.empty()){heading("ID_CIC_TEAMMATES",u"Teammates:");for(auto& [order,row]:mates)m.rows.push_back(std::move(row));}
            }
            // 3 / 4: the pro skaters and the IP skaters
            if(!call_skater_marquee_&&!call_skater_marquee_path_.empty())
                try{call_skater_marquee_=std::make_unique<assets::BigArchive>(call_skater_marquee_path_);}
                catch(const std::exception& e){std::cout<<"CALL_SKATER marquee.big unreadable: "<<e.what()<<'\n';call_skater_marquee_path_.clear();}
            const auto group=[&](std::string_view parent,bool pro,std::string_view header,std::u16string_view fallback){
                const auto* p=db.find_collection("characters_marquee",parent);if(!p)return;
                std::vector<assets::SpawnSkaterModel::Row> rows;
                for(const auto& c:db.collections()){
                    if(c.class_key!=marquee||c.parent!=p->key)continue;
                    const auto recipe=text(c,assets::attrib_hash64("recipe"));if(recipe.empty())continue;
                    bool listed=flag(c,kListed);
                    if(pro&&listed)listed=roster_all_||roster_initial_.count(recipe)||std::find(roster_unlocks_.begin(),roster_unlocks_.end(),recipe)!=roster_unlocks_.end();
                    if(!listed&&!flag(c,kAlways))continue; // 8264D4C8
                    assets::SpawnSkaterModel::Row row;row.recipe=recipe;row.regular_stance=flag(c,kRegular);
                    const auto label=text(c,kLabel);row.name=localize(label).value_or(text16(recipe));
                    // ==== Free Play characters ==== as the Free Play rows: his marquee.big recipe (the deck viewer builds him from it),
                    // else a converted bundle
                    row.enabled=(call_skater_marquee_&&call_skater_marquee_->find("data/content/recipe/marquee/"+recipe+".xml"))
                              ||skate3::io::exists(resolve_demo_asset(std::filesystem::path("private/npcs/pros_f")/(recipe+".s3skater")))
                              ||skate3::io::exists(resolve_demo_asset(std::filesystem::path("private/npcs/pros")/(recipe+".s3skater")));
                    rows.push_back(std::move(row));
                }
                std::stable_sort(rows.begin(),rows.end(),[&](const auto& a,const auto& b){return lower(a.name)<lower(b.name);}); // 82558C90
                if(rows.empty())return;
                heading(header,fallback);
                for(auto& r:rows)m.rows.push_back(std::move(r));
            };
            group("pro_skaters",true,"ID_CIC_PRO_SKATERS",u"Pro Skaters:");
            group("ip",false,"ID_CIC_IP_SKATERS",u"Other Skaters:");
        }
        for(auto& r:m.rows)r.spawned=!r.header&&std::find(called_.begin(),called_.end(),r.recipe)!=called_.end();
        // the first selectable row (OnEnter 8264D958 resets the highlight), or the row the set was opened on
        const auto selectable=[&](int i){return i>=0&&static_cast<std::size_t>(i)<m.rows.size()&&!m.rows[static_cast<std::size_t>(i)].header&&m.rows[static_cast<std::size_t>(i)].enabled;};
        m.highlight=keep_skate_with_highlight_&&selectable(keep)?keep:-1;
        for(int i=0;m.highlight<0&&static_cast<std::size_t>(i)<m.rows.size();++i)if(selectable(i))m.highlight=i;
        if(m.highlight<0)m.highlight=m.rows.size()>1?1:0;
        std::cout<<"CALL_SKATER list:";for(const auto& r:m.rows){std::string a;for(char16_t ch:r.name)a.push_back(ch<128?static_cast<char>(ch):'?');std::cout<<(r.header?" | ":" ")<<a<<(r.header?"":(r.enabled?"":"(off)"))<<(r.spawned?"(called)":"");}
        std::cout<<" ; highlight "<<m.highlight<<'\n';
    }
    std::chrono::steady_clock::time_point loading_clock=std::chrono::steady_clock::now();
    bool loading_outro=false,compact_loading_=false;
    unsigned loading_frames=0;double loading_max_gap=0;
    WORD previous_buttons=0;
    std::shared_ptr<const assets::AttribDatabase> sound_db; // shared_attrib_database (research/PERFORMANCE.md)
    std::unique_ptr<viewer::FrontendSound> frontend_sound;
    bool fe_engine=false;viewer::audio::rwac::FeHudSplices fe_hud; // FE sounds on the audio engine
    float hom_sound_wait=0.f; // ==== Hall of Meat ==== AudioSystem +0x1A0
    std::unique_ptr<viewer::audio::MixMapRuntime> mixmap_audio;
    std::vector<std::string> native_sounds_; // queue_fe_sound: native GlobalFEPlaySound cues, played on the next frame
    // RECOVERED: TU3 names a native FE cue by the 64-bit key of its `fe` record (GlobalFEPlaySound 825DFAF0; Apt
    // Audio.PlaySound hashes the lower-cased record name, Attrib::StringToLowerCaseKey). The constants noted from native
    // callers are one 32-bit half of that key (low for core_b_button / map_legend / core_tab / the cellphone_* marker cues,
    // high for editor_select), so either half is matched; no half repeats across the 237 records (checked 2026-11-10).
    const assets::AttribCollection* fe_sound_by_hash(std::uint32_t h) const {
        if(!sound_db)return nullptr;
        static const auto fe=assets::attrib_hash64("fe");
        for(const auto& c:sound_db->collections())
            if(c.class_key==fe&&(static_cast<std::uint32_t>(c.key)==h||static_cast<std::uint32_t>(c.key>>32)==h))return &c;
        return nullptr;
    }
    float audio_volume=1.f;
    bool mute_audio=false;
    std::size_t logged_events=0, logged_map_events=0, logged_fe_events=0;
    // cInputPad::Update 0x82966F30: one record per pad input, polled once per 60 Hz tick. held = value > 0.5, and a change
    // locks the record for 3 polls; repeat pulses on the press poll, 24 polls later (0.4 s), then every 12 (0.2 s).
    struct FeRepeat{
        bool held=false;int counter=0,debounce=3;
        bool poll(bool now){
            if(debounce<3)++debounce;
            else if(now!=held){held=now;debounce=0;}
            if(!held){counter=0;return false;}
            if(counter==0){counter=24;return true;}
            if(--counter==0){counter=12;return true;}
            return false;
        }
    };
    std::array<FeRepeat,4> dpad_repeat_{},stick_repeat_{};
    std::array<float,2> left_stick_{};
    double fe_tick_=0.0;
    WORD fe_latched_=0;
    // input.cfg: AptUp / Down / Left / Right = LStick?.repeat || DPad?.repeat, each record with its own counter; the FE poll
    // 0x825DFDC8 delivers one key per tick that either pulses.
    std::vector<assets::FeInput> fe_directions(WORD buttons,double dt){
        static constexpr WORD pad[4]{XINPUT_GAMEPAD_DPAD_UP,XINPUT_GAMEPAD_DPAD_DOWN,XINPUT_GAMEPAD_DPAD_LEFT,XINPUT_GAMEPAD_DPAD_RIGHT};
        static constexpr assets::FeInput key[4]{assets::FeInput::up,assets::FeInput::down,assets::FeInput::left,assets::FeInput::right};
        fe_latched_|=static_cast<WORD>(buttons&~previous_buttons); // HOST: a tap shorter than a tick still reaches the next poll
        // HOST: the park editor's place mode moves its cursor with the left stick (main.cpp), so the stick does not also step its screen
        const bool stick=!(object_dropper_open()&&park_edit_.mode!=assets::ParkEditModel::Mode::catalog);
        const float value[4]{left_stick_[1],-left_stick_[1],-left_stick_[0],left_stick_[0]};
        std::vector<assets::FeInput> out;
        for(fe_tick_+=dt;fe_tick_>=1.0/60.0;fe_tick_-=1.0/60.0){
            for(std::size_t d=0;d<4;++d){
                const bool a=dpad_repeat_[d].poll(((buttons|fe_latched_)&pad[d])!=0);
                const bool b=stick_repeat_[d].poll(stick&&value[d]>.5f);
                if(a||b)out.push_back(key[d]);
            }
            fe_latched_=0;
        }
        return out;
    }
};

} // namespace skate3::viewer::host
