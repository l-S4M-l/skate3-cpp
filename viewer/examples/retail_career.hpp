// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== (research/CAREER_STORY.md sections 9, 10) The career as TU3 runs it: challenge::Progression (the
// retail progression state graphs, actions and triggers, completion payments, the unlockables table, the team) for the whole
// session, in place of the packed missions::CareerProgression. The mission host of each scene asks it what is available /
// completed and reports completions (MissionHost::RetailCareer hooks); the save keeps using the snapshot form
// (viewer/examples/career_save.hpp), with the id names taken from the database instead of converted lists.
//
// To a graph its presentation events (cutscenes, movies, teleports, the map tutorial: `CAREER_EVENT`) end at once; the game
// shows them one after the other when the graphs are done (tail_pending).
#pragma once
#include "career_save.hpp"
#include "mission_host.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/challenge/progression.hpp"
#include <algorithm>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace skate3::viewer::host {

class RetailCareer final : public challenge::Host {
public:
    using Snapshot = missions::CareerProgression::Snapshot;
    struct Unlock { std::uint32_t category{}; std::string name; };

    RetailCareer(const assets::ChallengeDb& db, const std::vector<std::filesystem::path>& dlc_bigs) : db_(db), progression_(db, this) {
        progression_.log = [](std::string_view text) { std::cout << "CAREER " << text << std::endl; };
        const auto files = challenge::load_dlc_unlocks(progression_, dlc_bigs);
        time_is_money_ = std::any_of(dlc_bigs.begin(), dlc_bigs.end(), [](const auto& big) { return big.filename() == "unlockall_00000000.big"; });
        for (const auto& id : challenge::challenge_ids(db)) names_.challenge.emplace(assets::attrib_hash64(id), id);
        const auto action_class = assets::attrib_hash64("progression_action");
        for (const auto& info : db.vaults()) {
            if (info.path.find("/progressionbanks/") == std::string::npos) continue;
            const auto* vault = db.vault(info.path);
            if (!vault) continue;
            for (const auto& collection : vault->collections()) {
                if (collection.class_key != action_class) continue;
                const auto name = vault->name(collection.key);
                if (!name.empty() && !name.starts_with("Hash_") && name != "default") names_.action.emplace(collection.key, name);
            }
        }
        std::cout << "CAREER retail progression: " << names_.challenge.size() << " challenges, " << names_.action.size() << " actions, " << files << " DLC unlock files ("
                  << progression_.dlc_unlocks.size() << " unlocks)" << std::endl;
    }

    challenge::Progression& progression() { return progression_; }
    const CareerNames& names() const { return names_; }
    bool begun() const { return begun_; }
    bool restored = false; // the progression was filled from the save (career_profile.hpp load_career) before begin

    // The career of this session: the save's (`restored`), the one an older port build kept in its own file (`saved`: names only), or a
    // new one. Then TU3's load step: every persistent action that has not fired is activated (starting_action on a new career, each
    // pack's own starting action), the actions are evaluated, and the challenges the packs' unlock files name become active.
    void begin(const std::optional<Snapshot>& saved) {
        if (begun_) return;
        begun_ = true;
        if (saved) {
            for (const auto& name : saved->completed) progression_.challenge_status.emplace(progression_.key_of(name), 0);
            for (const auto& name : saved->available)
                if (!saved->completed.contains(name)) progression_.active_challenges.insert(progression_.key_of(name));
            for (const auto& name : saved->actions) progression_.active_actions.push_back(progression_.key_of(name));
            for (const auto& name : saved->fired) progression_.flagged_actions.push_back(progression_.key_of(name));
        }
        if (saved || restored) mend();
        const auto fired_before = progression_.fired_log.size();
        progression_.game_load();
        progression_.activate_unlocked_challenges();
        settle();
        std::cout << "CAREER " << (saved || restored ? "loaded" : "new career") << ": " << progression_.active_challenges.size() << " active challenges, " << completed_count() << " completed, "
                  << progression_.active_actions.size() << " pending actions; fired at load:";
        for (auto i = fired_before; i < progression_.fired_log.size(); ++i) std::cout << ' ' << progression_.fired_log[i];
        std::cout << std::endl;
    }

