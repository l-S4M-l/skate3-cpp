// SPDX-License-Identifier: GPL-3.0-only
// What a completed challenge pays and unlocks: TU3's ProgressionManager completion path, the UnlockablesBackEnd table, the
// RewardTracker and the team. Ported from the trace in the career-story notes (tu3-natives-progression.md; summary in
// research/CAREER_STORY.md section 10). Every rule here is RECOVERED from the TU3 code at the address named beside it.
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/challenge/progression.hpp"
#include <algorithm>
#include <cctype>
#include <set>

namespace skate3::challenge {
namespace {
using Ref = assets::ChallengeDb::Ref;
// progression_rewards
constexpr std::uint64_t kRewardCategory = 0x3DBC2F9C0083DF86ull; // eUNLOCK_CATEGORY (inherited from the group collection)
constexpr std::uint64_t kRewardItem = 0x8915E3FCB76529BAull;     // Text: the unlockable's name
constexpr std::uint64_t kRewardDescription = 0xEC2ED691DF1C9F4Cull;
constexpr std::uint64_t kRewardSpeaker = 0xF950C13D02F83230ull;  // 104 = none
constexpr std::uint64_t kRewardSpeech = 0xCBD4A095BED89D19ull;
constexpr std::uint64_t kRewardOnline = 0xE373A52FB7D81920ull;   // bool: the row shows its ONLINE tag
// progression_reward_tabs
constexpr std::uint64_t kTabList = 0xC83BB50EC9A5A801ull;        // bool: drawn as a list
constexpr std::uint64_t kTabId = 0x804F77ACECCF24CBull;          // Int16
constexpr std::uint64_t kTabCategories = 0x17E926A1AA38ACC4ull;  // eUNLOCK_CATEGORY[]
// challenge_global_data: Observatory::tObservatoryProgressionReward {u32 cash, u32 boardSales, u32 refs, u32 count}
constexpr std::uint64_t kBlockOwned = 0x047ED7FFBB024AB8ull;     // the first completion
constexpr std::uint64_t kBlockKilled = 0x67699C4B88712759ull;    // extra for a Killed completion
constexpr std::uint64_t kLotParent = 0x9233A3E52805D3FCull;      // ClassRefSpec -> challenges: the parent of an OnlineFreeSkate activity
constexpr std::uint64_t kBrandBit = 0x4632B6D0D476D3ABull;       // challenge_team_brand BitIndex
constexpr std::uint64_t kActionFlag = 0xEC7A860A5187B15Dull;     // progression_action: persistent
const char* const kCategories[13] = {"LOCATIONS", "CHARACTERS", "REPLAY", "EGGS", "GESTURES", "CLOTHING_UNLOCK", "CLOTHING_SPONSOR",
                                     "SKATEPARK_SET", "ENTITLEMENTS", "WORLDS", "CHALLENGES", "MOVIE", "DLC_PRODUCT"}; // 0x8302CC7C

std::uint32_t be32(std::span<const std::uint8_t> s, std::size_t at) {
    return at + 4 <= s.size() ? std::uint32_t(s[at]) << 24 | std::uint32_t(s[at + 1]) << 16 | std::uint32_t(s[at + 2]) << 8 | s[at + 3] : 0;
}
std::uint64_t be64(std::span<const std::uint8_t> s, std::size_t at) { return std::uint64_t(be32(s, at)) << 32 | be32(s, at + 4); }
// challenge_team_brand BitIndex (UInt32), by key and by name.
std::uint32_t brand_bit_index(const assets::ChallengeDb& db, const Ref& brand, std::uint32_t fallback) {
    for (const auto key : {kBrandBit, assets::attrib_hash64("BitIndex")})
        if (const auto* v = db.field(brand, key); v && !v->array) return v->as_u32();
    return fallback;
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\0')) s.remove_suffix(1);
    return s;
}
} // namespace

// ------------------------------------------------------------------------------------------------------ unlockables
std::uint32_t Progression::fnv1_32(std::string_view text) { return assets::native_unlock_name_hash(text); }

int Progression::unlock_category(std::string_view name) {
    for (int i = 0; i < 13; ++i)
        if (name == kCategories[i]) return i;
    return -1;
}

const char* Progression::unlock_category_name(std::uint32_t category) { return category < 13 ? kCategories[category] : ""; }

bool Progression::is_unlocked(std::uint32_t category, std::uint32_t id, bool check_dlc) const {
    const auto has = [&](const std::vector<Unlockable>& list) {
        return std::any_of(list.begin(), list.end(), [&](const Unlockable& u) { return u.category == category && u.id == id; });
    };
    return has(unlocks) || (check_dlc && has(dlc_unlocks));
}

bool Progression::unlock(std::uint32_t category, std::string_view item, bool from_dlc) { // sub_82503BD8 -> 0x82503C30
    if (category >= 13) return false;
    const auto id = fnv1_32(item);
    auto& list = from_dlc ? dlc_unlocks : unlocks;
    if (std::any_of(list.begin(), list.end(), [&](const Unlockable& u) { return u.category == category && u.id == id; })) return false; // FindUnlockable
    if (list.size() >= 500) return false; // the table's 500 slots
    list.push_back({category, id, !from_dlc, std::string(item)}); // a DLC entry is never "new"
    if (!from_dlc) {
        Request request;
        request.name = "Unlockables.Unlock";
        request.args = {static_cast<float>(category), std::string(item), std::string(kCategories[category])};
        host().request(request);
    }
    return true;
}

void Progression::load_unlock_file(std::string_view text) { // LoadUnlocksFromFiles 0x82505220
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        const auto comma = line.find(',');
        if (comma == std::string_view::npos) continue;
        const int category = unlock_category(trim(line.substr(0, comma)));
        const auto item = trim(line.substr(comma + 1));
        if (category < 0 || item.empty()) continue;
        unlock(static_cast<std::uint32_t>(category), item, true);
    }
}

