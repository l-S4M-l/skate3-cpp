// SPDX-License-Identifier: GPL-3.0-only
// Film and photo challenges, headless: does the game supply everything their objective scripts ask for, and can they be completed
// by play? No file is written.
//
//   skate3_film_photo_check <game data folder> <default.xex> <TU3 update>          the coverage check: every native, trick name,
//        trick group and trigger volume the scripts of every film and photo name; exit 1 when the port does not supply one
//   ... --scripts [challenge id]            print the scripts (the user's own retail text)
//   ... --play <challenge id> STEP...       play the challenge from scripted tricks on its retail state graph, nothing forced
//        [--expect owned|killed]            steps: wait:TICKS marker in:VOLUME out begin trick:NAME grind:NAME manual:NAME air:DEGREES
//                                           land:POINTS bail edge:GUID camera bumpers (VOLUME: a part of its name; NAME: a scoring_trick collection)
//   ... --play-all [challenge id]           a tireless player tries every film and photo; prints how each ended and the steps used
#include "../../viewer/examples/challenge_bridge.hpp"
#include "retail_tu3.hpp"
#include "scoring_retail.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace skate3;

namespace {
bool film_or_photo(const missions::Mission& m) { return m.family.find("films") != std::string::npos || m.family.find("photos") != std::string::npos; }

// Every script an objective runs: its predicate, its hints and its failures.
std::vector<const std::string*> sources(const missions::Objective& o) {
    std::vector<const std::string*> out{&o.source};
    for (const auto& h : o.hints) out.push_back(&h.source);
    for (const auto& f : o.failures) out.push_back(&f.source);
    return out;
}
std::vector<std::uint32_t> used_objectives(const missions::Mission& m) {
    std::set<std::uint32_t> all(m.owned_objectives.begin(), m.owned_objectives.end());
    for (const auto& g : m.killed_it_groups) all.insert(g.objectives.begin(), g.objectives.end());
    return {all.begin(), all.end()};
}
std::string without_comments(std::string source) {
    for (std::size_t at; (at = source.find("--")) != std::string::npos;) {
        const bool block = source.compare(at, 4, "--[[") == 0;
        const auto end = source.find(block ? "]]" : "\n", at);
        source.erase(at, end == std::string::npos ? end : end - at + (block ? 2 : 0));
    }
    return source;
}
// "Module.Function(arguments)" as written, with what is not a literal (vars.X, a local) replaced by 0.
struct Call { std::string native, text; std::vector<std::string> strings; };
std::vector<Call> calls(const std::string& source) {
    static const std::regex call(R"(\b([A-Z]\w+\.[A-Z]\w+)\s*\(([^()]*)\))"), literal(R"("([^"]*)\"|'([^']*)')");
    static const std::regex value(R"(^\s*("[^"]*"|'[^']*'|-?[0-9.]+|true|false|[A-Z]\w+\.e[\w.]+)\s*$)");
    std::vector<Call> out;
    const auto text = without_comments(source);
    for (std::sregex_iterator it(text.begin(), text.end(), call), end; it != end; ++it) {
        Call c{(*it)[1].str(), (*it)[1].str() + "(", {}};
        std::istringstream arguments((*it)[2].str());
        bool first = true;
        for (std::string a; std::getline(arguments, a, ','); first = false) c.text += (first ? "" : ",") + (std::regex_match(a, value) ? a : std::string("0"));
        c.text += ")";
        const std::string list = (*it)[2].str();
        for (std::sregex_iterator s(list.begin(), list.end(), literal); s != end; ++s) c.strings.push_back((*s)[1].matched ? (*s)[1].str() : (*s)[2].str());
        out.push_back(std::move(c));
    }
    return out;
}

struct Game {
    const assets::ChallengeDb& db;
    const missions::Catalog& catalog;
    const viewer::RetailScoring& scoring;
    const assets::ScoringVault& vault;
    std::vector<std::string> tricks; // the names the scorer can report (gScorableInfo entries with a scoring_trick record)
};

// ---------------------------------------------------------------- the coverage check
int coverage(const Game& game, bool list) {
    std::map<std::string, std::set<std::string>> gaps;  // what -> challenges
    std::map<std::string, std::set<std::string>> notes; // asked for, but not in the retail data either: TU3 answers false too
    std::map<std::string, std::size_t> natives;
    std::set<std::string> names, groups;
    std::size_t challenges = 0, objectives = 0, scripts = 0;
    for (const auto& m : game.catalog.missions) {
        if (!film_or_photo(m)) continue;
        ++challenges;
        std::set<std::string> asked;
        for (const auto index : used_objectives(m)) {
            const auto& o = m.objectives[index];
            ++objectives;
            if (o.label_hint.find('{') != std::string::npos) gaps["label with an unfilled field: " + o.label_hint].insert(m.id);
            for (const auto* source : sources(o)) {
                ++scripts;
                for (auto& c : calls(*source)) {
                    ++natives[c.native];
                    asked.insert(c.text);
                    if (!c.native.starts_with("Tricks.")) continue;
                    for (const auto& name : c.strings) {
                        if (c.native.find("Group") != std::string::npos) {
                            groups.insert(name);
                            if (!game.vault.trick_groups.contains(name)) notes["no such trick group in the retail data: " + name].insert(m.id);
                            else if (std::none_of(game.tricks.begin(), game.tricks.end(), [&](const auto& t) { return game.scoring.trick_groups.of(t).contains(name); }))
                                gaps["trick group no trick of the game belongs to: " + name].insert(m.id);
                        } else {
                            names.insert(name);
                            if (std::find(game.tricks.begin(), game.tricks.end(), name) == game.tricks.end()) gaps["trick name the scorer never reports: " + name].insert(m.id);
                        }
                    }
                }
            }
        }
        // Each call on its own (no branch of the script hides it), on the frame the game's own host fills from one scoring tick.
        missions::Catalog one;
        one.format_version = game.catalog.format_version;
        one.missions = {m};
        auto& probe = one.missions.front();
        probe.objectives.clear();
        probe.owned_objectives.clear();
        probe.killed_it_groups.clear();
        for (const auto& text : asked) {
            missions::Objective o;
            o.id = o.name = text;
            // Flow.* indices count the objectives of the script's own group; there are more probes than any group has
            o.source = "local answer = " + text + " return false";
            probe.owned_objectives.push_back(static_cast<std::uint32_t>(probe.objectives.size()));
            probe.objectives.push_back(std::move(o));
        }
        std::ostringstream quiet;
        auto* const out = std::cout.rdbuf(quiet.rdbuf());
        try {
            viewer::host::MissionHost host(one, std::filesystem::path{}, m.id, m.district, true, false);
            host.restart(m.id);
            viewer::host::GameplayTelemetry t;
            t.tick = 1;
            t.on_ground = true;
            t.wipeout_over = false;
            host.step(m.start ? missions::Point{(*m.start)[12], (*m.start)[13], (*m.start)[14]} : missions::Point{}, 1, &t);
            if (host.predicate_results().size() != asked.size()) gaps["the challenge's scripts were not evaluated"].insert(m.id);
            for (const auto& r : host.predicate_results()) {
                if (r.error.empty()) continue;
                // photo_ind_01, a test challenge, has no volumes in the retail archives
                (m.volumes.empty() && r.objective.starts_with("ObjectiveTrigger.") ? notes : gaps)[r.objective + ": " + r.error].insert(m.id);
            }
        } catch (const std::exception& e) {
            gaps[std::string("error: ") + e.what()].insert(m.id);
        }
        std::cout.rdbuf(out);
    }
    if (list) {
        for (const auto& [name, count] : natives) std::cout << "FILM_PHOTO native " << name << " x" << count << '\n';
        for (const auto& name : names) std::cout << "FILM_PHOTO trick " << name << '\n';
        for (const auto& name : groups) {
            std::cout << "FILM_PHOTO group " << name << ':';
            for (const auto& t : game.tricks) if (game.scoring.trick_groups.of(t).contains(name)) std::cout << ' ' << t;
            std::cout << '\n';
        }
    }
    for (const auto* found : {&notes, &gaps})
        for (const auto& [what, where] : *found) {
            std::cout << "FILM_PHOTO " << (found == &gaps ? "GAP " : "note ") << what << " (";
            for (const auto& id : where) std::cout << (id == *where.begin() ? "" : " ") << id;
            std::cout << ")\n";
        }
    std::cout << "FILM_PHOTO coverage: challenges=" << challenges << " objectives=" << objectives << " scripts=" << scripts << " natives=" << natives.size() << " trick names=" << names.size()
              << " trick groups=" << groups.size() << " gaps=" << gaps.size() << std::endl;
    return gaps.empty() && challenges ? 0 : 1;
}

// ---------------------------------------------------------------- the scripted player
class Player {
public:
    Player(const Game& game, const missions::Mission& m)
        : game_(game), mission_(m), host_(game.catalog, std::filesystem::path{}, m.id, m.district, true, false), bridge_(game.db, game.catalog, host_, false) {
        try {
            host_.map_signup(m.id);
            if (!host_.accept_selected()) throw std::runtime_error("the sign-up did not accept");
        } catch (const std::exception&) {
            if (!host_.restart(m.id)) throw;
        }
        if (m.start) at_ = {(*m.start)[12], (*m.start)[13], (*m.start)[14]};
        start_ = at_;
        t_.on_ground = true;
        for (int i = 0; i < 1800 && !playing(); ++i) tick();
    }
    bool playing() { return host_.objective_runtime() && bridge_.running() && !bridge_.pinned(0) && !finished_ && !answer_at_; }
    std::optional<int> finished() const { return finished_; }
    std::string state() const { return bridge_.state(); }
    const std::vector<std::string>* listed() const { return bridge_.film_tricks(); }
    const missions::ObjectiveRuntime* objectives() { return host_.objective_runtime(); }
    void step(const std::string& text) {
        const auto colon = text.find(':');
        const auto verb = text.substr(0, colon), argument = colon == std::string::npos ? std::string() : text.substr(colon + 1);
        if (verb == "wait") tick(std::atoi(argument.c_str()));
        else if (verb == "marker") { host_.note_session_marker_used(); tick(70); } // the graph resets the objectives a second later
        else if (verb == "camera") { host_.place_photographer(at_, 0.f); tick(2); } // Anywhere photos: placed, then taken from 3 m
        else if (verb == "bumpers") {
            at_[0] += 3.f;
            host_.set_bumpers(true, true);
            tick(2);
            host_.set_bumpers(false, false);
        }
        else if (verb == "out") { at_ = {start_[0], start_[1] - 500.f, start_[2]}; tick(2); }
        else if (verb == "in") {
            const missions::Volume* volume = nullptr;
            for (const auto& v : mission_.volumes) if (!volume && v.supported && (v.name.find(argument) != std::string::npos || std::to_string(v.id) == argument)) volume = &v;
            if (!volume) throw std::runtime_error("no volume named " + argument);
            // the point of the volume that lies in the fewest others (film_indu_04 forbids one that overlaps the ones it wants)
            std::ptrdiff_t fewest = -1;
            for (const float a : {0.f, .9f, -.9f}) for (const float b : {0.f, .9f, -.9f}) for (const float c : {0.f, .9f, -.9f}) {
                missions::Point p = volume->center;
                for (std::size_t i = 0; i < 3; ++i) p[i] += volume->axes[0][i] * volume->half[0] * a + volume->axes[1][i] * volume->half[1] * b + volume->axes[2][i] * volume->half[2] * c;
                const auto in = std::count_if(mission_.volumes.begin(), mission_.volumes.end(), [&](const auto& v) { return v.supported && v.overlaps(p, p, .3f, .5f, 1.5f); });
                if (fewest < 0 || in < fewest) { fewest = in; at_ = p; }
            }
            tick(2);
        } else if (verb == "edge") { // the object the next grinds are on
            viewer::host::MissionWorldView view;
            const auto id = std::strtoull(argument.c_str(), nullptr, 10);
            if (id) view.grind_guids = {id, id};
            host_.set_world_view(view);
        } else if (verb == "begin") { t_.in_sequence = true; tick(2); }
        else if (verb == "trick" || verb == "grind" || verb == "manual") {
            const std::set<std::string>& groups = game_.scoring.trick_groups.of(argument);
            if (std::find(game_.tricks.begin(), game_.tricks.end(), argument) == game_.tricks.end()) throw std::runtime_error("no such trick: " + argument);
            t_.in_sequence = true;
            t_.begun_tricks = {argument};
            ++line_tricks_;
            t_.begun_trick_groups = groups;
            (verb == "grind" ? t_.grinding : verb == "manual" ? t_.manualing : t_.in_air) = true;
            t_.on_ground = verb == "manual";
            t_.nose_manual = verb == "manual" && argument.find("nose") != std::string::npos;
            tick();
            t_.begun_tricks.clear();
            t_.begun_trick_groups.clear();
            for (int i = 1; i <= 10; ++i) {
                if (verb == "grind") t_.grind_length = i * .5f;
                if (verb == "manual") { t_.manual_length = i * .5f; t_.manual_time = i * .1f; }
                tick();
            }
            if (verb == "grind") t_.grind_finished_length = 5.f;
            t_.completed_tricks = {argument};
            t_.completed_trick_groups = {groups};
            t_.grinding = t_.manualing = t_.in_air = t_.nose_manual = false;
            t_.on_ground = true;
            t_.grind_length = t_.manual_length = t_.manual_time = 0.f;
            tick();
            t_.completed_tricks.clear();
            t_.completed_trick_groups.clear();
            t_.grind_finished_length.reset();
            tick();
        } else if (verb == "air") {
            t_.in_sequence = t_.in_air = true;
            t_.on_ground = false;
            for (int i = 1; i <= 10; ++i) { t_.current_spin_degrees = static_cast<float>(std::atof(argument.c_str())) * i * .1f; tick(); }
            t_.air_finished = t_.on_ground = true;
            t_.in_air = false;
            t_.air_spin_degrees = t_.current_spin_degrees;
            t_.air_height = 2.f;
            tick();
            t_.air_finished = false;
            t_.current_spin_degrees = 0.f;
            tick();
        } else if (verb == "land") {
            t_.in_sequence = false;
            t_.sequence_ended = t_.sequence_completed = true;
            t_.sequence_tricks = line_tricks_;
            t_.sequence_points = static_cast<float>(std::atof(argument.c_str()));
            tick();
            t_.sequence_ended = t_.sequence_completed = false;
            t_.sequence_tricks = line_tricks_ = 0;
            t_.sequence_points.reset();
            tick(2);
        } else if (verb == "bail") {
            t_.sequence_ended = t_.sequence_wiped = t_.in_sequence; // a bail ends the line too, without a landing
            t_.in_sequence = false;
            t_.wiping_out = true;
            tick();
            t_.sequence_ended = t_.sequence_wiped = false;
            line_tricks_ = 0;
            tick(29);
            t_.wiping_out = false;
            tick(100); // the graph resets the objectives 1.5 s after a bail
        } else throw std::runtime_error("unknown step: " + text);
    }
    // The challenge's own end: the result screens and the end dialog, answered with Continue.
    void end() { for (int i = 0; i < 3600 && !finished_ && bridge_.running(); ++i) tick(); }

private:
    void tick(int count = 1) {
        for (; count > 0; --count) {
            t_.tick = static_cast<std::uint64_t>(++frame_);
            if (answer_at_ == frame_) bridge_.end_choice(viewer::host::ChallengeBridge::Choice::continue_);
            host_.step(at_, t_.tick, &t_);
            bridge_.advance(1.f / 60.f);
            while (bridge_.take_central()) {}
            if (bridge_.take_end_dialog()) answer_at_ = frame_ + 30;
            if (const auto type = bridge_.take_finished()) finished_ = type;
        }
    }
    const Game& game_;
    const missions::Mission& mission_;
    viewer::host::MissionHost host_;
    viewer::host::ChallengeBridge bridge_;
    viewer::host::GameplayTelemetry t_;
    missions::Point at_{}, start_{};
    int frame_ = 0, answer_at_ = 0, line_tricks_ = 0;
    std::optional<int> finished_;
};
std::string outcome(const Player& player) { return !player.finished() ? "running" : *player.finished() == 2 ? "killed" : *player.finished() == 1 ? "owned" : "abandoned"; }

int play(const Game& game, const std::string& id, const std::vector<std::string>& steps, const std::string& expect) {
    const auto* mission = game.catalog.find(id);
    if (!mission) throw std::runtime_error("no challenge " + id);
    Player player(game, *mission);
    for (const auto& s : steps) {
        player.step(s);
        std::cout << "FILM_PHOTO " << s << " ->";
        if (const auto* o = player.objectives())
            for (const auto index : used_objectives(*mission)) std::cout << ' ' << mission->objectives[index].name << '=' << static_cast<int>(o->status(index));
        std::cout << " state=" << player.state();
        if (const auto* list = player.listed()) { // the unique tricks in the film's column
            std::cout << " list=";
            for (const auto& t : *list) std::cout << (&t == &list->front() ? "" : ",") << t;
        }
        std::cout << '\n';
    }
    player.end();
    std::cout << "FILM_PHOTO end: " << id << " outcome=" << outcome(player) << " state=" << player.state() << std::endl;
    return expect.empty() || expect == outcome(player) ? 0 : 1;
}

// One attempt at an objective: a sequence through its volumes in some order with the tricks it names, landed. No session marker in
// between: a marker starts a whole film over (ResetObjectivesOnPlayerUseSessionMarker is set in every career film and photo).
std::vector<std::string> attempt(const Game& game, const missions::Objective& o, int number) {
    std::vector<std::string> volumes, tricks, edges;
    std::string all;
    for (const auto* source : sources(o)) all += *source + "\n";
    std::set<std::string> groups;
    for (const auto& c : calls(all)) {
        if (c.native == "ObjectiveTrigger.IsInVolume" || c.native == "ObjectiveTrigger.EnteredVolume") {
            const bool id = !c.strings.empty() && c.strings[0].find_first_not_of("0123456789") == std::string::npos; // (an id without quotes is no volume)
            if (id && std::find(volumes.begin(), volumes.end(), c.strings[0]) == volumes.end()) volumes.push_back(c.strings[0]);
        } else if (c.native == "Grind.IsGrindingGUID") edges = c.strings;
        else if (c.native.starts_with("Tricks.") && c.native.find("Group") == std::string::npos) { for (const auto& s : c.strings) tricks.push_back(s); }
        else if (c.native.starts_with("Tricks.")) groups.insert(c.strings.begin(), c.strings.end());
    }
    if (all.find("AnywherePhoto.") != std::string::npos) return {"camera", "bumpers"};
    const auto pick = [&](const std::string& group) {
        std::vector<std::string> members;
        for (const auto& t : game.tricks) if (game.scoring.trick_groups.of(t).contains(group)) members.push_back(t);
        return members.empty() ? std::string() : members[static_cast<std::size_t>(number) % members.size()];
    };
    for (const auto& g : groups) if (const auto t = pick(g); !t.empty()) tricks.push_back(t);
    // which volumes, and in which order: up to three in every order; more as written, reversed, each alone, and in pairs
    std::vector<std::vector<std::string>> routes;
    if (volumes.size() <= 3) {
        auto order = volumes;
        std::sort(order.begin(), order.end());
        do routes.push_back(order); while (std::next_permutation(order.begin(), order.end()));
    } else {
        routes = {volumes, {volumes.rbegin(), volumes.rend()}};
        for (const auto& v : volumes) routes.push_back({v});
        for (const auto& v : volumes) for (const auto& w : volumes) routes.push_back({v, w});
    }
    auto route = routes[static_cast<std::size_t>(number / 2) % routes.size()];
    // every second time only a flip: some scripts forbid the grind or the manual they name
    const bool plain = number % 2 == 1 || tricks.empty();
    if (plain) tricks = {number % 4 == 1 ? "kickflip" : pick("multi_trick")};
    std::vector<std::string> steps{"out", "begin"};
    if (route.empty()) route = {""};
    const auto asks = [&](const char* module) { return number % 2 == 0 && all.find(module) != std::string::npos; };
    for (const auto& e : edges) steps.push_back("edge:" + e);
    for (const auto& v : route) {
        if (!v.empty()) steps.push_back("in:" + v);
        if (asks("ObjectiveAir.")) { steps.push_back("air:360"); steps.push_back("air:720"); }
        for (const auto& t : tricks) steps.push_back((game.scoring.trick_groups.of(t).contains("grinds") ? "grind:" : game.scoring.trick_groups.of(t).contains("manual_group") ? "manual:" : "trick:") + t);
        if (asks("Grind.")) steps.push_back("grind:" + pick("grinds"));
        if (asks("Manual.")) { steps.push_back("manual:nosemanual"); steps.push_back("manual:tailmanual"); }
    }
    if (!edges.empty()) steps.push_back("edge:0");
    steps.push_back("land:20000");
    return steps;
}
int play_all(const Game& game, const std::string& only) {
    std::map<std::string, std::size_t> outcomes;
    std::size_t total = 0;
    auto* const out = std::cout.rdbuf();
    for (const auto& m : game.catalog.missions) {
        if (only.empty() ? !film_or_photo(m) : m.id != only) continue;
        std::ostringstream quiet;
        std::cout.rdbuf(quiet.rdbuf());
        std::string how, open;
        int attempts = 0;
        try {
            Player player(game, m);
            for (int number = 0; number < 200 && player.playing(); ++number)
                for (const auto index : m.owned_objectives) {
                    if (!player.playing() || player.objectives()->status(index) == missions::ObjectiveStatus::complete) continue;
                    ++attempts;
                    for (const auto& s : attempt(game, m.objectives[index], number)) if (player.playing()) player.step(s);
                    if (player.playing()) player.step("wait:60");
                }
            if (const auto* o = player.objectives(); o && player.playing())
                for (const auto index : m.owned_objectives)
                    if (o->status(index) != missions::ObjectiveStatus::complete) open += " [" + m.objectives[index].name + "=" + std::to_string(static_cast<int>(o->status(index))) + " " + m.objectives[index].label_hint + "]";
            if (!player.playing()) player.end();
            how = outcome(player);
        } catch (const std::exception& e) {
            how = std::string("error: ") + e.what();
        }
        std::cout.rdbuf(out);
        ++total;
        ++outcomes[how.starts_with("error") ? "error" : how];
        std::cout << "FILM_PHOTO " << m.id << ' ' << how << " after " << attempts << " attempts" << (open.empty() ? "" : ", open:" + open) << std::endl;
    }
    std::cout << "FILM_PHOTO played: challenges=" << total;
    for (const auto& [name, count] : outcomes) std::cout << ' ' << name << '=' << count;
    std::cout << std::endl;
    return total && outcomes["owned"] + outcomes["killed"] == total ? 0 : 1;
}

int print_scripts(const missions::Catalog& catalog, const std::string& only) {
    for (const auto& m : catalog.missions) {
        if (only.empty() ? !film_or_photo(m) : m.id != only) continue;
        std::cout << "==== " << m.id << " family=" << m.family << " district=" << m.district << " title=" << m.title << " flow=" << m.flow_type << "/" << m.flow_count << " type=" << m.challenge_type << '\n';
        const auto group = [&](const char* name, const std::vector<std::uint32_t>& list, std::uint32_t points) {
            std::cout << "  -- " << name << " points=" << points << '\n';
            for (const auto index : list) {
                const auto& o = m.objectives[index];
                std::cout << "  * " << o.name << " | " << o.label_hint << " | mode=" << (o.trigger_activation_mode ? static_cast<int>(*o.trigger_activation_mode) : -1) << " hints_first=" << o.hints_first
                          << " hud=" << (o.display_in_hud ? static_cast<int>(*o.display_in_hud) : -1) << " checkbox=" << o.checkbox_row << " triggers=0x" << std::hex << o.evaluation_triggers.value_or(0) << std::dec << '\n' << o.source << '\n';
                for (const auto& e : o.activation_events) std::cout << "    activation event " << e.type << " '" << e.arg1 << "' '" << e.arg2 << "'\n";
                for (const auto& h : o.hints) {
                    std::cout << "    hint " << h.name << '\n' << h.source << '\n';
                    for (const auto& e : h.events) std::cout << "    hint event " << e.type << " '" << e.arg1 << "' '" << e.arg2 << "'\n";
                }
                for (const auto& f : o.failures) std::cout << "    failure " << f.name << " text=" << f.text << '\n' << f.source << '\n';
            }
        };
        group("owned", m.owned_objectives, m.owned_point_requirement);
        for (const auto& g : m.killed_it_groups) group("killed", g.objectives, g.point_requirement);
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc < 4) {
        std::cerr << "usage: skate3_film_photo_check <game data folder> <default.xex> <TU3 update> [--list | --scripts [id] | --play id STEP... [--expect owned|killed] | --play-all [id]]\n";
        return 2;
    }
    const std::filesystem::path data = argv[1];
    std::string mode, id, expect;
    std::vector<std::string> steps;
    for (int i = 4; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--expect" && i + 1 < argc) expect = argv[++i];
        else if (arg.starts_with("--")) mode = arg;
        else if (id.empty()) id = arg;
        else steps.push_back(arg);
    }
    const auto packs = assets::find_dlc_bigs();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);
    challenge::RetailCatalogOptions options;
    options.game_data = data;
    options.dlc_bigs = packs;
    const auto catalog = challenge::build_retail_catalog(db, options);
    if (mode == "--scripts") return print_scripts(catalog, id);
    viewer::RetailScoring scoring;
    viewer::load_retail_scoring(data / "big" / "db.big", {}, scoring, viewer::load_tu3_image(argv[2], argv[3]));
    if (!scoring.ready()) throw std::runtime_error("the retail scoring data is incomplete");
    const auto vault = assets::load_scoring_vault(data / "big" / "db.big");
    Game game{db, catalog, scoring, vault, {}};
    for (int trick = 0; trick < scoring.catalog.count(); ++trick)
        if (const auto* info = scoring.catalog.info(trick); info && scoring.tricks.find(info->name)) game.tricks.push_back(info->name);
    if (mode == "--play") return play(game, id, steps, expect);
    if (mode == "--play-all") return play_all(game, id);
    return coverage(game, mode == "--list");
} catch (const std::exception& error) {
    std::cerr << "FILM_PHOTO error: " << error.what() << '\n';
    return 1;
}
