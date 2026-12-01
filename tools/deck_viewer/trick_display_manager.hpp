// SPDX-License-Identifier: GPL-3.0-only
// The TU3 trick-name display: the trick index / spin / flip feed of Sk8::Physics::PhysOutModule_Hud::Update 82775328
// into the TricksBackEnd (dword_83067070), and Sk8::FE::TrickDisplayManager::Update 825E4F40 / RefreshTrickDisplay
// 825E51A0, which compose the name the trickdisplay2 movie shows ("Kickflip 180 ", "FS 360 ", "BS Grab Backflip").
// Evidence: research/BODY_TRICKS.md (asm, RECOVERED unless noted). Pure logic: the caller supplies the lookups.
//
// Not ported here (unchanged elsewhere): the stance display (UpdateStance, eASCall 5, the 140-tick re-arm counter; the
// viewer publishes its own stance flags), the bail path (TricksBackEnd +184 -> RestartFromBail, CloseTrickDisplay), the
// trick statistics TricksBackEnd keeps.
#pragma once
#include "skate3/scoring.hpp"

#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::viewer::graph_skater {

struct TrickNameLookup {
    // TrickScoringSettings::LookupTrick: the scoring_trick collection by name; nullptr when unknown.
    std::function<const scoring::TrickSettings*(std::string_view collection)> trick;
    // gScorableInfo (0x820862A8 + 24 * id): GetScorableIDString / the trick type IsNollieTrick reads; nullptr when unknown.
    std::function<const scoring::ScorableInfo*(int id)> scorable;
    // GetPackedString(hash(TrickNameHal)): the collection's localized name.
    std::function<std::string(std::string_view collection)> trick_label;
    // LocalizerManager::GetPackedString(key).
    std::function<std::string(std::string_view key)> text;
};

class TrickNameDisplay {
public:
    struct Input {
        const scoring::ScoreState* state = nullptr;            // this tick's Scoring2 (state().hud)
        const std::vector<scoring::ScoreEvent>* events = nullptr; // this tick's TricksBegun / TricksCancelled
        bool riding_switch = false;  // PhysOut animation +0x9D -> TricksBackEnd +40 (82775818)
        bool riding_fakie = false;   // PhysOut animation +0x9B -> TricksBackEnd +44 (82775840)
        bool regular_stance = true;  // TrickDisplayManager +0xBB: the actor's vtable +128 == 0 (sub_825E4D68), the test
                                     // Lua GetIfSkaterIsRegularStance 8284B910 makes (fed: animation +0x9E, INFERRED)
    };
    struct Output { bool new_trick = false, modified_trick = false; }; // eASCall 1 RefreshTrickName / 2 RefreshTrickNameOnly

    explicit TrickNameDisplay(TrickNameLookup lookup) : lookup_(std::move(lookup)) {}

    // One game tick: PhysOutModule_Hud::Update's trick-display part, then TrickDisplayManager::Update.
    Output tick(const Input& in) {
        hud_update(in);
        return manager_update(in);
    }
    // TrickDisplayManager +0x1C mCurrentTrickName without the leading '#' (the movie API adds it).
    const std::string& name() const { return name_; }
    // The collection behind the current entry ("" for a spin entry or no trick).
    const std::string& current_trick() const { return current_; }
    int spins() const { return spins_; }
    int flips() const { return flips_; }

private:
    enum class Status { none = 0, start = 1, active = 2, landed = 3, restart_from_bail = 4 }; // eCurrentTrickUpdateStatus

    bool valid(const std::string& collection) const { return !collection.empty() && lookup_.trick && lookup_.trick(collection); }