void Progression::activate_unlocked_challenges() { // sub_827CFE50
    for (const auto& id : challenge_ids(db_)) {
        if (!is_unlocked(10, id, true)) continue;
        const auto key = key_of(id);
        if (!activate_challenge(key)) continue;
        Request request;
        request.name = "ChallengeStatus.ActivateChallenge";
        request.args = {id};
        host().request(request);
    }
}

// ---------------------------------------------------------------------------------------------------------- rewards
Ref Progression::anywhere(std::string_view class_name, std::uint64_t key) const {
    if (auto ref = record(class_name, key)) return ref;
    const auto class_key = assets::attrib_hash64(class_name);
    if (const auto known = class_vault_.find(class_name); known != class_vault_.end())
        if (auto ref = db_.find(known->second, class_key, key)) return ref;
    for (const char* bank : {"data/db/challengebanks/main", "data/db/challenge_local_data_framework"})
        if (auto ref = db_.find(bank, class_key, key)) {
            class_vault_[std::string(class_name)] = bank;
            return ref;
        }
    for (const auto& info : db_.vaults()) // any other vault (the class's own bank, a pack's banks); remembered per class
        if (auto ref = db_.find(info.path, class_key, key)) {
            class_vault_[std::string(class_name)] = info.path;
            return ref;
        }
    return {};
}

std::optional<Progression::Reward> Progression::reward(std::uint64_t key) const {
    const auto ref = anywhere("progression_rewards", key);
    if (!ref) return std::nullopt;
    Reward out;
    out.key = key;
    out.record = ref.db ? ref.db->name(key) : std::string();
    if (const auto* v = db_.field(ref, kRewardCategory); v && !v->array) out.category = v->as_u32();
    if (const auto* v = db_.field(ref, kRewardItem); v && !v->array) out.name = v->text();
    if (const auto* v = db_.field(ref, kRewardDescription); v && !v->array && v->is_text()) out.description = v->text();
    if (const auto* v = db_.field(ref, "HALID"); v && !v->array && v->is_text()) out.hal = v->text();
    if (const auto* v = db_.field(ref, "Icon"); v && !v->array && v->is_text()) out.icon = v->text();
    if (const auto* v = db_.field(ref, kRewardSpeaker); v && !v->array) out.speaker = v->as_int32();
    if (const auto* v = db_.field(ref, kRewardSpeech); v && !v->array) out.speech = v->as_int32();
    if (const auto* v = db_.field(ref, kRewardOnline); v && !v->array && !v->raw.empty()) out.online = v->raw[0] != 0;
    return out;
}

