// Pause menu (crossbar) tests: APT colour transforms, localizer formatting, the RX2 UI
// texture row pitch, and, when the user's extracted front end and TU3 image are present,
// the whole core_menu open / navigate / close flow driven through the retail movies.
#include "skate3/assets/crossbar_menu.hpp"
#include "skate3/assets/challenge_map.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/end_challenge.hpp"
#include "skate3/assets/hud_central.hpp"
#include "skate3/assets/hud_countdown.hpp"
#include "skate3/assets/hud_dpo.hpp"
#include "skate3/assets/hud_leaderboard_contest.hpp"
#include "skate3/assets/hud_minimap.hpp"
#include "skate3/assets/hud_timer.hpp"
#include "skate3/assets/mission_entry.hpp"
#include "skate3/assets/nis_overlay.hpp"
#include "skate3/assets/subtitles.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/assets/save_indicator.hpp"
#include <array>
#include <functional>
#include <cstdlib>
#include "skate3/assets/rx2_ui_textures.hpp"
#include "skate3/assets/rx2_world.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace skate3::assets;

namespace {
unsigned checks = 0;
void require(bool condition, const char* label) { ++checks; if (!condition) throw std::runtime_error(label); }
bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

std::vector<std::uint8_t> read(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + p.string());
    return {std::istreambuf_iterator<char>(f), {}};
}

void test_fe_blur() {
    FeBlur blur;
    blur.request(true, true);
    blur.update();
    require(blur.enabled && near(blur.radius[0], 0.8f, 1e-6f) && blur.tint[0] == 240, "first FE blur update: +0.8 radius, -15 tint");
    for (int i = 0; i < 20; ++i) blur.update();
    require(blur.radius[0] == 8.f && blur.tint[0] == 90 && blur.tint[1] == 85 && blur.tint[2] == 81, "FE blur rests at 8 / 90,85,81");
    blur.dark = true;
    for (int i = 0; i < 10; ++i) blur.update();
    require(blur.tint[0] == 30 && blur.tint[2] == 30, "dark FE blur floor 30");
    blur.request(false, false);
    for (int i = 0; i < 20; ++i) blur.update();
    require(!blur.enabled && blur.radius[1] == 0.f && blur.tint[1] == 255, "released FE blur returns to rest and disables");
}

void test_colour_and_format() {
    const auto c = AptColourTransform::from_words(0x19ffffffu, 0);
    require(near(c.mul[3], 25.f / 255.f, 1e-6f) && c.mul[0] == 1.f, "ARGB placement scale: alpha in the top byte");
    const auto inner = AptColourTransform::from_words(0x80ffffffu, 0);
    require(near(c.then(inner).mul[3], (25.f / 255.f) * (128.f / 255.f), 1e-6f), "nested colour transforms multiply");
    // TU3 sub_825D4138: bias bytes are unsigned /255 (trickdisplay2 SKETCHY red 00C71313 must not go negative).
    const auto red = AptColourTransform::from_words(0xff000000u, 0x00c71313u);
    require(near(red.add[0], 199.f / 255.f, 1e-6f) && near(red.add[1], 19.f / 255.f, 1e-6f) && red.add[3] == 0.f,
            "ARGB placement bias: unsigned bytes");
    require(format_number(-5220) == u"-5,220" && format_number(1234567) == u"1,234,567" && format_number(7) == u"7",
            "GetLocalizedFormatNumberString grouping");
    const std::u16string args[2] = {u"4", u"7"};
    require(format_custom(u"Board Sales Milestone {0:d}/{1:d}", args) == u"Board Sales Milestone 4/7", "FormatStringCustom");
}

std::shared_ptr<AptMovieContext> movie(const std::filesystem::path& authored, const std::string& key,
                                       std::vector<SkateTexture>& textures, const std::map<std::string, AptFontBinding>& fonts,
                                       const AptLocalization* loc, std::map<std::string, std::shared_ptr<AptMovieContext>>& cache) {
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    auto base = authored / key;
    auto ext = [&](const char* e) { auto p = base; p += e; return p; };
    if (!std::filesystem::exists(ext(".apt"))) return {};
    auto ctx = std::make_shared<AptMovieContext>();
    ctx->asset = std::make_shared<AptAsset>(parse_apt(read(ext(".apt")), read(ext(".const")), ext(".apt").string()));
    ctx->geometry = std::make_shared<AptGeometry>(std::filesystem::exists(ext(".geo")) ? parse_apt_geo(read(ext(".geo"))) : AptGeometry{});
    ctx->fonts = fonts;
    ctx->fallback_font = "Futura Std Medium";
    ctx->localization = loc;
    cache[key] = ctx;
    if (std::filesystem::exists(ext(".rx2"))) {
        const auto bytes = read(ext(".rx2"));
        const auto rx2 = parse_rx2(bytes, ext(".rx2").string());
        auto decoded = decode_rx2_ui_textures(bytes, ext(".rx2").string());
        for (std::size_t i = 0; i < rx2.textures.size(); ++i) {
            const auto& name = rx2.textures[i].name;
            const auto stem = name.substr(name.find_last_of("/\\") + 1);
            ctx->texture_slots[std::stoi(stem.substr(0, stem.find('.')))] = {static_cast<std::uint32_t>(textures.size() + i), rx2.textures[i].width, rx2.textures[i].height};
        }
        textures.insert(textures.end(), decoded.begin(), decoded.end());
    }
    for (const auto& imp : ctx->asset->imports) {
        auto child = movie(authored, imp.file, textures, fonts, loc, cache);
        if (!child) continue;
        for (const auto& e : child->asset->exports)
            if (e.name == imp.name) { ctx->imports[imp.character_id] = {child, e.character_id}; break; }
    }
    return ctx;
}

