// SPDX-License-Identifier: GPL-3.0-only
// The career: TU3's Observatory (actions and their triggers) and cObservatoryStategraphEvaluator (the progression state
// graphs, run in their own Lua state), ported from the trace in the career-story notes (tu3-stategraph-runtime.md
// section 7; research/CAREER_STORY.md). The game's own progression graphs decide what a completed challenge unlocks:
// this class runs them; what a reward IS in the game (board sales, items, teammates, screens) goes to the Host.
#pragma once
#include "skate3/challenge/managers.hpp"
#include "skate3/challenge/runtime.hpp"
#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::challenge {

class Progression {
public:
    explicit Progression(const assets::ChallengeDb& db, Host* host = nullptr);
    ~Progression();
    Progression(const Progression&) = delete;
    Progression& operator=(const Progression&) = delete;

    Runtime& runtime() { return runtime_; }
    const Runtime& runtime() const { return runtime_; }
    std::function<void(std::string_view)> log;

    // ---- the evaluator --------------------------------------------------------------------------------------------
    // sub_82C1AF88: starts the graph, or appends it to the pending list when one is running. Graphs run strictly one at a
    // time, first in first out, each until it enters its state `complete` (sub_82C1AA20: reset, its vars cleared).
    void run_graph(const assets::ChallengeDb::Ref& graph);
    // Once per frame: finished graphs are destroyed and the next pending one starts (sub_82C1B1A8), then the Lua frame.
    void update();
    bool busy() const { return running_ != nullptr || !pending_.empty(); }
    const std::string& running_name() const { return running_name_; }

    // ---- actions (Observatory) --------------------------------------------------------------------------------------
    // Actions.ActivateAction 0x827D05E8 -> sub_82C1BF50: an existing action that is not active yet is evaluated at once; when
    // it does not fire it joins the active list. False when there is no such action.
    bool activate_action(std::string_view name);
    void deactivate_action(std::string_view name);              // sub_82C1DCE0
    void evaluate_actions();                                     // sub_82C1C178: every active action
    // A counter changed: the active actions with a trigger of one of these kinds are evaluated (sub_82C1C498: cash, kinds 4 / 5;
    // sub_82C1C2A0: board sales, kind 0).
    void evaluate_counters(std::initializer_list<std::uint32_t> kinds);
    // A challenge's status changed (sub_82C1C698): the active actions with a kind-2 trigger on it, or a kind-1 trigger on a
    // group that contains it, are evaluated.
    void challenge_changed(std::uint64_t challenge_key);

    // ---- the data the triggers read ---------------------------------------------------------------------------------
    // Challenge status by `challenges` record key; a challenge that is not in the map is not completed (2).
    static constexpr int kNotCompleted = 2;
    std::map<std::uint64_t, int> challenge_status;
    int status(std::uint64_t challenge_key) const;
    void set_status(std::uint64_t challenge_key, int level);     // records it and re-evaluates the actions that watch it
    // Observatory::RewardData counters: [0..3] summed for trigger kind 0, [4] for kind 5, [5] for kind 4.
    std::array<std::uint64_t, 6> rewards{};
    std::set<std::uint64_t> active_challenges;                   // ChallengeStatus.ActivateChallenge (record keys)
    // ChallengeStatusData +96, the save's third id list: offered and never started (added with the active list, 0x82C1D7D0; taken
    // off when it is started, 0x827CD038). The Challenge Map marks these rows "new" and lists them first (0x826481B8, 0x82647B80).
    std::set<std::uint64_t> new_challenges;
    void challenge_started(std::string_view id);                 // 0x827CD038: this challenge and, for a lot's activity, its lot
    // What the completed challenges pay in total, by their tiers ([0] first-completion and [1] Killed board sales, [4] cash).
    std::array<std::uint64_t, 6> earned();
    // The progression graphs' `globalvars` (one table for the career; Observatory::SharedVarsData, saved): its booleans.
    std::vector<std::pair<std::string, bool>> shared_vars();
    void set_shared_var(std::string_view name, bool value);
    std::vector<std::uint64_t> active_actions;                   // Observatory::ActionData, first list (record keys)
    std::vector<std::uint64_t> flagged_actions;                  // second list: fired actions whose field EC7A860A5187B15D is set
    std::vector<std::string> fired_log;                          // names of the actions that fired, in order (for tests / the log)