    // Once per presented frame: the progression graphs (one at a time, each until its `complete` state).
    void update() {
        if (begun_) progression_.update();
    }
    void settle(int frames = 600) {
        for (int i = 0; i < frames; ++i) {
            progression_.update();
            if (i > 2 && !progression_.busy()) break;
        }
    }

    bool completed(std::string_view id) const { return progression_.status(assets::attrib_hash64(id)) != challenge::Progression::kNotCompleted; }
    // The object dropper and the pause menu's skate.Park (827CE400): DIY Skate Park teaches them, and the store's CCF0003 gives them at once
    // (INFERRED: the pack that lifts the story's locks, "Time is Money").
    bool object_dropper() const { return time_is_money_ || completed("film_skpk_univ_01"); }
    // What the host may start: an active challenge, or a completed one (replayed from the Challenge Map).
    bool available(std::string_view id) const { return progression_.active_challenges.contains(assets::attrib_hash64(id)) || completed(id); }
    // A completion (0x827CDB10). True when the career advanced: a first completion, or the first Killed It.
    bool complete(std::string_view id, bool killed) {
        const int before = progression_.status(assets::attrib_hash64(id));
        const auto paid = progression_.complete_challenge(id, killed ? 2 : 1);
        std::cout << "CAREER completed " << id << (killed ? " (Killed It)" : " (Owned It)") << ": cash " << paid.cash << ", board sales " << paid.board_sales << ", rewards";
        for (const auto key : paid.rewards) {
            const auto item = progression_.reward(key);
            std::cout << ' ' << (item ? std::string(challenge::Progression::unlock_category_name(item->category)) + ":" + item->name : progression_.name_of(key));
        }
        std::cout << std::endl;
        settle(); // the completion's graphs
        rewards_due_ = true;
        return before == challenge::Progression::kNotCompleted || (killed && before == 0);
    }
    std::optional<std::string> pending_auto_signup() const { return auto_signup_; }
    void consume_auto_signup() { auto_signup_.reset(); }
    // ---- The story's presentations, one after the other. TU3's order after a completion (827CF570, 827CD298, 827C5B68): when the
    // graphs are idle, what they executed (Events.ExecuteEvents, Teleport.TeleportLocalToWorld), then the reward screens, then what they
    // deferred (Events.DeferEvents), then the auto sign-up. What is deferred without a completion waits for the next one.
    bool tail_pending() const { return end_place_ || rewards_due_ || !events_.empty(); }
    bool rewards_due() const { return rewards_due_; } // a completion's reward screens have not been shown yet
    // The next one: an Events type 64 movie (fe_movie record name), a type 5 cutscene ("nis:<scene>") or the map tutorial ("mapt:").
    // None when a teleport comes first.
    std::optional<std::string> take_event_movie() {
        if (end_place_ || events_.empty() || events_.front().starts_with("tp:")) return std::nullopt;
        auto name = std::move(events_.front());
        events_.erase(events_.begin());
        return name;
    }
    // Type 8: where the story puts the player (a locator name and a world collection name), when that comes next; the last of a run of them.
    struct EventTeleport { std::string locator, world; bool on_board = true, fresh_world = false; }; // `fresh_world`: loaded anew
    void end_at(EventTeleport place) { end_place_ = std::move(place); } // the finished challenge's own end place comes before all of it (82D554E8)
    std::optional<EventTeleport> take_event_teleport() {
        auto out = std::exchange(end_place_, std::nullopt);
        while (!events_.empty() && events_.front().starts_with("tp:")) {
            const auto entry = events_.front().substr(3);
            events_.erase(events_.begin());
            const auto bar = entry.find('|');
            out = EventTeleport{entry.substr(0, bar), entry.substr(bar + 1)};
        }
        return out;
    }
    // The cutscenes still queued (their cast is loaded with the world).
    std::vector<std::string> queued_scenes() const {
        std::vector<std::string> out;
        for (const auto* list : {&events_, &deferred_})
            for (const auto& entry : *list)
                if (entry.starts_with("nis:")) out.push_back(entry.substr(4));
        return out;
    }
    void queue_event_movie(std::string name) { events_.push_back(std::move(name)); } // the --play-movie test hook
    // The rewards the progression saved to show on their own pages (RewardTracker +8: Unlock.UnlockProgressionReward(name,
    // true), the board-sales milestones), as the milestone unlock screen reads them; cleared when that screen is done
    // (0x827CD150's last branch).
    std::vector<challenge::Progression::Reward> shown_rewards() const {
        std::vector<challenge::Progression::Reward> out;
        for (const auto key : progression_.tracker.shown)
            if (auto reward = progression_.reward(key)) out.push_back(std::move(*reward));
        return out;
    }
    void shown_rewards_done() { // the reward screens are over: what the graphs deferred comes next (827CD298)
        progression_.clear_pending_rewards();
        rewards_due_ = false;
        events_.insert(events_.end(), std::make_move_iterator(deferred_.begin()), std::make_move_iterator(deferred_.end()));
        deferred_.clear();
    }
    // The teammates the story signed that have not had their screen yet (RewardTracker +24) and the team's size.
    int pending_teammates() const { return static_cast<int>(progression_.tracker.teammates); }
    int team_size() const { return progression_.teammates; }
    void test_teammate(int count = 1) { // the --test-teammate hook: `count` teammates unlocked at once
        count = count < 1 ? 1 : count > 4 ? 4 : count;
        progression_.tracker.teammates = count;
        if (progression_.teammates < count + 1) progression_.teammates = count + 1;
        rewards_due_ = true;
    }
    // ---- Own the Spot discovery (TU3 cChallengeOtsDiscoveryManager). The spots are not activated by the progression: they
    // are offered once discovery is allowed (Discovery.AllowDiscovery, the action after photo_anyw_11_complete) and the player
    // has been inside the spot's OTSTriggerBoundary. TU3 saves the allowed byte and the status map (challenge key -> 1 Discovered /
    // 2 SeenIntro) in the save's cChallengeDiscoveryManager section: load_discovery / discovery_state carry it. Also (HOST):
    // allowed is derived from photo_anyw_11 being completed, and a completed spot counts as discovered.
    bool discovery_allowed() const { return discovery_allowed_ || completed("photo_anyw_11"); }
    bool discovered(std::string_view id) const { return discovery_status(id) > 0; }
    int discovery_status(std::string_view id) const { // 0 none, 1 Discovered, 2 SeenIntro: the graph does not show the spot's cutscene again
        if (completed(id)) return 2;
        const auto it = discovered_.find(assets::attrib_hash64(id));
        return it == discovered_.end() ? 0 : it->second;
    }
    void discover(std::string_view id, int status = 1) {
        int& known = discovered_[assets::attrib_hash64(id)];
        if (status <= known) return;
        known = status;
        std::cout << "CAREER " << (status == 1 ? "discovered " : "showed the intro of ") << id << std::endl;
    }
    void load_discovery(bool allowed, std::map<std::uint64_t, int> spots) { discovery_allowed_ = discovery_allowed_ || allowed; discovered_.merge(spots); }
    bool discovery_flag() const { return discovery_allowed_; }
    bool take_spot_found() { return std::exchange(spot_found_, false); } // the player has just skated into a new one
    const std::map<std::uint64_t, int>& discovery() const { return discovered_; }
    // ---- the popups a progression graph waits on (Popup.ShowYesNoPopup -> cMsgHUDYes / cMsgHUDNo; Notifications101.Show101 ->
    // cMsgHUDComplete). With `interactive_popups` the game shows them and reports the answer; without (hidden / scripted runs,
    // the headless tools) they are answered at once: No, and closed.
    bool interactive_popups = false;
    struct Popup { bool yes_no{}; std::string title, description; };
    std::optional<Popup> take_popup() {
        if (popups_.empty()) return std::nullopt;
        auto popup = std::move(popups_.front());
        popups_.erase(popups_.begin());
        return popup;
    }
    void popup_closed(bool yes_no, bool yes) { if (yes_no) yes_no_answers_.push_back(yes); else ++skate101_closed_; }
    std::optional<challenge::Value> query(const challenge::Request& r) override {
        if (r.name == "Popup.YesNoAnswer" && !yes_no_answers_.empty()) {
            const bool yes = yes_no_answers_.front();
            yes_no_answers_.erase(yes_no_answers_.begin());
            if (pending_yes_no_ > 0) --pending_yes_no_;
            return challenge::Value{yes};
        }
        return std::nullopt;
    }
    bool finished(std::string_view what) override {
        if (!interactive_popups) return true;
        if (what == "yesno") return !yes_no_answers_.empty() || pending_yes_no_ == 0;
        if (what == "skate101") {
            if (pending_101_ == 0) return true;
            if (skate101_closed_ == 0) return false;
            --skate101_closed_;
            --pending_101_;
            return true;
        }
        return true;
    }
    void test_show_reward(std::string_view name) { progression_.tracker.shown.push_back(assets::attrib_hash64(name)); rewards_due_ = true; } // the --test-milestone hook
    // The end screen's More Activities (825F13F8 case 18): SignUp.SetAutoSignUp(<the activity's lot>).
    void request_auto_signup(std::string id) { auto_signup_ = std::move(id); std::cout << "CAREER auto sign-up " << *auto_signup_ << " (More Activities)" << std::endl; }
    Snapshot snapshot() const {
        Snapshot out;
        for (const auto key : progression_.active_challenges) out.available.insert(name(names_.challenge, key));
        for (const auto& [key, level] : progression_.challenge_status)
            if (level != challenge::Progression::kNotCompleted) out.completed.insert(name(names_.challenge, key)); // (off the active list: 82C1D878)
        for (const auto key : progression_.active_actions) out.actions.insert(name(names_.action, key));
        for (const auto key : progression_.flagged_actions) out.fired.insert(name(names_.action, key));
        out.available.erase("");
        out.completed.erase("");
        out.actions.erase("");
        out.fired.erase("");
        return out;
    }
    // Unlocks made since the last call (Unlock(category, FNV-1 32 of the name)): for the save's UNLOCKABLES component.
    std::vector<Unlock> take_unlocks() { return std::exchange(new_unlocks_, {}); }