void test_retail_flow() {
    const std::filesystem::path ui = SKATE3_RETAIL_UI_DIR, image = SKATE3_TU3_IMAGE;
    const auto authored = ui / "authored";
    if (!std::filesystem::exists(authored / "source/screens/main/core_menu.apt") || !std::filesystem::exists(image)) {
        std::cout << "SKIP crossbar retail flow (extracted front end or TU3 image not present)\n";
        return;
    }
    // Untiled UI textures use the fetch-constant pitch: the map icon (88) has pixels in block row 3.
    {
        const auto bytes = read(ui / "core_menu.rx2");
        const auto textures = decode_rx2_ui_textures(bytes, "core_menu.rx2");
        const auto it = std::find_if(textures.begin(), textures.end(), [](const auto& t) { return t.name.ends_with("\\88.Texture"); });
        require(it != textures.end() && it->width == 64, "core_menu icon 88 decoded");
        bool row_three = false;
        for (std::uint32_t x = 0; x < 64; ++x) row_three |= it->rgba[(13u * 64u + x) * 4u + 3u] > 128;
        require(row_three, "icon block row 3 is not the empty padding half");
    }
    const auto tables = CrossbarTables::extract(read(image), 0x82000000u);
    // Optional reproducible audit of every executable-defined mode/row. Keep
    // original labels and addresses in private output, never a checked-in dump.
    std::string requested_audit;
#if defined(_MSC_VER)
    char* audit_env=nullptr;std::size_t audit_size=0;
    if(_dupenv_s(&audit_env,&audit_size,"SKATE3_MENU_AUDIT_OUT")==0&&audit_env)requested_audit=audit_env;
    std::free(audit_env);
#else
    if(const auto* value=std::getenv("SKATE3_MENU_AUDIT_OUT"))requested_audit=value;
#endif
    if(!requested_audit.empty()){
        const auto target=std::filesystem::absolute(requested_audit);bool private_output=false;
        for(const auto& part:target)if(part=="private")private_output=true;
        require(private_output,"native menu audit must remain private");std::filesystem::create_directories(target.parent_path());
        std::ofstream audit(target);require(bool(audit),"native menu audit output writable");
        audit<<"mode\tcategory\trow\titem\tsub_option_kind\tmode_vtable\n";
        for(const auto& mode:tables.modes)for(const auto& tab:mode.tabs)for(std::size_t row=0;row<tab.items.size();++row){
            const auto* item=tables.item(tab.items[row]);require(item!=nullptr,"all mode rows resolve original items");
            audit<<mode.key<<'\t'<<tab.category<<'\t'<<row<<'\t'<<item->name<<'\t'<<item->sub_option_kind<<'\t'<<mode.vtable<<'\n';
        }
    }
    const auto* career = tables.mode("Career");
    require(career && career->tabs.size() == 5, "TU3 Career mode has five tabs");
    require(career->tabs[0].items == std::vector<std::string>{"ChallengeMap", "MyCareerTeam", "SkateProfileOffline", "SkateWith",
                                                             "SkateFeed", "SoloFreeskate", "PartyPlay"},
            "TU3 Career > Main rows");
    const auto* challenge = tables.mode("SINGLE_PLAYER_CHALLENGE");
    require(challenge && challenge->tabs.size() == 4 && challenge->tabs[0].items == std::vector<std::string>{"ChallengeObjectives", "RestartChallenge", "QuitChallenge"} &&
                challenge->tabs[1].items == std::vector<std::string>{"ReplayEditor"} && challenge->tabs[2].items == std::vector<std::string>{"TrickGuide"} &&
                challenge->tabs[3].items == std::vector<std::string>{"GameSettings", "SignIn"},
            "TU3's menu of a running career challenge");

    std::unique_ptr<AptLocalization> loc;
    if (std::filesystem::exists(ui / "english-global.bin"))
        loc = std::make_unique<AptLocalization>(AptLocalization::parse(read(ui / "english-global.bin"), read(ui / "english-histogram.bin")));
    std::map<std::string, AptFontBinding> fonts;
    if (std::filesystem::exists(ui / "futuraheavy.bmpFont"))
        fonts["Futura Std Medium"] = {parse_apt_bitmap_font(read(ui / "futuraheavy.bmpFont")), {0, 512, 512}};
    std::vector<SkateTexture> textures;
    std::map<std::string, std::shared_ptr<AptMovieContext>> cache;
    const auto core = movie(authored, "source/screens/main/core_menu", textures, fonts, loc.get(), cache);
    const auto dimmer = movie(authored, "source/screens/main/dimmer", textures, fonts, loc.get(), cache);
    // The cursor passes greyed rows by; on one that turns grey under it A does nothing and is not heard.
    CrossbarMenuModel park_model(tables, loc.get(), "Career");
    CrossbarScreen park_screen({core, nullptr}, park_model);
    PauseFrontEnd park_fe(park_screen, nullptr);
    park_fe.toggle();
    park_fe.update(2.0);
    const auto on_park = [&] { return park_model.current_item()->name == "EnterSkatePark"; };
    for (int tab = 0; tab < park_model.num_menus() && !on_park(); ++tab) {
        if (tab) park_fe.input(FeInput::right);
        for (int row = 1; row < park_model.num_options(tab) && !on_park(); ++row) park_fe.input(FeInput::down);
    }
    const int section = park_model.current_menu_index(), rows_there = park_model.num_options(section);
    require(on_park() && rows_there > 1, "the career's skate.Park row");
    park_model.facts.skate_park_locked = true;
    (void)park_screen.take_sounds();
    const auto events_before = park_fe.events;
    park_fe.input(FeInput::select);
    require(park_fe.events == events_before && park_screen.take_sounds().empty(), "disabled selection does not dispatch or emit successful select cue");
    for (const auto way : {FeInput::down, FeInput::up})
        for (int i = 0; i < rows_there; ++i) {
            park_fe.input(way);
            require(!on_park(), "the cursor passes a greyed row by");
        }
    park_fe.input(FeInput::right);
    park_fe.input(FeInput::left);
    int free_row = 0;
    while (!park_model.item_enabled(free_row, section)) ++free_row;
    require(park_model.current_menu_index() == section && park_model.current_option_index() == free_row, "a section opens on its first row that can be chosen");
    CrossbarMenuModel model(tables, loc.get(), "Career");
    model.progression.values = {6, 7, 0, 0, -5220};
    CrossbarScreen screen({core, dimmer}, model);
    screen.open();
    screen.update(2.0);
    auto* finished=screen.player()->root().find("mProgressionPanel.mBoardsales.textLabel");
    require(finished&&finished->text()==u"-5,220","Finish banner must use supplied board sales, not authored sample");
    screen.close();screen.update(1.0);
    model.progression.values={-1,0,0,0,0};screen.open();screen.update(2.0);
    auto* welcome=screen.player()->root().find("mProgressionPanel");
    require(welcome&&welcome->current_frame()==0,"Fresh career welcome ran into sample milestone frame");
    screen.update(2.0);
    require(welcome->current_frame()==0,"Welcome must remain on its authored stop frame");
    const auto& ev = screen.events();
    auto has = [&](const std::string& e) { return std::find(ev.begin(), ev.end(), e) != ev.end(); };
    if (!has("Game.OnScreenIntroComplete")) {
        for (const auto& e : ev) std::cout << "  event: " << e << "\n";
        for (const auto& w : screen.warnings()) std::cout << "  warning: " << w << "\n";
    }
    require(has("Game.OnScreenLoaded") && has("Game.OnScreenIntroComplete") &&
            has("ScreenManager.SetScreenState FECrossBarScreenMode_InitialiseMenu"),
            "OpenScreen -> intro -> IntroComplete -> InitialiseMenu");
    require(screen.blur().enabled && screen.blur().radius[0] == 8.f && screen.blur().tint[0] == 90 &&
            screen.blur().tint[1] == 85 && screen.blur().tint[2] == 81, "FE blur ramps to radius 8, tint 90/85/81");
    std::vector<skate3::render::UiVertex> v;
    std::vector<skate3::render::UiBatch> b;
    screen.render(v, b);
    require(!v.empty() && !b.empty(), "open menu emits triangles");
    require(screen.warnings().empty() || std::none_of(screen.warnings().begin(), screen.warnings().end(),
            [](const std::string& w) { return w.find("opcode") != std::string::npos; }), "frame scripts use only supported opcodes");

    if (loc) {
        require(model.option_name(1, 0) == u"Edit Skaters" && model.option_name(6, 0) == u"Party Play", "localized rows, ##literal");
        require(model.mode_title() == u"Career" && model.menu_name(0) == u"Main", "breadcrumb strings");
        require(model.option_helper_description() == u"Access challenges and locations", "selected row help");
    }
    require(screen.take_sounds() == std::vector<std::string>{"FE_SOUND_CROSSBAR_IN", "FE_SOUND_CROSSBAR_OUT", "FE_SOUND_CROSSBAR_IN"}, "the pause menu is heard coming and going");
    screen.navigate_option(1);
    require(model.current_option_index() == 1, "D-pad down selects the next row");
    require(screen.take_sounds() == std::vector<std::string>{"FE_SOUND_CROSSBAR_DOWN"},
            "successful option navigation emits the retail down cue");
    screen.navigate_menu(1);
    require(model.current_menu_index() == 1, "D-pad right selects the next section");
    // TU3 StartHub ReceiveInput 8261B560: fe crossbar_right / crossbar_left (key low halves) on a section change.
    require(screen.take_sounds() == std::vector<std::string>{"FE sound 0x4D8283E0"},
            "right section navigation emits fe crossbar_right");
    screen.navigate_menu(-1);
    require(model.current_menu_index() == 0, "D-pad left selects the previous section");
    require(screen.take_sounds() == std::vector<std::string>{"FE sound 0x5DF24641"},
            "left section navigation emits fe crossbar_left");
    screen.close();
    screen.update(1.0);
    require(!screen.is_open() && has("Game.OnScreenOutroComplete"), "CloseScreen -> outro -> OutroComplete -> DestroyScreen");
    require(!screen.blur().enabled && screen.blur().radius[0] == 0.f && screen.blur().tint[2] == 255, "FE blur runs back out after close");

    // The career's skate.Park row waits for the story.
    CrossbarMenuModel locked(tables, loc.get(), "Career");
    int off = 0, park_rows = 0;
    for (const bool lock : {true, false}) {
        locked.facts.skate_park_locked = lock;
        for (int tab = 0; tab < static_cast<int>(career->tabs.size()); ++tab)
            for (int row = 0; row < locked.num_options(tab); ++row) off += !locked.item_enabled(row, tab);
        if (lock) park_rows = off;
    }
    require(park_rows == 1 && off == 1, "only skate.Park is off, and only while it is locked");

    // The pause menu of a running challenge, and its page of goals.
    CrossbarMenuModel running(tables, loc.get(), "Career");
    const auto rows = [&] {
        std::vector<std::string> names;
        for (int i = 0; i < running.num_options(0); ++i, running.move_option(1)) names.push_back(running.current_item()->name);
        return names;
    };
    running.set_challenge_active(true, false, false);
    require(running.num_menus() == 4 && rows() == std::vector<std::string>{"QuitChallenge"}, "an Own the Spot can only be quit");
    running.set_challenge_active(true);
    require(rows() == std::vector<std::string>{"RestartChallenge", "ChallengeObjectives", "QuitChallenge"}, "a film's rows");
    MissionEntryModel goals;
    goals.title = "The title";
    goals.objectives = {"First", "Second"};
    goals.done = {true, false};
    goals.killed_objectives = {"Third"};
    goals.killed_done = {false};
    goals.killable = true;
    goals.owned_reward = 5000;
    ChallengeObjectivesScreen page(movie(authored, "source/screens/challenge/challenge_objectives", textures, fonts, loc.get(), cache), goals);
    page.keys.codes = tables.apt_keys;
    CrossbarScreen hub({core, nullptr}, running);
    PauseFrontEnd pause(hub, nullptr);
    pause.add_screen("ChallengeObjectives", &page);
    const auto run = [&](double seconds) { for (double t = 0; t < seconds; t += 1. / 60.) pause.update(1. / 60.); };
    pause.toggle();
    run(2.);
    pause.input(FeInput::select);
    require(pause.take_challenge_action() == "RestartChallenge" && pause.in_crossbar(), "Restart Challenge asks first");
    pause.input(FeInput::down);
    pause.input(FeInput::select);
    run(2.);
    const auto clip = [&](const std::string& path) { return page.player()->root().find("mContent.mChallengeInfo.mObjectives." + path); };
    const auto* first = clip("mOwnedObjectives.mObjective0");
    const auto* second = clip("mOwnedObjectives.mObjective1");
    const auto* third = clip("mKilledObjectives.mObjective0");
    require(page.ready() && first && second && third && first->visible() && second->visible() && third->visible() && !clip("mOwnedObjectives.mObjective2")->visible(), "both lists of goals");
    require(clip("mOwnedObjectives.mObjective1.labelText")->text() == u"Second" && clip("mKilledObjectives.mObjective0.labelText")->text() == u"Third" &&
                clip("mOwnedObjectives.mBoardtext.boardText")->text() == u"5,000",
            "their texts and the board sales");
    require(first->current_frame() != second->current_frame() && second->current_frame() == third->current_frame(), "a tick only at the goal that is done");
    for (const auto& m : page.missing()) std::cout << "  the goals' page: native not answered: " << m << '\n';
    require(page.missing().empty(), "the page's natives are answered");
    pause.input(FeInput::select);
    require(page.ready(), "A does nothing there");
    pause.input(FeInput::back);
    run(2.);
    require(pause.in_crossbar() && !page.is_open() && hub.ready(), "B goes back to the pause menu");
}
// Career > Main > Challenge Map: the row pushes FE state 17 over the crossbar, the retail
// challengemap.apt class code (and every control it uses) runs in the ActionScript runtime.
// ==== saves ==== the save icon's place (save_icon_state.hpp / save_indicator.hpp): autosave.apt's own SetSavingVisible picks
// "central" (640,360) for Save_EnableTag("true") and "corner" (1148,630 less Screen_EdgeOffset) otherwise; TU3's 3.0 s rule.
void test_save_icon() {
    const std::filesystem::path ui = SKATE3_RETAIL_UI_DIR;
    const auto authored = ui / "authored";
    if (!std::filesystem::exists(authored / "source/controls/autosave.apt")) {
        std::cout << "SKIP save icon (extracted front end not present)\n";
        return;
    }
    std::vector<SkateTexture> textures;
    std::map<std::string, AptFontBinding> fonts;
    std::map<std::string, std::shared_ptr<AptMovieContext>> cache;
    const auto autosave = movie(authored, "source/controls/autosave", textures, fonts, nullptr, cache);
    require(autosave != nullptr, "autosave control loads");
    const auto wheel = [](SaveIndicator& s) { // the tag's place on the stage: root _x + mcWheel
        const auto* w = s.root().child("mcWheel");
        return w ? std::array<float, 2>{s.root().x() + w->x(), s.root().y() + w->y()} : std::array<float, 2>{-1.f, -1.f};
    };
    const auto at = [](const std::array<float, 2>& p, float x, float y) { return near(p[0], x, 0.5f) && near(p[1], y, 0.5f); };
    const auto backdrop = [](const SaveIndicator& s) {
        std::vector<skate3::render::UiVertex> v;
        std::vector<skate3::render::UiBatch> b;
        s.render(v, b);
        return !b.empty() && b[0].vertex_count == 6 && v[0].texture == 0xffffffffu && v[0].colour[0] == 0.f && near(v[0].colour[3], 0.8f, 1e-6f);
    };
    set_apt_screen({1280, 720});
    save_icon::set_central(false);
    {
        SaveIndicator icon(autosave);
        require(!icon.visible(), "save icon starts hidden");
        icon.show(false);
        icon.update(1.0 / 60.0);
        require(icon.visible() && !icon.central() && at(wheel(icon), 1148.f, 630.f), "corner save icon: bottom right of the stage (1148,630)");
        require(!backdrop(icon), "corner save icon: no dim");
        icon.show(true);
        icon.update(1.0 / 60.0);
        require(icon.central() && at(wheel(icon), 640.f, 360.f), "central save icon: the stage centre (640,360)");
        require(backdrop(icon), "central save icon: RenderBackground (0,0,0,0.8) under it");
        icon.show(false);
        icon.update(1.0 / 60.0);
        require(at(wheel(icon), 1148.f, 630.f), "a corner write after a central one goes back to the corner");
    }
    { // OnUpdateIconVisibility: up until 3.0 s after the first write (a write while up does not restart it) and the write's 2.0 s
        SaveIndicator icon(autosave);
        icon.show(true);
        double t = 0.0;
        const auto run_to = [&](double until) { while (t + 1e-9 < until) { icon.update(0.01); t += 0.01; } };
        run_to(2.95);
        require(icon.visible(), "save icon still up at 2.95 s");
        run_to(3.05);
        require(!icon.visible(), "save icon hidden after 3.0 s");
        icon.show(false);
        t = 0.0;
        run_to(2.5);
        icon.show(false); // a second write 2.5 s in
        run_to(4.45);
        require(icon.visible(), "a second write keeps the icon for its own 2.0 s");
        run_to(4.55);
        require(!icon.visible(), "then it hides");
    }
    { // 4:3: main.apt's Screen_EdgeOffset 136 moves the corner in (UpdatePosition); the centre stays the centre
        set_apt_screen({960, 720});
        SaveIndicator icon(autosave);
        icon.show(false);
        icon.update(1.0 / 60.0);
        require(at(wheel(icon), 1012.f, 630.f), "4:3 corner save icon: 1148 - 136");
        icon.show(true);
        icon.update(1.0 / 60.0);
        require(at(wheel(icon), 640.f, 360.f), "4:3 central save icon: the centre");
    }
    { // wider than 16:9 (port extension): the corner follows the HUD out to the screen edge (21:9 2560x1080: offset -181)
        set_apt_screen({2560, 1080});
        SaveIndicator icon(autosave);
        icon.show(false);
        icon.update(1.0 / 60.0);
        require(at(wheel(icon), 1329.f, 630.f), "21:9 corner save icon: at the HUD's screen edge");
        icon.show(true);
        icon.update(1.0 / 60.0);
        require(at(wheel(icon), 640.f, 360.f), "21:9 central save icon: the centre");
    }
    set_apt_screen({1280, 720});
    { // the flag as it is at the write decides (EnableAutoSaveTag reads +0x1A0 when the write starts)
        const auto before = save_icon::last_request().serial;
        save_icon::set_central(true);
        save_icon::notify_write();
        save_icon::set_central(false);
        const auto r = save_icon::last_request();
        require(r.serial == before + 1 && r.central, "an Edit Skater write is centred even when the flag is cleared later that frame");
        save_icon::notify_write();
        require(!save_icon::last_request().central, "later writes: the corner");
    }
}

