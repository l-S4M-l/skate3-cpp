// SPDX-License-Identifier: GPL-3.0-only
// Plays the whole career without the game (research/CAREER_STORY.md 60): one RetailCareer, one profile in a temporary folder, the
// deck viewer's MissionHost for every sign-up. Nothing is forced: a challenge is only started when the career offers it (the
// auto sign-up first, then the next offered one), won through MissionHost::graph_completed, and the save is written and read
// back with the game's own code (career_profile.hpp). No game file, install or profile is touched.
//
//   skate3_career_walk <game data folder> [--no-dlc] [--killed] [--yes] [--order catalogue|reverse|N] [--reload N] [--list]
//        --killed   every challenge is won as Killed It (default: Owned)
//        --yes      the yes / no popups are answered Yes (default: No)
//        --order    which offered challenge is played next (N: a random order from seed N)
//        --reload N the career is saved and loaded again after every N challenges, and compared with one that never was
//        --list     every step is printed
//   skate3_career_walk <game data folder> --rewards    what every challenge pays: Owned, replayed, upgraded, Killed at once,
//        against its own two reward blocks, and what the save then holds
//
// Exit 1: an offered challenge cannot be started or won, a graph's script stops in an error, the story does not reach its end
// (the million boards and the Stadium contest after it), a save lost something, or a payment is wrong.
#include "../../viewer/examples/career_profile.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace skate3;
using viewer::host::MissionHost;
using viewer::host::RetailCareer;

namespace {
struct Quiet { // the career / host chatter of a step
    std::ostringstream text;
    std::streambuf* out = std::cout.rdbuf(text.rdbuf());
    ~Quiet() { std::cout.rdbuf(out); }
};

struct Data {
    std::vector<std::filesystem::path> packs;
    assets::ChallengeDb db;
    missions::Catalog catalog;
    Data(const std::filesystem::path& data, bool no_dlc)
        : packs(no_dlc ? std::vector<std::filesystem::path>{} : assets::find_dlc_bigs()), db(data / "big" / "db.big", packs), catalog([&] {
              challenge::RetailCatalogOptions options;
              options.game_data = data;
              options.dlc_bigs = packs;
              return challenge::build_retail_catalog(db, options);
          }()) {}
};

// One player: the career in memory and its SKATER.P.
struct Session {
    const Data& data;
    std::filesystem::path dir;
    std::unique_ptr<RetailCareer> career;
    assets::ProfileSave save;
    bool yes = false;
    bool quits = false;   // the player switches off at every popup a completion opens, and comes back
    std::size_t quit = 0;
    std::vector<std::string> shown; // what the player saw, in order: movies, cutscenes, teleports, popups, pages

    Session(const Data& d, std::filesystem::path folder, bool answer) : data(d), dir(std::move(folder)), yes(answer) {
        skate3::io::remove_all(dir);
        skate3::io::create_directories(dir);
        load();
    }
    ~Session() { std::error_code e; skate3::io::remove_all(dir, e); }

    void load() {
        career = std::make_unique<RetailCareer>(data.db, data.packs);
        career->interactive_popups = true;
        save = {};
        save.open(dir);
        viewer::host::load_career(*career, save);
        career->begin(std::nullopt);
        settle();
    }
    void store() {
        career->progression().reward_summary_done();
        if (viewer::host::store_career(*career, save)) save.write();
    }
    // The graphs run and the player answers their popups until the career is idle.
    void settle() {
        for (int i = 0; i < 400; ++i) {
            career->settle();
            const auto popup = career->take_popup();
            if (!popup) break;
            shown.push_back(std::string(popup->yes_no ? "ask " : "101 ") + popup->title);
            career->popup_closed(popup->yes_no, yes);
        }
    }
    // The end screen's Continue: what the graphs executed, the reward pages, then what the graphs deferred.
    void present() {
        const auto scenes = [&] {
            for (;;) {
                if (const auto name = career->take_event_movie()) shown.push_back(*name);
                else if (const auto at = career->take_event_teleport()) shown.push_back("teleport " + at->locator + " in " + at->world);
                else break;
            }
        };
        scenes();
        for (const auto& reward : career->shown_rewards()) shown.push_back("page " + reward.record);
        if (career->pending_teammates()) shown.push_back("page teammate " + std::to_string(career->team_size()));
        career->shown_rewards_done();
        scenes();
    }

