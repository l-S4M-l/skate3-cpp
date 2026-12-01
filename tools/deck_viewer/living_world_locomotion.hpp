#pragma once
// ==== living world ==== Pedestrian locomotion: how a pedestrian's animation is chosen and blended. A port of TU3's
// IntentGen (Sk8::LivingWorld::IntentGen: desired speed -> locomotion intents, turn intents, rotate-to-target) and of the
// locomotion states of the pedestrian motion graph (miscload.big data/state/livingworldentities/pedestrian/
// MotionGraph_Pedestrian.xml + motiongraph/*.xml), driven by the retail animation attributes
// (db.big skatercollections livingworld_entity_animation). Evidence: research/LIVING_WORLD.md "Pedestrian locomotion".
//
// RECOVERED:
// - IntentGen::UpdateBaseLocomotion 82E29D98: the desired speed s (+0.25 when above 1.0) picks the last row of the
//   set's tLocomotionSpeedIntentMapping (field 9C9A4F2CB1CC45DE: {Velocity, Major, Minor, AllowableTurn[5]}) with
//   Velocity <= s; it only runs while no turn and no transition is in progress (the graph's LocomotionTurnComplete /
//   LocomotionTransition behaviours 826AE138 / 826AE158 / 826AE1A0 open and close that gate).
// - DetermineOverrideTurningIntents 82E2A500: a bearing to the target direction of 25 / 70 / 115 / 160 degrees or more adds
//   TurnLeft|Right45 / 90 / 135 or ReverseLeft|Right, when the previous row's Major is in the new row's AllowableTurn
//   list; a turn intent switches the stage's rotate-to-target off.
// - Rotate-to-target (Pedestrian::UpdateTargetTransform 82E36D70 -> LivingWorldOrientationOps::RotateToTarget 82E16EF8):
//   after the root motion the facing turns toward the stage's target direction by at most kDefaultMaxRotation 4.25
//   degrees a call (820640F0), and not at all for a step of kMinRotateToTargetAngle 1.0 degree or less (82063AC8).
// - The graph: state priority ChaseRun > Shuffle > Idle > Walk (Walk is the default); a change of base state plays the
//   entered state's Into clip (Stand2Walk 0.25 s blend, left 0.03 s before its end; Walk2Stand / Shuffle2Stand /
//   ChaseRun2Stand 0.15 s, left at 0.1 s; Stand2Shuffle / Stand2ChaseRun 0.25 s, left at 0.1 s; with a turn intent the
//   turn variant WalkTurnR* / StandTurnR* / ShuffleTurnR* / Stand2ChaseRunR*, 0.15 s, left at 0.1 s, which also completes
//   the turn at its start: template blendedtransition.xml); a turn inside a base state plays its turn clip (0.15 s) and
//   completes the turn 0.1 s before the clip ends (blendedturn.xml); both wait for a branch window of the clip playing
//   when that clip has windows (tAnimAttributes: foot-plant time windows; BranchWindowEnabled 8269D658,
//   InTurnBranchWindow 8269D5F8); cycles blend in over 0.1 s; left turns are the right clips mirrored (mirrorOverride).
// - Packets (IntentGen::SuggestNextIntent 82E29760): Avoid (step / jump aside, 0.1 s blend, over 0.01 s before the clip
//   ends, then base locomotion with the previous mapping "FromPacket" and LastState Avoid: Walk.WalkInto plays
//   Stand2Walk), Collision standing (0.3 s), Knockdown (fall 0.4 s -> ground cycle 0.1 s -> on Recover the get-up 0.1 s).
// INFERRED: UpdateTargetTransform runs once a 60 Hz simulation tick (4.25 degrees a tick, 255 degrees a second); the turn
//   clips' handedness is read from each clip's own root rotation instead of trusting the R in its name; a pedestrian
//   whose desired speed stays between rows keeps its last row.
// HOST: a branch-window wait gives up after 2 s; the idle clip is re-drawn from IdleBasicCyc when it comes round
//   (cycleSwappingPercentage 0.5 is not decoded); RegisteredFrameOffset (the walk cycle's start phase) is 0.
#include "living_world.hpp"
#include "skate3/assets/attrib_vlt.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::living_world {

// One clip of an animation key with its branch windows (Anim::tAnimAttributes: name pointer, three words, the window
// count at +16, then {start, end, unused} seconds from +20; a Text key has no windows).
struct AnimClip {
    std::string name;
    std::vector<std::array<float, 2>> windows;
};
struct SpeedRow {
    float velocity = 0.f;
    std::string major, minor;
    std::array<std::string, 5> turns; // the previous Major intents a turn is allowed from ("" ends the list)
};