// What a cutscene puts on screen (nis_overlay.hpp): every movie opens with what its scene gives it, asks for nothing that is not
// answered, and leaves again.
void test_cutscene_overlays() {
    const auto authored = std::filesystem::path(SKATE3_RETAIL_UI_DIR) / "authored";
    if (!std::filesystem::exists(authored / "source/screens/nis/pros_titling.apt")) {
        std::cout << "SKIP cutscene overlays (extracted front end not present)\n";
        return;
    }
    std::vector<SkateTexture> textures;
    std::map<std::string, AptFontBinding> fonts;
    std::map<std::string, std::shared_ptr<AptMovieContext>> cache;
    const AptTextureBinding picture{999, 64, 64};
    int shown = 0;
    for (int id = 0; id < 49; ++id) {
        const auto overlay = nis_overlay(id);
        if (!overlay) continue;
        ++shown;
        const auto context = movie(authored, "source/screens/" + std::string(overlay->movie), textures, fonts, nullptr, cache);
        require(context != nullptr, "cutscene overlay movie loads");
        NisOverlayScreen screen(context, std::string(overlay->movie));
        std::vector<std::string> pictures;
        screen.textures = [&](std::string_view name) { pictures.emplace_back(name); return &picture; };
        screen.team_logo = [](int team, const std::string& name) { return "logo " + std::to_string(team) + ' ' + name; };
        screen.state = overlay->state;
        screen.teams = {"Ours", "Theirs"};
        const auto run = [&](double seconds) { for (double t = 0; t < seconds; t += 1. / 60.) screen.update(1. / 60.); };
        const auto label = [&](const char* path) { const auto* field = screen.player()->root().find(path); return field ? field->text() : std::u16string(); };
        screen.open();
        std::vector<skate3::render::UiVertex> v;
        std::vector<skate3::render::UiBatch> b;
        for (int i = 0; i < 60; ++i) { // (a billboard's neon lights up and is gone again after 0.4 s)
            screen.update(1. / 60.);
            if (v.empty()) screen.render(v, b);
        }
        for (const auto& m : screen.missing()) std::cout << "  overlay " << id << " native not answered: " << m << '\n';
        require(screen.is_open() && screen.missing().empty() && !v.empty(), ("cutscene overlay " + std::to_string(id) + " is on screen").c_str());
        if (id == 36) require(label("mProSkater.labelText") == u"ID_COMMON_ROB_DYRDEK" && pictures == std::vector<std::string>{"fe\\source\\images\\sponsor_logos\\dc"}, "the pro's name card");
        if (id == 20) require(label("mTeamName.mName.nameText") == u"Ours" && pictures == std::vector<std::string>{"logo 0 Ours"}, "the player's team card");
        if (id == 21) require(label("mTeamName.mName.nameText") == u"Theirs" && pictures == std::vector<std::string>{"logo 1 Theirs"}, "the other team's card");
        screen.close();
        run(1.5);
        require(!screen.is_open(), "a cutscene overlay leaves");
    }
    require(shown == 28 && nis_overlay_spot_found(2) && !nis_overlay(2) && !nis_overlay(kNisOverlayResults) && !nis_overlay(22), "the overlays with a movie of their own");

    // the words at the bottom of the screen: a scene's own list by its clock, a recording's in pages by theirs
    SubtitleScreen box(movie(authored, "source/screens/main/subtitle", textures, fonts, nullptr, cache));
    box.list = [](std::string_view scene) {
        return scene == "intro" ? std::vector<std::uint8_t>{15, 0, 0, 0, 7, 0, 0, 0, 40, 0, 0, 0, 0xBA, 0x20, 0x1A, 0, 0xFF, 0xFF, 0, 0, 0xBA, 0x20, 0x1A, 0} : std::vector<std::uint8_t>{};
    };
    box.words = [](std::uint32_t text) { return text == 7 ? std::string("[Sign] Hello") : std::string("?"); };
    box.open();
    const auto reads = [&](const std::string& wanted) {
        const auto* line = box.player()->root().find("mcTextSubtitle");
        const auto* field = box.player()->root().find("mcTextSubtitle.labelText");
        return box.shown() == wanted && line && field && line->visible() == !box.shown().empty() && (wanted.empty() || field->text() == std::u16string(wanted.begin(), wanted.end()));
    };
    const auto wait = [&](double seconds) { for (double t = 0; t < seconds; t += 1. / 60.) box.update(1. / 60.); };
    require(reads(""), "no subtitle at first");
    box.follow("intro", 1.4);
    require(reads(""), "a scene's words wait for their time");
    box.follow("intro", 1.5);
    wait(30.);
    require(reads("[Sign] Hello"), "a scene's words stay until the next ones, marks and all");
    box.follow("intro", 4.);
    require(reads(""), "the list takes them away");
    box.follow("intro", 5.);
    box.say("a line");
    require(reads("a line"), "a recording speaks in the scene");
    box.follow("", 0.);
    require(reads(""), "nothing stays behind a scene");
    box.say("[1000]One[500]Two");
    require(reads("One"), "the first page");
    wait(1.05);
    require(reads("Two"), "the second page after its second");
    wait(.55);
    require(reads(""), "the last page goes too");
    box.say("ten chars.");
    wait(1.4);
    require(reads("ten chars."), "45 ms a character and a second");
    wait(.1);
    require(reads("") && box.missing().empty(), "then it goes");
}

