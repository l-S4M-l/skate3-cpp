// SPDX-License-Identifier: GPL-3.0-only
// ==== Party Play ==== the deck viewer's side of TU3's Party Play rounds (research/PARTY_PLAY.md).
//
// TU3 runs a Party Play event as an ordinary challenge in game mode GM_PartyPlay: the challenge's own Lua stategraph (skate, 1up,
// spot_battle, hall_of_meat) drives the turns through natives (missions/challenge_natives). This host is the game those natives
// talk to: the players (PlayersBackEnd: "Player N" and the pro each picked), the skater on show (PartyPlayUI follows
// ChallengeManager.SetPlayer), teleports to the challenge's locators (cChallengeTeleportManager), the trigger volumes
// (cTriggerVolumeManager) and the gameplay messages the graphs wait for (aircompleted, sequencecomplete, wipeout ...), built from
// the port's ScoreModule events.
//
// HOST (labelled, not TU3): TU3 keeps one skater per player in the world; the port shows one skater and swaps it to the active
// player's pro in place (DebugViewer::replace_character, as Free Play's picker), remembering where each waiting player stands.
// Trigger volumes are tested at the deck position (TU3 uses the skater's collision). Fades, presentations (fly-throughs) and
// highlight reels are not drawn: they complete after their authored time / at once.
#pragma once
#if defined(SKATE3_HAS_MISSIONS)
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/fe_format.hpp"
#include "skate3/assets/park_world_data.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/assets/trick_guide.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "indicator_spline.hpp"
#include <cstring>
#include "skate3/io/long_path.hpp"
#include "skate3/missions/challenge_data.hpp"
#include "skate3/missions/challenge_natives.hpp"
#include "skate3/scoring.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <span>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace party_play {
namespace sm = skate3::missions;
namespace sa = skate3::assets;
using V = sm::ChallengeValue;
using Matrix = std::array<float, 16>; // rows: x axis, y axis, z axis, translation (location_teleport's layout)

// The setup screen's location lists, read from the game data at run time (db.big + DLC challenges, global_locators).
// RECOVERED: ChallengeAIManager's lists (0x82518E50): event 0 Spot Battle = challenge type 53, 1 S.K.A.T.E. = 4, 2 Hall of Meat =
// 33, 3 1-Up = 32 (0x82565B28); 0x82565CF8 skips ots_ind_01_ol (key BCD6C7518FC76F57), C9AC65847AD93360 and 1up_bbpk_01
// (EB6B03C256ACDD4B, the Black Box 1-Up, added only once the Black Box is unlocked). INFERRED: placed challenges (a World whose
// `world` row has a WorldStream; the templates have none) in collection order; the start is the challenge's Location locator in
// content/global_locators/**/<stream>/*.rx2 (0x00EB0009 records, the DLC packs' too), as world_district.cpp resolves a district
// start. A location whose locator is not found is left out (its world ships in no archive).
inline std::array<std::vector<sa::PartyPlayScreen::Location>, 4> locations(const std::filesystem::path& big_dir) {
    std::array<std::vector<sa::PartyPlayScreen::Location>, 4> out;
    try {
        const auto lower = [](std::string s) { for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); return s; };
        std::vector<std::filesystem::path> packs;
        try { packs = sa::find_dlc_bigs(); } catch (const std::exception&) {}
        const sm::ChallengeDatabase db(big_dir / "db.big", packs);
        // every global locator by "<stream dir>/<name>" (lower case)
        std::map<std::string, std::array<float, 3>> located;
        const auto add = [&](const std::string& stream_dir, std::span<const std::uint8_t> bytes) {
            try {
                for (const auto& l : sa::parse_arena_locations(bytes))
                    located.emplace(lower(stream_dir) + "/" + lower(l.name), std::array<float, 3>{l.rows[3][0], l.rows[3][1], l.rows[3][2]});
            } catch (const std::exception&) {}
        };
        std::error_code ec;
        const auto root = big_dir.parent_path() / "content" / "global_locators";
        for (auto it = skate3::io::recursive_directory_iterator(root, ec); !ec && it != skate3::io::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file() || lower(it->path().extension().string()) != ".rx2") continue;
            skate3::io::ifstream in(it->path(), std::ios::binary);
            const std::vector<std::uint8_t> bytes = skate3::io::read_rest(in);
            add(it->path().parent_path().filename().string(), bytes);
        }
        for (const auto& pack_path : packs) {
            try {
                const sa::BigArchive pack(pack_path);
                for (const auto& e : pack.entries()) {
                    std::string path = lower(e.path);
                    std::replace(path.begin(), path.end(), '\\', '/');
                    const auto slash = path.rfind('/');
                    if (path.find("global_locators/") == std::string::npos || !path.ends_with(".rx2") || slash == std::string::npos) continue;
                    const auto dir = path.rfind('/', slash - 1);
                    add(path.substr(dir + 1, slash - dir - 1), pack.read(e));
                }
            } catch (const std::exception&) {}
        }
        const auto& attrib = db.attrib();
        const std::uint64_t world_class = sa::attrib_hash64("world"), stream_field = sa::attrib_hash64("WorldStream");
        constexpr std::array<int, 4> types{53, 4, 33, 32};
        std::size_t missing = 0;
        // The order (research/PARTY_PLAY.md section 7): the base game's challenges by ascending key, as the retail capture shows
        // (Wrong Hole 026C54A9930EC93B, Park This, Splitter, Kube Bowl, Sherwin Pool, Drainage Ditch, The Carvatron, Grinds of
        // Destiny, Drydocks Duel, The Wall, Twin Pools, The Ninth Dimension, Rock Blocks) with no DLC spot between them; then each
        // DLC pack's, by key. RECOVERED: 0x82565CF8 appends one challenge collection to its event's list and 0x82565E10 erases one
        // (a pack's add / remove). INFERRED: the base walk is in key order and the packs append in load order.
        auto challenges = db.challenges();
        const bool trace = [] { char* e = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&e, &n, "SKATE3_PARTY_TRACE") == 0 && e; std::free(e); return on; }();
        std::stable_sort(challenges.begin(), challenges.end(), [](const auto& a, const auto& b) { return a.source != b.source ? a.source < b.source : a.key < b.key; });
        for (const auto& c : challenges) {
            if (c.key == 0xBCD6C7518FC76F57ull || c.key == 0xC9AC65847AD93360ull || c.key == 0xEB6B03C256ACDD4Bull) continue;
            const auto event = std::find(types.begin(), types.end(), c.type);
            if (event == types.end()) continue;
            std::string stream;
            if (const auto* w = attrib.find_collection(world_class, c.world_key))
                if (const auto f = attrib.resolve_field(*w, stream_field); f && f->value && f->value->is_text()) stream = f->value->text();
            if (stream.empty()) continue; // a template
            std::string start;
            if (const auto it = located.find(lower(stream) + "/" + lower(c.start_locator)); it != located.end()) {
                char text[96];
                std::snprintf(text, sizeof text, "%.3f,%.3f,%.3f", it->second[0], it->second[1], it->second[2]);
                start = text;
            } else {
                // no start = a world no archive ships (the 4 Danny Way's Greatest Hits battles of dist_dannywaydlc: hom_dwgh_01_ol,
                // ots_dwgh_01_ol, skate_dwgh_01, 1up_dwgh_01); the row could never travel
                ++missing;
                if (trace) std::printf("PARTY_PLAY location %s left out: no %s locator %s\n", c.name.c_str(), stream.c_str(), c.start_locator.c_str());
                continue;
            }
            out[static_cast<std::size_t>(event - types.begin())].push_back({c.name, c.title_id, stream, start});
            if (trace) std::printf("PARTY_PLAY location key %016llX source %d %s %s at %s\n", static_cast<unsigned long long>(c.key), c.source, c.name.c_str(), stream.c_str(), start.c_str());
        }
        std::printf("PARTY_PLAY locations from the game data: %zu Spot Battle, %zu S.K.A.T.E., %zu Hall of Meat, %zu 1-Up (%zu left out without a start, %zu global locators)\n",
                    out[0].size(), out[1].size(), out[2].size(), out[3].size(), missing, located.size());
    } catch (const std::exception& e) {
        std::printf("PARTY_PLAY no locations from the game data: %s\n", e.what());
    }
    return out;
}