std::vector<Progression::RewardTab> Progression::reward_tabs(const std::vector<std::uint64_t>& keys) const {
    std::vector<RewardTab> tabs;
    const auto* vault = db_.vault("data/db/skatercollections");
    if (!vault) return tabs;
    const auto tab_class = assets::attrib_hash64("progression_reward_tabs");
    std::set<std::uint64_t> parents;
    for (const auto& collection : vault->collections())
        if (collection.class_key == tab_class && collection.parent) parents.insert(collection.parent);
    for (const auto& collection : vault->collections()) {
        if (collection.class_key != tab_class || parents.contains(collection.key)) continue; // leaf collections
        const Ref ref{vault, &collection, "data/db/skatercollections"};
        RewardTab tab;
        if (const auto* v = db_.field(ref, "HALID"); v && !v->array && v->is_text()) tab.hal = v->text();
        if (const auto* v = db_.field(ref, kTabList); v && !v->array && !v->raw.empty()) tab.list = v->raw[0] != 0;
        if (const auto* v = db_.field(ref, kTabId); v && !v->array && v->raw.size() >= 2) tab.id = static_cast<std::int16_t>(std::uint16_t(v->raw[0]) << 8 | v->raw[1]);
        if (const auto* v = db_.field(ref, kTabCategories); v && v->array)
            for (const auto& item : v->array->items)
                if (item.size() >= 4) tab.categories.push_back(be32(item, 0));
        tabs.push_back(std::move(tab));
    }
    for (const auto key : keys)
        if (const auto item = reward(key))
            for (auto& tab : tabs)
                if (std::find(tab.categories.begin(), tab.categories.end(), item->category) != tab.categories.end()) tab.rewards.push_back(*item);
    std::erase_if(tabs, [](const RewardTab& tab) { return tab.rewards.empty(); });
    std::sort(tabs.begin(), tabs.end(), [](const RewardTab& a, const RewardTab& b) { return a.id < b.id; });
    return tabs;
}

void Progression::reward_summary_done() {
    tracker.last.clear();
    tracker.cash_owned = tracker.cash_killed = tracker.online_bonus = tracker.sales_owned = tracker.sales_killed = 0;
}

void Progression::clear_pending_rewards() { // 0x827CD150's last branch
    tracker.milestones = 0;
    tracker.teammates = 0;
    tracker.shown.clear();
}

Progression::RewardPreview Progression::reward_preview(const std::string& id) const {
    RewardPreview out;
    const auto records = find_challenge(db_, id);
    if (!records || !records->global_data) return out;
    const auto block = [&](std::uint64_t field, std::uint32_t& sales, std::uint32_t& cash) {
        const auto* value = db_.field(records->global_data, field);
        if (!value || value->array || value->raw.size() < 16) return;
        cash = be32(value->raw, 0);
        sales = be32(value->raw, 4);
    };
    block(kBlockOwned, out.owned, out.owned_cash);
    block(kBlockKilled, out.killed, out.killed_cash);
    return out;
}

std::array<std::uint64_t, 6> Progression::earned() {
    index_lots(); // (the challenges' names)
    std::array<std::uint64_t, 6> out{};
    for (const auto& [key, level] : challenge_status) {
        if (level == kNotCompleted) continue;
        const auto pays = reward_preview(name_of(key));
        out[0] += pays.owned;
        out[4] += pays.owned_cash;
        if (level != 1) continue;
        out[1] += pays.killed;
        out[4] += pays.killed_cash;
    }
    out[5] = out[4];
    return out;
}