    // PhysOutModule_Hud::Update 82775328, the parts that feed the trick display.
    void hud_update(const Input& in) {
        backend_switch_ = in.riding_switch; // TricksBackEnd +40 = animation +0x9D ? 1 : 0
        backend_fakie_ = in.riding_fakie;   // TricksBackEnd +44 = animation +0x9B
        if (!in.state) return;
        const auto& h = in.state->hud;
        // Scoring2 TricksBegun (+0xE0, element 0) else TricksCancelled (+0xD80, element 0; sets TricksBackEnd +241).
        const scoring::ScoreEvent* begun = nullptr; const scoring::ScoreEvent* cancelled = nullptr;
        // HOST, kept from the viewer's earlier name glue (TU3 names only announced and cancelled tricks; taps sit on the
        // ended list +0x408 and conversions on +0x730/+0xA58, which this code never reads): a tap names its trick as a
        // new entry, a conversion renames the current one.
        const scoring::ScoreEvent* tap = nullptr; const scoring::ScoreEvent* converted = nullptr;
        if (in.events)
            for (const auto& e : *in.events) {
                if (e.type == scoring::EventType::trick_begun && !begun) begun = &e;
                else if (e.type == scoring::EventType::trick_cancelled && !cancelled) cancelled = &e;
                else if (e.type == scoring::EventType::trick_ended && e.tap && !tap) tap = &e;
                else if (e.type == scoring::EventType::trick_converted && !converted) converted = &e;
            }
        const scoring::ScoreEvent* named = begun ? begun : cancelled ? cancelled : tap ? tap : converted;
        if (named) backend_cancelled_ = named == cancelled || named == converted;
        // Sequence begun (+0x3924, 827756A8): the next first spin opens its own entry again (module +0xD5 = 0).
        if (h.sequence_begun) spin_entry_open_ = false;
        if (h.wipeout_in_sequence) {
            // 82775864: TricksBackEnd +24 = 2, vtable +0x3C(2) = 825013A0: a valid current trick -> status 3 (Landed).
            // The trick, spin and flip feeds below are skipped this tick.
            if (valid(backend_index_)) status_ = Status::landed;
            return;
        }
        if (named) {
            backend_index_ = named->name;   // TricksBackEnd +20 (the first element's id when its settings are valid)
            status_ = Status::start;        // vtable +0x34 = 825012E8: TrickDisplayManager status 1
        }
        if (h.air_filled || h.hippy_jumping) { // +0x392C || +0x393C
            const int spins = h.hippy_jumping ? h.hippy_spin_180 : h.air_spin_180; // +0xD4 : +0x3018
            const int flips = h.hippy_jumping ? 0 : h.air_body_flips;              // 0 : +0x301C
            if (!spin_entry_open_ && spins != 0) { // module +0xD5: the sequence's first spin is an entry of its own
                spin_entry_open_ = true;
                backend_index_.clear();             // TricksBackEnd +20 = -1
                status_ = Status::start;
            }
            backend_spins_ = spins;                 // TricksBackEnd +52
            backend_flips_ = flips;                 // TricksBackEnd +56 (vtable +0x4C on a change is an empty stub)
        }
        // sub_827743A0: a sequence completed (+0x3922) without a bail (+0x3930 / +0x3926) -> TricksBackEnd vtable +0x5C =
        // 825019B8: TrickDisplayManager status 0, spins = flips = 0.
        if (h.sequence_completed && !h.wipeout_in_sequence && !h.just_entered_wipeout) {
            status_ = Status::none; spins_ = 0; flips_ = 0;
        }
    }

    // TrickDisplayManager::Update 825E4F40.
    Output manager_update(const Input& in) {
        switch (status_) {
        case Status::start:
            special_nollie_ = false;                           // +0xA9
            if (!last_) { backend_spins_ = 0; backend_flips_ = 0; } // last == 999: TricksBackEnd +48 / +52 / +56 = 0
            current_ = backend_index_;                          // +8
            is_new_ = !(last_ && *last_ == current_) && !backend_cancelled_; // +0x9D (else also +0xB8 allow context)
            refresh_ = true;                                    // +0x9F
            status_ = Status::active;
            last_ = current_;                                   // mLastTrickIndex
            if (!current_.empty()) allow_cab_ = backend_fakie_ && !switch_; // +0xBA from TricksBackEnd +44 and +0x14
            break;
        case Status::active:
            if (backend_spins_ != spins_) refresh_ = true;
            spins_ = backend_spins_;
            if (backend_flips_ != flips_) refresh_ = true;
            flips_ = backend_flips_;
            break;
        case Status::landed: status_ = Status::none; break;
        case Status::none: last_.reset(); break;               // mLastTrickIndex = 999
        case Status::restart_from_bail: return {};              // waits for the next Start
        }
        // sub_825E4D68: +0xBB regular stance, +0x14 switch from TricksBackEnd +40, +0x9E fakie from +44.
        regular_ = in.regular_stance;
        switch_ = backend_switch_;
        fakie_ = backend_fakie_;
        Output out;
        if (refresh_) out = refresh();
        return out;
    }

