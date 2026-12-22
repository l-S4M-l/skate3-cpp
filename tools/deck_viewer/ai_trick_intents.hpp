#pragma once
// ==== missions ==== What TU3's AI writes for a recorded trick (PathController::GenerateTrickIntents 8246A2E0, the per-frame half
// 824696B8), from the game's own trick records instead of a hand-made list per grab.
//
// RECOVERED (TU3 code; the values are read from the user's db.big):
// * the trick state (+832) is the scorable's class (Node::GetTrickType 824545F0), its frame count (+904) starts at 0 on the
//   StartTrick node and goes up by one an update; an EndTrick node puts the state back to 0.
// * states 1 / 2 (pops), 3 (finger flips), 4 (grabs), 5 (grinds), 7 (no comply), 10 (hippy jump), 12 (boneless / fast plant) and 13
//   (foot plants) then write, every update, the trick record's own intents (82470ED0): Attrib class scoring_trick, collection =
//   the scorable's name, the array at layout +8 (up to 6 elements of 16 bytes: intent index, value, first frame, last frame or
//   below 0 for "to the end"). State 6 (hand plants) writes GrabWorld = 1, state 8 Manual, 9 the slide pair, 11 nothing.
// * the intent index goes through the name table at 82FCB260 (kIntentNames).
// * layout +144, the lead: such a trick (every grab, 15 frames) begins BEFORE its node. 824696B8 asks for it (+799) when the next
//   StartTrick is nearer than that, 8246A380 begins it on the following update unless an event node was passed on it, and its own node
//   then starts nothing (+840); no second one begins early until an EndTrick or an ordinary start (+798).
// * a pop is written only when its own record is a pop's too (layout +112 against the state, 824693E0).
// * a pop's scorable is swapped first (SetTrickIntent 82469448, the table's +8 column): the double, triple and quadruple flips to
//   the single one, the late flips to the ollie. The recorded id stays the one whose record is held (+844), so the late flip's own
//   intent comes from its record. A node whose swap is another FLIP writes nothing at all (StartAerialTrick 8246A114: the second
//   turn of a flip that is already running).
// * CalculateManualIntentValue 82469338: +0.5 for scorable 2 (nosemanual), -0.5 for 3 (tailmanual), 0 for any other.
#include "skate3/assets/attrib_vlt.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace skate3::viewer::ai_tricks {