void Progression::challenge_started(std::string_view id) { // 0x827CD038
    index_lots();
    const auto key = key_of(id);
    new_challenges.erase(key);
    if (const auto parent = lot_parent_.find(key); parent != lot_parent_.end()) new_challenges.erase(parent->second);
}

std::vector<std::string> Progression::first_completion_unlocks(const std::string& id, std::uint32_t category) const {
    std::vector<std::string> out;
    const auto records = find_challenge(db_, id);
    if (!records || !records->global_data) return out;
    const auto* value = db_.field(records->global_data, kBlockOwned);
    if (!value || value->array || value->raw.size() < 16) return out;
    const auto refs = be32(value->raw, 8), count = be32(value->raw, 12);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t at = static_cast<std::size_t>(refs) + 24u * i;
        if (at + 24 > value->heap.size()) break;
        if (const auto key = be64(value->heap, at + 8))
            if (const auto item = reward(key); item && item->category == category && !item->name.empty()) out.push_back(item->name);
    }
    return out;
}

// ------------------------------------------------------------------------------------------------------- completion
Progression::Payment Progression::pay(const std::string& id, std::uint64_t key, int type) { // 0x827CDDD8
    Payment out;
    const auto records = find_challenge(db_, id);
    if (!records || !records->global_data) return out;
    const int before = status(key);
    std::uint32_t cash_owned = 0, cash_killed = 0, sales_owned = 0, sales_killed = 0;
    const auto block = [&](std::uint64_t field, std::uint32_t& cash, std::uint32_t& sales) {
        const auto* value = db_.field(records->global_data, field);
        if (!value || value->array || value->raw.size() < 16) return;
        cash = be32(value->raw, 0);
        sales = be32(value->raw, 4);
        const auto refs = be32(value->raw, 8), count = be32(value->raw, 12);
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t at = static_cast<std::size_t>(refs) + 24u * i;
            if (at + 24 > value->heap.size()) break;
            const auto reward_key = be64(value->heap, at + 8);
            if (!reward_key) continue;
            tracker.last.push_back(reward_key);
            out.rewards.push_back(reward_key);
            if (const auto item = reward(reward_key)) unlock(item->category, item->name);
            else say("PROGRESSION reward record of " + id + " not found: " + name_of(reward_key));
        }
    };
    if (before == kNotCompleted) {
        block(kBlockOwned, cash_owned, sales_owned);
        out.block_owned = true;
    }
    if (type == 2 && before != 1) {
        block(kBlockKilled, cash_killed, sales_killed);
        out.block_killed = true;
    }
    tracker.cash_owned += cash_owned;
    tracker.cash_killed += cash_killed;
    tracker.sales_owned += sales_owned;
    tracker.sales_killed += sales_killed;
    out.cash = cash_owned + cash_killed;
    out.board_sales = sales_owned + sales_killed;
    // 0x827CE0E4..0x827CE16C. AwardCash 0x827CED48: the balance and the lifetime total, then the cash actions; the board sales
    // follow, then theirs.
    rewards[4] += out.cash;
    rewards[5] += out.cash;
    evaluate_counters({4, 5}); // 0x82C1C498
    rewards[0] += sales_owned;
    rewards[1] += sales_killed;
    evaluate_counters({0}); // 0x82C1C2A0
    return out;
}

void Progression::record_tier(std::uint64_t key, int tier) { // 0x82C1D878
    const int before = status(key);
    if (before == kNotCompleted) {
        challenge_status[key] = tier;
        challenge_changed(key); // 0x82C1C698
    } else if (before < tier) {
        challenge_status[key] = tier;
    }
    active_challenges.erase(key);
}