    MissionHost::RetailCareer hooks() {
        MissionHost::RetailCareer h;
        h.available = [this](std::string_view id) { return available(id); };
        h.completed = [this](std::string_view id) { return completed(id); };
        h.killed = [this](std::string_view id) { return progression_.status(assets::attrib_hash64(id)) == 1; }; // Progression status: 0 Owned, 1 Killed
        h.reward_preview = [this](std::string_view id) {
            const auto preview = progression_.reward_preview(std::string(id));
            return std::array<std::uint32_t, 2>{preview.owned, preview.killed};
        };
        h.complete = [this](std::string_view id, bool killed) { return complete(id, killed); };
        h.pending_auto_signup = [this] { return pending_auto_signup(); };
        h.consume_auto_signup = [this] { consume_auto_signup(); };
        h.snapshot = [this] { return snapshot(); };
        h.discovery_allowed = [this] { return discovery_allowed(); };
        h.discovered = [this](std::string_view id) { return discovered(id); };
        h.discover = [this](std::string_view id) { discover(id); spot_found_ = true; };
        h.started = [this](std::string_view id) { progression_.challenge_started(id); };
        h.fresh = [this](std::string_view id) { return progression_.new_challenges.contains(assets::attrib_hash64(id)); };
        h.object_dropper = [this] { return object_dropper(); };
        return h;
    }