inline constexpr std::array<const char*, 146> kIntentNames{
    "INVALID", "MarkGonzales", "DannyWay", "QuickOllie", "ForceBrake", "WipeOutRecover", "WipeOutRequest", "WipeOutPushOff",
    "GestureDownStart", "GestureLeftStart", "GestureRightStart", "GestureUpStart", "GestureDownHeld", "GestureLeftHeld",
    "GestureRightHeld", "GestureUpHeld", "RightPush", "LeftPush", "NewPush", "Pushing", "BodySpin", "LeftGroundGrab",
    "RightGroundGrab", "NewLeftGroundGrab", "NewRightGroundGrab", "LeftAirGrab", "RightAirGrab", "NewLeftAirGrab",
    "NewRightAirGrab", "NewDismount", "Dismount", "TweakX", "TweakY", "BoardAdjustAngle", "BoardAdjustMag", "AnticAngle",
    "AnticMag", "KickTurn", "Turn", "HardTurn", "GrindBalanceX", "Brake", "WipeoutGestureX", "WipeoutGestureY", "WipeoutControlX",
    "WipeoutControlY", "Slide", "LeftSlideStart", "RightSlideStart", "LeftSlide", "RightSlide", "Manual", "ManualBrake",
    "HardTurnCrouch", "Crouch", "HoldPattern", "GestureSpeed", "FrontFlip", "BackFlip", "NoInput", "Trick", "TrickHeight",
    "DontMirrorTrick", "SlideFs180", "SlideBs180", "AutoPumpAngle", "AutoPumpMag", "ExitGrind", "GrabWorld", "PhysGrindTranslation",
    "PhysGrindStabilityNudge", "PhysGrindUpDown", "PhysBodySpin", "HandPlantTweakX", "HandPlantTweakY", "HandPlantDismount",
    "HandPlantOneFootRight", "HandPlantOneFootLeft", "L_F_Kickflip", "L_B_Kickflip", "L_F_Heelflip", "L_B_Heelflip", "L_FS_Shuvit",
    "L_BS_Shuvit", "FingerFlip", "FS_Varial", "BS_Varial", "FingerFlipShuv", "FingerFlipVar", "Ollie", "U_Nollie", "U_L_F_Kickflip",
    "U_L_F_Heelflip", "U_L_B_Kickflip", "U_L_B_Heelflip", "U_Fingerflip", "U_Kickflip", "U_Heelflip", "U_N_Kickflip",
    "U_N_Heelflip", "DarkCatch", "NewDarkCatch", "Kickflip", "Heelflip", "N_Kickflip", "N_Heelflip", "Hardflip", "InwardHeelflip",
    "VarialKickflip", "VarialHeelflip", "PopShuvit", "FSPopShuvit", "FS360PopShuvit", "ToggleOffBoardState",
    "NewToggleOffBoardState", "AI_ForceOffBoard", "OB_BipedWorldZ", "OB_BipedWorldX", "OB_BipedStickMag", "OB_Mag", "OB_Steer",
    "OB_MagHeld", "OB_Jump", "OB_Sprint", "OB_MOMag", "OB_MOSteer", "OB_ObjectMvZ", "OB_ObjectMvX", "OB_ObjectMvRot", "OB_LookAtX",
    "OB_LookAtY", "OB_HoldBoard", "OB_DropBoard", "OB_ThrowBoard", "OB_RetrieveBoard", "OB_WalkForward", "OB_WalkForwardRight",
    "OB_WalkRight", "OB_WalkBackwardRight", "OB_WalkBackward", "OB_WalkBackwardLeft", "OB_WalkLeft", "OB_WalkForwardLeft",
    "OB_DoAirBodyTweak", "OB_AirBodyTweakX", "OB_AirBodyTweakY",
};

struct Hold { const char* intent = ""; float value = 0.f; std::int32_t from = 0, to = -1; };
struct Record { std::vector<Hold> holds; std::int32_t lead = 0; std::int32_t cls = 0; }; // layout +8, +144, +112

// The class's records by the hash of their collection's name.
class Table {
public:
    static Table load(const assets::AttribDatabase& db) {
        Table out;
        const auto key = assets::attrib_hash64("scoring_trick");
        const auto* cls = db.find_class(key);
        if (!cls) return out;
        const assets::AttribFieldDef *held = nullptr, *lead = nullptr, *cls_field = nullptr;
        for (const auto& f : cls->fields) {
            if (f.in_layout() && f.is_array() && f.offset == 8) held = &f;
            if (f.in_layout() && !f.is_array() && f.offset == 144) lead = &f;
            if (f.in_layout() && !f.is_array() && f.offset == 112) cls_field = &f;
        }
        const auto word = [](std::span<const std::uint8_t> b, std::size_t at) {
            return at + 4 > b.size() ? 0u : (std::uint32_t{b[at]} << 24) | (std::uint32_t{b[at + 1]} << 16) | (std::uint32_t{b[at + 2]} << 8) | b[at + 3];
        };
        for (const auto& c : db.collections()) {
            if (c.class_key != key) continue;
            Record r;
            if (held)
                if (const auto f = db.resolve_field(c, held->key); f && f->value && f->value->array)
                    for (const auto& e : f->value->array->items) {
                        const auto index = word(e, 0);
                        if (e.size() < 16 || index == 0 || index >= kIntentNames.size()) continue; // 0 = INVALID: 82470F9C skips it
                        r.holds.push_back({kIntentNames[index], std::bit_cast<float>(word(e, 4)), static_cast<std::int32_t>(word(e, 8)), static_cast<std::int32_t>(word(e, 12))});
                    }
            if (lead)
                if (const auto f = db.resolve_field(c, lead->key); f && f->value) r.lead = f->value->as_int32();
            if (cls_field)
                if (const auto f = db.resolve_field(c, cls_field->key); f && f->value) r.cls = f->value->as_int32();
            out.records_[c.key] = std::move(r);
        }
        return out;
    }
    const Record* find(std::string_view scorable) const {
        const auto i = records_.find(assets::attrib_hash64(scorable));
        return i == records_.end() ? nullptr : &i->second;
    }
    std::size_t size() const { return records_.size(); }

private:
    std::unordered_map<std::uint64_t, Record> records_;
};