    // ---- unlockables (Sk8::BE::UnlockablesBackEnd, singleton 0x83067074) ----------------------------------------------
    // ONE table for every category (Unlock.eUNLOCK_CATEGORY: LOCATIONS 0, CHARACTERS 1, REPLAY 2, EGGS 3, GESTURES 4,
    // CLOTHING_UNLOCK 5, CLOTHING_SPONSOR 6, SKATEPARK_SET 7, ENTITLEMENTS 8, WORLDS 9, CHALLENGES 10, MOVIE 11,
    // DLC_PRODUCT 12); an item is the FNV-1 32 of its name. `unlocks` is saved ("UNLOCKABLES", 500 slots); `dlc_unlocks`
    // comes from the packs' data/unlocks/*.unlock files at every start and is never saved.
    struct Unlockable {
        std::uint32_t category{}, id{};
        bool is_new{};
        std::string name; // when known (an unlock made this session, or a pack's unlock line); not saved
    };
    std::vector<Unlockable> unlocks, dlc_unlocks;
    static std::uint32_t fnv1_32(std::string_view text);
    static int unlock_category(std::string_view name);                 // "CHALLENGES" -> 10; -1 for an unknown name
    static const char* unlock_category_name(std::uint32_t category);   // "" above 12
    bool unlock(std::uint32_t category, std::string_view item, bool from_dlc = false); // 0x82503C30: true when it was added
    bool is_unlocked(std::uint32_t category, std::uint32_t id, bool check_dlc = true) const; // 0x82503AE0
    bool is_unlocked(std::uint32_t category, std::string_view item, bool check_dlc = true) const { return is_unlocked(category, fnv1_32(item), check_dlc); }
    // LoadUnlocksFromFiles 0x82505220: the text of one data/unlocks/*.unlock file, lines `CATEGORY_NAME, itemName`.
    void load_unlock_file(std::string_view text);
    // sub_827CFE50 (after the packs are mounted): every `challenges` record whose name is unlocked in category 10 becomes
    // active (when it is not completed).
    void activate_unlocked_challenges();

    // ---- rewards (Progression RewardTracker, PM+0x60) ----------------------------------------------------------------
    struct RewardTracker {
        std::uint32_t milestones{};              // +4  Unlock.MilestoneEarned (saved)
        std::vector<std::uint64_t> shown;        // +8  reward keys of UnlockProgressionReward(name, true) (saved, 64 slots)
        std::uint32_t teammates{};               // +24 Unlock.UnlockTeammate (saved)
        std::vector<std::uint64_t> last;         // +44 reward keys of the last completions / UnlockProgressionReward(name, false)
        std::uint32_t cash_owned{}, cash_killed{}, online_bonus{}, sales_owned{}, sales_killed{}; // +60 .. +76
    } tracker;
    // sub_827C58B8: the reward summary (FE state 64, FERewardSummary) has something to show.
    bool rewards_to_show() const { return tracker.cash_owned || tracker.cash_killed || tracker.online_bonus || tracker.sales_owned || tracker.sales_killed || !tracker.last.empty(); }
    // The reward summary was shown and continued (0x82650738 -> 0x827CD150): the transient part is cleared; the saved
    // counters / list stay until their own screens (65 rewards with speech, 66 teammate) are done: clear_pending_rewards.
    void reward_summary_done();
    void clear_pending_rewards();
    // coremenu.GetProgressionData 825B73D8, the pause menu's career panel: the board sales milestone the career is at (0 the first; -2 before the
    // DIY film and -1 before the first Thrasher photo, when nothing counts yet), how many there are, what the last one and the next one take, the sales.
    std::array<std::int32_t, 5> milestone_progress();
    // A reward record's fields (class progression_rewards; Category and Name through the collection's parents).
    struct Reward { std::uint64_t key{}; std::string record, name, description, hal, icon; std::uint32_t category{}; int speaker{104}, speech{}; bool online{}; };
    std::optional<Reward> reward(std::uint64_t key) const;
    // The reward summary's tabs (data class progression_reward_tabs, 5 leaves: Characters 0 .. skate.Park 4) holding the rewards of
    // `keys` (the transient list), as FERewardSummary groups them: tabs in id order, rewards in list order (0x825B1660, 0x825B24E8).
    struct RewardTab { int id{}; std::string hal; bool list{true}; std::vector<std::uint32_t> categories; std::vector<Reward> rewards; };
    std::vector<RewardTab> reward_tabs(const std::vector<std::uint64_t>& keys) const;

    // ---- the team (Progression TeamManager / TeamBrandManager) --------------------------------------------------------
    int teammates{};                             // active members (0..5); Unlock.UnlockTeammate
    std::array<std::uint8_t, 64> brand_bits{};   // TeamBrand.UnlockTier bit set (BitIndex of challenge_team_brand records)
    bool brand_bit(std::uint32_t bit) const { return bit < 512 && (brand_bits[bit >> 3] >> (bit & 7) & 1) != 0; }