void Progression::index_lots() {
    if (lots_indexed_) return;
    lots_indexed_ = true;
    for (const auto& id : challenge_ids(db_)) {
        const auto key = key_of(id); // also remembers the name of every challenge key (a parent is one of them)
        const auto records = find_challenge(db_, id);
        if (!records || !records->global_data) continue;
        const auto* parent = db_.field(records->global_data, kLotParent);
        if (!parent || parent->array || parent->raw.size() < 16) continue;
        const auto parent_key = be64(parent->raw, parent->raw.size() >= 24 ? 8 : 0); // ClassRefSpec: the key comes first
        if (!parent_key) continue;
        lot_parent_[key] = parent_key;
    }
    // A lot's activities are its own OnlineFreeSkateActivities list (some activity records name a lot that does not list
    // them: the survival activities; they are not offered and do not count). A lot without the list: every record naming it.
    const auto list_key = assets::attrib_hash64("OnlineFreeSkateActivities");
    std::map<std::uint64_t, std::vector<std::uint64_t>> named;
    for (const auto& [child, parent] : lot_parent_) named[parent].push_back(child);
    for (const auto& [parent, children] : named) {
        std::vector<std::uint64_t> listed;
        if (const auto records = find_challenge(db_, name_of(parent)); records && records->global_data)
            if (const auto* list = db_.field(records->global_data, list_key); list && list->array)
                for (const auto& item : list->array->items)
                    if (const auto child = be64(item, item.size() >= 24 ? 8 : 0); lot_parent_.contains(child)) listed.push_back(child);
        lot_children_[parent] = listed.empty() ? children : listed;
    }
}

Progression::Payment Progression::complete_challenge(std::string_view id_view, int type) { // 0x827CDB10
    Payment out;
    if (type != 1 && type != 2) return out; // Abandoned
    const std::string id(id_view);
    const auto key = key_of(id);
    out = pay(id, key, type);
    record_tier(key, type == 2 ? 1 : 0);
    // An Own the Lot activity (OnlineFreeSkateActivity, type 42): when its parent is not completed and every activity of the
    // parent is, the parent is paid as Owned.
    index_lots();
    if (const auto parent = lot_parent_.find(key); parent != lot_parent_.end() && status(parent->second) == kNotCompleted) {
        const auto& children = lot_children_[parent->second];
        if (std::all_of(children.begin(), children.end(), [&](std::uint64_t child) { return status(child) != kNotCompleted; })) {
            const auto parent_name = name_of(parent->second);
            say("PROGRESSION " + parent_name + ": every activity done, paid as Owned");
            const auto extra = pay(parent_name, parent->second, 1);
            out.cash += extra.cash;
            out.board_sales += extra.board_sales;
            out.rewards.insert(out.rewards.end(), extra.rewards.begin(), extra.rewards.end());
            record_tier(parent->second, 0);
        }
    }
    dirty = true;
    // Achievement 0xBBCD8FC1 once 80 challenges are Killed.
    if (std::count_if(challenge_status.begin(), challenge_status.end(), [](const auto& entry) { return entry.second == 1; }) >= 80) {
        Request request;
        request.name = "Achievement.GrantAchievementByHash";
        request.args = {U64{0xBBCD8FC1ull}};
        host().request(request);
    }
    return out;
}

void Progression::game_load() { // SetFlags(4) 0x827CCFA0: 0x827CEA60 then 0x82C1C178
    const auto action_class = assets::attrib_hash64("progression_action");
    for (const auto& info : db_.vaults()) {
        if (info.path.find("/progressionbanks/") == std::string::npos) continue;
        const auto* vault = db_.vault(info.path);
        if (!vault) continue;
        std::set<std::uint64_t> parents;
        for (const auto& collection : vault->collections())
            if (collection.class_key == action_class && collection.parent) parents.insert(collection.parent);
        for (const auto& collection : vault->collections()) {
            if (collection.class_key != action_class || parents.contains(collection.key)) continue; // leaf collections only
            const Ref ref{vault, &collection, info.path};
            const auto* flag = db_.field(ref, kActionFlag);
            if (!flag || flag->array || flag->raw.empty() || flag->raw[0] == 0) continue;
            if (std::find(flagged_actions.begin(), flagged_actions.end(), collection.key) != flagged_actions.end()) continue; // already fired
            const auto name = vault->name(collection.key);
            if (name.empty() || name.starts_with("Hash_")) continue;
            activate_action(name);
        }
    }
    evaluate_actions();
}