// SetTrickIntent 82469448's swap (the scorable table's +8 column, 820862A8) by name: skate3_npc_line_replay compares it with the
// table of the user's image, all 332 rows.
inline std::string swapped(const std::string& scorable) {
    const std::string bare = scorable.rfind("n_", 0) == 0 ? scorable.substr(2) : scorable;
    if (bare.rfind("late", 0) == 0 && bare != "lateflip_darkcatch") return "ollie";
    for (const char* flip : {"kickflip", "heelflip"})
        if (bare.rfind(flip, 0) == 0 && bare.size() == 9 && bare[8] >= '2' && bare[8] <= '4') return scorable.substr(0, scorable.size() - 1);
    return scorable;
}

// CalculateManualIntentValue 82469338, for the manual itself and for the one that is coming.
inline float manual_value(std::string_view scorable) { return scorable == "nosemanual" ? 0.5f : scorable == "tailmanual" ? -0.5f : 0.f; }

// The states whose record is written every update (the jump table at 824698F8).
inline bool writes_record(int state) { return (state >= 1 && state <= 5) || state == 7 || state == 10 || state == 12 || state == 13; }

// 82470ED0: the record's intents on frame `frame` of the trick.
template <class Out> void write_record(const Record& r, std::int32_t frame, Out& out) {
    for (const auto& h : r.holds)
        if (frame >= h.from && (h.to < 0 || frame <= h.to)) out.emplace_back(h.intent, h.value);
}

// The trick a skater's recorded line is in: +832 the state, the record of +844, +904 the updates since its node.
struct Running {
    int state = 0;
    const Record* record = nullptr;
    std::int32_t frame = 0;
    std::string pop;    // states 1 / 2: the intent the StartTrick update writes ("" = none), beside Trick, GestureSpeed, TrickHeight, DontMirrorTrick
    float manual = 0.f; // state 8: +836
    bool soon = false, early = false; // +799, +798
    std::size_t node = 0;             // +840: the node whose trick has begun (events up to it are done)
    int since_state = 0;              // the state that has run since node `since` (a hand plant's variants follow one another as tricks of their own)
    std::size_t since = 0;
    bool frontside = false;           // "fs_...": the plant's side

    // A StartTrick node (GenerateTrickIntents 8246A2E0): it replaces whatever trick ran before.
    void start(const Table& table, int cls, const std::string& scorable) {
        state = cls;
        frame = 0;
        pop.clear();
        if (cls != since_state) frontside = scorable.rfind("fs", 0) == 0;
        if (cls == 1 || cls == 2) {
            const auto own = swapped(scorable);
            if (own != scorable && own != "ollie") return;
            const auto* r = table.find(own);
            if (!r || (r->cls != 1 && r->cls != 2)) return;
            pop = own;
        } else if (cls == 8) manual = manual_value(scorable);
        record = table.find(scorable);
    }
    // An EndTrick node, or the line is left.
    void end() { state = 0; pop.clear(); manual = 0.f; early = false; since_state = 0; }
    // The trick of node `n` has begun, at the node or before it.
    void began(std::size_t n) {
        node = n;
        early = std::exchange(soon, false);
        if (state != since_state) { since_state = state; since = n; }
    }
    // The look ahead: the scorable of the next StartTrick node within 60 frames and how far it is (below 0: none).
    void look(const Table& table, std::string_view next, float frames) {
        if (frames < 0.f) { soon = false; return; }
        if (early) return;
        if (const auto* r = table.find(next); r && r->lead > 0 && frames < static_cast<float>(r->lead)) soon = true;
    }
    // One update's intents (824696B8), without the powerslide pair (state 9: its start side needs the steering error).
    template <class Out> void write(Out& out) {
        if (writes_record(state) && record) write_record(*record, frame, out);
        if (state == 6) out.emplace_back("GrabWorld", 1.f);
        if (state == 8 && manual != 0.f) out.emplace_back("Manual", manual);
    }
};