    // RefreshTrickDisplay 825E51A0 (gate +0xB9 = in game, set by FrontEndManager::StartInGame 825D9C9C: always here).
    Output refresh() {
        const auto text = [&](std::string_view key) { return lookup_.text ? lookup_.text(key) : std::string(key); };
        const auto label = [&](std::string_view collection) {
            return lookup_.trick_label ? lookup_.trick_label(collection) : std::string(collection);
        };
        // IsNollieTrick 82DA4EE8: gScorableInfo trick type 1 (air) or 2 (flip) and a name starting with 'n'.
        const auto nollie = [&](int id) {
            const auto* info = lookup_.scorable ? lookup_.scorable(id) : nullptr;
            return info && (info->type == scoring::TrickType::air || info->type == scoring::TrickType::flip) &&
                   !info->name.empty() && info->name[0] == 'n';
        };
        const int magnitude = std::abs(spins_);
        std::string base;
        bool accepts_spin = false, cab = false, flip_label = true;
        const scoring::TrickSettings* settings = current_.empty() || !lookup_.trick ? nullptr : lookup_.trick(current_);
        if (current_.empty()) { // no trick: "Air", or the spin itself
            if (spins_ != 0) {
                accepts_spin = true;
                const char* key;
                if (allow_cab_) {
                    cab = true; // the " " StringCat'd first is overwritten by the copied label
                    key = magnitude == 1 ? (spins_ > 0 ? "ID_TRICK_AUTHENTIC_FS_HALFCAB" : "ID_TRICK_AUTHENTIC_BS_HALFCAB")
                                         : (spins_ > 0 ? "ID_TRICK_AUTHENTIC_FS_CAB" : "ID_TRICK_AUTHENTIC_BS_CAB");
                } else if (!switch_) key = spins_ < 0 ? (regular_ ? "ID_TRICK_AIR_FS_SPIN" : "ID_TRICK_AIR_BS_SPIN")
                                                      : (regular_ ? "ID_TRICK_AIR_BS_SPIN" : "ID_TRICK_AIR_FS_SPIN");
                else key = spins_ < 0 ? (regular_ ? "ID_TRICK_AIR_BS_SPIN" : "ID_TRICK_AIR_FS_SPIN")
                                      : (regular_ ? "ID_TRICK_AIR_FS_SPIN" : "ID_TRICK_AIR_BS_SPIN");
                base = text(key);
            } else base = text("ID_TRICK_AIR");
        } else {
            if (settings) {
                using T = scoring::TrickType;
                const T t = settings->type;
                accepts_spin = (t == T::grab && settings->id != scoring::id::coffin) || t == T::air || t == T::flip ||
                               t == T::fingerflip || t == T::nocomply || t == T::hippyjump || t == T::boneless || t == T::footplant;
            }
            if (settings && settings->id == kSupermanId && flips_ != 0) { flip_label = false; base = text("ID_TRICK_GRAB_MIRACLE_WHIP"); }
            else base = label(current_);
        }
        if (settings) { // the second TrickScoringSettings(mCurrentTrickIndex) block
            const int id = settings->id, variant_id = settings->fakie_variant;
            if (nollie(id) && variant_id != scoring::kInvalidId) {
                // LookupTrick(GetScorableIDString(fakie variant)): a nollie trick riding switch xor fakie shows its variant.
                const auto* info = lookup_.scorable ? lookup_.scorable(variant_id) : nullptr;
                const std::string variant = info ? info->name : std::string();
                if (switch_ && !fakie_) { special_nollie_ = true; fakie_ = true; switch_ = false; base = label(variant); }
                else if (fakie_ && !switch_) { special_nollie_ = true; switch_ = true; fakie_ = false; base = label(variant); }
            }
            if (accepts_spin && allow_cab_ && !nollie(special_nollie_ ? variant_id : id)) {
                if (magnitude == 1) { base += " "; cab = true; base += text(spins_ > 0 ? "ID_TRICK_AUTHENTIC_FS_HALFCAB" : "ID_TRICK_AUTHENTIC_BS_HALFCAB"); }
                else if (magnitude >= 2) { base += " "; cab = true; base += text(spins_ > 0 ? "ID_TRICK_AUTHENTIC_FS_CAB" : "ID_TRICK_AUTHENTIC_BS_CAB"); }
            }
        }
        // "#%s %d " with |spins| x 180 when spinning and the trick accepts a spin (a half-cab shows no number), else "#%s ".
        if (spins_ != 0 && accepts_spin) {
            const bool number = !cab || magnitude >= 2;
            if (cab) fakie_ = false; // +0x9E = 0
            name_ = number ? base + " " + std::to_string(magnitude * 180) + " " : base + " ";
        } else name_ = base + " ";
        if (flip_label) {
            if (flips_ < 0) name_ += text("ID_TRICK_AIR_METRICS_BACKFLIP");
            else if (flips_ > 0) name_ += text("ID_TRICK_AIR_METRICS_FRONTFLIP");
        }
        if (name_.size() > kNameLimit) name_.resize(kNameLimit); // Snprintf / StringCat into the 128-byte +0x1C buffer
        Output out;
        (is_new_ ? out.new_trick : out.modified_trick) = true; // CallFunction(+0x9D ? 1 : 2)
        refresh_ = false; is_new_ = false;
        return out;
    }

    static constexpr int kSupermanId = 252;          // eScorableID_superman (0xFC, compared at 825E5288)
    static constexpr std::size_t kNameLimit = 126;    // 128 bytes with the '#' and the terminator

    TrickNameLookup lookup_;
    // TricksBackEnd (dword_83067070)
    std::string backend_index_;                       // +20 ("" = -1)
    int backend_spins_ = 0, backend_flips_ = 0;       // +52, +56
    bool backend_cancelled_ = false;                  // +241
    bool backend_switch_ = false, backend_fakie_ = false; // +40, +44
    bool spin_entry_open_ = false;                    // PhysOutModule_Hud +0xD5
    // TrickDisplayManager
    Status status_ = Status::none;                    // +0
    std::optional<std::string> last_;                 // mLastTrickIndex (nullopt = 999)
    std::string current_;                             // +8 mCurrentTrickIndex ("" = -1)
    int spins_ = 0, flips_ = 0;                       // +0xC, +0x10
    bool switch_ = false, fakie_ = false;             // +0x14, +0x9E
    bool is_new_ = false, refresh_ = false;           // +0x9D, +0x9F
    bool special_nollie_ = false;                     // +0xA9
    bool allow_cab_ = false, regular_ = true;         // +0xBA, +0xBB
    std::string name_;                                // +0x1C without the '#'
};

} // namespace skate3::viewer::graph_skater