// A livingworld_entity_animation collection (default, female, bum, zombie ...): the speed table and the clip keys the
// locomotion and reaction states play, child values over the parent chain's. Clips the bank does not have are dropped
// (granny's GRAN_* clips are in no shipped bank).
class AnimSet {
public:
    std::string name;
    std::vector<SpeedRow> rows;
    float recovery = 2.f; // seconds on the ground before the get-up

    const std::vector<AnimClip>* list(std::string_view key) const {
        const auto it = keys_.find(std::string(key));
        return it != keys_.end() && !it->second.empty() ? &it->second : nullptr;
    }
    const AnimClip* pick(std::string_view key, std::mt19937& rng) const {
        const auto* l = list(key);
        return l ? &(*l)[std::uniform_int_distribution<std::size_t>(0, l->size() - 1)(rng)] : nullptr;
    }
    std::size_t key_count() const { return keys_.size(); }
    // UpdateBaseLocomotion: s += 0.25 above 1.0, then the last row whose Velocity is not above it.
    const SpeedRow* row(float speed) const {
        if (speed > 1.f) speed += 0.25f;
        for (std::size_t i = rows.size(); i-- > 0;)
            if (speed >= rows[i].velocity) return &rows[i];
        return nullptr;
    }

    static constexpr const char* kKeys[] = {
        "FwdWalkCyc", "FwdBriskWalkCyc", "FwdShuffleCyc", "FwdChaseRunCyc", "FwdChaseRunSlowCyc", "FwdChaseRunFastCyc", "IdleBasicCyc",
        "Stand2Walk", "Walk2Stand", "Stand2Shuffle", "Shuffle2Stand", "Stand2ChaseRun", "ChaseRun2Stand",
        "WalkTurnR45", "WalkTurnR90", "WalkTurnR135", "WalkTurnR180", "StandTurnR45", "StandTurnR90", "StandTurnR135", "StandTurnR180",
        "ShuffleTurnR45", "ShuffleTurnR90", "ShuffleTurnR135", "ShuffleTurnR180", "ChaseRunTurnR45", "ChaseRunTurnR90", "ChaseRunTurnR135", "ChaseRunTurnR180",
        "Stand2ChaseRunR45", "Stand2ChaseRunR90", "Stand2ChaseRunR135", "Stand2ChaseRunR180",
        "AvoidStepForward", "AvoidStepBack", "AvoidStepLeft", "AvoidJumpForward", "AvoidJumpBack", "AvoidJumpLeft",
        "CollisionBackStanding", "CollisionFwdStanding", "CollisionLeftStanding",
        "WipeoutBackFall", "WipeoutFwdFall", "WipeoutLeftFall", "WipeoutBackGroundCyc", "WipeoutFwdGroundCyc", "WipeoutLeftGroundCyc",
        "WipeoutBackGetUp", "WipeoutFwdGetUp", "WipeoutLeftGetUp", "ZombieChannel"};