    // ---- challenge::Host (what the progression graphs ask of the game) ----------------------------------------------------
    void request(const challenge::Request& r) override {
        const auto text = [&](std::size_t i) -> std::string {
            if (i < r.args.size())
                if (const auto* t = std::get_if<std::string>(&r.args[i])) return *t;
            return {};
        };
        const auto number = [&](std::size_t i) -> int {
            if (i < r.args.size())
                if (const auto* n = std::get_if<float>(&r.args[i])) return static_cast<int>(*n);
            return 0;
        };
        if (r.name == "ChallengeStatus.ActivateChallenge" || r.name == "ChallengeStatus.DeactivateChallenge") return; // the active list is the progression's own
        if (r.name == "Discovery.AllowDiscovery") {
            discovery_allowed_ = true;
            std::cout << "CAREER discovery allowed: the Own the Spot challenges can be found (Discovery.AllowDiscovery)" << std::endl;
            return;
        }
        if (interactive_popups && (r.name == "Popup.ShowYesNoPopup" || r.name == "Notifications101.Show101")) {
            const bool yes_no = r.name == "Popup.ShowYesNoPopup";
            popups_.push_back(Popup{yes_no, text(0), text(1)});
            ++(yes_no ? pending_yes_no_ : pending_101_);
            std::cout << "CAREER popup " << (yes_no ? "yes / no: " : "Skate 101: ") << text(0) << " | " << text(1) << std::endl;
            return;
        }
        if (r.name == "SignUp.SetAutoSignUp") {
            auto_signup_ = text(0);
            std::cout << "CAREER auto sign-up " << *auto_signup_ << " (SignUp.SetAutoSignUp)" << std::endl;
            return;
        }
        if (r.name == "Unlockables.Unlock") { // (category, item name, category name)
            new_unlocks_.push_back({static_cast<std::uint32_t>(number(0)), text(1)});
            std::cout << "CAREER_UNLOCK " << text(2) << ' ' << text(1) << std::endl;
            return;
        }
        if (r.name == "Teleport.TeleportLocalToWorld") { // (locator, world, on board): "Yes" to leaving Skate School
            events_.push_back("tp:" + text(0) + "|" + text(1));
            std::cout << "CAREER_EVENT teleport to " << text(0) << " in " << text(1) << " (Teleport.TeleportLocalToWorld)" << std::endl;
            return;
        }
        if (r.name == "Events.ExecuteEvents" || r.name == "Events.DeferEvents") { // ([id,] "graph/state", then {type, arg1, arg2} per event)
            const bool deferred = r.name == "Events.DeferEvents";
            std::size_t at = deferred ? 0 : 1;
            const auto where = text(at++) + (deferred ? " (after the rewards)" : "");
            auto& queue = deferred ? deferred_ : events_;
            for (; at + 2 < r.args.size(); at += 3) {
                // Type 8: teleport the player to a locator of a world.
                // Type 64: a movie (FMV 822FFF70: FrontEndState_MoviePlayer::mMovieKey = hash64(arg1), an fe_movie record).
                if (number(at) == 64) {
                    queue.push_back(text(at + 1));
                    std::cout << "CAREER_EVENT " << where << " movie " << text(at + 1) << std::endl;
                    continue;
                }
                // Type 5: an in-engine cutscene (NIS; RunBasicNIS 0x8285E968, the scene named in scene_000.bin / ice_000.bin).
                if (number(at) == 5) {
                    queue.push_back("nis:" + text(at + 1));
                    std::cout << "CAREER_EVENT " << where << " cutscene " << text(at + 1) << std::endl;
                    continue;
                }
                // Type 68: ShowMapTutorial (RECOVERED, menu-tutorial-tsm-report.md: photo_univ_05_stategraph/initial, the only one in the
                // career): FE state 71 FrontEndState_MapTutorial -> screen 99 FMV_tutorial_map = tutorial_videos/map_tutorial.
                if (number(at) == 68) {
                    queue.push_back("mapt:");
                    std::cout << "CAREER_EVENT " << where << " map tutorial (tutorial_videos/map_tutorial)" << std::endl;
                    continue;
                }
                if (number(at) == 8) {
                    queue.push_back("tp:" + text(at + 1) + "|" + text(at + 2));
                    std::cout << "CAREER_EVENT " << where << " teleport to " << text(at + 1) << " in " << text(at + 2) << std::endl;
                    continue;
                }
                std::cout << "CAREER_EVENT " << where << " type " << number(at) << ' ' << text(at + 1) << ' ' << text(at + 2) << " (not presented yet: finished at once)" << std::endl;
            }
            return;
        }
        std::string line = "CAREER " + r.name + '(';
        for (std::size_t i = 0; i < r.args.size(); ++i) {
            if (i) line += ", ";
            if (const auto* t = std::get_if<std::string>(&r.args[i])) line += *t;
            else if (const auto* n = std::get_if<float>(&r.args[i])) line += std::to_string(static_cast<int>(*n));
            else if (const auto* b = std::get_if<bool>(&r.args[i])) line += *b ? "true" : "false";
            else line += "-";
        }
        std::cout << line << ')' << std::endl;
    }

private:
    const assets::ChallengeDb& db_;
    challenge::Progression progression_;
    CareerNames names_;
    bool begun_{}, time_is_money_{};
    std::optional<std::string> auto_signup_;
    std::vector<std::string> events_, deferred_; // to show now / after the next reward screens
    std::optional<EventTeleport> end_place_; // where the challenge that has just ended puts the player
    bool rewards_due_ = false;
    bool discovery_allowed_ = false, spot_found_ = false;
    std::map<std::uint64_t, int> discovered_; // attrib_hash64(challenge name) -> status
    std::vector<Popup> popups_;
    std::vector<bool> yes_no_answers_;
    int pending_yes_no_ = 0, pending_101_ = 0, skate101_closed_ = 0;
    std::vector<Unlock> new_unlocks_;