// The natives whose effect is progression state (the rest of the table is in progression.cpp).
void Progression::bind_rewards() {
    // Unlock.UnlockProgressionReward(name, show = false) 0x82839958
    runtime_.bind("Unlock", "UnlockProgressionReward", [this](Call& call) {
        const auto name = call.string(1);
        const bool show = call.boolean(2);
        const auto key = key_of(name);
        const auto item = reward(key);
        if (!item) {
            say("PROGRESSION no reward named " + name);
            return 0; // a missing record does nothing at all
        }
        unlock(item->category, item->name);
        (show ? tracker.shown : tracker.last).push_back(key);
        Request request;
        request.name = "Unlock.UnlockProgressionReward";
        request.args = {name, show, static_cast<float>(item->category), item->name};
        host().request(request);
        return 0;
    });
    // Unlock.MilestoneEarned() 0x82839930: only keeps the reward flow pending.
    runtime_.bind("Unlock", "MilestoneEarned", [this](Call&) {
        ++tracker.milestones;
        host().request(Request{"Unlock.MilestoneEarned", {}, {}, nullptr});
        return 0;
    });
    // Unlock.UnlockTeammate() 0x82839A80: the next team member becomes active; members 1..4 also set the brand bits of the
    // challenge_team_brand records 0401_team_photo_teammate_1..4 (BitIndex 401..404).
    runtime_.bind("Unlock", "UnlockTeammate", [this](Call&) {
        const int n = teammates;
        if (n >= 5) return 0;
        teammates = n + 1;
        if (n >= 1) {
            const auto name = "040" + std::to_string(n) + "_team_photo_teammate_" + std::to_string(n);
            std::uint32_t bit = 400u + static_cast<std::uint32_t>(n);
            if (const auto brand = anywhere("challenge_team_brand", assets::attrib_hash64(name)))
                bit = brand_bit_index(db_, brand, bit);
            if (bit < 512) brand_bits[bit >> 3] |= static_cast<std::uint8_t>(1u << (bit & 7));
        }
        ++tracker.teammates;
        Request request;
        request.name = "Unlock.UnlockTeammate";
        request.args = {static_cast<float>(teammates)};
        host().request(request);
        return 0;
    });
    // TeamBrand.UnlockTier(assetName) 0x827D0140: the record's BitIndex in the 512-bit set (a missing record reads as 0).
    runtime_.bind("TeamBrand", "UnlockTier", [this](Call& call) {
        const auto name = call.string(1);
        std::uint32_t bit = 0;
        if (const auto brand = anywhere("challenge_team_brand", assets::attrib_hash64(name))) {
            bit = brand_bit_index(db_, brand, bit);
            if (runtime_.trace) {
                std::string fields;
                for (auto ref = brand; ref; ref = db_.parent(ref))
                    for (const auto& value : ref.collection->values) fields += ' ' + ref.db->name(value.field) + '=' + std::to_string(value.raw.size() >= 4 ? be32(value.raw, 0) : 0u);
                say("PROGRESSION challenge_team_brand " + name + " (" + brand.vault + "):" + fields);
            }
        } else {
            say("PROGRESSION no challenge_team_brand named " + name);
        }
        if (bit < 512) brand_bits[bit >> 3] |= static_cast<std::uint8_t>(1u << (bit & 7));
        Request request;
        request.name = "TeamBrand.UnlockTier";
        request.args = {name, static_cast<float>(bit)};
        host().request(request);
        return 0;
    });
}

std::size_t load_dlc_unlocks(Progression& progression, const std::vector<std::filesystem::path>& dlc_bigs) {
    std::size_t files = 0;
    for (const auto& big : dlc_bigs) try {
            const assets::BigArchive pack(big);
            for (const auto& entry : pack.entries()) {
                std::string path = entry.path;
                for (auto& c : path) c = c == 92 ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (!path.starts_with("data/unlocks/") || !path.ends_with(".unlock")) continue;
                const auto text = pack.read(entry);
                progression.load_unlock_file(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()));
                ++files;
            }
        } catch (const std::exception&) {
            // an unreadable pack has no unlocks
        }
    return files;
}

} // namespace skate3::challenge
