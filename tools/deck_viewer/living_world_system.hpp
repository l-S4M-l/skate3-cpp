#pragma once
// ==== living world ==== The population around the player (research/LIVING_WORLD.md "Runtime"): TU3's
// LivingWorld::CensusMan rules over the district census and RAIN roads, with fixed pools of viewer extra actors (the
// viewer merges every extra actor at load: one slot per census recipe, the ambient AI skater slots and their boards).
//
// RECOVERED (research/LIVING_WORLD.md R1..R7): the census centre (the player shifted ahead along the velocity), the
// spawn / cull rings of livingworld_census_ranges blended by speed (826B7D60), one entity type evaluated per frame in
// rotation (EvaluateCensus 826B71F0) with at most 2 random tries and 1 spawn (826B9940 / 826B9B90), the initial fill
// (6000 tries / 600 spawns at 8..80 m), the cap int(region count x slider scale) under the random point (826B8A28),
// the weighted category then uniform entity pick, the pool caps (40 pedestrians, 24 vehicles), the pedestrian 8 m
// neighbour query, the Free Skate slider scale (826B7010: slider / 10 clamped 0..1, below 0.09 -> 0); pedestrians
// stepping or jumping out of the skater's way (SkaterAvoidanceNavModifier 82E2E538..82E2ED24: the closest point on the
// skater's velocity ray, jump vs step, the escape direction sectors, the livingworld_entity_animation clip lists) and
// knocked down by it (PedestrianColliding 8269DA00: fall, on the ground for a recovery time, get up); vehicles kinematic
// on RAIN at the road speed limit with TU3's acceleration (82C3FA08: ramp 0.2 per frame to a per-car 2..5 m/s^2, brake
// -v^2 / (2 (d - m)) inside v + m, stop inside m = 0.5 x length) for the vehicle ahead and the skater in the vision quad
// (82C40B70), one-way roads (origin pin -> destination pin, lane centre 82E139C8), random passage choice, culled at a dead
// end or beyond 110 m; ambient AI skaters at most 3, spawned once
// a second on a 60..90 m ring, unspawned beyond 120 m, on recorded lines, pushing below 0.97 x the recorded speed 30
// frames ahead (8246FA30), flips redrawn at random (ambient RandomSwap), joining a line within 4 m at a line's end
// (AdvanceAndBranch 8246D3C0 -> FindNewPath 8246C7F8); the clothing / paint colours drawn per spawn from the model's
// colour lists (82E34EB8 / 82C3CB30) and the opacity fade by camera distance (cLivingWorldPresEntity::Update 827C1188).
// HOST (not recovered yet): pedestrian targets (TU3 walks toward sidewalk / crosswalk / waypoint targets with a NavRig;
// here: wander walk / idle / turn and turn back at ledges), the skater-avoid attribute values (prediction time, radii,
// big-avoid speed, forward angle: their attribute hashes are not mapped), the contact radius and time down, the ground
// probe (TU3 batched line tests), an ambient skater's choice of a line (here: a random free line on the ring; at a line's end the
// nearest free line heading the same way, eased over 0.5 s; a challenge's skaters choose as in TU3, challenge_rider.hpp) and its
// intent-driven physics
// (here: time playback of the line, with clips chosen from the line's events instead of the skater action graph), the
// lane change / parking decisions, the vision quad width, traffic lights (TU3: 4 global, 17 s cycle) and vehicle ground
// fit (TU3: 3 rays; here: the road curve's height).
#include "living_world.hpp"
#include "skate3/camera_rig.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/anim/abin.hpp"
#include "skate3/anim/animation_banks.hpp"
#include "skate3/anim/animation_frames.hpp"
#include "skate3/anim/pose_math.hpp"
#include "living_world_nav.hpp"
#include "living_world_locomotion.hpp"
#include "challenge_rider.hpp"
#include "npc_graph_skater.hpp"
#include "npc_feet.hpp"
#include "npc_intents.hpp"
#include "presentation_helpers.hpp"
#include "skate3/assets/cheat_codes.hpp" // ==== cheat codes ==== zombie mode

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <map>
#include <random>
#include <sstream>
#include <tuple>
#include <type_traits>

namespace skate3::viewer::living_world {
namespace cheats = skate3::assets::cheats;

inline std::string environment_text(const char* name) {
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, name) != 0 || !value) return {};
    std::string out(value);
    std::free(value);
    return out;
#else
    const char* value = std::getenv(name);
    return value ? value : "";
#endif
}
// Capture diagnostics (HOST test placement and framing, not game behaviour), from SKATE3_LW_DIAG="key=value;...":
//   follow=ai|ped|car   the camera follows the AI skater doing a trick (else the first), the test pedestrian (else the
//                       first), the car braking for the skater (else the first);
//   ped_ahead=D, ped_side=S, ped_face=DEG
//                       one census pedestrian stands D m ahead of the moving skater, S m to its left (negative: right),
//                       facing DEG from the skater's travel; placed again once the skater has passed it;
//   stand_in=V, stand_in_heading=DEG
//                       the pedestrians react to a stand-in skater instead of the player: a point leaving the player's
//                       position at V m/s along world heading DEG (0 = +Z), back to the start once past the test
//                       pedestrian (a hidden run cannot steer the graph skater into one);
//   freeze=ai_air|ai_flip|ai_push|ai_grab|ai_grind|ai_land|ped_avoid|ped_fall|ped_down|ped_getup|ped_attack|car_stop
//                       the population stops at the first such moment (for a still capture); freeze_after=N skips the first N
//                       such moments of the AI skaters (another skater, another trick);
//   drive=1             with stand_in: the whole population (census centre, AI rings, vehicle vision) follows the stand-in
//                       instead of the player, as if the player skated that line; follow=drive puts the camera behind it;
//   events=1            prints LIVING_WORLD_EVENT lines whenever an actor appears above 25% opacity or vanishes from above
//                       it (a visible pop), with its camera distance and the reason (cull / unspawn / dead end / fade);
//   no_give_way=1       pedestrians neither give way to each other nor get separated (an A/B comparison);
//   no_avoid=1          pedestrians do not step or jump out of the skater's way (a skater collision test);
//   ped_toward=D        while the skater is stopped, a pedestrian walks at it from D m away (every 15 s, a new heading),
//                       to check that walkers go round a stopped skater; prints the closest approach.
//   zombie_trace=N      ==== cheat codes ==== a LIVING_WORLD_ZOMBIE line every N updates (zombie mode, pedestrian distances
//                       to the skater, vehicles, AI skaters) and one per knocked-down zombie.
//   zombie=1            zombie mode on without the cheat code or Free Play (a hidden run cannot type the code).
//   car_ahead=D         one census vehicle is parked D m ahead of the moving skater, side on (a vehicle collision test:
//                       the district may have no road near the spawn); placed once.
//   float=1             a LIVING_WORLD_FLOAT summary every 600 updates: how far each pedestrian's feet were from the ground
//                       line test TU3 runs (its own position + 1.6 m down to - 2.0 m), the tests without a hit, the worst case.
//   ground=old          the pre-2026-11-12b height rule (probe around the navmesh height, 1.5 m/s easing), to compare float=1.
//   snaps=1             prints a LIVING_WORLD_SNAP line whenever a pedestrian's or AI skater's pose or placement jumps
//                       between two updates (a bone faster than snap_bone m/s in the actor's own frame, the root turning
//                       faster than snap_turn deg/s or moving faster than snap_root m/s), with the clips involved, and a
//                       LIVING_WORLD_SNAPS summary every 600 updates (counts and the bone-speed histogram).
//   leader_frame=skater the follow leader's ground root follows the recorded skater quaternion (the earlier HOST rule); the default is the
//                       recorded board orientation, X / Z negated on flag 0x01 (retail Node::GetMatrix 82453AD0 via 82453A58);
//   telemetry=PATH      (research/follow_mission_animation/12_VALIDATION_TEST_PLAN.md) appends one CSV row per AI skater
//                       update (position, speed, heading, line link / node / time, playback rate, state, clip, clip time,
//                       blend, flags, render dt) to PATH. Observation only: no behaviour changes, off by default.
struct Diagnostics {
    std::string follow, freeze, telemetry;
    bool leader_face = true; // leader_face=off: the facial joints stay rigid on the Head (the pre-L-48 look)
    bool leader_hands = true; // leader_hands=off: fingers stay rigid on the hand (the pre-L-48 look)
    bool leader_board_recorded = true; // leader_board=clip: the board follows the clip / graph pose instead of the recorded board quaternion (bisects the kickflip / heelflip board flip)
    bool leader_regular = true; // leader_regular=0: build the leader's graph GOOFY (the pre-L-42 behaviour, for comparison)
    bool leader_goofy = false; // leader_goofy=1: test the stance-agnostic push foot (starts with the wrong foot)
    bool leader_ambient = false; // leader_ambient=1: when the challenge ends the leader's character is released to the ambient AI pool (retail ConvertToAmbientSkater) instead of vanishing
    bool leader_graph = true; // leader_graph=off: no stock-graph pose for the leader's ground riding (the clip bridge only)
    bool leader_switch_clip = false; // leader_switch=clip: ride the retail switch-riding leaf R_SWITCH_RIDE_N_0_N on flag-0x01 ground nodes instead of the graph
    bool leader_frame_board = true; // retail 82453AD0; leader_frame=skater restores the recorded skater frame
    bool leader_root_anim = true; // leader_root=board: the leader's body rooted in the recorded board frame at the line point (before 2026-11-16)
    bool leader_air_board_pose = true; // leader_air_board=record: the leader's board in the air follows the recorded line (before 2026-11-17)
    bool leader_feet = true; // leader_feet=off: the leader's feet stay on the pose's own deck (no planting on the drawn deck)
    bool board_gap = false; // board_gap=1: print how far the leader's drawn board is turned from his pose's own deck, per graph tree
    bool ai_graph = true; // ai_graph=off: the ambient AI skaters keep the clip state machine (no stock-graph pose), to compare snaps=1
    float ahead = 0.f, side = 0.f, face = 0.f, stand_in = 0.f, stand_in_heading = 0.f, toward = 0.f;
    bool drive = false, events = false, no_give_way = false, no_avoid = false, zombie = false, snaps = false;
    bool free_play = false; // free_play=1: the living world as in a Free Play session (no ambient pros; headless Free Play arrivals hold the sim)
    float snap_bone = 0.f, snap_turn = 0.f, snap_root = 0.f; // 0: the per-kind defaults (System::note_snap)
    float car_ahead = 0.f;
    int zombie_trace_every = 0;
    std::optional<std::array<float, 2>> at; // ped_at=X,Z: a test man stands at that spot facing the skater (board-throw checks)
    int anger = 0; // ped_anger=N: the ped_ahead test pedestrian (a man) starts with N - 1 hits by the skater (the angry reactions)
    bool female = false; // ped_female=1: the ped_at test pedestrian is a woman (her flee / taze reactions)
    bool taze = false;   // ped_taze=1: the ped_at test woman draws her tazer at once (the taze from any spot); ped_taze=S > 1: after S s
    float taze_delay = 0.f;
    std::string recipe;  // ped_recipe=NAME: the ped_at test pedestrian is the slot of that recipe (female_teenager_1 ...)
    bool floating = false, ground_old = false; // float=1, ground=old
    int freeze_after = 0;
    static Diagnostics from_environment() {
        Diagnostics d;
        std::istringstream in(environment_text("SKATE3_LW_DIAG"));
        for (std::string item; std::getline(in, item, ';');) {
            const auto eq = item.find('=');
            if (eq == std::string::npos) continue;
            const auto key = item.substr(0, eq), value = item.substr(eq + 1);
            if (key == "follow") d.follow = value;
            else if (key == "freeze") d.freeze = value;
            else if (key == "telemetry") d.telemetry = value;
            else if (key == "leader_goofy") d.leader_goofy = value == "1";
            else if (key == "leader_regular") d.leader_regular = value != "0";
            else if (key == "leader_board") d.leader_board_recorded = value != "clip";
            else if (key == "leader_hands") d.leader_hands = value != "off";
            else if (key == "leader_face") d.leader_face = value != "off";
            else if (key == "leader_ambient") d.leader_ambient = value == "1";
            else if (key == "leader_graph") d.leader_graph = value != "off";
            else if (key == "leader_switch") d.leader_switch_clip = value == "clip";
            else if (key == "leader_frame") d.leader_frame_board = value != "skater";
            else if (key == "board_gap") d.board_gap = value == "1";
            else if (key == "leader_feet") d.leader_feet = value != "off";
            else if (key == "leader_root") d.leader_root_anim = value != "board";
            else if (key == "leader_air_board") d.leader_air_board_pose = value != "record";
            else if (key == "ai_graph") d.ai_graph = value != "off";
            else if (key == "ped_ahead") d.ahead = std::stof(value);
            else if (key == "ped_side") d.side = std::stof(value);
            else if (key == "ped_face") d.face = std::stof(value);
            else if (key == "ped_anger") d.anger = std::stoi(value);
            else if (key == "ped_female") d.female = value != "0";
            else if (key == "ped_taze") { d.taze = value != "0"; if (const float s = std::stof(value); s > 1.f) d.taze_delay = s; }
            else if (key == "ped_recipe") d.recipe = value;
            else if (key == "ped_at") { const auto c = value.find(','); if (c != std::string::npos) d.at = std::array<float, 2>{std::stof(value.substr(0, c)), std::stof(value.substr(c + 1))}; }
            else if (key == "stand_in") d.stand_in = std::stof(value);
            else if (key == "stand_in_heading") d.stand_in_heading = std::stof(value);
            else if (key == "drive") d.drive = value == "1";
            else if (key == "events") d.events = value == "1";
            else if (key == "no_give_way") d.no_give_way = value == "1";
            else if (key == "no_avoid") d.no_avoid = value == "1";
            else if (key == "ped_toward") d.toward = std::stof(value);
            else if (key == "zombie_trace") d.zombie_trace_every = std::stoi(value);
            else if (key == "zombie") d.zombie = value == "1";
            else if (key == "free_play") d.free_play = value == "1";
            else if (key == "car_ahead") d.car_ahead = std::stof(value);
            else if (key == "snaps") d.snaps = value == "1";
            else if (key == "float") d.floating = value == "1";
            else if (key == "freeze_after") d.freeze_after = std::atoi(value.c_str());
            else if (key == "ground") d.ground_old = value == "old";
            else if (key == "snap_bone") d.snap_bone = std::stof(value);
            else if (key == "snap_turn") d.snap_turn = std::stof(value);
            else if (key == "snap_root") d.snap_root = std::stof(value);
        }
        return d;
    }
};

struct Policy {
    // RECOVERED (livingworld_census_ranges, CensusMan): the pedestrian circles low (50, 60, 70, shift 0, 45 km/h) and high
    // (50, 80, 90, shift 20, 80 km/h), lerped by clamp((km/h - 45) / (80 - 45)) (826B7D60); the vehicle circles are equal
    // (80, 100, 110, shift 0), so vehicles use the skater's own position as their centre.
    float ped_spawn_min = 50.f, ped_spawn_max_slow = 60.f, ped_spawn_max_fast = 80.f;
    float ped_cull_slow = 70.f, ped_cull_fast = 90.f, centre_ahead_fast = 20.f, slow_kmh = 45.f, fast_kmh = 80.f;
    float vehicle_spawn_min = 80.f, vehicle_spawn_max = 100.f, vehicle_cull = 110.f;
    float initial_min = 8.f, initial_max = 80.f;
    int initial_tries = 6000, initial_spawns = 600;
    std::size_t pedestrian_cap = 40, vehicle_cap = 24, ambient_ai = 3;
    float neighbour = 8.f;
    float ai_spawn_min = 60.f, ai_spawn_max = 90.f, ai_unspawn = 120.f, ai_spawn_period = 1.f, ai_spawn_clear = 5.f;
    // RECOVERED (SkaterAvoidanceNavModifier::RecommendTarget 82E2E538): the skater counts within 10 m at 1 m/s or more.
    float avoid_consider = 10.f, avoid_min_speed = 1.f;
    // RECOVERED (Vehicle::UpdateAcceleration 82C3FA08, UpdateFrontVehicleParams 82C41120, livingworld_vehicle_characteristics
    // default): acceleration ramps 0.2 per frame up to a per-car default uniform in 2..5 m/s^2; stop margin 0.5 x length.
    float accel_min = 2.f, accel_max = 5.f, accel_ramp = 0.2f, gap_margin = 0.5f;
    // RECOVERED (PathController::Update 8246FA30, ai_skater default): push below 0.97 x the recorded speed 30 frames ahead
    // when the heading error is under 40 degrees.
    float push_ratio = 0.97f, push_heading_deg = 40.f;
    unsigned push_lookahead = 30;
    // RECOVERED (PathController::AdvanceAndBranch 8246D3C0 -> FindNewPath 8246C7F8, ai_skater default ...0DA11691): at
    // the line's last node the skater joins a line with a node within 4 m.
    float ai_join_radius = 4.f;
    // RECOVERED (Pedestrian::EvaluateNavModifiers 82E37518 writes them into the SkaterAvoidanceNavModifier before each
    // evaluation, from literal-pool floats: +0x44 mSkaterAvoidPredictionTime 0.75 s @821814A0, +0x38 mOuterAvoidRadius 3.0 m
    // @82063B08, +0x3C mInnerAvoidRadius 1.0 m @8231A844, +0x4C mSkaterBigAvoidSpeed 5.0 m/s @821F1790, +0x40
    // mForwardAvoidanceAngle 0.5236 rad = 30 deg @82063B38; research/LIVING_WORLD.md "Skater avoidance values"). Until
    // 2026-11-17 these were HOST guesses (2 s, 2 m, 1 m, 8 m/s, 45 deg): the 2 s look-ahead made a pedestrian step aside
    // ~12 m before a 6 m/s skater reached it, so the skater could almost never hit one.
    float avoid_prediction = .75f, avoid_outer = 3.f, avoid_inner = 1.f, avoid_big_speed = 5.f, avoid_forward_deg = 30.f;
    // RECOVERED (Pedestrian::OnEntityCollision 82E38FB8): a Full collision's direction sectors are +-35 degrees about ahead
    // and behind (the PedestrianColliding FromFront / Back / Left / Right choice).
    float collision_forward_deg = 35.f;
    // HOST stand-ins:
    float walk_min = 4.f, walk_max = 12.f, idle_min = 2.f, idle_max = 6.f, ledge_drop = 0.8f;
    float contact_radius = 0.6f, recovery_time = 2.f;
    // RECOVERED: the wander walk is requested at 2.0 m/s (NoRoadWander), ZombieFollow asks for 3.0 within 15 m, which SetSpeed
    // sub_82E2D260 floors to 2.0; a Full collision knocks down above a part speed of 3.0 m/s (System::hit).
    // INFERRED: the goal snap radius of a Goto (rig parameter +64 = 0.25, x the NavPower world scale 1.3).
    float wander_speed = 2.f, zombie_near_speed = 2.f, knockdown_speed = 3.f, zombie_goal_snap = 0.325f;
    // Zombie chase / takedown (lw2-zombie-takedown.md). RECOVERED: AttemptTakeDownTimeout 3.0 s, SuppressMoodAboutChasee 5.5 s
    // (pedestrian_attempttakedowntargetable.xml / the chase end states), the intercept lead time 6 s (chase attribute
    // 47C96C544337FF32) and maxleaddist 20 m (the InterceptChasee behaviour). HOST: the chase speed (its source is not recovered;
    // the zombie set's ChaseRun row, inside the behaviour's minspeed 4 / maxspeed 10), the eye height of the perception point, the
    // reach that counts as the takedown's contact beside the solver's own contacts, and the distance inside which a chaser steers
    // straight at the skater instead of along its path corners.
    float attempt_timeout = 3.f, chase_suppress = 5.5f, chase_lead_seconds = 6.f, chase_lead_distance = 20.f;
    float chase_speed = 8.f, eye_height = 1.6f, takedown_touch = 0.6f, chase_direct = 3.f;
    // The pedestrian ground line test (TU3 ped vtable +136, sub_82E363F0): from 1.6 m above its position to 2.0 m below.
    float ground_ray_up = 1.6f, ground_ray_down = 2.f;
    float vision_half_width = 1.3f, vision_min_distance = 2.f;
    float push_high_speed = 6.f, high_air = 0.6f, ai_blend = 0.15f;
    // RECOVERED (stock MotionGraph_OnBoard, research/follow_mission_animation/18_R0_EXTRACTION_RESULTS.md): the authored
    // PlayAnimation times of the riding tree (BTREE_RIDING 0.2 s), PushStart (B_PUSH_INTO 0.3 s) and PushEnd (B_PUSH_OUT 0.2 s).
    float ride_blend = 0.2f, push_into_blend = 0.3f, push_out_blend = 0.2f;
    // RECOVERED (NoRoadWanderTargetIterator::IncrementTarget 82E30F58, its pick sub_82E311A8, research/LIVING_WORLD.md
    // "Pedestrian navmesh"): a target 40 m ahead in a 90 deg fan of 5 steps, else 10 m in a 270 deg fan of 9 steps, else a
    // 3 m step ahead; accepted when it snaps to the mesh within 0.65 m, the mesh raycast to it is clear and its polygon class
    // is at most 1; re-targeted within 2 m of it (arrival radius) or after a path failure.
    float nav_far = 40.f, nav_far_fan = 90.f, nav_near = 10.f, nav_near_fan = 270.f, nav_step = 3.f, nav_arrive = 2.f, nav_snap = 0.65f;
    unsigned nav_far_steps = 5, nav_near_steps = 9;
    float nav_class_max = 1.001f;
    // HOST: the turn rate toward the next path corner, the corner radius and the chance to stand a while on arrival (the
    // NavRig's steering and TU3's wander idles are not ported).
    float nav_turn_deg = 150.f, nav_corner = 0.6f, nav_idle_chance = 0.25f;
    // RECOVERED (Pedestrian::EvaluateNavModifiers 82E37518, GeneralNavModifier 82E2D3F8..82E2DFB8): pedestrians within 4 m;
    // ResolveRulesOfTheRoad 82E2D7B8 ignores one slower than 0.5 m/s or behind, gives way (stops) on crossing predicted paths,
    // turns an oncoming one (head-on within 3 deg, or paths missing by less than 1 m) aside: HandleBurdened_Oncoming 82E2DFB8
    // re-targets 3 m along the heading turned 51 deg. INFERRED: which of two crossing walkers yields (here the one with the
    // other on its right) and the turn side (right). HOST: the prediction time (mPredictTime not traced), the 0.5 m stand,
    // the 1.5 s cool-down, the walk speed estimate, and the separation of touching pedestrians (TU3: physics contacts).
    // (2026-11-12, asm: the range is 5.0397 m, mPredictTime 6.0 s, the Oncoming turn -10 degrees; System::give_way has the rules.)
    float give_way_range = 5.0397f, give_way_min_speed = 0.5f, give_way_predict = 6.f, oncoming_miss = 1.f, oncoming_deg = 3.f;
    float oncoming_turn_deg = 10.f, oncoming_step = 3.f, give_way_cooldown = 1.5f, separation = 0.5f;
    // HOST (TU3's own choice is challenge_rider.hpp's): the nearest node of a free line heading the same way with this much
    // left, not ending where the current one ends (duplicate recordings); the pose eases over the blend (TU3 steers onto it).
    float ai_join_remaining = 2.f, ai_join_blend = 0.5f;
};
// Free Play sliders (0..10, on / off); RECOVERED defaults 1.0, 1.0, on (sub_824FAB90, research/LIVING_WORLD.md R3.7).
// zombie: the zombie-mode cheat (assets/cheat_codes.hpp; TU3 LivingWorld::Manager+0x21640 read through IsZombieMode 826C1438, which
// is already free-skate gated by the host).
// zombie / miniskaters / hoverboards: the cheat codes' switches (assets/cheat_codes.hpp; TU3 runs the pose pass 0x8278E270 on
// every skater's local pose from the SkaterPresentation job 0x8278ABE0, so the AI skaters shrink and lose their trucks too).
struct Settings { int traffic = 10, pedestrians = 10; bool ai_skaters = true; bool zombie = false, miniskaters = false, hoverboards = false;
                  // The marquee recipe the player rides as ("player" / a file stem that is no recipe: none). RECOVERED: such a character
                  // is not usable as an ambient skater (SkaterAssetManager::IsRecipeUsable 82461878 -> IsRecipeUsedByPlayer 82461790).
                  std::string player_character;
                  // ==== Free Play ==== the session is Free Play (TU3 gameMode 3, GM_ProfileFreeSkate): no ambient pros ride (see update()).
                  bool free_play = false;
                  // ==== career story ==== false: no new cars, the ones that are out drive on until they are far away
                  bool new_traffic = true; };
// Height of the first surface below (x, y, z), searching `depth` metres down; nullopt when there is none.
using GroundProbe = std::function<std::optional<float>(float x, float y, float z, float depth)>;
// Distance to the first collision surface from `from` along the unit `direction` within `length`; nullopt when clear.
using RayProbe = std::function<std::optional<float>(const std::array<float, 3>& from, const std::array<float, 3>& direction, float length)>;

inline std::string archetype_of(std::string_view recipe) {
    const auto name = lower(recipe);
    if (name.find("bum") != std::string::npos) return "BUM";
    if (name.starts_with("female")) return "FEM";
    return "NPC";
}
// The Free Skate slider as the CensusMan scale (826B7010): slider / 10 clamped to 0..1; values below 0.09 are 0.
inline float slider_scale(int slider) {
    const float v = std::clamp(static_cast<float>(slider) / 10.f, 0.f, 1.f);
    return v < 0.09f ? 0.f : v;
}

// ==== career story ==== (user 2026-11-17: "Physical Reda now") the follow leader as a PHYSICAL skater: retail's AI skater is an
// ordinary skater actor (its own board physics and Action / Motion graphs) whose PathController writes the intents a pad would and
// nudges the board toward its recorded line (research/CAREER_STORY.md section 44). The implementation lives with the viewer's
// physics (physical_leader.hpp, built by main.cpp); the system only hands it the route and takes the pose, the root and the board.
struct PhysicalLeaderIo {
    struct Output {
        Mat4 root{};                    // actor space -> world (the skeleton root, retail Skeleton::UpdateRootTransforms 82BE0318)
        Mat4 deck{};                    // the simulated deck (board model space -> world)
        std::vector<anim::Sqt> pose;    // the graph's animation locals (the skater bank's hierarchy)
        std::array<float, 3> velocity{};
        bool airborne = false, valid = false;
        std::size_t link = 0;           // the route link being ridden
        float line_seconds = 0.f;       // where on that link (the spatial projection, as seconds of the recording)
        float off_path = 0.f;           // metres from the line
        std::string tree;               // the Motion graph's current tree (telemetry)
        std::string sig;                // this tick's intents, short (telemetry)
        bool ragdoll = false;           // the pose's mapped bones come from his physical parts (a wipeout): no foot planting
        float opacity = 1.f;            // it fades out over a bail's last second
    };
    struct Band { float min = 5.f, max = 15.f, wipeout = -1.f, scale = 0.125f; }; // CalculateRubberBandingForFollow (ai_skater db.big)
    virtual ~PhysicalLeaderIo() = default;
    // A new run of the route from `spawn` (the challenge's start slot) or, without one, the route's first node.
    virtual void start(const std::vector<const AiPath*>& route, const std::optional<std::array<float, 16>>& spawn,
                       const std::unordered_map<int, Scorable>& scorables, bool regular) = 0;
    // dt seconds of game time; pinned: the countdown (physics runs, no intents); follower: the player for the rubber band.
    virtual void update(float dt, bool pinned, const std::optional<std::array<float, 3>>& follower, bool follower_wiping, const Band& band) = 0;
    virtual void knock() = 0; // the player has run into it: it bails
    virtual const Output& output() const = 0;
};

class System {
public:
    // ==== retail direct ==== `model_for(recipe, vehicle)`: a census recipe's model (the host builds it from livingworld.big at run time;
    // empty = none); a converted <recipe>.lod2.s3skater beside it is used as its LOD 2.
    using ModelFor = std::function<std::filesystem::path(const std::string& recipe, bool vehicle)>;
    System(Policy policy, const Census* census, const Roads* roads, const ModelFor& model_for,
           const std::vector<std::filesystem::path>& ai_skaters, const std::filesystem::path& board,
           const std::vector<std::filesystem::path>& called = {}, const std::filesystem::path& leader = {},
           const std::function<std::filesystem::path(const std::filesystem::path&)>& board_for = {},
           const std::vector<std::filesystem::path>& other_leaders = {}) // ==== career story ==== the district's other follow leaders (select_leader)
        : policy_(policy), census_(census), roads_(roads) {
        // `board`: the stock board; `board_for`: a skater's own (a character built from marquee.big carries its recipe's board).
        const auto own_board = [&](const std::filesystem::path& model) {
            if (board_for) if (const auto b = board_for(model); !b.empty() && skate3::io::exists(b)) return b;
            return board;
        };
        if (census_) {
            for (const auto& recipe : census_->recipes(false)) {
                if (peds_.size() >= policy.pedestrian_cap) break;
                const auto model = model_for ? model_for(recipe, false) : std::filesystem::path{};
                if (!model.empty() && skate3::io::exists(model)) add_pedestrian(recipe, model);
            }
            if (roads_)
                for (const auto& recipe : census_->recipes(true)) {
                    if (cars_.size() >= policy.vehicle_cap) break;
                    const auto model = model_for ? model_for(recipe, true) : std::filesystem::path{};
                    if (!model.empty() && skate3::io::exists(model)) { cars_.push_back({recipe, model}); cars_.back().look.model = census_->look(recipe); }
                }
        }
        // The ambient pool: one slot per character the caller found (TU3: the SkaterAssetManager's loaded recipes, AISkaterManager + 64,
        // at most 5 assets, LoadSkaterRecipe 82461450); at most policy.ambient_ai of them ride at a time (update_ai's spawn pass).
        if (skate3::io::exists(board))
            for (const auto& model : ai_skaters) ais_.push_back({model, own_board(model)});
        // Call Skater: up to 3 reserved recipes (the living-world SkateWith slots, TU3 LivingMan+8). The ambient spawn pass
        // (AISkaterManager::UpdateAmbientSkatersSpawning 8245C548) accepts a slot recipe even with the Free Play AI option off.
        if (skate3::io::exists(board))
            for (std::size_t k = 0; k < called.size() && k < 3; ++k) { AiSlot slot{called[k], own_board(called[k])}; slot.reserved = true; ais_.push_back(std::move(slot)); }
        // ==== missions ==== the follow-the-leader host character: a reserved slot that only start_leader places.
        // ==== career story ==== a leader built from marquee.big rides his recipe's own board, as the ambient and called skaters do
        // (own_board falls back to the stock board for a model without one: the converted leader of the --mission-bundle path).
        if (skate3::io::exists(board) && !leader.empty()) { AiSlot slot{leader, own_board(leader)}; slot.reserved = slot.leader = slot.was_leader = true; ais_.push_back(std::move(slot)); }
        // ==== career story ==== every other leader a follow challenge of this district authors (db.big tGlobalSpawnCharacterInfo index 0):
        // loaded with the scene, idle until select_leader makes one of them the rider (TU3 loads the challenge's own character at accept).
        // ==== career story ==== (also a challenge's competitors: start_rider takes the slot of the competitor's own model; no
        // follow leader is needed for them)
        if (skate3::io::exists(board))
            for (const auto& other : other_leaders) {
                if (other.empty() || std::any_of(ais_.begin(), ais_.end(), [&](const AiSlot& a) { return a.was_leader && a.model == other; })) continue;
                AiSlot slot{other, own_board(other)}; slot.reserved = slot.was_leader = slot.spare_leader = true; ais_.push_back(std::move(slot));
            }
    }
    // ==== career story ==== make the loaded leader `model` the rider start_leader places (the accepted follow challenge's own leader).
    // False (nothing changes) when no leader slot holds that model. The face rig is per character: rebuilt for the new one.
    bool select_leader(const std::filesystem::path& model) {
        AiSlot* wanted = nullptr;
        for (auto& a : ais_) if (a.was_leader && a.model == model) { wanted = &a; break; }
        if (!wanted) return false;
        if (wanted->leader && !wanted->spare_leader) return true; // already the rider
        for (auto& a : ais_) {
            if (!a.was_leader) continue;
            const bool rider = &a == wanted;
            if (!rider) { a.active = false; a.line = nullptr; a.pinned = false; }
            a.leader = rider; a.spare_leader = !rider; a.reserved = true;
        }
        leader_route_.clear();
        leader_face_ = LeaderFaceRig{};
        std::cout << "MISSION_LEADER rider is now " << model.stem().string() << '\n';
        return true;
    }
    // The leader models loaded (the rider first).
    std::vector<std::filesystem::path> leader_models() const {
        std::vector<std::filesystem::path> out;
        for (const auto& a : ais_) if (a.leader) out.push_back(a.model);
        for (const auto& a : ais_) if (a.was_leader && !a.leader) out.push_back(a.model);
        return out;
    }
    // ==== missions ==== follow the leader. The leader rides `route` (challenge AI lines, challenge_ai_lines.hpp) link by
    // link from the head; at the last link's end it holds. False without a leader slot or skater bank.
    bool start_leader(std::vector<const AiPath*> route, std::optional<std::array<float,16>> authored_spawn = std::nullopt) {
        for (auto& slot : ais_) if (slot.was_leader && !slot.leader && !slot.spare_leader) { slot.active = false; slot.leader = slot.reserved = true; } // back from the ambient pool
        AiSlot* a = leader_slot();
        if (!a || !skater_bank_ || route.empty()) return false;
        ensure_graph(*a);
        leader_route_ = std::move(route);
        leader_link_ = 0;
        place_leader(*a, *leader_route_[0]);
        a->actor.base_mirror = leader_is_regular(); // the clip bank is goofy-authored; Reda is a regular rider (doc 22 sec. 9): clip-bridge poses are mirrored, the graph pose has its own mirrored base
        if (authored_spawn) {
            // SpawnAIAtLocation / RepositionAI places Reda at StartLocation position slot 1 for the retail countdown.
            // StartPath then hands that actor to the recorded line; the host eases that transition through the same
            // join path used when AI lines connect, instead of snapping to node 0 on the first unpinned update.
            // The authored matrix and countdown are RECOVERED; this 0.5 s presentation blend is INFERRED.
            a->actor.world = *authored_spawn;
            a->join_p = {(*authored_spawn)[12], (*authored_spawn)[13], (*authored_spawn)[14]};
            a->join_q = helpers::rotation_of(*authored_spawn);
            a->join_time = 0.f;
            { // ==== career story ==== (user 2026-11-17: "the start is still off, Reda bugs out then starts skating") Shingo's Turn's slot 1 lies
              // 6.7 m from the line's first node, straight ahead of him; the 0.5 s blend slid him over it at 13 m/s while the push clip started
              // (telemetry base1). Retail's leader is a physical skater: AttemptToJoinPath / BlendToPath (ai_skater 84FD5F39B69B48D8 0.5,
              // 996C5D6672352742 1.0) steer him onto the line as he pushes off from rest, the line followed in space, not in time. HOST: the
              // join takes the gap at 2.5 m/s on top of the line's own motion, eased in and out (he starts and arrives without a jump).
                const auto head = sample_path(*a->line, 0.f).position;
                const float dx = head[0] - a->join_p[0], dz = head[2] - a->join_p[2];
                a->join_seconds = (std::max)(policy_.ai_join_blend, std::hypot(dx, dz) / 2.5f);
                a->join_smooth = true;
            }
            { // ==== career story ==== the locator floats over the ground (Shingo's Turn: 0.13 m over the line's deck height, events=1
              // "off the ground"); retail's AI is a physical skater and stands on the ground through the countdown: the line's height
                const float deck_height = sample_path(*a->line, 0.f).position[1];
                if (std::fabs(deck_height - a->actor.world[13]) < 0.5f) { a->actor.world[13] = deck_height; a->join_p[1] = deck_height; }
            }
            const auto& m = *authored_spawn;
            const auto s0 = sample_path(*a->line, 0.f);
            const Mat4 sk = pose_matrix(s0.skater, s0.position), bd = pose_matrix(s0.board, s0.position);
            if (physical_leader_) { physical_leader_->start(leader_route_, authored_spawn, scorables_, leader_is_regular()); physical_base_link_ = 0; }
            std::cout << "MISSION_LEADER spawn axes: slot X " << m[0] << ',' << m[2] << " Z " << m[8] << ',' << m[10]
                      << " | route skater Z " << sk[8] << ',' << sk[10] << " board Z " << bd[8] << ',' << bd[10]
                      << " flags " << int(a->line->nodes.front().flags) << std::endl;
        }
        return true;
    }
    // ResetAILinesOnBail / ResetAILinesOnPlayerUseSessionMarker (challenge_local_data): the leader goes back to the start
    // of the line it is on (PROVISIONAL: which point TU3 resets the line to is not recovered).
    void reset_leader() {
        AiSlot* a = leader_slot();
        if (!a || !a->active) return;
        place_leader(*a, *leader_route_.at(leader_link_));
        if (physical_leader_) { // ==== career story ==== the physical leader starts the link again from its first node
            const std::vector<const AiPath*> rest(leader_route_.begin() + static_cast<std::ptrdiff_t>(std::min(leader_link_, leader_route_.size())), leader_route_.end());
            physical_leader_->start(rest, std::nullopt, scorables_, leader_is_regular());
            physical_base_link_ = leader_link_;
        }
    }
    // ==== career story ==== the follow leader as a physical skater (physical_leader.hpp); nullptr: the recorded-line replay.
    void set_physical_leader(std::shared_ptr<PhysicalLeaderIo> leader) { physical_leader_ = std::move(leader); }
    bool physical_leader() const { return physical_leader_ != nullptr; }
    // Follow rubber banding (PathController UpdateRubberBanding 0x824bfa00 / CalculateRubberBandingForFollow 0x824bf6f8 /
    // AdjustDesiredSpeed 0x824bfb80; the Skate 2 rewrite's path_controller.rs, INFERRED for Skate 3): s = 0 inside `min`,
    // (d - min) / (max - min) up to 1 at `max`, negative when the follower is behind the leader's push direction, and the
    // wipeout floor while the follower wipes out; the leader's speed is desired * (1 + scale * s). The values are
    // RECOVERED from the user's db.big (ai_skater / default: 0.125, 5 m, 15 m, -1). HOST: the line plays back that much
    // faster or slower (the leader is not a physical skater here).
    struct RubberBand { float scale = 0.f, min = 0.f, max = 0.f, wipeout = 0.f; };
    void set_leader_rubber_band(RubberBand band) { leader_band_ = band; }
    // ai_skater / default values the controller rules read (npc_intents.hpp); defaults are the shipped values until db.big is read.
    void set_leader_attributes(const npc_intents::AiSkaterAttributes& a) { attrs_ = a; }
    // The character record's natural stance (GetCACSettings 82590B50; read by main.cpp from the retail roster). Call before start_leader.
    void set_leader_regular(bool regular) { leader_regular_data_ = regular; }
    // The natural stance of every roster character by model stem (main.cpp: private/menu/freeplay-roster.txt column 5), for the AI
    // skaters' graph drivers (regular_for).
    void set_skater_stances(std::unordered_map<std::string, bool> stances) { stances_ = std::move(stances); }
    void set_leader_follower(const std::array<float, 3>& follower, bool wiping_out) { leader_follower_ = follower; leader_follower_wiping_ = wiping_out; }
    float leader_rate() const { return leader_rate_; }
    // The scorables the lines' trick ids mean (challenge_ai_lines.hpp load_scorables).
    void set_scorables(std::unordered_map<int, Scorable> scorables) {
        scorables_ = std::move(scorables);
#pragma warning(suppress : 4996)
        if (skater_bank_ && std::getenv("SKATE3_LIST_FLIP_CLIPS")) // HOST diagnostic: the bank's flip clip names
            for (const auto n : skater_bank_->clip_names()) {
                std::string u(n); for (auto& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (u.find("FLIP") != std::string::npos || u.find("SHUV") != std::string::npos || u.rfind("OLLIE", 0) == 0) std::cout << "BANK_CLIP " << n << '\n';
            }
    }
    std::size_t leader_exact_pops() const { return leader_exact_pops_; }
    // The twist / helper joints of every AI skater's skin (TU3: each skater's presentation, 8278CBA0 -> 82474A80): the player's rig on this bank's bones.
    void configure_helpers(const std::vector<anim::Sqt>& bind, const std::array<std::size_t, helpers::SlotCount>& slots,
                           const std::array<std::string, helpers::SlotCount>& parent_names, const helpers::TwistRatios& ratios) {
        if (!skater_bank_) return;
        HelperRig rig{bind, slots, {}, {}, ratios};
        for (std::size_t k = 0; k < helpers::SlotCount; ++k) {
            rig.driver_bone[k] = bone_index(*skater_bank_, helpers::kSlotNames[k]);
            rig.parent_bone[k] = parent_names[k].empty() ? -1 : bone_index(*skater_bank_, parent_names[k]);
        }
        helper_rig_ = std::move(rig);
        for (const auto& a : ais_)
            std::cout << "LIVING_WORLD AI skater " << a.model.stem().string() << ": " << std::count_if(a.helper_joint.begin(), a.helper_joint.end(), [](int j) { return j >= 0; })
                      << '/' << helpers::SlotCount << " twist / helper joints (82474A80)\n";
    }
    // The stock Action/Motion graphs for the leader's ground riding (npc_graph_skater.hpp; research/follow_mission_animation/13 R1/R2).
    // `asset_root` holds private/stock/data/{anim,state}; `game_data` holds big/db.big. Loaded lazily by start_leader.
    void set_leader_graph_assets(const std::filesystem::path& asset_root, const std::filesystem::path& game_data) {
        graph_assets_ = asset_root; graph_data_ = game_data;
        // HOST performance (research/PERFORMANCE.md): the shared graph assets load on a worker from here; the first ensure_graph takes
        // them (they were ~9 ms of the frame the first AI skater appeared in). The same files, the same object.
        if (!graph_shared_ && !graph_preload_.valid() && diag_.leader_graph && !graph_assets_.empty() && !graph_data_.empty()) {
            graph_preload_ = std::async(std::launch::async, [root = graph_root(), data = graph_data_] {
                std::string why;
                auto assets = npc_graph::GraphAssets::load(root, data, why);
                return std::pair{std::move(assets), why};
            }).share();
            for (const bool regular : {true, false}) start_prebuild(regular, false); // the ambient skaters' two stances
        }
    }
    // Challenge over. Retail ConvertToAmbientSkater keeps the skater riding as an ambient AI; with leader_ambient=1 the slot stops being the
    // leader and goes back to the ambient pool (the ambient spawner may place it on a living-world line later; the challenge line it was on is
    // never kept, its owner is destroyed with the mission). Default: it is simply removed (PROVISIONAL until play-tested).
    void stop_leader() {
        if (AiSlot* a = leader_slot()) {
            a->active = false; a->gone = diag_.leader_ambient ? "converted to ambient" : "challenge over";
            if (diag_.leader_ambient) { a->leader = false; a->reserved = false; a->line = nullptr; a->pinned = false; }
        }
        leader_route_.clear();
    }
    std::optional<std::array<float, 3>> leader_position() const {
        for (const auto& a : ais_) if (a.leader && a.rider == 0 && a.active) return std::array<float, 3>{a.actor.world[12], a.actor.world[13], a.actor.world[14]};
        return std::nullopt;
    }
    bool leader_finished() const { for (const auto& a : ais_) if (a.leader && a.rider == 0 && a.active) return a.at_end; return false; }
    // ==== career story ==== the lines the running challenge's riders share (nullptr: it has none), every one of them allowed.
    void set_rider_lines(const AiPaths* lines) {
        rider_lines_.recorded = lines;
        rider_lines_.random = [this] { return uniform(0.f, 1.f); };
        rider_lines_.corners = [this](const npc_feet::V3& from, const npc_feet::V3& to) { return nav_ ? challenge_rider::corners_on(*nav_, from, to) : std::vector<npc_feet::V3>{}; };
        filter_rider_lines(std::vector<bool>(lines ? lines->paths.size() : 0, true), false);
    }
    // AI.FilterPaths / FilterReset: the lines they may take, and whether they swap the recorded flips for others.
    void filter_rider_lines(std::vector<bool> allowed, bool swap_tricks) { rider_lines_.allowed = std::move(allowed); swap_tricks_ = swap_tricks; }
    // Challenge AI riders (AI.SpawnAIAtLocation / RepositionAI of a race or contest graph for slots 1..). `rider` is the AI slot of the
    // script: it stands at `spot` until run_rider starts it, then rides the challenge's lines (challenge_rider.hpp). It takes a free
    // ambient slot (AI.SelectCharacters picks among the loaded skater assets in TU3). False when none is free or without a skater bank.
    // `model`: the competitor's own character (loaded with the scene as a spare slot, the constructor's other_leaders); the
    // rider takes that slot when it is there and free, else an ambient one as before. `grabs`: its profile knows grabs.
    bool start_rider(int rider, const std::array<float, 16>& spot, const std::filesystem::path& model = {}, bool grabs = true) {
        if (rider <= 0 || !skater_bank_) return false;
        AiSlot* a = rider_slot(rider);
        if (!a && !model.empty())
            for (auto& slot : ais_)
                if (slot.was_leader && slot.rider == 0 && slot.model == model) { a = &slot; break; }
        for (int pass = 0; pass < 2 && !a; ++pass) // an idle ambient slot first, else one that is out riding
            for (auto& slot : ais_)
                if (!slot.leader && !slot.was_leader && !slot.spare_leader && !slot.reserved && slot.rider == 0 && (pass == 1 || !slot.active)) { a = &slot; break; }
        if (!a) return false;
        a->active = a->started = false;
        a->leader = a->reserved = true;
        a->rider = rider;
        a->grabs = grabs;
        a->track.place(spot);
        place_leader(*a, *a->track.line());
        ensure_graph(*a);
        a->actor.base_mirror = regular_for(*a); // (as start_leader: the idle clip is goofy-authored)
        std::cout << "CHALLENGE_RIDER " << rider << " " << a->model.stem().string() << " at " << spot[12] << ',' << spot[13] << ',' << spot[14] << std::endl;
        return true;
    }
    // AI.StartPath, AI.PinAI, and in a race how far the player is behind it (seconds to the finish).
    void run_rider(int rider, bool started, bool pinned, std::optional<float> race_gap) {
        if (auto* a = rider_slot(rider)) { a->started = started; a->pinned = pinned; a->race_gap = race_gap; }
    }
    // ==== career story ==== challenge rider `rider` plays in a cutscene (TU3 SceneCharacterManager::InstanceCharacter 8282C9A0 borrows the
    // skater's own presentation entity): the model instances of his body and his board, posed by the scene until return_riders(). One
    // who is not out riding is lent as `model`, his own character.
    std::optional<std::array<std::size_t, 2>> lend_rider(int rider, const std::filesystem::path& model) {
        AiSlot* a = rider_slot(rider);
        if (!a) for (auto& slot : ais_) if (slot.was_leader && slot.rider == 0 && !slot.lent && slot.model == model) { a = &slot; break; }
        if (!a || a->lent || !a->actor.attachment) return std::nullopt;
        a->lent = true;
        return std::array{a->actor.instance, a->actor.attachment->instance};
    }
    void return_riders(std::optional<std::size_t> body = std::nullopt) { for (auto& a : ais_) if (!body || a.actor.instance == *body) a.lent = false; }
    bool rider_active(int rider) const { const auto* a = rider_slot(rider); return a && a->active; }
    std::optional<std::array<float, 3>> rider_position(int rider) const {
        const auto* a = rider_slot(rider);
        if (!a || !a->active) return std::nullopt;
        return std::array<float, 3>{a->actor.world[12], a->actor.world[13], a->actor.world[14]};
    }
    // The points of a body the camera aims at: its hips, head, left and right foot, and its centre of mass.
    using BodyPoints = std::array<std::array<float, 3>, 5>;
    std::function<BodyPoints(const std::vector<Mat4>& globals, const Mat4& root)> body_points; // of a skater-bank pose (main.cpp: the physical skater's parts)
    // What the gameplay camera reads of challenge rider `rider` (rider_camera.hpp): its recorded board and jumps, its graph and its body.
    // HOST: the recorded skater frame's up stands for the reckoning's and for the ground's normal (the recorded board is tipped for the pop
    // when it takes off and still settles when it lands), its Turn intent for the conditioned steering; a ledge it grinds has no side.
    std::optional<research::CameraSubject> rider_subject(int rider) const {
        const auto* a = rider_slot(rider);
        if (!a || !a->active || !a->graph || !body_points) return std::nullopt;
        namespace nf = npc_feet;
        const auto axis = [](const std::array<float, 4>& q, std::size_t c) { const Mat4 m = pose_matrix(q, {}); return nf::V3{m[4 * c], m[4 * c + 1], m[4 * c + 2]}; };
        const auto& line = *a->line;
        const auto at = sample_path(line, a->seconds);
        const float turned = at.flags & 1 ? -1.f : 1.f; // the effective deck (82453A58)
        const auto body = a->falling ? a->falling->place()
                                     : body_points(skater_bank_->globals(a->actor.locals(*skater_bank_)), render::multiply(a->actor.world, a->actor.binding.alignment));
        research::CameraSubject s;
        s.hips = body[0]; s.head = body[1]; s.left_foot = body[2]; s.right_foot = body[3]; s.com = body[4];
        s.deck_position = s.board = a->track.position();
        s.deck_x = nf::mul(axis(at.board, 0), turned); s.deck_y = axis(at.board, 1); s.deck_z = nf::mul(axis(at.board, 2), turned);
        s.up = s.ground_normal = axis(at.skater, 1);
        s.velocity = nf::mul(at.velocity, a->track.clock());
        s.graph_branches = s.wipeout_branch = true;
        s.mirrored_stance = a->graph->mirrored(); s.riding_fakie = a->graph->riding_fakie();
        s.steering = {a->turn, a->turn, a->turn, 0.f};
        s.pushing = a->graph_pushing; s.pushable_speed = a->track.speed() < 6.f;
        s.manual = a->manual != 0.f;
        s.wiping_out = a->falling.has_value();
        s.off_board = !s.wiping_out && (at.flags & 8);
        s.grinding = !s.wiping_out && !a->grind_name.empty();
        s.grind_direction = nf::unit(s.velocity);
        if (s.wiping_out || s.off_board) { // its own root is followed, not the board
            s.root_valid = true; s.use_skeleton_root = s.off_board;
            s.root_x = axis(at.skater, 0); s.root_y = s.up; s.root_z = axis(at.skater, 2);
            if (s.wiping_out) s.board = nf::sub(s.com, {0.f, 0.8f, 0.f}); // (UpdateRootTransformsWipeout 82BDFBE8)
        }
        if (const auto jump = s.wiping_out || s.grinding ? std::nullopt : challenge_rider::jump_at(line, a->node)) {
            const auto &from = line.nodes[jump->from], &to = line.nodes[jump->to];
            const float begun = line.time[jump->from], clock = (std::max)(a->track.clock(), 0.1f);
            nf::V3 way = nf::sub(to.position, from.position);
            way[1] = 0.f;
            s.trajectory_valid = true; s.offboard_air = s.off_board;
            s.launch_position = from.position; s.launch_normal = s.ground_normal = axis(from.skater, 1);
            s.landing_position = to.position; s.landing_normal = axis(to.skater, 1);
            s.apex_position = sample_path(line, jump->top).position;
            s.trajectory_heading = nf::length(way) > 0.01f ? nf::unit(way) : s.deck_z;
            s.trajectory_time = (a->seconds - begun) / clock;
            s.trajectory_duration = s.predicted_air_time = (line.time[jump->to] - begun) / clock;
            s.apex_time = (jump->top - begun) / clock;
        }
        s.in_ground_physics = !s.wiping_out && !s.off_board && !s.grinding && !s.trajectory_valid;
        return s;
    }
    // The challenge is over, or it took rider `only` out (AI.UnspawnAI): back to the ambient pool.
    void stop_riders(int only = 0) {
        for (auto& a : ais_)
            if (a.rider > 0 && (only == 0 || a.rider == only)) {
                a.active = false; a.gone = "challenge over";
                a.leader = a.was_leader && !a.spare_leader; // (the district's leader waits for a follow challenge again)
                a.reserved = a.was_leader; // (a competitor's own slot stays out of the ambient pool)
                a.rider = 0; a.line = nullptr; a.pinned = false; a.track = challenge_rider::Rider{}; a.falling.reset();
            }
    }
    // Asked about every rider (its AI id): when it has come to a node of its line, and after each of its updates of `dt` seconds (a contest
    // scores its tricks, contest_ai.hpp, and may make it fall).
    std::function<void(int rider, challenge_rider::Rider& track, bool at_node, float dt)> rider_judge;
    std::function<void(int rider)> rider_hit; // the player and that rider have run into one another
    // The body of a rider that has come off its board, falling in the game's physics (main.cpp, party_ghost_body.hpp tumble).
    struct FallingBody {
        std::function<void()> tick;                                                  // 1/60 s on
        std::function<BodyPoints()> place;
        std::function<void(std::vector<Mat4>& body, std::vector<Mat4>& board)> pose; // its palettes
    };
    // From the pose `globals` (skater bank) at `root`, drawn as `body` and `board`, at `velocity` m/s. Unset or empty: it steps off and stands.
    std::function<std::optional<FallingBody>(std::size_t instance, const std::vector<Mat4>& globals, const Mat4& root, const std::array<float, 3>& velocity,
                                             const std::vector<Mat4>& body, const std::vector<Mat4>& board)> let_fall;
    bool has_riders() const { return std::any_of(ais_.begin(), ais_.end(), [](const AiSlot& a) { return a.rider > 0; }); }
    void pin_leader() { if (AiSlot* a = leader_slot(); a && a->active) a->pinned = true; }
    void unpin_leader() { if (AiSlot* a = leader_slot(); a && a->active) a->pinned = false; }
    std::size_t leader_link() const { return leader_link_; }
    // Distance from `p` to the nearest active AI skater (the leader included), nullopt with none out.
    std::optional<float> nearest_ai_distance(const std::array<float, 3>& p) const {
        std::optional<float> best;
        for (const auto& a : ais_) {
            if (!a.active) continue;
            const float dx = a.actor.world[12] - p[0], dy = a.actor.world[13] - p[1], dz = a.actor.world[14] - p[2], d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!best || d < *best) best = d;
        }
        return best;
    }
    // Extra actor bundles in instance order (append to ViewerOptions::extra_actor_models; remember the first index).
    std::vector<std::filesystem::path> models() const {
        std::vector<std::filesystem::path> out;
        for (const auto& p : peds_) {
            out.push_back(p.model);
            if (!p.lod2_model.empty()) out.push_back(p.lod2_model);
        }
        for (const auto& c : cars_) out.push_back(c.model);
        for (const auto& a : ais_) { out.push_back(a.model); out.push_back(a.board); }
        for (const auto& c : signups_) out.push_back(c.model);
        for (std::size_t k = 0; k < tazers_.size(); ++k) out.push_back(tazer_bundle_); // ==== peds ==== the hand props
        return out;
    }
    // ==== peds ==== the tazer hand prop (hand_props.hpp: the tasergun_lw bundle and its grip placement); `pool` copies (TU3 spawns one
    // DynamicObject per tazing pedestrian; HOST: a fixed pool, a pedestrian past it draws none). Call before models() / bind().
    void set_tazer_prop(std::filesystem::path bundle, const Mat4& place, std::size_t pool = 2) {
        tazer_bundle_ = std::move(bundle);
        tazer_place_ = place;
        tazers_.assign(pool, PropSlot{});
    }
    // ==== challenge sign-up characters ==== (research/CHALLENGE_SIGNUP_CHARACTERS.md) the pros / hosts who stand at a challenge's
    // locator (Sk8::Challenge::tGlobalSpawnCharacterInfo, cChallengeCharacterManager). Call before models() / bind().
    // `spawn`: the locator matrix (X, Y, Z axes and position as Mat4 columns 0..3); `anim_set`: the entity's livingworld_entity_animation
    // (marquee, marquee_board, marquee_horn, marquee_photographer); `on_start`: 0 Remove, 1 Keep, 2 AlternateLocation.
    // `alternate`: an OnStart 2 character's AlternateLocation, where he stands while his own challenge runs.
    void add_signup_character(std::string challenge, std::string entity, std::string anim_set, int on_start, std::filesystem::path model, const Mat4& spawn,
                              int model_category = 0, std::optional<Mat4> alternate = std::nullopt) {
        SignupSlot c;
        c.box = model_category == 1 ? 100.f : 90.f; // GenerateLivingWorldSpawnActivityBBox: + 10 m (821963E4) for model category 1
        c.challenge = std::move(challenge); c.entity = std::move(entity); c.anim_set = std::move(anim_set); c.on_start = on_start;
        c.model = std::move(model); c.spawn = spawn; c.alternate = alternate;
        signups_.push_back(std::move(c));
    }
    std::size_t signup_characters() const { return signups_.size(); }
    // Who a photo challenge's picture leaves out (827F9D40): the photographers, and in a sequence photo every skater but the player.
    bool out_of_photo(std::size_t instance, bool sequence) const {
        for (const auto& c : signups_)
            if (c.actor.instance == instance) return c.entity == "attiba_jefferson" || c.entity == "michael_burnette";
        return sequence && std::any_of(ais_.begin(), ais_.end(), [&](const AiSlot& a) {
            return a.actor.instance == instance || (a.actor.attachment && a.actor.attachment->instance == instance);
        });
    }
    // ==== career story ==== the people a challenge's world script puts somewhere (RECOVERED: Pedestrian.Spawn 828A57B8, the behaviour
    // WorldScripting 826A8B88; research/PRESENTATION_DIRECTOR.md 5): ordinary pedestrians who stand where they were put instead of
    // wandering. HOST: each needs a slot loaded with the district. Call add_scripted_pedestrian before models() / bind().
    void add_scripted_pedestrian(const std::string& recipe, const std::filesystem::path& model) { add_pedestrian(recipe, model).scripted = true; }
    // The name of a loaded one (GetAvailableModel 828A60E0: any), "" without any.
    std::string scripted_model() {
        std::vector<const PedSlot*> loaded;
        for (const auto& p : peds_) if (p.scripted) loaded.push_back(&p);
        return loaded.empty() ? std::string{} : loaded[std::uniform_int_distribution<std::size_t>(0, loaded.size() - 1)(rng_)]->recipe;
    }
    // Puts one there, the named one if he is free: his number, 0 when all are out already.
    std::uint32_t spawn_scripted(const std::string& recipe, const Mat4& at, const GroundProbe& ground) {
        PedSlot* slot = nullptr;
        if (ped_bank_)
            for (auto& p : peds_)
                if (p.scripted && !p.active && (!slot || (slot->recipe != recipe && p.recipe == recipe))) slot = &p;
        if (!slot) return 0;
        slot->actor.world = at;
        slot->actor.world[13] = ground(at[12], at[13] + policy_.ground_ray_up, at[14], policy_.ground_ray_up + policy_.ground_ray_down).value_or(at[13]);
        spawn_reset(*slot, false);
        dress(slot->look, true);
        slot->active = true;
        return static_cast<std::uint32_t>(slot - peds_.data()) + 1;
    }
    void remove_scripted(std::uint32_t person) { if (person && person <= peds_.size() && peds_[person - 1].scripted) peds_[person - 1].active = false; }
    std::optional<Mat4> scripted_place(std::uint32_t person) const {
        return person && person <= peds_.size() && peds_[person - 1].scripted && peds_[person - 1].active ? std::optional{peds_[person - 1].actor.world} : std::nullopt;
    }
    // The ones the player's body or board knocked down, until they start to get up (Pedestrian.GetState 828A9B18).
    std::vector<std::uint32_t> scripted_down() const {
        std::vector<std::uint32_t> out;
        for (std::size_t i = 0; i < peds_.size(); ++i)
            if (const auto& p = peds_[i]; p.scripted && p.active && p.by_player && (p.mode == Mode::fall || p.mode == Mode::down)) out.push_back(static_cast<std::uint32_t>(i) + 1);
        return out;
    }
    // ==== career story ==== a cutscene shows its own cast alone: pedestrians, cars, sign-up characters and skaters are not drawn (TU3
    // RenderMan::UpdateVisibleTypes 827FFE30; user's retail call 2026-11-20: "peds should disappear in cutscenes"). They keep moving
    // underneath. Returns true when the state changed (pose again so it shows at once).
    bool set_population_hidden(bool hidden) { const bool changed = population_hidden_ != hidden; population_hidden_ = hidden; return changed; }
    std::size_t signup_characters_shown() const { std::size_t n = 0; for (const auto& c : signups_) n += c.active ? 1 : 0; return n; }
    // One update. `available`: the challenge is available in the career (cChallengeCharacterManager::ReevaluateActivityPrereqs 82553DD0 keeps
    // the characters of activities whose prerequisites are met); `running`: the challenge being played ("" when none).
    // RECOVERED (TU3): GenerateLivingWorldSpawnActivityBBox 82554698 gives each character a cube of +-max(pedestrian census cull distances)
    // = +-90 m around its locator (+10 m for model category 1); IsAllowedToSpawnWithCurrentChallengeState 82556A68: while its own challenge
    // runs an OnStart 0 (Remove) character is not allowed; RunMainActivity 82556B38 flags OnStart 1 (Keep) characters to stay.
    // PROVISIONAL: OnStart 2 (AlternateLocation) characters leave while their challenge runs (the alternate locator is empty in every record).
    // marquee.xml / Photographer.xml: DisableNavigation + LockToCurrentPosition, Motion.Default.Idle plays IdleBasicCyc (a remapped variant).
    template <class Available, class Ground>
    // `others_allowed`: the running challenge lets the other challenges' characters stand (its local-data Bool 16E7E79B28332502 is false:
    // IsAllowedToSpawnWithCurrentChallengeState 82556A68, RECOVERED; only the Own the Spot challenges); ignored while none runs.
    void update_signups(float dt, const std::array<float, 3>& player, const Available& available, const std::string& running, const Ground& ground,
                        bool others_allowed = false) {
        if (!ped_bank_) return;
        for (auto& c : signups_) {
            // ==== career story ==== OnStart 2 (AlternateLocation): while his own challenge runs he stands at his alternate
            // locator (the photographer at his shooting spot, `<challenge>_photographer`); back at the sign-up otherwise.
            const bool moved = c.on_start == 2 && c.alternate && !running.empty() && running == c.challenge;
            const Mat4& place = moved ? *c.alternate : c.spawn;
            if (c.active && c.at_alternate != moved) c.active = false; // re-placed below
            const float dx = player[0] - place[12], dy = player[1] - place[13], dz = player[2] - place[14];
            const float box = c.box;
            bool want = std::abs(dx) <= box && std::abs(dy) <= box && std::abs(dz) <= box && available(c.challenge);
            // ==== career story ==== (user play 2026-11-15: "first Thrasher photo, the guy is missing before and after") TU3
            // IsAllowedToSpawnWithCurrentChallengeState 82556A68 removes only an OnStart 0 character while his own challenge runs;
            // OnStart 1 (Keep) and 2 (alternate location: the photographers) stay. HOST: an OnStart 2 character keeps his sign-up
            // spot (his alternate locator, e.g. photo_univ_05_photographer, is not read yet).
            if (want && !running.empty() && running == c.challenge && c.on_start == 0) want = false;
            if (want && !running.empty() && running != c.challenge && !others_allowed) want = false;
            if (want && !c.active) {
                const auto idles = signup_idles(c.anim_set);
                std::vector<std::string> have;
                for (const auto& n : idles) if (ped_bank_->has_clip(n)) have.push_back(n);
                if (have.empty()) { if (!c.warned) { c.warned = true; std::cout << "SIGNUP_CHARACTER " << c.entity << " (" << c.challenge << "): no idle clip for " << c.anim_set << '\n'; } continue; }
                c.actor.world = place;
                c.at_alternate = moved;
                // Feet on the ground as the ambient pedestrians (update_pedestrian: ground probe from 0.5 m above, 1.5 m deep); the locator
                // can sit a little above it (playtest 2: "slightly floating").
                c.actor.world[13] = ground(place[12], place[13] + 0.5f, place[14], 1.5f).value_or(place[13]);
                c.actor.play(*ped_bank_, have[std::min(have.size() - 1, static_cast<std::size_t>(uniform(0.f, static_cast<float>(have.size()))))], uniform(0.f, 1.f), true, false, 0.f);
                c.active = true;
                c.fade = 0.f;
            } else if (!want && c.active) c.active = false;
            if (!c.active) continue;
            c.fade = std::min(1.f, c.fade + dt);
            c.actor.advance_in_place(dt); // LockToCurrentPosition: no root motion (playtest 2: applying and cancelling it each tick looked jittery)
        }
    }
    // ==== scoring ==== Groups with an active entity under the deck this tick: bit 0 pedestrians, 1 vehicles, 2 AI skaters
    // (the Score2 over-context groups, research/SCORING_SPEC_SCORE2.md 3.11). PROVISIONAL shapes: TU3 tests the vehicle's
    // damped-COM local box and pedestrian capsules (S2 rewrite); here a pedestrian / skater is a 0.6 m radius column up to
    // 3 m above its feet and a vehicle its body length x 2.2 m footprint up to 4 m above its origin.
    std::uint8_t entities_under(const std::array<float, 3>& deck) const {
        std::uint8_t mask = 0;
        const auto column = [&](const Mat4& w) {
            const float dx = deck[0] - w[12], dz = deck[2] - w[14], dy = deck[1] - w[13];
            return dx * dx + dz * dz < 0.36f && dy > 0.f && dy < 3.f;
        };
        for (const auto& p : peds_) if (p.active && column(p.actor.world)) mask |= 1u;
        for (const auto& a : ais_) if (a.active && column(a.actor.world)) mask |= 4u;
        for (const auto& c : cars_) {
            if (!c.active) continue;
            const auto& w = c.vehicle.world;
            const float dx = deck[0] - w[12], dy = deck[1] - w[13], dz = deck[2] - w[14];
            const float side = dx * w[0] + dy * w[1] + dz * w[2], along = dx * w[8] + dy * w[9] + dz * w[10];
            if (std::abs(side) < 1.1f && std::abs(along) < c.vehicle.length * 0.5f && dy > 0.f && dy < 4.f) mask |= 2u;
        }
        return mask;
    }
    // ==== Call Skater ==== the parents a skater actor's binding takes for its palette joints (names, stored parents); unset: as stored.
    // The host repairs palette roots through the presentation skeleton (presentation_helpers.hpp presentation_skin_parents).
    std::function<std::vector<std::int32_t>(const std::vector<std::string>&, const std::vector<std::int32_t>&)> skater_skin_parents;
    template <class Viewer>
    void bind(Viewer& viewer, std::size_t first, const ClipBank* pedestrian_bank, const ClipBank* skater_bank, const AiPaths* lines) {
        ped_bank_ = pedestrian_bank;
        skater_bank_ = skater_bank;
        lines_ = lines;
        if (ped_bank_) {
            std::size_t k = 0;
            for (const char* name : {"Hips", "Neck", "RightArm", "RightForeArm", "LeftArm", "LeftForeArm"}) collision_bones_[k++] = bone_index(*ped_bank_, name);
        }
        std::size_t i = first;
        for (auto& p : peds_) {
            p.actor.instance = i++;
            if (!p.lod2_model.empty()) p.lod2_instance = i++;
            if (ped_bank_)
                p.actor.binding = Binding::make(*ped_bank_, viewer.extra_actor_joint_names(p.actor.instance), viewer.extra_actor_joint_parents(p.actor.instance),
                                                viewer.extra_actor_inverse_bind(p.actor.instance), "PEDESTRIAN_RIG_TPOSE", "Hips");
            // The LOD 2 bundle is posed from the same bank pose through its own binding (its own inverse binds); a bundle whose joint
            // table differs from LOD 0's is never drawn (HOST: female_business_2-like conversion quirks).
            if (p.lod2_instance && ped_bank_ && viewer.extra_actor_joint_names(*p.lod2_instance) == viewer.extra_actor_joint_names(p.actor.instance))
                p.lod2_binding = Binding::make(*ped_bank_, viewer.extra_actor_joint_names(*p.lod2_instance), viewer.extra_actor_joint_parents(*p.lod2_instance),
                                               viewer.extra_actor_inverse_bind(*p.lod2_instance), "PEDESTRIAN_RIG_TPOSE", "Hips");
            else p.lod2_usable = false;
            p.archetype = archetype_of(p.recipe);
        }
        if (ped_bank_) { // the animation sets not read from db.big (load_animation_sets): the built-in copies
            for (const auto& [key, prefix] : std::initializer_list<std::pair<const char*, const char*>>{{"NPC", "NPC"}, {"FEM", "FEM"}, {"BUM", "BUM"}, {"ZOMBIE", "BUM"}})
                if (!anim_sets_.contains(key)) {
                    anim_sets_[key] = AnimSet::builtin(prefix, *ped_bank_);
                    std::cout << "LIVING_WORLD animation set " << key << ": built-in (" << anim_sets_[key].key_count() << " keys)\n";
                }
            for (auto& p : peds_) p.anim = &anim_for(p.archetype);
        }
        for (auto& c : cars_) {
            c.vehicle.instance = i++;
            c.vehicle.bind(viewer.extra_actor_joint_names(c.vehicle.instance), viewer.extra_actor_inverse_bind(c.vehicle.instance));
            c.vehicle.set_bounds(viewer.extra_actor_bind_bounds(c.vehicle.instance));
        }
        for (auto& a : ais_) {
            a.actor.instance = i++;
            const auto board = i++;
            if (skater_bank_) {
                a.joint_names = viewer.extra_actor_joint_names(a.actor.instance);
                a.helper_joint.fill(-1);
                for (std::size_t k = 0; k < helpers::SlotCount; ++k)
                    for (std::size_t j = 0; j < a.joint_names.size(); ++j)
                        if (lower(a.joint_names[j]) == lower(helpers::kSlotNames[k])) { a.helper_joint[k] = static_cast<int>(j); break; }
                auto skin_parents = viewer.extra_actor_joint_parents(a.actor.instance); // ==== Call Skater ==== skater_skin_parents
                if (skater_skin_parents) skin_parents = skater_skin_parents(viewer.extra_actor_joint_names(a.actor.instance), skin_parents);
                a.actor.binding = Binding::make(*skater_bank_, viewer.extra_actor_joint_names(a.actor.instance), skin_parents,
                                                viewer.extra_actor_inverse_bind(a.actor.instance), "RIG_TPOSE", "Hips", a.was_leader); // every loaded leader (==== career story ====)
                a.actor.attachment = Pedestrian::Attachment{board, viewer.extra_actor_joint_names(board).size(), bone_index(*skater_bank_, "SKATEBOARD_ROOT")};
                // mcfly: the board's truck joints and everything under them (the wheels), by name (cheats::kHoverboardZeroScale).
                const auto& names = viewer.extra_actor_joint_names(board);
                const auto& parents = viewer.extra_actor_joint_parents(board);
                std::vector<bool> hidden(names.size(), false);
                for (std::size_t j = 0; j < names.size(); ++j)
                    for (const char* t : cheats::kHoverboardZeroScale)
                        if (lower(names[j]) == lower(t)) hidden[j] = true;
                for (std::size_t pass = 0; pass < names.size(); ++pass)
                    for (std::size_t j = 0; j < names.size() && j < parents.size(); ++j)
                        if (!hidden[j] && parents[j] >= 0 && static_cast<std::size_t>(parents[j]) < hidden.size() && hidden[static_cast<std::size_t>(parents[j])]) hidden[j] = true;
                a.truck_slots.clear();
                for (std::size_t j = 0; j < hidden.size(); ++j) if (hidden[j]) a.truck_slots.push_back(j);
                // private/retail-board/board.s3skater (the player's board model too) names no trucks: its 7 joints are the board's
                // rigid bodies, 0..3 wheels, 4 / 5 trucks, 6 deck (DebugViewer::set_board_trucks_hidden hides 0..5 the same way).
                if (a.truck_slots.empty() && names.size() == 7)
                    for (std::size_t j = 0; j < 6; ++j) a.truck_slots.push_back(j);
            }
        }
        // The pros' bundles are skinned to the skater rig: only the body bones both rigs share (the skater bank's names, or the 25 below) follow
        // the pedestrian clips; the pedestrian rig's twist / finger / face / prop bones would pull the model's joints of the same names out
        // of its bind (user playtest 2026-11-10: pinched shoulders and wrists). Face joints ride the head as on the follow leader.
        static const std::vector<std::string> shared_body = {"Trajectory", "Hips", "Spine", "Spine1", "Spine2", "Spine3", "Neck", "Neck1", "Head",
            "LeftShoulder", "LeftArm", "LeftForeArm", "LeftHand", "RightShoulder", "RightArm", "RightForeArm", "RightHand",
            "LeftUpLeg", "LeftLeg", "LeftFoot", "LeftToeBase", "RightUpLeg", "RightLeg", "RightFoot", "RightToeBase",
            // ==== career story ==== the prop joints: a `_prop` recipe's Accessory (Atiba's video camera) is skinned to them and the
            // idle clip carries them (PHOT_STAND_IDLE holds the camera); left out, they stayed at their bind spot on the floor
            // (user play 2026-11-20: "his camera is on the floor"). TU3 binds every recipe part by name to the clip hierarchy.
            "Left_Prop", "Right_Prop"};
        for (auto& c : signups_) {
            c.actor.instance = i++;
            if (ped_bank_)
                c.actor.binding = Binding::make(*ped_bank_, viewer.extra_actor_joint_names(c.actor.instance), viewer.extra_actor_joint_parents(c.actor.instance),
                                                viewer.extra_actor_inverse_bind(c.actor.instance), "PEDESTRIAN_RIG_TPOSE", "Hips", true, &shared_body);
        }
        for (auto& slot : tazers_) slot.instance = i++; // ==== peds ====
        if (ped_bank_) prop_bone_ = bone_index(*ped_bank_, "RightHandProp");
        if (ped_bank_ && !signups_.empty()) { // the prop joints that ride the hand-prop bones (Atiba's camera)
            std::size_t props = 0;
            for (const auto& c : signups_) for (bool m : c.actor.binding.model_local) props += m ? 1 : 0;
            std::cout << "SIGNUP_CHARACTERS prop joints on LEFTHANDPROP / RIGHTHANDPROP: " << props << '\n';
        }
        if (skater_bank_) { // the pops the bank has (each needs its LOW / HIGH ground and air halves)
            const auto has_pop = [&](const std::string& base) {
                for (const char* part : {"_LOW_G", "_LOW_A", "_HIGH_G", "_HIGH_A"}) if (!skater_bank_->has_clip(base + part)) return false;
                return true;
            };
            for (const char* base : {"KICKFLIP_IN", "HEELFLIP_IN", "POPSHUVIT", "FSPOPSHUVIT_D", "VARIALKICKFLIP", "VARIALHEELFLIP_D",
                                     "INWARDHEELFLIP", "HARDFLIP", "360POPSHUVIT", "FS360POPSHUVIT", "360FLIP_D", "360INWARDHEELFLIP"}) {
                if (has_pop(base)) flips_.emplace_back(base);
                if (has_pop(std::string("N_") + base)) nollie_flips_.push_back(std::string("N_") + base);
            }
            if (has_pop("OLLIE")) ollie_ = "OLLIE";
            for (const char* base : {"NOLLIE", "N_OLLIE"}) if (nollie_.empty() && has_pop(base)) nollie_ = base;
        }
    }

    void update(float dt, const std::array<float, 3>& real_player, const std::array<float, 3>& real_velocity, const Settings& settings, const GroundProbe& ground) {
        if (dt <= 0.f || frozen_) return;
        const auto started = std::chrono::steady_clock::now(); // diagnostics events=1: the update's cost
        struct Timed {
            std::chrono::steady_clock::time_point from;
            double& total;
            ~Timed() { total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count(); }
        } timed{started, update_ms_};
        ++updates_;
        auto player = real_player;
        auto velocity = real_velocity;
        auto skater = player;
        auto skater_velocity = velocity;
        if (diag_.stand_in > 0.f) stand_in(dt, real_player, skater, skater_velocity);
        if (diag_.drive && diag_.stand_in > 0.f) { player = skater; velocity = skater_velocity; drive_ = skater; drive_velocity_ = skater_velocity; }
        // The census centre: the player shifted ahead along the velocity, rings blended by speed (826B7D60).
        // 826B7570 vmsum3fp128: the 3D speed (and 826B76C4 shifts the centre along the 3D direction, y included).
        const float speed = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
        const float fast = std::clamp((speed * 3.6f - policy_.slow_kmh) / (policy_.fast_kmh - policy_.slow_kmh), 0.f, 1.f);
        vehicle_centre_ = player;
        speed_kmh_ = speed * 3.6f; // the opacity distance's speed (INFERRED: the local skater's; every University model's two records have speed 0)
        // The spawn fade: +1/30 per presentation update (INFERRED 30 Hz: one second).
        for (auto& p : peds_) p.look.spawn_fade = std::min(1.f, p.look.spawn_fade + dt);
        for (auto& c : cars_) c.look.spawn_fade = std::min(1.f, c.look.spawn_fade + dt);
        centre_ = player;
        if (speed > 0.f) for (int k = 0; k < 3; ++k) centre_[k] += velocity[k] / speed * policy_.centre_ahead_fast * fast;
        const float ped_max = policy_.ped_spawn_max_slow + (policy_.ped_spawn_max_fast - policy_.ped_spawn_max_slow) * fast;
        const float ped_cull = policy_.ped_cull_slow + (policy_.ped_cull_fast - policy_.ped_cull_slow) * fast;
        // ==== cheat codes ==== zombie mode: SetZombieMode 826C1490 on a change; while on, the census differences (cheat_codes.hpp,
        // research/CHEAT_CODES.md): GetPointCensusInfo 826B8A28 does not scale the pedestrian count by the slider, 826B7010 purges on
        // a 0 slider only when off, GetCensusTargetInfo 826B8B88 keeps topping up (no count early-out) under SpawnPedestrian's
        // ceiling of 30 (826B8038); the vehicle spawns stop (826B7760) and the flagged entities are culled every pass (826BAAB8,
        // INFERRED: the ambient vehicles); ShouldPreventAmbientSkatersCurrently 8245C4A8 = 1 (the ambient AI skaters go, as with the
        // Free Play AI-skater option off).
        last_dt_ = dt;
        if ((settings.zombie || diag_.zombie) != zombie_) set_zombie(settings.zombie || diag_.zombie, skater);
        mini_ = settings.miniskaters;
        hover_ = settings.hoverboards;
        Settings effective = settings;
        if (zombie_) effective.ai_skaters = false;
        // ==== Free Play ==== no ambient pros ride in Free Play (HOST rule, the user's retail call 2026-11-23: "going into freeplay does not
        // get rid of ai skaters", the pros riding around). Two TU3 traces found no code for it (bugfix-nov20b-freeplayai / -freeplayamb.md):
        // by the code the ambient pass runs in gameMode 3 as in Career when the Free Play AI byte (sGameInfo+340) is 1. Called skaters
        // (reserved Call Skater slots) and the challenge AI are not ambient and stay, as with the option Off (maintenance 8245A9B8).
        if (settings.free_play || diag_.free_play) effective.ai_skaters = false;
        const float ped_scale = zombie_ ? 1.f : slider_scale(settings.pedestrians), car_scale = zombie_ ? 0.f : slider_scale(settings.traffic);
        for (auto& p : peds_) // a pending removal (a knocked-down zombie, or one beyond 15 when the mode went off): 0.5 s (+5988)
            if (p.active && p.remove_in >= 0.f && (p.remove_in -= dt) < 0.f) { p.active = false; p.gone = p.remove_reason; p.remove_in = -1.f; }
        if (!filled_) { // the initial fill
            filled_ = true;
            int spawned = 0;
            for (int t = 0; t < policy_.initial_tries && spawned < policy_.initial_spawns; ++t) {
                if (try_pedestrian(policy_.initial_min, policy_.initial_max, ped_scale, ground)) ++spawned;
                if (settings.new_traffic && try_vehicle(policy_.initial_min, policy_.initial_max, car_scale)) ++spawned;
            }
        }
        // One entity type per frame in rotation over four (pedestrians, vehicles, two not ported), 2 tries, 1 spawn.
        const auto turn = frame_++ % 4;
        // 826BA990..9B0: the census cull removes an entity when its 3D distance^2 - cull^2 >= 0.
        for (auto& p : peds_) if (p.active && !p.scripted && (distance3_squared(p.actor.world, centre_) >= ped_cull * ped_cull || ped_scale == 0.f)) { p.active = false; p.gone = "census cull"; }
        for (auto& c : cars_) if (c.active && !c.parked && (distance3_squared(c.vehicle.world, vehicle_centre_) >= policy_.vehicle_cull * policy_.vehicle_cull || car_scale == 0.f)) { c.active = false; c.gone = "census cull"; }
        if (turn == 0) for (int t = 0; t < 2; ++t) if (try_pedestrian(policy_.ped_spawn_min, ped_max, ped_scale, ground)) break;
        if (diag_.zombie_trace_every > 0 && frame_ % static_cast<unsigned>(diag_.zombie_trace_every) == 0) zombie_trace(skater);
        if (turn == 1 && settings.new_traffic) for (int t = 0; t < 2; ++t) if (try_vehicle(policy_.vehicle_spawn_min, policy_.vehicle_spawn_max, car_scale)) break;
        if (diag_.ahead > 0.f) place_test_pedestrian(skater, skater_velocity, ground);
        if (diag_.at && !test_ped_) place_test_pedestrian_at(skater, ground);
        if (diag_.car_ahead > 0.f && !test_car_) place_test_car(skater, skater_velocity, ground);
        if (diag_.toward > 0.f) send_test_pedestrian(skater, skater_velocity);
        // The pedestrians update in simulation ticks (the rotate-to-target is a per-tick step, the branch windows are a few
        // ticks wide): a frame that covers several ticks runs each of them.
        skater_ = skater;
        skater_velocity_ = skater_velocity;
        const int ticks = std::max(1, static_cast<int>(std::lround(dt * 60.f)));
        const float tick = dt / static_cast<float>(ticks);
        for (int t = 0; t < ticks; ++t) {
            for (auto& p : peds_) if (p.active) update_pedestrian(p, tick, ground, skater, skater_velocity);
            // Zombie mode: Island::Step 82763EE0 / Sync 82764480 skip the PedestrianCollisionPipeline (island +0x55C0, the
            // pedestrian-against-pedestrian assembly pairs; named by Island::InitWorld 82764FE8) and OnEntityCollision 82E38FB8 gives
            // a pedestrian-pedestrian contact no reaction: zombies pass through each other (lw2-zombie-behaviour.md 1.4).
            if (nav_ && !diag_.no_give_way && !zombie_) separate();
        }
        for (auto& c : cars_) {
            if (!c.active || c.parked) continue;
            const std::array<float, 3> before{c.vehicle.world[12], c.vehicle.world[13], c.vehicle.world[14]};
            const auto road_before = c.road;
            update_vehicle(c, dt, player);
            const float jump = std::hypot(c.vehicle.world[12] - before[0], c.vehicle.world[13] - before[1], c.vehicle.world[14] - before[2]);
            if (diag_.events && c.active && jump > 3.f) // diagnostics: a vehicle moving more than 3 m in one update
                std::cout << "LIVING_WORLD_EVENT frame " << frame_ << " vehicle " << c.recipe << " jumped " << jump << " m (road " << road_before << " -> " << c.road << ")\n";
            if (diag_.events && c.road != road_before) ++road_changes_;
        }
        // The ambient AI passes measure from the camera (UpdateAmbientSkatersSpawning 8245C548 / unspawn 8245D520: the camera
        // or stream focus); the last posed camera, else the player. The 5 m spawn rejection is from the human skater.
        update_ai(dt, eye_ && !diag_.drive ? *eye_ : player, player, effective, ground);
        if (diag_.events && frame_ % 30 == 0) // diagnostics: an AI skater under or far above the collision ground
            for (const auto& a : ais_) {
                if (!a.active || a.airborne) continue;
                const auto& w = a.actor.world;
                const auto y = ground(w[12], w[13] + 2.f, w[14], 6.f);
                if (!y || std::abs(w[13] - *y - 0.95f) > 0.5f) // line nodes ride about 0.95 m above the ground (median, University)
                    std::cout << "LIVING_WORLD_EVENT frame " << frame_ << " ai_skater " << a.model.stem().string() << " off the ground: line y " << w[13]
                              << " ground " << (y ? std::to_string(*y) : std::string("none within 4 m below")) << '\n';
            }
        if (diag_.events) { // diagnostics: pedestrian pairs overlapping (closer than 0.35 m) after this update
            for (std::size_t i = 0; i < peds_.size(); ++i)
                for (std::size_t j = i + 1; j < peds_.size(); ++j)
                    if (peds_[i].active && peds_[j].active &&
                        std::hypot(peds_[i].actor.world[12] - peds_[j].actor.world[12], peds_[i].actor.world[14] - peds_[j].actor.world[14]) < 0.35f &&
                        std::abs(peds_[i].actor.world[13] - peds_[j].actor.world[13]) < 1.f) ++overlap_updates_;
        }
        if (diag_.events && frame_ % 600 == 0) std::cout << "LIVING_WORLD_EVENT frame " << frame_ << " pedestrian overlap pair-updates " << overlap_updates_ << ", vehicle road changes so far " << road_changes_
                                                         << ", pedestrian steps off the navmesh " << nav_off_mesh_ << ", give-way stands " << give_ways_
                                                         << ", sidesteps " << oncomings_ << ", turn-asides " << turn_asides_ << ", unstuck " << unstucks_ << ", stumbles " << stumbles_
                                                         << ", separations " << separations_ << " (walk/walk "
                                                         << separations_by_state_[0] << ", walk/stand " << separations_by_state_[1] << ", stand/stand "
                                                         << separations_by_state_[2] << ")\n";
        if (diag_.events && frame_ % 600 == 0) std::cout << "LIVING_WORLD_EVENT frame " << frame_ << " update cost " << (updates_ ? update_ms_ / static_cast<double>(updates_) : 0.0) << " ms an update over " << updates_ << " updates\n";
        if (diag_.snaps && frame_ % 600 == 0) snap_summary();
        if (diag_.floating && frame_ % 600 == 0 && float_.tests) {
            const double n = static_cast<double>(float_.tests);
            std::cout << "LIVING_WORLD_FLOAT frame " << frame_ << ": " << float_.tests << " pedestrian ground tests, feet off the hit by over 5 cm "
                      << 100.0 * static_cast<double>(float_.over_5cm) / n << "%, over 15 cm " << 100.0 * static_cast<double>(float_.over_15cm) / n << "%, no hit "
                      << 100.0 * static_cast<double>(float_.misses) / n << "%, worst " << float_.worst << " m at " << float_.worst_at[0] << ',' << float_.worst_at[1] << ','
                      << float_.worst_at[2] << (diag_.ground_old ? " [ground=old]" : "") << '\n';
        }
        if (diag_.events && frame_ % 30 == 0) // diagnostics: pedestrian tracks (x z mode) to plot over the navmesh
            for (std::size_t k = 0; k < peds_.size(); ++k)
                if (peds_[k].active) std::cout << "LIVING_WORLD_PED " << frame_ << ' ' << k << ' ' << peds_[k].actor.world[12] << ' ' << peds_[k].actor.world[14]
                                               << ' ' << static_cast<int>(peds_[k].mode) << '\n';
        if (!diag_.freeze.empty() && freeze_moment()) {
            frozen_ = true;
            std::cout << "LIVING_WORLD_DIAG frozen at " << diag_.freeze << " (player " << player[0] << ',' << player[1] << ',' << player[2] << ')';
            if (const auto view = follow_view()) std::cout << " camera target " << (*view)[3] << ',' << (*view)[4] << ',' << (*view)[5];
            std::cout << '\n';
        }
    }
    // ==== career story ==== a frame between two physics ticks: the AI skaters at the frame's tick fraction (see pose).
    template <class Viewer>
    void pose_between(Viewer& viewer, float alpha) const {
        for (std::size_t slot = 0; slot < ais_.size() && slot < ai_blend_.size(); ++slot)
            if (ai_blend_[slot].valid && ais_[slot].active) submit_ai_blend(viewer, ais_[slot], ai_blend_[slot], alpha);
    }
    // `alpha`: the frame's fraction of a physics tick (1 = the newest pose); `steps`: the ticks this update covered.
    template <class Viewer>
    void pose(Viewer& viewer, float alpha = 1.f, float steps = 1.f) const {
        if (const auto view = follow_view()) {
            auto camera = viewer.camera();
            using V = std::remove_cvref_t<decltype(camera.position)>;
            camera.position = V{(*view)[0], (*view)[1], (*view)[2]};
            camera.look_at(V{(*view)[3], (*view)[4], (*view)[5]});
            viewer.set_camera(camera);
        }
        // cLivingWorldPresEntity::Update 827C1188: opacity = min(the distance fade from the camera, the spawn fade), the
        // shader's i_params.x. HOST: the distance runs to the root raised 1 m (TU3: GetBoundsCenter); an instance at
        // opacity 0 is hidden outright (no draw, no shadow; TU3 switches it to a transparent technique).
        const auto eye = viewer.camera().position;
        eye_ = std::array<float, 3>{eye.x, eye.y, eye.z};
        const auto opacity = [&](const Look& look, const Mat4& w) {
            const float dx = w[12] - eye.x, dy = w[13] + 1.f - eye.y, dz = w[14] - eye.z;
            const float fade = look.model ? look.model->opacity(std::sqrt(dx * dx + dy * dy + dz * dz), speed_kmh_) : 1.f;
            return std::min(fade, look.spawn_fade);
        };
        // Diagnostics events=1: a visible pop is an actor drawn above 25% opacity right after not being drawn, or the reverse.
        const auto forward = viewer.camera().forward();
        const auto note = [&](const char* kind, const std::string& name, float& shown, float now, const Mat4& w, bool active, const std::string& gone) {
            if (diag_.events && ((shown <= 0.f && now > 0.25f) || (shown > 0.25f && now <= 0.f))) {
                const float dx = w[12] - eye.x, dy = w[13] + 1.f - eye.y, dz = w[14] - eye.z, d = std::sqrt(dx * dx + dy * dy + dz * dz);
                const float angle = std::acos(std::clamp((dx * forward.x + dy * forward.y + dz * forward.z) / std::max(d, 1e-3f), -1.f, 1.f)) * 57.29578f;
                std::cout << "LIVING_WORLD_EVENT frame " << frame_ << ' ' << (now > 0.f ? "appears " : "vanishes ") << kind << ' ' << name << " opacity "
                          << (now > 0.f ? now : shown) << " camera distance " << d << " off-axis " << angle << " reason "
                          << (now > 0.f ? "spawn" : active ? "fade" : gone) << '\n';
            }
            shown = now;
        };
        std::vector<bool> prop_posed(tazers_.size(), false);
        for (const auto& p : peds_) {
            const float o = p.active && !population_hidden_ ? opacity(p.look, p.actor.world) : 0.f;
            note("pedestrian", p.recipe, p.shown, o, p.actor.world, p.active, p.gone);
            // SceneRenderView::UpdateEntityLOD 827E1D60 / PresentationEntity::UpdateLOD 8277E8C8 (research/RENDER_CULL_LOD.md 1.4):
            // the squared camera distance against renderview's character distances, then down to the first LOD with parts
            // (a pedestrian has LOD 0 and LOD 2). No hysteresis. HOST: the distance runs to the trajectory placement (TU3: the
            // entity position); no replay forcing (TU3 draws LOD 0 in replays).
            int lod = 0;
            if (p.lod2_instance && p.lod2_usable && character_lod_ && o > 0.f) {
                const float dx = p.actor.world[12] - eye.x, dy = p.actor.world[13] - eye.y, dz = p.actor.world[14] - eye.z;
                const float d2 = dx * dx + dy * dy + dz * dz;
                const auto& t = *character_lod_;
                lod = d2 >= t[0] * t[0] ? (d2 >= t[1] * t[1] ? 2 : 1) : 0;
                if (lod == 1) lod = 0; // no LOD 1 parts
            }
            if (lod != p.drawn_lod) { ++lod_switches_; p.drawn_lod = lod; }
            std::vector<Mat4> palette;
            if ((o > 0.f || diag_.snaps) && p.active && p.actor.clip) {
                const auto globals = ped_bank_->globals(p.actor.locals(*ped_bank_));
                if (o > 0.f) palette = (lod == 2 ? p.lod2_binding : p.actor.binding).palette(p.actor.world, globals);
                // ==== peds ==== UpdateHandPropTargetTransform 82E3E4F0: the hand-prop bone's world matrix x the grip placement
                if (o > 0.f && p.prop >= 0 && static_cast<std::size_t>(p.prop) < tazers_.size() && prop_bone_ >= 0) {
                    const Mat4 hand = render::multiply(render::multiply(p.actor.world, p.actor.binding.alignment), globals.at(static_cast<std::size_t>(prop_bone_)));
                    viewer.set_extra_actor_poses(tazers_[static_cast<std::size_t>(p.prop)].instance, std::vector<Mat4>{render::multiply(hand, tazer_place_)});
                    prop_posed[static_cast<std::size_t>(p.prop)] = true;
                }
                if (diag_.snaps) note_snap(0, p.recipe, p.snap, p.actor, *ped_bank_, globals, static_cast<int>(p.mode));
            } else p.snap.valid = false;
            viewer.set_extra_actor_poses(p.actor.instance, lod == 0 ? palette : std::vector<Mat4>{});
            viewer.set_extra_actor_look(p.actor.instance, p.look.red, p.look.blue, lod == 0 ? o : 0.f);
            if (p.lod2_instance) {
                viewer.set_extra_actor_poses(*p.lod2_instance, lod == 2 ? std::move(palette) : std::vector<Mat4>{});
                viewer.set_extra_actor_look(*p.lod2_instance, p.look.red, p.look.blue, lod == 2 ? o : 0.f);
            }
        }
        for (std::size_t k = 0; k < tazers_.size(); ++k) if (!prop_posed[k]) viewer.set_extra_actor_poses(tazers_[k].instance, std::vector<Mat4>{});
        for (const auto& c : cars_) {
            const float o = c.active && !population_hidden_ ? opacity(c.look, c.vehicle.world) : 0.f;
            note("vehicle", c.recipe, c.shown, o, c.vehicle.world, c.active, c.gone);
            viewer.set_extra_actor_poses(c.vehicle.instance, o > 0.f ? c.vehicle.palette() : std::vector<Mat4>{});
            viewer.set_extra_actor_look(c.vehicle.instance, c.look.red, c.look.blue, o);
        }
        for (const auto& c : signups_) {
            note("signup", c.entity, c.shown, c.active ? std::max(c.fade, 1e-3f) : 0.f, c.actor.world, c.active, "challenge unavailable / out of range");
            viewer.set_extra_actor_poses(c.actor.instance, c.active && ped_bank_ && !population_hidden_ ? c.actor.palette(*ped_bank_) : std::vector<Mat4>{});
            viewer.set_extra_actor_look(c.actor.instance, {1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, c.active ? c.fade : 0.f);
        }
        // ==== cheat codes ==== miniskaters on the AI skaters: the pose pass 0x8278E270 on each one's local pose (scale lanes x the
        // factor; the hips translation x 0.55: the port's AI skaters never wipe out, so the 15-tick ramp never starts).
        if (mini_ && skater_bank_ && !ai_mini_bones_) {
            ai_mini_bones_.emplace();
            std::string missing;
            for (const auto& m : cheats::kMiniSkaterScales) {
                const int b = bone_index(*skater_bank_, m.bone);
                if (b < 0) { missing += std::string(" ") + m.bone; continue; }
                ai_mini_bones_->push_back({static_cast<std::size_t>(b), m.scale});
                if (lower(m.bone) == "hips") ai_mini_hips_ = b;
            }
            std::cout << "CHEAT miniskaters AI skater pose pass: " << ai_mini_bones_->size() << " of " << cheats::kMiniSkaterScales.size()
                      << " bones in the skater bank" << (missing.empty() ? "" : "; not in it:") << missing << '\n';
        }
        const auto mini_pass = [&](std::vector<anim::Sqt>& pose) {
            for (const auto& [b, factor] : *ai_mini_bones_)
                if (b < pose.size()) for (unsigned c = 0; c < 3; ++c) pose[b].scale[c] *= factor;
            if (ai_mini_hips_ >= 0 && static_cast<std::size_t>(ai_mini_hips_) < pose.size()) {
                const float lift = cheats::miniskater_hips_translation(0);
                for (unsigned c = 0; c < 3; ++c) pose[static_cast<std::size_t>(ai_mini_hips_)].translation[c] *= lift;
            }
        };
        for (const auto& a : ais_) {
            if (population_hidden_) { // (a skater in the cutscene's cast is posed by the scene)
                if (const auto slot = static_cast<std::size_t>(&a - ais_.data()); slot < ai_blend_.size()) ai_blend_[slot].valid = false;
                if (a.lent) continue;
                viewer.set_extra_actor_poses(a.actor.instance, std::vector<Mat4>{});
                if (a.actor.attachment) viewer.set_extra_actor_poses(a.actor.attachment->instance, std::vector<Mat4>{});
                continue;
            }
            std::vector<Mat4> body, board;
            // ==== career story ==== the follow leader: his deck is drawn at the line's recorded orientation, so his feet are
            // put on THAT deck (npc_feet.hpp: retail's AI is a physical skater whose foot IK does this). leader_feet=off
            // leaves the feet on the pose's own deck (the earlier look).
            const bool planted = a.active && a.leader && a.actor.clip && diag_.leader_board_recorded && diag_.leader_feet && a.actor.attachment
                                 && a.actor.attachment->bone >= 0 && leader_feet_rig();
            if (planted) {
                auto pose = a.actor.locals(*skater_bank_);
                if (mini_ && ai_mini_bones_) mini_pass(pose);
                auto globals = skater_bank_->globals(pose);
                board = a.actor.attachment_palette(globals);
                if (!board.empty()) {
                    const Mat4 clip_board = board[0];
                    const Mat4 model = render::multiply(a.actor.world, a.actor.binding.alignment);
                    // (the riding pose's deck on the RECORDED board frame: the offset must not carry the body's own turn)
                    Mat4 rest_board = render::multiply(a.air_board_q ? render::multiply(rotation_only(pose_matrix(*a.air_board_q, {0.f, 0.f, 0.f})), a.actor.binding.alignment) : model, leader_rest_deck_);
                    { // the riding clip's deck can point the other way round than the graph pose's (the stance the clip was
                      // authored in): a deck turned half round about its up axis is the same deck, so take the turn nearer the live one
                        const auto lc = static_cast<std::size_t>(leader_feet_rig_->axis[0]), wc = static_cast<std::size_t>(leader_feet_rig_->axis[1]);
                        float along = 0.f;
                        for (std::size_t r = 0; r < 3; ++r) along += rest_board[lc * 4 + r] * clip_board[lc * 4 + r];
                        if (along < 0.f) for (std::size_t r = 0; r < 3; ++r) { rest_board[lc * 4 + r] = -rest_board[lc * 4 + r]; rest_board[wc * 4 + r] = -rest_board[wc * 4 + r]; }
                    }
                    leader_board(a, board, &rest_board, static_cast<std::size_t>(leader_feet_rig_->axis[0]), diag_.leader_air_board_pose);
                    note_board_gap(a, clip_board, board[0]);
                    if (!a.ragdoll && ((a.air_board_q && a.board_rest) || a.physical_deck)) {
                        // off in the air (the feet leave the deck through a flip; the recorded deck spins): eased out over the
                        // first 0.08 s of an air and in over the first 0.12 s on the ground (HOST times)
                        const float amount = a.airborne ? std::clamp(1.f - a.air_time / 0.08f, 0.f, 1.f) : std::clamp(a.ground_time / 0.12f, 0.f, 1.f);
                        const npc_feet::M3 drawn = npc_feet::mul(npc_feet::transposed(npc_feet::rotation(model)), npc_feet::rotation(board[0]));
                        const auto result = npc_feet::plant(pose, globals, skater_bank_->parents(), *leader_feet_rig_, drawn, amount);
                        if (result.feet > 0) globals = skater_bank_->globals(pose);
                        if (diag_.board_gap && ++leader_feet_samples_ % 300 == 0) {
                            const auto& g = leader_feet_rig_;
                            const npc_feet::M3 deck = npc_feet::rotation(globals[static_cast<std::size_t>(g->deck)]);
                            const auto coords = [&](int foot) {
                                const auto d = npc_feet::sub(npc_feet::position(globals[static_cast<std::size_t>(foot)]), npc_feet::position(globals[static_cast<std::size_t>(g->deck)]));
                                std::array<float, 3> out{};
                                for (std::size_t k = 0; k < 3; ++k) {
                                    const auto c = static_cast<std::size_t>(g->axis[k]);
                                    out[k] = g->sign[k] * (deck[c] * d[0] + deck[3 + c] * d[1] + deck[6 + c] * d[2]);
                                }
                                return out;
                            };
                            const auto l = coords(g->left.foot), r = coords(g->right.foot);
                            std::cout << "MISSION_LEADER feet: " << (a.graph && graph_ready(a) ? a.graph->tree_name() : std::string("(clip)")) << " amount " << amount << " planted "
                                      << result.feet << " moved " << result.moved << " m; ankles from the deck joint (long, wide, up) L " << l[0] << ' ' << l[1] << ' ' << l[2]
                                      << " R " << r[0] << ' ' << r[1] << ' ' << r[2] << std::endl;
                        }
                    }
                }
                body = a.actor.binding.palette(a.actor.world, globals);
            } else if (a.active) std::tie(body, board) = mini_ && ai_mini_bones_ ? a.actor.palettes(*skater_bank_, mini_pass) : a.actor.palettes(*skater_bank_);
            if (diag_.snaps && a.active && a.actor.clip && a.fade > 0.05f) note_snap(1, a.model.stem().string(), a.snap, a.actor, *skater_bank_, skater_bank_->globals(a.actor.locals(*skater_bank_)), static_cast<int>(a.move));
            else a.snap.valid = false;
            // the joints the on-board bank has no bones for (mini skaters: they stay on their parents)
            if (a.active && a.actor.clip && a.actor.binding.inverse_bind.size() == body.size() && !(mini_ && ai_mini_bones_)) {
                const auto locals = a.actor.locals(*skater_bank_);
                const auto globals = skater_bank_->globals(locals);
                apply_helpers(a, body, locals, globals);
                apply_fingers(a, body, globals);
                if (a.leader && a.rider == 0) apply_leader_face(a, body, globals);
            }
            if (!planted && a.active && a.leader && !board.empty() && diag_.leader_board_recorded) {
                const Mat4 clip_board = board[0];
                leader_board(a, board, nullptr);
                note_board_gap(a, clip_board, board[0]);
            }
            if (a.active && a.falling) a.falling->pose(body, board);
            if (hover_ && a.active) { // mcfly: the trucks (and the wheels under them) at zero scale, the deck kept
                for (const auto s : a.truck_slots)
                    if (s < board.size()) for (unsigned c = 0; c < 3; ++c) for (unsigned r = 0; r < 3; ++r) board[s][c * 4 + r] = 0.f;
                if (!ai_cheat_logged_) {
                    ai_cheat_logged_ = true;
                    std::cout << "CHEAT mcfly AI skater boards: " << a.truck_slots.size() << " of " << board.size() << " board joints hidden"
                              << (a.truck_slots.empty() ? " (no Truck_Front / Truck_Back joint in the AI board model)" : "") << '\n';
                }
            }
            note("ai_skater", a.model.stem().string(), a.shown, a.active ? std::max(a.fade, 1e-3f) : 0.f, a.actor.world, a.active, a.gone);
            // ==== career story ==== (user play 2026-11-15: "the follow character flickers / jitters") the AI skaters advance once
            // per physics tick while the picture is drawn more often: keep the palettes of the last two simulation steps and
            // draw their blend at the frame's tick fraction, as the player's own poses are (pose_between on the other frames).
            const std::size_t slot = static_cast<std::size_t>(&a - ais_.data());
            if (ai_blend_.size() < ais_.size()) ai_blend_.resize(ais_.size());
            auto& blend = ai_blend_[slot];
            const std::array<float, 3> at{a.actor.world[12], a.actor.world[13], a.actor.world[14]};
            blend.body[0] = std::move(blend.body[1]); blend.board[0] = std::move(blend.board[1]);
            blend.body[1] = std::move(body); blend.board[1] = std::move(board);
            const float jx = at[0] - blend.at[0], jy = at[1] - blend.at[1], jz = at[2] - blend.at[2], reach = 1.5f * (std::max)(1.f, steps);
            if (!blend.valid || !a.active || blend.body[0].size() != blend.body[1].size() || blend.board[0].size() != blend.board[1].size()
                || jx * jx + jy * jy + jz * jz > reach * reach) { // a spawn, a respawn, a teleport: no blend across it
                blend.body[0] = blend.body[1]; blend.board[0] = blend.board[1];
            }
            blend.at = at; blend.valid = a.active; blend.steps = (std::max)(1.f, steps);
            submit_ai_blend(viewer, a, blend, alpha);
            // The skater's fade-in (HOST: the body only; the board bundle, and so its look, is shared by every AI slot).
            viewer.set_extra_actor_look(a.actor.instance, {1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, a.fade);
        }
    }
    // ==== skater contact ==== The pedestrians' skater collision capsules (cLWPedestrianCollision::InitCollisionBodies
    // 82E268C8: collision group 11, a 3-part assembly built at 82E26640 from the model's capsules {radius, length, mass},
    // half-length = length / 2) near `centre`, for the physics solve (DeckLab external capsules). Placement
    // (Pedestrian::FillSkaterCollisionPartTargetTransforms 82E35838): the main body on one skeleton matrix, aimed by a
    // look-at; each arm at the midpoint of a matrix and the next one. INFERRED: those matrices read as Hips aimed at Neck
    // and Arm -> ForeArm (the sim skeleton's order is not decoded). They follow the pose in every state, falls included.
    struct Capsule {
        std::array<float, 3> a{}, b{}, velocity{};
        float radius = 0.f, mass = 0.f;
        std::size_t ped = 0; // the pedestrian slot (touched()), or the AI skater slot (ai_collision)
        std::uint32_t group = 11;
        bool arm = false;    // a pedestrian's arm capsule (contact tags 1 / 2: touched())
    };
    // ==== skater contact ==== The vehicles' skater collision bodies near `centre` (TU3 cLWVehicleCollision::
    // InitCollisionBodies 82C37458: one body per vehicle, collision group 8; LWVehicleModel::CreateFromMesh 82C37018: the
    // model's collision mesh plus a box of half the model's dimensions; mass kVehicleWorldCollisionDensity 500 x the
    // dimensions' product, 82C37630; placed on the vehicle every frame, 82E0DD78). The board and the skater's body hit it in
    // the solve (group 8 pairs with the riding board 4, the riding skeleton 5, the ragdoll 6 / 7 and the walker 17 / 18 /
    // 20); the skater side is TU3's ordinary feedback (a contact force over Wipeout_GroundVehicleContact 9.0 bails,
    // wipeout reason 7; under it the car is a wall). HOST: the box alone (no collision mesh), centred on the model's bounds.
    struct Box {
        std::array<float, 3> centre{}, x{}, y{}, z{}, half{}, velocity{};
        float mass = 0.f;
        std::size_t car = 0;
    };
    std::vector<Box> vehicle_collision(const std::array<float, 3>& centre, float range) const {
        std::vector<Box> out;
        for (std::size_t k = 0; k < cars_.size(); ++k) {
            const auto& c = cars_[k];
            if (!c.active) continue;
            const auto& w = c.vehicle.world;
            const float dx = w[12] - centre[0], dy = w[13] - centre[1], dz = w[14] - centre[2];
            if (dx * dx + dy * dy + dz * dz > range * range) continue;
            Box b;
            b.car = k;
            for (unsigned i = 0; i < 3; ++i) {
                b.half[i] = (c.vehicle.box_max[i] - c.vehicle.box_min[i]) * 0.5f;
                b.x[i] = w[i];
                b.y[i] = w[4 + i];
                b.z[i] = w[8 + i];
                b.velocity[i] = w[8 + i] * c.speed;
            }
            const std::array<float, 3> mid{(c.vehicle.box_max[0] + c.vehicle.box_min[0]) * 0.5f, (c.vehicle.box_max[1] + c.vehicle.box_min[1]) * 0.5f, (c.vehicle.box_max[2] + c.vehicle.box_min[2]) * 0.5f};
            for (unsigned i = 0; i < 3; ++i) b.centre[i] = w[12 + i] + w[i] * mid[0] + w[4 + i] * mid[1] + w[8 + i] * mid[2];
            b.mass = 500.f * 8.f * b.half[0] * b.half[1] * b.half[2];
            out.push_back(b);
        }
        return out;
    }
    // Vehicle::OnEntityCollision 82C3C150: a skater contact faster than the characteristics' threshold (0.1) zeroes two of the
    // vehicle's floats and sets a flag (INFERRED: it is hit and stops); the vehicle never pushes the skater itself. Here
    // the car stops and starts again by its ordinary acceleration.
    void vehicle_touched(std::size_t car) {
        if (car >= cars_.size() || !cars_[car].active) return;
        if (cars_[car].speed > 0.f) ++vehicle_hits_;
        cars_[car].speed = 0.f;
        cars_[car].accel = 0.f;
    }
    std::size_t vehicle_hits() const { return vehicle_hits_; }
    // The AI skaters' bodies near `centre`. In TU3 an ambient AI skater is a full actor in the same simulation: its board
    // (collision group 4) meets the player's board and its skeleton (group 5) the player's skeleton, each the ragdoll too
    // (the native group table). HOST: the port's AI skaters are played back, not simulated, so each is a body capsule from
    // the hips to the head (0.2 m, 60 kg) and a board capsule (0.06 m along the deck) that the player runs into (ai_touched).
    std::vector<Capsule> ai_collision(const std::array<float, 3>& centre, float range) const {
        std::vector<Capsule> out;
        if (!skater_bank_) return out;
        if (ai_bones_[0] == -2) { ai_bones_ = {bone_index(*skater_bank_, "HIPS"), bone_index(*skater_bank_, "HEAD"), bone_index(*skater_bank_, "SKATEBOARD_ROOT")}; }
        if (ai_bones_[0] < 0 || ai_bones_[1] < 0) return out;
        for (std::size_t s = 0; s < ais_.size(); ++s) {
            const auto& a = ais_[s];
            if (!a.active || !a.actor.clip || a.fade < 0.5f) continue;
            const auto& w = a.actor.world;
            const float dx = w[12] - centre[0], dy = w[13] - centre[1], dz = w[14] - centre[2];
            if (dx * dx + dy * dy + dz * dz > range * range) continue;
            const auto globals = skater_bank_->globals(a.actor.locals(*skater_bank_));
            const Mat4 base = render::multiply(w, a.actor.binding.alignment);
            const auto at = [&](int bone) { const auto m = render::multiply(base, globals.at(static_cast<std::size_t>(bone))); return std::array<float, 3>{m[12], m[13], m[14]}; };
            // ==== career story ==== (user play 2026-11-15: "can't collide with Shingo / Reda") the whole skater, not the trunk
            // alone: from the shins (0.35 m over the board root, else the hips) to the head, 0.25 m, a skater's weight. HOST sizes.
            const auto lying = a.falling ? std::optional(a.falling->place()) : std::nullopt;
            Capsule body;
            body.a = lying ? (*lying)[0] : at(ai_bones_[0]);
            if (ai_bones_[2] >= 0 && !lying) {
                const auto m = render::multiply(base, globals.at(static_cast<std::size_t>(ai_bones_[2])));
                body.a = {m[12] + m[4] * 0.35f, m[13] + m[5] * 0.35f, m[14] + m[6] * 0.35f};
            }
            body.b = lying ? (*lying)[1] : at(ai_bones_[1]);
            body.radius = 0.25f;
            body.mass = 75.f;
            body.velocity = a.velocity;
            body.ped = s;
            body.group = 5;
            out.push_back(body);
            if (ai_bones_[2] >= 0 && !lying) {
                const auto m = render::multiply(base, globals.at(static_cast<std::size_t>(ai_bones_[2])));
                Capsule board;
                for (unsigned i = 0; i < 3; ++i) { board.a[i] = m[12 + i] - m[8 + i] * 0.35f; board.b[i] = m[12 + i] + m[8 + i] * 0.35f; }
                board.radius = 0.06f;
                board.mass = 3.f;
                board.velocity = a.velocity;
                board.ped = s;
                board.arm = true; // (the board capsule, for ai_touched: not the body)
                board.group = 4;
                out.push_back(board);
            }
        }
        return out;
    }
    // The player's skeleton met an AI skater's body. TU3: both are full actors, the contact is an impact on the player's
    // skeleton and the ordinary wipeout feedback bails him (the AI skater bails too: ai_skater bail times). HOST: the port's
    // AI skaters are played back, so a touch of the body at a closing speed of `kAiBumpSpeed` or more bails the player (the
    // living-world push, away from the AI skater), and a challenge's opponent or leader goes down too; an ambient one rides on. INFERRED threshold.
    static constexpr float kAiBumpSpeed = 2.5f;
    void ai_touched(std::size_t slot, bool skeleton_on_body, const std::array<float, 3>& at, const std::array<float, 3>& velocity) {
        ++ai_contacts_;
        if (!skeleton_on_body || skater_down_ || slot >= ais_.size() || takedown_push_) return;
        const auto& a = ais_[slot];
        float nx = at[0] - a.actor.world[12], nz = at[2] - a.actor.world[14];
        const float n = std::sqrt(nx * nx + nz * nz);
        if (n > 1e-4f) { nx /= n; nz /= n; } else { nx = 0.f; nz = 1.f; }
        const float closing = -((velocity[0] - a.velocity[0]) * nx + (velocity[2] - a.velocity[2]) * nz);
        if (closing < kAiBumpSpeed) return;
        takedown_push_ = std::array<float, 3>{nx, 0.f, nz};
        ++ai_bumps_;
        std::cout << "LIVING_WORLD AI skater bump: " << a.model.stem().string() << " closing " << closing << " m/s -> the player bails\n";
        if (a.rider > 0) {
            if (rider_hit && a.track.on()) rider_hit(a.rider);
        } else if (a.leader && !a.pinned && physical_leader_) physical_leader_->knock();
    }
    std::size_t ai_bumps() const { return ai_bumps_; }
    std::size_t ai_contacts() const { return ai_contacts_; }
    std::vector<Capsule> skater_collision(const std::array<float, 3>& centre, float range) const {
        std::vector<Capsule> out;
        if (!ped_bank_) return out;
        for (const int b : collision_bones_) if (b < 0) return out;
        for (std::size_t s = 0; s < peds_.size(); ++s) {
            const auto& p = peds_[s];
            if (!p.active || !p.look.model || !p.actor.clip) continue;
            const auto& main = p.look.model->collision_main;
            const auto& arm = p.look.model->collision_arm;
            if (!(main[0] > 0.f) || !(arm[0] > 0.f)) continue;
            const float dx = p.actor.world[12] - centre[0], dy = p.actor.world[13] - centre[1], dz = p.actor.world[14] - centre[2];
            if (dx * dx + dy * dy + dz * dz > range * range) continue;
            const auto globals = ped_bank_->globals(p.actor.locals(*ped_bank_));
            const Mat4 base = render::multiply(p.actor.world, p.actor.binding.alignment);
            std::array<std::array<float, 3>, 6> at{};
            for (std::size_t k = 0; k < 6; ++k) {
                const auto w = render::multiply(base, globals.at(static_cast<std::size_t>(collision_bones_[k])));
                at[k] = {w[12], w[13], w[14]};
            }
            const auto segment = [&](const std::array<float, 3>& centre_point, const std::array<float, 3>& toward, const std::array<float, 3>& fallback,
                                     const std::array<float, 3>& params) {
                std::array<float, 3> axis{toward[0] - centre_point[0], toward[1] - centre_point[1], toward[2] - centre_point[2]};
                const float n = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
                axis = n > 1e-4f ? std::array<float, 3>{axis[0] / n, axis[1] / n, axis[2] / n} : fallback;
                const float h = params[1] * 0.5f;
                Capsule c;
                for (std::size_t k = 0; k < 3; ++k) { c.a[k] = centre_point[k] - axis[k] * h; c.b[k] = centre_point[k] + axis[k] * h; }
                c.radius = params[0];
                c.mass = params[2];
                c.velocity = p.velocity;
                c.ped = s;
                out.push_back(c);
            };
            segment(at[0], at[1], {0.f, 1.f, 0.f}, main);
            for (std::size_t k : {2u, 4u}) {
                const std::array<float, 3> mid{(at[k][0] + at[k + 1][0]) * 0.5f, (at[k][1] + at[k + 1][1]) * 0.5f, (at[k][2] + at[k + 1][2]) * 0.5f};
                segment(mid, at[k + 1], {0.f, -1.f, 0.f}, arm);
                out.back().arm = true;
            }
        }
        return out;
    }
    // The board or the skater's body touched this pedestrian's capsules on the last physics ticks: Pedestrian::
    // OnEntityCollision 82E38FB8 -> PedestrianColliding (System::hit). `player` / `velocity` are the body that touched it
    // (the skater's own position and velocity, not the board's when the skater is off it). TU3 has no speed gate
    // (DetermineOverallCollisionType 82E38400 only gates by distance and by the part touched). HOST: a contact closing
    // slower than 0.3 m/s is a resting touch (standing beside one) and is ignored; every other contact is a Full hit (the
    // Light flinch of an arm touch, LightHit*Channel, is not ported: the touch does not carry the capsule part).
    void touched(std::size_t ped, bool by_board, const std::array<float, 3>& player, const std::array<float, 3>& velocity, bool arm = false) {
        if (ped >= peds_.size()) return;
        auto& p = peds_[ped];
        p.by_player = true;
        if (!p.active || p.mode == Mode::fall || p.mode == Mode::down) return;
        float dx = p.actor.world[12] - player[0], dz = p.actor.world[14] - player[2];
        const float d = std::hypot(dx, dz);
        if (d > 1e-4f) { dx /= d; dz /= d; } else { dx = 0.f; dz = 1.f; }
        const float closing = (velocity[0] - p.velocity[0]) * dx + (velocity[2] - p.velocity[2]) * dz;
        if (diag_.events)
            std::cout << "LIVING_WORLD_EVENT skater contact pedestrian " << ped << (arm ? " (arm)" : "") << " by the " << (by_board ? "board" : "skater") << " closing at " << closing
                      << " m/s mode " << static_cast<int>(p.mode) << '\n';
        // Pedestrian::DetermineOverallCollisionType 82E38400: a contact on an arm capsule (tags 1 / 2) is Light, a flinch on a channel
        // (LightHit*Channel: not ported) with no stagger and no fall, while a state byte is set; else Full like the body's. INFERRED:
        // that byte is what the attack states' SetAttemptingTakedown clears, so during a takedown attempt the arms count: the
        // records' windows put the skater 0.6 .. 1.4 m away, where the hands of the push reach him and the body does not.
        if (arm && p.chase != PedSlot::Chase::attempt) return;
        // A takedown attempt (the non-interruptible PedestrianTakeDownChasee): the contact is the attempt's success flag (Update
        // 826A4BE8), not a stagger or a fall.
        if (p.chase == PedSlot::Chase::attempt) { p.attempt_contact = true; return; }
        if (p.chase == PedSlot::Chase::out && p.attempt_hit) return; // TakedownSuccessful: non-interruptible (a failed one answers a Collision intent)
        if (closing < 0.3f) return;
        ++contacts_;
        if (hit(p, dx, dz, closing)) note_anger(p); // ==== peds ==== the `collision` mood event about the skater (a loose board counts as his: INFERRED, the body's owner)
    }
    // The pedestrian animation sets from the retail attribute database (db.big livingworld_entity_animation): default for
    // the men, female, bum, and zombie for zombie mode (OverrideAnimData overrideEntityName="zombie"). HOST: which set an
    // entity uses is told from its recipe name (archetype_of), not from its livingworld_entities record. A set that cannot
    // be read is replaced by the built-in copy at bind().
    void load_animation_sets(const assets::AttribDatabase& db, const ClipBank& bank) {
        std::vector<std::string> takedown_keys;
        try { takedown_keys = load_chase_data(db); } catch (const std::exception& e) { takedown_tables_.clear(); std::cout << "LIVING_WORLD zombie takedowns unavailable: " << e.what() << '\n'; }
        for (const auto& [key, collection] : std::initializer_list<std::pair<const char*, const char*>>{{"NPC", "default"}, {"FEM", "female"}, {"BUM", "bum"}, {"ZOMBIE", "zombie"}})
            try {
                auto set = AnimSet::load(db, collection, bank, takedown_keys);
                if (set.rows.empty() || !set.list("FwdWalkCyc") || !set.list("IdleBasicCyc")) { std::cout << "LIVING_WORLD animation set " << collection << " incomplete in db.big: built-in copy\n"; continue; }
                std::cout << "LIVING_WORLD animation set " << key << " = livingworld_entity_animation/" << collection << ": " << set.rows.size() << " speed rows, " << set.key_count()
                          << " clip keys, walk " << set.list("FwdWalkCyc")->front().name << " (" << set.list("FwdWalkCyc")->front().windows.size() << " branch windows), recovery " << set.recovery << " s\n";
                anim_sets_[key] = std::move(set);
            } catch (const std::exception& e) { std::cout << "LIVING_WORLD animation set " << collection << " unavailable (" << e.what() << "): built-in copy\n"; }
    }
    // With the capsules in the solve the knockdown comes from their contacts (touched()), not the HOST contact radius (which
    // still applies to a pedestrian whose model has no capsules, e.g. an S3CENSUS2 file).
    void set_physics_contacts(bool on) { physics_contacts_ = on; }
    std::size_t contacts() const { return contacts_; }
    // The collision ray the pedestrians test their way with (they collide with the world in TU3).
    void set_ray_probe(RayProbe probe) { ray_ = std::move(probe); }
    // The district navmesh the pedestrians walk (null: the HOST wander).
    void set_navmesh(const NavMesh* nav) { nav_ = nav; }
    std::size_t nav_paths() const { return nav_paths_; }
    std::size_t nav_failures() const { return nav_failures_; }
    std::size_t active_pedestrians() const { return count_active(peds_); }
    bool zombie_mode() const { return zombie_; } // ==== cheat codes ==== IsZombieMode as this system runs it (the cheat, or diagnostics zombie=1)
    // ==== cheat codes ==== the takedown's two ends on the skater. set_skater_down: Actor::IsWipedOut (the chase graph's ChaseeIsWipedOut:
    // no attempt on, and no chase of, a skater who is down). take_takedown: a takedown succeeded since the last call: the unit vector
    // from the pedestrian to the skater that TakeDownTargetableSuccess hands the skater (Actor sub_82592390 -> ExternalPlayerImpulse).
    void set_skater_down(bool down) { skater_down_ = down; }
    std::optional<std::array<float, 3>> take_takedown() { return std::exchange(takedown_push_, std::nullopt); }
    // ==== peds ==== a central HUD text the living world shows the player (the taze's ID_CHASE_TAZER_1 / _2), once.
    std::optional<std::string> take_hud_message() { return std::exchange(hud_message_, std::nullopt); }
    // ==== peds ==== HOST (the user, 2026-11-22: in the real game the picture goes negative while you are tazed; TU3 source not found,
    // bugfix-nov20b-tazenegative.md): true from the taze's hit until the tazing pedestrian's TazeEntity ends (EndTaze / cut short).
    bool player_tazed() const {
        for (const auto& p : peds_) if (p.active && p.taze == PedSlot::Taze::fire && p.taze_fired && p.taze_hit_player) return true;
        return false;
    }
    std::size_t zombie_chases() const { return chases_; }
    std::size_t takedown_attempts() const { return attempts_; }
    std::size_t takedown_hits() const { return takedown_hits_; }
    std::size_t active_vehicles() const { return count_active(cars_); }
    std::size_t active_ai_skaters() const { return count_active(ais_); }
    // Reactions so far (trace): pedestrians that stepped / jumped aside, were knocked down; vehicles braking for the skater.
    std::size_t avoids() const { return avoids_; }
    std::size_t knockdowns() const { return knockdowns_; }
    std::size_t skater_stops() const { return skater_stops_; }
    std::size_t ai_pushes() const { return ai_pushes_; }
    std::size_t ai_pops() const { return ai_pops_; }
    std::size_t ai_joins() const { return ai_joins_; } // AI skaters that rode on onto another line (FindNewPath)
    std::size_t ai_at_line_end() const { std::size_t n = 0; for (const auto& a : ais_) n += a.active && a.at_end ? 1 : 0; return n; }
    // Capture framing: the first active vehicle's placement.
    std::optional<Mat4> first_vehicle() const {
        for (const auto& c : cars_) if (c.active) return c.vehicle.world;
        return std::nullopt;
    }
    std::size_t pedestrian_slots() const { return peds_.size(); }
    // renderview's character LOD distances (0xF412FC7B191F16C8: 15, 15, 25 m; SceneRenderView::GetLODDistancesFromAttrib 827E1AD8).
    // Unset: every pedestrian stays LOD 0 (the pre-LOD behaviour).
    void set_character_lod_distances(std::array<float, 3> d) { character_lod_ = d; }
    // Pedestrians currently drawn with their LOD 2 bundle, and LOD changes so far (diagnostics).
    std::size_t lod2_drawn() const { std::size_t n = 0; for (const auto& p : peds_) n += p.drawn_lod == 2; return n; }
    std::size_t lod_switches() const { return lod_switches_; }
    std::size_t vehicle_slots() const { return cars_.size(); }
    const std::string& recipe(std::size_t slot, bool vehicle) const { return vehicle ? cars_.at(slot).recipe : peds_.at(slot).recipe; }
    std::size_t ai_skater_slots() const { return ais_.size(); }

private:
    enum class Mode { walk, idle, avoid, fall, down, getup };
    // The model's presentation (Census::look) and the colours drawn at spawn (Pedestrian::InitModels 82E34EB8 /
    // Vehicle::InitModels 82C3CB30: rand % Num_Colors1 / Num_Colors2); default the identity red / blue.
    struct Look {
        const ModelLook* model = nullptr;
        std::array<float, 3> red{1.f, 0.f, 0.f}, blue{0.f, 0.f, 1.f};
        float spawn_fade = 1.f; // cLivingWorldPresEntity +576 (0 at creation only for Model_Type != 0, +1/30 a frame)
    };
    // Diagnostics snaps=1: the pose and placement an actor was last drawn with.
    struct SnapTrack {
        std::vector<std::array<float, 3>> bones; // bone positions in the actor's own frame
        Mat4 world{};
        const anim::ClipFrames* clip = nullptr;
        bool valid = false;
    };
    struct SignupSlot {
        std::string challenge, entity, anim_set;
        int on_start = 0;
        float box = 90.f;
        std::filesystem::path model;
        Mat4 spawn{};
        std::optional<Mat4> alternate; // OnStart 2: the spot while his own challenge runs
        bool at_alternate = false;     // where the active actor was placed
        Pedestrian actor;
        bool active = false, warned = false, free = false;
        float fade = 0.f;
        mutable float shown = 0.f;
    };
    // IdleBasicCyc per animation set (RECOVERED, livingworld_entity_animation remaps: private/living-world/animation/remaps.json records
    // marquee 66F08967879F825C, marquee_board 1639CBC9A68E92FE, marquee_horn 89BE790D9B52D624, marquee_photographer D2B7EFDF5BFB5D2B).
    static std::vector<std::string> signup_idles(const std::string& set) {
        if (set == "marquee") return {"IP_WNDR_STND_IDLE1_0_CYC", "IP_WNDR_STND_IDLE2_0_CYC", "IP_WNDR_STND_IDLE3_0_CYC", "IP_WNDR_STND_IDLE4_0_CYC", "IP_WNDR_STND_IDLE5_0_CYC", "IP_WNDR_STND_IDLE6_0_CYC"};
        if (set == "marquee_board") return {"IP_WNDR_STNDWBOARD_IDLE1_0_CYC", "IP_WNDR_STNDWBOARD_IDLE2_0_CYC", "IP_WNDR_STNDWBOARD_IDLE3_0_CYC"};
        if (set == "marquee_horn") return {"IP_WNDR_STNDWHORN_IDLE1_0_CYC", "IP_WNDR_STNDWHORN_IDLE2_0_CYC"};
        if (set == "marquee_photographer") return {"PHOT_STAND_IDLE_N_0_CYC"};
        return {};
    }
    std::vector<SignupSlot> signups_;
    bool population_hidden_ = false;
    // ==== cheat codes ==== a livingworld_entity_takedown record and a livingworld_entities_chase row (load_chase_data)
    struct Takedown {
        std::string name, other;
        float time = 0.f, min_distance = 0.f, max_distance = 0.f, right_deg = 0.f, left_deg = 0.f;
        std::uint32_t type = 0;
        float min_closing = 0.f;
        bool can_mirror = false, rotate = false;
    };
    struct TakedownTable { std::vector<Takedown> records; float lag = 0.06f, width = 0.2f; }; // a livingworld_entity_takedown row
    struct ChaseRow { float escape = 0.f; std::uint32_t takedowns = 0; };
    // The motion graph's attack states (miscload.big data/state/livingworldentities/pedestrian/motiongraph/motiongraph_takedown.xml):
    // a takedown record's name is the intent of one state; the state plays this animation key of the pedestrian's animation set
    // (its Success / Fail keys after it), mirrored for the L states.
    struct AttackState { const char* intent; const char* anim; bool mirror; };
    static constexpr AttackState kAttackStates[] = {
        {"ClothesLineR", "TakedownClothesLine", false}, {"ClothesLineL", "TakedownClothesLine", true},
        {"PushR135", "TakedownPushRight135", false},    {"PushL135", "TakedownPushRight135", true},
        {"PushR90", "TakedownPushRight90", false},      {"PushL90", "TakedownPushRight90", true},
        {"PushFront", "TakedownPushFront", false},      {"PushCatch", "TakedownPushCatch", false},
        {"CheckFront", "TakedownCheckFront", false},    {"CheckRight", "TakedownCheckRight", false},
        {"CheckLeft", "TakedownCheckRight", true}};
    static const AttackState* attack_state(std::string_view intent) {
        for (const auto& s : kAttackStates) if (intent == s.intent) return &s;
        return nullptr;
    }
    struct PedSlot {
        std::string recipe;
        std::filesystem::path model;
        // TU3 LOD (research/RENDER_CULL_LOD.md 1.4): the recipe's LOD 2 bundle, its viewer instance and binding.
        std::filesystem::path lod2_model;
        std::optional<std::size_t> lod2_instance;
        Binding lod2_binding;
        bool lod2_usable = true;
        mutable int drawn_lod = 0;
        std::string archetype;
        Pedestrian actor;
        Look look;
        std::string gone;           // why it was last removed (diagnostics)
        mutable float shown = 0.f;  // the opacity it was last drawn at (diagnostics)
        // Navmesh walking: the current target, the path corners to it, the iterator's failure memory.
        std::vector<NavMesh::Vec> path;
        std::size_t corner = 0;
        NavMesh::Vec target{};
        bool last_failed = false, last_timeout = false;
        int failures = 0;
        bool resume = false;        // standing to give way: walk on along the same path afterwards
        float give_way_cooldown = 0.f;
        bool active = false;
        Mode mode = Mode::walk;
        float timer = 0.f;
        std::string fall;            // knockdown direction clip part: F, B, L1
        bool fall_mirrored = false;  // knocked to the right: the left clips mirrored
        std::array<float, 3> velocity{}; // over the last update (the collision capsules' velocity)
        float remove_in = -1.f;          // >= 0: removed when it runs out (zombie mode, the 0.5 s of 826C1490 / 8269E170)
        std::string remove_reason;
        float zombie_replan = 0.f;       // seconds to the next path to its ZombieFollow target (HOST re-plan interval)
        NavMesh::Vec zombie_want{};      // the ZombieFollow target before the mesh projection (the re-plan test)
        float zombie_speed = 0.f;        // (unused since 2026-11-12: the zombie set's locomotion moves it)
        NavMesh::Vec zombie_asked{}, zombie_goal{}; // the last destination requested, and its mesh point (the Goto's replan tests)
        Locomotion loco;                 // IntentGen + the motion graph's locomotion states
        const AnimSet* anim = nullptr;   // its animation set (the archetype's, or zombie's under OverrideAnimData)
        float pause = 0.f;               // > 0: standing this long (HOST wander pause; the no-navmesh wander's stand)
        std::array<float, 2> heading{0.f, 1.f}; // the path follower's steering direction (x / z)
        bool follower_turning = false;   // the follower is turning in place toward the path
        // ==== cheat codes ==== zombie mode's angry chase and takedown (zombie_chase)
        enum class Chase : std::uint8_t { none, intercept, attempt, out, taunt };
        Chase chase = Chase::none;
        // ==== peds ==== (playtest 2026-11-20: "peds should get angry when hit") the hit pedestrian's mood entry about the skater
        // (cMsgMoodEvent `collision`, merged per perpetrator: occurrences) and the reaction it wants once it is up again
        // (FindCurrentMoodResults: skatercollisionwarn at 2, skatercollisionchase at 3). `angry`: its chase is an angry chase
        // (taunts after a takedown), not zombie mode's.
        int anger_hits = 0;
        float anger_life = 0.f;          // the entry's life left (HOST: 30 s, GetMoodEventExpireTime not recovered)
        enum class Want : std::uint8_t { none, warn, chase, flee, taze };
        Want anger_due = Want::none;
        // ==== peds ==== the women's reactions (bugfix-nov20b-fleetaze.md): Flee (pedestrian_wanttoflee.xml) and the taze
        // (pedestrian_wanttotaze.xml: DrawTazer -> TazeEntity -> EndTaze)
        bool fleeing = false;
        float flee_repick = 0.f;         // FleeTargetIterator's update interval (0.1667 s)
        enum class Taze : std::uint8_t { none, pending, draw, fire, out };
        Taze taze = Taze::none;
        bool taze_drawn = false;         // HasDrawnTazer: the TazerCyc loop is playing
        bool taze_fired = false;         // TazeWantTarget's ForceWipeOut this cycle
        bool taze_hit_player = false;    // that ForceWipeOut bailed the player (player_tazed)
        float taze_timer = 0.f, taze_wait = 0.f, taze_cycle = 0.f; // DrawTazer's 10 s and TazerWaitTime 1.5 s, TazerCycTime 2.0 s
        int prop = -1;                   // the hand prop slot it holds (the tazer), -1 none
        // ==== peds ==== the pedestrian audio state (Sk8::LivingWorld::ePedestrianAudioState, ped +0x9A4, written by SendSpeechEvent and
        // the code paths: vt+0xCC 82E22798) and the value SFXObj_PedestrianSpeech last answered (it speaks on a CHANGE: 824D9908)
        std::uint8_t audio_state = 0, audio_heard = 0;
        float prop_in = -1.f;            // SetHandPropToSpawn: seconds until the prop appears (0.133 s into TazerInto)
        float warn_left = 0.f;           // ChannelWarnWantTarget's 3.5 s timer
        float chase_hold = 0.f;          // HoldBeforeChaseStart 1.25 s (standing, facing the skater)
        float chase_time = 0.f;          // seconds of the chase (HOST exhaustion)
        bool angry = false;
        // ==== peds ==== Sk8::FE::ChaseArrowMan's arrow over a pedestrian angry at the player (eFEChaserState: SendChaseStateMessage
        // 826A77A8): 1 warn (yellow, 6 s), 2 chase (red, until the next state), 3 tired, 4 give up (3 s); 0 none
        std::uint8_t arrow = 0;
        float arrow_age = 0.f;
        float chase_suppress = 0.f;      // SuppressMoodAboutChasee: seconds it ignores the skater's zombiemode event
        float attempt_left = 0.f;        // AttemptTakeDownTimeout
        bool attempt_contact = false;    // a contact with the skater since the attempt began (the collision state's +8 flag)
        bool attempt_hit = false, attempt_mirror = false;
        const Takedown* attempt = nullptr;
        std::string attempt_name;        // the attack state's animation key (its Success / Fail clip ends the attempt)
        bool zombie_born = false;        // constructed while zombie mode was on: the zombie chase row (Pedestrian ctor 82E33198)
        float stuck_time = 0.f;          // HOST safety net: seconds walking without getting 0.5 m from stuck_from
        std::array<float, 2> stuck_from{};
        mutable SnapTrack snap;          // diagnostics snaps=1
        bool scripted = false;           // ==== career story ==== a world script's (add_scripted_pedestrian)
        bool by_player = false;          // the player touched it since it last got up (82E38FB8 flag 0x40, ResetCollisionFlags 82E38C18)
    };
    PedSlot& add_pedestrian(const std::string& recipe, const std::filesystem::path& model) {
        auto& p = peds_.emplace_back(PedSlot{recipe, model});
        if (census_) p.look.model = census_->look(recipe);
        // The recipe's LOD 2 (livingworld recipes `<lod idx=0|2>`, tools/livingworld/convert_peds.py <recipe>.lod2.s3skater).
        if (auto lod2 = model.parent_path() / (recipe + ".lod2.s3skater"); skate3::io::exists(lod2)) p.lod2_model = std::move(lod2);
        return p;
    }
    struct CarSlot {
        std::string recipe;
        std::filesystem::path model;
        Vehicle vehicle;
        Look look;
        std::string gone;
        mutable float shown = 0.f;
        bool active = false;
        std::size_t road = 0;
        float distance = 0.f, speed = 0.f, accel = 0.f, default_accel = 3.f;
        bool braking_for_skater = false;
        bool parked = false; // diagnostics car_ahead: placed off the road network, not driven
        float shift = 0.f;   // metres left of its lane centre, merging out after a road join (update_vehicle)
    };
    enum class Move { ride, push_into, push, push_out, pop, air, trick_into, trick_cycle, trick_out, grind, slide, revert };
    struct AiSlot {
        std::filesystem::path model, board;
        Pedestrian actor;
        const AiPath* line = nullptr;
        float seconds = 0.f;
        bool active = false, airborne = false;
        std::size_t node = 0;
        std::optional<std::array<float, 4>> air_board_q; // leader: the line's recorded board orientation while airborne
        mutable std::optional<Mat4> board_rest;
        mutable bool board_half = false; // the drawn deck turned half round (leader_board: the nearer turn, chosen on the ground)
        // The leader's root (the tick's placement): the animation deck's yaw against the body and its offset from the root,
        // of the last ground tick, and the board's place when the body was anchored on it.
        float root_heading = 0.f;
        std::array<float, 3> root_anchor{};
        bool root_anchor_valid = false;
        std::optional<std::array<float, 3>> board_pos;
        std::string gesture;       // leader graph trick: the gesture name while a graph-driven pop is pending / running
        float trick_height = 0.5f;
        bool trick_pulse = false, trick_active = false, trick_seen_air = false;
        bool foot_flip = false;    // leader graph push foot: flipped once when the graph answers with a mongo (front-foot) push, i.e. a goofy leader
        float foot_flip_cooldown = 0.f;
        npc_graph::RunningTrick running; // the recorded trick it is in, with the buttons it holds for it
        bool grabs = true;         // its ai_skater_profiles record knows grabs, finger flips and bonelesses
        std::vector<std::pair<std::string, float>> slide_intents; // leader graph slide / revert: held Action-graph intents until the line's end event
        std::vector<std::pair<std::string, float>> pulse_intents; // one-tick intents (slide start)
        std::string grind_name;    // leader graph grind: upper-cased scorable name while the line's grind event runs
        float since_air = 1.f;     // ==== career story ==== seconds since the line was last airborne (the manual's early Manual)
        std::optional<Mat4> physical_deck; // ==== career story ==== the physical leader's simulated deck (drawn instead of the recorded one)
        bool ragdoll = false;              // ==== career story ==== the physical leader is ragdolling (his pose from his physical parts)
        float manual = 0.f;        // ==== career story ==== graph manual (class 8, state 8): the held Manual intent (> 0 nose manual, < 0 tail manual), 0 = none
        float held_timer = -1.f;   // > 0: the held intents expire after this many seconds (revert)
        bool slide_pending = false; // slide / revert intents wait for the first grounded update (the recorded event node can lie in the landing's air tail)
        float slide_hold = 0.f;     // seconds to hold once grounded
        bool slide_pulse = false;
        bool slide_left_start = true; // which Start pulse the pending powerslide writes (FS slide un-mirrored = Left)
        std::string sig;           // telemetry: the leader graph's intents this update (P push, B brake, A anticipation, T trick pulse, ^ air, H hold)
        float graph_accum = 0.f;   // leader graph: seconds not yet ticked (the graph runs at the 60 Hz simulation tick)
        bool graph_pushing = false, graph_push_right = true;
        float turn = 0.f; // the graph's Turn intent
        std::array<float, 2> raw_forward{0.f, 1.f};  // the recorded deck's +Z (x / z) of the last update
        // The route's links are separate recordings: at 11 of the 46 link seams of the six FTL routes the recorded deck turns 180 degrees in one node while
        // the effective deck (82453A58: deck with X / Z negated on flag bit 0) runs on (npc_line_replay, research/follow_mission_animation/33). A physical
        // deck cannot do that, and retail's leader is physical (it steers to Node::GetMatrix, the effective frame): set while this link's recorded deck,
        // and with it its flag bit 0, is read turned 180 degrees so the deck stays continuous.
        bool deck_turn = false;
        std::array<float, 2> skel_forward{0.f, 1.f}; // the placed skeleton root's +Z (x / z) of the last update
        bool root_backward = false;  // an ambient graph skater: the graph's bit 31 at its last placement (its own deck = the root turned back while set)
        std::array<std::array<float, 3>, 6> body_last{}; // ... and its hips, head, hands and feet about the root, in world axes
        bool body_valid = false;
        bool skel_valid = false;
        bool slide_trick_pulse = false; // a revert also writes Trick on its first tick (StartRevertTrick 8246A1E8)
        bool geo_fakie = false;     // the PHYSICAL board points against the travel (computed from the applied world orientation; hysteresis)
        bool switch_stance = false; // the line's current ground node is flagged switch / fakie (0x01)
        bool push_alt = false;      // the next push stroke is CYC2 (retail alternates CYC1 / CYC2)
        bool regular_stance = true;                 // leader: board pose relative to the body root while riding
        Move move = Move::ride;
        bool push_stroke = false;    // Move::push: the stroke (CYC1) is playing, else the swing forward (CYC2)
        std::array<float, 3> velocity{}; // over the last update (its collision capsules' velocity)
        std::string trick, trick_cycle, trick_out, push_set; // current line action's source clips; push set for line locomotion
        bool reserved = false;       // a called skater (Call Skater), not an ambient one
        bool at_end = false;         // at its line's last node with no line to join yet
        std::vector<std::string> joint_names; // skin joint names of this slot's model
        std::array<int, helpers::SlotCount> helper_joint{}; // of them the twist / helper joints, -1 none
        struct Fingers { std::array<std::vector<int>, 2> joint; std::array<int, 2> hand_bone{-1, -1}; bool built = false; };
        mutable Fingers fingers; // (its graph names the hands' bones: found at the first pose)
        bool was_leader = false;     // created as the follow-the-leader host (restored by start_leader after an ambient release)
        bool leader = false;         // the follow-the-leader host (start_leader), never an ambient spawn
        bool spare_leader = false;   // ==== career story ==== another follow challenge's leader, loaded but not the selected one (select_leader): never placed or spawned
        // ==== career story ==== a challenge AI rider (a race / contest opponent, AI slot 1..): an ambient slot that rides the
        // challenge's AI paths (`track`) on the leader code path (`leader` set: recorded tricks, never unspawned), without the
        // follow rubber band and the leader-only rigs. 0 = not a rider (the follow leader is `leader` with rider 0).
        int rider = 0;
        challenge_rider::Rider track;
        std::optional<float> race_gap;
        std::optional<FallingBody> falling; // off its board (let_fall); `actor` keeps the pose it rode in
        float fall_time = 0.f;
        bool started = false;       // AI.StartPath
        bool pinned = false;        // AI.PinAI after entering the authored FTL end volume
        bool lent = false;          // in the cast of the cutscene on screen (lend_rider)
        // Actor opacity +0x74C: 0 from the Actor constructor 82590DC0, +dT a frame to 1 (UpdateSkaterOpacity 82594488).
        float fade = 1.f;
        std::string gone;
        mutable float shown = 0.f;
        // The pose it left the previous line with, eased into the new line over Policy::ai_join_blend (HOST).
        std::array<float, 4> join_q{0.f, 0.f, 0.f, 1.f};
        std::array<float, 4> join_board{0.f, 0.f, 0.f, 1.f}; // (a challenge rider's deck)
        std::array<float, 4> root_q{0.f, 0.f, 0.f, 1.f};     // how it was rooted in the last update, before the animation's own turn
        std::array<float, 3> join_p{};
        float join_time = -1.f;      // < 0: not blending
        float join_seconds = 0.f;    // ==== career story ==== this join's own length (0: policy ai_join_blend): a rider far from his path's head rides over to it
        bool join_smooth = false;    // ==== career story ==== the join eases in and out (smoothstep): the leader's start from his slot, at rest at both ends
        std::vector<std::size_t> truck_slots; // the board actor's joints under Truck_Front / Truck_Back (mcfly draws them at zero scale)
        mutable SnapTrack snap;      // diagnostics snaps=1
        std::array<float, 3> tele_prev{}; // telemetry only: the previous update's position
        bool tele_has = false;
        std::unique_ptr<npc_graph::GraphDriver> graph; // this skater's stock-graph pose (ensure_graph)
        float air_time = 0.f, ground_time = 0.f, push_time = 0.f, grind_time = 0.f; // capture diagnostics (freeze=ai_*): seconds in the state
        bool freeze_seen = false;
        bool graph_failed = false;
    };
    struct HelperRig {
        std::vector<anim::Sqt> bind;
        std::array<std::size_t, helpers::SlotCount> slots{};
        std::array<int, helpers::SlotCount> driver_bone{}, parent_bone{};
        helpers::TwistRatios ratios{};
    };
    // Leader face (doc 28): SkaterFacePres.abin holds a per-character face rig pose (GIOVANNI_REDA, ...) for the 49-bone face hierarchy (FACE root,
    // OFFSET_* rest offsets, jaw, eyes, brows, lids, lips...). The skin's 31 facial joints have no OnBoard bones; instead of gluing them to the Head
    // palette, the character's face pose is composed under the body's Head bone (neutral expression: the FACE blend-pose stream keys are not
    // evaluated). Self-validating: the predicted bind positions of the matched joints must agree with the skin's inverse binds within 2 cm,
    // otherwise the old rigid attachment stays (`leader_face=off` disables it).
    struct LeaderFaceRig { bool built = false, ok = false; int head_bone = -1; std::vector<int> joint; std::vector<Mat4> global; };
    mutable LeaderFaceRig leader_face_;
    void build_leader_face(const AiSlot& a) const {
        auto& f = leader_face_;
        f.built = true;
        try {
            std::filesystem::path root = graph_assets_;
            const auto rel = std::filesystem::path("private/stock/data/anim/SkaterFacePres.abin");
            if (!skate3::io::exists(root / rel) && skate3::io::exists(rel)) root = ".";
            const auto path = root / rel;
            auto bank = std::make_shared<anim::abin::Bank>(anim::abin::Bank::load(path));
            anim::AnimationBanks banks{{bank}, {path.filename().string()}};
            const auto frames = anim::AnimationFrames::from_banks(banks);
            std::string who = a.model.stem().string();
            for (auto& ch : who) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            const anim::ReferencePose* pose = nullptr;
            for (const std::string name : {who, std::string("GIOVANNI_REDA")}) try { pose = &frames.named_pose(name); break; } catch (const std::exception&) {}
            if (!pose) { std::cout << "MISSION_LEADER face pose unavailable for " << who << '\n'; return; }
            std::vector<anim::Matrix> m(pose->samples.size());
            for (std::size_t b = 0; b < m.size(); ++b) m[b] = anim::sqt_to_matrix(anim::sqt_from_words(pose->samples[b]));
            anim::compose_hierarchy_in_place(frames.parents, -1, m);
            f.head_bone = bone_index(*skater_bank_, "Head");
            if (f.head_bone < 0) return;
            const auto rest = skater_bank_->globals(skater_bank_->rest_locals());
            const Mat4 head_rest = rest[static_cast<std::size_t>(f.head_bone)];
            f.joint.assign(m.size(), -1); f.global.resize(m.size());
            float worst = 0.f; std::size_t matched = 0;
            for (std::size_t b = 0; b < m.size() && b < frames.bone_names.size(); ++b) {
                f.global[b] = to_mat4(m[b]);
                for (std::size_t j = 0; j < a.joint_names.size(); ++j)
                    if (lower(a.joint_names[j]) == lower(frames.bone_names[b])) { f.joint[b] = static_cast<int>(j); break; }
                if (f.joint[b] < 0 || a.actor.binding.inverse_bind.size() != a.joint_names.size()) continue;
                const Mat4 predicted = render::multiply(a.actor.binding.alignment, render::multiply(head_rest, f.global[b]));
                const Mat4 actual = inverse_affine(a.actor.binding.inverse_bind[static_cast<std::size_t>(f.joint[b])]);
                for (unsigned k = 12; k < 15; ++k) worst = std::max(worst, std::abs(predicted[k] - actual[k]));
                ++matched;
            }
            f.ok = matched > 0 && worst < 0.02f;
            std::cout << "MISSION_LEADER face pose " << who << ": " << matched << " joints, worst bind-position error " << worst << " m -> "
                      << (f.ok ? "applied under Head" : "REJECTED (rigid on Head kept)") << '\n';
        } catch (const std::exception& e) { std::cout << "MISSION_LEADER face pose failed: " << e.what() << '\n'; }
    }
    void apply_leader_face(const AiSlot& a, std::vector<Mat4>& body, const std::vector<Mat4>& globals) const {
        if (!diag_.leader_face) return;
        if (!leader_face_.built) build_leader_face(a);
        if (!leader_face_.ok) return;
        const Mat4 base = render::multiply(a.actor.world, a.actor.binding.alignment);
        const Mat4& head = globals[static_cast<std::size_t>(leader_face_.head_bone)];
        for (std::size_t b = 0; b < leader_face_.joint.size(); ++b) {
            const int j = leader_face_.joint[b];
            if (j >= 0) body[static_cast<std::size_t>(j)] = render::multiply(base, render::multiply(head, render::multiply(leader_face_.global[b], a.actor.binding.inverse_bind[static_cast<std::size_t>(j)])));
        }
    }
    // Fingers: the hand banks' bone chains (LEFTHANDTHUMB1 ...) are composed under the body's LeftHand / RightHand bone (the player's
    // `==== hands ====` path in main.cpp) and written to the skin's finger joints, which otherwise ride rigidly on the hand (straight, stiff fingers).
    void apply_fingers(const AiSlot& a, std::vector<Mat4>& body, const std::vector<Mat4>& globals) const {
        if (!diag_.leader_hands || !graph_ready(a) || !a.graph->has_hands()) return;
        auto& fingers = a.fingers;
        if (!fingers.built) {
            fingers.built = true;
            fingers.hand_bone = {bone_index(*skater_bank_, "LeftHand"), bone_index(*skater_bank_, "RightHand")};
            for (int side = 0; side < 2; ++side) {
                const auto& names = a.graph->hand(side).bone_names;
                fingers.joint[side].assign(names.size(), -1);
                for (std::size_t b = 0; b < names.size(); ++b)
                    for (std::size_t j = 0; j < a.joint_names.size(); ++j)
                        if (lower(a.joint_names[j]) == lower(names[b])) { fingers.joint[side][b] = static_cast<int>(j); break; }
            }
            std::size_t mapped = 0;
            for (const auto& v : fingers.joint) for (const int j : v) mapped += j >= 0 ? 1u : 0u;
            std::cout << "LIVING_WORLD AI skater " << a.model.stem().string() << ": fingers, " << mapped << " skin joints driven by the hand banks (leader_hands=off disables)\n";
        }
        const Mat4 base = render::multiply(a.actor.world, a.actor.binding.alignment);
        for (int side = 0; side < 2; ++side) {
            const auto& hand = a.graph->hand(side);
            const int hb = fingers.hand_bone[side];
            if (hb < 0 || static_cast<std::size_t>(hb) >= globals.size() || hand.locals.size() != hand.bone_names.size()) continue;
            std::vector<Mat4> g(hand.locals.size());
            for (std::size_t b = 0; b < hand.locals.size(); ++b) {
                const auto p = hand.parents[b];
                g[b] = render::multiply(p < 0 ? globals[static_cast<std::size_t>(hb)] : g[static_cast<std::size_t>(p)], to_mat4(hand.locals[b]));
                const int j = fingers.joint[side][b];
                if (j >= 0) body[static_cast<std::size_t>(j)] = render::multiply(base, render::multiply(g[b], a.actor.binding.inverse_bind[static_cast<std::size_t>(j)]));
            }
        }
    }
    void apply_helpers(const AiSlot& a, std::vector<Mat4>& body, const std::vector<anim::Sqt>& locals, const std::vector<Mat4>& globals) const {
        if (!helper_rig_) return;
        auto pose = helper_rig_->bind;
        using S = helpers::Slot;
        for (const auto d : {S::LeftArm, S::LeftShoulder, S::LeftForeArm, S::LeftUpLeg,
                             S::RightArm, S::RightShoulder, S::RightForeArm, S::RightUpLeg}) {
            const int b = helper_rig_->driver_bone[d];
            if (b < 0 || static_cast<std::size_t>(b) >= locals.size()) return;
            pose[helper_rig_->slots[d]].rotation = locals[static_cast<std::size_t>(b)].rotation;
        }
        helpers::update(helper_rig_->bind, pose, helper_rig_->slots, helper_rig_->ratios);
        const Mat4 base = render::multiply(a.actor.world, a.actor.binding.alignment);
        for (const auto d : {S::LeftArmTwist, S::LeftShoulderHlp, S::LeftForeArmTwist, S::LeftForeArmTwist1, S::LeftUpLegTwist, S::LeftUpLegHlp,
                             S::RightArmTwist, S::RightShoulderHlp, S::RightForeArmTwist, S::RightForeArmTwist1, S::RightUpLegTwist, S::RightUpLegHlp}) {
            const int j = a.helper_joint[d], parent = helper_rig_->parent_bone[d];
            if (j < 0 || parent < 0 || static_cast<std::size_t>(j) >= body.size() || static_cast<std::size_t>(parent) >= globals.size()) continue;
            const Mat4 helper_global = render::multiply(globals[static_cast<std::size_t>(parent)],
                                                        to_mat4(anim::sqt_to_matrix(pose[helper_rig_->slots[d]])));
            body[static_cast<std::size_t>(j)] = render::multiply(base,
                render::multiply(helper_global, a.actor.binding.inverse_bind[static_cast<std::size_t>(j)]));
        }
    }
    template <class T> static std::size_t count_active(const std::vector<T>& v) {
        std::size_t n = 0;
        for (const auto& s : v) n += s.active ? 1 : 0;
        return n;
    }
    float uniform(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng_); }
    float distance_xz(const Mat4& w) const { return distance_xz(w, centre_); }
    static float distance_xz(const Mat4& w, const std::array<float, 3>& c) { const float dx = w[12] - c[0], dz = w[14] - c[2]; return std::sqrt(dx * dx + dz * dz); }
    static float distance3_squared(const Mat4& w, const std::array<float, 3>& c) {
        const float dx = w[12] - c[0], dy = w[13] - c[1], dz = w[14] - c[2];
        return dx * dx + dy * dy + dz * dz;
    }
    // Weighted category, then a uniform member (the census pick); "" when no category has a free slot of that layer.
    template <class Slots>
    typename Slots::value_type* pick(const CensusKey& key, Slots& slots) {
        float total = 0.f;
        for (const auto& c : key.categories) total += c.probability;
        if (total <= 0.f) return nullptr;
        float roll = uniform(0.f, total);
        const CensusKey::Category* category = &key.categories.back();
        for (const auto& c : key.categories) { if (roll < c.probability) { category = &c; break; } roll -= c.probability; }
        const auto& recipe = category->recipes[std::uniform_int_distribution<std::size_t>(0, category->recipes.size() - 1)(rng_)];
        for (auto& s : slots) {
            if constexpr (requires { s.scripted; }) if (s.scripted) continue;
            if (!s.active && s.recipe == recipe) return &s;
        }
        return nullptr; // that entity is already out (one slot per recipe): no spawn this try
    }

    bool try_pedestrian(float min_r, float max_r, float scale, const GroundProbe& ground) {
        if (!census_ || !ped_bank_ || scale == 0.f) return false;
        const float angle = uniform(0.f, 6.2831853f), radius = uniform(min_r, max_r);
        const float x = centre_[0] + std::cos(angle) * radius, z = centre_[2] + std::sin(angle) * radius;
        const auto* key = census_->at(false, x, z);
        if (!key) return false;
        if (zombie_ ? active_pedestrians() >= cheats::ZombieFollow::kPedestrianCeiling // 826B8038 / 826B8B88 in zombie mode
                    : active_pedestrians() >= static_cast<std::size_t>(static_cast<float>(key->count) * scale)) return false;
        for (const auto& other : peds_) // the 8 m neighbour query
            if (other.active) { const float dx = other.actor.world[12] - x, dz = other.actor.world[14] - z; if (dx * dx + dz * dz < policy_.neighbour * policy_.neighbour) return false; }
        auto y = ground(x, centre_[1] + 30.f, z, 80.f);
        if (!y) return false;
        float px = x, pz = z;
        if (nav_) { // the spawn placement probe (sub_82C46460 -> sub_82C46348, 0.5 x 1.3 m): the point must snap to the navmesh
            const auto on = nav_->locate(x, *y, z, policy_.nav_snap, 2.f);
            if (!on) return false;
            px = on->position[0];
            pz = on->position[2];
            // the first ground line test, around the mesh point (the pedestrian has no height of its own yet)
            y = diag_.ground_old ? ground(px, on->position[1] + 0.5f, pz, 1.5f).value_or(on->position[1])
                                 : ground(px, on->position[1] + policy_.ground_ray_up, pz, policy_.ground_ray_up + policy_.ground_ray_down).value_or(on->position[1]);
        }
        auto* slot = pick(*key, peds_);
        if (!slot) return false;
        slot->actor.world = yaw_matrix(uniform(0.f, 6.2831853f), px, *y, pz);
        spawn_reset(*slot, true);
        dress(slot->look, true);
        slot->active = true;
        return true;
    }
    // A pedestrian slot starting afresh where it was placed: no path, no reaction, its base cycle (walking or standing).
    void spawn_reset(PedSlot& p, bool walking) {
        p.path.clear();
        p.corner = 0;
        p.last_failed = p.last_timeout = false;
        p.failures = 0;
        p.pause = 0.f;
        p.resume = false;
        p.give_way_cooldown = 0.f;
        p.follower_turning = false;
        p.heading = facing(p.actor.world);
        p.velocity = {};
        p.remove_in = -1.f;
        p.stuck_time = 0.f;
        p.stuck_from = {p.actor.world[12], p.actor.world[14]};
        p.zombie_replan = uniform(0.f, 0.25f);
        p.chase = PedSlot::Chase::none;
        p.chase_suppress = 0.f;
        p.attempt = nullptr;
        p.anger_hits = 0; p.anger_life = 0.f; p.anger_due = PedSlot::Want::none;
        p.warn_left = p.chase_hold = p.chase_time = 0.f; p.angry = false; p.arrow = 0; p.arrow_age = 0.f;
        p.fleeing = false; p.flee_repick = 0.f; p.taze = PedSlot::Taze::none; p.taze_drawn = p.taze_fired = false;
        release_prop(p);
        p.audio_state = p.audio_heard = 0; // a new pedestrian: its SFX object starts over
        p.zombie_born = zombie_;
        p.by_player = false;
        p.actor.fading.clip = nullptr;
        p.actor.from.clear();
        p.actor.blend = 1.f;
        p.actor.channel = {};
        p.anim = &anim_for(p.archetype);
        p.timer = uniform(policy_.walk_min, policy_.walk_max);
        p.loco.start(p.actor, *ped_bank_, *p.anim, rng_, walking);
        p.mode = walking ? Mode::walk : Mode::idle;
        if (zombie_) enter_zombie(p, skater_); // Wander -> ZombieFollow on IsZombieMode
    }
    const AnimSet& anim_for(const std::string& archetype) const {
        if (const auto it = anim_sets_.find(archetype); it != anim_sets_.end()) return it->second;
        return anim_sets_.at("NPC");
    }
    // NoRoadWanderTargetIterator::IncrementTarget 82E30F58: the next target from the pedestrian's position along its
    // facing (after a timeout: away from the last target), then the NavRig path to it (A*). Path failures (codes 1-3,
    // Pedestrian::OnPathingFailure 82E38B68) skip the 40 m search next time; HOST: two in a row turn it round (TU3's
    // wanderers never get code 4: CheckForTargetTimeout is commented out of pedestrian_wander.xml).
    void retarget(PedSlot& p) {
        const auto& w = p.actor.world;
        const auto here = nav_->locate(w[12], w[13], w[14], policy_.nav_snap, 1.5f);
        p.path.clear();
        p.corner = 0;
        if (!here) { p.last_failed = true; ++nav_failures_; return; }
        float fx = w[8], fz = w[10];
        if (p.last_timeout) { fx = w[12] - p.target[0]; fz = w[14] - p.target[2]; }
        const float fl = std::hypot(fx, fz);
        if (fl < 1e-4f) { fx = 0.f; fz = 1.f; } else { fx /= fl; fz /= fl; }
        // sub_82E311A8: straight ahead first, then alternately -k and +k steps of (fan / 2) / (steps / 2) (odd steps the
        // negative angle about +Y, the side the Oncoming bias of 82E2DFB8 turns to).
        const auto pick_target = [&](float distance, float fan, unsigned steps) -> std::optional<NavMesh::Point> {
            const float step = fan * 0.5f * 0.017453293f / static_cast<float>(steps >> 1);
            for (unsigned k = 0; k <= steps; ++k) {
                const float a = static_cast<float>((k + 1) >> 1) * step * (k & 1 ? -1.f : 1.f);
                const float dx = fx * std::cos(a) + fz * std::sin(a), dz = -fx * std::sin(a) + fz * std::cos(a);
                const auto at = nav_->locate(here->position[0] + dx * distance, here->position[1], here->position[2] + dz * distance, policy_.nav_snap, 6.f);
                if (at && nav_->polygons[at->polygon].cost <= policy_.nav_class_max && nav_->raycast(*here, *at)) return at;
            }
            return std::nullopt;
        };
        std::optional<NavMesh::Point> goal;
        if (!p.last_failed) goal = pick_target(policy_.nav_far, policy_.nav_far_fan, policy_.nav_far_steps);
        if (!goal) goal = pick_target(policy_.nav_near, policy_.nav_near_fan, policy_.nav_near_steps);
        if (!goal) goal = nav_->locate(here->position[0] + fx * policy_.nav_step, here->position[1], here->position[2] + fz * policy_.nav_step, policy_.nav_snap, 2.f);
        p.last_failed = p.last_timeout = false;
        if (goal) {
            p.target = goal->position;
            p.path = nav_->path(*here, *goal);
        }
        if (p.path.empty()) {
            p.last_failed = true;
            ++nav_failures_;
            if (++p.failures >= 2) { p.last_timeout = true; p.failures = 0; if (goal) p.target = goal->position; }
            return;
        }
        p.failures = 0;
        ++nav_paths_;
    }
    // GeneralNavModifier, the pedestrian nav modifier (Pedestrian::EvaluateNavModifiers 82E37518 -> RecommendTarget
    // 82E2D3F8 -> ResolveSituation 82E2D4E0 -> ResolveRulesOfTheRoad 82E2D7B8; asm read 2026-11-12). Every update the
    // pedestrians within 5.04 m (at most 9; the first one with a recommendation wins) are tested, all in x / z:
    //   the other must move faster than 0.5 m/s and lie ahead of my velocity; both paths are predicted 6 s ahead (mPredictTime).
    //   The predicted paths cross, both reaching the crossing within 1.5 m of each other's distance:
    //     the other is coming toward me: nearly head-on (the signed angle from my velocity to its reversed velocity under
    //       3 degrees) -> Oncoming; that angle negative -> Stop (I give way); else nothing (the other gives way);
    //     else -> Stop when I close in on the other faster than it moves away along the line between us.
    //   The paths do not cross: Oncoming when in a second the other is abreast of me (within 1 m along my facing).
    // Stop (2) recommends speed 0 for as long as the test holds (no timer: the modifiers are reset every update).
    // Oncoming (3), HandleBurdened_Oncoming 82E2DFB8: the target becomes position + 3 x the velocity turned -10 degrees
    // about +Y (0x822F9160 = -0.1745 rad; the walker bears right), the path is kept.
    // INFERRED: the order of the pedestrians tested (nearest first here); that the target only biases the facing direction
    // (IntentGen::GetTargetDirection 82E2AAA0 takes a modifier's direction when one recommends).
    enum class Situation { none, stop, oncoming };
    Situation give_way(const PedSlot& p, std::array<float, 2>& bias) const {
        const auto& w = p.actor.world;
        const float mx = p.velocity[0], mz = p.velocity[2];
        std::vector<std::pair<float, const PedSlot*>> around;
        for (const auto& q : peds_) {
            if (&q == &p || !q.active) continue;
            const float dx = q.actor.world[12] - w[12], dz = q.actor.world[14] - w[14], d2 = dx * dx + dz * dz;
            if (d2 <= policy_.give_way_range * policy_.give_way_range) around.push_back({d2, &q});
        }
        std::sort(around.begin(), around.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        if (around.size() > 9) around.resize(9);
        const auto f = facing(w);
        for (const auto& entry : around) {
            const auto& q = *entry.second;
            const auto& u = q.actor.world;
            if (std::abs(u[13] - w[13]) >= 3.f) continue; // ResolveSituation: |dy| < 3
            const float ox = q.velocity[0], oz = q.velocity[2], dx = u[12] - w[12], dz = u[14] - w[14];
            if (ox * ox + oz * oz <= policy_.give_way_min_speed * policy_.give_way_min_speed) continue;
            const float ahead = mx * dx + mz * dz;
            if (ahead <= 0.f) continue;
            // the predicted segments: mine from w, the other's from u
            const float rx = mx * policy_.give_way_predict, rz = mz * policy_.give_way_predict, sx = ox * policy_.give_way_predict, sz = oz * policy_.give_way_predict;
            const float den = cross(rx, rz, sx, sz);
            bool crossing = false;
            float t = 0.f, s = 0.f;
            if (std::abs(den) > 1e-6f) {
                t = cross(dx, dz, sx, sz) / den;
                s = cross(dx, dz, rx, rz) / den;
                crossing = t >= 0.f && t <= 1.f && s >= 0.f && s <= 1.f;
            }
            const auto turned = [&] { // my velocity turned -10 degrees about +Y (toward -X of my heading: to the right)
                const float a = -policy_.oncoming_turn_deg * 0.017453293f, bx = mx * std::cos(a) + mz * std::sin(a), bz = -mx * std::sin(a) + mz * std::cos(a);
                const float bl = std::hypot(bx, bz);
                bias = bl > 1e-4f ? std::array<float, 2>{bx / bl, bz / bl} : f;
            };
            if (!crossing) {
                if (std::abs(f[0] * (dx + ox) + f[1] * (dz + oz)) < policy_.oncoming_miss) { turned(); return Situation::oncoming; }
                continue;
            }
            const float mine = std::hypot(rx, rz) * t, other = std::hypot(sx, sz) * s; // each one's distance to the crossing
            if (std::abs(other - mine) >= 1.5f) continue;
            if (ox * -dx + oz * -dz > 0.f) { // the other is coming toward me
                const float theta = std::atan2(cross(mx, mz, -ox, -oz), mx * -ox + mz * -oz);
                if (std::abs(theta) < policy_.oncoming_deg * 0.017453293f) { turned(); return Situation::oncoming; }
                if (theta < 0.f) return Situation::stop;
                continue;
            }
            if (ahead > ox * dx + oz * dz) return Situation::stop;
        }
        return Situation::none;
    }
    // HOST (TU3 leaves these to the pedestrians' collision capsules and to its NavRig, neither ported): a walker goes round
    // someone standing in its way (2.5 m ahead, within 0.7 m of its line), and round a skater stopped there (TU3's
    // SkaterAvoidance only acts on a skater moving at 1 m/s or more, and the capsules would shove a skater walked into).
    void round_obstacles(PedSlot& p, float dt, const std::array<float, 3>& player, const std::array<float, 3>& velocity) {
        p.give_way_cooldown = std::max(0.f, p.give_way_cooldown - dt);
        if (p.give_way_cooldown > 0.f || p.path.empty()) return;
        const auto& w = p.actor.world;
        const float hx = w[8], hz = w[10];
        const auto blocks = [&](float x, float y, float z) {
            const float dx = x - w[12], dz = z - w[14], ahead = dx * hx + dz * hz;
            return ahead > 0.f && ahead < 2.5f && std::abs(cross(hx, hz, dx, dz)) < 0.7f && std::abs(y - w[13]) < 2.f;
        };
        if (velocity[0] * velocity[0] + velocity[2] * velocity[2] < policy_.avoid_min_speed * policy_.avoid_min_speed && blocks(player[0], player[1], player[2])) { turn_aside(p); return; }
        for (const auto& q : peds_) {
            if (&q == &p || !q.active || q.mode == Mode::walk) continue;
            if (blocks(q.actor.world[12], q.actor.world[13], q.actor.world[14])) { turn_aside(p); return; }
        }
    }
    // A detour point 3 m along the heading turned 51 degrees (right first, left if that is off the mesh or not reachable),
    // walked before the rest of the path (HOST: round_obstacles).
    void turn_aside(PedSlot& p) {
        const auto& w = p.actor.world;
        const auto here = nav_->locate(w[12], w[13], w[14], policy_.nav_snap, 1.5f);
        p.give_way_cooldown = policy_.give_way_cooldown;
        if (!here) return;
        const float a = 51.f * 0.017453293f;
        for (const float side : {-1.f, 1.f}) {
            const float dx = w[8] * std::cos(side * a) + w[10] * std::sin(side * a), dz = -w[8] * std::sin(side * a) + w[10] * std::cos(side * a);
            const auto at = nav_->locate(w[12] + dx * policy_.oncoming_step, w[13], w[14] + dz * policy_.oncoming_step, policy_.nav_snap, 1.5f);
            if (!at || !nav_->raycast(*here, *at)) continue;
            p.path.insert(p.path.begin() + static_cast<std::ptrdiff_t>(std::min(p.corner, p.path.size())), at->position);
            ++turn_asides_;
            return;
        }
    }
    // HOST: touching pedestrians are pushed apart (TU3 resolves it with their collision capsules), each half the overlap, only
    // where the new spot stays connected on the navmesh.
    void separate() {
        for (std::size_t i = 0; i < peds_.size(); ++i)
            for (std::size_t j = i + 1; j < peds_.size(); ++j) {
                auto& a = peds_[i];
                auto& b = peds_[j];
                if (!a.active || !b.active) continue;
                float dx = b.actor.world[12] - a.actor.world[12], dz = b.actor.world[14] - a.actor.world[14];
                const float d = std::hypot(dx, dz);
                if (d >= policy_.separation || std::abs(b.actor.world[13] - a.actor.world[13]) > 1.f) continue;
                if (d < 1e-3f) { dx = 1.f; dz = 0.f; } else { dx /= d; dz /= d; }
                const float push = (policy_.separation - d) * 0.5f;
                for (auto [s, sign] : {std::pair{&a, -1.f}, std::pair{&b, 1.f}}) {
                    auto& m = s->actor.world;
                    const float x = m[12] + sign * dx * push, z = m[14] + sign * dz * push;
                    const auto from = nav_->locate(m[12], m[13], m[14], policy_.nav_snap, 1.5f);
                    const auto to = nav_->locate(x, m[13], z, 0.25f, 1.5f);
                    if (from && to && nav_->connected(*from, *to)) { m[12] = x; m[14] = z; }
                }
                ++separations_;
                ++separations_by_state_[(a.mode == Mode::walk ? 0 : 1) + (b.mode == Mode::walk ? 0 : 1)];
            }
    }
    // ==== cheat codes ==== SetZombieMode 826C1490 (cheats::ZombieFollow for the constants). On: every pedestrian enters ZombieFollow
    // (pedestrian_zombiefollow.xml: OverrideAnimData overrideEntityName="zombie", DropHandProp, ZombieFollow; OnEnter 826A91A8:
    // flag +5936 |= 0x80, targeting mode 0, its target the local skater). Off: each one's behaviour is reset (vt+92 / vt+80) and,
    // counting down from the number of pedestrians, those iterated while more than 15 remain get the 0.5 s removal (TU3 keeps the
    // last 15 of its iteration order; the port keeps the last 15 active slots).
    void set_zombie(bool on, const std::array<float, 3>& skater) {
        zombie_ = on;
        if (!ped_bank_ || anim_sets_.empty()) return;
        std::size_t count = active_pedestrians(), removed = 0, reset = 0;
        for (auto& p : peds_) {
            if (!p.active) continue;
            p.path.clear();
            p.corner = 0;
            p.pause = 0.f;
            p.chase = PedSlot::Chase::none; // (an attack clip in play runs out as a plain packet)
            p.chase_suppress = 0.f;
            p.attempt = nullptr;
            p.zombie_born = false; // alive when the mode changed: its own entity's chase row
            p.angry = false; p.anger_hits = 0; p.anger_due = PedSlot::Want::none; p.warn_left = p.chase_hold = 0.f; // ==== peds ====
            p.fleeing = false; p.taze = PedSlot::Taze::none; p.taze_drawn = p.taze_fired = false; release_prop(p);
            if (on) { enter_zombie(p, skater); continue; }
            leave_zombie(p);
            ++reset;
            if (count > cheats::ZombieFollow::kKeepOnDisable) {
                p.remove_in = cheats::ZombieFollow::kRemoveSeconds;
                p.remove_reason = "zombie mode off: beyond 15 (826C1490)";
                ++removed;
                --count;
            }
        }
        const auto& set = anim_for("ZOMBIE");
        std::cout << "LIVING_WORLD zombie mode " << (on ? "on" : "off") << ": " << active_pedestrians() << " pedestrians"
                  << (on ? " enter ZombieFollow (826A91A8: target = the skater; animation set " + set.name + ")" : "")
                  << (on ? "" : ", behaviour reset " + std::to_string(reset) + ", removed in 0.5 s " + std::to_string(removed))
                  << ", " << active_vehicles() << " vehicles, " << active_ai_skaters() << " AI skaters (frame " << frame_ << ")\n";
        if (on) {
            if (const auto* channel = set.list("ZombieChannel")) {
                const auto& c = ped_bank_->clip(channel->front().name);
                std::size_t weighted = 0;
                for (std::size_t b = 0; b < c.channel_weights.size(); ++b) weighted += (c.animated.empty() || c.animated[b]) && std::bit_cast<float>(c.channel_weights[b]) > 0.f ? 1u : 0u;
                std::cout << "LIVING_WORLD zombie channel " << c.name << ": " << weighted << " of " << c.channel_weights.size() << " bones layered over the locomotion\n";
            } else std::cout << "LIVING_WORLD zombie channel clip not in the animation set " << set.name << ": no arm layer\n";
        }
    }
    void enter_zombie(PedSlot& p, const std::array<float, 3>& skater) {
        p.zombie_want = p.zombie_asked = {skater[0], skater[1], skater[2]};
        p.zombie_goal = {1e9f, 1e9f, 1e9f};
        p.path.clear();
        p.corner = 0;
        p.anim = &anim_for("ZOMBIE");
        p.loco.refresh(p.actor, *ped_bank_, *p.anim, rng_);
        // ZombieFollow::Update: ped vt+240 ("ZombieChannel", 0.2, 0.2, 1.0) = PlayChannelAnim 82E3A418 (zombie_target switches it by distance)
        if (const auto* channel = p.anim->list("ZombieChannel")) p.actor.play_channel(*ped_bank_, channel->front().name, cheats::ZombieFollow::kChannelBlendIn);
    }
    void leave_zombie(PedSlot& p) {
        p.anim = &anim_for(p.archetype);
        p.loco.refresh(p.actor, *ped_bank_, *p.anim, rng_);
        p.actor.stop_channel(cheats::ZombieFollow::kChannelBlendOut);
    }
    // ZombieFollow::Update 826A9250 (Sk8::Behaviours vtable 0x8230A0F0 slot 13), asm read 2026-11-12. Farther than 8 m from the
    // skater the target is the skater; nearer, once the navigation has arrived (Navigation::HasArrived 82E2BC70: within the 2.0 m
    // arrival radius of the stored target), a random point 1..8 m around the skater (GetRandomPos). SetDestination (sub_82E2CFC0
    // -> the NavRig's Goto sub_82E957F8) runs every update: a new path only when the destination moved 0.13 m or more (0.1 x the
    // NavPower world scale 1.3) and its mesh point 0.325 m or more; a destination that does not snap to the mesh is ignored
    // without a failure (the zombie keeps its path to the last reachable point and stands at its end: a skater on a ledge or
    // in a park element off the pedestrian mesh is not walked at in a straight line). SetSpeed sub_82E2D260 floors the
    // request to an even number: 3.0 -> 2.0 within 15 m (the zombie set's walk row), 8.0 beyond (its ChaseRun row).
    // HOST: one path request per zombie every 0.25 s (TU3 queues every request to its NavPower worker thread).
    // Returns the requested speed.
    float zombie_target(PedSlot& p, float dt, const std::array<float, 3>& skater) {
        using Z = cheats::ZombieFollow;
        const auto& w = p.actor.world;
        const float dist = std::hypot(skater[0] - w[12], skater[2] - w[14]);
        // The arm layer (826A9250 asm, lw2-zombie-behaviour.md 2.1-2.3): PlayChannelAnim("ZombieChannel", 0.2, 0.2, 1.0) runs at the top
        // of every update, but beyond 15 m the same update then writes the channel state 5 with 0.2 s (storage +140 / +192), which
        // Pedestrian::AnimUpdate 82E3A5A0 turns into EndAllChannelsPrematurely(0.2) 82D1D858. So the layer plays only within 15 m
        // (the walk tier) and fades out over 0.2 s beyond it: a zombie running at the skater swings its arms with the run cycle.
        // Before 2026-11-12b the layer stayed on at every distance and the running zombies held their arms still.
        if (const auto* channel = p.anim->list("ZombieChannel")) {
            if (dist <= Z::kFarDistance) p.actor.play_channel(*ped_bank_, channel->front().name, Z::kChannelBlendIn);
            else p.actor.stop_channel(Z::kChannelBlendOut);
        }
        if (dist > Z::kNearDistance) p.zombie_want = {skater[0], skater[1], skater[2]};
        else {
            const float ax = p.zombie_want[0] - w[12], ay = p.zombie_want[1] - w[13], az = p.zombie_want[2] - w[14];
            if (ax * ax + ay * ay + az * az <= policy_.nav_arrive * policy_.nav_arrive) {
                const float a = uniform(0.f, 6.2831853f), r = uniform(Z::kRandomMin, Z::kRandomMax);
                p.zombie_want = {skater[0] + std::cos(a) * r, skater[1], skater[2] + std::sin(a) * r};
            }
        }
        zombie_goto(p, dt);
        return dist <= Z::kFarDistance ? policy_.zombie_near_speed : Z::kFarSpeed;
    }
    // SetDestination (sub_82E2CFC0 -> the NavRig's Goto sub_82E957F8) toward p.zombie_want, with the Goto's replan thresholds (see
    // zombie_target); shared by ZombieFollow and the chase.
    void zombie_goto(PedSlot& p, float dt) {
        const auto& w = p.actor.world;
        p.zombie_replan -= dt;
        if (nav_ && p.zombie_replan <= 0.f) {
            const bool done = p.path.empty() || p.corner >= p.path.size();
            const float moved = std::hypot(p.zombie_want[0] - p.zombie_asked[0], p.zombie_want[1] - p.zombie_asked[1], p.zombie_want[2] - p.zombie_asked[2]);
            if (done || moved >= 0.13f) {
                p.zombie_replan = 0.25f;
                p.zombie_asked = p.zombie_want;
                const auto here = nav_->locate(w[12], w[13], w[14], policy_.nav_snap, 1.5f);
                const auto goal = nav_->locate(p.zombie_want[0], p.zombie_want[1], p.zombie_want[2], policy_.zombie_goal_snap, 2.5f);
                if (here && goal && (done || std::hypot(goal->position[0] - p.zombie_goal[0], goal->position[1] - p.zombie_goal[1], goal->position[2] - p.zombie_goal[2]) >= 0.325f)) {
                    p.zombie_goal = goal->position;
                    p.target = goal->position;
                    p.corner = 0;
                    p.path = std::hypot(goal->position[0] - w[12], goal->position[2] - w[14]) < 0.05f ? std::vector<NavMesh::Vec>{} : nav_->path(*here, *goal);
                    if (!p.path.empty()) ++nav_paths_;
                }
            }
        } else if (!nav_) p.target = p.zombie_want;
    }
    // ==== cheat codes ==== zombie mode's attack (lw2-zombie-behaviour.md 1.5, lw2-zombie-takedown.md). TU3 has no zombie attack code:
    // LWPedestrianMan::UpdateMoodables 82E24B60 posts the mood event `zombiemode` (type 19) for the skater while IsZombieMode; every
    // pedestrian's reaction table answers it with `skaterzombiechase` = angrychase, and the ordinary chase graph runs with its
    // IsZombieMode hooks (pedestrian_newchasee.xml): no 1.25 s hold before the chase, the chaser state InterceptChasee, no exhaustion,
    // no taunt. The chase ends in PedestrianTakeDownChasee -> AttemptTakeDownTargetable (826A49D8 / 826A4BE8 / 826A4E50).
    void zombie_chase(PedSlot& p, float dt, const std::array<float, 3>& skater, const std::array<float, 3>& velocity) {
        using Chase = PedSlot::Chase;
        using Packet = Locomotion::Packet;
        p.chase_suppress = std::max(0.f, p.chase_suppress - dt);
        const auto& w = p.actor.world;
        const float dx = skater[0] - w[12], dy = skater[1] - w[13], dz = skater[2] - w[14];
        const float flat = std::hypot(dx, dz);
        const ChaseRow& row = p.zombie_born ? chase_zombie_ : chase_pedestrians_;
        switch (p.chase) {
        case Chase::none: {
            if (!table_for(p) || p.chase_suppress > 0.f || p.loco.in_packet() || skater_down_) break;
            // PedestrianPerception::CanDetect 82E26F38: within 1 m on the ground plane (and 5.04 m in height), or the event within the
            // category's audibility distance of the eye point (livingworld_moodeventcategories / zombiemode: 5 m); neither needs a line
            // of sight (the view-cone branch has the same 5 m). HOST: the eye point is `eye_height` above the feet.
            const float ey = skater[1] - (w[13] + policy_.eye_height);
            if (!((flat < 1.f && std::abs(dy) < 5.04f) || dx * dx + ey * ey + dz * dz <= zombie_hearing_ * zombie_hearing_)) break;
            p.chase = Chase::intercept;
            p.path.clear();
            p.corner = 0;
            p.zombie_replan = 0.f;
            p.zombie_goal = {1e9f, 1e9f, 1e9f};
            ++chases_;
            if (diag_.events) std::cout << "LIVING_WORLD_EVENT " << (p.angry ? "angry pedestrian " : "zombie ") << p.recipe << " starts its chase at " << flat << " m (frame " << frame_ << ")\n";
            break;
        }
        case Chase::intercept: {
            if (p.loco.in_packet()) break; // staggering or knocked down: the chase goes on afterwards
            if (p.chase_hold > 0.f) { p.chase_hold -= dt; break; } // HoldBeforeChaseStart (an angry chase; update_pedestrian keeps it standing)
            if (p.arrow != kArrowChase) set_arrow(p, kArrowChase); // InterceptChasee: SendChaseStateMessage chase
            // HOST exhaustion of an angry chase (livingworld_entities_chase exhaustion 30 / 45 / 60 s; ChaserExhausted not ported)
            if (p.angry && (p.chase_time += dt) > kAngryChaseSeconds) { p.audio_state = 12; end_chase(p, policy_.chase_suppress, "it is exhausted"); break; }
            // ChaseeEscaped 826AC668 (livingworld_entities_chase 240EB11A0CB469C3: zombie 8 m, pedestrians 65 m) and
            // AggressiveCaptureAutoEndChase (the chasee is wiped out).
            if (dx * dx + dy * dy + dz * dz > row.escape * row.escape) { p.audio_state = 66; end_chase(p, 0.f, "the skater got away"); break; }
            if (skater_down_) { end_chase(p, policy_.chase_suppress, "the skater is down"); break; }
            bool mirror = false;
            if (const Takedown* t = takedown_for(p, skater, velocity, mirror)) begin_attempt(p, *t, mirror);
            break;
        }
        case Chase::attempt: {
            p.attempt_left -= dt;
            if (p.loco.packet() != Packet::attack || !p.attempt) { p.chase = Chase::intercept; break; } // the packet was replaced (a knockdown)
            // RotateToTarget (the record's byte +0x25): the body turns to the skater at the rotate-to-target rate (82E2ABF8).
            if (p.attempt->rotate && flat > 0.05f) {
                const float error = std::remainder(std::atan2(dx, dz) - std::atan2(w[8], w[10]), 6.2831853f);
                const float step = std::min(std::abs(error), Locomotion::kMaxRotation);
                if (step > Locomotion::kMinRotation) p.actor.world = render::multiply(p.actor.world, yaw_about(error < 0.f ? -step : step));
            }
            // Update 826A4BE8: success when the pedestrian's collision state holds a Full contact with the takedown target since Begin
            // (touched()). HOST: the skater's position within `takedown_touch` of the pedestrian's root counts too (a bailed or walking
            // skater's parts are not all in the contact solve).
            if (!p.attempt_contact && flat < policy_.takedown_touch && std::abs(dy) < 1.5f) p.attempt_contact = true;
            if (p.attempt_contact && !p.attempt_hit && !skater_down_) { // TakeDownTargetableSuccess::Begin 826A4E50 -> the target's vt+20 (Actor sub_82592390)
                const float n = std::sqrt(dx * dx + dy * dy + dz * dz);
                takedown_push_ = n > 0.f ? std::array<float, 3>{dx / n, dy / n, dz / n} : std::array<float, 3>{}; // pedestrian -> skater, unit (zero when they coincide)
                p.attempt_hit = true;
                ++takedown_hits_;
                if (diag_.events) std::cout << "LIVING_WORLD_EVENT " << (p.angry ? "angry pedestrian " : "zombie ") << p.recipe << " takedown " << p.attempt->name << " hits the skater at " << flat << " m (frame " << frame_ << ")\n";
            }
            // The attack animation runs out (AttackComplete: WillExpire 0.03), or AttemptTakeDownTimeout (3 s): TakedownSuccessful or
            // TakedownFailed plays its animation.
            if (p.actor.remaining() <= Locomotion::kAttackExit || p.attempt_left <= 0.f) {
                if (!p.attempt_hit) {
                    ++takedown_misses_;
                    if (diag_.events) std::cout << "LIVING_WORLD_EVENT " << (p.angry ? "angry pedestrian " : "zombie ") << p.recipe << " takedown " << p.attempt->name << " misses, skater at " << flat << " m (frame " << frame_ << ")\n";
                }
                p.loco.attack_out(p.actor, *ped_bank_, p.anim->pick(p.attempt_name + (p.attempt_hit ? "Success" : "Fail"), rng_), p.attempt_mirror);
                p.audio_state = p.attempt_hit ? 19 : 18; // TakeDownSuccess / TakeDownFailure
                p.chase = Chase::out;
            }
            break;
        }
        case Chase::out:
            if (p.loco.packet() == Packet::attack_out) break;
            // Success: AggressiveCaptureEndChase (UnsetWant angrychase, SuppressMoodAboutChasee 5.5 s, EndChase), back to ZombieFollow.
            // Failure: TakeDownTargetableFailure has no exit of its own: the chase goes on.
            // ==== peds ==== an angry pedestrian taunts first (TauntAfterTakedown: want `taunt`, TakedownTauntVictim 826A70E0: the
            // ped turns to face the skater and plays a random `Taunt` clip, NPC_ATCK_TAUNT_*); zombies skip it.
            if (p.attempt_hit && p.angry && !zombie_ && begin_taunt(p)) { p.attempt = nullptr; break; }
            if (p.attempt_hit) end_chase(p, policy_.chase_suppress, "its takedown is done", true);
            else p.chase = Chase::intercept;
            p.attempt = nullptr;
            break;
        case Chase::taunt:
            if (p.loco.packet() == Packet::attack && p.actor.remaining() > Locomotion::kAttackExit) break;
            p.loco.attack_out(p.actor, *ped_bank_, nullptr, false);
            end_chase(p, policy_.chase_suppress, "it taunted the skater", true);
            break;
        }
    }
    static constexpr float kAngryChaseSeconds = 30.f;
    bool begin_taunt(PedSlot& p) {
        const AnimClip* clip = p.anim ? p.anim->pick("Taunt", rng_) : nullptr;
        if (!clip) return false;
        const auto& w = p.actor.world;
        const float dx = skater_[0] - w[12], dz = skater_[2] - w[14];
        if (std::hypot(dx, dz) > 0.05f) { // xAxis = the flat direction ped -> skater: face him at once
            const float error = std::remainder(std::atan2(dx, dz) - std::atan2(w[8], w[10]), 6.2831853f);
            p.actor.world = render::multiply(p.actor.world, yaw_about(error));
        }
        if (!p.loco.attack(p.actor, *ped_bank_, *clip, false)) return false; // (Chase::out waits until the Success clip's packet ended)
        p.chase = PedSlot::Chase::taunt;
        ++taunts_;
        p.audio_state = 19; // wanttotaunt.xml: TakeDownSuccess
        if (diag_.events) std::cout << "LIVING_WORLD_EVENT angry pedestrian " << p.recipe << " taunts the skater: " << clip->name << " (frame " << frame_ << ")\n";
        return true;
    }
    // Pedestrian::DetermineTakeDownType 82E3C000 with ChaseeTargetAvailable 82E3B548: the first record of the takedown table, in its
    // order, whose type fits the skater's closing speed (0 any; 1 the skater approaches, 2 he moves away, faster than MinClosingSpeed) and
    // whose window holds the skater's position predicted Time + lagTime ahead (from the relative velocity): the distance within
    // [MinDistance, MaxDistance] + pedWidth, the bearing from the facing between RightAngle and LeftAngle (left positive), or the
    // mirrored window when CanBeMirrored. HOST: a record whose attack state or animation the pedestrian's set does not have is
    // passed over; the function's first gate (a value over 1.25, not identified) is not applied.
    // The pedestrian's takedown row: zombie in zombie mode, else its entity's (generic_male for the men, bum; `default` when a row is
    // missing). Women have none (their reaction tables never chase: they flee or watch).
    const TakedownTable* table_for(const PedSlot& p) const {
        if (!zombie_ && p.archetype == "FEM") return nullptr;
        const char* row = zombie_ ? "zombie" : p.archetype == "BUM" ? "bum" : "generic_male";
        for (const char* name : {row, "default"})
            if (const auto it = takedown_tables_.find(name); it != takedown_tables_.end() && !it->second.records.empty()) return &it->second;
        return nullptr;
    }
    const Takedown* takedown_for(const PedSlot& p, const std::array<float, 3>& skater, const std::array<float, 3>& velocity, bool& mirror) const {
        const TakedownTable* table = table_for(p);
        if (!p.anim || !table) return nullptr;
        const auto& takedowns_ = table->records;
        const float takedown_lag_ = table->lag, takedown_width_ = table->width;
        const auto& w = p.actor.world;
        float nx = w[12] - skater[0], ny = w[13] - skater[1], nz = w[14] - skater[2];
        const float n = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (n > 0.f) { nx /= n; ny /= n; nz /= n; }
        const float closing = nx * velocity[0] + ny * velocity[1] + nz * velocity[2]; // the skater's speed toward the pedestrian
        const std::uint32_t type = closing > 0.f ? 1u : 2u;
        const auto f = facing(w);
        for (const auto& t : takedowns_) {
            if (!(t.type == 0u || (t.type == type && t.min_closing < std::abs(closing)))) continue;
            const AttackState* state = attack_state(t.name);
            if (!state || !p.anim->list(state->anim)) continue;
            const float ahead = t.time + takedown_lag_;
            const float rx = skater[0] - w[12] + (velocity[0] - p.velocity[0]) * ahead, rz = skater[2] - w[14] + (velocity[2] - p.velocity[2]) * ahead;
            const float d = std::hypot(rx, rz);
            if (d < t.min_distance + takedown_width_ || d > t.max_distance + takedown_width_) continue;
            const float angle = std::atan2(f[1] * rx - f[0] * rz, f[0] * rx + f[1] * rz) * 57.29578f;
            if (angle > t.right_deg && angle < t.left_deg) { mirror = false; return &t; }
            if (t.can_mirror && angle > -t.left_deg && angle < -t.right_deg) { mirror = true; return &t; }
        }
        return nullptr;
    }
    // AttemptTakeDownTargetable::Begin 826A49D8 (pedestrian_attempttakedowntargetable.xml: SetSimpleTimer AttemptTakeDownTimeout 3.0,
    // SuggestVelocity linear 0): the monitored intent "ActiveTakedown" with the record's name, or its second name when the window was
    // the mirrored one.
    void begin_attempt(PedSlot& p, const Takedown& t, bool mirror) {
        // The record's name, or its second name for the mirrored window, is the intent of one attack state (kAttackStates).
        const AttackState* state = attack_state(mirror && !t.other.empty() ? t.other : t.name);
        if (!state) state = attack_state(t.name);
        const AnimClip* clip = state ? p.anim->pick(state->anim, rng_) : nullptr;
        const bool flip = state && (state->mirror || (mirror && t.other.empty()));
        if (!clip || !p.loco.attack(p.actor, *ped_bank_, *clip, flip)) return;
        p.chase = PedSlot::Chase::attempt;
        p.audio_state = 17; // attempttakedowntargetable.xml: AttemptTakeDown
        p.attempt = &t;
        p.attempt_name = state->anim;
        p.attempt_mirror = flip;
        p.attempt_left = policy_.attempt_timeout;
        p.attempt_contact = p.attempt_hit = false;
        p.path.clear();
        p.corner = 0;
        ++attempts_;
        if (diag_.events) {
            const float d = std::hypot(skater_[0] - p.actor.world[12], skater_[2] - p.actor.world[14]);
            std::cout << "LIVING_WORLD_EVENT " << (p.angry ? "angry pedestrian " : "zombie ") << p.recipe << " attempts takedown " << t.name << (mirror ? " (mirrored)" : "") << " clip " << clip->name << ", skater at " << d
                      << " m (frame " << frame_ << ")\n";
        }
    }
    // `captured`: AggressiveCaptureEndChase (a takedown hit: SendChaseStateMessage end, the arrow goes at once); otherwise the
    // default / lost-interest end chase: give up (3 s).
    void end_chase(PedSlot& p, float suppress, const char* why, bool captured = false) {
        set_arrow(p, captured ? kArrowNone : kArrowGiveUp);
        if (diag_.events) std::cout << "LIVING_WORLD_EVENT " << (p.angry ? "angry pedestrian " : "zombie ") << p.recipe << " ends its chase: " << why << " (frame " << frame_ << ")\n";
        if (p.angry) { // UnsetWant angrychase; the mood about the skater is suppressed (SuppressMoodAboutChasee) and its entry spent
            p.angry = false;
            p.anger_hits = 0;
            p.anger_due = PedSlot::Want::none;
            p.chase_hold = p.chase_time = 0.f;
            if (!zombie_) { p.chase = PedSlot::Chase::none; p.chase_suppress = suppress; p.attempt = nullptr; p.path.clear(); p.corner = 0; return; } // back to its wander
        }
        p.chase = PedSlot::Chase::none;
        p.chase_suppress = suppress;
        p.attempt = nullptr;
        p.path.clear();
        p.corner = 0;
        p.zombie_replan = 0.f;
        p.zombie_goal = {1e9f, 1e9f, 1e9f};
        p.zombie_want = p.zombie_asked = {skater_[0], skater_[1], skater_[2]};
    }
    // InterceptChasee::Update 826A3BF0: every update the navigator gets the predicted intercept point (Pedestrian::InterceptTarget; the
    // lead-time attribute 47C96C544337FF32 = 6 s, the behaviour's maxleaddist 20 m) and the chase speed. HOST: the lead is the skater's
    // velocity over the time the chaser needs to reach him at the chase speed, within those two limits (InterceptTarget's own maths,
    // maxpredictangle 22.5 and sharpturnangle 45, is not ported). The chase speed's source (IChaser vt+32) is not recovered: HOST 8.0,
    // the zombie set's ChaseRun row, inside the behaviour's minspeed 4 / maxspeed 10.
    float chase_target(PedSlot& p, float dt, const std::array<float, 3>& skater, const std::array<float, 3>& velocity) {
        const auto& w = p.actor.world;
        const float flat = std::hypot(skater[0] - w[12], skater[2] - w[14]);
        float lead = std::min(flat / policy_.chase_speed, policy_.chase_lead_seconds);
        const float v = std::hypot(velocity[0], velocity[2]);
        if (v * lead > policy_.chase_lead_distance) lead = policy_.chase_lead_distance / v;
        p.zombie_want = {skater[0] + velocity[0] * lead, skater[1], skater[2] + velocity[2] * lead};
        zombie_goto(p, dt);
        return policy_.chase_speed;
    }
    static Mat4 yaw_about(float a) { // as Locomotion's rotate-to-target step
        const float c = std::cos(a), s = std::sin(a);
        return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
    }
    // The takedown table and the chase rows from db.big (lw2-zombie-takedown.md 2.2, 3, 4): livingworld_entity_takedown / zombie
    // (Anim::tAnimTakedown records, 40 bytes: the attack intent's name, the mirrored one's (8: none), Time, MinDistance, MaxDistance,
    // RightAngle, LeftAngle, type, MinClosingSpeed, CanBeMirrored, RotateToTarget; lagTime and pedWidth from its parent),
    // livingworld_entities_chase / zombie and / pedestrians (the escape distance and the takedowns that end a chase) and the
    // zombiemode mood category's audibility distance. Returns the attack states' animation keys (for AnimSet::load).
    std::vector<std::string> load_chase_data(const assets::AttribDatabase& db) {
        const auto be32 = [](std::span<const std::uint8_t> b, std::size_t at) {
            return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | std::uint32_t(b[at + 3]);
        };
        const auto real = [&](const auto& c, std::uint64_t key, float& out) {
            if (const auto f = db.resolve_field(c, key); f && f->value && !f->value->array && f->value->raw.size() >= 4) out = f->value->as_float();
        };
        std::vector<std::string> keys;
        for (const auto& s : kAttackStates)
            for (const char* suffix : {"", "Success", "Fail"})
                if (const std::string key = std::string(s.anim) + suffix; std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
        // ==== peds ==== the hit pedestrians' warn gesture (ChannelWarnWantTarget 8269F7B0: NPC_WARN_CHN_N1..N8) and the taunt after
        // a takedown (TakedownTauntVictim 826A70E0: NPC_ATCK_TAUNT_*)
        keys.push_back("WarnChannel");
        keys.push_back("Taunt");
        for (const char* key : {"TazerInto", "TazerCyc", "TazerOut"}) keys.push_back(key); // DrawTazer / EndTaze (default set: SG_TAZR_*)
        takedown_tables_.clear();
        // The zombie row (zombie mode), and the ordinary pedestrians' rows (bugfix-nov20b-pedhit.md 1.3): generic_male for the male
        // entities (jock, skater_male, business_man, tourist_male ...), bum, and default (the `pedestrians` entity).
        for (const char* row_name : {"zombie", "generic_male", "bum", "default"}) {
            const auto* c = db.find_collection("livingworld_entity_takedown", row_name);
            if (!c) continue;
            TakedownTable table;
            if (const auto f = db.resolve_field(*c, 0x76AC331FBD5803FFull); f && f->value && f->value->array)
                for (const auto& item : f->value->array->items) {
                    if (item.size() < 40) continue;
                    Takedown t;
                    try {
                        t.name = f->value->heap_string(be32(item, 0));
                        if (be32(item, 4) != 8u) t.other = f->value->heap_string(be32(item, 4));
                    } catch (const std::exception&) { continue; }
                    t.time = std::bit_cast<float>(be32(item, 8));
                    t.min_distance = std::bit_cast<float>(be32(item, 12));
                    t.max_distance = std::bit_cast<float>(be32(item, 16));
                    t.right_deg = std::bit_cast<float>(be32(item, 20));
                    t.left_deg = std::bit_cast<float>(be32(item, 24));
                    t.type = be32(item, 28);
                    t.min_closing = std::bit_cast<float>(be32(item, 32));
                    t.can_mirror = item[36] != 0;
                    t.rotate = item[37] != 0;
                    if (t.name.empty()) continue;
                    table.records.push_back(std::move(t));
                }
            real(*c, 0x98DA4760B3C62ED7ull, table.lag);
            real(*c, 0x8B45CA8123AD04D4ull, table.width);
            takedown_tables_[row_name] = std::move(table);
        }
        static const TakedownTable none;
        const auto& takedowns_ = takedown_tables_.contains("zombie") ? takedown_tables_.at("zombie") : none; // (the log line below)
        const float takedown_lag_ = takedowns_.lag, takedown_width_ = takedowns_.width;
        const auto row = [&](const char* name, ChaseRow& out) {
            const auto* c = db.find_collection("livingworld_entities_chase", name);
            if (!c) return false;
            real(*c, 0x240EB11A0CB469C3ull, out.escape);
            if (const auto f = db.resolve_field(*c, 0x78E2E1B19721FD4Eull); f && f->value && !f->value->array && f->value->raw.size() >= 4)
                out.takedowns = be32(f->value->raw, 0);
            return true;
        };
        const bool zombie_row = row("zombie", chase_zombie_), ped_row = row("pedestrians", chase_pedestrians_);
        if (const auto* c = db.find_collection("livingworld_moodeventcategories", "zombiemode")) real(*c, 0xD16BF47CF5417C44ull, zombie_hearing_);
        std::cout << "LIVING_WORLD pedestrian takedown rows:";
        for (const auto& [name, table] : takedown_tables_) std::cout << ' ' << name << ' ' << table.records.size();
        std::cout << "\nLIVING_WORLD zombie takedowns (db.big livingworld_entity_takedown / zombie): " << takedowns_.records.size() << " records";
        for (const auto& t : takedowns_.records)
            std::cout << "; " << t.name << (t.other.empty() ? "" : " / " + t.other) << " t " << t.time << " d " << t.min_distance << ".." << t.max_distance << " angle " << t.right_deg << ".."
                      << t.left_deg << " type " << t.type << " closing > " << t.min_closing << (t.can_mirror ? " mirror" : "") << (t.rotate ? " rotate" : "");
        std::cout << "; lag " << takedown_lag_ << " s, width " << takedown_width_ << " m; chase escape zombie " << chase_zombie_.escape << (zombie_row ? "" : " (no row)") << " m / pedestrians "
                  << chase_pedestrians_.escape << (ped_row ? "" : " (no row)") << " m; zombiemode heard within " << zombie_hearing_ << " m\n";
        return keys;
    }
    float clip_speed(const std::string& name) { // horizontal root speed over one loop, m/s (cached)
        if (const auto it = clip_speeds_.find(name); it != clip_speeds_.end()) return it->second;
        const auto& c = ped_bank_->clip(name);
        const float d = ClipBank::duration(c);
        const auto r = ped_bank_->root_motion(c, 0.f, d, false);
        const float v = d > 0.f ? std::hypot(r.translation[0], r.translation[2]) / d : 0.f;
        clip_speeds_[name] = v;
        return v;
    }
    void zombie_trace(const std::array<float, 3>& skater) const {
        std::size_t n = 0, within8 = 0, within15 = 0, standing = 0, running = 0, pathless = 0;
        float sum = 0.f, nearest = 1e9f;
        for (const auto& p : peds_) {
            if (!p.active) continue;
            const float d = std::hypot(p.actor.world[12] - skater[0], p.actor.world[14] - skater[2]);
            ++n; sum += d; nearest = std::min(nearest, d);
            within8 += d <= cheats::ZombieFollow::kNearDistance; within15 += d <= cheats::ZombieFollow::kFarDistance;
            standing += p.loco.standing() ? 1u : 0u;
            running += p.loco.base() == Locomotion::Base::chase ? 1u : 0u;
            pathless += p.path.empty() || p.corner >= p.path.size() ? 1u : 0u;
        }
        std::cout << "LIVING_WORLD_ZOMBIE frame " << frame_ << " zombie " << zombie_ << " pedestrians " << n << " mean distance " << (n ? sum / static_cast<float>(n) : 0.f) << " nearest "
                  << (n ? nearest : 0.f) << " within 8 m " << within8 << " within 15 m " << within15 << " standing " << standing << " running " << running << " without a path " << pathless
                  << " vehicles " << active_vehicles() << " AI skaters " << active_ai_skaters() << "; chases " << chases_ << " takedown attempts " << attempts_ << " hits "
                  << takedown_hits_ << " misses " << takedown_misses_ << '\n';
    }
    // Pedestrian::InitModels 82E34EB8 / Vehicle::InitModels 82C3CB30: a random entry of each colour list (rand % count;
    // HOST random stream). The spawn fade starts at 0 only for a pedestrian whose Model_Type is not 0
    // (CreatePresPedestrian 827BB978); census pedestrians (0) and vehicles (cPresVehicle) start opaque.
    void dress(Look& look, bool pedestrian) {
        if (!look.model) return;
        const auto draw = [&](const std::vector<std::array<float, 3>>& list, std::array<float, 3>& out) {
            if (!list.empty()) out = list[std::uniform_int_distribution<std::size_t>(0, list.size() - 1)(rng_)];
        };
        draw(look.model->red, look.red);
        draw(look.model->blue, look.blue);
        look.spawn_fade = pedestrian && look.model->category != 0 ? 0.f : 1.f;
    }
    // The trajectory's forward on the ground plane (the bank's forward axis: Z when the sideways axis is X).
    std::array<float, 2> facing(const Mat4& w) const {
        const bool z = ped_bank_->lateral_x();
        const float x = z ? w[8] : w[0], y = z ? w[10] : w[2], n = std::sqrt(x * x + y * y);
        return n > 0.f ? std::array<float, 2>{x / n, y / n} : std::array<float, 2>{0.f, 1.f};
    }
    // The sector of (tx, tz) seen from facing f, the angle wound about +Y (HandleBurdened_SkaterAvoid 82E2E890): 'F' within
    // the forward angle either side of ahead, 'B' within it of behind, 'L' / 'R' between.
    char sector(const std::array<float, 2>& f, float tx, float tz) const { return sector(f, tx, tz, policy_.avoid_forward_deg); }
    char sector(const std::array<float, 2>& f, float tx, float tz, float forward_deg) const {
        float a = std::atan2(f[1] * tx - f[0] * tz, f[0] * tx + f[1] * tz);
        if (a < 0.f) a += 6.2831853f;
        const float forward = forward_deg * 0.017453293f;
        if (a < forward || a > 6.2831853f - forward) return 'F';
        if (a >= 3.1415927f - forward) return a >= 3.1415927f + forward ? 'R' : 'B';
        return 'L';
    }
    // Reactions to the skater: TU3 SkaterAvoidanceNavModifier (RecommendTarget 82E2E538, Condition_ShouldAvoidSkater
    // 82E2E738, HandleBurdened_SkaterAvoid 82E2E890) and contact -> PedestrianColliding (8269DA00).
    // `ai_skater`: the skater is an AI skater (not in the port's physics solve, so the contact is the radius test).
    void react(PedSlot& p, const std::array<float, 3>& player, const std::array<float, 3>& velocity, bool ai_skater = false) {
        using Packet = Locomotion::Packet;
        if (p.loco.packet() == Packet::fall || p.loco.packet() == Packet::down || p.loco.packet() == Packet::getup) return;
        if (p.chase != PedSlot::Chase::none) return; // ChaseChasee: the nav modifier SkaterAvoidance is switched off
        const float dx = p.actor.world[12] - player[0], dz = p.actor.world[14] - player[2];
        if (std::abs(p.actor.world[13] - player[1]) > 2.f) return; // HOST: the tests are planar here (TU3: 3D)
        const float speed2 = velocity[0] * velocity[0] + velocity[2] * velocity[2], d2 = dx * dx + dz * dz;
        if (d2 > policy_.avoid_consider * policy_.avoid_consider || speed2 < policy_.avoid_min_speed * policy_.avoid_min_speed) return;
        const auto f = facing(p.actor.world);
        // the capsule contacts hit it when it has capsules in the solve (an S3CENSUS3 collision line), else the radius
        const bool capsules = !ai_skater && physics_contacts_ && p.look.model && p.look.model->collision_main[0] > 0.f && p.look.model->collision_arm[0] > 0.f;
        if (!capsules && d2 < policy_.contact_radius * policy_.contact_radius) {
            if (!ai_skater) p.by_player = true;
            if (ai_skater) { ++ai_ped_hits_; std::cout << "LIVING_WORLD AI skater hit pedestrian " << p.recipe << " at " << std::sqrt(speed2) << " m/s\n"; }
            if (hit(p, dx, dz, std::sqrt(speed2)) && !ai_skater) note_anger(p); // ==== peds ==== (an AI skater's hit is ai_spectatecollision's business, not ported)
            return;
        }
        if (p.loco.in_packet() || diag_.no_avoid) return;
        // The closest point on the skater's velocity ray: 0 < t < prediction time and inside the outer radius.
        const float t = (dx * velocity[0] + dz * velocity[2]) / speed2;
        if (!(t > 0.f && t < policy_.avoid_prediction)) return;
        const float ex = dx - velocity[0] * t, ez = dz - velocity[2] * t, miss2 = ex * ex + ez * ez;
        if (miss2 >= policy_.avoid_outer * policy_.avoid_outer) return;
        // Jump when the skater is fast and the miss is inside the inner radius, else step; the escape direction (closest
        // point -> me) against my facing picks the clip list (AvoidStep* / AvoidJump* of the animation set). Right uses the
        // left clips mirrored (the sets have no right lists).
        const bool jump = speed2 > policy_.avoid_big_speed * policy_.avoid_big_speed && miss2 < policy_.avoid_inner * policy_.avoid_inner;
        const char side = miss2 > 1e-8f ? sector(f, ex, ez) : 'F';
        if (p.loco.avoid(p.actor, *ped_bank_, *p.anim, rng_, jump, side)) { p.path.clear(); ++avoids_; }
    }
    // A Full collision (Pedestrian::OnEntityCollision 82E38FB8, DetermineOverallCollisionType 82E38400 type 5): pushed along
    // (dx, dz), the sector of that push against the facing picks the clips (PedestrianColliding 8269DA00: FromFront / Back /
    // Left / Right). TU3 chooses by the speed the solve gave the pedestrian's collision part (over 3.0 m/s: livingworld_entity_
    // animation default ...541FFA2E9D81C947 / ...7C5E39ECE5A5572E); INFERRED: over it the knockdown (Collision.Knockdown), under
    // it the standing stagger (Collision.Standing). HOST: the port does not integrate the push on the capsule, so the speed
    // is the skater's closing speed on the pedestrian.
    // True when a new Colliding began (PedestrianColliding::Begin: the one `collision` mood event of the contact).
    bool hit(PedSlot& p, float dx, float dz, float closing) {
        const char side = sector(facing(p.actor.world), dx, dz, policy_.collision_forward_deg);
        const bool strong = closing > policy_.knockdown_speed;
        // motiongraph_collision.xml: Knockdown sends audio state 6, Standing / Colliding 7
        if (strong && p.loco.knock_down(p.actor, *ped_bank_, *p.anim, rng_, side)) { p.path.clear(); ++knockdowns_; p.audio_state = 6; return true; }
        if (p.loco.packet() == Locomotion::Packet::stumble || p.loco.packet() == Locomotion::Packet::getup) return false; // already staggering
        if (p.loco.stumble(p.actor, *ped_bank_, *p.anim, rng_, side)) { p.path.clear(); ++stumbles_; p.audio_state = 7; return true; }
        if (p.loco.knock_down(p.actor, *ped_bank_, *p.anim, rng_, side)) { p.path.clear(); ++knockdowns_; p.audio_state = 6; return true; }
        return false;
    }
    // ==== peds ==== (playtest 2026-11-20: "peds should get angry when hit"; bugfix-nov20b-pedhit.md, RECOVERED) A Full contact by the
    // player: ProcessCollisionFlags 8269D8A8 posts cMsgMoodEvent `collision` (perpetrator the skater, victim this pedestrian) and
    // ProcessNewMoodEntry 82E41060 merges it into the entry about that skater (occurrences + 1), unless the mood about him is suppressed
    // (SuppressMoodAboutChasee, 5.5 s after a takedown). FindCurrentMoodResults 82E41EB0 picks the reaction once the pedestrian is up
    // again (the want addresser runs after Colliding): the men's reaction tables answer 2 occurrences with skatercollisionwarn and 3 with
    // skatercollisionchase (priority 1 beats warn's 2). Women and granny only flee or watch (fleeperp / spectatecollision: not ported).
    // HOST: the entry's life (GetMoodEventExpireTime 82BFF290 for `collision` was not recovered) is 30 s, KnowAboutEntity's time.
    static constexpr std::uint8_t kArrowNone = 0, kArrowWarn = 1, kArrowChase = 2, kArrowTired = 3, kArrowGiveUp = 4;
    // ChaseArrowMan::AddArrow 825E35F0: a new state restarts the timer, the same state again changes nothing, end removes.
    static void set_arrow(PedSlot& p, std::uint8_t state) {
        if (state == p.arrow) return;
        p.arrow = state;
        p.arrow_age = 0.f;
    }
    // ChaseArrowMan::Update 825E2738: warn goes after 6000 ms, give up after 3000 ms; chase / tired stay until the next state.
    static void age_arrow(PedSlot& p, float dt) {
        if (p.arrow == kArrowNone) return;
        p.arrow_age += dt;
        if ((p.arrow == kArrowWarn && p.arrow_age >= 6.f) || (p.arrow == kArrowGiveUp && p.arrow_age >= 3.f)) { p.arrow = kArrowNone; p.arrow_age = 0.f; }
    }
public:
    // The arrows to draw (at most 10, ChaseArrowMan's table): the pedestrian's point 0.72 m over its origin (the distance test) and
    // its state (1 warn, 2 chase, 3 tired, 4 give up). The arrow's anchor is that point + 1.15 m (kFEChaseArrowSkaterOffsetY).
    // ==== shove ==== LivingWorld::Manager's answers to the skater's shove probe (research bugfix-nov20b-rbhit.md): vslot +64
    // GetPedestriansWithinRange (3.5 m of the query point, at most 6), vslot +68 826BED80 (not wiped out; the point inside the pedestrian's
    // collision body box with a 1.5 m margin on each axis; HOST box 0.6 x 1.8 x 0.6 m over the feet). The first one in reach.
    struct ShoveCandidate { std::size_t ped = 0; std::array<float, 3> position{}, velocity{}; };
    std::optional<ShoveCandidate> shove_target(const std::array<float, 3>& point) const {
        if (population_hidden_) return std::nullopt;
        std::size_t seen = 0;
        for (std::size_t i = 0; i < peds_.size() && seen < 6; ++i) {
            const auto& p = peds_[i];
            if (!p.active || p.remove_in >= 0.f) continue;
            const auto& w = p.actor.world;
            const float cx = point[0] - w[12], cy = point[1] - (w[13] + .9f), cz = point[2] - w[14];
            if (cx * cx + cz * cz > 3.5f * 3.5f) continue;
            ++seen;
            if (p.mode == Mode::fall || p.mode == Mode::down) continue; // IsWipedOut
            const float lx = cx * w[0] + cy * w[1] + cz * w[2], ly = cx * w[4] + cy * w[5] + cz * w[6], lz = cx * w[8] + cy * w[9] + cz * w[10];
            if (std::abs(lx) < .3f + 1.5f && std::abs(ly) < .9f + 1.5f && std::abs(lz) < .3f + 1.5f)
                return ShoveCandidate{i, {w[12], w[13], w[14]}, p.velocity};
        }
        return std::nullopt;
    }
    // The strike (8275F0D8 -> Pedestrian 82E38CC0): always the knockdown (collision force 0), from the side the shove comes from
    // (82E38DD8: within 55 degrees of the pedestrian's facing = from behind, of its back = from the front, else left / right).
    // INFERRED (the shove itself posts no mood event; the skater's body meets the pedestrian at the strike): it counts as a hit by the
    // skater toward his anger (note_anger).
    bool shoved(std::size_t ped, const std::array<float, 3>& velocity) {
        if (ped >= peds_.size()) return false;
        auto& p = peds_[ped];
        if (!p.active || p.mode == Mode::fall || p.mode == Mode::down || !p.anim) return false;
        float dx = velocity[0], dz = velocity[2];
        const float n = std::hypot(dx, dz);
        if (n > 1e-5f) { dx /= n; dz /= n; } else { dx = 0.f; dz = 1.f; }
        const char side = sector(facing(p.actor.world), dx, dz, 55.f);
        if (!p.loco.knock_down(p.actor, *ped_bank_, *p.anim, rng_, side)) return false;
        p.path.clear();
        ++knockdowns_;
        ++shoves_;
        p.audio_state = 6; // the Knockdown state
        if (diag_.events) std::cout << "LIVING_WORLD_EVENT shove knocks pedestrian " << p.recipe << " down from side " << side << " at " << n << " m/s (frame " << frame_ << ")\n";
        note_anger(p);
        return true;
    }
    std::size_t shoves() const { return shoves_; }
    // ==== peds ==== the voices (bugfix-nov20b-pedspeech.md): every pedestrian within `range` of the listener whose audio state changed
    // since the last call (SFXObj_PedestrianSpeech's latch; the change of a pedestrian out of range is spent silently). TU3 polls the 15
    // nearest (INFERRED); HOST: all within range. `voice`: livingworld_models Character of its recipe -> aud_characteristics.
    struct SpeechCue { std::size_t ped = 0; int state = 0; int character = 104; std::uint32_t char_type = 0, char_id = 0; float near_distance = 20.f; std::array<float, 3> at{}; };
    void take_speech(std::vector<SpeechCue>& out, const std::array<float, 3>& listener, float range = 50.f) {
        out.clear();
        for (std::size_t i = 0; i < peds_.size(); ++i) {
            auto& p = peds_[i];
            if (p.audio_state == p.audio_heard) continue;
            p.audio_heard = p.audio_state;
            if (!p.active || population_hidden_ || p.remove_in >= 0.f) continue;
            const auto at = head_of(p);
            const float dx = at[0] - listener[0], dy = at[1] - listener[1], dz = at[2] - listener[2];
            if (dx * dx + dy * dy + dz * dz > range * range) continue;
            SpeechCue c;
            c.ped = i;
            c.state = p.audio_state;
            c.at = at;
            if (const auto v = voices_.find(p.recipe); v != voices_.end()) { c.character = v->second.character; c.char_type = v->second.char_type; c.char_id = v->second.char_id; c.near_distance = v->second.near_distance; }
            out.push_back(c);
        }
    }
    std::optional<std::array<float, 3>> ped_head(std::size_t ped) const {
        if (ped >= peds_.size() || !peds_[ped].active || population_hidden_) return std::nullopt;
        return head_of(peds_[ped]);
    }
    // The voice of each pedestrian recipe: livingworld_models (its recipe text Hash_62F7C585686F3371, its eSk8Characters number
    // Hash_3EB8E0CD15F0891C) -> the aud_characteristics record with that Character: CharType, CharID, the near / far distance.
    void load_voices(const assets::AttribDatabase& db) {
        voices_.clear();
        const auto* models_default = db.find_collection("livingworld_models", "default");
        const auto* aud_default = db.find_collection("aud_characteristics", "default");
        if (!models_default || !aud_default) { std::cout << "LIVING_WORLD voices: no livingworld_models / aud_characteristics in db.big\n"; return; }
        const auto u32 = [](const assets::AttribValue* v) -> std::optional<std::uint32_t> {
            if (!v || v->raw.size() < 4) return std::nullopt;
            return std::uint32_t(v->raw[0]) << 24 | std::uint32_t(v->raw[1]) << 16 | std::uint32_t(v->raw[2]) << 8 | std::uint32_t(v->raw[3]);
        };
        std::map<std::uint32_t, const assets::AttribCollection*> by_character;
        for (const auto& c : db.collections()) {
            if (c.class_key != aud_default->class_key) continue;
            const auto f = db.resolve_field(c, "Character");
            if (const auto ch = f ? u32(f->value) : std::nullopt; ch && *ch != 104u && !by_character.contains(*ch)) by_character[*ch] = &c;
        }
        for (const auto& c : db.collections()) {
            if (c.class_key != models_default->class_key) continue;
            const auto recipe = db.resolve_field(c, 0x62F7C585686F3371ull);
            const auto character = db.resolve_field(c, 0x3EB8E0CD15F0891Cull);
            if (!recipe || !recipe->value || !recipe->value->is_text() || !character) continue;
            const auto ch = u32(character->value);
            const auto aud = ch ? by_character.find(*ch) : by_character.end();
            if (aud == by_character.end()) continue;
            Voice v;
            v.character = static_cast<int>(*ch);
            if (const auto f = db.resolve_field(*aud->second, 0x492964E71634DA6Dull)) v.char_type = u32(f->value).value_or(0u);
            if (const auto f = db.resolve_field(*aud->second, 0x6BD295C16B243F93ull)) v.char_id = u32(f->value).value_or(0u);
            if (const auto f = db.resolve_field(*aud->second, 0xA27215A909135B62ull); f && f->value && f->value->raw.size() >= 4) v.near_distance = f->value->as_float();
            voices_[recipe->value->text()] = v;
        }
        std::size_t matched = 0;
        for (const auto& p : peds_) matched += voices_.contains(p.recipe) ? 1u : 0u;
        std::cout << "LIVING_WORLD voices: " << voices_.size() << " recipes with a voice, " << matched << " of " << peds_.size() << " pedestrian slots\n";
    }
    struct ChaseArrow { std::array<float, 3> at{}; std::uint8_t state = 0; };
    void chase_arrows(std::vector<ChaseArrow>& out) const {
        out.clear();
        for (const auto& p : peds_) {
            if (!p.active || p.arrow == kArrowNone || p.remove_in >= 0.f || population_hidden_) continue;
            out.push_back({{p.actor.world[12], p.actor.world[13] + 0.72f, p.actor.world[14]}, p.arrow});
            if (out.size() == 10) break;
        }
    }
private:
    static constexpr int kWarnOccurrences = 2, kChaseOccurrences = 3;
    // The women's rows (default_female / adult_female / teen_female / tourist_female / business_female / skater_female / granny):
    // fleeperp (collision, occurrences >= 2, result flee, only while nobody chases the skater: chase-count range 0..0) and tazeperp
    // (collision, occurrences >= 3, results warn + taze, priority 1; the entry is reset afterwards, as skatercollisionchase's).
    static constexpr int kFleeOccurrences = 2, kTazeOccurrences = 3;
    static constexpr float kAngerEntrySeconds = 30.f, kWarnSeconds = 3.5f, kHoldBeforeChase = 1.25f;
    void note_anger(PedSlot& p) {
        if (zombie_ || p.remove_in >= 0.f || p.angry || p.chase_suppress > 0.f || p.taze != PedSlot::Taze::none) return;
        if (p.anger_life <= 0.f) p.anger_hits = 0;
        ++p.anger_hits;
        p.anger_life = kAngerEntrySeconds;
        using Want = PedSlot::Want;
        if (p.archetype == "FEM") p.anger_due = p.anger_hits >= kTazeOccurrences ? Want::taze : p.anger_hits >= kFleeOccurrences ? Want::flee : Want::none;
        else p.anger_due = p.anger_hits >= kChaseOccurrences ? Want::chase : p.anger_hits >= kWarnOccurrences ? Want::warn : Want::none;
        if (diag_.events) std::cout << "LIVING_WORLD_EVENT pedestrian " << p.recipe << " hit by the skater " << p.anger_hits << (p.anger_hits == 1 ? " time" : " times")
                                    << (p.anger_due == Want::chase ? ": angry chase next" : p.anger_due == Want::warn ? ": warning next"
                                        : p.anger_due == Want::flee ? ": flees next" : p.anger_due == Want::taze ? ": warning and taze next" : "") << " (frame " << frame_ << ")\n";
    }
    std::size_t skater_chasers() const { // the chase count the fleeperp row tests (ChaseMan: pedestrians chasing the skater)
        std::size_t n = 0;
        for (const auto& q : peds_) n += q.active && q.chase != PedSlot::Chase::none ? 1u : 0u;
        return n;
    }
    // Flee (bugfix-nov20b-fleetaze.md 1, RECOVERED): nav mode 4; FleeTargetIterator::IncrementTarget(pedPos, 0.1667 s): the target is
    // 15 m from the pedestrian straight away from the skater, on the mesh; the want ends once the skater is more than 15 m away
    // (pedestrian_wanttoflee.xml HasEscaped). HOST: the run speed is the chase speed (the speed's attribute was not resolved).
    static constexpr float kFleeDistance = 15.f, kFleeRepick = 0.1666667f;
    float flee_target(PedSlot& p, float dt, const std::array<float, 3>& skater) {
        const auto& w = p.actor.world;
        p.flee_repick -= dt;
        if (p.flee_repick <= 0.f || p.path.empty() || p.corner >= p.path.size()) {
            p.flee_repick = kFleeRepick;
            float ax = w[12] - skater[0], az = w[14] - skater[2];
            const float n = std::hypot(ax, az);
            if (n > 1e-3f) { ax /= n; az /= n; } else { ax = w[8]; az = w[10]; }
            p.zombie_want = {w[12] + ax * kFleeDistance, w[13], w[14] + az * kFleeDistance};
        }
        zombie_goto(p, dt);
        return policy_.chase_speed;
    }
    void begin_flee(PedSlot& p) {
        p.fleeing = true;
        p.flee_repick = 0.f;
        p.path.clear();
        p.corner = 0;
        p.pause = 0.f;
        p.zombie_replan = 0.f;
        p.zombie_goal = {1e9f, 1e9f, 1e9f};
        ++flees_;
        p.audio_state = 20; // pedestrian_wanttoflee.xml: Flee
        if (diag_.events) std::cout << "LIVING_WORLD_EVENT pedestrian " << p.recipe << " flees from the skater at " << std::hypot(skater_[0] - p.actor.world[12], skater_[2] - p.actor.world[14])
                                    << " m (frame " << frame_ << ")\n";
    }
    // The taze (pedestrian_wanttotaze.xml; bugfix-nov20b-fleetaze.md 2-5, RECOVERED): StopAndFaceWantTarget; DrawTazer plays TazerInto
    // (the `tazr` hand prop 0.133 s in: HOST not drawn, the pedestrians carry no props) and loops TazerCyc from 0.2 s before its end
    // (HasDrawnTazer); within the 10 s timer, once TazerWaitTime (1.5 s) has run, the skater within 10 m on the ground plane and inside
    // a 20 degree cone of her facing (IsFacingWantTarget) and in her line of sight (HOST: not tested): TazeEntity for TazerCycTime
    // 2.0 s, whose TazeWantTarget 0.3 s in calls the skater's ForceWipeOut (825948A8 -> 82592390, the takedown's Actor function: the
    // WipeoutGround bail from any state, pushed along pedestrian -> skater); EndTaze plays TazerOut and unsets the want.
    static constexpr float kTazeTimeout = 10.f, kTazeWait = 1.5f, kTazeCycle = 2.f, kTazeFireDelay = 0.3f, kTazeRange = 10.f, kTazeCone = 20.f;
    void end_taze(PedSlot& p, const char* why) {
        p.audio_state = 67; // EndTaze::Begin 826A85A8
        if (p.loco.packet() == Locomotion::Packet::attack) p.loco.attack_out(p.actor, *ped_bank_, p.anim ? p.anim->pick("TazerOut", rng_) : nullptr, false);
        p.taze = p.loco.packet() == Locomotion::Packet::attack_out ? PedSlot::Taze::out : PedSlot::Taze::none;
        p.taze_drawn = false;
        p.anger_hits = 0; p.anger_life = 0.f; p.anger_due = PedSlot::Want::none; // the tazeperp row resets the entry
        if (diag_.events) std::cout << "LIVING_WORLD_EVENT pedestrian " << p.recipe << " puts the tazer away: " << why << " (frame " << frame_ << ")\n";
    }
    void taze_update(PedSlot& p, float dt, const std::array<float, 3>& skater) {
        using T = PedSlot::Taze;
        using Packet = Locomotion::Packet;
        const auto& w = p.actor.world;
        const float dx = skater[0] - w[12], dy = skater[1] - w[13], dz = skater[2] - w[14], flat = std::hypot(dx, dz);
        const float error = flat > 0.05f ? std::remainder(std::atan2(dx, dz) - std::atan2(w[8], w[10]), 6.2831853f) : 0.f;
        const auto face = [&] { // StopAndFaceWantTarget (the rotate-to-target step, as the takedown's RotateToTarget)
            const float step = std::min(std::abs(error), Locomotion::kMaxRotation);
            if (step > Locomotion::kMinRotation) p.actor.world = render::multiply(p.actor.world, yaw_about(error < 0.f ? -step : step));
        };
        const auto cycle = [&] { // UpdateHandProp: TazerCyc when about 0.2 s of TazerInto is left
            if (p.taze_drawn || p.actor.remaining() > 0.2f) return;
            if (const AnimClip* c = p.anim ? p.anim->pick("TazerCyc", rng_) : nullptr) p.loco.attack_clip(p.actor, *ped_bank_, *c, true, 0.2f);
            p.taze_drawn = true;
        };
        // SetHandPropToSpawn 0.133 s into TazerInto (EvaluateHandProps spawns it on a later update); RemoveHandProp when TazerOut has
        // 0.2 s or less left, or once the taze is cut short (UpdateHandProp)
        if (p.prop_in >= 0.f && (p.taze == T::draw || p.taze == T::fire) && (p.prop_in -= dt) <= 0.f) { p.prop_in = -1.f; claim_prop(p); }
        if (p.prop >= 0 && (p.taze == T::none || p.taze == T::pending || (p.taze == T::out && p.actor.remaining() <= 0.2f))) release_prop(p);
        switch (p.taze) {
        case T::none: return;
        case T::pending: { // the warning first (the result list's order: warn, then taze)
            if (p.warn_left > 0.f || p.loco.in_packet()) return;
            const AnimClip* into = p.anim ? p.anim->pick("TazerInto", rng_) : nullptr;
            if (!into || !p.loco.attack(p.actor, *ped_bank_, *into, false)) { p.taze = T::none; return; }
            p.taze = T::draw;
            p.taze_drawn = p.taze_fired = false;
            p.prop_in = kPropSpawnDelay;
            p.taze_timer = kTazeTimeout;
            p.taze_wait = kTazeWait;
            p.path.clear();
            p.corner = 0;
            if (diag_.events) std::cout << "LIVING_WORLD_EVENT pedestrian " << p.recipe << " draws a tazer: " << into->name << ", skater at " << flat << " m (frame " << frame_ << ")\n";
            return;
        }
        case T::draw:
            if (p.loco.packet() != Packet::attack) { p.taze = T::none; p.taze_drawn = false; release_prop(p); return; } // knocked over: the want is gone
            face();
            cycle();
            p.taze_timer -= dt;
            p.taze_wait -= dt;
            if (p.taze_timer <= 0.f) { end_taze(p, "the skater stayed out of reach"); return; }
            if (p.taze_drawn && p.taze_wait <= 0.f && flat <= kTazeRange && std::abs(error) <= kTazeCone * 0.017453293f && !skater_down_) {
                p.taze = T::fire;
                p.taze_cycle = kTazeCycle;
                p.taze_wait = kTazeFireDelay;
                p.taze_fired = false;
                ++tazes_;
                p.audio_state = 66; // TazeWantTarget::Begin 826A8398
                if (diag_.events) std::cout << "LIVING_WORLD_EVENT pedestrian " << p.recipe << " tazes the skater at " << flat << " m (frame " << frame_ << ")\n";
            }
            return;
        case T::fire:
            if (p.loco.packet() != Packet::attack) { p.taze = T::none; p.taze_drawn = false; release_prop(p); return; }
            face();
            p.taze_wait -= dt;
            p.taze_cycle -= dt;
            if (!p.taze_fired && p.taze_wait <= 0.f) { // TazeWantTarget -> ITargetable::ForceWipeOut(pedestrian position)
                p.taze_fired = true;
                p.taze_hit_player = false;
                if (!skater_down_ && !takedown_push_) {
                    p.taze_hit_player = true;
                    const float n = std::sqrt(dx * dx + dy * dy + dz * dz);
                    takedown_push_ = n > 0.f ? std::array<float, 3>{dx / n, dy / n, dz / n} : std::array<float, 3>{};
                    ++taze_hits_;
                    // ChaseMan::ShowHUDChaseEndMessage 826B4FC0 (captured, tazed), the local player: the central HUD's ID_CHASE_TAZER_1
                    // when RandomImpl % 101 * 0.01 < 0.5, else ID_CHASE_TAZER_2 (bugfix-nov20b-tazefx.md 1b)
                    hud_message_ = std::uniform_int_distribution<int>(0, 100)(rng_) * 0.01f < 0.5f ? "ID_CHASE_TAZER_1" : "ID_CHASE_TAZER_2";
                    if (diag_.events) std::cout << "LIVING_WORLD_EVENT pedestrian " << p.recipe << " taze hits the skater at " << flat << " m (frame " << frame_ << ")\n";
                }
            }
            if (p.taze_cycle <= 0.f) end_taze(p, "TazerCycTime ran out");
            return;
        case T::out:
            if (p.loco.packet() != Packet::attack_out) { p.taze = T::none; release_prop(p); } // TazerOut played to its end
            return;
        }
    }
    static constexpr float kPropSpawnDelay = 0.133f;
    void claim_prop(PedSlot& p) {
        if (p.prop >= 0) return;
        const auto self = static_cast<std::size_t>(&p - peds_.data());
        for (std::size_t k = 0; k < tazers_.size(); ++k)
            if (!tazers_[k].ped) { tazers_[k].ped = self; p.prop = static_cast<int>(k); return; }
    }
    void release_prop(PedSlot& p) {
        if (p.prop < 0) return;
        if (static_cast<std::size_t>(p.prop) < tazers_.size()) tazers_[static_cast<std::size_t>(p.prop)].ped.reset();
        p.prop = -1;
        p.prop_in = -1.f;
    }
    // The reactions (pedestrian_addresswants.xml order: Colliding, then warn ... chase):
    // * warn (pedestrian_dowarning.xml): ChannelWarnWantTarget 8269F7B0 plays a random `WarnChannel` clip (NPC_WARN_CHN_N1..N8) as a
    //   channel over the walk or stand it keeps doing, for its 3.5 s timer (HOST: or the clip's end, the layer does not loop then);
    // * angry chase (pedestrian_newchasee.xml): HoldBeforeChaseStart 1.25 s, then the chase graph as zombie mode runs it (InterceptChasee,
    //   the takedown records of the pedestrian's own row, AttemptTakeDownTargetable) with the `pedestrians` chase row (escape 65 m), and
    //   after a successful takedown the taunt (TauntAfterTakedown), then SuppressMoodAboutChasee 5.5 s and back to its wander.
    void anger_update(PedSlot& p, float dt, const std::array<float, 3>& skater, const std::array<float, 3>& velocity) {
        using Want = PedSlot::Want;
        if (p.warn_left > 0.f && (p.warn_left -= dt) <= 0.f) p.actor.stop_channel(0.2f);
        if (p.angry) { if (p.chase != PedSlot::Chase::none) zombie_chase(p, dt, skater, velocity); return; }
        p.chase_suppress = std::max(0.f, p.chase_suppress - dt);
        if (p.anger_life > 0.f && (p.anger_life -= dt) <= 0.f) { p.anger_hits = 0; p.anger_due = Want::none; }
        if (p.taze != PedSlot::Taze::none) { taze_update(p, dt, skater); return; } // ==== peds ==== a woman's taze
        if (p.fleeing && std::hypot(skater[0] - p.actor.world[12], skater[2] - p.actor.world[14]) > kFleeDistance) { // HasEscaped: UnsetWant flee
            p.fleeing = false;
            p.path.clear();
            p.corner = 0;
            if (diag_.events) std::cout << "LIVING_WORLD_EVENT pedestrian " << p.recipe << " has escaped the skater (frame " << frame_ << ")\n";
        }
        if (p.anger_due == Want::none || p.loco.in_packet() || p.remove_in >= 0.f) return; // Colliding first (the stagger / the get-up)
        if (p.anger_due == Want::flee) { // fleeperp: only while nobody chases the skater (the row waits for that)
            if (skater_chasers() != 0u) return;
            p.anger_due = Want::none;
            if (!p.fleeing) begin_flee(p);
            return;
        }
        // A wiped-out skater: the chase would end at once (ChaseeIsWipedOut -> AggressiveCaptureAutoEndChase) and, the entry still alive,
        // FindCurrentMoodResults picks it again on the next updates: it starts once he is up again.
        if (p.anger_due == Want::chase && skater_down_ && table_for(p)) return;
        const auto due = std::exchange(p.anger_due, Want::none);
        if (due == Want::chase && table_for(p)) {
            p.angry = true;
            p.audio_state = 14; // newchasee.xml: JoinChase
            p.chase = PedSlot::Chase::intercept;
            p.chase_hold = kHoldBeforeChase;
            p.chase_time = 0.f;
            if (p.warn_left > 0.f) { p.warn_left = 0.f; p.actor.stop_channel(0.2f); }
            p.path.clear();
            p.corner = 0;
            p.zombie_replan = 0.f;
            p.zombie_goal = {1e9f, 1e9f, 1e9f};
            ++angry_chases_;
            ++chases_;
            if (diag_.events) std::cout << "LIVING_WORLD_EVENT angry pedestrian " << p.recipe << " starts its chase (hold " << kHoldBeforeChase << " s) at "
                                        << std::hypot(skater[0] - p.actor.world[12], skater[2] - p.actor.world[14]) << " m (frame " << frame_ << ")\n";
            return;
        }
        if (due == Want::taze) { p.fleeing = false; p.path.clear(); p.corner = 0; p.taze = PedSlot::Taze::pending; } // tazeperp: warn, then taze
        if (p.warn_left > 0.f) return; // (still warning)
        if (const AnimClip* clip = p.anim ? p.anim->pick("WarnChannel", rng_) : nullptr) {
            p.actor.play_channel(*ped_bank_, clip->name, 0.2f);
            p.warn_left = std::min(kWarnSeconds, ClipBank::duration(ped_bank_->clip(clip->name)));
            ++warns_;
            p.audio_state = 54; // ChannelWarnWantTarget::Begin 8269F7B0: 54, the target is the player
            set_arrow(p, kArrowWarn); // PedestrianDoWarning: SendChaseStateMessage warn
            if (diag_.events) std::cout << "LIVING_WORLD_EVENT pedestrian " << p.recipe << " warns the skater: " << clip->name << " for " << p.warn_left << " s (frame " << frame_ << ")\n";
        }
    }
    // HoldBeforeChaseStart: standing, turning to face the skater.
    Locomotion::Drive face_skater(const PedSlot& p, const std::array<float, 3>& skater) const {
        Locomotion::Drive drive;
        const float dx = skater[0] - p.actor.world[12], dz = skater[2] - p.actor.world[14], d = std::hypot(dx, dz);
        if (d > 0.05f) { drive.has_direction = true; drive.dx = dx / d; drive.dz = dz / d; }
        return drive;
    }
    // The wanderer's requested speed, with a new target when the navigation is done (sub_82E2CB08: the rig has arrived or
    // has no path; never on a timer). HOST: a pause on a quarter of the arrivals and a second's stand after a failed pick.
    float wander_target(PedSlot& p, float dt) {
        if (p.pause > 0.f) {
            p.pause -= dt;
            if (p.pause > 0.f) return 0.f;
        }
        const auto& w = p.actor.world;
        const bool arrived = !p.path.empty() && std::hypot(p.target[0] - w[12], p.target[2] - w[14]) < policy_.nav_arrive;
        if (p.path.empty() || arrived || p.corner >= p.path.size()) {
            if (arrived && uniform(0.f, 1.f) < policy_.nav_idle_chance) { p.path.clear(); p.pause = uniform(policy_.idle_min, policy_.idle_max); return 0.f; }
            retarget(p);
            if (p.path.empty()) { p.pause = 1.f; return 0.f; }
        }
        return policy_.wander_speed;
    }
    // Without a navmesh (HOST wander): walks its heading for a while, stands a while, then turns up to 90 degrees.
    float host_wander(PedSlot& p, float dt) {
        p.timer -= dt;
        if (p.timer <= 0.f) {
            const bool walk_next = p.pause > 0.f;
            p.timer = walk_next ? uniform(policy_.walk_min, policy_.walk_max) : uniform(policy_.idle_min, policy_.idle_max);
            p.pause = walk_next ? 0.f : 1.f; // pause > 0: standing
            if (walk_next) {
                const float a = uniform(-1.5707963f, 1.5707963f), hx = p.heading[0], hz = p.heading[1];
                p.heading = {hx * std::cos(a) + hz * std::sin(a), -hx * std::sin(a) + hz * std::cos(a)};
            }
        }
        return p.pause > 0.f ? 0.f : policy_.wander_speed;
    }
    // The navigation's output for the locomotion: the path follower's steering direction and the desired speed, then the nav
    // modifiers. NavPower follower (class vtable 8232E428; fragments recovered, lw-fix-nav-zombie.md A.5): it turns in place
    // toward the path when its heading is over 15 degrees off from a standstill or over 90 degrees off while moving, until
    // under 5 degrees (rig parameters +124 / +120, sub_82E9F710), and the navigation reports |steer| + 0.4 as the desired speed
    // (0.4 while turning in place or done). INFERRED: the steering direction turns toward the path's next corner at the rig's
    // turn rate (parameter +128 = min(720, max(90, 255 x max(1, speed))) degrees a second); the corner radius is HOST.
    Locomotion::Drive follow(PedSlot& p, float dt, float requested, const std::array<float, 3>& player, const std::array<float, 3>& velocity) {
        Locomotion::Drive drive;
        drive.speed = 0.4f;
        const auto& w = p.actor.world;
        if (nav_) {
            while (p.corner < p.path.size() && std::hypot(p.path[p.corner][0] - w[12], p.path[p.corner][2] - w[14]) < policy_.nav_corner) ++p.corner;
            const bool chasing = p.chase == PedSlot::Chase::intercept;
            if (chasing && requested > 0.f) { // HOST: the last metres of a chase go straight at the intercept point (the path's corners end short of him)
                const float sx = p.zombie_want[0] - w[12], sz = p.zombie_want[2] - w[14], sd = std::hypot(sx, sz);
                if (sd > 0.3f && (p.corner >= p.path.size() || sd < policy_.chase_direct)) {
                    const float rate = std::min(720.f, std::max(90.f, 255.f * requested)) * 0.017453293f * dt;
                    const float error = std::remainder(std::atan2(sx, sz) - std::atan2(p.heading[0], p.heading[1]), 6.2831853f), a = std::clamp(error, -rate, rate);
                    const float hx = p.heading[0], hz = p.heading[1];
                    p.heading = {hx * std::cos(a) + hz * std::sin(a), -hx * std::sin(a) + hz * std::cos(a)};
                    p.follower_turning = false;
                    drive.speed = requested + 0.4f;
                    drive.has_direction = true;
                    drive.dx = p.heading[0];
                    drive.dz = p.heading[1];
                    return drive;
                }
            }
            if (!(requested > 0.f) || p.corner >= p.path.size()) { p.follower_turning = false; return drive; }
            if (!diag_.no_give_way && !chasing) round_obstacles(p, dt, player, velocity); // ChaseChasee: the nav modifier Pedestrian is off
            float wx = p.path[p.corner][0] - w[12], wz = p.path[p.corner][2] - w[14];
            const float wl = std::hypot(wx, wz);
            if (wl < 1e-4f) return drive;
            wx /= wl;
            wz /= wl;
            const float off = std::abs(std::remainder(std::atan2(wx, wz) - std::atan2(w[8], w[10]), 6.2831853f)) * 57.29578f;
            if (p.follower_turning) p.follower_turning = off >= 5.f;
            else if (off > (p.loco.standing() ? 15.f : 90.f)) p.follower_turning = true;
            if (p.follower_turning) p.heading = {wx, wz};
            else { // the heading turns toward the corner at the rig's turn rate
                const float rate = std::min(720.f, std::max(90.f, 255.f * std::max(1.f, requested))) * 0.017453293f * dt;
                const float error = std::remainder(std::atan2(wx, wz) - std::atan2(p.heading[0], p.heading[1]), 6.2831853f), a = std::clamp(error, -rate, rate);
                const float hx = p.heading[0], hz = p.heading[1];
                p.heading = {hx * std::cos(a) + hz * std::sin(a), -hx * std::sin(a) + hz * std::cos(a)};
                drive.speed = requested + 0.4f;
            }
        } else if (requested > 0.f) drive.speed = requested + 0.4f;
        drive.has_direction = true;
        drive.dx = p.heading[0];
        drive.dz = p.heading[1];
        if (!diag_.no_give_way && p.chase != PedSlot::Chase::intercept) { // the first nav modifier with a recommendation overrides the speed / the direction
            std::array<float, 2> bias{};
            switch (give_way(p, bias)) {
            case Situation::stop: drive.speed = 0.f; ++give_ways_; break;
            case Situation::oncoming: drive.dx = bias[0]; drive.dz = bias[1]; ++oncomings_; break;
            case Situation::none: break;
            }
        }
        return drive;
    }
    void update_pedestrian(PedSlot& p, float dt, const GroundProbe& ground, const std::array<float, 3>& player, const std::array<float, 3>& velocity) {
        using Packet = Locomotion::Packet;
        react(p, player, velocity);
        // ==== career story ==== (user 2026-11-17: "Reda is not colliding with peds") TU3's AI skaters are physical skaters: the
        // pedestrians' SkaterAvoidance and PedestrianColliding (8269DA00) answer them as they answer the player. HOST: AI skaters
        // are not in the port's physics solve, so the contact is the radius test, the closing speed the skater's own.
        for (const auto& a : ais_) {
            if (!a.active) continue;
            react(p, {a.actor.world[12], a.actor.world[13], a.actor.world[14]}, a.velocity, true);
        }
        age_arrow(p, dt); // ==== peds ==== ChaseArrowMan's timers
        if (zombie_ && p.remove_in < 0.f) zombie_chase(p, dt, player, velocity);
        else if (p.remove_in < 0.f) anger_update(p, dt, player, velocity); // ==== peds ==== a hit pedestrian's warning / angry chase
        const Mat4 previous = p.actor.world;
        Locomotion::Drive drive;
        if (!p.loco.in_packet()) {
            const bool following = zombie_ && p.remove_in < 0.f; // ==== cheat codes ==== ZombieFollow owns the target and the speed
            const bool angry_run = !zombie_ && p.angry && p.chase == PedSlot::Chase::intercept; // ==== peds ==== the angry chase owns them too
            const bool flee_run = !zombie_ && p.fleeing;                                         // ==== peds ==== and a woman's flee
            if (angry_run && p.chase_hold > 0.f) drive = face_skater(p, player);
            else {
                const float requested = following ? (p.chase == PedSlot::Chase::intercept ? chase_target(p, dt, player, velocity) : zombie_target(p, dt, player))
                                      : angry_run ? chase_target(p, dt, player, velocity)
                                      : flee_run  ? flee_target(p, dt, player)
                                      : p.scripted ? 0.f // WorldScripting 826A8CB0: it stands, also where it got up again
                                                  : nav_ ? wander_target(p, dt) : host_wander(p, dt);
                drive = follow(p, dt, requested, player, velocity);
            }
        }
        const auto packet_before = p.loco.packet();
        const bool stood_before = p.loco.standing();
        p.loco.update(p.actor, *ped_bank_, *p.anim, rng_, dt, drive);
        // ==== peds ==== the motion graph states' SendSpeechEvent values (wander.xml / motiongraph_idle / walk / avoid / collision /
        // template/knockdown.xml): Idle 2, Walk 3, AvoidJump 4, Knockdown 6, Colliding 7, GetUp 9; Wandering 1 after a packet
        if (const auto packet_now = p.loco.packet(); packet_now != packet_before) {
            using Packet = Locomotion::Packet;
            if (packet_now == Packet::avoid) p.audio_state = 4;
            else if (packet_now == Packet::stumble) p.audio_state = 7;
            else if (packet_now == Packet::fall) p.audio_state = 6;
            else if (packet_now == Packet::getup) p.audio_state = 9;
            else if (packet_now == Packet::none) p.audio_state = 1;
        } else if (!p.loco.in_packet() && p.loco.standing() != stood_before) p.audio_state = p.loco.standing() ? 2 : 3;
        p.actor.advance(*ped_bank_, dt);
        p.loco.rotate(p.actor);
        const bool walking = !p.loco.in_packet() && !p.loco.standing();
        if (nav_) { // on the navmesh: stays on it (the NavRig keeps TU3's walkers on the mesh), feet on the ground near it
            // A step must stay connected on the mesh (the same polygon, a linked one, or a clear mesh raycast from where it
            // was): no stepping over a thin wall. A step that overshoots the border is put back on the nearest mesh point
            // (HOST: TU3's pedestrians collide with the world through their group 9 capsule).
            auto was = nav_->locate(previous[12], previous[13], previous[14], policy_.nav_snap, 1.5f);
            auto on = nav_->locate(p.actor.world[12], previous[13], p.actor.world[14], policy_.nav_snap, 1.5f);
            if (was && !nav_->inside(was->polygon, was->position[0], was->position[2], 0.f)) was = nav_->inset(*was);
            if (on && !nav_->inside(on->polygon, p.actor.world[12], p.actor.world[14], 0.f)) {
                // 5 mm inside the border: less than a tick's walk (2 cm), so a walker whose line to its next corner grazes
                // the border slides along it. (The 5 cm used before 2026-11-12 was more than a step: such a walker was put
                // back further than it had walked, every tick, and stayed there: one pinned for 27 s in a 2 minute run.)
                on = nav_->inset(*on, 0.005f);
                p.actor.world[12] = on->position[0];
                p.actor.world[14] = on->position[2];
            }
            if (on && was && !nav_->connected(*was, *on)) {
                if (diag_.events && nav_off_mesh_ < 12) {
                    bool linked = false;
                    for (const auto& l : nav_->links[was->polygon]) linked = linked || l.to == on->polygon;
                    std::cout << "LIVING_WORLD_EVENT step blocked: polygon " << was->polygon << " (" << was->position[0] << ',' << was->position[2] << ") -> " << on->polygon
                              << " (" << on->position[0] << ',' << on->position[2] << ") linked " << linked << " inside_from " << nav_->inside(was->polygon, was->position[0], was->position[2])
                              << " inside_to " << nav_->inside(on->polygon, on->position[0], on->position[2]) << '\n';
                }
                on.reset();
            }
            if (!on && diag_.events && nav_off_mesh_ < 12) {
                const auto closest = nav_->locate(p.actor.world[12], previous[13], p.actor.world[14], 3.f, 3.f);
                std::cout << "LIVING_WORLD_EVENT off mesh at " << p.actor.world[12] << ',' << p.actor.world[13] << ',' << p.actor.world[14] << " mode " << static_cast<int>(p.mode)
                          << " nearest mesh " << (closest ? std::hypot(closest->position[0] - p.actor.world[12], closest->position[2] - p.actor.world[14]) : -1.f)
                          << " mesh y " << (closest ? closest->position[1] : 0.f) << " corner " << p.corner << '/' << p.path.size();
                if (p.corner < p.path.size()) std::cout << " next " << p.path[p.corner][0] << ',' << p.path[p.corner][2];
                std::cout << " heading " << std::atan2(p.actor.world[8], p.actor.world[10]) * 57.29578f << '\n';
            }
            if (!on) { // off the mesh: the position back (the turn it made is kept), and a new target (a path failure)
                for (unsigned k = 12; k < 15; ++k) p.actor.world[k] = previous[k];
                ++nav_off_mesh_;
                if (walking) { p.path.clear(); p.last_failed = true; }
            } else {
                // TU3 (lw2-ped-ground.md, RECOVERED): Pedestrian::UpdateTargetTransform 82E36D70 -> cLivingWorldSpatialAdjust::Update
                // 82E28B78 keeps the animated X / Z and takes only the Y of the ground line test's hit (82E290B8..82E290D8: vrlimi128
                // of GroundPos.y): no easing, no tolerance, no navmesh height. The test (sub_82E363F0) runs from the pedestrian's
                // own position + 1.6 m down to - 2.0 m; ForcePositionToGroundPlane 82E38158 stores the hit. A test without a hit
                // keeps the height (INFERRED from 82E38158's guards). HOST: TU3 batches the tests, applies them a frame late and
                // runs a pedestrian 30, 10 or 3 times a second by execution group (retail's floating on slopes: a stale height
                // between two tests); here every pedestrian is tested every tick.
                // Before 2026-11-12b the test ran around the NAVMESH height (+ 0.5 .. - 1.0 m), fell back to the mesh height when
                // it missed and eased the feet at 1.5 m/s: a pedestrian floated wherever the mesh sits off the ground and behind
                // every kerb, step and slope it came down faster than that (diagnostics float=1; ground=old keeps that rule).
                const auto hit = ground(p.actor.world[12], previous[13] + policy_.ground_ray_up, p.actor.world[14], policy_.ground_ray_up + policy_.ground_ray_down);
                if (diag_.ground_old) {
                    const float y = ground(p.actor.world[12], on->position[1] + 0.5f, p.actor.world[14], 1.5f).value_or(on->position[1]);
                    const float reach = 1.5f * dt;
                    p.actor.world[13] = std::abs(y - previous[13]) > 0.6f ? y : previous[13] + std::clamp(y - previous[13], -reach, reach);
                } else p.actor.world[13] = hit.value_or(previous[13]);
                if (diag_.floating) {
                    ++float_.tests;
                    if (!hit) ++float_.misses;
                    else {
                        const float gap = p.actor.world[13] - *hit;
                        float_.over_5cm += std::abs(gap) > 0.05f;
                        float_.over_15cm += std::abs(gap) > 0.15f;
                        if (std::abs(gap) > std::abs(float_.worst)) { float_.worst = gap; float_.worst_at = {p.actor.world[12], p.actor.world[13], p.actor.world[14]}; }
                    }
                }
            }
        } else {
            const auto y = ground(p.actor.world[12], previous[13] + 1.5f, p.actor.world[14], 4.f);
            if (!y || previous[13] - *y > policy_.ledge_drop) { // no ground or a drop ahead: stay put; walkers turn round (HOST)
                for (unsigned k = 12; k < 15; ++k) p.actor.world[k] = previous[k];
                if (walking) p.heading = {-p.heading[0], -p.heading[1]};
            } else p.actor.world[13] = *y;
        }
        if (dt > 0.f) for (std::size_t k = 0; k < 3; ++k) p.velocity[k] = (p.actor.world[12 + k] - previous[12 + k]) / dt;
        const Mode before = p.mode;
        const Packet packet = p.loco.packet();
        p.mode = packet == Packet::fall ? Mode::fall : packet == Packet::down ? Mode::down : packet == Packet::getup ? Mode::getup
               : packet != Packet::none ? Mode::avoid : p.loco.standing() ? Mode::idle : Mode::walk;
        if (p.mode == Mode::getup) p.by_player = false;
        // ==== cheat codes ==== PedestrianColliding::UpdateRecoveringCollisionState 8269E170 in zombie mode: on reaching the
        // recovery state the pedestrian gets the 0.5 s removal (+5984 = 1, +5988 = 0.5, +3112 = 1, +3116 = 0.5, +3277 |= 8)
        // instead of getting up (INFERRED meaning: the same block SetZombieMode(false) uses to drop the peds beyond 15).
        if (zombie_ && p.mode == Mode::down && before != Mode::down && p.remove_in < 0.f) {
            p.remove_in = cheats::ZombieFollow::kRemoveSeconds;
            p.remove_reason = "zombie knocked down: removed (8269E170)";
            if (diag_.zombie_trace_every > 0) std::cout << "LIVING_WORLD_ZOMBIE frame " << frame_ << " pedestrian " << p.recipe << " knocked down: removed in 0.5 s\n";
        }
        // HOST safety net (TU3 has no stuck timer; its walkers are moved by physics contacts the port lacks): a walker that
        // has not got half a metre away in 6 s drops its path and picks again as after a path failure.
        if (p.mode != Mode::walk || std::hypot(p.actor.world[12] - p.stuck_from[0], p.actor.world[14] - p.stuck_from[1]) > 0.5f) {
            p.stuck_time = 0.f;
            p.stuck_from = {p.actor.world[12], p.actor.world[14]};
        } else if ((p.stuck_time += dt) > 6.f) {
            if (diag_.events) {
                std::array<float, 2> bias{};
                const auto situation = give_way(p, bias);
                std::cout << "LIVING_WORLD_EVENT frame " << frame_ << " stuck pedestrian " << p.recipe << " at " << p.actor.world[12] << ',' << p.actor.world[14] << " zombie " << zombie_
                          << " base " << static_cast<int>(p.loco.base()) << " phase " << static_cast<int>(p.loco.phase()) << " major " << p.loco.major() << " turn " << p.loco.turn()
                          << " follower_turning " << p.follower_turning << " corner " << p.corner << '/' << p.path.size();
                if (p.corner < p.path.size()) std::cout << " next " << p.path[p.corner][0] << ',' << p.path[p.corner][2];
                std::cout << " target " << p.target[0] << ',' << p.target[2] << " heading " << std::atan2(p.heading[0], p.heading[1]) * 57.29578f << " facing "
                          << std::atan2(p.actor.world[8], p.actor.world[10]) * 57.29578f << " situation " << static_cast<int>(situation) << " clip " << (p.actor.clip ? p.actor.clip->name : std::string("-"))
                          << " t " << p.actor.time << " velocity " << p.velocity[0] << ',' << p.velocity[2] << '\n';
            }
            p.stuck_time = 0.f;
            p.path.clear();
            p.last_failed = true;
            p.zombie_goal = {1e9f, 1e9f, 1e9f};
            ++unstucks_;
        }
    }

    bool try_vehicle(float min_r, float max_r, float scale) {
        if (!census_ || !roads_ || roads_->roads.empty() || scale == 0.f) return false;
        const auto road = std::uniform_int_distribution<std::size_t>(0, roads_->roads.size() - 1)(rng_);
        const auto& r = roads_->roads[road];
        if (r.out) return false; // vehicles spawn on roads (RAINMan::GetRoadData), not in intersections
        const float d = uniform(0.f, r.length);
        const auto [p, t] = r.at(d);
        const float dx = p[0] - vehicle_centre_[0], dz = p[2] - vehicle_centre_[2], radius = std::sqrt(dx * dx + dz * dz);
        if (radius < min_r || radius > max_r) return false;
        const auto* key = census_->at(true, p[0], p[2]);
        if (!key || active_vehicles() >= static_cast<std::size_t>(static_cast<float>(key->count) * scale)) return false;
        for (const auto& other : cars_) // HOST spawn spacing: two car lengths
            if (other.active && other.road == road && std::abs(other.distance - d) < 2.f * other.vehicle.length) return false;
        auto* slot = pick(*key, cars_);
        if (!slot) return false;
        slot->road = road;
        slot->distance = d;
        slot->speed = r.speed_limit;
        slot->accel = 0.f;
        slot->default_accel = uniform(policy_.accel_min, policy_.accel_max);
        slot->vehicle.travelled = 0.f;
        slot->shift = 0.f;
        slot->parked = false;
        dress(slot->look, false);
        slot->active = true;
        place_vehicle(*slot);
        return true;
    }
    void update_vehicle(CarSlot& c, float dt, const std::array<float, 3>& player) {
        const auto& road = roads_->roads[c.road];
        const float length = c.vehicle.length, margin = policy_.gap_margin * length;
        // The nearest obstacle ahead: the next vehicle in the lane (gap = front pos - my pos - half lengths,
        // UpdateFrontVehicleParams 82C41120) or the skater inside the vision quad (CheckEntitiesAgainstVision 82C40B70; the
        // quad runs speed + the minimum entity distance past the bumper).
        float gap = std::numeric_limits<float>::max();
        for (const auto& other : cars_) {
            if (!other.active || &other == &c || other.road != c.road) continue;
            const float ahead = other.distance - c.distance;
            if (ahead > 0.f) gap = std::min(gap, ahead - 0.5f * (length + other.vehicle.length));
        }
        const auto& w = c.vehicle.world;
        const float px = player[0] - w[12], pz = player[2] - w[14];
        const float along = px * w[8] + pz * w[10] - 0.5f * length, side = px * w[0] + pz * w[2];
        bool skater = false;
        if (std::abs(player[1] - w[13]) < 3.f && along > -0.5f * length && std::abs(side) < policy_.vision_half_width &&
            along < c.speed + policy_.vision_min_distance && along < gap) { gap = along; skater = true; }
        // UpdateAcceleration 82C3FA08: clear beyond speed + margin (ramp to the default), brake inside it, stop inside the margin.
        if (gap > c.speed + margin) c.accel = std::min(c.default_accel, c.accel + policy_.accel_ramp * dt * 60.f);
        else if (gap > margin) c.accel = -c.speed * c.speed / (2.f * (gap - margin) + 0.001f);
        else { c.accel = 0.f; c.speed = 0.f; }
        const bool braking = skater && (c.accel < 0.f || c.speed == 0.f);
        if (braking && !c.braking_for_skater) ++skater_stops_;
        c.braking_for_skater = braking;
        // UpdateSpeed 82C3FF38: speed += accel dt, capped at the road limit (the acceleration drops to 0 there).
        c.speed = std::max(0.f, c.speed + c.accel * dt);
        if (c.speed >= road.speed_limit) { c.speed = road.speed_limit; c.accel = std::min(c.accel, 0.f); }
        // An unlit intersection ahead (every University one): PassageApproved 82E11E90 refuses a car faster than the passage's
        // max speed, which is forced to 0.1 m/s without lights (a stop sign). HOST: the car slows on a constant-deceleration
        // profile (its default acceleration) to 0.1 m/s at the line, then rolls into the passage.
        if (!road.out) {
            bool into_passage = false;
            for (const auto& [r, at_b] : roads_->exits(c.road, true)) into_passage = into_passage || (!at_b && roads_->roads[r].out);
            if (into_passage) {
                const float allowed = std::max(0.1f, std::sqrt(2.f * c.default_accel * std::max(0.f, road.length - c.distance - 0.3f)));
                if (c.speed > allowed) { c.speed = allowed; c.accel = std::min(c.accel, 0.f); }
            }
        }
        const float step = c.speed * dt;
        c.vehicle.travelled += step;
        c.distance += step;
        if (c.distance > road.length) { // through the destination pin onto a road leaving from there (random passage)
            const float over = c.distance - road.length;
            std::vector<std::size_t> next;
            for (const auto& [r, at_b] : roads_->exits(c.road, true)) if (!at_b) next.push_back(r); // entered at its origin pin
            if (next.empty()) { c.active = false; c.gone = "dead end"; return; } // a dead end: culled
            c.road = next[std::uniform_int_distribution<std::size_t>(0, next.size() - 1)(rng_)];
            c.distance = over;
            // HOST: the port drives lane 0 of every road, so where a road of several lanes meets one of another lane count
            // or width (DownTown road 215 -> 86: 6.0 m) the lane centre steps sideways. The car keeps its sideways place
            // at the join and merges onto the new lane at 2 m/s (TU3 changes lanes along a curve, Vehicle::
            // UpdateOnLaneChangeTargetTransform 82C3F0C8, and maps lanes through the SuperRoad; neither is ported).
            const std::array<float, 3> before{c.vehicle.world[12], c.vehicle.world[13], c.vehicle.world[14]};
            c.shift = 0.f;
            place_vehicle(c);
            const auto& placed = c.vehicle.world;
            c.shift = std::clamp((before[0] - placed[12]) * placed[0] + (before[2] - placed[14]) * placed[2], -8.f, 8.f);
        }
        if (c.shift != 0.f) { const float merge = 2.f * dt; c.shift -= std::clamp(c.shift, -merge, merge); }
        place_vehicle(c);
    }
    void place_vehicle(CarSlot& c) {
        const auto& road = roads_->roads[c.road];
        const auto [p, forward] = road.at(c.distance);
        std::array<float, 3> left{forward[2], 0.f, -forward[0]}; // up x forward (+X is the vehicle's left)
        const float n = std::sqrt(left[0] * left[0] + left[2] * left[2]);
        if (n > 0.f) { left[0] /= n; left[2] /= n; }
        const std::array<float, 3> up{forward[1] * left[2] - forward[2] * left[1], forward[2] * left[0] - forward[0] * left[2],
                                      forward[0] * left[1] - forward[1] * left[0]}; // forward x left
        // Lane 0: Road::EvaluateWidthDistance 82E139C8 w = (2 lane + 1) / (2 numLanes), Segment::EvaluateTransform 82E13E80
        // offsets the curve by (w - 0.5) of the width (sign INFERRED); every University road has one lane, so the centre line.
        const float lanes = static_cast<float>(std::max(1, road.lanes)), lane = (1.f / (2.f * lanes) - 0.5f) * lanes * road.lane_width;
        const float aside = c.shift - lane; // along the vehicle's left
        c.vehicle.world = {left[0], left[1], left[2], 0, up[0], up[1], up[2], 0, forward[0], forward[1], forward[2], 0,
                           p[0] + left[0] * aside, p[1], p[2] + left[2] * aside, 1};
    }

    void ride(AiSlot& a, float blend) {
        // Retail riding is BTREE_RIDING (graph); stand-ins: the neutral ride leaf, or the retail switch-riding leaf while the line's
        // board is flagged reversed (flag 0x01; 18_R0_EXTRACTION_RESULTS.md §3: R_SWITCH_RIDE_N_0_N exists in OnBoard.abin).
        // Switch / fakie stretches: the graph (B_SWITCH once, then mirrored riding; npc_graph_smoke) unless leader_switch=clip.
        if (graph_ready(a) && !(a.switch_stance && diag_.leader_switch_clip) && a.actor.clip) { // ground riding is the stock graph pose
            a.actor.set_external(*skater_bank_, a.graph->locals(), blend);
            a.move = Move::ride;
            return;
        }
        const char* leaf = a.switch_stance && diag_.leader_switch_clip && skater_bank_->has_clip("R_SWITCH_RIDE_N_0_N") ? "R_SWITCH_RIDE_N_0_N" : "R_IDLE_RIDE_N_0_CYC";
        a.actor.play(*skater_bank_, leaf, uniform(0.f, 1.f), true, false, blend);
        a.move = Move::ride;
    }
    // Seconds of air after node k (the first airborne node within a second, to the next ground node).
    static float air_after(const AiPath& path, std::size_t k) {
        std::size_t j = k;
        while (j + 1 < path.nodes.size() && !(path.nodes[j].flags & 4) && path.time[j] - path.time[k] < 1.f) ++j;
        if (!(path.nodes[j].flags & 4)) return 0.f;
        const float start = path.time[j];
        while (j + 1 < path.nodes.size() && (path.nodes[j + 1].flags & 4)) ++j;
        return path.time[std::min(j + 1, path.nodes.size() - 1)] - start;
    }
    // A trick event on the line (event 1; PathController GenerateTrickIntents 8246A2E0 fires them from the line).
    void ai_trick(AiSlot& a, std::size_t k) {
        const auto& n = a.line->nodes[k];
        const bool nollie = (n.trick_variant & 0x80) != 0;
        const bool swap = !a.leader || (a.rider > 0 && swap_tricks_); // (TrickSwapMode; a challenge's lines keep the recorded tricks unless its round says so)
        // A new StartTrick ends a held grind / slide / manual whose own EndTrick the recording does not carry (a node holds one event:
        // 921 of the 1835 held tricks of University's ambient lines have no EndTrick before the next StartTrick or the line's end), but
        // a pop does not end the grind: that lasts until it has left the rail (graph_locomotion).
        a.manual = 0.f; // a new StartTrick replaces the manual state (+832)
        if (graph_ready(a)) {
            if (n.trick_class != 1 && n.trick_class != 2) a.grind_name.clear();
            if (!a.slide_pending) { a.slide_intents.clear(); a.pulse_intents.clear(); a.held_timer = -1.f; }
            if (a.move == Move::trick_into || a.move == Move::trick_cycle) ai_end_trick(a, k);
            a.running = {n.trick_class, k};
            if (npc_graph::holds_buttons(n.trick_class, a.grabs)) a.running.buttons = buttons_of(a, n.trick).list;
        }
        if ((n.trick_class == 1 || n.trick_class == 2) && graph_ready(a) && !(a.switch_stance && diag_.leader_switch_clip)) {
            // Retail: GenerateTrickIntents -> StartAerialTrick writes the flick for one tick and the Action/Motion graphs play the pop, air
            // and landing (npc_graph_smoke: B_OLLIE_G -> B_OLLIE_A -> B_AIR_CYC -> BLEND_LAND, B_KICKFLIP_IN_G -> ... -> OUT1).
            const auto pop = recorded_pop(*a.line, k, scorables_);
            if (!pop && scorables_.contains(n.trick)) return; // the double flip that the pop before it turns into
            std::string gesture = pop ? scorables_.at(pop->flick).name : std::string();
            if (pop && !swap) {
                a.running.buttons = buttons_of(a, pop->trick).list; // (a late flip's: the flick again, in the air)
                if (pop->trick != pop->flick && pop->flick != kOllie) a.running.becomes = scorables_.at(pop->trick).name;
            }
            if (swap) {
                // Ambient TrickSwapMode RandomSwap (WeightGroup::GetRandomTrick 8245FE58): a recorded flip is redrawn at random (HOST:
                // uniformly; the ai_skater_profiles weights are not read), an ollie stays the ollie / nollie.
                const auto& flips = npc_graph::flip_gestures(nollie);
                if (n.trick_class == 2) gesture = flips[std::uniform_int_distribution<std::size_t>(0, flips.size() - 1)(rng_)];
                else if (gesture.empty()) gesture = nollie ? "Nollie" : "Ollie";
            }
            if (!gesture.empty()) {
                a.gesture = gesture;
                a.trick_height = 1.f; // retail: GestureSpeed = TrickHeight = 1.0 for every pop (doc 25 sec. 1); the pose height comes from the line
                a.trick_pulse = a.trick_active = true;
                a.trick_seen_air = false;
                ++ai_pops_;
                if (a.leader) std::cout << "MISSION_LEADER graph trick " << gesture << " at frame " << frame_ << " (height " << a.trick_height << ")" << '\n';
                else if (!diag_.freeze.empty()) std::cout << "LIVING_WORLD_DIAG AI graph trick " << gesture << " at frame " << frame_ << '\n';
                return;
            }
        }
        if (a.leader && n.trick_class != 1 && n.trick_class != 2) {
            const auto nm = scorables_.find(n.trick);
            std::cout << "MISSION_LEADER trick class " << int(n.trick_class) << " variant " << int(n.trick_variant) << ' '
                      << (nm != scorables_.end() ? nm->second.name : std::to_string(n.trick)) << " at frame " << frame_ << '\n';
        }
        if (graph_ready(a) && n.trick_class != 5 && npc_graph::holds_buttons(n.trick_class, true)) return; // the graph plays it from its buttons
        if (n.trick_class == 1 || n.trick_class == 2) {
            // The pop. Ambient TrickSwapMode RandomSwap (WeightGroup::GetRandomTrick 8245FE58): flips are redrawn at random
            // (HOST: uniformly; the ai_skater_profiles weights are not read); ollies keep the ollie / nollie.
            const auto& flips = nollie ? nollie_flips_ : flips_;
            std::string base = n.trick_class == 2 && !flips.empty() ? flips[std::uniform_int_distribution<std::size_t>(0, flips.size() - 1)(rng_)]
                                                                     : nollie && !nollie_.empty() ? nollie_ : ollie_;
            // The challenge leader keeps the recorded trick. Clip base from the scorable name (INFERRED from the bank's naming): n_ -> N_, underscores
            // dropped, upper case, then the bank's _IN / _D variants.
            if (!swap) if (const auto i = scorables_.find(n.trick); i != scorables_.end()) {
                std::string name = i->second.name, prefix;
                if (name.rfind("n_", 0) == 0 && name != "n_ollie") { prefix = "N_"; name = name.substr(2); }
                std::string up;
                for (char c : name) if (c != '_') up.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
                const auto has_pop = [&](const std::string& b) {
                    for (const char* part : {"_LOW_G", "_LOW_A", "_HIGH_G", "_HIGH_A"}) if (!skater_bank_->has_clip(b + part)) return false;
                    return true;
                };
                for (const char* suffix : {"", "_IN", "_D"})
                    if (has_pop(prefix + up + suffix)) { base = prefix + up + suffix; ++leader_exact_pops_; break; }
            }
            if (base.empty()) return;
            a.trick = base + (air_after(*a.line, k) > policy_.high_air ? "_HIGH" : "_LOW");
            a.actor.play(*skater_bank_, a.trick + "_G", 0.f, false, false, policy_.ai_blend);
            a.move = Move::pop;
            ++ai_pops_;
            if (!diag_.freeze.empty() || a.leader) std::cout << (a.leader ? "MISSION_LEADER pop " : "LIVING_WORLD_DIAG AI pop ") << a.trick << " at frame " << frame_ << " (line trick class " << int(n.trick_class) << ", air " << air_after(*a.line, k) << " s)\n";
        } else if ((n.trick_class == 9 || n.trick_class == 11) && graph_ready(a) && graph_slide_intents(a, n)) {
            if (a.leader) std::cout << "MISSION_LEADER graph slide/revert " << scorables_.at(n.trick).name << " at frame " << frame_ << '\n';
        } else if (n.trick_class == 4) {
            // RECOVERED TU3 scorable intents: class-4 entries in db.big scoring_trick. The clip names below are
            // the leaf clips referenced by the retail OnBoard phase-blend trees (HOST evaluates the tree's
            // neutral upright branch; exact graph posture/tweak evaluation remains open).
            static constexpr std::array<std::array<const char*, 3>, 7> air_grabs{{
                {{"GR_GRAB_N_BS_0_INTO", "GR_GRAB_N_BS_0_CYC", "GR_GRAB_N_BS_0_OUT"}},
                {{"GR_GRAB_N_FS_0_INTO", "GR_GRAB_N_FS_0_CYC", "GR_GRAB_N_FS_0_OUT"}},
                {{"GR_MUTEGRAB_N_0_INTO", "GR_MUTEGRAB_N_0_CYC", "GR_MUTEGRAB_N_0_OUT"}},
                {{"GR_NOSEGRAB_N_BS_0_INTO", "GR_NOSEGRAB_N_BS_0_CYC", "GR_NOSEGRAB_N_BS_0_OUT"}},
                {{"GR_TAILGRAB_N_BS_0_INTO", "GR_TAILGRAB_N_BS_0_CYC", "GR_TAILGRAB_N_BS_0_OUT"}},
                {{"GR_STALEGRAB_N_0_INTO", "GR_STALEGRAB_N_0_CYC", "GR_STALEGRAB_N_0_OUT"}},
                {{"GR_SEATBELTGRAB_N_0_INTO", "GR_SEATBELTGRAB_N_0_CYC", "GR_SEATBELTGRAB_N_0_OUT"}}
            }};
            const bool ground_grab = (n.trick_variant & 0x7F) == 127;
            const auto kind = static_cast<std::size_t>(n.trick_variant & 0x7F);
            const std::array<const char*, 3> ground{"GR_GROUND_N_BS_0_INTO", "GR_GROUND_N_BS_0_CYC", "GR_GROUND_N_BS_0_OUT"};
            const auto& clips = ground_grab ? ground : (kind < air_grabs.size() ? air_grabs[kind] : ground);
            if ((ground_grab || kind < air_grabs.size()) && skater_bank_->has_clip(clips[0]) &&
                skater_bank_->has_clip(clips[1]) && skater_bank_->has_clip(clips[2])) {
                a.actor.play(*skater_bank_, clips[0], 0.f, false, false, policy_.ai_blend);
                a.trick_cycle = clips[1];
                a.trick_out = clips[2];
                a.move = Move::trick_into;
            }
        } else if (n.trick_class == 8 && graph_ready(a)) {
            // ==== career story ==== (user 2026-11-17: "Reda's nose manual near the end is still really broken") the manual: state 8 holds
            // Manual = +836 every update until the line's EndTrick (GeneratePerFrameTrickIntents 824696B8, doc 26 sec. 3); the value is
            // AI::CalculateManualIntentValue 82469338 (ai_skater default 742E1EE3337D654E = 0.5). The stock graph reads Manual > 0 as the
            // nose manual and < 0 as the tail manual (MotionGraphIncludes/ground.xml Turning.Manual). INFERRED: the sign from the name.
            a.manual = manual_value(n);
            if (a.leader) std::cout << "MISSION_LEADER graph manual " << (a.manual > 0.f ? "nose" : "tail") << " (Manual " << a.manual << ") at frame " << frame_ << '\n';
        } else if (n.trick_class == 5 && graph_ready(a) && graph_grind_start(a, n)) {
            if (a.leader) std::cout << "MISSION_LEADER graph grind " << a.grind_name << " at frame " << frame_ << '\n';
        } else if (a.leader && n.trick_class == 5) {
            // RECOVERED class-5 names from the TU3 scorable table; these are clip leaves of retail grind trees.
            // The bridge replays the name on the kinematic route; grind-contact graph selection is not ported.
            const auto found = scorables_.find(n.trick);
            if (found == scorables_.end()) return;
            const auto& name = found->second.name;
            const char* clip = name == "bs_50_50" ? "G_5050_FS_HI_0_CYC" :
                               name == "bs_nosegrind" ? "G_NGRIND_BS_HI_0_CYC" :
                               name == "bs_5_o" ? "G_50_BS_HI_0_CYC" :
                               name == "fs_crook" ? "G_CROOKS_FS_HI_0_CYC" : nullptr;
            if (clip && skater_bank_->has_clip(clip)) { a.actor.play(*skater_bank_, clip, 0.f, true, false, policy_.ai_blend); a.move = Move::grind; }
        } else if (a.leader && n.trick_class == 9) {
            // FS powerslide: use the neutral low-speed leaf of SL_FS; retail's Decel/twist/out selection is not evaluated.
            if (skater_bank_->has_clip("R_SLIDE_FS_LSP_INTO") && skater_bank_->has_clip("R_SLIDE_FS_LSP_CYC") &&
                skater_bank_->has_clip("R_SLIDE_FS_LSP_OUT_000")) {
                a.actor.play(*skater_bank_, "R_SLIDE_FS_LSP_INTO", 0.f, false, false, policy_.ai_blend);
                a.trick_cycle = "R_SLIDE_FS_LSP_CYC"; a.trick_out = "R_SLIDE_FS_LSP_OUT_000"; a.move = Move::trick_into;
            }
        } else if (a.leader && n.trick_class == 11 && n.trick == 4) {
            // RECOVERED FS revert upright DISTTOCOG leaf (B_FS_REVERT); crouch-height graph selection is not ported.
            if (skater_bank_->has_clip("R_TURN_180SLIDE_FS_N_0_N")) {
                a.actor.play(*skater_bank_, "R_TURN_180SLIDE_FS_N_0_N", 0.f, false, false, policy_.ai_blend);
                a.move = Move::revert;
            }
        }
    }
    static Mat4 rotation_only(Mat4 m) { m[12] = m[13] = m[14] = 0.f; return m; }
    static Mat4 transposed_rotation(const Mat4& m) {
        Mat4 t = m;
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) t[c * 4 + r] = m[r * 4 + c];
        t[12] = t[13] = t[14] = 0.f; t[3] = t[7] = t[11] = 0.f; t[15] = 1.f;
        return t;
    }
    // board_gap=1: how far the drawn board is turned from the pose's own deck, by graph tree.
    void note_board_gap(const AiSlot& a, const Mat4& clip_board, const Mat4& drawn) const {
        if (!diag_.board_gap || !a.board_rest) return;
        float trace = 0.f;
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) trace += clip_board[c * 4 + r] * drawn[c * 4 + r];
        const float degrees = std::acos(std::clamp((trace - 1.f) * 0.5f, -1.f, 1.f)) * 57.29578f;
        auto& gap = leader_board_gap_[a.graph && graph_ready(a) ? a.graph->tree_name() : std::string("(clip)")];
        gap[0] += 1.f; gap[1] += degrees; gap[2] = std::max(gap[2], degrees);
        if (++leader_board_gap_samples_ % 900 == 0) {
            std::cout << "MISSION_LEADER board gap (degrees between the drawn board and the pose's deck; tree: samples mean max):";
            for (const auto& [tree, g] : leader_board_gap_) std::cout << ' ' << tree << ": " << static_cast<int>(g[0]) << ' ' << g[1] / g[0] << ' ' << g[2] << ';';
            std::cout << std::endl;
        }
    }
    // The leader's leg and deck joints and the deck joint's axes, from the bank's riding pose (R_IDLE_RIDE_N_0_CYC, the
    // first frame); false when the bank has no such joints.
    bool leader_feet_rig() const {
        if (leader_feet_rig_) return leader_feet_rig_->valid();
        npc_feet::Rig rig;
        if (skater_bank_ && skater_bank_->has_clip("R_IDLE_RIDE_N_0_CYC")) {
            rig.deck = bone_index(*skater_bank_, "SKATEBOARD_ROOT");
            rig.left = {bone_index(*skater_bank_, "LeftUpLeg"), bone_index(*skater_bank_, "LeftLeg"), bone_index(*skater_bank_, "LeftFoot")};
            rig.right = {bone_index(*skater_bank_, "RightUpLeg"), bone_index(*skater_bank_, "RightLeg"), bone_index(*skater_bank_, "RightFoot")};
            if (rig.deck >= 0) {
                const auto riding = skater_bank_->globals(skater_bank_->sample(skater_bank_->clip("R_IDLE_RIDE_N_0_CYC"), 0.f, false, false));
                leader_rest_deck_ = riding[static_cast<std::size_t>(rig.deck)];
                npc_feet::deck_axes(rig, leader_rest_deck_);
            }
            const auto& parents = skater_bank_->parents();
            const auto chain = [&](const npc_feet::Leg& leg) {
                return leg.thigh >= 0 && leg.shin >= 0 && leg.foot >= 0 && parents[static_cast<std::size_t>(leg.shin)] == leg.thigh && parents[static_cast<std::size_t>(leg.foot)] == leg.shin;
            };
            if (!chain(rig.left) || !chain(rig.right)) rig.left.foot = rig.right.foot = -1; // not a thigh / shin / foot chain: no planting
        }
        std::cout << "MISSION_LEADER feet rig: deck joint " << rig.deck << ", legs " << rig.left.thigh << '/' << rig.left.shin << '/' << rig.left.foot << " and "
                  << rig.right.thigh << '/' << rig.right.shin << '/' << rig.right.foot << ", deck axes long " << rig.axis[0] << " wide " << rig.axis[1] << " up " << rig.axis[2]
                  << (rig.valid() ? "" : " (NOT usable: the feet stay on the pose's deck)") << std::endl;
        leader_feet_rig_ = rig;
        return rig.valid();
    }
    // `rest_board`: the deck of the bank's riding pose on the skater's root as it stands (null: the live pose's deck).
    static void leader_board(const AiSlot& a, std::vector<Mat4>& board, const Mat4* rest_board, std::size_t long_axis = 2, bool air_board_from_pose = false) {
        if (a.physical_deck && !board.empty()) { // ==== career story ==== the physical leader: the simulated deck, the trucks and wheels with it
            const Mat4 inv0 = [&] { Mat4 t = transposed_rotation(board[0]); for (int r = 0; r < 3; ++r) t[12 + r] = -(t[r] * board[0][12] + t[4 + r] * board[0][13] + t[8 + r] * board[0][14]); return t; }();
            const Mat4 delta = render::multiply(*a.physical_deck, inv0);
            for (auto& m : board) m = render::multiply(delta, m);
            return;
        }
        if (!a.board_rest && a.move == Move::ride && a.regular_stance && a.air_board_q && !a.airborne) {
            // The deck's rotation in the recorded board frame, taken once while riding regular on the ground. From the bank's
            // riding pose: the live pose's deck is leaning, pushing or blending at that tick, and the lean it had then stayed
            // in the drawn deck for the whole challenge (5 degrees on Shingo's Turn, board_gap=1).
            const Mat4 board_frame = rotation_only(pose_matrix(*a.air_board_q, {0.f, 0.f, 0.f}));
            a.board_rest = render::multiply(transposed_rotation(board_frame), rotation_only(rest_board ? *rest_board : board[0]));
        }
        if (!a.air_board_q || !a.board_rest) return;
        // ==== career story ==== in the air the board is the animation's: retail places an airborne skater's board on the
        // animation's board part (the hook target, SkeletonRootFrames::animated_board_target 82BDDA5C; the player's port does
        // the same), so a flip spins the board the way the body's flip clip does. Drawn from the record the board spun its own
        // way under a body doing another (Shingo's Turn and the 1-Up: 60 to 110 degrees apart through the flips, 75 on vert
        // airs, board_gap=1). The graph's flip trees run INTO / OUT now, so the catch completes (the 2026-11-03 "dark catch"
        // was the clip bridge's time-fitted pop clips). leader_air_board=record restores the recorded spin.
        if (a.airborne && air_board_from_pose) return;
        Mat4 pose = render::multiply(rotation_only(pose_matrix(*a.air_board_q, {0.f, 0.f, 0.f})), *a.board_rest);
        pose[12] = board[0][12]; pose[13] = board[0][13]; pose[14] = board[0][14];
        if (a.board_pos) { pose[12] = (*a.board_pos)[0]; pose[13] = (*a.board_pos)[1]; pose[14] = (*a.board_pos)[2]; } // the board is where the line has it
        // On the ground, of the drawn deck and the same deck turned half round about its up axis, the one nearer the pose's
        // own deck: a rider who rides switch / fakie (B_SWITCH, mongo pushes) has the recorded deck pointing against the
        // pose's (1-Up, board_gap=1: 180 degrees for a third of the ride), and the feet would be carried round to the other
        // ends. Retail's effective deck is the deck turned half round the same way (82453A58: X / Z negated on flag 0x01).
        // In the air the choice of the last ground tick is kept: the recorded spin is the trick, and the flip clip's own deck
        // spins with it from the same start.
        if (!a.airborne) {
            float along = 0.f;
            for (std::size_t r = 0; r < 3; ++r) along += pose[long_axis * 4 + r] * board[0][long_axis * 4 + r];
            a.board_half = along < 0.f;
        }
        if (a.board_half) {
            const std::size_t wide = long_axis == 2 ? 0 : long_axis == 0 ? 2 : 0;
            for (std::size_t r = 0; r < 3; ++r) { pose[long_axis * 4 + r] = -pose[long_axis * 4 + r]; pose[wide * 4 + r] = -pose[wide * 4 + r]; }
        }
        for (auto& m : board) m = pose;
    }
    const npc_graph::TrickButtons& buttons_of(const AiSlot& a, int trick) {
        const auto [at, fresh] = trick_buttons_.try_emplace(trick);
        if (fresh) if (const auto s = scorables_.find(trick); s != scorables_.end()) at->second = npc_graph::trick_buttons(a.graph->collections(), s->second.name);
        return at->second;
    }
    // GeneratePerFrameTrickIntents 824696B8 (+799): a trick whose record says so starts some ticks before its node, one at a time.
    // HOST: not a grind with a hand, its rail comes with its node here.
    void start_early(AiSlot& a) {
        if (!graph_ready(a) || a.pinned || a.running.early) return;
        const auto& nodes = a.line->nodes;
        for (std::size_t j = a.node + 1; j < nodes.size() && a.line->time[j] - a.seconds < 1.f; ++j) {
            if (nodes[j].event != 1) continue;
            if (nodes[j].trick_class == 5 || (a.line->time[j] - a.seconds) * 60.f >= static_cast<float>(buttons_of(a, nodes[j].trick).lead)) return;
            ai_trick(a, j);
            a.running.early = true;
            return;
        }
    }
    // Class 9 powerslide / class 11 revert (stock graph, npc_graph_smoke "revert intent" / "slide held"): fspowerslide holds Sliding +
    // RightSlide with a one-tick RightSlideStart (SL_FS_INTO -> SL_FS_OUT), fsrevert holds SlideFs180 for ~0.5 s (B_FS_REVERT; held longer it
    // re-enters). Only the FS variants seen in the retail lines are mapped; BS names fall back to the clip bridge.
    bool graph_slide_intents(AiSlot& a, const AiPathNode& n) {
        const auto nm = scorables_.find(n.trick);
        if (nm == scorables_.end()) return false;
        a.slide_intents.clear();
        a.pulse_intents.clear();
        // Retail powerslide intents (doc 26 sec. 5): LeftSlide = -0.42 AND RightSlide = +0.42 together, no Sliding, a one-tick Start pulse. Retail picks the Start
        // side from the sign of its steering error; the kinematic leader takes it from the recorded FS / BS name instead (HOST).
        // Harness: the Start side picks FS / BS through the actor's absolute mirrored state (mirrored: Left = SL_FS, un-mirrored: Left = SL_BS).
        const bool mirrored = a.graph->mirrored();
        const bool fs_slide = nm->second.name == "fspowerslide", bs_slide = nm->second.name == "bspowerslide";
        const bool fs_revert = nm->second.name == "fsrevert", bs_revert = nm->second.name == "bsrevert";
        a.slide_trick_pulse = false;
        if (fs_slide || bs_slide) {
            a.slide_intents = {{"LeftSlide", -0.42f}, {"RightSlide", 0.42f}};
            a.slide_left_start = fs_slide == mirrored;
            a.slide_hold = 0.8f; a.slide_pulse = true; // PROVISIONAL hold (the retail line ends the slide with event 2 / path deviation)
        } else if (fs_revert || bs_revert) { // StartRevertTrick 8246A1E8: Trick plus SlideFs180 (scorable 4) or SlideBs180 (5), by the name alone
            a.slide_intents = {{fs_revert ? "SlideFs180" : "SlideBs180", 1.f}};
            a.slide_hold = 0.5f; a.slide_pulse = false; a.slide_trick_pulse = true; // B_FS_REVERT plays ~0.5 s; longer re-enters
        } else return false;
        a.slide_pending = true;
        return true;
    }
    // Class 5: the stock motion graph enters Grinding when the filtered physical state is grind and IsGrinding grindName matches (MotionGraph
    // OnBoard.Grinding.<NAME>, MotionGraphIncludes/Grinds/Grinds.xml). The grind names are the scorable names upper-cased (bs_50_50 -> BS_50_50),
    // without the hand on the board (fs_salad_nosegrab): that comes from the trick's buttons.
    bool graph_grind_start(AiSlot& a, const AiPathNode& n) {
        const auto nm = scorables_.find(n.trick);
        if (nm == scorables_.end()) return false;
        std::string up;
        for (char c : nm->second.name) up.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
        for (const std::string_view hand : {"_BSGRAB", "_FSGRAB", "_NOSEGRAB", "_TAILGRAB", "_NOSE", "_TAIL", "_DOUBLE"})
            if (up.ends_with(hand)) { up.resize(up.size() - hand.size()); break; }
        a.grind_name = up;
        return true;
    }
    // The recorded deck's +Z (previous update) against the node's horizontal velocity; keeps the last answer when the two are not clearly opposed or aligned
    // (slow, a turn, a board mid-rotation).
    static bool geometric_fakie(const AiSlot& a, const AiPathNode& n) {
        const float vx = n.velocity[0], vz = n.velocity[2], zx = a.raw_forward[0], zz = a.raw_forward[1];
        const float v = std::hypot(vx, vz), z = std::hypot(zx, zz);
        if (v < 0.005f || z < 0.2f) return a.geo_fakie; // 0.005 m per line frame = 0.3 m/s
        const float cosine = (vx * zx + vz * zz) / (v * z);
        if (cosine < -0.5f) return true;
        if (cosine > 0.5f) return false;
        return a.geo_fakie;
    }
    // AI::CalculateManualIntentValue 82469338: 0.5 (ai_skater default), nose manual positive (the graph's NoseManual needs Manual > 0).
    float manual_value(const AiPathNode& n) const {
        const auto nm = scorables_.find(n.trick);
        const bool nose = nm != scorables_.end() && nm->second.name.find("nose") != std::string::npos;
        return nose ? 0.5f : -0.5f;
    }
    void ai_end_trick(AiSlot& a, std::size_t) {
        a.running = {};
        if (a.manual != 0.f) { a.manual = 0.f; return; }
        if (!a.grind_name.empty()) { a.grind_name.clear(); return; }
        if (!a.slide_intents.empty() && !a.slide_pending) { a.slide_intents.clear(); a.pulse_intents.clear(); a.held_timer = -1.f; return; }
        if (a.move == Move::trick_into || a.move == Move::trick_cycle) {
            if (!a.trick_out.empty() && skater_bank_->has_clip(a.trick_out)) {
                a.actor.play(*skater_bank_, a.trick_out, 0.f, false, false, policy_.ai_blend);
                a.move = Move::trick_out;
            }
        } else if (a.move == Move::grind || a.move == Move::slide) ride(a, policy_.ride_blend);
    }
    // Clips from the line: the pop's ground half then air half, held to the landing; a grab cycle in the air; pushing
    // strokes when the line speeds up (PathController::Update 8246FA30's push rule), else riding.
    // The stock-graph pose of one AI skater (npc_graph_skater.hpp): the graph assets are loaded once, each skater runs its own driver
    // (retail: every AI skater is an actor of its own on the shared Action / Motion graphs). Diagnostics leader_graph=off turns it
    // off for every skater, ai_graph=off for the ambient ones only (they keep the clip state machine).
    void ensure_graph(AiSlot& a) {
        if (a.graph || a.graph_failed || graph_failed_ || !diag_.leader_graph || (!a.leader && !diag_.ai_graph) || graph_assets_.empty() || graph_data_.empty()) return;
        std::string why;
        if (!graph_shared_) {
            if (graph_preload_.valid()) { const auto& [assets, failed] = graph_preload_.get(); graph_shared_ = assets; why = failed; } // ==== performance ====
            else graph_shared_ = npc_graph::GraphAssets::load(graph_root(), graph_data_, why);
            if (!graph_shared_) { graph_failed_ = true; std::cout << "LIVING_WORLD AI skater graph pose unavailable: " << why << '\n'; return; }
        }
        a.graph = take_driver(regular_for(a), a.leader, why);
        if (!a.graph) { a.graph_failed = true; std::cout << (a.leader ? "MISSION_LEADER" : "LIVING_WORLD AI skater") << " graph pose unavailable: " << why << '\n'; }
        else if (a.leader) std::cout << "MISSION_LEADER graph pose: stock Action/Motion graphs drive ground riding (leader_graph=off disables)" << '\n';
        else if (!std::exchange(ai_graph_logged_, true))
            std::cout << "LIVING_WORLD AI skaters: stock Action/Motion graphs drive each skater's pose (" << a.model.stem().string() << ' ' << (regular_for(a) ? "regular" : "goofy")
                      << "; ai_graph=off keeps the clip state machine)\n";
    }
    bool leader_is_regular() const { return diag_.leader_regular && leader_regular_data_; }
    // The natural stance (GetCACSettings 82590B50: the character record's regular byte): the leader's, else the roster row of the
    // skater's model (set_skater_stances); PROVISIONAL regular for a model without one (the ambient ai_skater_NN recipes).
    bool regular_for(const AiSlot& a) const {
        if (a.leader && a.rider == 0) return leader_is_regular();
        const auto found = stances_.find(a.model.stem().string());
        return found == stances_.end() ? true : found->second;
    }
    bool graph_ready(const AiSlot& a) const { return a.graph && !a.graph_failed && !a.graph->locals().empty() && skater_bank_ && a.graph->locals().size() == skater_bank_->bone_names().size(); }
    // A newly placed ambient skater: the graph controller state of its previous life is dropped.
    static void reset_graph_state(AiSlot& a) {
        a.gesture.clear();
        a.trick_pulse = a.trick_active = a.trick_seen_air = false;
        a.foot_flip = false;
        a.foot_flip_cooldown = 0.f;
        a.running = {};
        a.slide_intents.clear();
        a.pulse_intents.clear();
        a.grind_name.clear();
        a.manual = 0.f;
        a.held_timer = -1.f;
        a.slide_pending = a.slide_pulse = a.slide_trick_pulse = false;
        a.sig.clear();
        a.graph_accum = 0.f;
        a.graph_pushing = false;
        a.raw_forward = {0.f, 1.f};
        a.deck_turn = a.skel_valid = a.geo_fakie = a.switch_stance = a.root_backward = a.body_valid = false;
        a.air_board_q.reset();
        a.board_rest.reset();
        a.root_anchor_valid = false;
        a.board_pos.reset();
    }
    // A new actor's graph: nothing of the old one goes on, what it held neither.
    void fresh_graph(AiSlot& a) {
        if (!a.graph) return;
        const bool foot = a.foot_flip;
        reset_graph_state(a);
        a.graph.reset();
        a.graph_failed = false;
        ensure_graph(a);
        a.foot_flip = foot;
    }
    static bool wiped_out(const AiSlot& a) { return a.graph->tree_name().starts_with("B_WIPEOUT"); } // its graph has given it up (wipeout.xml)
    // Ground riding from the stock graphs. The line supplies what the retail PathController turns into intents (research 03 F-R02..R07):
    // push when the recorded speed 30 frames ahead is above the current one, brake when it is below, turn from the heading error to
    // a look-ahead node (npc_intents.hpp). PROVISIONAL: the +-3 % push / brake dead band (the inner thresholds of GeneratePushIntents
    // 8246B4C8 / GenerateBrakeIntents 8246B810 are not recovered), the 15-frame steering look-ahead and the sign of the heading error.
    // The graph ticks at 60 Hz.
    void graph_locomotion(AiSlot& a, std::size_t i, bool air) {
        const auto& nodes = a.line->nodes;
        auto ahead = [&](unsigned frames) { std::size_t j = i; unsigned n = 0; while (j + 1 < nodes.size() && n < frames) n += nodes[++j].frames; return j; };
        const std::size_t js = ahead(policy_.push_lookahead), jt = ahead(15);
        const auto& n = nodes[i];
        const float rate = rate_of(a);
        const float v = 60.f * std::hypot(n.velocity[0], n.velocity[2]), desired = 60.f * std::hypot(nodes[js].velocity[0], nodes[js].velocity[2]);
        // GetPushDirection 82468FC0: the effective deck Z (deck Z negated while board_flipped), negated again while IsRidingFakie. CalculatePathDeviation
        // 8246AA00 measures the steering error from it, GeneratePushIntents tests the velocity against it.
        const float eff_sign = a.graph->board_flipped() ? -1.f : 1.f;
        const float eff_x = a.raw_forward[0] * eff_sign, eff_z = a.raw_forward[1] * eff_sign;
        const float dir_sign = a.graph->riding_fakie() ? -1.f : 1.f;
        const float push_x = eff_x * dir_sign, push_z = eff_z * dir_sign;
        float err = 0.f;
        if (v > 0.5f) {
            const float tx = nodes[jt].position[0] - n.position[0], tz = nodes[jt].position[2] - n.position[2];
            if (std::hypot(tx, tz) > 0.05f) {
                // HOST deviation from 8246AA00 (doc 33 sec. 7): retail measures from the push direction of its OWN physical deck, which answers its
                // turn intent, so the error settles. This leader's deck is the recorded one, whose per-node yaw wobble made the error (and Turn /
                // BodySpin / KickTurn) flip sign 35-48 times a minute (npc_line_replay: user-visible jitter). The travel heading is what the deck
                // settles to in retail; it flips 3-10 times a minute. The push direction still gates the push (moving_with_push_dir).
                err = std::atan2(tx, tz) - std::atan2(n.velocity[0], n.velocity[2]);
                while (err > 3.14159265f) err -= 6.2831853f;
                while (err < -3.14159265f) err += 6.2831853f;
            }
        }
        // ==== career story ==== a challenge rider's own speed: it takes up the line's, and brakes where its graph pins it
        const float along = 60.f * npc_feet::length(n.velocity), own = a.rider == 0 ? v : a.track.speed() * (along > 0.3f ? v / along : 1.f);
        npc_graph::Signals s;
        // ==== career story ==== held at the end of the route (HOST: the last node), the skater stands: no speed for the graph
        s.speed = a.rider > 0 ? own : a.leader && a.at_end ? 0.f : v * rate;
        // UpdateRidingFakie 82BB2330 reads the deck velocity against the effective deck Z; the driver applies the actor's flipped state to this sign.
        a.geo_fakie = geometric_fakie(a, n);
        s.fakie = a.geo_fakie;
        if (air && a.running.cls != 5) a.grind_name.clear(); // the pop that ends the grind has left the rail
        s.grind = a.grind_name;
        // ==== career story ==== (user play 2026-11-15, Shingo's Turn: "Reda is sliding while off his board") an off-board
        // stretch that begins right after a landing (ftl_univ_03's last path: flag 8 from 0.35 s after the touchdown, to the
        // end of the route) reached the graph inside BLEND_LAND, whose Straight state has no off-board exit: it held the
        // landing frame while the root went on along the line (session notes reda-apose-report.md; the line replay tool
        // shows BLEND_LAND / Straight on all 114 off-board ticks). HOST: the ground-riding observation goes on until the
        // graph has left the landing, then the off-board one (stand / walk / run). TU3's own switch is
        // ResolveOffBoardStatus 824712E0 (a 5-frame debounce, then ToggleOffBoardState): NOT ported.
        s.offboard = (n.flags & 8) != 0 && !(a.graph && a.graph->tree_name() == "BLEND_LAND");
        // ==== career story ==== (user play 2026-11-15: "the animations that the npc are doing"; session notes
        // npc-animation-review.md finding 1: after an off-board stretch a skater stayed in NB_STAND_0_CYC and slid along its
        // next line, through grinds and airs, as a standing figure) back on a riding node with the graph still in a no-board
        // tree: the port never writes TU3's mount (ResolveOffBoardStatus 824712E0 -> ToggleOffBoardState; NOT ported), so the
        // skater gets a new graph, which starts riding. HOST: a cut, no mount animation. So does one that its graph gave up while it rides on.
        if ((n.flags & 8) == 0 && a.graph && (a.graph->tree_name().starts_with("NB_") || wiped_out(a))) {
            fresh_graph(a);
            if (!a.graph) { ride(a, policy_.ride_blend); return; }
        }
        if (!s.grind.empty()) air = false; // a grind rides a rail: ground-side observations, grind physical state
        // GenerateSpeedIntents 8246BAA8 -> GeneratePushIntents / GenerateBrakeIntents (doc 22 sec. 10, npc_intents.hpp). `desired` is the line's speed at the
        // look-ahead node; the rubber band scales the replay rate, which scales the measured and the desired speed alike.
        npc_intents::SpeedInputs si;
        si.speed = n.velocity[0] * eff_x + n.velocity[2] * eff_z < 0.f ? -own : own;
        si.desired = a.rider > 0 ? desired * a.track.rate() : desired;
        si.follow_challenge = a.rider == 0;
        { const float dx = nodes[js].position[0] - n.position[0], dz = nodes[js].position[2] - n.position[2], run = std::hypot(dx, dz);
          si.gradient = run > 1e-4f ? (nodes[js].position[1] - n.position[1]) / run : 0.f; }
        si.heading_error = err;
        si.moving_with_push_dir = n.velocity[0] * push_x + n.velocity[2] * push_z >= 0.f;
        si.first_node = i == 0;
        // CheckForImpendingTrick 824691A0 / CheckForImpendingOffBoard 824690B0: the next event and the next off-board node within 60 frames.
        std::size_t next_event = nodes.size();
        for (std::size_t j = i + 1; j < nodes.size() && (a.line->time[j] - a.seconds) * 60.f < 60.f; ++j)
            if (nodes[j].event == 1) { next_event = j; break; }
        si.event_within_40 = next_event < nodes.size() && (a.line->time[next_event] - a.seconds) * 60.f < 40.f;
        if ((n.flags & 8) == 0)
            for (std::size_t j = i + 1; j < nodes.size() && (a.line->time[j] - a.seconds) * 60.f < 60.f; ++j)
                if (nodes[j].flags & 8) { si.offboard_within_60 = true; break; }
        const bool push = npc_intents::push_intent(si, attrs_);
        s.brake = npc_intents::brake_intent(si, attrs_);
        s.push = push;
        // Push foot (GeneratePushIntents 82469790: RightPush when two stance booleans of the skater animation component differ, else LeftPush; no alternation).
        // Harness (SMOKE_FOOT, SMOKE_MIRRORPUSH, SMOKE_GOOFY): RightPush is the regular push exactly while the actor is mirrored.
        s.push_right = a.graph->mirrored() != a.foot_flip;
        s.new_push = push; // GeneratePushIntents writes NewPush with Pushing and the foot on every call (harness: the same stroke sequence as a one-tick pulse)
        a.graph_pushing = push;
        s.turn = a.grind_name.empty() ? npc_intents::turn_intent(err, attrs_) : 0.f;
        if (air) { s.push = s.new_push = false; s.brake = 0.f; s.turn = 0.f; a.graph_pushing = false; }
        // No push / brake while a held slide or revert intent is active (telemetry graph slide: a brake intent next to Sliding / SlideFs180).
        if (s.offboard) { s.brake = 0.f; s.push = false; s.new_push = false; a.graph_pushing = false; } // walking: no push / brake intents
        // GeneratePushIntents 8246B4C8: nor in a grab, a no-comply, a hippy jump or a boneless.
        const int trick = a.running.cls;
        if (!a.slide_intents.empty() || !a.grind_name.empty() || trick == 4 || trick == 7 || trick == 10 || trick == 12) { s.brake = 0.f; s.push = false; s.new_push = false; a.graph_pushing = false; }
        // Tricks: retail writes AnticMag = 1 and AnticAngle = 0 (Ollie anticipation; pi for a nollie) every update while a pop is impending
        // (CheckForImpendingTrick: the next event within 60 frames) and the controller is not pushing, |steering error| < 45 degrees and not in a
        // manual (GeneratePerFrameTrickIntents 824696B8; doc 26 sec. 1). The same pair is used for flips and shuvits. The stock graph turns it into
        // B_ANTIC_INTO / B_ANTIC_CYC and the trick pulse then leaves through FromAntic (npc_graph_smoke SMOKE_TRICK=1).
        if (!s.push && trick != 8 && std::fabs(err) < 0.7853982f && next_event < nodes.size() && (nodes[next_event].trick_class == 1 || nodes[next_event].trick_class == 2)) {
            // AI::IsNollieType 82469048: the scorable's name starts with N / n.
            const auto nm = scorables_.find(nodes[next_event].trick);
            s.antic_mag = 1.f;
            s.antic_angle = nm != scorables_.end() && nm->second.name.starts_with('n') ? 3.14159265f : 0.f;
        }
        // GeneratePerFrameTrickIntents 824696B8: Crouch from the node's flag bit 1 while not pushing, not anticipating and in no trick state.
        s.crouch = (n.flags & 2) != 0 && !s.push && s.antic_mag <= 0.f && trick == 0;
        if (a.slide_pending && !air) { // first grounded update: the slide / revert starts now
            a.slide_pending = false;
            a.held_timer = a.slide_hold;
            if (a.slide_pulse) a.pulse_intents = {{a.slide_left_start ? "LeftSlideStart" : "RightSlideStart", 1.f}};
            // StartRevertTrick is a one-shot and state 11 writes nothing per frame (doc 26 sec. 4): Trick + SlideFs180 / SlideBs180 for one tick, no hold,
            // so pushing is not blocked after it (npc_graph_smoke SMOKE_REVERT_HOLD=0 plays the same B_*_REVERT as the 0.5 s hold).
            if (a.slide_trick_pulse) { a.pulse_intents = {{"Trick", 1.f}}; a.pulse_intents.insert(a.pulse_intents.end(), a.slide_intents.begin(), a.slide_intents.end()); a.slide_intents.clear(); a.held_timer = -1.f; }
        }
        if (a.held_timer > 0.f) { a.held_timer -= ai_dt_; if (a.held_timer <= 0.f) { a.slide_intents.clear(); a.held_timer = -1.f; } }
        s.held = a.slide_pending ? std::vector<std::pair<std::string, float>>{} : a.slide_intents;
        // ==== career story ==== Manual (GeneratePerFrameTrickIntents 824696B8, doc 26 sec. 3): in the manual itself (state 8) the held value every
        // update; while a manual node is impending (the next event within 60 frames) and the skater is in the air or landed under 5 frames ago, the
        // value already goes out, so a landing goes straight into the manual (the graph's ManualEngageTime > 0.2 s, ground.xml Turning.Manual), and
        // in the air the board is tipped for it: BoardAdjustAngle 0.257 rad (tail) / -2.677 (nose), BoardAdjustMag |Manual| (GenerateTurnIntentsAir
        // 8246B358 -> SetBoardAdjust; the Skate 2 Rust port's path_controller.rs generate_turn_intents, same engine: INFERRED equal in TU3).
        // No push / brake on the wheelie (the recording rolls).
        a.since_air = air ? 0.f : a.since_air + ai_dt_;
        float manual = a.manual;
        if (manual == 0.f && next_event < nodes.size() && nodes[next_event].trick_class == 8 && a.since_air < 5.f / 60.f) {
            manual = manual_value(nodes[next_event]);
            if (air) { s.held.push_back({"BoardAdjustAngle", manual > 0.f ? -2.677f : 0.257f}); s.held.push_back({"BoardAdjustMag", std::fabs(manual)}); }
        }
        if (manual != 0.f) {
            s.held.push_back({"Manual", manual});
            s.push = s.new_push = false; s.brake = 0.f; a.graph_pushing = false; s.antic_mag = 0.f; s.crouch = false;
        }
        a.turn = s.turn;
        s.pulses = a.pulse_intents;
        a.pulse_intents.clear();
        if (a.trick_active) {
            if (a.trick_pulse) { s.trick = a.gesture; s.trick_start = true; s.trick_height = a.trick_height; a.trick_pulse = false; }
            if (air) a.trick_seen_air = true;
            else if (a.trick_seen_air && !a.trick_pulse) a.trick_active = false; // landed
        }
        if (air) {
            std::size_t j = i;
            while (j + 1 < nodes.size() && (nodes[j].flags & 4)) ++j;
            s.air = true;
            s.time_to_land = std::max(0.f, a.line->time[j] - a.seconds);
        }
        // ==== career story ==== AI.PinAI: Actor::GenerateActionGraphIntents 82594310 leaves a pinned skater's own intents out and sets
        // ForceBrake alone, every tick: it brakes with its foot, then stands on the board with one foot down until the run starts.
        if (a.rider > 0 && a.pinned) {
            npc_graph::Signals only;
            only.speed = s.speed; only.fakie = s.fakie; only.grind = s.grind; only.offboard = s.offboard; only.air = s.air; only.time_to_land = s.time_to_land;
            only.held = {{"ForceBrake", 1.f}};
            s = std::move(only);
            a.graph_pushing = false;
            a.running = {};
        }
        a.sig = std::string(s.push ? "P" : "") + (s.brake ? "B" : "") + (s.antic_mag > 0.f ? "A" : "") + (s.trick_start ? "T" : "") + (s.air ? "^" : "") + (a.running.becomes.empty() ? "" : "H") + (s.held.empty() && a.running.buttons.empty() ? "" : "G") + (a.manual != 0.f ? "M" : "");
        a.graph_accum += ai_dt_;
        try {
            for (const auto held = s.held; a.graph_accum >= 1.f / 60.f; a.graph_accum -= 1.f / 60.f) {
                s.held = held;
                a.running.hold(s.held);
                a.graph->tick(1.f / 60.f, s);
                a.running.scored(a.graph->scored_trick());
                s.trick_start = false; s.pulses.clear();
            }
        } catch (const std::exception& e) {
            a.graph_failed = true;
            std::cout << (a.leader ? "MISSION_LEADER" : "LIVING_WORLD AI skater") << " graph pose failed, back to the clip bridge: " << e.what() << '\n';
            ride(a, policy_.ride_blend);
            return;
        }
        // The graph's own rule (GrabsTweaks: HasTweak): who lands with a tweaked grab still in hand goes down.
        if (a.rider > 0 && rider_hit && wiped_out(a)) rider_hit(a.rider);
        a.actor.set_external(*skater_bank_, a.graph->locals(), policy_.ride_blend);
        a.move = Move::ride;
    }
    // While a clip bridge plays a trick / air / grind, the graph keeps ticking silently on the matching ground / air observations so that
    // at touchdown it is already in its air state: the pose then hands over to the retail landing (BLEND_LAND -> BTREE_RIDING, npc_graph_smoke
    // "land") instead of a fixed 0.2 s crossfade into a fresh ride loop (research 19 A10 / D-10). The trick itself still uses the clip bridge.
    void graph_background(AiSlot& a, std::size_t i, bool air) {
        const auto& nodes = a.line->nodes;
        const auto& n = nodes[i];
        npc_graph::Signals s;
        s.speed = 60.f * std::hypot(n.velocity[0], n.velocity[2]) * rate_of(a);
        // ==== career story ==== while he rides over from his start slot the graph gets the speed he is shown moving at (pushes and rolling match).
        if (a.join_smooth && a.join_time >= 0.f) s.speed = std::hypot(a.velocity[0], a.velocity[2]);
        s.fakie = a.geo_fakie;
        s.air = air;
        if (air) {
            std::size_t j = i;
            while (j + 1 < nodes.size() && (nodes[j].flags & 4)) ++j;
            s.time_to_land = std::max(0.f, a.line->time[j] - a.seconds);
        }
        a.graph_accum += ai_dt_;
        try {
            while (a.graph_accum >= 1.f / 60.f) { a.graph->tick(1.f / 60.f, s); a.graph_accum -= 1.f / 60.f; }
        } catch (const std::exception& e) {
            a.graph_failed = true;
            std::cout << (a.leader ? "MISSION_LEADER" : "LIVING_WORLD AI skater") << " graph pose failed, back to the clip bridge: " << e.what() << '\n';
        }
    }
    void ai_locomotion(AiSlot& a, std::size_t i, bool air) {
        const auto& nodes = a.line->nodes;
        switch (a.move) {
        case Move::pop:
            if (a.actor.finished()) {
                a.actor.play(*skater_bank_, a.trick + "_A", 0.f, false); a.move = Move::air;
                // INFERRED: fit the air half to the line's remaining air so the catch lands on the landing node.
                // Played at 1x, a long air clip was cut mid-flip at touchdown and the ride blend read as a dark catch.
                if (a.leader) {
                    const auto& ns = a.line->nodes;
                    std::size_t j = a.node;
                    while (j + 1 < ns.size() && !(ns[j].flags & 4) && a.line->time[j] - a.seconds < 1.f) ++j;
                    while (j + 1 < ns.size() && (ns[j].flags & 4)) ++j;
                    const float left = a.line->time[j] - a.seconds;
                    const float length = ClipBank::duration(*a.actor.clip);
                    if (left > 0.05f && length > 0.f) a.actor.rate = std::clamp(length / left, 0.5f, 3.f);
                }
            }
            return;
        case Move::trick_into:
            if (a.actor.finished() && !a.trick_cycle.empty()) { a.actor.play(*skater_bank_, a.trick_cycle, 0.f, true); a.move = Move::trick_cycle; }
            return;
        case Move::trick_cycle:
            return;
        case Move::trick_out:
            if (a.actor.finished()) { a.trick_cycle.clear(); a.trick_out.clear(); if (air) a.move = Move::air; else ride(a, policy_.ride_blend); }
            return;
        case Move::grind:
        case Move::slide:
            return;
        case Move::revert:
            if (a.actor.finished()) ride(a, policy_.ride_blend);
            return;
        case Move::air:
            if (!air && (a.airborne || a.actor.finished())) ride(a, policy_.ride_blend); // landed
            return;
        default: break;
        }
        if (graph_ready(a) && !(a.switch_stance && diag_.leader_switch_clip)) { graph_locomotion(a, i, air); return; }
        if (air) return; // off a drop without a trick event: keep rolling
        std::size_t j = i;
        unsigned ahead = 0;
        while (j + 1 < nodes.size() && ahead < policy_.push_lookahead) ahead += nodes[++j].frames;
        const auto& n = nodes[i];
        const float v = 60.f * std::hypot(n.velocity[0], n.velocity[2]), desired = 60.f * std::hypot(nodes[j].velocity[0], nodes[j].velocity[2]);
        const float tx = nodes[j].position[0] - n.position[0], tz = nodes[j].position[2] - n.position[2];
        const float norm = std::hypot(tx, tz) * std::hypot(n.velocity[0], n.velocity[2]);
        const bool aligned = norm > 0.f && (tx * n.velocity[0] + tz * n.velocity[2]) / norm > std::cos(policy_.push_heading_deg * 0.017453293f);
        const bool push = v < policy_.push_ratio * desired && aligned;
        switch (a.move) {
        case Move::ride:
            if (!push) break;
            a.push_set = v > policy_.push_high_speed ? "R_PUSHHSP_LSTR_N_0_" : "R_PUSHLSP_LSTR_N_0_";
            a.actor.play(*skater_bank_, a.push_set + "INTO", 0.f, false, false, policy_.push_into_blend);
            a.move = Move::push_into;
            ++ai_pushes_;
            break;
        // The push trees' clips chain INTO -> CYC1 (the stroke) -> CYC2 (the foot swinging forward again) -> CYC1 ...
        // (B_PUSH_INTO / CYC1 / CYC2; each one's last frame is the next one's first within 3 cm, measured with
        // SKATE3_LW_CLIP_LINKS). Before 2026-11-12 this played INTO -> CYC2 -> CYC2: every stroke started 0.4 m off the pose
        // before it (the hips 0.2 m), a snap on each push.
        case Move::push_into:
            if (a.actor.finished()) { a.actor.play(*skater_bank_, a.push_set + "CYC1", 0.f, false); a.move = Move::push; a.push_stroke = true; }
            break;
        case Move::push: {
            // Leaving the push: the OUT clips start from a point of the swing (R_PUSH_<L|H>_N_OUT_BACK / MIDBACK / MIDFRONT /
            // FRONT, by where the pushing foot is). Measured against CYC2 (SKATE3_LW_CLIP_LINKS, nearest frame): the low-speed
            // swing's frame 12 of 27 is OUT_MIDBACK's first frame within 3 cm, the high-speed swing's frame 17 of 60 is
            // OUT_BACK's within 14 cm; the other variants start further from any frame (DERIVED exit points; TU3 picks the
            // variant in its push tree).
            const bool high = a.push_set.starts_with("R_PUSHHSP");
            const std::string out = high ? "R_PUSH_H_N_OUT_BACK" : "R_PUSH_L_N_OUT_MIDBACK";
            const float out_at = (high ? 17.f : 12.f) / 60.f;
            if (!a.push_stroke && !push && a.actor.time >= out_at && a.actor.time < out_at + 0.05f && skater_bank_->has_clip(out)) {
                a.actor.play(*skater_bank_, out, 0.f, false, false, 0.05f);
                a.move = Move::push_out;
                break;
            }
            if (!a.actor.finished()) break;
            if (a.push_stroke) { a.actor.play(*skater_bank_, a.push_set + "CYC2", 0.f, false); a.push_stroke = false; }
            else { a.actor.play(*skater_bank_, a.push_set + "CYC1", 0.f, false); a.push_stroke = true; } // the swing ran out: another stroke
            break;
        }
        case Move::push_out:
            if (a.actor.finished()) ride(a, policy_.ride_blend);
            break;
        default: break;
        }
    }
    // PathController::AdvanceAndBranch 8246D3C0 at the last node: FindNewPath 8246C7F8 takes the lines with a node within
    // ai_join_radius of the skater and joins the best (HOST choice: Policy::ai_join_remaining) at that node. False when there is none.
    bool join_line(AiSlot& a) {
        const auto& end = a.line->nodes.back();
        const auto& at = end.position;
        const float r = policy_.ai_join_radius, r2 = r * r;
        const auto d2 = [&](const std::array<float, 3>& p) { const float x = p[0] - at[0], y = p[1] - at[1], z = p[2] - at[2]; return x * x + y * y + z * z; };
        const AiPath* best = nullptr;
        std::size_t best_node = 0;
        float best_d2 = r2;
        for (const auto& path : lines_->paths) {
            if (path.alias == a.line->alias || !lines_->first_copy(path) || path.nodes.size() < 2) continue; // one recording is one path (824586E0)
            bool outside = false;
            for (unsigned k = 0; k < 3; ++k) outside = outside || at[k] < path.aabb_min[k] - r || at[k] > path.aabb_max[k] + r;
            if (outside || d2(path.nodes.back().position) <= r2) continue;
            bool taken = false;
            for (const auto& other : ais_) taken = taken || (other.active && other.line && other.line->alias == path.alias);
            if (taken) continue;
            for (std::size_t k = 0; k + 1 < path.nodes.size(); ++k) {
                const auto& n = path.nodes[k];
                const float d = d2(n.position);
                if (d > best_d2 || path.seconds() - path.time[k] < policy_.ai_join_remaining) continue;
                if (n.velocity[0] * end.velocity[0] + n.velocity[2] * end.velocity[2] <= 0.f) continue;
                best = &path;
                best_node = k;
                best_d2 = d;
            }
        }
        if (!best) return false;
        auto last = sample_path(*a.line, a.line->seconds());
        if (a.deck_turn) last.board = turned_180(last.board);
        const bool graph = graph_ready(a);
        a.join_q = graph ? helpers::rotation_of(a.actor.world) : last.skater; // eased from the orientation it is shown in
        a.join_p = last.position;
        a.join_time = 0.f;
        a.line = best;
        a.seconds = best->time[best_node];
        a.node = best_node;
        a.at_end = false;
        if (graph) { // as next_leader_link: the new recording is read turned 180 degrees when its deck opposes the deck being ridden
            const auto first = sample_path(*best, a.seconds);
            const Mat4 m0 = pose_matrix(last.board, {0.f, 0.f, 0.f}), m1 = pose_matrix(first.board, {0.f, 0.f, 0.f});
            a.deck_turn = m0[8] * m1[8] + m0[10] * m1[10] < 0.f;
            a.running = {}; // the held tricks of the recording it left
            a.grind_name.clear();
            a.manual = 0.f;
            a.slide_intents.clear();
            a.pulse_intents.clear();
            a.held_timer = -1.f;
            a.slide_pending = false;
        }
        ++ai_joins_;
        return true;
    }
    static std::array<float, 4> eased(const std::array<float, 4>& from, std::array<float, 4> to, float w) {
        const float sign = from[0] * to[0] + from[1] * to[1] + from[2] * to[2] + from[3] * to[3] < 0.f ? -1.f : 1.f;
        float len = 0.f;
        for (unsigned c = 0; c < 4; ++c) { to[c] = from[c] + (sign * to[c] - from[c]) * w; len += to[c] * to[c]; }
        for (auto& v : to) v /= std::sqrt(std::max(len, 1e-12f));
        return to;
    }
    static std::array<float, 4> turned_180(const std::array<float, 4>& q) { return {-q[2], q[3], q[0], -q[1]}; } // 180 degrees about local Y
    AiSlot* leader_slot() { for (auto& a : ais_) if (a.leader && a.rider == 0) return &a; return nullptr; }
    AiSlot* rider_slot(int rider) { for (auto& a : ais_) if (a.leader && a.rider == rider && rider > 0) return &a; return nullptr; }
    const AiSlot* rider_slot(int rider) const { for (const auto& a : ais_) if (a.leader && a.rider == rider && rider > 0) return &a; return nullptr; }
public:
    // ==== career story ==== the character a challenge rider is drawn as (his model's file stem: the marquee recipe name)
    std::string rider_model_name(int rider) const { const AiSlot* a = rider_slot(rider); return a && a->active ? a->model.stem().string() : std::string(); }
private:
    float rate_of(const AiSlot& a) const { return a.rider > 0 ? a.track.clock() : a.leader ? leader_rate_ : 1.f; } // how much faster than recorded it rides
    void place_leader(AiSlot& a, const AiPath& line) {
        // ==== career story ==== a leader placed again (a retry, a new challenge on the same slot) is a new actor: the graph
        // state of his last run goes (he ended it off his board, or in a trick), as an ambient skater's does when it spawns
        fresh_graph(a);
        a.line = &line;
        a.seconds = 0.f;
        a.node = 0;
        a.airborne = a.at_end = false;
        a.pinned = false;
        a.foot_flip = diag_.leader_goofy;
        a.skel_valid = false;
        a.deck_turn = false;
        a.join_time = -1.f; a.join_smooth = false; a.join_seconds = 0.f;
        a.falling.reset();
        if (!a.active) a.fade = 0.f; // a new Actor (SkaterManager::SpawnAi 82598600)
        // ==== career story ==== (user play 2026-11-16, Shingo's Turn against retail: "the start is really buggy ... in retail he
        // just starts like on his board") a challenge's skater is THERE when the challenge starts: retail shows him standing on
        // his board as the screen comes back, with no fade. The 1 s fade-in is the ambient spawn's (HOST) and left him a ghost,
        // or after a restart not drawn at all, through the countdown.
        if (a.leader) a.fade = 1.f;
        // ==== career story ==== (user play 2026-11-15: "sliding along in A pose"; seen after a retry: arms straight out through
        // the countdown) a placed skater stands on the idle ride CLIP. ride() would hand him the graph's pose, and a graph that
        // has not been evaluated yet (new, and the skater is pinned until the countdown ends) still holds its reference pose.
        // The graph's pose takes over with the first update (graph_locomotion).
        a.actor.play(*skater_bank_, "R_IDLE_RIDE_N_0_CYC", uniform(0.f, 1.f), true, false, 0.f);
        a.move = Move::ride;
        const auto sample = sample_path(*a.line, 0.f);
        a.actor.world = pose_matrix(sample.board, sample.position);
        a.active = true;
    }
    // The leader's next link (the route stands in for FindNewPath on the challenge lines), eased like a join.
    bool next_leader_link(AiSlot& a) {
        if (leader_link_ + 1 >= leader_route_.size()) return false;
        auto last = sample_path(*a.line, a.line->seconds());
        if (a.deck_turn) last.board = turned_180(last.board);
        a.join_q = a.airborne ? last.skater : last.board;
        a.join_p = last.position;
        a.join_time = 0.f;
        a.seconds -= a.line->seconds();
        a.line = leader_route_[++leader_link_];
        { const auto first = sample_path(*a.line, 0.f);
          const Mat4 m0 = pose_matrix(last.board, {0.f, 0.f, 0.f}), m1 = pose_matrix(first.board, {0.f, 0.f, 0.f});
          a.deck_turn = m0[8] * m1[8] + m0[10] * m1[10] < 0.f; } // the new link is read turned when its recorded deck opposes the deck the leader is riding
        a.node = 0;
        a.running = {};
        a.at_end = false;
        return true;
    }
    // ==== career story ==== a challenge rider's update: on along its line and onto the next one (challenge_rider.hpp), its tricks as it
    // passes their nodes.
    void ride_on(AiSlot& a, float dt, const GroundProbe& ground) {
        challenge_rider::Rider::Tick tick;
        tick.dt = dt; tick.id = a.rider; tick.started = a.started; tick.pinned = a.pinned; tick.ground = &ground;
        if (a.race_gap) tick.rate = npc_intents::adjusted_desired_speed(1.f, npc_intents::race_rubber_band(*a.race_gap, leader_follower_wiping_, attrs_), attrs_);
        for (const auto& other : ais_) if (other.active && other.rider > 0 && &other != &a) tick.others.push_back(other.track.as_other(other.rider));
        tick.others.push_back({0, skater_, skater_velocity_, std::nullopt}); // the player
        const auto deck = a.air_board_q.value_or(sample_path(*a.line, a.seconds).board); // as it was drawn last
        const auto follow = [&] {
            const bool other = a.line != a.track.line();
            if (other) { // the held tricks of the line it left
                a.line = a.track.line();
                a.running = {}; a.grind_name.clear(); a.manual = 0.f; a.slide_intents.clear(); a.pulse_intents.clear(); a.held_timer = -1.f; a.slide_pending = false;
            }
            a.seconds = a.track.seconds();
            a.node = a.track.node();
            return other;
        };
        const bool was_down = a.track.down();
        bool changed = a.track.advance(rider_lines_, tick, [&](std::size_t node) {
            follow();
            if (node > a.running.node) { // (not what it has begun early)
                if (a.line->nodes[node].event == 1) ai_trick(a, node);
                else if (a.line->nodes[node].event == 2) ai_end_trick(a, node);
            }
            if (rider_judge) rider_judge(a.rider, a.track, true, dt);
        });
        if (rider_judge) rider_judge(a.rider, a.track, false, dt);
        changed |= follow(); // (it may have thrown it off)
        // it fades out over its last second down and is there again at once (UpdateWipingOut 8246EA90, UpdateSkaterOpacity 82594488)
        if (a.track.down()) {
            a.fade = (std::min)(a.fade, a.track.down_for());
            if (!was_down) come_off(a);
        } else if (was_down) { // (TeleportToNode 8246E558: a fresh start, nothing eases over from where it lay)
            a.fade = 1.f;
            a.falling.reset();
            fresh_graph(a);
            a.skel_valid = a.body_valid = a.deck_turn = changed = false;
        }
        if (a.join_time >= 0.f) a.join_time += dt;
        if (changed) { // its place runs on without a jump: body and deck turn onto the new line (ai_join_blend)
            a.join_q = a.root_q;
            a.join_board = deck;
            a.join_time = 0.f;
            const Mat4 was = pose_matrix(deck, {0.f, 0.f, 0.f}), is = pose_matrix(sample_path(*a.line, a.seconds).board, {0.f, 0.f, 0.f});
            a.deck_turn = was[8] * is[8] + was[10] * is[10] < 0.f; // (as next_leader_link)
        }
        if (a.track.standing() && !a.at_end) ride(a, policy_.ride_blend);
        a.at_end = a.track.standing();
    }
    // Its body falls from the pose it was drawn in last.
    void come_off(AiSlot& a) {
        const auto slot = static_cast<std::size_t>(&a - ais_.data());
        if (std::hypot(a.velocity[0], a.velocity[1], a.velocity[2]) > 25.f) a.velocity = {}; // (it has just been set down here)
        std::cout << "CHALLENGE_RIDER " << a.rider << " " << a.model.stem().string() << " comes off its board at " << std::hypot(a.velocity[0], a.velocity[1], a.velocity[2]) << " m/s" << std::endl;
        if (!let_fall || slot >= ai_blend_.size() || !ai_blend_[slot].valid) return;
        a.falling = let_fall(a.actor.instance, skater_bank_->globals(a.actor.locals(*skater_bank_)), render::multiply(a.actor.world, a.actor.binding.alignment),
                             a.velocity, ai_blend_[slot].body[1], ai_blend_[slot].board[1]);
        a.fall_time = 0.f;
    }
    // Opt-in observation (Diagnostics::telemetry): one CSV row per AI update, after the pose is placed. Never changes state
    // other than the telemetry fields. Speed is the horizontal displacement over this update's dt; yaw is the world matrix's
    // +Z heading (rad, 0 = +Z); line_t is the position on the line in seconds; rate is the leader's rubber-band playback rate.
    void write_telemetry(AiSlot& a, std::size_t slot, float dt, std::uint8_t flags) {
        if (!telemetry_) {
            telemetry_ = std::make_unique<skate3::io::ofstream>(diag_.telemetry, std::ios::out | std::ios::trunc);
            if (!*telemetry_) { diag_.telemetry.clear(); return; }
            *telemetry_ << "time,frame,slot,leader,x,y,z,speed,yaw,link,node,line_t,rate,move,clip,clip_t,clip_rate,blend,airborne,flags,join_t,dt,sig\n";
        }
        static const char* const names[] = {"ride", "push_into", "push", "push_out", "pop", "air", "trick_into", "trick_cycle", "trick_out", "grind", "slide", "revert"};
        const auto& w = a.actor.world;
        float speed = 0.f;
        if (a.tele_has && dt > 0.f) speed = std::hypot(w[12] - a.tele_prev[0], w[14] - a.tele_prev[2]) / dt;
        a.tele_prev = {w[12], w[13], w[14]};
        a.tele_has = true;
        *telemetry_ << telemetry_clock_ << ',' << frame_ << ',' << slot << ',' << (a.leader ? 1 : 0) << ',' << w[12] << ',' << w[13] << ',' << w[14] << ','
                    << speed << ',' << std::atan2(w[8], w[10]) << ',' << (a.rider > 0 ? a.track.on().value_or(challenge_rider::Place{}).line : a.leader ? leader_link_ : 0) << ',' << a.node << ',' << a.seconds << ','
                    << rate_of(a) << ',' << names[static_cast<int>(a.move)] << ',' << (a.actor.external && a.graph ? "graph:" + a.graph->tree_name() + "/" + a.graph->state_name() : a.actor.clip ? a.actor.clip->name : std::string("-")) << ','
                    << a.actor.time << ',' << a.actor.rate << ',' << a.actor.blend << ',' << (a.airborne ? 1 : 0) << ',' << int(flags) << ',' << a.join_time << ',' << dt << ',' << a.sig << '\n';
    }
    // ==== career story ==== the physical follow leader's tick: its own physics and graphs (physical_leader.hpp); the slot shows its pose on
    // its skeleton root and its simulated deck, and keeps the route position the mission code reads.
    void physical_update(AiSlot& a, float dt) {
        PhysicalLeaderIo::Band band{leader_band_.min, leader_band_.max, leader_band_.wipeout, leader_band_.scale};
        physical_leader_->update(dt, a.pinned, leader_follower_, leader_follower_wiping_, band);
        const auto& o = physical_leader_->output();
        if (!o.valid) return;
        if (skater_bank_ && o.pose.size() == skater_bank_->bone_names().size()) a.actor.set_external(*skater_bank_, o.pose, 0.f);
        // actor -> world: the skeleton root with the actor's binding alignment taken off (the palette multiplies it back on)
        const Mat4& al = a.actor.binding.alignment;
        Mat4 inverse = transposed_rotation(al);
        for (int r = 0; r < 3; ++r) inverse[12 + r] = -(inverse[r] * al[12] + inverse[4 + r] * al[13] + inverse[8 + r] * al[14]);
        a.actor.world = render::multiply(o.root, inverse);
        a.velocity = o.velocity;
        a.air_time = o.airborne ? a.air_time + dt : 0.f;
        a.ground_time = o.airborne ? 0.f : a.ground_time + dt;
        a.airborne = o.airborne;
        a.physical_deck = o.deck;
        a.ragdoll = o.ragdoll;
        a.fade = o.opacity;
        a.board_pos = std::array<float, 3>{o.deck[12], o.deck[13], o.deck[14]};
        a.air_board_q.reset();
        leader_link_ = std::min(physical_base_link_ + o.link, leader_route_.empty() ? std::size_t{0} : leader_route_.size() - 1);
        if (!leader_route_.empty()) { a.line = leader_route_[leader_link_]; a.seconds = o.line_seconds; a.node = node_at(*a.line, a.seconds); }
        a.sig = o.sig;
        if (!diag_.telemetry.empty()) write_telemetry(a, 0, dt, a.line ? a.line->nodes[a.node].flags : 0);
        if (++physical_log_ % 120 == 0)
            std::cout << "PHYSICAL_LEADER at " << o.deck[12] << ',' << o.deck[13] << ',' << o.deck[14] << " speed " << std::hypot(o.velocity[0], o.velocity[2])
                      << " link " << leader_link_ << " t " << o.line_seconds << " off " << o.off_path << " tree " << o.tree << " sig " << o.sig << std::endl;
    }
    std::uint64_t physical_log_ = 0;
    void update_ai(float dt, const std::array<float, 3>& origin, const std::array<float, 3>& player, const Settings& settings, const GroundProbe& ground) {
        telemetry_clock_ += dt;
        ai_dt_ = dt;
        const bool usable = skater_bank_ && lines_;
        const auto allowed = [&](const AiSlot& a) { return a.leader ? skater_bank_ != nullptr : usable && !a.spare_leader && (a.reserved || settings.ai_skaters); };
        for (std::size_t k = 0; k < ais_.size(); ++k) {
            auto& a = ais_[k];
            if (!a.active) continue;
            const float dx = a.actor.world[12] - origin[0], dy = a.actor.world[13] - origin[1], dz = a.actor.world[14] - origin[2];
            // HOST: an ambient skater whose character the player has just become (the Free Play picker) goes at once. TU3 never
            // draws a recipe a player uses (IsRecipeUsedByPlayer 82461790); what it does with one already riding is not recovered.
            const bool players_double = !a.leader && !a.reserved && !settings.player_character.empty() && a.model.stem().string() == settings.player_character;
            if (!allowed(a) || players_double || (!a.leader && dx * dx + dy * dy + dz * dz > policy_.ai_unspawn * policy_.ai_unspawn)) { // 3D (8245D520)
                a.active = false;
                a.gone = !allowed(a) ? "not allowed" : players_double ? "the player's character" : "unspawn 120 m";
                continue;
            }
            a.fade = std::min(1.f, a.fade + dt);
            if (a.leader && a.rider == 0 && physical_leader_) { physical_update(a, dt); continue; }
            if (a.leader && a.rider == 0 && a.pinned) continue; // objectives_shared pins path motion, but presentation opacity still advances
            if (a.rider > 0) {
                ride_on(a, dt, ground);
                if (a.falling) {
                    for (a.fall_time += dt; a.fall_time > 0.999f / 60.f; a.fall_time -= 1.f / 60.f) a.falling->tick();
                    const auto hips = a.falling->place()[0];
                    for (unsigned c = 0; c < 3; ++c) {
                        if (dt > 0.f) a.velocity[c] = (hips[c] - a.actor.world[12 + c]) / dt;
                        a.actor.world[12 + c] = hips[c];
                    }
                    continue;
                }
            } else if (a.leader) {
                float s = 0.f;
                if (leader_follower_ && leader_band_.max > leader_band_.min) {
                    const auto& n = a.line->nodes[std::min(a.node, a.line->nodes.size() - 1)];
                    const float ox = (*leader_follower_)[0] - a.actor.world[12], oy = (*leader_follower_)[1] - a.actor.world[13], oz = (*leader_follower_)[2] - a.actor.world[14];
                    const float d = std::sqrt(ox * ox + oy * oy + oz * oz);
                    // CalculateRubberBandingForFollow 8246F300 (npc_intents.hpp, unit-tested): the same scalar as before.
                    npc_intents::AiSkaterAttributes attrs;
                    attrs.rubber_min = leader_band_.min;
                    attrs.rubber_max = leader_band_.max;
                    attrs.rubber_wipeout = leader_band_.wipeout;
                    s = npc_intents::follow_rubber_band(d, n.velocity[0] * ox + n.velocity[1] * oy + n.velocity[2] * oz < 0.f, leader_follower_wiping_, attrs);
                }
                leader_rate_ = 1.f + leader_band_.scale * s;
                a.seconds += dt * leader_rate_;
            } else a.seconds += dt;
            if (a.rider == 0 && a.seconds >= a.line->seconds() && !(a.leader ? next_leader_link(a) : join_line(a))) { // TU3 keeps searching every update at the last node
                if (!a.at_end) { a.at_end = true; ride(a, policy_.ride_blend); }
                a.seconds = a.line->seconds(); // HOST: holds the last node (TU3's physical skater rolls on)
            }
            if (a.rider == 0 && a.join_time >= 0.f) a.join_time += dt;
            const auto i = a.rider > 0 ? a.node : node_at(*a.line, a.seconds);
            for (std::size_t n = (std::max)(a.node, a.running.node) + 1; n <= i; ++n) {
                if (a.line->nodes[n].event == 1) ai_trick(a, n);
                else if (a.line->nodes[n].event == 2 && (a.leader || graph_ready(a))) ai_end_trick(a, n);
            }
            a.node = i;
            start_early(a);
            const bool air = (a.line->nodes[i].flags & 4) != 0;
            // An ambient skater's air grab ends at the landing when the recording has no EndTrick for it (see ai_trick).
            if (!a.leader && graph_ready(a) && a.airborne && !air) {
                if (a.running.node <= i) a.running = {};
                if (!a.slide_pending) { a.slide_intents.clear(); a.pulse_intents.clear(); a.held_timer = -1.f; }
                if (a.move == Move::trick_into || a.move == Move::trick_cycle) ai_end_trick(a, i);
            }
            if (a.leader || graph_ready(a)) { // switch riding follows the line's flag on the ground; re-enter the ride leaf when it changes
                const bool sw = ((a.line->nodes[i].flags & 1) != 0) != a.deck_turn && (a.line->nodes[i].flags & 8) == 0; // stance survives the air (flags 5): it only flipped back for the airborne ticks before
                if (sw != a.switch_stance) { a.switch_stance = sw; if (a.move == Move::ride && diag_.leader_switch_clip) ride(a, policy_.ride_blend); }
            }
            if (graph_ready(a) && a.move != Move::ride && a.move != Move::push_into && a.move != Move::push && a.move != Move::push_out) graph_background(a, i, air);
            ai_locomotion(a, i, air);
            a.airborne = air;
            a.air_time = air ? a.air_time + dt : 0.f;
            a.ground_time = air ? 0.f : a.ground_time + dt;
            a.push_time = a.graph_pushing || a.move == Move::push ? a.push_time + dt : 0.f;
            a.grind_time = a.grind_name.empty() ? 0.f : a.grind_time + dt;
            a.actor.advance(*skater_bank_, dt);
            // The frame the body is rooted in.
            // A graph-driven skater (the leader, and since 2026-11-12b every ambient skater whose driver loaded): the leader's rule
            // below (the effective board frame on the ground, the skater frame in the air and off the board).
            // An ambient skater on the clip state machine (ai_graph=off, or no graph assets): the line's recorded skater frame, on
            // the ground and in the air. It is the recorded actor's own
            // frame: it tilts with slopes and transitions (ground nodes up to 90 deg from vertical in vert), stays level
            // through pops and flips, and faces against the travel when the recording rolls fakie (University: 15% of the
            // ground nodes). Before 2026-11-12 an ambient skater rode the board frame on the ground and switched to the
            // skater frame at the first airborne node: the board is already pitched for the pop there, so the body snapped
            // (University lines: over 10 deg at 45% of the take-offs and landings, 180 deg at 12%).
            auto sample = sample_path(*a.line, a.seconds);
            if (a.deck_turn) { sample.board = turned_180(sample.board); sample.flags ^= 1; }
            // Node::GetMatrix (TU3 82453AD0 / 82453C58) uses the skater quaternion for bit-3 off-board samples.
            // The effective board basis negates X and Z on switch/fakie bit 0 (82453A58).
            // INFERRED (Claude 2026-11-03): airborne samples (bit 2) also use the skater quaternion. The recorded board
            // quaternion carries the flip/shuvit spin, and the pop clips already animate the board, so rooting the body
            // in the board frame folded Reda over mid-kickflip (work/ftl-claude-verify-20261103/leadercam/dense).
            // The leader: diagnostics leader_frame=board (the default since 2026-11-09): retail's per-tick target is the
            // effective BOARD orientation (Node::GetMatrix 82453AD0 via 82453A58: X / Z negated on flag 0x01); the skater
            // quaternion is only used when placing onto an off-board node (82453C58) and, here, in the air (ground yaw within
            // 0.3 deg mean of the skater frame on PCU Tour, screenshots identical).
            const bool board_frame_leader = (a.leader || graph_ready(a)) && diag_.leader_frame_board && !(sample.flags & (4 | 8));
            const bool skater_frame = !board_frame_leader;
            auto q = skater_frame ? sample.skater : sample.board;
            a.raw_forward = {pose_matrix(sample.board, {0.f, 0.f, 0.f})[8], pose_matrix(sample.board, {0.f, 0.f, 0.f})[10]};
            const bool graph_pose = a.actor.external && graph_ready(a);
            // A clip-bridge pose stands on the effective deck frame (82453A58: X / Z negated on the node's flag bit 0).
            if (!graph_pose && !skater_frame && (sample.flags & 1)) q = {-q[2], q[3], q[0], -q[1]};
            // An ambient graph skater's root (HOST model of a replayed line; retail's AI is a physical skater whose root follows its own
            // deck):
            // - its attitude is the recorded SKATER frame's, on the ground and in the air. The recorded board is already pitched for
            //   the pop at the take-off node and still settling at the landing node, so the leader's switch between the board frame
            //   (ground) and the skater frame (air) turned the body 30..40 degrees in one tick there (snaps=1: 185 root turns in two
            //   minutes of three skaters);
            // - which way round it stands is its own: it starts along the travel and keeps its facing (of the skater frame and its
            //   180-degree turn, the one that continues the last tick's), and turns round only when the graph turns the pose round
            //   under the root (a stance switch: the graph mirrors the pose and its skeleton root is the deck turned 180 degrees
            //   while bit 31 is set, GetEffectiveTransform 82C01BF8 / GetEffectiveRoot 82BE3650). A physical body does not jump, so
            //   the test is the body itself: when the pose, on the root as it stands, puts the hips, head, hands and feet far from
            //   where they were a tick ago and on the root turned round puts them back (under a quarter of the squared distance),
            //   the root turns with the pose. The skater's own deck, for the controller rules, is the root turned back while bit 31
            //   is set.
            //   The recorded deck's direction and the node's flag bit 0 are the recorded player's stance and the recorded trick's: an
            //   ambient skater redraws its flips (RandomSwap), so a recorded kickflip can be its shove-it and the recorded deck no
            //   longer says which way its own deck points (taking the facing from it, or from the graph's bits alone, turned the
            //   body 180 degrees in one tick about every 30 s of riding).
            // ==== career story ==== a challenge RIDER (a contest / 1-Up / race opponent on a recorded line) takes the same root:
            // with the follow leader's rule (the board frame on the ground, the skater frame in the air) the riders turned 90 to
            // 180 degrees at flip-trick landings (npc-animation-review.md finding 2: 38 of 44 pose snaps of a contest run, yaw
            // jumps of about pi where the node flags go 5 -> 1 or 4 -> 0), because a rider is any pro on a line recorded by
            // another skater, as an ambient skater is.
            const bool ambient_root = (!a.leader || a.rider > 0) && graph_ready(a);
            if (ambient_root) {
                q = sample.skater;
                const Mat4 have = pose_matrix(q, {0.f, 0.f, 0.f});
                const auto& along = a.skel_valid ? a.skel_forward : std::array<float, 2>{a.line->nodes[a.node].velocity[0], a.line->nodes[a.node].velocity[2]};
                if (have[8] * along[0] + have[10] * along[1] < 0.f) q = {-q[2], q[3], q[0], -q[1]};
                if (graph_pose) {
                    if (ai_body_bones_[0] == -2)
                        for (std::size_t j = 0; j < ai_body_bones_.size(); ++j)
                            ai_body_bones_[j] = bone_index(*skater_bank_, std::array<const char*, 6>{"Hips", "Head", "LeftHand", "RightHand", "LeftFoot", "RightFoot"}[j]);
                    const auto globals = skater_bank_->globals(a.actor.locals(*skater_bank_));
                    const auto body = [&](const std::array<float, 4>& r) { // the body bones about the root, in world axes
                        const Mat4 m = render::multiply(pose_matrix(r, {0.f, 0.f, 0.f}), a.actor.binding.alignment);
                        std::array<std::array<float, 3>, 6> out{};
                        for (std::size_t j = 0; j < out.size(); ++j) {
                            if (ai_body_bones_[j] < 0) continue;
                            const auto& g = globals[static_cast<std::size_t>(ai_body_bones_[j])];
                            out[j] = {m[0] * g[12] + m[4] * g[13] + m[8] * g[14], m[1] * g[12] + m[5] * g[13] + m[9] * g[14], m[2] * g[12] + m[6] * g[13] + m[10] * g[14]};
                        }
                        return out;
                    };
                    auto now = body(q);
                    if (a.body_valid) {
                        const std::array<float, 4> round{-q[2], q[3], q[0], -q[1]};
                        const auto other = body(round);
                        float keep = 0.f, turn = 0.f;
                        for (std::size_t j = 0; j < now.size(); ++j)
                            for (unsigned c = 0; c < 3; ++c) {
                                keep += (now[j][c] - a.body_last[j][c]) * (now[j][c] - a.body_last[j][c]);
                                turn += (other[j][c] - a.body_last[j][c]) * (other[j][c] - a.body_last[j][c]);
                            }
                        if (turn < keep * 0.25f) { q = round; now = other; ++ai_root_turns_; }
                    }
                    a.body_last = now;
                    a.body_valid = true;
                    a.root_backward = a.graph->board_backward();
                } else a.body_valid = false;
            }
            if (a.rider > 0) q = npc_feet::quaternion(npc_feet::mul(npc_feet::rotation(pose_matrix(q, {0.f, 0.f, 0.f})), npc_feet::about({0.f, 1.f, 0.f}, -a.track.swerve())));
            auto p = a.rider > 0 ? a.track.position() : sample.position;
            float w = 1.f;
            if (a.join_time >= 0.f) { // easing from the previous line's last pose
                w = std::clamp(a.join_time / (a.join_seconds > 0.f ? a.join_seconds : policy_.ai_join_blend), 0.f, 1.f);
                if (w >= 1.f) { a.join_time = -1.f; a.join_seconds = 0.f; a.join_smooth = false; }
                if (a.join_smooth) w = w * w * (3.f - 2.f * w);
                q = eased(a.join_q, q, w);
                if (a.rider == 0) for (unsigned c = 0; c < 3; ++c) p[c] = a.join_p[c] + (p[c] - a.join_p[c]) * w;
            }
            // The graph's skeleton root. Riding, the effective root follows the effective deck; effective deck = deck turned 180 degrees while board_flipped
            // (GetEffectiveTransform 82C01BF8) and effective root = skeleton root turned 180 degrees while mirrored (GetEffectiveRoot 82BE3650). With
            // board_flipped = bit31 != mirrored the two cancel to: skeleton root = deck, turned 180 degrees while bit 31 is set. Both bits belong to the graph, so root
            // and pose always change together.
            if (graph_pose && !skater_frame && !ambient_root && a.graph->board_backward()) q = {-q[2], q[3], q[0], -q[1]};
            // The recorded skater quaternion carries the recorded actor's own mirrored state, so it can be turned 180 degrees against what this actor needs: keep
            // whichever of the two turns continues the skeleton's facing through takeoff, flips, landing and off-board stretches.
            if (a.leader && skater_frame && a.skel_valid) {
                const Mat4 fm = pose_matrix(q, {0.f, 0.f, 0.f});
                if (fm[8] * a.skel_forward[0] + fm[10] * a.skel_forward[1] < 0.f) q = {-q[2], q[3], q[0], -q[1]};
            }
            { const Mat4 fm = pose_matrix(q, {0.f, 0.f, 0.f}); a.skel_forward = {fm[8], fm[10]}; a.skel_valid = true; }
            // An ambient graph skater's deck is its own too: the skeleton root turned back while bit 31 is set. The controller rules
            // (the push direction, riding fakie: graph_locomotion) read it next tick instead of the recorded deck.
            if (ambient_root) { const float sign = a.root_backward ? -1.f : 1.f; a.raw_forward = {a.skel_forward[0] * sign, a.skel_forward[1] * sign}; }
            a.root_q = q;
            Mat4 placed = pose_matrix(q, p);
            // ==== career story ==== the follow leader's body, placed as retail places a skater's animation space
            // (Skeleton::UpdateRootTransforms 82BE0318, the player's port is skeleton_root.hpp):
            //   animation -> world = T(board position) x reckoning x heading alignment x T(-animation board translation)
            // - the animation's deck joint sits ON the board (here: the line's recorded position), so the body is where
            //   the pose puts it relative to its own deck, not the root at the board with the pose's deck beside it;
            // - the heading alignment turns the animation so its deck points along the real deck (a slide or grind pose
            //   holds its deck turned against the body; before, that turn was added to the body's);
            // - the attitude is the reckoning frame's, not the deck's. HOST stand-in for the reckoning (retail runs it on
            //   the physics; the leader has none): the up of the line's recorded SKATER frame, the facing of the rule
            //   above. The recorded deck's pitch and roll (a salad grind's nose up, a manual) no longer lean the body.
            // The ground re-derives the heading every tick (82BDF550 sets initialize_heading); the air keeps the last one
            // and the last deck offset (retail's animated air keeps the alignment; the flip clip's own deck moves).
            // leader_root=board restores the earlier root (the body rooted in the recorded board frame at the line point).
            a.board_pos.reset();
            if (a.leader && graph_pose && diag_.leader_root_anim && !(sample.flags & 8) && leader_feet_rig()) { // (the follow leader and the challenge riders: contest, 1-Up, race opponents)
                namespace nf = npc_feet;
                const nf::M3 facing = nf::rotation(placed), skater = nf::rotation(pose_matrix(sample.skater, {0.f, 0.f, 0.f}));
                nf::V3 up{skater[1], skater[4], skater[7]};
                if (nf::dot(up, {facing[1], facing[4], facing[7]}) < 0.f) up = nf::mul(up, -1.f);
                nf::V3 forward{facing[2], facing[5], facing[8]};
                forward = nf::unit(nf::sub(forward, nf::mul(up, nf::dot(forward, up))));
                const nf::V3 right = nf::cross(up, forward);
                if (!(sample.flags & 4)) { // on the ground: this tick's pose
                    const auto pose_globals = skater_bank_->globals(a.actor.locals(*skater_bank_));
                    const Mat4 deck = render::multiply(a.actor.binding.alignment, pose_globals[static_cast<std::size_t>(leader_feet_rig_->deck)]);
                    const auto lc = static_cast<std::size_t>(leader_feet_rig_->axis[0]);
                    float x = deck[lc * 4], z = deck[lc * 4 + 2];
                    if (z < 0.f) { x = -x; z = -z; } // a deck is the same turned half round: the nearer turn (the facing is the rule above's)
                    a.root_heading = std::atan2(x, z);
                    a.root_anchor = {deck[12], deck[13], deck[14]};
                    a.root_anchor_valid = true;
                }
                if (a.root_anchor_valid && nf::length(forward) > 0.5f) {
                    const nf::M3 frame{right[0], up[0], forward[0], right[1], up[1], forward[1], right[2], up[2], forward[2]};
                    const nf::M3 turned = nf::mul(frame, nf::about({0.f, 1.f, 0.f}, -a.root_heading));
                    const nf::V3 offset = nf::turned(turned, a.root_anchor);
                    for (std::size_t c = 0; c < 3; ++c) for (std::size_t r = 0; r < 3; ++r) placed[c * 4 + r] = turned[r * 3 + c];
                    for (std::size_t r = 0; r < 3; ++r) placed[12 + r] = p[r] - offset[r];
                    a.board_pos = p;
                }
            } else a.root_anchor_valid = false;
            if (dt > 0.f) for (unsigned c = 0; c < 3; ++c) a.velocity[c] = (placed[12 + c] - a.actor.world[12 + c]) / dt;
            a.actor.world = placed;
            // Leader air board (INFERRED): the recorded board quaternion carries the real flip spin; the pop clip's
            // board bone does not complete the catch (it reads as a dark catch), so the board follows the line in the air.
            a.air_board_q.reset();
            a.regular_stance = (sample.flags & 1) == 0;
            if (a.leader && (sample.flags & 8) == 0) a.air_board_q = a.rider > 0 && w < 1.f ? eased(a.join_board, sample.board, w) : sample.board;
            if (!diag_.telemetry.empty()) write_telemetry(a, k, dt, sample.flags);
        }
        ai_clock_ += dt;
        if (ai_clock_ < policy_.ai_spawn_period) return; // spawning once a second
        ai_clock_ = 0.f;
        for (int pass = 0; pass < 2; ++pass) { // called skaters first
            // RECOVERED (UpdateAmbientSkatersSpawning 8245C548): an ambient spawn needs fewer ambient skaters than the cap
            // (GetPlayerTypeCount(2) < AISkaterManager + 592 / 596) and takes one of the currently unused loaded recipes
            // (SkaterAssetManager::GetCurrentlyUnusedRecipeIds 82461D28: status 4, usage count 0); every (recipe, path) pair is
            // scored and the lowest wins, the score carrying rand % 400 (CalculateAmbientPathScore 8245C018). HOST: a uniformly
            // random unused character (the score is not ported), and every character stays loaded (TU3 keeps 2 or 3 loaded and
            // swaps an unused one at most every 1800 ticks, sub_8245B400).
            std::vector<std::size_t> open;
            std::size_t riding = 0;
            for (std::size_t k = 0; k < ais_.size(); ++k) {
                const auto& a = ais_[k];
                if (a.leader || a.spare_leader || a.reserved != (pass == 0)) continue; // a spare leader is no called skater
                if (a.active) ++riding;
                else if (allowed(a) && (pass == 0 || a.model.stem().string() != settings.player_character)) open.push_back(k);
            }
            if (open.empty() || (pass == 1 && riding >= policy_.ambient_ai)) continue;
            auto& a = ais_[pass == 1 ? open[std::uniform_int_distribution<std::size_t>(0, open.size() - 1)(rng_)] : open.front()];
            std::vector<const AiPath*> candidates; // lines starting on the 60..90 m ring, not in use
            for (const auto& path : lines_->paths) {
                if (path.nodes.size() < 2 || !lines_->first_copy(path)) continue; // GetPathsInDistanceRange walks the path map: one entry per AIPathID
                bool taken = false;
                for (const auto& other : ais_) taken = taken || (other.active && other.line && other.line->alias == path.alias);
                const auto& n = path.nodes.front().position;
                // GetPathsInDistanceRange 82459480: the 3D distance^2 to node 0 (824595CC vmsum3fp128), min^2 <= d^2 <= max^2
                const float dx = n[0] - origin[0], dy = n[1] - origin[1], dz = n[2] - origin[2], r2 = dx * dx + dy * dy + dz * dz;
                // CalculateAmbientPathScore 8245C018 rejects a path whose node 0 is within 5 m of a human skater.
                const float px = n[0] - player[0], py = n[1] - player[1], pz = n[2] - player[2];
                const bool clear = px * px + py * py + pz * pz > policy_.ai_spawn_clear * policy_.ai_spawn_clear;
                if (!taken && clear && r2 >= policy_.ai_spawn_min * policy_.ai_spawn_min && r2 <= policy_.ai_spawn_max * policy_.ai_spawn_max) candidates.push_back(&path);
            }
            if (candidates.empty()) return;
            // HOST: a random candidate; TU3 8245C548 keeps the one with the smallest CalculateAmbientPathScore (not ported).
            a.line = candidates[std::uniform_int_distribution<std::size_t>(0, candidates.size() - 1)(rng_)];
            a.seconds = 0.f;
            a.node = 0;
            a.airborne = false;
            a.at_end = false;
            a.join_time = -1.f;
            a.fade = 0.f; // a new Actor (SkaterManager::SpawnAi 82598600)
            reset_graph_state(a);
            a.graph.reset(); // a new actor: a new animation component
            a.graph_failed = false;
            ensure_graph(a);
            a.actor.base_mirror = graph_ready(a) && regular_for(a); // clip bridges of a regular rider on the goofy-authored bank (as the leader)
            // Spawned on the node's effective frame (Node::GetMatrix 82453AD0: the deck with X / Z negated on flag bit 0): a recording that
            // starts flagged is read turned 180 degrees, so the new actor starts un-switched, riding the way its deck points.
            a.deck_turn = graph_ready(a) && (a.line->nodes.front().flags & 1) != 0;
            ride(a, 0.f);
            const auto sample = sample_path(*a.line, 0.f);
            a.actor.world = pose_matrix(sample.skater, sample.position);
            a.active = true;
            return; // one a second
        }
    }

    // ==== capture diagnostics (Diagnostics above) ====
    // snaps=1: a visible snap is a bone moving implausibly fast in the actor's own frame between two updates (a clip change
    // without a blend, a mirrored / wrong-frame pose), or the root turning or moving implausibly fast (a frame switch, a
    // teleport). kind 0 pedestrian, 1 AI skater. Limits (HOST diagnostics): pedestrians 9 m/s, 500 deg/s, 8 m/s; AI skaters
    // 16 m/s, 720 deg/s, 30 m/s.
    // A bone's position for the snap test: a pedestrian's in its own frame; an AI skater's in world axes about its root (the root's
    // rotation applied), so that a root turn and the pose's answer to it are measured together.
    static std::array<float, 3> snap_point(std::size_t kind, const Mat4& w, const Mat4& g) {
        if (kind != 1) return {g[12], g[13], g[14]};
        return {w[0] * g[12] + w[4] * g[13] + w[8] * g[14], w[1] * g[12] + w[5] * g[13] + w[9] * g[14], w[2] * g[12] + w[6] * g[13] + w[10] * g[14]};
    }
    void note_snap(std::size_t kind, const std::string& name, SnapTrack& t, const Pedestrian& actor, const ClipBank& bank, const std::vector<Mat4>& globals, int state) const {
        if (!(last_dt_ > 0.f)) return; // posed again without an update
        const auto& w = actor.world;
        if (t.valid && t.bones.size() == globals.size()) {
            float bone = 0.f;
            std::size_t worst = 0, fast = 0;
            // (a pedestrian's chase-run and attack clips swing the hands at up to 11 m/s on their own: BUM_CHASE_RUN_N_0_CYC frame 6 -> 7)
            const bool fast_clip = kind == 0 && actor.clip && (actor.clip->name.find("CHASE") != std::string::npos || actor.clip->name.find("ATCK") != std::string::npos);
            const float bone_limit = diag_.snap_bone > 0.f ? diag_.snap_bone : kind == 0 ? (fast_clip ? 16.f : 9.f) : 16.f;
            for (const int skinned : actor.binding.bone) { // the bones the bundle's skin uses (a helper bone never shows)
                const auto b = static_cast<std::size_t>(skinned);
                if (skinned < 1 || b >= globals.size()) continue;
                const auto g = snap_point(kind, w, globals[b]);
                const float d = std::hypot(g[0] - t.bones[b][0], g[1] - t.bones[b][1], g[2] - t.bones[b][2]) / last_dt_;
                if (d > bone) { bone = d; worst = b; }
                fast += d > bone_limit * 0.5f ? 1u : 0u;
            }
            const auto hips_at = globals.size() > 1 ? snap_point(kind, w, globals[1]) : std::array<float, 3>{};
            const float hips = globals.size() > 1 ? std::hypot(hips_at[0] - t.bones[1][0], hips_at[1] - t.bones[1][1], hips_at[2] - t.bones[1][2]) / last_dt_ : 0.f;
            // The root's horizontal speed. A height step is counted apart ("ground steps"): a pedestrian's feet take the ground line
            // test's height in one tick, as in TU3 (a kerb, each riser of a stair), which is not a pose or placement fault.
            const float root = std::hypot(w[12] - t.world[12], w[14] - t.world[14]) / last_dt_;
            const float rise = std::abs(w[13] - t.world[13]) / last_dt_;
            float trace = 0.f; // the rotation between the two placements: cos = (trace(R0^T R1) - 1) / 2
            for (unsigned c = 0; c < 3; ++c) for (unsigned r = 0; r < 3; ++r) trace += t.world[c * 4 + r] * w[c * 4 + r];
            const float turn = std::acos(std::clamp((trace - 1.f) * 0.5f, -1.f, 1.f)) * 57.29578f / last_dt_;
            ++snap_samples_[kind];
            ++snap_hist_[kind][std::min<std::size_t>(snap_hist_[kind].size() - 1, static_cast<std::size_t>(bone / 2.f))];
            snap_turn_max_[kind] = std::max(snap_turn_max_[kind], turn);
            const float turn_limit = diag_.snap_turn > 0.f ? diag_.snap_turn : kind == 0 ? 500.f : 720.f;
            const float root_limit = diag_.snap_root > 0.f ? diag_.snap_root : kind == 0 ? 8.f : 30.f;
            if (rise > root_limit) ++ground_steps_[kind];
            // An AI skater's root turn is not a cause of its own: its bones are measured in world axes, so a turn the pose does not
            // answer shows as fast bones, and a stance switch (the pose mirrors while the root turns 180 degrees) shows as nothing.
            const bool turned = kind == 0 && turn > turn_limit;
            if (bone > bone_limit || turned || root > root_limit) {
                ++snaps_[kind];
                ++snap_by_cause_[kind][bone > bone_limit ? 0 : turned ? 1 : 2];
                if (snaps_[kind] <= 400)
                    std::cout << "LIVING_WORLD_SNAP frame " << frame_ << (kind == 0 ? " pedestrian " : " ai_skater ") << name << " state " << state << " clip "
                              << (t.clip ? t.clip->name : std::string("-")) << " -> " << actor.clip->name << " t " << actor.time << " blend " << actor.blend
                              << " bone " << (worst < bank.bone_names().size() ? bank.bone_names()[worst] : std::string("?")) << ' ' << bone << " m/s (" << fast
                              << " skinned bones over half the limit, hips " << hips << " m/s) turn " << turn << " deg/s root " << root << " m/s\n";
            }
        }
        t.bones.resize(globals.size());
        for (std::size_t b = 0; b < globals.size(); ++b) t.bones[b] = snap_point(kind, w, globals[b]);
        t.world = w;
        t.clip = actor.clip;
        t.valid = true;
    }
    void snap_summary() const {
        for (std::size_t kind = 0; kind < 2; ++kind) {
            std::cout << "LIVING_WORLD_SNAPS frame " << frame_ << (kind == 0 ? " pedestrians: " : " ai_skaters: ") << snaps_[kind] << " snaps in " << snap_samples_[kind]
                      << " poses (bone " << snap_by_cause_[kind][0] << ", turn " << snap_by_cause_[kind][1] << ", root " << snap_by_cause_[kind][2] << "), "
                      << ground_steps_[kind] << " ground steps, max turn "
                      << snap_turn_max_[kind] << " deg/s; fastest-bone histogram (2 m/s bins):";
            for (const auto n : snap_hist_[kind]) std::cout << ' ' << n;
            std::cout << '\n';
        }
    }
    void stand_in(float dt, const std::array<float, 3>& player, std::array<float, 3>& at, std::array<float, 3>& velocity) {
        const float h = diag_.stand_in_heading * 0.017453293f, dx = std::sin(h), dz = std::cos(h);
        if (!stand_in_start_) stand_in_start_ = player;
        stand_in_travel_ += diag_.stand_in * dt;
        if (test_ped_ && stand_in_travel_ > diag_.ahead + 6.f) {
            const auto& p = peds_[*test_ped_];
            if (p.mode == Mode::walk || p.mode == Mode::idle) { stand_in_travel_ = 0.f; peds_[*test_ped_].active = false; test_ped_.reset(); }
        }
        const auto& s = *stand_in_start_;
        at = {s[0] + dx * stand_in_travel_, s[1], s[2] + dz * stand_in_travel_};
        velocity = {dx * diag_.stand_in, 0.f, dz * diag_.stand_in};
    }
    void place_test_car(const std::array<float, 3>& player, const std::array<float, 3>& velocity, const GroundProbe& ground) {
        const float speed = std::hypot(velocity[0], velocity[2]);
        if (speed < 2.f || cars_.empty()) return;
        const float fx = velocity[0] / speed, fz = velocity[2] / speed;
        const float x = player[0] + fx * diag_.car_ahead, z = player[2] + fz * diag_.car_ahead;
        const auto y = ground(x, player[1] + 3.f, z, 10.f);
        if (!y) return;
        std::size_t k = 0;
        while (k < cars_.size() && cars_[k].active) ++k;
        if (k == cars_.size()) k = 0;
        auto& c = cars_[k];
        // side on: the car's forward is the skater's travel turned 90 degrees
        c.vehicle.world = {-fx, 0, -fz, 0, 0, 1, 0, 0, fz, 0, -fx, 0, x, *y, z, 1}; // left = up x forward
        c.speed = c.accel = 0.f;
        c.parked = true;
        dress(c.look, false);
        c.active = true;
        test_car_ = k;
        std::cout << "LIVING_WORLD_DIAG test vehicle " << c.recipe << " parked at " << x << ',' << *y << ',' << z << " (box " << c.vehicle.box_max[0] - c.vehicle.box_min[0] << " x "
                  << c.vehicle.box_max[1] - c.vehicle.box_min[1] << " x " << c.vehicle.box_max[2] - c.vehicle.box_min[2] << " m; skater " << player[0] << ',' << player[1] << ',' << player[2]
                  << " speed " << speed << ")\n";
    }
    void place_test_pedestrian(const std::array<float, 3>& player, const std::array<float, 3>& velocity, const GroundProbe& ground) {
        const float speed = std::hypot(velocity[0], velocity[2]);
        if (speed < 2.f || peds_.empty() || !ped_bank_) return;
        const float fx = velocity[0] / speed, fz = velocity[2] / speed;
        if (test_ped_) { // keep it until the skater has passed it and it is done reacting
            const auto& p = peds_[*test_ped_];
            const float ahead = (p.actor.world[12] - player[0]) * fx + (p.actor.world[14] - player[2]) * fz;
            if (frame_ % 30 == 0)
                std::cout << "LIVING_WORLD_DIAG skater " << player[0] << ',' << player[2] << " speed " << speed << " test pedestrian ahead " << ahead << " beside "
                          << (p.actor.world[12] - player[0]) * fz - (p.actor.world[14] - player[2]) * fx << " mode " << static_cast<int>(p.mode) << '\n';
            if (p.active && (ahead > -5.f || !(p.mode == Mode::walk || p.mode == Mode::idle))) return;
            if (p.active && (p.angry || p.warn_left > 0.f || p.chase != PedSlot::Chase::none)) return; // ==== peds ==== reacting to the skater
        }
        std::size_t k = test_ped_ ? *test_ped_ : 0;
        if (!test_ped_) while (k < peds_.size() && (peds_[k].active || (diag_.anger > 0 && peds_[k].archetype == "FEM"))) ++k;
        if (k == peds_.size()) k = 0;
        // left of the travel: the travel turned +90 degrees about +Y
        const float x = player[0] + fx * diag_.ahead + fz * diag_.side, z = player[2] + fz * diag_.ahead - fx * diag_.side;
        const auto y = ground(x, player[1] + 3.f, z, 10.f);
        if (!y) return;
        auto& p = peds_[k];
        p.actor.world = yaw_matrix(std::atan2(fx, fz) + diag_.face * 0.017453293f, x, *y, z);
        spawn_reset(p, false);
        p.pause = 1e9f; // stands until it reacts
        if (diag_.anger > 1) { p.anger_hits = diag_.anger - 1; p.anger_life = kAngerEntrySeconds; }
        if (!p.active) dress(p.look, true);
        p.active = true;
        test_ped_ = k;
        std::cout << "LIVING_WORLD_DIAG test pedestrian " << p.recipe << " at " << x << ',' << *y << ',' << z << " (skater " << player[0] << ','
                  << player[1] << ',' << player[2] << " velocity " << velocity[0] << ',' << velocity[1] << ',' << velocity[2] << ")\n";
    }
    void place_test_pedestrian_at(const std::array<float, 3>& player, const GroundProbe& ground) {
        if (peds_.empty() || !ped_bank_ || !diag_.at) return;
        const float x = (*diag_.at)[0], z = (*diag_.at)[1];
        const auto y = ground(x, player[1] + 3.f, z, 10.f);
        if (!y) return;
        std::size_t k = 0;
        if (!diag_.recipe.empty()) { while (k < peds_.size() && peds_[k].recipe != diag_.recipe) ++k; }
        else while (k < peds_.size() && (peds_[k].active || (peds_[k].archetype == "FEM") != diag_.female)) ++k;
        if (k == peds_.size()) return;
        auto& p = peds_[k];
        p.actor.world = yaw_matrix(std::atan2(player[0] - x, player[2] - z), x, *y, z);
        spawn_reset(p, false);
        p.pause = 1e9f;
        dress(p.look, true);
        p.active = true;
        test_ped_ = k;
        if (diag_.anger > 1) { p.anger_hits = diag_.anger - 1; p.anger_life = kAngerEntrySeconds; }
        if (diag_.taze) { p.taze = PedSlot::Taze::pending; p.warn_left = diag_.taze_delay; } // the tazeperp reaction's taze, without the hits (after the delay)
        std::cout << "LIVING_WORLD_DIAG test pedestrian " << p.recipe << " placed at " << x << ',' << *y << ',' << z << " facing the skater at " << player[0] << ',' << player[2] << '\n';
    }
    void send_test_pedestrian(const std::array<float, 3>& player, const std::array<float, 3>& velocity) {
        if (!nav_ || !ped_bank_ || peds_.empty() || std::hypot(velocity[0], velocity[2]) > policy_.avoid_min_speed) return;
        if (test_ped_) toward_min_ = std::min(toward_min_, std::hypot(peds_[*test_ped_].actor.world[12] - player[0], peds_[*test_ped_].actor.world[14] - player[2]));
        if (frame_ < toward_next_) return;
        if (test_ped_) std::cout << "LIVING_WORLD_DIAG walking test pedestrian closest approach " << toward_min_ << " m\n";
        toward_next_ = frame_ + 900;
        toward_min_ = 1e9f;
        const float d = diag_.toward;
        for (int tries = 0; tries < 8; ++tries) {
            const float a = static_cast<float>(toward_turn_++ % 8) * 0.7853982f, dx = std::sin(a), dz = std::cos(a);
            const auto from = nav_->locate(player[0] - dx * d, player[1], player[2] - dz * d, 1.f, 2.5f);
            const auto to = nav_->locate(player[0] + dx * d, player[1], player[2] + dz * d, 1.f, 2.5f);
            if (!from || !to || !nav_->raycast(*from, *to)) continue;
            std::size_t k = test_ped_ ? *test_ped_ : 0;
            if (!test_ped_) while (k < peds_.size() && peds_[k].active) ++k;
            if (k == peds_.size()) k = 0;
            auto& p = peds_[k];
            p.actor.world = yaw_matrix(std::atan2(dx, dz), from->position[0], from->position[1], from->position[2]);
            if (!p.active) dress(p.look, true);
            p.active = true;
            spawn_reset(p, true);
            p.path = {to->position};
            p.corner = 0;
            p.target = to->position;
            p.resume = false;
            p.give_way_cooldown = 0.f;
            test_ped_ = k;
            std::cout << "LIVING_WORLD_DIAG walking test pedestrian " << p.recipe << " from " << from->position[0] << ',' << from->position[2] << " to "
                      << to->position[0] << ',' << to->position[2] << " through the skater at " << player[0] << ',' << player[2] << '\n';
            return;
        }
    }
    bool freeze_moment() {
        const auto& f = diag_.freeze;
        const auto at = [](const Pedestrian& a, float fraction) { return a.clip && a.time >= fraction * ClipBank::duration(*a.clip); };
        if (f.starts_with("ped_"))
            for (std::size_t k = 0; k < peds_.size(); ++k) {
                const auto& p = peds_[k];
                if (!p.active || (test_ped_ && k != *test_ped_)) continue;
                if ((f == "ped_avoid" && p.mode == Mode::avoid && at(p.actor, 0.4f)) || (f == "ped_fall" && p.mode == Mode::fall && at(p.actor, 0.6f)) ||
                    (f == "ped_down" && p.mode == Mode::down) ||
                    (f == "ped_getup" && p.mode == Mode::getup && at(p.actor, 0.5f))) return true;
                if (f == "ped_attack" && p.chase == PedSlot::Chase::attempt && p.attempt_hit && at(p.actor, 0.7f)) { focus_ped_ = k; return true; } // a zombie's takedown landing
            }
        if (f.starts_with("ai_"))
            for (std::size_t k = 0; k < ais_.size(); ++k) {
                const auto& a = ais_[k];
                if (!a.active) continue;
                const bool flip = !a.trick.starts_with("OLLIE") && !a.trick.starts_with("NOLLIE");
                bool hit = (f == "ai_air" && a.move == Move::air && a.airborne && at(a.actor, 0.35f)) || (f == "ai_push" && a.move == Move::push && at(a.actor, 0.4f)) ||
                           (f == "ai_flip" && flip && a.move == Move::air && a.airborne && at(a.actor, 0.3f)) ||
                           (f == "ai_grab" && a.move == Move::trick_cycle && a.actor.time > 0.3f);
                if (a.graph && a.actor.external) { // the stock-graph pose: the moment from the controller's own state
                    const bool graph_flip = a.trick_active && a.gesture != "Ollie" && a.gesture != "Nollie";
                    hit = (f == "ai_air" && a.airborne && a.air_time >= 0.25f) || (f == "ai_flip" && graph_flip && a.airborne && a.air_time >= 0.2f) ||
                          (f == "ai_push" && a.push_time >= 0.35f) || (f == "ai_grab" && a.running.cls == 4 && a.airborne && a.air_time >= 0.3f) ||
                          (f == "ai_grind" && a.grind_time >= 0.4f) || (f == "ai_land" && !a.airborne && a.ground_time >= 0.05f && a.ground_time < 0.12f && a.trick_seen_air);
                }
                if (!hit) { ais_[k].freeze_seen = false; continue; }
                if (!std::exchange(ais_[k].freeze_seen, true)) ++freeze_moments_; // each moment counted once
                if (freeze_moments_ <= diag_.freeze_after) continue;
                focus_ai_ = k;
                std::cout << "LIVING_WORLD_DIAG freeze " << f << " on " << a.model.stem().string() << " at frame " << frame_ << ": "
                          << (a.graph && a.actor.external ? "graph " + a.graph->tree_name() + " / " + a.graph->state_name() + " gesture " + a.gesture : a.actor.clip ? a.actor.clip->name : std::string("-"))
                          << " air " << a.air_time << " s\n";
                return true;
            }
        if (f == "car_stop")
            for (const auto& c : cars_) if (c.active && c.braking_for_skater && c.speed < 0.5f) return true;
        return false;
    }
    // Camera eye and target for `follow` (nullopt: leave the camera alone).
    std::optional<std::array<float, 6>> follow_view() const {
        const auto view = [](const Mat4& w, float side, float back, float up, float look_up, float look_ahead) {
            return std::array<float, 6>{w[12] + w[0] * side - w[8] * back, w[13] + up, w[14] + w[2] * side - w[10] * back,
                                        w[12] + w[8] * look_ahead, w[13] + look_up, w[14] + w[10] * look_ahead};
        };
        if (diag_.follow == "drive" && drive_) { // a gameplay-like camera behind the stand-in the population follows
            const auto& p = *drive_;
            const float speed = std::hypot(drive_velocity_[0], drive_velocity_[2]);
            const float fx = speed > 0.f ? drive_velocity_[0] / speed : 0.f, fz = speed > 0.f ? drive_velocity_[2] / speed : 1.f;
            return std::array<float, 6>{p[0] - fx * 5.f, p[1] + 2.2f, p[2] - fz * 5.f, p[0] + fx * 3.f, p[1] + 1.f, p[2] + fz * 3.f};
        }
        if (diag_.follow == "ai") {
            const AiSlot* a = focus_ai_ && ais_[*focus_ai_].active ? &ais_[*focus_ai_] : nullptr;
            for (const auto& s : ais_) if (!a && s.active && s.move != Move::ride) a = &s;
            for (const auto& s : ais_) if (!a && s.active) a = &s;
            if (a) return view(a->actor.world, 3.f, 1.f, 1.1f, 0.8f, 0.f);
        } else if (diag_.follow == "ped") {
            const PedSlot* p = focus_ped_ && peds_[*focus_ped_].active ? &peds_[*focus_ped_] : test_ped_ && peds_[*test_ped_].active ? &peds_[*test_ped_] : nullptr;
            for (const auto& s : peds_) if (!p && s.active) p = &s;
            if (p) return view(p->actor.world, 3.f, -2.f, 1.3f, 0.8f, 0.f);
        } else if (diag_.follow == "car") {
            const CarSlot* c = nullptr;
            for (const auto& s : cars_) if (!c && s.active && s.braking_for_skater) c = &s;
            for (const auto& s : cars_) if (!c && s.active) c = &s;
            if (c) return view(c->vehicle.world, 7.f, -2.f, 2.5f, 0.8f, 5.f);
        }
        return std::nullopt;
    }
    Diagnostics diag_ = Diagnostics::from_environment();
    float last_dt_ = 0.f; // the last update's step (diagnostics snaps=1)
    mutable std::array<std::size_t, 2> snaps_{}, snap_samples_{}, ground_steps_{};
    mutable std::array<std::array<std::size_t, 3>, 2> snap_by_cause_{};
    mutable std::array<std::array<std::size_t, 16>, 2> snap_hist_{};
    mutable std::array<float, 2> snap_turn_max_{};
    bool frozen_ = false;
    int freeze_moments_ = 0; // diagnostics freeze_after
    std::optional<std::size_t> test_ped_, focus_ai_, test_car_, focus_ped_;
    std::optional<std::array<float, 3>> stand_in_start_;
    float stand_in_travel_ = 0.f;

    Policy policy_;
    RayProbe ray_;
    const NavMesh* nav_ = nullptr;
    std::size_t nav_paths_ = 0, nav_failures_ = 0, nav_off_mesh_ = 0; // diagnostics
    struct FloatStats { std::uint64_t tests = 0, misses = 0, over_5cm = 0, over_15cm = 0; float worst = 0.f; std::array<float, 3> worst_at{}; } float_; // diagnostics float=1
    std::size_t give_ways_ = 0, turn_asides_ = 0, separations_ = 0, overlap_updates_ = 0; // diagnostics: pedestrian-pedestrian situations
    std::array<std::size_t, 3> separations_by_state_{}; // pairs pushed apart: both walking, one standing, both standing
    static float cross(float ux, float uz, float vx, float vz) { return ux * vz - uz * vx; } // > 0: v is left of u (x / z)
    const Census* census_ = nullptr;
    const Roads* roads_ = nullptr;
    std::vector<PedSlot> peds_;
    std::optional<std::array<float, 3>> character_lod_;
    mutable std::size_t lod_switches_ = 0;
    std::vector<CarSlot> cars_;
    std::vector<AiSlot> ais_;
    const ClipBank* ped_bank_ = nullptr;
    bool zombie_ = false;                                // ==== cheat codes ==== zombie mode (Settings::zombie)
    std::map<std::string, AnimSet> anim_sets_;           // NPC / FEM / BUM / ZOMBIE (load_animation_sets, bind)
    std::array<float, 3> skater_{};                      // the skater the pedestrians last reacted to
    std::array<float, 3> skater_velocity_{};
    std::size_t stumbles_ = 0, oncomings_ = 0, unstucks_ = 0; // diagnostics
    std::size_t vehicle_hits_ = 0, ai_contacts_ = 0;
    double update_ms_ = 0.0;                             // diagnostics: time spent in update()
    std::size_t updates_ = 0;
    mutable std::array<int, 3> ai_bones_{-2, -2, -2};      // the skater bank's HIPS, HEAD, SKATEBOARD_ROOT (ai_collision)
    std::array<int, 6> ai_body_bones_{-2, -2, -2, -2, -2, -2}; // hips, head, hands, feet (the ambient graph skaters' root test)
    mutable std::map<std::string, std::array<float, 3>> leader_board_gap_; // board_gap=1: tree -> samples, sum of degrees, max
    mutable std::uint64_t leader_board_gap_samples_ = 0, leader_feet_samples_ = 0;
    mutable std::optional<npc_feet::Rig> leader_feet_rig_; // the leader's leg / deck joints (leader_feet_rig)
    mutable Mat4 leader_rest_deck_{};                      // the deck joint of the bank's riding pose, model space
    std::size_t ai_root_turns_ = 0;                        // diagnostics: roots turned round with the pose
    bool mini_ = false, hover_ = false;                  // ==== cheat codes ==== miniskaters / mcfly on the AI skaters (Settings)
    mutable std::optional<std::vector<std::pair<std::size_t, float>>> ai_mini_bones_; // the skater bank's scaled bones (0x8278DEA0 by name)
    mutable int ai_mini_hips_ = -1;
    mutable bool ai_cheat_logged_ = false;
    // ==== career story ==== the AI skaters' palettes of the last two simulation steps ([0] older, [1] newest), see pose
    struct AiBlend {
        std::array<std::vector<Mat4>, 2> body, board;
        std::array<float, 3> at{};
        float steps = 1.f;
        bool valid = false;
    };
    mutable std::vector<AiBlend> ai_blend_;
    template <class Viewer>
    void submit_ai_blend(Viewer& viewer, const AiSlot& a, const AiBlend& blend, float alpha) const {
        // the newest pose is the last tick's; the older one lies `steps` ticks before it
        const float w = std::clamp((blend.steps - 1.f + std::clamp(alpha, 0.f, 1.f)) / blend.steps, 0.f, 1.f);
        const auto mix = [w](const std::vector<Mat4>& from, const std::vector<Mat4>& to) {
            if (w >= 0.999f || from.size() != to.size()) return to;
            std::vector<Mat4> out(to.size());
            for (std::size_t i = 0; i < to.size(); ++i)
                for (std::size_t k = 0; k < 16; ++k) out[i][k] = from[i][k] + (to[i][k] - from[i][k]) * w;
            return out;
        };
        viewer.set_extra_actor_poses(a.actor.instance, mix(blend.body[0], blend.body[1]));
        if (a.actor.attachment) viewer.set_extra_actor_poses(a.actor.attachment->instance, mix(blend.board[0], blend.board[1]));
    }
    std::map<std::string, float> clip_speeds_;
    std::array<int, 6> collision_bones_{-1, -1, -1, -1, -1, -1}; // Hips, Neck, RightArm, RightForeArm, LeftArm, LeftForeArm
    bool physics_contacts_ = false;
    std::size_t contacts_ = 0;
    // ==== cheat codes ==== chase / takedown data (load_chase_data; the row values are the retail ones until db.big is read):
    // the takedown rows zombie, generic_male, bum and default of livingworld_entity_takedown
    std::map<std::string, TakedownTable, std::less<>> takedown_tables_;
    float zombie_hearing_ = 5.f;
    ChaseRow chase_zombie_{8.f, 1u}, chase_pedestrians_{65.f, 2u};
    std::size_t warns_ = 0, angry_chases_ = 0, taunts_ = 0, shoves_ = 0; // ==== peds ==== the hit pedestrians' reactions (trace)
    bool skater_down_ = false;
    std::size_t ai_bumps_ = 0;
    std::optional<std::array<float, 3>> takedown_push_;
    std::optional<std::string> hud_message_; // ==== peds ==== take_hud_message
    std::size_t chases_ = 0, attempts_ = 0, takedown_hits_ = 0, takedown_misses_ = 0;
    std::size_t flees_ = 0, tazes_ = 0, taze_hits_ = 0; // ==== peds ==== the women's reactions
    struct PropSlot { std::size_t instance = 0; std::optional<std::size_t> ped; };
    struct Voice { int character = 104; std::uint32_t char_type = 0, char_id = 0; float near_distance = 20.f; };
    std::map<std::string, Voice> voices_; // ==== peds ==== by pedestrian recipe (load_voices)
    static std::array<float, 3> head_of(const PedSlot& p) { return {p.actor.world[12], p.actor.world[13] + 1.6f, p.actor.world[14]}; }
    std::vector<PropSlot> tazers_;      // ==== peds ==== the tazer hand props (set_tazer_prop)
    std::filesystem::path tazer_bundle_;
    Mat4 tazer_place_{};
    int prop_bone_ = -1;                // the pedestrian rig's RightHandProp
    const ClipBank* skater_bank_ = nullptr;
    const AiPaths* lines_ = nullptr;
    std::vector<const AiPath*> leader_route_; // ==== missions ==== the leader's challenge line chain and its current link
    std::size_t leader_link_ = 0;
    std::unordered_map<int, Scorable> scorables_;
    std::unordered_map<int, npc_graph::TrickButtons> trick_buttons_; // by scorable, read when first met
    std::size_t leader_exact_pops_ = 0;
    std::optional<HelperRig> helper_rig_;
    bool leader_regular_data_ = true; // PROVISIONAL default for a model without a roster row
    RubberBand leader_band_{};
    std::optional<std::array<float, 3>> leader_follower_;
    std::shared_ptr<PhysicalLeaderIo> physical_leader_; // ==== career story ==== the physical follow leader (set_physical_leader)
    std::size_t physical_base_link_ = 0;                // the route link its run started on (reset_leader starts it again from there)
    bool leader_follower_wiping_ = false;
    challenge_rider::Lines rider_lines_; // ==== career story ==== the running challenge's (set_rider_lines)
    bool swap_tricks_ = false;
    float leader_rate_ = 1.f;
    std::vector<std::string> flips_, nollie_flips_;
    std::string ollie_, nollie_;
    std::array<float, 3> centre_{};         // the pedestrian census centre (shifted ahead with speed)
    std::array<float, 3> vehicle_centre_{}; // the vehicle census centre (shift 0: the skater)
    mutable std::optional<std::array<float, 3>> eye_; // the camera the population was last posed for (the AI origin)
    std::optional<std::array<float, 3>> drive_; // diagnostics drive=1: the stand-in the population follows
    std::array<float, 3> drive_velocity_{};
    float speed_kmh_ = 0.f;
    std::uint64_t frame_ = 0;
    std::uint64_t toward_next_ = 0; // ped_toward: the next send, its heading, the closest approach so far
    unsigned toward_turn_ = 0;
    float toward_min_ = 1e9f;
    float ai_clock_ = 1.f;
    npc_intents::AiSkaterAttributes attrs_;
    std::shared_ptr<const npc_graph::GraphAssets> graph_shared_; // the stock graphs every AI skater's driver runs on (AiSlot::graph)
    std::shared_future<std::pair<std::shared_ptr<const npc_graph::GraphAssets>, std::string>> graph_preload_; // set_leader_graph_assets' worker
    // HOST performance (research/PERFORMANCE.md): every AI spawn makes a fresh driver (a new actor: a new animation component); building
    // one (SkaterAnimation's graph binding) took ~7-9 ms of the frame the skater appeared in. One fresh driver per (stance, leader) is
    // built ahead on a worker and taken at the next spawn with that key, which starts the next one. A driver is a function of the shared
    // assets and its key only (no state outside it), so the one taken equals one built in place.
    struct Prebuilt { bool regular = true, leader = false; std::future<std::unique_ptr<npc_graph::GraphDriver>> driver; };
    std::vector<Prebuilt> prebuilt_drivers_;
    void start_prebuild(bool regular, bool leader) {
        auto it = std::find_if(prebuilt_drivers_.begin(), prebuilt_drivers_.end(), [&](const Prebuilt& p) { return p.regular == regular && p.leader == leader; });
        if (it == prebuilt_drivers_.end()) it = prebuilt_drivers_.insert(prebuilt_drivers_.end(), Prebuilt{regular, leader, {}});
        auto assets = graph_shared_;
        auto preload = graph_preload_;
        it->driver = std::async(std::launch::async, [assets, preload, regular, leader]() -> std::unique_ptr<npc_graph::GraphDriver> {
            auto shared = assets;
            if (!shared && preload.valid()) shared = preload.get().first;
            if (!shared) return nullptr;
            std::string why;
            return npc_graph::GraphDriver::create(shared, why, regular, leader);
        });
    }
    std::unique_ptr<npc_graph::GraphDriver> take_driver(bool regular, bool leader, std::string& why) {
        for (auto& p : prebuilt_drivers_)
            if (p.regular == regular && p.leader == leader && p.driver.valid()) {
                auto driver = p.driver.get();
                start_prebuild(regular, leader);
                if (driver) return driver;
                break; // a failed build: once more here, for its message
            }
        auto driver = npc_graph::GraphDriver::create(graph_shared_, why, regular, leader);
        if (driver && std::none_of(prebuilt_drivers_.begin(), prebuilt_drivers_.end(), [&](const Prebuilt& p) { return p.regular == regular && p.leader == leader && p.driver.valid(); }))
            start_prebuild(regular, leader); // the next spawn with this key
        return driver;
    }
    std::filesystem::path graph_root() const {
        std::filesystem::path root = graph_assets_;
        if (!skate3::io::exists(root / "private/stock/data/anim/OnBoard.abin") && skate3::io::exists("private/stock/data/anim/OnBoard.abin")) root = ".";
        return root;
    }
    std::unordered_map<std::string, bool> stances_;               // model stem -> natural stance regular (set_skater_stances)
    bool ai_graph_logged_ = false;
    std::filesystem::path graph_assets_, graph_data_;
    bool graph_failed_ = false;
    float ai_dt_ = 0.f;
    std::unique_ptr<skate3::io::ofstream> telemetry_; // Diagnostics::telemetry
    double telemetry_clock_ = 0.0;             // simulated seconds since the first AI update (sum of dt)
    bool filled_ = false;
    std::size_t ai_ped_hits_ = 0; // AI skaters running into pedestrians (react, ai_skater)
    std::size_t avoids_ = 0, knockdowns_ = 0, skater_stops_ = 0, ai_pushes_ = 0, ai_pops_ = 0, ai_joins_ = 0;
    std::size_t road_changes_ = 0; // diagnostics events=1: vehicles moving onto another road or passage
    std::mt19937 rng_{0x5EED5u}; // fixed seed: runs repeat (the TU3 living-world random stream is not recovered)
};

} // namespace skate3::viewer::living_world