// skate.Park > New Park: a lot the career has not opened yet shows its lock in place of the picture, and A does not travel to it.
void test_locked_lot() {
    const auto authored = std::filesystem::path(SKATE3_RETAIL_UI_DIR) / "authored";
    if (!std::filesystem::exists(authored / "source/screens/skatepark/parksetup.apt")) {
        std::cout << "SKIP New Park (extracted front end not present)\n";
        return;
    }
    std::vector<SkateTexture> textures;
    std::map<std::string, AptFontBinding> fonts;
    std::map<std::string, std::shared_ptr<AptMovieContext>> cache;
    ParkSetupScreen screen(movie(authored, "source/screens/skatepark/parksetup", textures, fonts, nullptr, cache));
    screen.records = [] {
        return std::vector<std::vector<std::string>>{{"lot", "a", "#A", "DIST_A", "7"}, {"template", "a", "a_full", "#Full", "a", "a.park"}, {"lot", "b", "#B", "DIST_B", "9"}, {"template", "b", "b_full", "#Full", "b", "b.park"}};
    };
    std::vector<std::string> started;
    int refused = 0;
    screen.unlocked = [](const ParkSetupScreen::Lot& lot) { return lot.unlock == 7; };
    screen.start_park = [&](const ParkSetupScreen::Lot& lot, const ParkSetupScreen::Template&) { started.push_back(lot.name); };
    screen.locked_chosen = [&] { ++refused; };
    const auto run = [&] { for (int i = 0; i < 30; ++i) screen.update(1. / 60.); };
    const auto up = [&](const char* clip) { const auto* found = screen.player()->root().find(std::string("mParkSetup.mContent.") + clip); return found && found->visible(); };
    screen.open();
    run();
    require(up("mImage") && !up("mLocked"), "an open lot shows its picture");
    screen.input(FeInput::select);
    screen.input(FeInput::right);
    run();
    require(!up("mImage") && up("mLocked"), "a locked lot shows its lock");
    screen.input(FeInput::select);
    require(started == std::vector<std::string>{"a"} && refused == 1, "A travels to the open lot only");
}

// What the story shows or asks in play: the note after a Skate School lesson, and a question that takes its answer at once.
void test_story_popups() {
    const auto authored = std::filesystem::path(SKATE3_RETAIL_UI_DIR) / "authored";
    if (!std::filesystem::exists(authored / "source/screens/tutorials/skate101.apt")) {
        std::cout << "SKIP story popups (extracted front end not present)\n";
        return;
    }
    std::vector<SkateTexture> textures;
    std::map<std::string, AptFontBinding> fonts;
    std::map<std::string, std::shared_ptr<AptMovieContext>> cache;
    const auto run = [](RetailScreen& screen) { for (int i = 0; i < 60; ++i) screen.update(1. / 60.); };

    Challenge101Screen note(movie(authored, "source/screens/tutorials/skate101", textures, fonts, nullptr, cache));
    int closed = 0;
    note.closed = [&] { ++closed; };
    for (const char* lesson : {"#Riding", "#Ollies"}) {
        note.description_id = lesson;
        note.open();
        run(note);
        const auto* words = note.player()->root().find("mContainer.mContent.bodyText");
        const std::string_view wanted = std::string_view(lesson).substr(1);
        require(words && words->text() == std::u16string(wanted.begin(), wanted.end()), "the note of this lesson");
        require(!note.input(FeInput::back), "B leaves the note up");
        require(note.input(FeInput::select), "A goes on");
        note.close();
        run(note);
        require(!note.is_open(), "the note is gone");
    }
    require(closed == 2 && note.missing().empty(), "each note is answered once");

    ChoicePopup question(movie(authored, "source/screens/popup/sk8popup", textures, fonts, nullptr, cache));
    question.keys.codes = {{"AptUp", 14}, {"AptDown", 15}, {"AptNext", 302}, {"AptPrevious", 303}};
    question.options = {"ID_COMMON_NO", "ID_COMMON_YES"};
    std::vector<int> answers;
    question.chosen = [&](int option) { answers.push_back(option); };
    for (const bool at_once : {true, false}) {
        question.open();
        require(!question.input(FeInput::down), "a move on the first frame");
        if (!at_once) run(question);
        require(question.input(FeInput::select), "A answers");
        require(question.audio_cues.front() == "FE_SOUND_CORE_POPUP" && question.audio_cues.back() == "FE_SOUND_CORE_A_BUTTON", "heard coming up and answered");
        question.audio_cues.clear();
        question.close();
        run(question);
    }
    question.open();
    run(question);
    question.input(FeInput::down);
    question.input(FeInput::up);
    require(question.input(FeInput::select) && answers == std::vector<int>{1, 1, 0}, "Yes from the first frame, still Yes once the picker is up, and back to No");
}