// One 60 Hz game tick, as main.cpp's scoring block sees it.
struct Tick {
    std::array<float, 3> position{};                        // the skater on show (deck)
    bool valid = false;
    const std::vector<skate3::scoring::ScoreEvent>* events = nullptr; // this tick's ScoreModule events
    bool in_air = false, wiping_out = false, wipeout_over = false, went_off_board = false;
    bool sequence_completed = false;
    std::optional<float> sequence_points;
    int air_spin_180 = 0;                                   // the finished air's half turns (ScoreState::finished)
    int air_first_trick = -1;                               // the running air's first trick (ScoreState::air_first_trick)
    // Hall of Meat: this bail's bone damage (stats_feed.hpp BailDamage = WipeoutScorer UpdateBones 82DAE9A8 / DamageBone 82DAE6F0).
    // Trick.GetHOMScore reads BailScoringOutData word 299 (PhysOut+60 +13532, ChallengeHOMManager::WipeoutOverMsg 825694D8) =
    // GetBoneScore 82DAD448 + the bonus sum 82DADA30 (moving / drop time graphs, rotation, body tweaks, entity hits; OutputBailData
    // 82DADC48). PROVISIONAL: only the bone score is ported, the bonus terms are 0.
    std::optional<std::uint32_t> hom_bone_score;
    int bones_broken = 0;                                   // bones at BreakPart or worse in this bail (a rise = a bone broke)
};

class Host final : public sm::ChallengeGame {
public:
    // ---- the viewer's side (main.cpp)
    std::function<bool(const Matrix&, bool on_board)> teleport;          // location_teleport: the skater on show
    std::function<void(int player, const std::string& recipe)> show_player; // swap the skater on show to that player's pro
    std::function<const skate3::scoring::ScorableInfo*(int)> scorable;  // the TU3 scorable table (score feed catalog)
    std::function<std::string(int)> trick_label;                         // a scorable's display name
    std::function<std::string(int)> trick_hal_name;                      // its scoring_trick's HAL name (TrickName_HAL), for ABDHUDData
    std::function<std::string(int)> trick_gesture_name;                  // gFETrickGuideGestures[TrickButtonInputs[0]] of its scoring_trick
    std::function<std::string(std::string_view)> localize;               // ID_ -> UTF-8
    std::vector<std::string> log;                                        // PARTY_PLAY lines for stdout
    bool trace_events = std::getenv("SKATE3_PARTY_TRACE") != nullptr;     // every ScoreModule event in the log

    struct Player { std::string name, recipe; Matrix at{}; bool placed = false; int pos = 0; std::string locator; std::set<std::string> inside; std::uint64_t teleport_entry = ~0ull; std::string teleport_locator; };