// GetNextEvent 82456550 for StartTrick, 60 frames ahead (CheckForImpendingTrick 824691A0): the node, 0 for none.
template <class Path> std::size_t next_start(const Path& line, std::size_t at, float seconds) {
    for (std::size_t n = at + 1; n < line.nodes.size() && (line.time[n] - seconds) * 60.f < 60.f; ++n)
        if (line.nodes[n].event == 1) return n;
    return 0;
}

// What TU3's plant managers (HandPlantManager, FootPlantManager: plants.hpp) publish to the graphs. A replayed line has none; HOST: the
// recording stands in for them, as the recorded name does for a grind.
// * Hand plant (physics state 600, IsHandPlanting): from its StartTrick node to its EndTrick. The managers' phase counts down to the top
//   of the body's arc over the coping; here the top is halfway between that node and the moment the recorded skater is back at its height.
// * Foot plant (601, IsFootPlanting): the recording leaves the air for the 8 or so frames the foot is down, 15 frames after its node.
struct Plant {
    std::uint32_t state = 0;    // 600, 601 or 0
    bool frontside = false;
    float phase = 0.f;          // 600: seconds to the top, negative after it
    float contact = 0.f;        // seconds to the foot's contact, 0 when none is coming
    float duration = 0.f;       // 601: how long it is down
};
template <class Path> Plant plant_of(const Running& r, const Path& line, float seconds) {
    Plant out;
    const auto& n = line.nodes;
    if (r.state != r.since_state || r.since >= n.size()) return out;
    std::size_t k = r.since;
    if (r.state == 6) {
        for (++k; k + 1 < n.size() && !(n[k].position[1] < n[r.since].position[1] && line.time[k] > line.time[r.since] + 0.25f);) ++k;
        out.state = 600;
        out.frontside = r.frontside;
        out.phase = 0.5f * (line.time[r.since] + line.time[(std::min)(k, n.size() - 1)]) - seconds;
    } else if (r.state == 13) {
        while (k < n.size() && (n[k].flags & 4)) ++k;
        std::size_t up = k;
        while (up < n.size() && !(n[up].flags & 4)) ++up;
        if (up >= n.size()) return out;
        if (seconds < line.time[k]) out.contact = line.time[k] - seconds;
        else if (seconds < line.time[up]) { out.state = 601; out.duration = line.time[up] - line.time[k]; }
    }
    return out;
}

// A hippy jump (state 10): seconds until the recorded skater is back on his board, below 0 when he is on it (HOST: the recording again).
template <class Path> float back_on_board(const Path& line, std::size_t i, float seconds) {
    if (!(line.nodes[i].flags & 8)) return -1.f;
    while (i < line.nodes.size() && (line.nodes[i].flags & 8)) ++i;
    return i < line.nodes.size() ? (std::max)(0.f, line.time[i] - seconds) : -1.f;
}

// The recorded grind's name for the graphs' IsGrinding: a grind with a grab (or a double / tail / nose press) is the same grind with
// that intent held, and the graphs name only the grind (grinding.xml, Grinds.xml). In TU3 the name comes from the skater's own
// contact; HOST: a replayed line has none, so the recorded one stands in for it.
inline std::string grind_of(const std::string& scorable) {
    std::string out = scorable;
    for (const char* held : {"_fsgrab", "_bsgrab", "_nosegrab", "_tailgrab", "_double", "_tail", "_nose"})
        if (out.size() > std::strlen(held) && out.compare(out.size() - std::strlen(held), std::string::npos, held) == 0) { out.resize(out.size() - std::strlen(held)); break; }
    for (auto& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

} // namespace skate3::viewer::ai_tricks