    // ---- completion (0x827CDB10, called by cActivityManager::CompleteChallenge) ---------------------------------------
    // `type` is Challenge.EActivityCompletionType: 0 Abandoned (nothing), 1 Owned, 2 Killed. Pays the challenge's reward
    // blocks (0x827CDDD8: first completion -> block A; Killed and not yet Killed -> block B), records the tier
    // (0x82C1D878), re-evaluates the actions that watch it, and completes the parent of an Own the Lot activity whose
    // activities are now all done. `dirty` is set: the game shows the reward summary once no progression graph runs.
    struct Payment { bool block_owned{}, block_killed{}; std::uint32_t cash{}, board_sales{}; std::vector<std::uint64_t> rewards; };
    Payment complete_challenge(std::string_view id, int type);
    bool dirty{};                                // PM+0x34
    // SetFlags(4) 0x827CCFA0 at career start / load: every persistent progression_action that has not fired is activated
    // (0x827CEA60: starting_action on a new career, a pack's own starting action ...), then every active action is evaluated.
    void game_load();

    // Names for keys seen so far (challenge and action names the scripts passed), for logs and the host.
    std::string name_of(std::uint64_t key) const;
    std::uint64_t key_of(std::string_view name);

private:
    const assets::ChallengeDb& db_;
    Runtime runtime_;
    Host* host_;
    Host fallback_;
    Graph* running_{};
    std::string running_name_;
    bool finished_{};
    std::deque<assets::ChallengeDb::Ref> pending_;
    std::map<std::uint64_t, std::string> names_;
    struct PendingEvents { Graph* graph{}; std::string state; int id{}; };
    std::vector<PendingEvents> events_running_;
    int next_events_{};
    int popups_open_{}; // Skate 101 popups the game has not closed yet
    int yes_no_open_{}; // yes / no popups waiting for their answer
    int next_photo_request_{};        // TeamBrand.LoadChallengeCareerPhoto request ids
    std::vector<int> photo_requests_; // ... whose image has not been reported loaded yet
    std::vector<std::pair<std::int32_t, std::uint64_t>> milestones_; // board sales, action: the children of milestone_actions

    Host& host() { return host_ ? *host_ : fallback_; }
    void say(std::string_view text) const;
    assets::ChallengeDb::Ref record(std::string_view class_name, std::uint64_t key) const;
    bool evaluate(std::uint64_t action_key);                    // sub_82C1CA48: true when it fired
    void evaluate_where(const std::function<bool(std::uint32_t kind, std::uint64_t target)>& watches); // ... of the active actions with such a trigger
    bool activate_challenge(std::uint64_t key);                 // 0x82C1D7D0: true when it was added
    void start(const assets::ChallengeDb::Ref& graph);
    void bind();
    void forward(std::string_view module, std::string_view name);
    Request make_request(std::string_view name, Call& call) const;
    assets::ChallengeDb::Ref anywhere(std::string_view class_name, std::uint64_t key) const;
    mutable std::map<std::string, std::string, std::less<>> class_vault_; // where a class was found last
    Payment pay(const std::string& id, std::uint64_t key, int type);    // 0x827CDDD8
public:
    // ==== retail direct ==== the items the first completion of challenge `id` unlocks in `category` (its BlockOwned rewards, as
    // pay() reads them; nothing changes): the host re-grants a save's completed challenges' characters at load with it (was the
    // converted private/mission-data/character-unlocks.tsv, tools/mission_data/export_challenge_rewards.py).
    std::vector<std::string> first_completion_unlocks(const std::string& id, std::uint32_t category) const;
    // ==== career story ==== what a challenge pays in board sales: its BlockOwned and BlockKilled (the amounts pay() adds),
    // for the poster's reward lines (Mission.GetBoardSalesReward); and in cash.
    struct RewardPreview { std::uint32_t owned = 0, killed = 0, owned_cash = 0, killed_cash = 0; };
    RewardPreview reward_preview(const std::string& id) const;
private:
    void record_tier(std::uint64_t key, int tier);                      // 0x82C1D878
    std::map<std::uint64_t, std::vector<std::uint64_t>> lot_children_;  // parent challenge -> its Own the Lot activities
    std::map<std::uint64_t, std::uint64_t> lot_parent_;
    bool lots_indexed_{};
    void index_lots();
    void bind_rewards();
};

// EnumerateContent 0x825810B0 -> LoadUnlocksFromFiles: every data/unlocks/*.unlock of the installed packs into
// `dlc_unlocks`. Returns the number of unlock files read.
std::size_t load_dlc_unlocks(Progression& progression, const std::vector<std::filesystem::path>& dlc_bigs);

} // namespace skate3::challenge