    // The collection read from the retail attribute database (db.big). Throws when the collection is missing. `extra`: more keys
    // to read besides kKeys (the takedown records' animation names, System::load_chase_data).
    static AnimSet load(const assets::AttribDatabase& db, std::string_view collection, const ClipBank& bank, std::span<const std::string> extra = {}) {
        const auto* c = db.find_collection("livingworld_entity_animation", collection);
        if (!c) throw std::runtime_error("living world: no livingworld_entity_animation collection " + std::string(collection));
        const auto be32 = [](std::span<const std::uint8_t> b, std::size_t at) {
            return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | std::uint32_t(b[at + 3]);
        };
        AnimSet set;
        set.name = std::string(collection);
        if (const auto f = db.resolve_field(*c, 0x9C9A4F2CB1CC45DEull); f && f->value && f->value->array)
            for (const auto& item : f->value->array->items) {
                if (item.size() < 32) continue;
                SpeedRow r;
                r.velocity = std::bit_cast<float>(be32(item, 0));
                r.major = f->value->heap_string(be32(item, 4));
                r.minor = f->value->heap_string(be32(item, 8));
                for (std::size_t k = 0; k < 5; ++k) r.turns[k] = f->value->heap_string(be32(item, 12 + 4 * k));
                set.rows.push_back(std::move(r));
            }
        // WipeoutAttemptRecoveryTime (PedestrianColliding::UpdateKnockdownFallingCollisionState 8269E058 counts its
        // RecoveryTimer down from it; INFERRED: the field whose key ends 63CE2BEC, the attribute key that state reads).
        if (const auto f = db.resolve_field(*c, 0xA062915263CE2BECull); f && f->value && !f->value->array && f->value->raw.size() >= 4)
            set.recovery = std::clamp(f->value->as_float(), 0.f, 10.f);
        const auto load_key = [&](const std::string& key) {
            const auto f = db.resolve_field(*c, std::string_view(key));
            if (!f || !f->value) return;
            const auto& v = *f->value;
            std::vector<AnimClip> clips;
            const auto add = [&](std::span<const std::uint8_t> item) {
                if (item.size() < 4) return;
                AnimClip clip;
                clip.name = v.heap_string(be32(item, 0));
                if (!v.is_text() && item.size() >= 20) {
                    const auto n = std::min<std::uint32_t>(be32(item, 16), 3u);
                    for (std::uint32_t i = 0; i < n && item.size() >= 28 + 12 * static_cast<std::size_t>(i); ++i) {
                        const float start = std::bit_cast<float>(be32(item, 20 + 12 * i)), end = std::bit_cast<float>(be32(item, 24 + 12 * i));
                        if (start >= 0.f && end >= start) clip.windows.push_back({start, end});
                    }
                }
                if (!clip.name.empty() && bank.has_clip(clip.name)) clips.push_back(std::move(clip));
            };
            if (v.array) for (const auto& item : v.array->items) add(item);
            else add(v.raw);
            if (!clips.empty()) set.keys_[key] = std::move(clips);
        };
        for (const char* key : kKeys) load_key(key);
        for (const auto& key : extra) load_key(key);
        return set;
    }
    // Without db.big: the retail `default` collection's rows and the core keys, with `prefix` (NPC / FEM / BUM) clips
    // where the bank has them (a copy of the retail values above, used only when the database cannot be read).
    static AnimSet builtin(std::string_view prefix, const ClipBank& bank) {
        AnimSet set;
        set.name = "builtin " + std::string(prefix);
        set.rows = {{0.f, "Idle", "", {"Idle", "FromPacket", "Run", "Walk", "Shuffle"}},
                    {1.f, "Shuffle", "", {"Idle", "Walk", "Shuffle", "FromPacket", "ChaseRun"}},
                    {2.f, "Walk", "", {"Idle", "Walk", "FromPacket", "Shuffle", ""}},
                    {4.f, "Walk", "Brisk", {"Idle", "Walk", "FromPacket", "Run", ""}},
                    {8.f, "ChaseRun", "", {"Idle", "Walk", "ChaseRun", "Tired", "Shuffle"}}};
        struct Entry { const char* key; const char* suffix; std::vector<std::array<float, 2>> windows; };
        const std::vector<Entry> entries = {
            {"FwdWalkCyc", "_WNDR_WLK_N_0_CYC", {{0.f, 0.051f}, {0.4166f, 0.584f}, {1.f, 1.134f}}},
            {"FwdBriskWalkCyc", "_WNDR_WLKBRSK_N_0_CYC", {{0.f, 0.05f}, {0.4166f, 0.5f}, {0.9f, 0.95f}}},
            {"FwdShuffleCyc", "_WNDR_SHUFL_N_0_CYC", {{0.f, 0.084f}, {0.583f, 0.834f}, {1.25f, 1.46f}}},
            {"FwdChaseRunCyc", "_CHASE_RUN_N_0_CYC", {{0.f, 0.034f}, {0.166f, 0.23f}, {0.416f, 0.467f}}},
            {"IdleBasicCyc", "_WNDR_STND_IDLE1_0_CYC", {}}, {"IdleBasicCyc", "_WNDR_STND_IDLE2_0_CYC", {}},
            {"Stand2Walk", "_WNDR_STND2WLK_N_0_N", {{0.f, 0.25f}, {0.833f, 0.917f}}}, {"Walk2Stand", "_WNDR_WLK2STND_N_0_N", {}},
            {"Stand2Shuffle", "_WNDR_STND2SHUFL_N_0_N", {}}, {"Shuffle2Stand", "_WNDR_SHUFL2STND_N_0_N", {}},
            {"Stand2ChaseRun", "_CHASE_STND2RUN_N_0_N", {}}, {"ChaseRun2Stand", "_CHASE_RUN2STND_N_0_N", {}},
            {"WalkTurnR45", "_WNDR_STND2WLK_R_45_N", {}}, {"WalkTurnR90", "_WNDR_STND2WLK_R_90_N", {}},
            {"WalkTurnR135", "_WNDR_STND2WLK_R_135_N", {}}, {"WalkTurnR180", "_WNDR_STND2WLK_R_180_N", {}},
            {"StandTurnR45", "_WNDR_STND_R_45_N", {}}, {"StandTurnR90", "_WNDR_STND_R_90_N", {}},
            {"StandTurnR135", "_WNDR_STND_R_135_N", {}}, {"StandTurnR180", "_WNDR_STND_R_180_N", {}},
            {"ChaseRunTurnR45", "_CHASE_RUN_R_45_N", {}}, {"ChaseRunTurnR90", "_CHASE_RUN_R_90_N", {}},
            {"ChaseRunTurnR135", "_CHASE_RUN_R_135_N", {}}, {"ChaseRunTurnR180", "_CHASE_RUN_R_180_N", {}},
            {"AvoidStepForward", "_AVOID_SML_F_0_N", {}}, {"AvoidStepBack", "_AVOID_SML_B_0_N", {}}, {"AvoidStepLeft", "_AVOID_SML_L_0_N", {}},
            {"AvoidJumpForward", "_AVOID_BIG_F_0_N", {}}, {"AvoidJumpBack", "_AVOID_BIG_B_0_N", {}}, {"AvoidJumpLeft", "_AVOID_BIG_L_0_N", {}},
            {"CollisionBackStanding", "_HRL_STND_B_0_N", {}}, {"CollisionFwdStanding", "_HRL_STND_F_0_N", {}}, {"CollisionLeftStanding", "_HRL_STND_L_0_N", {}},
            {"WipeoutBackFall", "_HRH_STND_B_0_N", {}}, {"WipeoutFwdFall", "_HRH_STND_F_0_N", {}}, {"WipeoutLeftFall", "_HRH_STND_L1_0_N", {}},
            {"WipeoutBackGroundCyc", "_HRH_GRND_B_0_CYC", {}}, {"WipeoutFwdGroundCyc", "_HRH_GRND_F_0_CYC", {}}, {"WipeoutLeftGroundCyc", "_HRH_GRND_L1_0_CYC", {}},
            {"WipeoutBackGetUp", "_HRH_GETUP_B_0_N", {}}, {"WipeoutFwdGetUp", "_HRH_GETUP_F_0_N", {}}, {"WipeoutLeftGetUp", "_HRH_GETUP_L1_0_N", {}},
            {"ZombieChannel", "!ZOMBIE_WNDR_CHN_N_0_CYC", {}}};
        for (const auto& e : entries) {
            std::string clip;
            if (e.suffix[0] == '!') clip = e.suffix + 1; // a whole name
            else for (const auto& base : {std::string(prefix), std::string("NPC")})
                if (clip.empty() && bank.has_clip(base + e.suffix)) clip = base + e.suffix;
            if (!clip.empty() && bank.has_clip(clip)) set.keys_[e.key].push_back({clip, e.windows});
        }
        return set;
    }

private:
    std::unordered_map<std::string, std::vector<AnimClip>> keys_;
};

