// ==== challenge map panel ==== the Challenge Map details panel of a location row and TU3's FE text layout (research/CHALLENGE_MAP_PANEL.md):
// CIC.GetImage names the fe_locations record's photo (read from the retail db.big), image_renderer loads it from the retail
// big/fedynamic.big at run time, the description shows every laid-out line under the photo, and maxscroll is the line count.
#include "../../viewer/examples/pause_menu_host.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace skate3;
namespace {
void check(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
std::string narrow(const std::u16string& s) { std::string o; for (auto c : s) o.push_back(c < 0x80 ? static_cast<char>(c) : '?'); return o; }
bool ends_with(const std::u16string& s, std::u16string_view tail) { return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0; }
} // namespace

int main() { try {
    viewer::host::PauseMenuOptions options; options.mission_entries = true;
    const auto db_big = assets::find_cas_game_file("big/db.big");
    check(!db_big.empty(), "retail big/db.big not found");
    options.game_big_dir = db_big.parent_path();
    auto host = viewer::host::PauseMenuHost::load(options);
    check(bool(host), "original front-end resources missing");

    // The teams' logos (the career's team result): the game's own pictures, 2 : 1 and cut out; Edit Skater's thumbnails have them on a dark tile.
    for (const std::string team : {"baker", "blackbox", "cliche", "deluxe", "girl", "hesh", "planb"}) {
        const auto* logo = host->fe_image_pixels("teamlogo:brand_" + team);
        check(logo && logo->width == 2 * logo->height, "no 2 : 1 logo for team " + team);
        std::size_t clear = 0;
        for (std::size_t i = 3; i < logo->rgba.size(); i += 4) clear += logo->rgba[i] == 0;
        check(clear * 12 > logo->rgba.size(), "team " + team + "'s logo is not cut out"); // over a third of it is see-through
    }
    auto* map = host->mission_map_screen(); check(map != nullptr, "challenge map screen missing");
    check(bool(map->location_image), "host gave the map no location image resolver");

    // RECOVERED 82648108: fe_locations image field 786A2D24F475342B, inherited from `default`.
    check(map->location_image("fe:dist_university_campusentrance") == "fe\\source\\images\\locations\\campus_entrance", "Campus Entrance image name");
    check(map->location_image("fe:dist_industrial_tankership") == "fe\\source\\images\\locations\\tanker", "Tanker Ship image name");
    check(map->location_image("fe:dist_downtown_cubetower") == "fe\\source\\images\\locations\\kube", "Kube Tower image name");
    check(map->location_image("park:dist_megapark_full").empty() && map->location_image("film_univ_05").empty(), "only fe_locations rows have an image");

    // Locations > University District > Campus Entrance / Tanker Ship (the description ids as the catalog localizes them).
    auto& model = host->mission_map_model();
    assets::ChallengeMapModel::Item district; district.text = u"ID_MAP_FILTER_LOCATION_UNIVERSITY"; district.helper = u"ID_MAP_HELPER_LOCATION_UNIVERSITY";
    const std::pair<const char*, const char16_t*> rows[] = {{"fe:dist_university_campusentrance", u"ID_MAP_LOCATION_DESC_UNIV_CAMPUSENTRANCE"},
                                                            {"fe:dist_industrial_tankership", u"ID_MAP_LOCATION_DESC_INDUSTRIAL_TANKER"},
                                                            {"fe:dist_downtown_cubetower", u"ID_MAP_LOCATION_DESC_DT_KUBETOWER"}};
    for (const auto& [id, description] : rows) {
        assets::ChallengeMapModel::Item row; row.mission_id = id; row.text = u"Location"; row.description = description; row.map_icon = "teleport";
        district.children.push_back(row);
    }
    model.super_categories = {u"ID_MAP_FILTER_LOCATION"}; model.listings.assign(1, {}); model.listings[0].items = {district};
    model.items = model.listings[0].items; model.selected = 0;
    host->prepare_map_images();
    map->open();
    const auto tick = [&] { for (int i = 0; i < 90; ++i) map->update(1. / 60.); };
    tick(); check(map->ready(), "map intro incomplete");

    // The district row keeps its helper (map_filter); its text wraps like the user's retail Locations capture (2026-10-28):
    // "...Institution of / Higher learning! Plazas, rails, / backyard pools, and Megapark / gnarliness."
    auto* helper = map->player()->root().find("mcStuffPanel.mFrame.mInfo.descriptionText");
    check(helper && helper->visible(), "district helper hidden");
    const auto helper_lines = helper->text_lines();
    for (const auto& l : helper_lines) std::cout << "HELPER | " << narrow(l) << '\n';
    check(helper_lines.size() == 4 && ends_with(helper_lines[0], u" of") && ends_with(helper_lines[1], u" rails,") &&
          ends_with(helper_lines[2], u" Megapark") && helper_lines[3] == u"gnarliness.", "district helper breaks differ from the retail capture");
    check(helper->text_max_scroll() == 4, "maxscroll is not the line count (82CA14D0 +112 -> mnMaxScroll)");

    const auto helper_state = [&](std::size_t from) { // the last helper-box state sent: 55 shows it, 52 (HideInfoComponent) hides it
        std::string last;
        for (std::size_t e = from; e < map->events().size(); ++e)
            if (map->events()[e] == "ScreenManager.SetScreenState 55" || map->events()[e] == "ScreenManager.SetScreenState 52") last = map->events()[e];
        return last;
    };
    auto from = map->events().size();
    map->input(assets::FeInput::select); tick(); check(model.sub_listing && model.items.size() == 3, "district did not open");
    // A location row has no helper (HasHelper 826485A0: map_filter / map_listing only), so the box is hidden.
    check(helper_state(from).ends_with(" 52"), "location row shows a helper box");
    from = map->events().size(); map->input(assets::FeInput::down); tick(); map->input(assets::FeInput::up); tick();
    check(helper_state(from).ends_with(" 52"), "moving between location rows shows a helper box");

    for (std::size_t r = 0; r < 3; ++r) {
        if (r) { map->input(assets::FeInput::back); tick(); map->input(assets::FeInput::down); tick(); }
        check(model.selected == static_cast<int>(r), "row " + std::to_string(r) + " not highlighted");
        const auto events_before = map->events().size();
        map->input(assets::FeInput::select); tick(); check(map->showing_details(), "location details did not open");
        auto* info = map->player()->root().find("mcChallengeInfo");
        auto* image = info ? info->find("mRenderImage0") : nullptr;
        auto* description = info ? info->find("mDescription") : nullptr;
        auto* text = description ? description->child("labelText") : nullptr;
        check(image && image->visible(), "location photo clip hidden (CIC.IsImageEnabled)");
        check(text && description->visible(), "location description hidden");
        const auto name = map->location_image(rows[r].first);
        bool loaded = false, missing = false;
        for (std::size_t e = events_before; e < map->events().size(); ++e) {
            const auto& ev = map->events()[e];
            if (ev.starts_with("Game.ImageRenderer_Load ") && ev.ends_with(" " + name)) loaded = true;
            if (ev == "image not available: " + name) missing = true;
        }
        check(loaded && !missing, "photo " + name + " not read from the retail archives");
        // challenge_info UpdatePositions (0x5E8F..0x5F68): the description sits 10 below the photo, the next section
        // 26 * maxscroll + 10 below the description.
        check(std::fabs(description->y() - (image->y() + image->height() + 10.f)) < .01f, "description not placed under the photo");
        const auto lines = text->text_lines();
        std::cout << "LOCATION " << rows[r].first << " photo " << name << " " << image->width() << "x" << image->height() << " lines " << lines.size() << '\n';
        for (const auto& l : lines) std::cout << "  | " << narrow(l) << '\n';
        check(lines.size() > 1 && text->text_max_scroll() == lines.size(), "description maxscroll is not its line count");
        // Every line is drawn (82CA2118 has no height clip): the description's glyph quads cover all of its lines, not only the
        // first one the one-line-high field box holds.
        std::vector<render::UiVertex> with_text, without_text; std::vector<render::UiBatch> batches;
        map->render(with_text, batches);
        const auto saved = text->text(); text->set_text("#"); batches.clear(); map->render(without_text, batches); text->set_text(saved);
        std::size_t glyphs = 0; for (const auto& l : lines) for (auto c : l) glyphs += c != u' ';
        const auto quads = (with_text.size() - without_text.size()) / 6;
        check(with_text.size() > without_text.size() && quads >= glyphs, "description draws " + std::to_string(quads) + " glyph quads for " + std::to_string(glyphs) + " glyphs");
    }
    std::cout << "PASS: location photos from fedynamic.big; description under the photo with every line; maxscroll = lines; helper only on category rows\n";
    return 0;
} catch (const std::exception& e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; } }