// The boxes and messages a challenge's graph puts up, in the game's own movies.
void test_challenge_hud() {
    const std::filesystem::path ui = SKATE3_RETAIL_UI_DIR;
    const auto authored = ui / "authored";
    if (!std::filesystem::exists(authored / "source/screens/hud2/dpo.apt") || !std::filesystem::exists(ui / "english-global.bin")) {
        std::cout << "SKIP challenge HUD (extracted front end not present)\n";
        return;
    }
    const auto loc = AptLocalization::parse(read(ui / "english-global.bin"), read(ui / "english-histogram.bin"));
    std::vector<SkateTexture> textures;
    std::map<std::string, AptFontBinding> fonts;
    std::map<std::string, std::shared_ptr<AptMovieContext>> cache;
    const auto load = [&](const char* name) { return movie(authored, std::string("source/screens/hud2/") + name, textures, fonts, &loc, cache); };
    const auto label = [](const auto& screen, const std::string& path) { const auto* field = screen.player()->root().find(path); return field ? field->text() : std::u16string(u"?"); };
    const auto up = [](const auto& screen, const std::string& path) { const auto* clip = screen.player()->root().find(path); return clip && clip->visible(); };
    const auto run = [](auto& screen, double seconds) { for (double t = 0; t < seconds; t += 1. / 60.) screen.update(1. / 60.); };
    {
        DpoHudScreen dpo(load("dpo"));
        DpoHudModel model; // Own the Spot: the score to reach over the best one so far
        model.two = true;
        model.boxes[0] = {.title = "ID_COMMON_TARGET", .first = 250.f, .second = 700.f};
        model.boxes[1] = {.title = "ID_DPO_PERSONALBEST", .first = 250.f, .second = 0.f};
        dpo.set(model);
        run(dpo, .5);
        require(label(dpo, "mDPO.mPrimary.mTitle.title_txt") == u"Target" && label(dpo, "mDPO.mPrimary.mParams.numerator") == u"250" &&
                    label(dpo, "mDPO.mPrimary.mParams.denominator") == u"700" && up(dpo, "mDPO.mSecondary") &&
                    label(dpo, "mDPO.mSecondary.mTitle.title_txt") == u"Personal Best",
                "both score boxes");
        model.boxes[0] = {.title = "ID_CHALLENGE_RACE_KILLED_IT_TIME", .format = 2, .first = 12.25f, .second = 52.75f};
        dpo.set(model);
        require(label(dpo, "mDPO.mPrimary.mParams.numerator") == u"12.25" && label(dpo, "mDPO.mPrimary.mParams.denominator") == u"52.75", "a race's times");
        model.boxes[0] = {.title = "ID_FSA_ACCUMULATION_TARGET", .format = 3, .first = 8.14f, .second = 70.f}; // "Can you Cope?": metres of grinds
        for (const int units : {0, 1}) {
            model.units = units;
            dpo.set(model);
            require(label(dpo, "mDPO.mPrimary.mParams.numerator") == (units ? u"24.3 ft" : u"8.1 m") &&
                        label(dpo, "mDPO.mPrimary.mParams.denominator") == (units ? u"210.0 ft" : u"70.0 m"),
                    "a lot game's distance in the player's units");
        }
        require(dpo.missing().empty(), "the score box's natives are answered");
        HudTutorialScreen hint(load("hudtutorial"));
        hint.dpo_height = [&] { return dpo.height(); };
        const auto place = [&] { hint.set("ID_TIPHUD_BOWL_STREET", {}); const float y = hint.player()->root().find("mContainer")->y(); hint.set(std::nullopt, {}); return y; };
        const float above = place();
        dpo.set(std::nullopt);
        require(place() == 360.f && above < 340.f, "a hint comes up above the two score boxes");
    }
    {
        HudObjectiveScreen card(load("hudobjective2"));
        HudObjectiveModel model;
        const auto goals = [&](std::initializer_list<std::pair<const char*, int>> rows) {
            model.objectives.clear(), model.states.clear(), model.checkbox_rows.clear(), model.fractions.clear();
            for (const auto& [text, state] : rows) model.objectives.push_back(text), model.states.push_back(state), model.checkbox_rows.push_back(false), model.fractions.emplace_back();
        };
        const auto drawn = [&] {
            std::vector<skate3::render::UiVertex> vertices;
            std::vector<skate3::render::UiBatch> batches;
            card.render(vertices, batches);
            return vertices.size();
        };
        const auto row = [&](int k) { return up(card, "mHUD.mObjectives.mObjective" + std::to_string(k)); };
        goals({{"#one", 3}, {"#two", 3}, {"#three", 3}, {"#four", 3}});
        card.set_model(model);
        run(card, 1.);
        require(drawn() == 0, "no card before its graph shows it");
        model.visible = true;
        card.set_model(model);
        run(card, 1.);
        const auto all_four = drawn();
        require(all_four > 0 && row(0) && row(3), "the card with its four goals");
        goals({{"#two", 3}, {"#three", 3}});
        model.set_ups = 1;
        card.set_model(model);
        run(card, 1.);
        require(row(1) && !row(2) && drawn() > 0 && drawn() < all_four, "two goals are left on the card");
        model.visible = false;
        card.set_model(model);
        require(drawn() > 0, "the card leaves with its outro");
        run(card, 1.);
        require(drawn() == 0, "the card is gone");
    }
    {
        LeaderboardHudScreen board(load("leaderboardhud"));
        LeaderboardHudModel model;
        model.menu_type = 4; // RankNameTime
        const auto row = [&](int slot, int rank, float number, bool timed) {
            LeaderboardHudModel::Row r;
            r.slot = slot, r.rank = rank, r.number = number, r.timed = timed, r.name = "Racer " + std::to_string(slot);
            model.rows.push_back(r);
        };
        row(0, 2, 1.5f, false), row(1, 1, 0.f, false), row(2, 3, 4.f, false);
        board.set(model);
        run(board, .5);
        const auto time = [&](int k) { return label(board, "mLeaderboardHUD.player_" + std::to_string(k) + ".score_txt"); };
        require(label(board, "mLeaderboardHUD.player_0.name_txt") == u"Racer 1" && time(0) == u"--" && time(1) == u"+01.50" && time(2) == u"+04.00", "a race's gaps");
        model.rows[1].number = 61.25f, model.rows[1].timed = true;
        board.set(model);
        require(time(0) == u"01:01.25" && time(1) == u"+01.50", "a race's finish time");
        model.menu_type = 1; // 1-Up: the arrow at the skater whose turn it is
        model.rows[2].turn = true;
        board.set(model);
        require(!up(board, "mLeaderboardHUD.player_0.mTurn") && !up(board, "mLeaderboardHUD.player_1.mTurn") && up(board, "mLeaderboardHUD.player_2.mTurn"), "whose turn it is");
        model.menu_type = 6; // RankNameFloatscore: a contest round counted by air or grind length
        model.rows[1].number = 8.14f;
        for (const int units : {0, 1}) {
            model.units = units;
            board.set(model);
            require(time(0) == (units ? u"24.3 ft" : u"8.1 m"), "a round's lengths in the player's units");
        }
        require(board.missing().empty(), "the standings' natives are answered");
    }
    {
        HudDistanceScreen meter(load("huddistance")); // the way to the skater to follow
        const auto shows = [&](float metres) { meter.set_model({.visible = true, .meters = metres, .max_meters = 50.f}); return label(meter, "mcTextTimer.mcTimer.labelText"); };
        require(shows(8.14f) == u"24.4 ft", "the leader's distance");
        run(meter, .06);
        require(shows(9.f) == u"24.4 ft", "four updates later it still stands");
        run(meter, .01);
        require(shows(9.f) == u"27.0 ft", "the fifth update counts");
    }
    {
        HudTimerScreen clock(load("hudtimer")); // a contest round, a 1-Up run, the last ten seconds of a follow challenge
        const auto time = [&] { return label(clock, "mcTextTimer.mcTimer.mTimeStrs.labelText"); };
        clock.set_time(10.5f);
        require(time() == u"11" && clock.sounds.empty() && clock.player()->root().visible(), "a clock");
        clock.set_time(9.9f), clock.set_time(9.5f);
        require(time() == u"10" && clock.sounds == std::vector<std::string>{"FE_SOUND_TIMER_END"}, "each of the last ten seconds ticks once");
        clock.set_time(0.f);
        require(time() == u"00", "a clock that is over");
        clock.set_time(std::nullopt);
        require(!clock.player()->root().visible(), "no clock");
        HudCountdownScreen countdown(load("hudcountdown"));
        const auto cues = [&] { return std::exchange(countdown.sounds, {}); };
        require(countdown.follow(4, 180 / 60.f) && cues() == std::vector<std::string>{"FE_SOUND_CHALLENGE_COUNT_3"}, "3");
        require(!countdown.follow(4, 2.5f) && countdown.follow(4, 2.f) && countdown.follow(4, 1.f), "2, 1");
        cues();
        require(countdown.follow(4, std::nullopt) && cues() == std::vector<std::string>{"FE_SOUND_CHALLENGE_COUNT_GO"}, "GO when the timer is over");
        const auto* number = countdown.player()->root().find("mcCountdownText.mcNumber");
        require(number && number->current_frame() == 30, "the picture says GO in English");
        require(!countdown.follow(4, std::nullopt) && !countdown.follow(5, 0.f) && !countdown.follow(5, std::nullopt), "a countdown of no seconds shows nothing");
        require(countdown.follow(6, 1.f) && countdown.missing().empty(), "the next countdown");
    }
    {
        HudCentralScreen central(load("hudcentral"));
        const AptTextureBinding picture{999, 64, 64};
        std::vector<std::string> pictures;
        central.textures = [&](std::string_view name) { pictures.emplace_back(name); return &picture; };
        central.team_logo = [](int team, const std::string& name) { return "logo " + std::to_string(team) + ' ' + name; };
        const auto drawn = [&] {
            std::vector<skate3::render::UiVertex> v;
            std::vector<skate3::render::UiBatch> b;
            central.render(v, b);
            return std::any_of(v.begin(), v.end(), [](const auto& vertex) { return vertex.colour[3] > .01f; });
        };
        const std::string line = ".mcText2.mcTextStringWhite.labelText", plain = "mcMessageText", modified = "mcModifiedMessage", banner = "mCelebratory";
        central.show({"ID_CONTEST_WRONG_TYPE", 0, "kAUDIOHOOK_DEFAULT"}, false);
        central.show_modified({"#Too far", 1}, false);
        run(central, .5);
        require(up(central, plain) && label(central, plain + line) == u"Wrong Trick Type!" && up(central, modified) && label(central, modified + line) == u"Too far" &&
                    central.sounds == std::vector<std::string>{"FE_SOUND_CENTRAL_MESSAGE_DEFAULT"},
                "a plain and a modified message at once, with the plain one's sound");
        central.hide();
        run(central, 1.);
        require(!up(central, plain) && up(central, modified), "the modified message stays 3 s");
        run(central, 3.);
        require(!up(central, modified), "and goes by itself");
        central.show_modified({"#Your turn", 0}, true);
        run(central, 5.);
        require(up(central, modified), "a modified message that is to stay");
        central.clear_modified();
        run(central, 1.);
        require(!up(central, modified), "until it is cleared");
        central.show({"ID_LEADERBOARD_NEW_PERSONAL_BEST", 2, "kAUDIOHOOK_OWNED"}, false);
        run(central, .5);
        require(up(central, banner) && !up(central, plain) && label(central, banner + ".mTextMain.labelText") == u"New Personal Best" && central.sounds.back() == "FE_SOUND_OWNED_DOM_MESSAGE", "green: the celebratory banner");
        central.hide_all();
        run(central, 1.);
        require(!up(central, banner), "a front-end screen clears it");
        for (int kind = 0; kind < 3; ++kind)
            for (int team = 0; team < 2; ++team) {
                const std::string clip = kind == 0 ? "mTeamMessage" : kind == 1 ? "mTeamAssignment" : "mTeamWinning", mine = team == 0 ? ".mRed" : ".mBlue";
                central.sounds.clear();
                central.show_team({"#You are on Ours", team}, kind, "Ours");
                run(central, 1.);
                require(drawn() && up(central, clip + mine) && !up(central, clip + (team == 0 ? ".mBlue" : ".mRed")) && label(central, clip + mine + ".mMessage.labelText") == u"You are on Ours" &&
                            central.sounds.empty() && pictures.back() == "logo " + std::to_string(team) + " Ours",
                        (clip + mine + " is the team's banner").c_str());
                run(central, 4.);
                require(!drawn(), (clip + mine + " goes by itself").c_str());
            }
        central.show_place("ID_LOT_UN_09");
        run(central, 1.);
        require(up(central, "mcDistrict") && label(central, "mcDistrict.mcDistrictTitle.labelText") == u"Peterson Pavilion", "the name of the place the player rode into"); // (letters alone: no font here)
        run(central, 3.);
        require(!up(central, "mcDistrict"), "which goes by itself");
        for (const auto& m : central.missing()) std::cout << "  hudcentral native not answered: " << m << '\n';
        require(central.missing().empty(), "the messages' natives are answered");
    }
    {
        const auto close = [](float a, float b) { return std::abs(a - b) < .002f; };
        const std::array<float, 2> east{1.f, 0.f};
        const auto top = minimap_spot(east, 10.f, 0.f, 1000.f), right = minimap_spot(east, 0.f, 10.f, 1000.f), rim = minimap_spot(east, 0.f, -118.f, 1000.f);
        require(close(top.x, 0.f) && close(top.y, -10.f) && top.alpha == 1.f && close(right.x, 10.f) && close(right.y, 0.f), "the minimap's top is ahead, its right on the right");
        require(close(rim.x, -71.2811f) && close(rim.y, 0.f) && close(rim.alpha, .8f) && minimap_spot(east, 0.f, 118.f, 100.f).alpha == 0.f && minimap_spot(east, 400.f, 0.f, 1000.f).alpha == 0.f,
                "what is past the rim stays there and fades");
        HudMiniMapScreen dial(load("hudminimap"));
        const AptTextureBinding needle{998, 16, 128}, picture{999, 32, 32};
        dial.textures = [&](std::string_view name) { return name == "map_icon:north_pointer" ? &needle : name == "map_icon:mini_spotphoto" ? &picture : nullptr; };
        dial.open();
        dial.icons = {{"mini_spotphoto", 110.f, 50.f}, {"mini_spotphoto", 500.f, 50.f}};
        for (int k = 0; k < 90; ++k) dial.follow({100.f, 0.f, 50.f}, {5.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, false, 1.f / 30.f);
        const auto drawn = [&] { // the middles of the needle and of the icons, in pixels of 1280 x 720; the needle's top first
            std::vector<skate3::render::UiVertex> v;
            std::vector<skate3::render::UiBatch> b;
            dial.render(v, b);
            std::vector<std::array<float, 2>> out;
            for (std::size_t k = 0; k + 6 <= v.size(); ++k) {
                if (v[k].texture != needle.slot && v[k].texture != picture.slot) continue;
                const auto pixel = [&](std::size_t a, std::size_t c) { return std::array<float, 2>{((v[a].position[0] + v[c].position[0]) * .5f + 1.f) * 640.f, ((v[a].position[1] + v[c].position[1]) * .5f + 1.f) * 360.f}; };
                if (v[k].texture == needle.slot) out.push_back(pixel(k, k + 1));
                out.push_back(pixel(k, k + 2));
                k += 5;
            }
            return out;
        };
        require(drawn().empty(), "the minimap is hidden at first");
        dial.show(true);
        run(dial, .5);
        const auto marks = drawn();
        const auto at = [&](std::size_t k, float x, float y) { return k < marks.size() && std::abs(marks[k][0] - x) < .2f && std::abs(marks[k][1] - y) < .2f; };
        require(marks.size() == 3 && at(1, 1128.f, 110.f) && at(0, 1128.f - 62.9f, 110.f) && at(2, 1128.f, 110.f - 6.29f), "riding east: north on the left, the photo spot ahead, nothing of one 400 m off");
        dial.show(false);
        require(drawn().empty() && dial.missing().empty(), "the minimap goes, its natives are answered");
    }
    {
        using Option = EndMissionOption;
        EndChallengeScreen page(movie(authored, "source/screens/hudComponents/endchallengeoptions", textures, fonts, &loc, cache), "EndChallengeOptions"); // a contest's round, then the standings
        const auto table = [](int group, const char* title, const char* best, std::vector<Option> options) {
            EndChallengeTable out;
            out.group = group, out.self_rank = 2, out.title = title, out.options = std::move(options);
            out.columns = {"ID_LEADERBOARD_HEADER_RANK", "ID_LEADERBOARD_NAME_HEADER", "ID_LEADERBOARD_HEADER_POINTS"};
            out.rows = {{1, best, "#900"}, {2, "#Player", "#500"}};
            return out;
        };
        const auto shows = [&](std::u16string_view words) {
            bool found = false;
            const std::function<void(const AptInstance&)> look = [&](const AptInstance& clip) {
                if (!clip.visible()) return;
                found = found || clip.text().find(words) != std::u16string::npos;
                clip.for_each_child(look);
            };
            look(page.player()->root());
            return found;
        };
        const auto offers = [&](Option a, std::u16string_view a_text, Option b, std::u16string_view b_text, std::u16string_view first) {
            run(page, .2);
            return page.option_for(FeInput::select) == a && page.option_for(FeInput::back) == b && !page.option_for(FeInput::option) && shows(a_text) && shows(b_text) && shows(first);
        };
        const auto round_shown = [&] { return offers(Option::Next, u"Next", Option::HighlightReel, u"Highlight Reel", u"Kalis") && !shows(u"Continue"); };
        page.set_tables({table(1, "ID_CHALLENGE_COMMON_ROUND_RESULTS", "#Kalis", {Option::Next, Option::HighlightReel, Option::Unknown, Option::Unknown}),
                         table(0, "ID_CHALLENGE_COMMON_CONTEST_STANDINGS", "#Puig", {Option::Continue, Option::Previous, Option::Unknown, Option::Unknown})});
        page.setup({Option::Next, Option::HighlightReel, Option::Unknown}, true, false);
        page.open();
        run(page, 1.);
        require(round_shown(), "the round's table and its buttons");
        require(!page.input(FeInput::select) && offers(Option::Continue, u"Continue", Option::Previous, u"Previous", u"Puig") && !shows(u"Highlight Reel") && page.take_final_shown(), "Next: the standings and theirs");
        require(!page.input(FeInput::back) && round_shown() && !page.take_choice(), "Previous: the round again");
        require(page.input(FeInput::back) && page.take_choice() == Option::HighlightReel, "Highlight Reel is an answer");
        require(page.missing().empty(), "the results page's natives are answered");

        EndChallengeScreen picker(movie(authored, "source/screens/challenge/photoselect", textures, fonts, &loc, cache), "PhotoSelect");
        const auto layout = [&](int of_page) { // the frame its layout's clip stands on
            picker.set_photo_selection(0, false, of_page);
            picker.open();
            run(picker, 1.);
            const auto* clip = picker.player()->root().find("mClip");
            const int frame = clip ? static_cast<int>(clip->current_frame()) : -1;
            picker.close();
            run(picker, 1.);
            return frame;
        };
        require(layout(-1) == 8 && layout(0) == 18 && layout(4) == 28 && layout(6) == 8, "the photo picker: nothing, a single page's frame, the fold of two pages, nothing for a billboard");

        const auto of_round = table(1, "", "#Kalis", {}), standings = table(0, "", "#Puig", {});
        auto alone = standings;
        alone.rows.pop_back();
        EndChallengeTeams sides;
        const auto team_sound = [&](bool last, int red, int blue) {
            sides.final_results = last, sides.teams[0].place = red, sides.teams[1].place = blue;
            return end_page_sound(false, {of_round}, sides);
        };
        require(end_page_sound(true, {of_round, standings}, {}) == "contest_leaderboard" && end_page_sound(true, {standings}, {}) == "contest_win" &&
                    end_page_sound(false, {standings}, {}) == "contest_lose" && end_page_sound(true, {alone}, {}).empty() && end_page_sound(true, {}, {}).empty(),
                "a round's table, won, lost, alone");
        require(team_sound(false, 1, 2) == "contest_leaderboard" && team_sound(true, 1, 2) == "team_red_wins" && team_sound(true, 2, 1) == "team_blue_wins" &&
                    team_sound(true, 1, 1) == "team_blue_wins",
                "a team's round and its end");

        auto lengths = table(1, "ID_CHALLENGE_COMMON_ROUND_RESULTS", "#Kalis", {Option::Next, Option::HighlightReel, Option::Unknown, Option::Unknown});
        lengths.type = 4; // BestTrickNonElimFloat: grind lengths, air heights
        lengths.rows[0].number = 8.1f;
        for (const int units : {0, 1}) {
            page.close();
            run(page, 1.);
            page.units = units;
            page.set_tables({lengths});
            page.open();
            run(page, 1.);
            require(shows(units ? u"24.3 ft" : u"8.1 m"), "a distance in the player's units");
        }

        EndChallengeScreen small(movie(authored, "source/screens/hudComponents/endchallenge_small", textures, fonts, &loc, cache)); // the same page twice in one session
        const auto result = [&](std::vector<Option> options, bool killed) {
            small.setup(std::move(options), true, killed);
            small.open();
            run(small, 1.);
            std::u16string words;
            const std::function<void(const AptInstance&)> look = [&](const AptInstance& clip) {
                if (clip.visible()) words += clip.text() + u"|", clip.for_each_child(look);
            };
            look(small.player()->root());
            const auto frame = small.player()->root().find("mPanel")->current_frame();
            small.close();
            run(small, 1.);
            return std::pair{words, frame};
        };
        const auto owned = result({Option::ContinueRetry, Option::RetryQuit}, false), killed = result({Option::MoreActivities, Option::ContinueRetry, Option::RetryQuit}, true);
        require(owned.first.find(u"More Activities") == std::u16string::npos && killed.first.find(u"More Activities") != std::u16string::npos && owned.second != killed.second,
                "an end page shows its own challenge's buttons and stamp, not the first one's");
    }
    {
        ManualMeterHud meter(load("manualmeter"));
        meter.open();
        meter.set_enabled(true);
        const auto hold = [&](float balance, int ticks) { while (ticks-- > 0) meter.feed(balance, true, true, 1. / 60.); };
        hold(.5f, 10);
        const bool early = !meter.audio_cues.empty();
        hold(.5f, 10);
        hold(.95f, 1);
        hold(.5f, 5);
        meter.feed(0.f, false, true, 1. / 60.);
        require(!early && meter.audio_cues == std::vector<std::string>{"FE_SOUND_MANUAL_GOOD", "FE_SOUND_MANUAL_BAD"}, "a manual is heard once it is held, and when it is leaned too far");
    }
}

void test_challenge_map_flow() {
    const std::filesystem::path ui = SKATE3_RETAIL_UI_DIR, image = SKATE3_TU3_IMAGE;
    const auto authored = ui / "authored";
    if (!std::filesystem::exists(authored / "source/screens/map/challengemap.apt") || !std::filesystem::exists(image)) {
        std::cout << "SKIP challenge map flow (challengemap movie or TU3 image not present)\n";
        return;
    }
    if (const auto map_rx2 = authored / "source/images/map/map1024.rx2"; std::filesystem::exists(map_rx2)) {
        const auto decoded = decode_rx2_ui_textures(read(map_rx2), "map1024.rx2");
        require(decoded.size() == 1 && decoded[0].width == 1024 && decoded[0].height == 1024, "map1024 is one 1024x1024 DXT5 image");
        std::map<std::uint32_t, unsigned> colours;
        for (std::size_t i = 0; i < decoded[0].rgba.size(); i += 4 * 97)
            ++colours[(std::uint32_t{decoded[0].rgba[i]} << 16) | (std::uint32_t{decoded[0].rgba[i + 1]} << 8) | decoded[0].rgba[i + 2]];
        std::cout << "  map1024 distinct sampled colours: " << colours.size() << "\n";
        std::ofstream ppm(ui / "map1024-decoded.ppm", std::ios::binary);
        ppm << "P6 1024 1024 255\n";
        for (std::size_t i = 0; i < decoded[0].rgba.size(); i += 4) ppm.write(reinterpret_cast<const char*>(&decoded[0].rgba[i]), 3);
    }
    if (std::filesystem::exists(ui / "buttons.rx2")) {
        const auto bytes = read(ui / "buttons.rx2");
        const auto meta = parse_rx2(bytes, "buttons.rx2");
        const auto decoded = decode_rx2_ui_textures(bytes, "buttons.rx2");
        for (std::size_t t = 0; t < decoded.size(); ++t) {
            if (!decoded[t].name.ends_with("button_A.Texture")) continue;
            const auto& d = decoded[t];
            std::uint32_t x0 = d.width, y0 = d.height, x1 = 0, y1 = 0;
            for (std::uint32_t y = 0; y < d.height; ++y)
                for (std::uint32_t x = 0; x < d.width; ++x)
                    if (d.rgba[(std::size_t(y) * d.width + x) * 4 + 3] > 16) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); }
            std::cout << "  button_A " << d.width << "x" << d.height << " opaque " << x0 << "," << y0 << ".." << x1 << "," << y1 << " fetch0 " << std::hex << meta.textures[t].fetch[0] << std::dec << "\n";
        }
    }
    const auto tables = CrossbarTables::extract(read(image), 0x82000000u);
    require(tables.apt_keys.size() == 56 && tables.apt_keys.at("AptUp") == 0xe && tables.apt_keys.at("AptStart") == 0x12d, "Apt key table");
    std::unique_ptr<AptLocalization> loc;
    if (std::filesystem::exists(ui / "english-global.bin"))
        loc = std::make_unique<AptLocalization>(AptLocalization::parse(read(ui / "english-global.bin"), read(ui / "english-histogram.bin")));
    std::map<std::string, AptFontBinding> fonts;
    if (std::filesystem::exists(ui / "futuraheavy.bmpFont"))
        fonts["Futura Std Medium"] = {parse_apt_bitmap_font(read(ui / "futuraheavy.bmpFont")), {0, 512, 512}};
    std::vector<SkateTexture> textures;
    std::map<std::string, std::shared_ptr<AptMovieContext>> cache;
    const auto core = movie(authored, "source/screens/main/core_menu", textures, fonts, loc.get(), cache);
    const auto map_movie = movie(authored, "source/screens/map/challengemap", textures, fonts, loc.get(), cache);
    CrossbarMenuModel model(tables, loc.get(), "Career");
    CrossbarScreen crossbar({core, nullptr}, model);
    ChallengeMapModel map_model;
    const AptTextureBinding map_texture{999, 1024, 1024};
    std::vector<std::string> requested;
    ChallengeMapScreen map(map_movie, map_model, &tables, [&](std::string_view path) -> const AptTextureBinding* {
        requested.emplace_back(path);
        return path == "fe\\source\\images\\map\\map1024" ? &map_texture : nullptr;
    });
    PauseFrontEnd fe(crossbar, &map);
    auto run = [&](double seconds) { for (double t = 0; t < seconds; t += 1.0 / 60.0) fe.update(1.0 / 60.0); };
    fe.toggle();
    run(2.0);
    require(crossbar.ready() && crossbar.selected_item() && crossbar.selected_item()->name == "ChallengeMap", "crossbar opens on Challenge Map");
    fe.input(FeInput::select);
    require(fe.in_challenge_map() && crossbar.closing() && map.is_open(), "select pushes the challenge map state and closes the crossbar");
    run(2.0);
    const auto& ev = map.events();
    auto has = [&](const std::string& e) { return std::find(ev.begin(), ev.end(), e) != ev.end(); };
    const auto warnings = map.warnings();
    for (const auto& w : warnings) std::cout << "  challengemap warning: " << w << "\n";
    for (const auto& e : ev) if (e.find("unhandled") != std::string::npos || e.find("not recovered") != std::string::npos) std::cout << "  challengemap event: " << e << "\n";
    if (auto* p = map.player(); p && !has("Game.OnScreenIntroComplete")) std::cout << "  root frame " << p->root().current_frame() << " playing " << p->root().playing() << " of " << p->root().frame_count() << "\n";
    require(has("Game.OnScreenLoaded") && has("Game.OnScreenIntroComplete"), "challengemap: OnLoaded -> intro -> IntroComplete");
    require(has("ScreenManager.SetScreenState 33") && std::find(requested.begin(), requested.end(), "fe\\source\\images\\map\\map1024") != requested.end(),
            "LoadDefaultMapTexture loads fe\\source\\images\\map\\map1024 through image_renderer");
    require(warnings.empty(), "challengemap class code runs without interpreter warnings");
    require(!crossbar.is_open(), "crossbar outro finished");
    require(crossbar.blur().enabled && crossbar.blur().radius[0] == 8.f, "pause blur stays up under the challenge map");
    std::vector<skate3::render::UiVertex> v;
    std::vector<skate3::render::UiBatch> b;
    fe.render(v, b);
    require(!v.empty(), "challenge map emits triangles");
    if (!std::any_of(v.begin(), v.end(), [](const auto& x) { return x.texture == 999u; })) {
        std::function<void(const AptInstance&, int)> dump = [&](const AptInstance& i, int depth) {
            std::string type;
            if (i.script) if (auto t = i.script->props.find("_type"); t != i.script->props.end()) type = t->second.to_string();
            std::cout << std::string(depth * 2, ' ') << "[" << i.depth() << "] '" << i.name() << "' char " << i.character_id() << " vis " << i.visible()
                      << " a " << i.alpha() << " type " << type << "\n";
            i.for_each_child([&](const AptInstance& c) { dump(c, depth + 1); });
        };
        if (auto* d = map.player()->root().find("mDefaultMapImage")) dump(*d, 1);
    }
    require(std::any_of(v.begin(), v.end(), [](const auto& x) { return x.texture == 999u; }), "default map image is drawn");
    auto* player = map.player();
    require(player && player->root().find("mcStuffPanel") && player->root().find("mcStuffPanel")->visible(), "ShowStuffMenu shows the stuff panel");
    fe.input(FeInput::legend);
    run(1.0);
    require(has("ScreenManager.SetScreenState 120"), "Y shows the legend");
    for (const auto& w : map.warnings()) std::cout << "  legend warning: " << w << "\n";
    fe.input(FeInput::back);
    require(has("ScreenManager.SetScreenState 130") && fe.in_challenge_map(), "B hides the legend first");
    fe.input(FeInput::back);
    require(!fe.in_challenge_map() && map.closing(), "B with no listing pops back to the crossbar");
    run(2.0);
    require(!map.is_open() && has("Game.OnScreenOutroComplete") && crossbar.ready(), "challenge map outro, crossbar reopens");
    require(model.current_option_index() == 0, "crossbar keeps its selection");
    // HOST: Start inside a row's list (a teleport from it closes the map the same way) leaves the model on its top list at that row:
    // the career map is not filled again on the next open (user 2026-12-16: back in a district's list with no way up)
    ChallengeMapModel::Item district;district.text=u"District";district.children.resize(2);
    map_model.items={district};map_model.selected=0;
    fe.input(FeInput::select);run(2.0);
    require(fe.in_challenge_map()&&map.ready(),"the challenge map again from the crossbar");
    fe.input(FeInput::select);
    require(map_model.sub_listing&&map_model.items.size()==2,"A on a row with children pushes its list");
    fe.toggle();
    require(!map_model.sub_listing&&map_model.items.size()==1&&map_model.items[0].text==u"District"&&map_model.selected==0&&map_model.stuff_title.empty(),
            "Start inside a list leaves the model on its top list");
}
} // namespace

unsigned run_crossbar_tests() {
    {
        const auto text = format_apt_button_text(u"Press <B:Start> / <B:~A> to continue");
        require(text.text == u"Press \ue000 / \ue001 to continue", "native inline button tokens");
        require(text.images.at(u'\ue000') == "button_Start.Texture", "original Start image name");
        require(text.images.at(u'\ue001') == "button_A.Texture", "native optional tilde prefix");
        require(format_apt_button_text(u"<B:Start").text == u"<B:Start", "truncated tag remains readable");
        require(format_apt_button_text(u"unchanged | text").images.empty(), "ordinary bars are not icons");
        std::u16string many;for(int i=0;i<17;++i)many+=u"<B:A>";
        require(format_apt_button_text(many).images.size()==16,"native sixteen-inline-icon capacity");
    }
    test_colour_and_format();
    test_fe_blur();
    test_retail_flow();
    test_save_icon();
    test_challenge_map_flow();
    test_cutscene_overlays();
    test_locked_lot();
    test_story_popups();
    test_challenge_hud();
    return checks;
}