class Locomotion {
public:
    enum class Base : std::uint8_t { idle, walk, shuffle, chase };
    // cycle: a base state's cycle; into_wait / into: entering another base state (its Into: branch-window wait, then the
    // transition clip); turn_wait / turn: a turn inside the base state; packet: an Avoid / Collision packet owns the pose.
    enum class Phase : std::uint8_t { cycle, into_wait, into, turn_wait, turn, packet };
    // attack / attack_out: the takedown intent packet (TU3 monitored intent "ActiveTakedown": stage 0 the attack clip, stage 1 its
    // Success or Fail clip; AttemptTakeDownTargetable::Begin 826A49D8).
    enum class Packet : std::uint8_t { none, avoid, stumble, fall, down, getup, attack, attack_out };
    // What the navigation asks for this tick.
    struct Drive {
        float speed = 0.f;          // the desired speed (the nav's |steer| + 0.4, or a nav modifier's suggested speed)
        bool has_direction = false; // a target direction exists
        float dx = 0.f, dz = 1.f;   // its unit x / z
    };
    static constexpr float kMaxRotation = 4.25f * 0.017453293f, kMinRotation = 1.f * 0.017453293f;

    Base base() const { return base_; }
    Phase phase() const { return phase_; }
    Packet packet() const { return packet_; }
    bool in_packet() const { return phase_ == Phase::packet; }
    // Standing in the idle cycle with nothing pending.
    bool standing() const { return phase_ == Phase::cycle && base_ == Base::idle; }
    int turn() const { return turn_; }
    const std::string& major() const { return major_; }

    // A new pedestrian: straight into a cycle, at a random point of it.
    void start(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, bool walking) {
        *this = Locomotion{};
        base_ = walking ? Base::walk : Base::idle;
        major_ = prev_major_ = walking ? "Walk" : "Idle";
        play_cycle(actor, bank, set, rng, 0.f, true);
    }
    // The animation set changed under the pedestrian (OverrideAnimData: zombie mode on or off): its base cycle from the new set.
    void refresh(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng) {
        if (phase_ == Phase::packet) return;
        if (phase_ != Phase::cycle) { base_ = phase_ == Phase::into || phase_ == Phase::into_wait ? into_ : base_; finish_turn(); transition_complete_ = true; phase_ = Phase::cycle; }
        play_cycle(actor, bank, set, rng, 0.25f, false);
    }