    // The game data a party reads before it starts: the challenge database (db.big + packs) and the mission groups' locations /
    // volumes, about two seconds of loading. HOST: main.cpp reads it on a worker from the scene's load (TU3 loads a party behind
    // PartyPlayLoadingState's loading screen), so the first frames do not stall on it.
    struct Prepared {
        std::unique_ptr<sm::ChallengeDatabase> db;
        sa::MissionSpatialIndex index;
        std::filesystem::path big_dir;
        std::string error;
    };
    static Prepared prepare(const std::filesystem::path& db_big, const std::vector<std::filesystem::path>& dlc_bigs, const std::filesystem::path& content_dir) {
        Prepared out;
        try {
            out.db = std::make_unique<sm::ChallengeDatabase>(db_big, dlc_bigs);
            out.big_dir = db_big.parent_path();
            out.index = sa::load_mission_spatial_index(content_dir, dlc_bigs);
        } catch (const std::exception& e) { out.error = e.what(); out.db.reset(); }
        return out;
    }
    // Loads the challenge from db.big (+ packs) and the mission groups' locations / volumes; false (and `error`) when it cannot run.
    bool start(const std::filesystem::path& db_big, const std::vector<std::filesystem::path>& dlc_bigs, const std::filesystem::path& content_dir,
               const std::string& challenge, const std::vector<std::string>& recipes) {
        return start(prepare(db_big, dlc_bigs, content_dir), challenge, recipes);
    }
    bool start(Prepared prepared, const std::string& challenge, const std::vector<std::string>& recipes) {
        try {
            if (!prepared.db) { error = prepared.error.empty() ? std::string("no challenge database") : prepared.error; return false; }
            db_ = std::move(prepared.db);
            big_dir_ = prepared.big_dir;
            const auto ch = db_->challenge(challenge);
            if (!ch) { error = "no challenge " + challenge + " in db.big"; return false; }
            challenge_ = *ch;
            index_ = std::move(prepared.index);
            players_.clear();
            for (std::size_t i = 0; i < recipes.size() && i < 4; ++i) {
                Player p;
                p.recipe = recipes[i];
                // PlayersBackEnd::UpdatePlayerName 0x824FF158: ID_PARTY_PLAYER_PLAYER with the player's number.
                const auto pattern = localize ? localize("ID_PARTY_PLAYER_PLAYER") : std::string();
                p.name = pattern.empty() || pattern == "ID_PARTY_PLAYER_PLAYER" ? "Player " + std::to_string(i + 1) : sa::fe_format(pattern, {std::to_string(i + 1)});
                players_.push_back(std::move(p));
            }
            if (players_.size() < 2) { error = "Party Play needs 2-4 players"; return false; }
            self_ = db_->data(challenge_);
            for (const char* f : {"SpotVolumes", "TurnBasedStartVolume", "ScoringBoundary", "ChallengeBoundary"})
                if (const auto v = self_->field(f)) {
                    if (v->kind == V::Kind::String && v->s != "0000000000000000") volumes_.insert(v->s);
                    for (const auto& i : v->items) if (i.kind == V::Kind::String && i.s != "0000000000000000") volumes_.insert(i.s);
                }
            const auto off = self_->field("SpawnOffboard");
            spawn_on_board_ = !(off && off->truthy());
            // ==== manuals connect ==== the challenge's own rule for manuals (sm::ChallengeDatabase::manuals_are_connectors, TU3
            // 8256C840): a plain Spot Battle (Library Exit ...) banks a landed trick after its landing even into a manual; the
            // Session Spots and the DLC spots (Maloof Edge ...) do not set it, and a manual keeps the combo going
            manuals_rule_ = db_->manuals_are_connectors(challenge_);
            if (manuals_rule_) log.push_back(std::string("PARTY_PLAY manuals ") + (*manuals_rule_ ? "keep" : "do not keep") + " a combo going (the challenge's rule)");
            restart();
            log.push_back("PARTY_PLAY started " + challenge + " (graph " + challenge_.graph + ", type " + std::to_string(challenge_.type) + ") with " +
                          std::to_string(players_.size()) + " players; " + std::to_string(index_.groups) + " mission groups, " +
                          std::to_string(volumes_.size()) + " challenge volumes");
            return true;
        } catch (const std::exception& e) {
            error = e.what();
            return false;
        }
    }
    // A new game of the same challenge (Rematch from the end screen when the graph has already finished).
    void restart() {
        context_ = std::make_unique<sm::ChallengeContext>();
        context_->game_mode = 2; // Challenge.GameMode.PartyPlay
        context_->challenge_name = challenge_.name;
        context_->challenge_type = challenge_.type;
        // ChallengeHOMManager's activity start (0x82568EE0, I: the name) calls EnableHOMVisuals(type == 31 || type == 33): Hall of Meat
        // has the bail presentation on without a Lua call (research/PARTY_PLAY.md section 15)
        context_->hom_visuals = challenge_.type == 31 || challenge_.type == 33;
        runtime_ = std::make_unique<sm::ChallengeRuntime>(db_->graph(challenge_), self_, challenge_.key);
        manuals_.fill(manuals_rule_.value_or(true)); // ==== manuals connect ==== the activity starts: every player's row takes the rule
        sm::register_challenge_natives(*runtime_, *this, *context_);
        for (auto& l : runtime_->take_log()) log.push_back("PARTY_PLAY " + l);
        delayed_.clear();
        fades_ = {};
        nis_ = {};
        pending_done_ = {};
        presentation_events_.clear();
        pinned_ = false;
        indicator_groups_.clear();
        finished_reported_ = false;
        for (auto& p : players_) p.teleport_entry = ~0ull; // the new runtime counts its state entries from 0
        // INFERRED: player 1's skater is the local one from the start (TU3 spawns every player's skater; the graph's first SetPlayer
        // comes after the intro NIS), so his pro is on show (and read first) before the graph picks anyone.
        if (shown_ < 0) set_active_player(0);
        runtime_->start();
        drain();
    }
    std::string error;
    bool running() const { return runtime_ != nullptr; }
    const sm::ChallengeContext& context() const { return *context_; }
    sm::ChallengeContext& context() { return *context_; }
    sm::ChallengeRuntime& runtime() { return *runtime_; }
    const sm::ChallengeDatabase::Challenge& challenge() const { return challenge_; }
    const std::vector<Player>& players() const { return players_; }
    int shown() const { return shown_; }
    bool pinned() const { return pinned_; }
    // The challenge's VisualIndicators nodes now up (every group): a location's world matrix (row-major, row 3 = position),
    // its ribbon_indicator / ribbon_spline_colour keys. Type 1 (a world-space arena spline): arena_spline, drawn by main.cpp.
    struct Indicator { int type = 0; std::string locator; std::uint64_t spline = 0, ribbon_indicator = 0, colour = 0; Matrix at{}; bool placed = false; };
    // The world-space arena spline `guid` of a type 1 item (S.K.A.T.E.'s glowing arena outline), read at run time from the challenge's
    // own mission groups in missions.big (the group named after the challenge, then the groups that hold its trigger volumes), every
    // stream of the group (its <group>_<stream>.xst tables; a spline-only arena is valid): the EB0021 record with that id, world-space
    // flag, as Spline::InitFromSplineHeader 0x827B0490 builds it (find_indicator_spline_tu3). nullopt when no arena has it.
    std::optional<skate3::viewer::IndicatorSplineTu3> arena_spline(std::uint64_t guid) const {
        const auto lower = [](std::string v) { for (auto& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return v; };
        std::vector<std::string> groups{challenge_.name};
        for (const auto& v : volumes_) try {
            if (const auto g = index_.volume_group.find(std::stoull(v, nullptr, 16)); g != index_.volume_group.end() &&
                std::find(groups.begin(), groups.end(), g->second) == groups.end()) groups.push_back(g->second);
        } catch (const std::exception&) {}
        const auto missions = big_dir_.parent_path() / "content" / "missions.big";
        std::vector<std::string> paths;
        try { const sa::BigArchive big(missions); for (const auto& e : big.entries()) paths.push_back(e.path); } catch (const std::exception&) { return std::nullopt; }
        for (const auto& group : groups) {
            const auto prefix = lower("data/content/missions/" + group + "/");
            std::set<std::string> streams;
            for (const auto& path : paths) {
                const auto l = lower(path);
                if (!l.starts_with(prefix) || !l.ends_with(".xst")) continue;
                const auto stem = path.substr(prefix.size(), path.size() - prefix.size() - 4);   // "<group>_<stream>"
                if (stem.size() > group.size() + 1 && lower(stem.substr(0, group.size())) == lower(group)) streams.insert(stem.substr(group.size() + 1));
            }
            try {
                sa::WorldArchive world(sa::WorldStreamLocation{missions, "data/content/missions/" + group});
                for (const auto& stream : streams) {
                    std::optional<skate3::viewer::IndicatorSplineTu3> found;
                    world.for_each_asset(stream, 0, [&](const sa::StreamAsset& asset) {
                        if (found) return;
                        try { found = skate3::viewer::find_indicator_spline_tu3(asset.data, guid, true); } catch (const std::exception&) {}
                    });
                    if (found) return found;
                }
            } catch (const std::exception&) {}
        }
        return std::nullopt;
    }
    std::vector<Indicator> indicators() const {
        std::vector<Indicator> out;
        for (const auto& [group, nodes] : indicator_groups_) for (const auto& [key, n] : nodes) out.push_back(n);
        return out;
    }
    // This frame's fades (sm::ChallengeFades): the challenge effect's black over the world and the FE loading fader's.
    float effect_fade() const { return std::max(fades_.effect_amount(), nis_.black); } // with the NIS's own black (load / BLACK_FADE)
    // The NIS on show (research/PARTY_PLAY.md 8): its camera while the take runs (and holds through the fade out), the take's overlay id
    // (eSk8HUDNISState: 2 = SpotFound_BottomLeft, the event banner), and whether the banner's outro is due (the NIS ends).
    std::optional<sa::trick_guide::CameraPose> nis_camera() const {
        if (nis_.phase < 1 || nis_.phase > 3 || nis_.tracks.empty()) return std::nullopt;
        const double param = nis_.length > 0 ? std::clamp(nis_.t / nis_.length, 0.0, 1.0) : 0.0;
        return sa::trick_guide::evaluate(nis_.tracks.front(), param, {});
    }
    int nis_overlay() const { return nis_.phase == 2 ? nis_.overlay : 0; } // INFERRED: the banner goes out as the BLACK_FADE starts
    std::optional<double> nis_take_time() const { return nis_.phase == 2 ? std::optional<double>(nis_.t) : std::nullopt; } // test aid: shots by take time
    // The take's grade now (ICE contrast / saturate / tint channels where their interval enables them): what main.cpp gives
    // DebugViewer::set_replay_look. nullopt outside the take or when no channel is on.
    struct NisGrade {
        std::optional<float> contrast_near, contrast_far, saturate;
        float midpoint_near = 0.5f, midpoint_far = 0.5f;
        std::optional<std::array<float, 3>> modulate_near, modulate_far;
    };
    std::optional<NisGrade> nis_grade() const {
        if (nis_.phase < 2 || nis_.phase > 3 || nis_.tracks.empty()) return std::nullopt;
        const auto& track = nis_.tracks.front();
        const double param = nis_.length > 0 ? std::clamp(nis_.t / nis_.length, 0.0, 1.0) : 0.0;
        NisGrade g;
        bool any = false;
        if (track.contrast) if (const auto [f, v] = track.contrast->at(param); !f.empty() && f[0] && v.size() >= 4) {
            g.contrast_far = v[0]; g.midpoint_far = v[1]; g.contrast_near = v[2]; g.midpoint_near = v[3]; any = true; }
        if (track.saturate) if (const auto [f, v] = track.saturate->at(param); !f.empty() && f[0] && v.size() >= 2) { g.saturate = v[1]; any = true; }
        if (track.tint) if (const auto [f, v] = track.tint->at(param); f.size() >= 3 && f[2] && v.size() >= 6) {
            g.modulate_near = sa::trick_guide::ice_tint_rgb(v[0], v[1], v[2]);
            g.modulate_far = sa::trick_guide::ice_tint_rgb(v[3], v[4], v[5]);
            any = true;
        }
        if (!any) return std::nullopt;
        return g;
    }
    // The take's bloom now (ICE channel 13 where its interval's override 114 is on: the threshold dips at the cuts, research/PARTY_PLAY.md
    // section 13). nullopt outside the take or where the channel is off (TU3 then keeps the ICE defaults 1.4 / 0.5).
    struct NisBloom { float threshold = 1.4f, intensity = 0.5f; };
    std::optional<NisBloom> nis_bloom() const {
        if (nis_.phase < 2 || nis_.phase > 3 || nis_.tracks.empty()) return std::nullopt;
        const auto& track = nis_.tracks.front();
        if (!track.bloom) return std::nullopt;
        const double param = nis_.length > 0 ? std::clamp(nis_.t / nis_.length, 0.0, 1.0) : 0.0;
        const auto [f, v] = track.bloom->at(param);
        if (f.empty() || !f[0] || v.size() < 2) return std::nullopt;
        return NisBloom{v[1], v[0]};
    }
    bool nis_playing() const { return nis_.phase != 0; }
    float loading_fade() const { return fades_.loading_alpha(); }
    // The graph finished (CompleteChallenge / LeaveGame): the host shows the end of Party Play.
    bool finished() const { return context_ && context_->challenge_completed; }

    // A message from the HUD (the ready screen's A: hudcomplete; the end screen: hudcontinue / hudretry).
    void post(const std::string& message) { if (runtime_) { runtime_->post(message, V::table()); runtime_->pump(); drain(); } }

    void tick(const Tick& t) {
        if (!runtime_) return;
        ++frame_;
        position_ = t.position;
        position_valid_ = t.valid;
        // delayed completions (one sim frame later, as PhysOut / the effect manager report them)
        for (auto it = delayed_.begin(); it != delayed_.end();) {
            if (--it->frames <= 0) { runtime_->post(it->message, it->fields); it = delayed_.erase(it); }
            else ++it;
        }
        fades_.update([this](const std::string& message, V fields) { runtime_->post(message, std::move(fields)); });
        update_nis();
        gameplay(t);
        runtime_->tick();
        drain();
        if (finished() && !finished_reported_) { finished_reported_ = true; log.push_back("PARTY_PLAY challenge complete (winner " + std::to_string(context_->winner) + ")"); }
    }

    // ==== manuals connect ==== whether the skater on show keeps a combo going through a manual (the scoring's
    // manuals_are_connectors): the challenge's rule from its start (manuals_rule_), changed by ChallengeManager.SetManualsAreConnectors
    bool manuals_connect() const { return shown_ >= 0 && shown_ < 4 ? manuals_[static_cast<std::size_t>(shown_)] : manuals_[0]; }

    // ---- sm::ChallengeGame
    // ChallengeManager.SetManualsAreConnectors 0x828443F8: the player's row byte +0x74 (RECOVERED: stb of the bool argument)
    void manuals_are_connectors(int player, bool on) override { if (player >= 0 && player < 4) manuals_[static_cast<std::size_t>(player)] = on; }
    int player_count() const override { return static_cast<int>(players_.size()); }
    std::string player_name(int id) const override { return id >= 0 && id < player_count() ? players_[static_cast<std::size_t>(id)].name : std::string(); }
    int input_player() const override { return input_; }
    // ChallengeManager / Online.SwitchCamera 0x82844960: the input player (GameInputManager vt+40), whose skater the pad drives and
    // the camera follows. INFERRED for the one-skater HOST: that player is shown too (1up switches turns with SwitchCamera only;
    // skate / spot_battle also call SetPlayer with the same id).
    void set_input_player(int id) override { input_ = id; set_active_player(id); }
    void set_active_player(int id) override {
        if (id < 0 || id >= player_count() || id == shown_) return;
        // The player who was on show stays where he is (TU3: his own skater keeps standing there).
        if (shown_ >= 0 && position_valid_) {
            auto& was = players_[static_cast<std::size_t>(shown_)];
            const auto& at = was.at;
            const float dx = at[12] - position_[0], dy = at[13] - position_[1], dz = at[14] - position_[2];
            if (!was.placed || dx * dx + dy * dy + dz * dz > 1.f) { was.at[12] = position_[0]; was.at[13] = position_[1]; was.at[14] = position_[2]; was.locator.clear(); was.placed = true; }
        }
        shown_ = id;
        sequence_tricks_.clear();
        auto& p = players_[static_cast<std::size_t>(id)];
        if (show_player) show_player(id, p.recipe);
        if (p.placed && teleport) {
            teleport(p.at, spawn_on_board_);
            position_ = {p.at[12], p.at[13], p.at[14]}; // the skater is there now (a later swap in this tick must not keep the old spot)
        }
        log.push_back("PARTY_PLAY active player " + std::to_string(id + 1) + " (" + p.recipe + ")");
    }
    void teleport_player(sm::ChallengeRuntime& rt, int id, const std::string& locator, int pos, bool, double seconds, bool set_local) override {
        if (id < 0 || id >= player_count()) return;
        const auto it = index_.locations.find(locator);
        if (it == index_.locations.end()) { log.push_back("PARTY_PLAY teleport: no location " + locator + " (player " + std::to_string(id + 1) + ")"); return; }
        // cTeleportManager::TeleportPlayer 0x82864330 -> cLocationManager::GetSpawnLocation(location, posID) 0x82910EB0 (RECOVERED): the
        // locator's spawn slot `pos` (S.K.A.T.E.'s leader / follower spots), or the locator / slot 0 moved -5 m along world Z per posID
        const auto spot = sa::spawn_location(it->second, pos);
        Matrix m{};
        for (int r = 0; r < 4; ++r) { for (int c = 0; c < 3; ++c) m[static_cast<std::size_t>(4 * r + c)] = spot[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)]; m[static_cast<std::size_t>(4 * r + 3)] = r == 3 ? 1.f : 0.f; }
        if (trace_events) log.push_back("PARTY_PLAY teleport player " + std::to_string(id + 1) + " to " + locator + " pos " + std::to_string(pos) + " (" +
                                        std::to_string(it->second.spawn_slots.size()) + " spawn slots) at " + std::to_string(m[12]) + "," + std::to_string(m[13]) + "," + std::to_string(m[14]));
        const auto entry = rt.state_entries();
        const auto move = [this, id, locator, m, entry, set_local, pos]() {
            auto& p = players_[static_cast<std::size_t>(id)];
            // PhysOutModule_MissionSystem::Update 0x82DF18B0: skaterteleportcomplete the next sim frame for a skater that was
            // teleported. INFERRED (HeadlessPartyGame::teleport_player, research/PARTY_PLAY.md): not for a player teleported again
            // to the same locator in the same graph state entry (spot_battle's countdown repeats its teleports on every one). No
            // position test: TU3 pins the active skater there (AI.PinAI), the port's skater settles / rolls a little, and a
            // distance test re-reported every repeat (the countdown never ended).
            const bool moved = p.teleport_entry != entry || p.teleport_locator != locator;
            p.teleport_entry = entry;
            p.teleport_locator = locator;
            p.at = m;
            p.placed = true;
            p.pos = pos; // TU3 GetSpawnLocation(location, posID): the spot's slot (HOST: the ghosts stand 1.5 m apart by it)
            p.locator = locator;
            p.inside.clear();
            if (id == shown_ && teleport) {
                teleport(m, spawn_on_board_);
                position_ = {m[12], m[13], m[14]}; // the skater is there now (set_active_player keeps the old player's spot)
            }
            // TeleportPlayer's last argument: this player becomes the local one (SetLocalIndex + SetPlayer), swapped in here
            if (set_local) { input_ = id; set_active_player(id); }
            if (moved) { V f = V::table(); f.set("PlayerID", V::number(id)); later("skaterteleportcomplete", f, 1); }
        };
        // TeleportPlayer 0x82D54C90: a transition queues it behind FadeOut(t / 2) .. FadeIn(t / 2) (sm::ChallengeFades)
        fades_.teleport(seconds, move, [&rt](const std::string& message, V fields) { rt.post(message, std::move(fields)); });
    }
    void start_effect(sm::ChallengeRuntime& rt, int effect, double seconds) override {
        fades_.start_effect(effect, seconds, [&rt](const std::string& message, V fields) { rt.post(message, std::move(fields)); });
        log.push_back("PARTY_PLAY effect " + std::to_string(effect) + " (" + std::to_string(seconds) + " s)");
    }
    void reset_effect(sm::ChallengeRuntime&, int effect) override { fades_.reset_effect(effect); }
    void loading_screen(bool open, bool instant) override {
        fades_.loading_screen(open, instant);
        log.push_back(std::string("PARTY_PLAY loading screen ") + (open ? instant ? "opened (instant)" : "opened" : "closed"));
    }
    bool teleport_fade_in_progress() const override { return fades_.transition(); }
    // VisualIndicators: cVisualIndicatorGroup::AddVisualIndicator 0x82D4F720 resolves the locator's matrix and keeps one node per
    // locator (an existing one stays); RemoveVisualIndicator 0x82D4F7E8 erases by locator (type 1: by spline guid).
    void indicator_add(int group, const V& item) override {
        Indicator n;
        if (!indicator_of(item, n)) return;
        auto& nodes = indicator_groups_[group];
        const auto key = n.type == 1 ? std::to_string(n.spline) : n.locator;
        if (nodes.contains(key)) return;
        if (n.type == 0) {
            if (const auto it = index_.locations.find(n.locator); it != index_.locations.end()) {
                for (int r = 0; r < 4; ++r) { for (int c = 0; c < 3; ++c) n.at[static_cast<std::size_t>(4 * r + c)] = it->second.rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)]; n.at[static_cast<std::size_t>(4 * r + 3)] = r == 3 ? 1.f : 0.f; }
                n.placed = true;
            } else log.push_back("PARTY_PLAY indicator: no location " + n.locator); // TU3: a default matrix
        } else log.push_back("PARTY_PLAY indicator: arena spline " + std::to_string(n.spline));
        nodes.emplace(key, n);
    }
    void indicator_remove(int group, const V& item) override {
        Indicator n;
        const auto it = indicator_groups_.find(group);
        if (it == indicator_groups_.end() || !indicator_of(item, n)) return;
        it->second.erase(n.type == 1 ? std::to_string(n.spline) : n.locator);
    }
    void indicator_group_delete(int group) override { indicator_groups_.erase(group); }
    // AI.PinAI / UnpinAI: message 2034883265 with the pin byte and no player id, so one flag for the skater on show. INFERRED: a
    // pinned skater takes no pad input (main.cpp neutralizes it); the retail capture shows the skater standing through the 3-2-1.
    void pin_player(int id, bool pin) override {
        if (id < 0 || id >= player_count() || pinned_ == pin) return;
        pinned_ = pin;
        log.push_back(std::string("PARTY_PLAY ") + (pin ? "pinned" : "unpinned") + " (player " + std::to_string(id + 1) + ")");
    }
    // cChallengePresentationDirector::StartPresentation 0x82DBACA0 / sub_82DBADE8: the group's events in order, each waited for, then
    // presentationeventgroupfinished { ChallengePresentationGroup }. Type 5 (NIS) plays its Param1 scene; the other types are not
    // played here yet (logged, they complete at once).
    void presentation_add_event(int group, const V& event) override { presentation_events_[group].push_back(event); }
    void play_presentation(sm::ChallengeRuntime&, int group) override { run_presentation(group, 0); }
    // NIS.EnterNISUsingDefinition: an empty SceneName completes at once (R 0x828490C8), else the scene plays.
    void enter_nis(sm::ChallengeRuntime&, const V& definition) override {
        const auto* name = definition.get("SceneName");
        start_nis(name ? name->s : std::string(), [this] { later("nischallengenotify", V::table(), 1); });
    }
    void play_highlights(sm::ChallengeRuntime&, int) override { later("highlightreelcomplete", V::table(), 1); }
    int hom_score(int id) const override { const auto it = hom_.find(id); return it == hom_.end() ? 0 : it->second; }
    int completed_air_180s(int id) const override { const auto it = spins_.find(id); return it == spins_.end() ? 0 : it->second; }
    double completed_sequence_score(int id) const override { const auto it = sequence_.find(id); return it == sequence_.end() ? 0 : it->second; }
    bool in_air_with_valid_launch(int) const override { return in_air_ && (trick_type(air_first_) == 1 || trick_type(air_first_) == 2); } // R 0x8283CC30
    int trick_type(int id) const override { const auto* s = scorable ? scorable(id) : nullptr; return s ? static_cast<int>(s->type) : 0; }
    std::string trick_name(int id) const override { return trick_label ? trick_label(id) : std::to_string(id); }
    std::string trick_hal(int id) const override { return trick_hal_name ? trick_hal_name(id) : "##" + trick_name(id); }
    std::string trick_gesture(int id) const override { const auto g = trick_gesture_name ? trick_gesture_name(id) : std::string(); return g.empty() ? std::string("none") : g; }
    int trick_index(int id) const override { return id; } // R: LookupTrick(the scorable's name) gives that collection's ScorableID, the same id for all 314 collections
    bool sequence_has_trick(int id, int trick) const override { return id == shown_ && sequence_tricks_.contains(trick); }
    bool completed_air_switched(int id) const override { return switched_.contains(id); }
    double random(double lo, double hi) override { std::uniform_real_distribution<double> d(lo, hi); return d(rng_); }
    void session_marker(bool) override {}
    void reset_dmos() override {}