    // HOST: what older port builds left out of the save. The board sales and the cash of DLC challenges and finished lots (TU3's totals are
    // never below what the completed challenges pay, SAVE_CAREER.md 3.3: true in 259 of 259 saves), so that a milestone the player has earned
    // can fire; and the story's own flags, of which a script reads one (tut_sksc_basic: where "Yes" leaves Skate School to).
    void mend() {
        auto& paid = progression_.rewards;
        const auto earned = progression_.earned();
        if (paid[0] < earned[0] || paid[1] < earned[1] || paid[5] < earned[4])
            std::cout << "CAREER the save's board sales " << paid[0] << " + " << paid[1] << " and cash " << paid[5] << " are less than its completions pay: " << earned[0] << " + " << earned[1]
                      << " and " << earned[4] << std::endl;
        const auto cash_missing = earned[4] > paid[5] ? earned[4] - paid[5] : 0;
        paid[0] = std::max(paid[0], earned[0]);
        paid[1] = std::max(paid[1], earned[1]);
        paid[4] += cash_missing;
        paid[5] += cash_missing;
        const auto flags = progression_.shared_vars();
        if (std::any_of(flags.begin(), flags.end(), [](const auto& flag) { return flag.first == "CompletedBasicSchool"; })) return;
        for (const auto& [flag, challenge] : std::initializer_list<std::pair<const char*, const char*>>{{"CompletedFirstFTL", "ftl_univ_02"}, {"CompletedFirstPhoto", "photo_univ_08"},
                 {"CompletedFirstFilm", "film_univ_05"}, {"CompletedSecondFTL", "ftl_univ_03"}, {"CompletedMovingTutorial", "film_univ_09"}, {"CompletedDIYTutorial", "film_skpk_univ_01"}})
            progression_.set_shared_var(flag, completed(challenge));
        const auto& fired = progression_.flagged_actions;
        progression_.set_shared_var("CompletedBasicSchool", std::find(fired.begin(), fired.end(), progression_.key_of("skateschool_complete_basic")) != fired.end());
    }
    static std::string name(const std::unordered_map<std::uint64_t, std::string>& by_id, std::uint64_t key) {
        const auto it = by_id.find(key);
        return it == by_id.end() ? std::string() : it->second;
    }
    std::size_t completed_count() const {
        std::size_t n = 0;
        for (const auto& [key, level] : progression_.challenge_status) n += level != challenge::Progression::kNotCompleted;
        return n;
    }
};

} // namespace skate3::viewer::host