    // One simulation tick, before the actor advances: the intents from the drive, then the graph.
    void update(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, float dt, const Drive& drive) {
        if (phase_ == Phase::packet) { update_packet(actor, bank, set, rng, dt, drive); return; }
        if (turn_complete_ && transition_complete_) intents(actor, set, drive);
        const Base want = base_of(major_);
        switch (phase_) {
        case Phase::cycle:
            if (want != base_) enter(actor, bank, set, rng, want);
            else if (turn_ != 0) {
                if (has_windows()) { phase_ = Phase::turn_wait; wait_ = 0.f; }
                else begin_turn(actor, bank, set, rng);
            } else if (want_minor_ != minor_) { // Walk default <-> Brisk, ChaseRun Slow / default / Fast: at a branch window
                wait_ += dt;
                if (in_window(actor) || wait_ > kWaitLimit) { wait_ = 0.f; play_cycle(actor, bank, set, rng, 0.1f); }
            } else if (base_ == Base::idle && actor.clip && actor.loop && actor.time + dt > bank.period(*actor.clip) && set.list("IdleBasicCyc") &&
                       set.list("IdleBasicCyc")->size() > 1)
                play_cycle(actor, bank, set, rng, 0.25f); // HOST: the next idle of the list as this one comes round
            break;
        case Phase::into_wait:
            wait_ += dt;
            if (want == base_) { phase_ = Phase::cycle; wait_ = 0.f; break; } // the intent went back before the transition began
            into_ = want;
            if (in_window(actor) || wait_ > kWaitLimit) begin_into(actor, bank, set, rng);
            break;
        case Phase::into:
            if (actor.remaining() <= exit_in_) {
                base_ = into_;
                transition_complete_ = true;
                phase_ = Phase::cycle;
                play_cycle(actor, bank, set, rng, 0.1f);
            }
            break;
        case Phase::turn_wait:
            wait_ += dt;
            if (want != base_) enter(actor, bank, set, rng, want);
            else if (in_window(actor) || wait_ > kWaitLimit) begin_turn(actor, bank, set, rng);
            break;
        case Phase::turn:
            if (actor.remaining() <= exit_in_) { // TurnComplete: LocomotionTurnComplete, then the base cycle
                finish_turn();
                phase_ = Phase::cycle;
                play_cycle(actor, bank, set, rng, 0.1f);
            }
            break;
        case Phase::packet: break;
        }
    }
    // After the actor advanced (root motion first): the rotate-to-target of the tick.
    void rotate(Pedestrian& actor) const {
        if (phase_ == Phase::packet || !rotate_) return;
        const auto& w = actor.world;
        const float error = std::remainder(std::atan2(rot_x_, rot_z_) - std::atan2(w[8], w[10]), 6.2831853f);
        const float step = std::min(std::abs(error), kMaxRotation);
        if (step <= kMinRotation) return;
        actor.world = render::multiply(actor.world, yaw(error < 0.f ? -step : step));
    }