    bool playable(const missions::Mission& m) const { return !m.lot_parent_key && MissionHost::graph_startable(m); }
    bool offered(const missions::Mission& m) const {
        return playable(m) && !career->completed(m.id) && (career->available(m.id) || (m.spot_trigger_volume_id && career->discovery_allowed()));
    }
    // Sign up, win, Continue. Empty when it worked, else what stopped it.
    std::string play(const missions::Mission& m, bool killed) {
        if (m.spot_trigger_volume_id && !career->available(m.id)) career->discover(m.id); // the player rides into the spot
        MissionHost host(data.catalog, std::filesystem::path{}, m.id, m.district, false, false);
        host.set_retail_career(career->hooks());
        host.set_graph_flow(true);
        for (int activity = 0; activity < 32; ++activity) { // an Own the Lot is signed up for again for each activity
            try {
                if (host.is_anywhere(m.id)) { if (!host.start_anywhere(m.id)) return "not startable (anywhere)"; }
                else { host.map_signup(m.id); if (!host.accept_selected()) return "the sign-up was not accepted"; }
            } catch (const std::exception& error) { return error.what(); }
            host.graph_completed(killed);
            if (quits && career->progression().busy()) { // nothing of it is on disk: the challenge is there to be done again
                store();
                load();
                ++quit;
                if (career->completed(m.id)) return "completed in the save while its popup was open";
                quits = false;
                const auto again = play(m, killed);
                quits = true;
                return again;
            }
            store(); // (nothing while a popup is open: TU3 saves once its graphs are idle)
            settle();
            store();
            present();
            store();
            if (career->completed(m.id)) return {};
        }
        return "not completed after winning it";
    }
    // Everything a save must keep, as text (one line per item).
    std::vector<std::string> state() const {
        auto& p = career->progression();
        std::vector<std::string> out;
        const auto name = [&](std::uint64_t key) { const auto& n = career->names(); const auto c = n.challenge.find(key); if (c != n.challenge.end()) return c->second;
            const auto a = n.action.find(key); return a != n.action.end() ? a->second : std::to_string(key); }; // (an id without a record: a retail typo, e.g. otl_dwmc_01_gap_1)
        for (const auto key : p.active_challenges) out.push_back("active " + name(key));
        for (const auto key : p.new_challenges) out.push_back("new " + name(key));
        for (const auto& [var, value] : p.shared_vars()) out.push_back("var " + var + (value ? " true" : " false"));
        for (const auto& [key, level] : p.challenge_status) if (level != p.kNotCompleted) out.push_back("tier " + std::to_string(level) + ' ' + name(key));
        std::string order;
        for (const auto key : p.active_actions) { out.push_back("pending " + name(key)); order += ' ' + name(key); }
        for (const auto key : p.flagged_actions) out.push_back("fired " + name(key));
        std::sort(out.begin(), out.end());
        out.push_back("order" + order);
        out.push_back("sales " + std::to_string(p.rewards[0]) + '+' + std::to_string(p.rewards[1]) + '+' + std::to_string(p.rewards[2]) + '+' + std::to_string(p.rewards[3]) + " cash " + std::to_string(p.rewards[4]) + " lifetime " + std::to_string(p.rewards[5]));
        out.push_back("team " + std::to_string(p.teammates));
        std::string bits;
        for (std::uint32_t b = 0; b < 512; ++b) if (p.brand_bit(b)) bits += ' ' + std::to_string(b);
        out.push_back("brand" + bits);
        return out;
    }
};

const missions::Mission* next_mission(const Session& s, const std::string& order, std::mt19937& rng) {
    if (const auto id = s.career->pending_auto_signup()) { // the story puts the player at this one's poster
        const auto* m = s.data.catalog.find(*id);
        s.career->consume_auto_signup();
        if (m && s.offered(*m)) return m;
    }
    std::vector<const missions::Mission*> offered;
    for (const auto& m : s.data.catalog.missions) if (s.offered(m)) offered.push_back(&m);
    if (offered.empty()) return nullptr;
    if (order == "catalogue") return offered.front();
    if (order == "reverse") return offered.back();
    return offered[rng() % offered.size()];
}

// Every challenge's payments against its records: Owned pays the first block once, Killed the second once more, nothing else ever.
int check_rewards(const Data& data, const std::filesystem::path& dir) {
    constexpr std::uint64_t kBlocks[2] = {0x047ED7FFBB024AB8ull, 0x67699C4B88712759ull}, kType = 0x02B828CCDB4785E4ull, kParent = 0x9233A3E52805D3FCull;
    const auto be32 = [](std::span<const std::uint8_t> s, std::size_t at) { return at + 4 <= s.size() ? std::uint32_t(s[at]) << 24 | std::uint32_t(s[at + 1]) << 16 | std::uint32_t(s[at + 2]) << 8 | s[at + 3] : 0u; };
    const auto be64 = [&](std::span<const std::uint8_t> s, std::size_t at) { return std::uint64_t(be32(s, at)) << 32 | be32(s, at + 4); };
    struct Block { std::uint32_t cash{}, sales{}, items{}; };
    using Counters = std::array<std::uint64_t, 6>;
    std::ostringstream chatter;
    auto* out = std::cout.rdbuf(chatter.rdbuf());
    RetailCareer career(data.db, {}), loaded(data.db, {});
    std::cout.rdbuf(out);
    auto& p = career.progression();
    const auto fresh = [](challenge::Progression& q) {
        q.challenge_status.clear(); q.active_challenges.clear(); q.new_challenges.clear(); q.active_actions.clear(); q.flagged_actions.clear();
        q.rewards = {}; q.unlocks.clear(); q.tracker = {};
    };
    std::map<std::string, std::vector<std::string>> lots; // lot -> the type 42 activities it lists
    std::size_t challenges = 0, paying = 0, parents = 0;
    std::uint64_t total_sales = 0, total_cash = 0;
    int bad = 0;
    const auto wrong = [&](const std::string& id, const std::string& what) { if (++bad <= 40) std::cout << "REWARDS " << id << ": " << what << '\n'; };
    const auto text = [](const Counters& c) { return "sales " + std::to_string(c[0]) + '+' + std::to_string(c[1]) + " cash " + std::to_string(c[4]) + '/' + std::to_string(c[5]); };
    // the save after `id`, read back: the same tier and the same totals
    const auto saved = [&](const std::string& id) {
        skate3::io::remove_all(dir);
        skate3::io::create_directories(dir);
        assets::ProfileSave save;
        save.open(dir);
        viewer::host::store_career(career, save);
        fresh(loaded.progression());
        viewer::host::load_career(loaded, save);
        if (loaded.progression().rewards != p.rewards) wrong(id, "the save holds " + text(loaded.progression().rewards) + ", the career " + text(p.rewards));
        if (loaded.progression().challenge_status != p.challenge_status) wrong(id, "the save holds another standing");
    };
    for (const auto& id : challenge::challenge_ids(data.db)) {
        const auto records = challenge::find_challenge(data.db, id);
        if (!records || !records->global_data) continue;
        ++challenges;
        Block want[2];
        for (int i = 0; i < 2; ++i)
            if (const auto* v = data.db.field(records->global_data, kBlocks[i]); v && !v->array && v->raw.size() >= 16) {
                want[i] = {be32(v->raw, 0), be32(v->raw, 4), 0};
                const auto refs = be32(v->raw, 8), count = be32(v->raw, 12);
                for (std::uint32_t n = 0; n < count && refs + 24ull * (n + 1) <= v->heap.size(); ++n) want[i].items += be64(v->heap, refs + 24u * n + 8) != 0;
            }
        paying += want[0].sales || want[0].cash || want[1].sales || want[1].cash;
        total_sales += want[0].sales + want[1].sales;
        total_cash += want[0].cash + want[1].cash;
        const auto* type = data.db.field(records->global_data, kType);
        const auto* parent = data.db.field(records->global_data, kParent);
        const bool activity = type && !type->array && type->as_u32() == 42 && parent && !parent->array && parent->raw.size() >= 16;
        // (a lot's own payment is checked below: here the lot counts as done, so an activity pays for itself only)
        const auto step = [&](int kind, const Block& expected, const char* what) {
            const Counters before = p.rewards;
            const auto paid = p.complete_challenge(id, kind);
            Counters got{};
            for (std::size_t i = 0; i < 6; ++i) got[i] = p.rewards[i] - before[i];
            if (paid.cash != expected.cash || paid.board_sales != expected.sales || paid.rewards.size() != expected.items || got[4] != expected.cash || got[5] != expected.cash || got[0] + got[1] != expected.sales)
                wrong(id, std::string(what) + " paid " + text(got) + " and " + std::to_string(paid.rewards.size()) + " unlock(s), its record says sales " + std::to_string(expected.sales) + " cash " + std::to_string(expected.cash) + ' ' + std::to_string(expected.items) + " unlock(s)");
        };
        const auto start = [&] {
            fresh(p);
            if (activity) p.challenge_status[be64(parent->raw, parent->raw.size() >= 24 ? 8 : 0)] = 0;
        };
        const Block nothing, both{want[0].cash + want[1].cash, want[0].sales + want[1].sales, want[0].items + want[1].items};
        start();
        step(0, nothing, "abandoned");
        step(1, want[0], "Owned");
        step(1, nothing, "Owned again");
        step(2, want[1], "Owned to Killed");
        step(2, nothing, "Killed again");
        step(1, nothing, "Owned after Killed");
        if (p.status(assets::attrib_hash64(id)) != 1) wrong(id, "an Owned replay took the Killed standing away");
        if (activity) continue; // (its save would hold the lot as done without its payment)
        saved(id);
        start();
        step(2, both, "Killed at once");
    }
    for (const auto& m : data.catalog.missions) { // an Own the Lot: paid as Owned with its last activity, and only then
        if (m.lot_activity_keys.empty()) continue;
        ++parents;
        fresh(p);
        const auto lot = assets::attrib_hash64(m.id);
        const auto pays = p.reward_preview(m.id);
        std::uint64_t sales = 0, cash = 0;
        for (std::size_t i = 0; i < m.lot_activity_keys.size(); ++i) {
            if (p.status(lot) != p.kNotCompleted) wrong(m.id, "completed before its last activity");
            const auto* activity = [&]() -> const missions::Mission* { for (const auto& a : data.catalog.missions) if (assets::attrib_hash64(a.id) == m.lot_activity_keys[i]) return &a; return nullptr; }();
            if (!activity) { wrong(m.id, "lists an activity the catalogue does not hold"); break; }
            const auto own = p.reward_preview(activity->id);
            sales += own.owned;
            cash += own.owned_cash;
            p.complete_challenge(activity->id, 1);
        }
        if (p.status(lot) != 0) { wrong(m.id, "not completed by its " + std::to_string(m.lot_activity_keys.size()) + " activities"); continue; }
        if (p.rewards[0] != sales + pays.owned || p.rewards[4] != cash + pays.owned_cash) wrong(m.id, "all activities paid " + text(p.rewards) + ", the records say sales " + std::to_string(sales + pays.owned) + " cash " + std::to_string(cash + pays.owned_cash));
        saved(m.id);
    }
    std::error_code ignored;
    skate3::io::remove_all(dir, ignored);
    std::cout << "REWARDS " << challenges << " challenges, " << paying << " pay something (all blocks together: board sales " << total_sales << ", cash " << total_cash << "), " << parents << " lots; wrong: " << bad << '\n';
    return bad ? 1 : 0;
}

int differences(const std::vector<std::string>& expected, const std::vector<std::string>& got, const std::string& what, int limit = 12) {
    const std::multiset<std::string> a(expected.begin(), expected.end()), b(got.begin(), got.end());
    int n = 0;
    const auto side = [&](const auto& x, const auto& y, const char* text) {
        std::vector<std::string> only;
        std::set_difference(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(only));
        for (const auto& line : only) if (++n <= limit) std::cout << "  " << text << " (" << what << "): " << line.substr(0, 220) << '\n';
    };
    side(a, b, "lost");
    side(b, a, "added");
    return n;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc < 2) { std::cerr << "usage: skate3_career_walk <game data folder> [--no-dlc] [--killed] [--yes] [--order catalogue|reverse|N] [--reload N] [--list] | --rewards\n"; return 2; }
    bool no_dlc = false, killed = false, yes = false, list = false, rewards = false;
    int reload = 0;
    std::string order = "catalogue";
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--no-dlc") no_dlc = true;
        else if (arg == "--killed") killed = true;
        else if (arg == "--yes") yes = true;
        else if (arg == "--list") list = true;
        else if (arg == "--rewards") rewards = true;
        else if (arg == "--reload" && i + 1 < argc) reload = std::atoi(argv[++i]);
        else if (arg == "--order" && i + 1 < argc) order = argv[++i];
    }
    const Data data(argv[1], no_dlc);
    const auto temp = std::filesystem::temp_directory_path() / ("skate3_career_walk_" + std::to_string(std::random_device{}()));
    if (rewards) return check_rewards(data, temp);
    int bad = 0;

    std::unique_ptr<Session> session, twin; // the twin saves and loads
    std::string log;
    { Quiet quiet; session = std::make_unique<Session>(data, temp / "a", yes); if (reload) { twin = std::make_unique<Session>(data, temp / "b", yes); twin->quits = true; } log = quiet.text.str(); }
    std::mt19937 rng(static_cast<unsigned>(std::strtoul(order.c_str(), nullptr, 10)));
    std::set<std::string> refused;
    std::size_t played = 0, fired = 0, seen = 0, loads = 0;
    const auto report = [&](const std::string& step) {
        auto& p = session->career->progression();
        if (list) {
            std::cout << step << " | sales " << p.rewards[0] + p.rewards[1] + p.rewards[2] + p.rewards[3] << " | fired";
            for (std::size_t i = fired; i < p.fired_log.size(); ++i) std::cout << ' ' << p.fired_log[i];
            std::cout << " | shown";
            for (std::size_t i = seen; i < session->shown.size(); ++i) std::cout << " [" << session->shown[i] << ']';
            std::cout << '\n';
        }
        fired = p.fired_log.size();
        seen = session->shown.size();
    };
    { Quiet quiet; session->present(); if (twin) twin->present(); }
    report("start");
    for (;;) {
        const missions::Mission* m;
        std::string problem;
        {
            Quiet quiet;
            m = next_mission(*session, order, rng);
            while (m && refused.contains(m->id)) { // (it stays offered: look past it)
                m = nullptr;
                for (const auto& other : data.catalog.missions) if (session->offered(other) && !refused.contains(other.id)) { m = &other; break; }
            }
            if (m) problem = session->play(*m, killed);
            log += quiet.text.str();
        }
        if (!m) break;
        ++played;
        if (!problem.empty()) { refused.insert(m->id); ++bad; std::cout << "WALK " << m->id << " offered but " << problem << '\n'; }
        report(std::to_string(played) + ' ' + m->id);
        if (twin && problem.empty()) {
            { Quiet quiet; twin->career->consume_auto_signup(); (void)twin->play(*m, killed); }
            if (played % static_cast<std::size_t>(reload) == 0) { Quiet quiet; twin->load(); ++loads; }
            if (const auto n = differences(session->state(), twin->state(), "after " + m->id)) { bad += n; std::cout << "WALK the saved and loaded career differs in " << n << " place(s) after " << played << " challenge(s), " << loads << " load(s)\n"; break; }
        }
    }
    if (twin && differences(session->shown, twin->shown, "presentations")) ++bad;

    // What the career has and never offered / fired.
    auto& p = session->career->progression();
    const auto tell = [](const std::string& what, const std::vector<std::string>& names) {
        std::cout << "WALK " << what << ": " << names.size() << '\n';
        for (const auto& name : names) std::cout << "  " << name << '\n';
    };
    std::vector<std::string> never, pending;
    for (const auto& m : data.catalog.missions) if (session->playable(m) && !session->career->completed(m.id)) never.push_back(m.id + " (" + m.family + ')');
    const std::set<std::string> fired_names(p.fired_log.begin(), p.fired_log.end());
    for (const auto& [key, name] : session->career->names().action) if (!fired_names.contains(name)) pending.push_back(name + (std::find(p.active_actions.begin(), p.active_actions.end(), key) != p.active_actions.end() ? " (pending)" : " (never activated)"));
    std::sort(pending.begin(), pending.end());
    for (const char* last : {"milestone_final_complete", "stadium_contest_complete"})
        if (!fired_names.contains(last)) { ++bad; std::cout << "WALK the story does not reach its end: " << last << " never fired\n"; }
    std::size_t errors = 0;
    for (auto at = log.find("CHALLENGE_LUA"); at != std::string::npos; at = log.find("CHALLENGE_LUA", at + 1))
        if (++errors <= 10) std::cout << "WALK script error " << log.substr(at, log.find('\n', at) - at) << '\n';
    tell("never offered", never);
    tell("actions that never fired", pending);
    tell("natives a graph called that are not bound", p.runtime().missing_natives());
    std::map<std::string, std::size_t> kinds;
    for (const auto& item : session->shown) ++kinds[item.starts_with("nis:") ? "cutscene" : item.starts_with("mapt:") ? "map tutorial" : item.substr(0, item.find(' ')) == item ? "movie" : item.substr(0, item.find(' '))];
    std::cout << "WALK end: played " << played << ", completed " << std::count_if(p.challenge_status.begin(), p.challenge_status.end(), [](const auto& s) { return s.second != 2; }) << ", actions fired " << p.fired_log.size()
              << ", board sales " << p.rewards[0] << '+' << p.rewards[1] << ", cash " << p.rewards[4] << ", unlocks " << p.unlocks.size() << ", team " << p.teammates << ", script errors " << errors << ", loads " << loads << ", quit at a popup " << (twin ? twin->quit : 0) << "; shown:";
    for (const auto& [kind, n] : kinds) std::cout << ' ' << kind << ' ' << n;
    std::cout << '\n';
    twin.reset();
    session.reset();
    std::error_code ignored;
    skate3::io::remove_all(temp, ignored);
    return bad || errors ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << "WALK error: " << error.what() << '\n';
    return 1;
}