private:
    struct Delayed { int frames; std::string message; V fields; };
    // ---- NIS (research/PARTY_PLAY.md 8). RECOVERED: NISManager::RunBasicNIS 0x8285E968 starts a black NIS load screen
    // (TRANSITION_TYPE_NISLOADSCREEN), SceneManagerImpl::UpdateNIS 0x8281FB00 runs the scene's ICE take (scene.big
    // data/scene/ice_000.bin, the camera of channel 0, the overlay ids of channel 7), StopNIS 0x82820978 starts a BLACK_FADE and its
    // callbacks (0x82820828 / 0x828208F0) restore the game and send the completion once faded back in. The scene directory (miscboot.big
    // data/scene/scene_000.bin, 104-byte records: +0 hash, +4 type, +0x20 length, +0x24 entity count, +0x28 name) says whether the
    // scene has characters. INFERRED: the load black and each half of the BLACK_FADE last 0.5 s (not traced; the retail capture
    // shows about 1 s of black before the fly-through and under 1 s from the banner to the game); scenes with characters (1-Up's
    // 02_ProChallenge_Cardiel, the teams' dom_intro) are not played (they complete at once); the take's audio is not played (its grade,
    // bloom and the camera's dutch roll are applied in main.cpp: sections 13 and 20).
    struct Nis {
        int phase = 0; // 0 none, 1 load black, 2 the take, 3 fade out, 4 fade in
        std::vector<sa::trick_guide::CameraTrack> tracks;
        double t = 0.0, length = 0.0;
        int frames = 0, overlay = 0;
        float black = 0.f;
        std::string scene;
        std::function<void()> done;
    };
    static constexpr int kNisFadeFrames = 30;
    struct SceneInfo { bool found = false; int type = 0; float length = 0.f; int entities = 0; };
    SceneInfo scene_info(const std::string& name) const {
        SceneInfo info;
        try {
            const sa::BigArchive boot(big_dir_ / "miscboot.big");
            const auto* e = boot.find("data/scene/scene_000.bin");
            if (!e) return info;
            const auto d = boot.read(*e);
            const auto be32 = [&](std::size_t o) { return std::uint32_t{d[o]} << 24 | std::uint32_t{d[o + 1]} << 16 | std::uint32_t{d[o + 2]} << 8 | d[o + 3]; };
            if (d.size() < 16 || d[0] != 's' || d[1] != 'c' || d[2] != 'e' || d[3] != 'n') return info;
            const auto hash = sa::trick_guide::scene_hash(name);
            const std::size_t count = be32(12);
            for (std::size_t k = 0; k < count && 16 + (k + 1) * 104 <= d.size(); ++k) {
                const std::size_t r = 16 + k * 104;
                if (be32(r) != hash) continue;
                info.found = true;
                info.type = d[r + 4];
                const auto w = be32(r + 0x20);
                std::memcpy(&info.length, &w, 4);
                info.entities = (d[r + 0x24] << 8) | d[r + 0x25];
                break;
            }
        } catch (const std::exception&) {}
        return info;
    }
    void start_nis(const std::string& scene, std::function<void()> done) {
        const auto complete = [&](const std::string& why) { // done on the next update
            log.push_back("PARTY_PLAY NIS " + (scene.empty() ? std::string("(none)") : scene) + ": " + why);
            nis_ = {};
            pending_done_ = std::move(done);
        };
        if (scene.empty()) return complete("no scene, done at once");
        const auto info = scene_info(scene);
        if (info.found && info.entities > 0) return complete("a scene with characters (type " + std::to_string(info.type) + "), not played");
        auto tracks = sa::trick_guide::load_camera_tracks(big_dir_ / "scene.big", sa::trick_guide::scene_hash(scene));
        if (tracks.empty()) return complete("no ICE take in scene.big, not played");
        nis_ = {};
        nis_.scene = scene;
        nis_.tracks = std::move(tracks);
        nis_.length = nis_.tracks.front().length > 0 ? nis_.tracks.front().length : info.length;
        nis_.done = std::move(done);
        nis_.phase = 1;
        nis_.frames = kNisFadeFrames;
        nis_.black = 1.f;
        log.push_back("PARTY_PLAY NIS " + scene + " (type " + std::to_string(info.type) + ", " + std::to_string(nis_.length) + " s, " +
                      std::to_string(nis_.tracks.front().overlays.size()) + " overlay intervals)");
    }
    void update_nis() {
        if (pending_done_ && !nis_.phase) { auto d = std::exchange(pending_done_, {}); d(); return; }
        switch (nis_.phase) {
        case 1: // the NIS load screen
            nis_.black = 1.f;
            if (--nis_.frames <= 0) { nis_.phase = 2; nis_.t = 0.0; }
            break;
        case 2: { // the take: TIME_SCALE runs it; the overlay id of the interval at this parameter
            nis_.black = 0.f;
            const auto& track = nis_.tracks.front();
            const double param = nis_.length > 0 ? nis_.t / nis_.length : 1.0;
            int id = 0;
            for (const auto& [start, overlay] : track.overlays) if (param >= start) id = overlay;
            if (id != nis_.overlay) { nis_.overlay = id; log.push_back("PARTY_PLAY NIS overlay " + std::to_string(id) + " at " + std::to_string(nis_.t) + " s"); }
            nis_.t += sa::trick_guide::time_scale(track, std::clamp(param, 0.0, 1.0)) / 60.0;
            if (nis_.t >= nis_.length) { nis_.t = nis_.length; nis_.phase = 3; nis_.frames = kNisFadeFrames; }
            break;
        }
        case 3: // StopNIS: BLACK_FADE in
            nis_.black = 1.f - static_cast<float>(nis_.frames) / kNisFadeFrames;
            if (--nis_.frames <= 0) { nis_.black = 1.f; nis_.phase = 4; nis_.frames = kNisFadeFrames; }
            break;
        case 4: // the game restored, fading back in; then the completion
            nis_.black = static_cast<float>(nis_.frames) / kNisFadeFrames;
            if (--nis_.frames <= 0) {
                log.push_back("PARTY_PLAY NIS " + nis_.scene + " done");
                auto d = std::move(nis_.done);
                nis_ = {};
                if (d) d();
            }
            break;
        default: break;
        }
    }
    void run_presentation(int group, std::size_t index) {
        auto& events = presentation_events_[group];
        for (; index < events.size(); ++index) {
            const auto* type = events[index].get("Type");
            const auto* scene = events[index].get("Param1");
            if (type && static_cast<int>(type->n) == 5) { // NIS
                start_nis(scene ? scene->s : std::string(), [this, group, index] { run_presentation(group, index + 1); });
                return;
            }
            log.push_back("PARTY_PLAY presentation event type " + std::to_string(type ? static_cast<int>(type->n) : -1) + " not played");
        }
        V f = V::table();
        f.set("ChallengePresentationGroup", V::handle((1ull << 24) | static_cast<std::uint64_t>(group)));
        later("presentationeventgroupfinished", f, 1);
    }
    // A tVisualEditorData item (80 bytes, big endian): +0 type, +0x10 spline guid, the Locator, +0x28 the ribbon_indicator key
    // (RefSpec at +0x20), +0x40 the ribbon_spline_colour key (RefSpec at +0x38).
    static bool indicator_of(const V& item, Indicator& n) {
        const auto& raw = item.raw;
        if (raw.size() < 0x48) return false;
        const auto be = [&](std::size_t at, int bytes) { std::uint64_t v = 0; for (int b = 0; b < bytes; ++b) v = v << 8 | raw[at + static_cast<std::size_t>(b)]; return v; };
        n.type = static_cast<int>(be(0, 4));
        n.spline = be(0x10, 8);
        if (const auto* l = item.get("Locator")) n.locator = l->s;
        n.ribbon_indicator = be(0x28, 8);
        n.colour = be(0x40, 8);
        return n.type == 1 ? n.spline != 0 : !n.locator.empty();
    }
    void later(std::string message, V fields, int frames) { delayed_.push_back({frames, std::move(message), std::move(fields)}); }
    bool moved_away(const Player& p) const {
        if (!position_valid_) return false;
        const float dx = p.at[12] - position_[0], dy = p.at[13] - position_[1], dz = p.at[14] - position_[2];
        return dx * dx + dy * dy + dz * dz > 1.f;
    }
    void drain() { for (auto& l : runtime_->take_log()) log.push_back("PARTY_PLAY " + l); }
    void post_now(const char* message, std::vector<std::pair<std::string, V>> fields) {
        V m = V::table();
        for (auto& [k, v] : fields) m.set(k, v);
        runtime_->post(message, m);
    }
    bool inside(const sa::ArenaTriggerVolume& v, const std::array<float, 3>& p) const {
        const std::array<float, 3> d{p[0] - v.rows[3][0], p[1] - v.rows[3][1], p[2] - v.rows[3][2]};
        for (int k = 0; k < 3; ++k) {
            const auto& a = v.rows[k];
            const float len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
            if (len <= 0.f) return false;
            if (std::fabs((d[0] * a[0] + d[1] * a[1] + d[2] * a[2]) / len) > v.half_extent[static_cast<std::size_t>(k)] + v.fatness) return false;
        }
        return true;
    }
    void gameplay(const Tick& t) {
        if (shown_ < 0) return;
        const int id = shown_;
        const V pid = V::number(id);
        auto& p = players_[static_cast<std::size_t>(id)];
        if (p.placed && moved_away(p)) p.locator.clear(); // skated off its locator
        // INFERRED (research/PARTY_PLAY.md "Trigger volumes"): when the graph changes state the skater's volume state is reset, so a
        // skater already inside a spot volume gets triggerentercollision again in the new state. TU3 resets a volume's collision
        // state when a challenge part (re)activates (cTriggerVolumeManager::ResetTriggerVolumeCollisionState 0x82DD7EB8 from
        // cChallengeObjective::ActivateObjective / ResetObjectiveStatus and cSequenceConnectorManager::RunMainActivity); without
        // this, skate's wait_for_copy (spot volumes around the spawn) could never score.
        if (runtime_->state() != volume_state_) { volume_state_ = runtime_->state(); p.inside.clear(); }
        // cTriggerVolumeManager: enter / exit of the challenge's volumes (HOST: the deck position)
        if (t.valid)
            for (const auto& vid : volumes_) {
                const auto it = index_.volumes.find(std::stoull(vid, nullptr, 16));
                if (it == index_.volumes.end()) continue;
                const bool now = inside(it->second, t.position), was = p.inside.contains(vid);
                if (now == was) continue;
                if (now) p.inside.insert(vid); else p.inside.erase(vid);
                post_now(now ? "triggerentercollision" : "triggerexitcollision", {{"VolumeID", V::string(vid)}, {"PlayerID", pid}});
                log.push_back(std::string("PARTY_PLAY player ") + std::to_string(id + 1) + (now ? " entered " : " left ") + it->second.name.substr(0, it->second.name.find("_0x")));
            }
        // ScoreModule events -> the challenge messages (PhysOutModule_MissionSystem::GenerateScoringMessages; INFERRED mapping)
        in_air_ = t.in_air;
        air_first_ = t.air_first_trick;
        if (t.events)
            for (const auto& e : *t.events) {
                using skate3::scoring::EventType;
                if (trace_events)
                    log.push_back("PARTY_PLAY score event " + std::to_string(static_cast<int>(e.type)) + " id " + std::to_string(e.id) + " tap " + std::to_string(e.tap) +
                                  " in_air " + std::to_string(t.in_air) + " value " + std::to_string(e.value) + " " + e.name);
                if (e.type == EventType::sequence_began) post_now("sequencebegin", {{"PlayerID", pid}});
                // R (AnnounceTrickEnding 82DA5F98 -> the trick pattern 82DA2140): each trick that ends counts for the running sequence.
                // The flags of a finished sequence stay readable (+14626) until the next one's first trick.
                if (e.type == EventType::trick_ended) {
                    if (std::exchange(sequence_over_, false)) sequence_tricks_.clear();
                    sequence_tricks_.insert(e.id);
                }
                if (e.type == EventType::sequence_finished) sequence_over_ = true;
                if (e.type == EventType::air_rewarded) { // the finished air (RewaredAirSequence 82DA6468 -> the output's +0x3932)
                    // R (GenerateScoringMessages 82DF0878): cMsgAirCompleted's Wipedout = (output +0x2686 == 0), ScoreHolder +0x1C56: a
                    // wipeout, runout or off-board during the reward delay takes the reward and clears it. Before, every reward went out
                    // as landed, so a trick landed and bailed straight after (the user's clip, 2026-11-16) set S.K.A.T.E.'s trick.
                    const bool landed = e.landed_ok;
                    spins_[id] = std::abs(t.air_spin_180);
                    if (e.switched) switched_.insert(id); else switched_.erase(id);
                    post_now("aircompleted", {{"PlayerID", pid}, {"FirstScorableId", V::number(e.id)}, {"Wipedout", V::number(landed ? 0 : 1)}});
                    log.push_back("PARTY_PLAY player " + std::to_string(id + 1) + (landed ? " landed " : " bailed out of ") + (e.id >= 0 ? trick_name(e.id) : std::string("an air")));
                }
            }
        if (t.sequence_completed && t.sequence_points) {
            sequence_[id] = *t.sequence_points;
            log.push_back("PARTY_PLAY player " + std::to_string(id + 1) + " line " + std::to_string(static_cast<int>(*t.sequence_points)));
            sm::challenge_sequence_complete(*runtime_, *context_, id, *t.sequence_points, false);
        }
        if (t.wiping_out && t.hom_bone_score) hom_[id] = static_cast<int>(*t.hom_bone_score); // read at wipeoutover (hall_of_meat)
        if (t.wiping_out && !wiping_) post_now("wipeout", {{"PlayerID", pid}, {"IsAPhysicsTeleport", V::boolean(false)}});
        if (t.wipeout_over && !wipeout_over_) post_now("wipeoutalmostover", {{"PlayerID", pid}, {"TimeToTeleport", V::number(0.5)}});
        if (!t.wiping_out && wiping_) post_now("wipeoutover", {{"PlayerID", pid}});
        if (t.bones_broken > bones_ && bones_ >= 0 && t.wiping_out) post_now("bonesbroken", {{"PlayerID", pid}});
        if (t.went_off_board) post_now("skateroffboard", {{"PlayerID", pid}});
        wiping_ = t.wiping_out;
        wipeout_over_ = t.wipeout_over;
        bones_ = t.bones_broken;
    }

    std::unique_ptr<sm::ChallengeDatabase> db_;
    sm::ChallengeDatabase::Challenge challenge_;
    std::shared_ptr<const sm::ChallengeDataProvider> self_;
    sa::MissionSpatialIndex index_;
    std::unique_ptr<sm::ChallengeContext> context_;
    std::unique_ptr<sm::ChallengeRuntime> runtime_;
    std::vector<Player> players_;
    std::set<std::string> volumes_;
    std::string volume_state_;
    std::vector<Delayed> delayed_;
    sm::ChallengeFades fades_;
    std::filesystem::path big_dir_;
    Nis nis_;
    std::function<void()> pending_done_; // an NIS that completed at once: its completion runs on the next update
    std::map<int, std::vector<V>> presentation_events_; // ChallengePresentation groups' events
    bool pinned_ = false;
    std::map<int, std::map<std::string, Indicator>> indicator_groups_; // VisualIndicators groups by CreateGroup id
    int shown_ = -1, input_ = 0;
    std::array<float, 3> position_{};
    bool position_valid_ = false, spawn_on_board_ = true, finished_reported_ = false;
    std::optional<bool> manuals_rule_;              // ==== manuals connect ==== the challenge's rule (nullopt: it sets none)
    std::array<bool, 4> manuals_{true, true, true, true}; // each player's row byte +0x74 while the challenge runs
    bool in_air_ = false, wiping_ = false, wipeout_over_ = false, sequence_over_ = false;
    int air_first_ = -1, bones_ = -1;
    std::uint64_t frame_ = 0;
    std::map<int, int> hom_, spins_;
    std::map<int, double> sequence_;
    std::set<int> sequence_tricks_, switched_;      // the running sequence's tricks; the players whose last air started switched
    std::mt19937 rng_{0x5EED5u}; // HOST: Sk8::IRandom is not ported; a fixed seed keeps scripted runs repeatable
};

} // namespace party_play
#endif