    // Avoid packet (Pedestrian::CreateStepAvoidIntentPacket 82E36C18 / CreateJumpAvoidIntentPacket 82E36B58): a step or a
    // jump toward `side` ('F', 'B', 'L', 'R': right plays the left clip mirrored). False when it cannot start.
    bool avoid(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, bool jump, char side) {
        if (phase_ == Phase::packet) return false;
        const char* key = jump ? (side == 'F' ? "AvoidJumpForward" : side == 'B' ? "AvoidJumpBack" : "AvoidJumpLeft")
                               : (side == 'F' ? "AvoidStepForward" : side == 'B' ? "AvoidStepBack" : "AvoidStepLeft");
        const AnimClip* clip = set.pick(key, rng);
        if (!clip) return false;
        actor.play(bank, clip->name, 0.f, false, side == 'R', 0.1f);
        begin_packet(Packet::avoid, clip);
        return true;
    }
    // Collision packet, standing (Collision.Standing.Colliding.From*): pushed toward `side`, the pedestrian staggers and stays up.
    // The motion graph's Attack<direction> state (motiongraph/template/attack.xml): PlayAttack plays the attack animation with
    // blendTime 0.1 and its mirrorOverride until it will expire in 0.03 s (kAttackExit); then TakedownSuccessful / TakedownFailed
    // plays the Success / Fail animation, blendTime 0.1, to its end.
    static constexpr float kAttackExit = 0.03f;
    bool attack(Pedestrian& actor, const ClipBank& bank, const AnimClip& clip, bool mirror) {
        if (phase_ == Phase::packet) return false;
        actor.play(bank, clip.name, 0.f, false, mirror, 0.1f);
        begin_packet(Packet::attack, &clip);
        return true;
    }
    // ==== peds ==== a further clip inside the attack packet (DrawTazer's UpdateHandProp: TazerInto -> the TazerCyc loop, 0.2 s blend).
    void attack_clip(Pedestrian& actor, const ClipBank& bank, const AnimClip& clip, bool loop, float blend) {
        if (phase_ != Phase::packet || packet_ != Packet::attack) return;
        actor.play(bank, clip.name, 0.f, loop, false, blend);
        playing_ = &clip;
    }
    // TakedownSuccessful / TakedownFailed: the Success / Fail clip (none: the packet ends).
    void attack_out(Pedestrian& actor, const ClipBank& bank, const AnimClip* clip, bool mirror) {
        if (phase_ != Phase::packet || packet_ != Packet::attack) return;
        if (clip) { actor.play(bank, clip->name, 0.f, false, mirror, 0.1f); playing_ = clip; }
        packet_ = Packet::attack_out;
    }
    bool stumble(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, char side) {
        if (phase_ == Phase::packet && packet_ != Packet::avoid) return false;
        const AnimClip* clip = set.pick(side == 'F' ? "CollisionFwdStanding" : side == 'B' ? "CollisionBackStanding" : "CollisionLeftStanding", rng);
        if (!clip) return false;
        actor.play(bank, clip->name, 0.f, false, side == 'R', 0.3f);
        begin_packet(Packet::stumble, clip);
        return true;
    }
    // Collision packet, knockdown (Collision.Knockdown.From*: Falling -> OnTheGround -> GetUp): pushed toward `side`.
    bool knock_down(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, char side) {
        if (packet_ == Packet::fall || packet_ == Packet::down) return false;
        fall_ = side == 'F' ? "Fwd" : side == 'B' ? "Back" : "Left";
        fall_mirror_ = side == 'R';
        const AnimClip* clip = set.pick("Wipeout" + fall_ + "Fall", rng);
        if (!clip) return false;
        actor.play(bank, clip->name, 0.f, false, fall_mirror_, 0.4f);
        begin_packet(Packet::fall, clip);
        return true;
    }

private:
    static constexpr float kWaitLimit = 2.f;
    static Mat4 yaw(float a) {
        const float c = std::cos(a), s = std::sin(a);
        return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
    }
    static Base base_of(const std::string& major) {
        return major == "ChaseRun" ? Base::chase : major == "Shuffle" ? Base::shuffle : major == "Idle" ? Base::idle : Base::walk;
    }
    bool has_windows() const { return playing_ && !playing_->windows.empty(); }
    // InTurnBranchWindow: inside a branch window of the clip playing, or that clip is over; true at once without windows.
    bool in_window(const Pedestrian& actor) const {
        if (!has_windows() || !actor.clip || actor.finished()) return true;
        for (const auto& w : playing_->windows)
            if (actor.time >= w[0] && actor.time <= w[1]) return true;
        return false;
    }
    void finish_turn() { turn_ = 0; turn_complete_ = true; }
    void begin_packet(Packet kind, const AnimClip* clip) {
        phase_ = Phase::packet;
        packet_ = kind;
        playing_ = clip;
        turn_ = 0;
        turn_complete_ = transition_complete_ = true;
        rotate_ = false;
    }
    // IntentGen::UpdateBaseLocomotion.
    void intents(const Pedestrian& actor, const AnimSet& set, const Drive& drive) {
        const SpeedRow* row = set.row(drive.speed);
        if (!row) return;
        major_ = row->major;
        want_minor_ = row->minor;
        bool allow = false;
        for (const auto& t : row->turns) {
            if (t.empty()) break;
            if (t == prev_major_) { allow = true; break; }
        }
        prev_major_ = row->major;
        rotate_ = drive.has_direction;
        if (!drive.has_direction) return;
        rot_x_ = drive.dx;
        rot_z_ = drive.dz;
        if (!allow || turn_ != 0) return;
        const auto& w = actor.world;
        const float bearing = std::remainder(std::atan2(drive.dx, drive.dz) - std::atan2(w[8], w[10]), 6.2831853f) * 57.29578f;
        const float a = std::abs(bearing);
        const int angle = a >= 160.f ? 180 : a >= 115.f ? 135 : a >= 70.f ? 90 : a >= 25.f ? 45 : 0;
        if (!angle) return;
        turn_ = bearing > 0.f ? angle : -angle; // signed like the bearing (the world yaw toward the target)
        rotate_ = false;                        // the turn stage: the clip's root motion turns the pedestrian
        turn_complete_ = false;
    }
    // Whether a turn clip is played mirrored for a turn of this sign: by the clip's own root rotation.
    static bool mirrored_for(const ClipBank& bank, const AnimClip& clip, bool positive) {
        const auto& c = bank.clip(clip.name);
        const Mat4 m = bank.root_matrix(c, 0.f, ClipBank::duration(c), false, false, false);
        const float turned = std::atan2(m[8], m[10]);
        return std::abs(turned) > 0.05f && (turned > 0.f) != positive;
    }
    void play_cycle(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, float blend, bool random_phase = false) {
        const char* key = "FwdWalkCyc";
        switch (base_) {
        case Base::idle: key = "IdleBasicCyc"; break;
        case Base::shuffle: key = "FwdShuffleCyc"; break;
        case Base::chase: key = want_minor_ == "Slow" && set.list("FwdChaseRunSlowCyc") ? "FwdChaseRunSlowCyc" : want_minor_ == "Fast" && set.list("FwdChaseRunFastCyc") ? "FwdChaseRunFastCyc" : "FwdChaseRunCyc"; break;
        case Base::walk: key = want_minor_ == "Brisk" && set.list("FwdBriskWalkCyc") ? "FwdBriskWalkCyc" : "FwdWalkCyc"; break;
        }
        minor_ = want_minor_;
        const AnimClip* clip = set.pick(key, rng);
        if (!clip) clip = set.pick(base_ == Base::idle ? "IdleBasicCyc" : "FwdWalkCyc", rng);
        if (!clip) return;
        const auto& c = bank.clip(clip->name);
        float start = 0.f;
        if (random_phase) start = std::uniform_real_distribution<float>(0.f, std::max(0.01f, bank.period(c)))(rng);
        // HOST for RegisteredFrameOffset (FwdWalkCyc / FwdShuffleCyc frameOffsetTag, its writer not traced): a moving cycle
        // starts at the stored frame whose legs are nearest the pose it blends from, so the feet do not swap in the blend.
        else if (base_ != Base::idle && actor.clip && actor.clip != &c) start = bank.nearest_phase(c, bank.globals(actor.locals(bank)));
        actor.play(bank, clip->name, start, true, false, blend);
        playing_ = clip;
    }
    // Another base state's intent passes: its Into, after the branch window of the clip playing.
    void enter(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, Base want) {
        into_ = want;
        wait_ = 0.f;
        if (has_windows()) phase_ = Phase::into_wait;
        else begin_into(actor, bank, set, rng);
    }
    void begin_into(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng) {
        wait_ = 0.f;
        const std::string angle = std::to_string(std::abs(turn_));
        std::string plain, turning;
        float blend = 0.25f;
        exit_in_ = 0.1f;
        switch (into_) {
        case Base::walk: plain = "Stand2Walk"; turning = "WalkTurnR" + angle; exit_in_ = 0.03f; break;
        case Base::idle: plain = base_ == Base::shuffle ? "Shuffle2Stand" : base_ == Base::chase ? "ChaseRun2Stand" : "Walk2Stand"; turning = "StandTurnR" + angle; blend = 0.15f; break;
        case Base::shuffle: plain = "Stand2Shuffle"; turning = "ShuffleTurnR" + angle; break;
        case Base::chase: plain = "Stand2ChaseRun"; turning = "Stand2ChaseRunR" + angle; break;
        }
        const AnimClip* clip = turn_ != 0 ? set.pick(turning, rng) : nullptr;
        bool mirror = false;
        if (clip) { // blendedtransition.xml: LocomotionTransition + LocomotionTurnComplete at the start, 0.15 s, left at 0.1 s
            mirror = mirrored_for(bank, *clip, turn_ > 0);
            blend = 0.15f;
            exit_in_ = 0.1f;
            finish_turn();
            rotate_ = true; // the turn stage is gone: the base stage rotates to its stored target again
        } else {
            clip = set.pick(plain, rng);
            // HOST: the branch windows open on either foot's plant and the stop / start clips are authored from one of them:
            // leaving a moving cycle the clip plays mirrored when that side's first frame continues the legs better (TU3's
            // choice, if any, is in the tAnimAttributes words that are not decoded).
            if (clip && base_ != Base::idle && actor.clip) {
                const auto& c = bank.clip(clip->name);
                const auto now = bank.globals(actor.locals(bank));
                mirror = bank.leg_distance(now, bank.globals(bank.sample(c, 0.f, true))) < bank.leg_distance(now, bank.globals(bank.sample(c, 0.f, false)));
            }
        }
        if (!clip) { // no transition clip in this set: straight into the cycle
            base_ = into_;
            phase_ = Phase::cycle;
            play_cycle(actor, bank, set, rng, 0.25f);
            return;
        }
        actor.play(bank, clip->name, 0.f, false, mirror, blend);
        playing_ = clip;
        transition_complete_ = false;
        phase_ = Phase::into;
    }
    void begin_turn(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng) {
        wait_ = 0.f;
        const char* family = base_ == Base::idle ? "StandTurnR" : base_ == Base::shuffle ? "ShuffleTurnR" : base_ == Base::chase ? "ChaseRunTurnR" : "WalkTurnR";
        const AnimClip* clip = set.pick(family + std::to_string(std::abs(turn_)), rng);
        if (!clip) { finish_turn(); rotate_ = true; phase_ = Phase::cycle; return; } // no such clip: the rotate-to-target turns it
        actor.play(bank, clip->name, 0.f, false, mirrored_for(bank, *clip, turn_ > 0), 0.15f);
        playing_ = clip;
        exit_in_ = 0.1f;
        phase_ = Phase::turn;
    }
    void update_packet(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, float dt, const Drive& drive) {
        switch (packet_) {
        case Packet::avoid:
        case Packet::stumble:
            if (actor.remaining() <= 0.01f) end_packet(actor, bank, set, rng, drive, packet_ == Packet::avoid);
            break;
        case Packet::fall:
            if (actor.remaining() > 0.01f) break;
            if (const AnimClip* clip = set.pick("Wipeout" + fall_ + "GroundCyc", rng)) { actor.play(bank, clip->name, 0.f, true, fall_mirror_, 0.1f); playing_ = clip; }
            packet_ = Packet::down;
            timer_ = set.recovery;
            break;
        case Packet::down:
            timer_ -= dt;
            if (timer_ > 0.f) break;
            if (const AnimClip* clip = set.pick("Wipeout" + fall_ + "GetUp", rng)) { // the Recover intent
                actor.play(bank, clip->name, 0.f, false, fall_mirror_, 0.1f);
                playing_ = clip;
                packet_ = Packet::getup;
            } else end_packet(actor, bank, set, rng, drive, false);
            break;
        case Packet::getup:
            if (actor.remaining() <= 0.01f) end_packet(actor, bank, set, rng, drive, false);
            break;
        case Packet::attack: break; // the system ends stage 0 (the contact, the clip's end or the attempt's timeout)
        case Packet::attack_out:
            if (actor.remaining() <= 0.01f) end_packet(actor, bank, set, rng, drive, false);
            break;
        case Packet::none: phase_ = Phase::cycle; break;
        }
    }
    // MajorIntentComplete: the packet is popped and base locomotion resumes from the mapping "FromPacket". After an
    // Avoid the entered state's Into runs (Walk.WalkInto lists LastState Avoid); after a Collision the cycle directly.
    void end_packet(Pedestrian& actor, const ClipBank& bank, const AnimSet& set, std::mt19937& rng, const Drive& drive, bool from_avoid) {
        packet_ = Packet::none;
        phase_ = Phase::cycle;
        prev_major_ = "FromPacket";
        finish_turn();
        transition_complete_ = true;
        base_ = Base::idle; // the packet clips end standing
        playing_ = nullptr;
        intents(actor, set, drive);
        const Base want = base_of(major_);
        if (from_avoid && want != Base::idle) { into_ = want; begin_into(actor, bank, set, rng); }
        else { base_ = want; play_cycle(actor, bank, set, rng, from_avoid ? 0.1f : 0.25f); }
    }

    Base base_ = Base::idle, into_ = Base::idle;
    Phase phase_ = Phase::cycle;
    Packet packet_ = Packet::none;
    std::string major_ = "Idle", prev_major_ = "Idle"; // the row's Major intent; PreviousFrameSpeedMapping's
    std::string want_minor_, minor_;                    // the row's Minor intent; the cycle variant playing
    int turn_ = 0;                                      // the turn intent: 0, or 45 / 90 / 135 / 180 signed like the bearing
    bool turn_complete_ = true, transition_complete_ = true; // tPedAIGraphInput LocomotionTurnComplete / LocomotionTransitionComplete
    bool rotate_ = false;                               // the active stage's RotateToTarget
    float rot_x_ = 0.f, rot_z_ = 1.f;                   // its TargetDirection
    const AnimClip* playing_ = nullptr;                 // the clip playing (its branch windows)
    float exit_in_ = 0.1f, wait_ = 0.f, timer_ = 0.f;
    std::string fall_ = "Fwd";                          // the knockdown's clip family: Fwd / Back / Left
    bool fall_mirror_ = false;
};

} // namespace skate3::viewer::living_world
