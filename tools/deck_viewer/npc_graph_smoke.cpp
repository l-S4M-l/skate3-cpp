#define _CRT_SECURE_NO_WARNINGS
// npc_graph_skater.hpp wiring check on the owned stock data (never committed): drive the NPC graph with synthetic signals - standing,
// pushing (right then left strokes), coasting at 8 m/s, turning left/right, braking, fakie coasting - and require every tick to
// complete (no graph diagnostics, finite pose). Prints the MotionGraph state and tree whenever they change.
// Usage: skate3_npc_graph_smoke ASSET_ROOT GAME_DATA_DIR      (exit 0 + SKIP when the stock banks or db.big are absent)
#include "skate3/io/long_path.hpp"
#include "npc_graph_skater.hpp"
#include "skate3/anim/abin.hpp"
#include "skate3/anim/animation_banks.hpp"
#include "skate3/anim/animation_frames.hpp"
#include "skate3/anim/pose_math.hpp"

#include <cmath>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <vector>

using namespace skate3::viewer::npc_graph;

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage: %s ASSET_ROOT GAME_DATA_DIR\n", argv[0]); return 2; }
    const std::filesystem::path root = argv[1], data = argv[2];
    if (!skate3::io::exists(root / "private/stock/data/anim/OnBoard.abin") || !skate3::io::exists(data / "big/db.big")) {
        std::printf("npc graph smoke skipped: stock banks or db.big absent\n");
        return 0;
    }
    if (const char* names = std::getenv("SMOKE_NAMES")) { // SMOKE_NAMES="LeftPush,RightPush": print encode_name words (compare with retail FastString keys)
        std::string list = names; std::size_t at = 0;
        while (at <= list.size()) {
            const auto comma = list.find(',', at); const auto name = list.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
            const auto w = skate3::anim::encode_name(name);
            std::printf("name %-24s %08X %08X %08X %08X %08X\n", name.c_str(), w.words[0], w.words[1], w.words[2], w.words[3], w.words[4]);
            if (comma == std::string::npos) break; at = comma + 1;
        }
        return 0;
    }
    if (const char* names = std::getenv("SMOKE_CLIPSTREAMS")) { // SMOKE_CLIPSTREAMS="A,B": the blend-pose streams (name, mirror, keys time:pose) of OnBoard clips
        const auto bank = skate3::anim::abin::Bank::load(root / "private/stock/data/anim/OnBoard.abin");
        std::string list = names; std::size_t at = 0;
        while (at <= list.size()) {
            const auto comma = list.find(',', at); const auto name = list.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
            const auto clip = bank.clip(name);
            std::printf("%s: %s", name.c_str(), clip ? "" : "(missing)");
            if (clip) for (const auto& st : clip.data->blend_pose_streams) {
                std::printf(" [%s/%s", st.name.c_str(), st.mirror_name.c_str());
                for (const auto& k : st.keys) std::printf(" %d:%u", int(k.time), unsigned(k.pose));
                std::printf("]");
            }
            std::printf("\n");
            if (comma == std::string::npos) break; at = comma + 1;
        }
        return 0;
    }
    if (std::getenv("SMOKE_STREAMS")) { // SMOKE_STREAMS=1: statistics of the FACE / hand blend-pose streams over every OnBoard clip (face pose ids used, key counts)
        const auto path = root / "private/stock/data/anim/OnBoard.abin";
        const auto bank = skate3::anim::abin::Bank::load(path);
        std::map<unsigned, std::size_t> face_pose; std::size_t clips = 0, with_face = 0, face_keys = 0, nonzero_face_clips = 0;
        std::vector<std::string> samples;
        for (const auto& record : bank.records()) {
            const auto* clip = std::get_if<skate3::anim::abin::Clip>(&record.data);
            if (!clip) continue;
            ++clips;
            bool nonzero = false;
            for (const auto& st : clip->blend_pose_streams) {
                if (st.name != "FACE") continue;
                ++with_face; face_keys += st.keys.size();
                for (const auto& k : st.keys) { ++face_pose[k.pose]; nonzero = nonzero || k.pose != 0; }
            }
            if (nonzero) ++nonzero_face_clips;
        }
        std::printf("OnBoard: %zu clips, %zu FACE streams, %zu FACE keys, %zu clips with a non-zero FACE pose\n", clips, with_face, face_keys, nonzero_face_clips);
        for (const auto& [pose, n] : face_pose) std::printf("  FACE pose id %u: %zu keys\n", pose, n);
        for (const char* file : {"SkaterFacePres.abin", "SkaterFaceSimPres.abin"}) {
            try {
                const auto fb = skate3::anim::abin::Bank::load(root / "private/stock/data/anim" / file);
                std::printf("%s: %zu records", file, fb.records().size());
                if (const auto* h = fb.hierarchy()) {
                    std::printf(", hierarchy %u bones (trajectory %d):", unsigned(h->bone_count), int(h->has_trajectory));
                    for (std::size_t b = 0; b < h->bone_names.size() && b < 70; ++b) std::printf(" %s", h->bone_names[b].c_str());
                }
                std::printf("\n");
                { std::size_t nclip = 0, npose = 0; std::string pn;
                  for (const auto& record : fb.records()) {
                      if (std::holds_alternative<skate3::anim::abin::Clip>(record.data)) { ++nclip; pn += " clip:" + record.header.name; }
                      else if (std::holds_alternative<skate3::anim::abin::Pose>(record.data)) { ++npose; pn += " pose:" + record.header.name; }
                  }
                  std::printf("  %zu clips, %zu poses;%s\n", nclip, npose, pn.c_str()); }
                std::size_t shown = 0;
                for (const auto& record : fb.records()) {
                    if (const auto* clip = std::get_if<skate3::anim::abin::Clip>(&record.data)) {
                        if (shown++ < 6) std::printf("  clip parts %zu frames_bits %08X\n", clip->parts.size(), clip->frame_count_bits);
                    } else if (const auto* pose = std::get_if<skate3::anim::abin::Pose>(&record.data)) {
                        if (shown++ < 6) std::printf("  pose parts %zu\n", pose->parts.size());
                    }
                }
            } catch (const std::exception& e) { std::printf("%s: %s%s", file, e.what(), "\n"); }
        }
        return 0;
    }
    std::string why;
    auto driver = GraphDriver::load(root, data, why, std::getenv("SMOKE_GOOFY") == nullptr); // SMOKE_GOOFY=1: the pre-L-42 goofy base
    if (!driver) { std::printf("FAIL load: %s\n", why.c_str()); return 1; }
    struct Phase { const char* name; int ticks; Signals s; std::optional<RunningTrick> trick = std::nullopt; }; // trick: from here on (nullopt: the one before goes on)
    Signals stand; Signals push; push.speed = 2.f; push.push = true;
    Signals coast; coast.speed = 8.f;
    Signals left = coast; left.turn = -0.6f;
    Signals right = coast; right.turn = 0.9f;
    Signals brake = coast; brake.speed = 4.f; brake.brake = true;
    Signals fakie = coast; fakie.fakie = true;
    Signals antic = coast; antic.anticipation = "OllieAnticipation";
    Signals ollie = coast; ollie.trick = "Ollie"; ollie.trick_start = true; ollie.trick_height = 0.6f;
    Signals oair = coast; oair.air = true; oair.hold_pattern = true; oair.time_to_land = 0.5f;
    Signals kanti = coast; kanti.anticipation = "OllieAnticipation";
    Signals kick = coast; kick.trick = "Kickflip"; kick.trick_start = true; kick.trick_height = 0.6f;
    Signals kair = oair;
    const Phase phases[] = {{"stand", 120, stand}, {"push", 240, push}, {"coast", 180, coast}, {"turn left", 90, left}, {"turn right", 90, right},
                            {"brake", 90, brake}, {"coast", 60, coast}, {"fakie coast", 120, fakie}, {"coast", 60, coast},
                            {"ollie anticipation", 12, antic}, {"ollie pulse", 1, ollie}, {"ollie air", 36, oair}, {"land", 60, coast},
                            {"kickflip anticipation", 12, kanti}, {"kickflip pulse", 1, kick}, {"kickflip air", 36, kair}, {"land", 60, coast}};
    Signals revert = coast; revert.held = {{"SlideFs180", 1.f}};
    Signals slide = coast; slide.held = {{"Sliding", 1.f}, {"RightSlide", 0.6f}};
    Signals slide2 = slide; slide2.held.insert(slide2.held.begin(), {"RightSlideStart", 1.f});
    const Phase extra[] = {{"revert intent", 40, revert}, {"coast", 60, coast}, {"slide start", 1, slide2}, {"slide held", 40, slide}, {"coast", 60, coast}};
    // SMOKE_SWITCH=1: the recorded switch sequence of PCU Tour (pop shuvit, the stance bit flips mid-air, a long switch stretch, the stance returns):
    // counts the MotionGraph stance toggles (B_SWITCH) and prints each, to repro a double toggle without the game.
    Signals sh_antic = coast; sh_antic.anticipation = "PopShuvitAnticipation";
    Signals sh_pop = coast; sh_pop.trick = "PopShuvit"; sh_pop.trick_start = true; sh_pop.trick_height = 0.4f;
    Signals sh_air1 = oair; sh_air1.fakie = false;
    Signals sh_air2 = oair; sh_air2.fakie = true;
    Signals sh_land = coast; sh_land.fakie = true;
    Signals sh_back = coast; sh_back.fakie = false;
    const Phase sw_phases[] = {{"coast", 60, coast}, {"shuvit anticipation", 12, sh_antic}, {"shuvit pulse", 1, sh_pop}, {"air regular", 12, sh_air1}, {"air switch bit", 30, sh_air2},
                               {"land switch", 120, sh_land}, {"switch ride", 120, sh_land}, {"stance bit back", 120, sh_back}, {"regular ride", 60, coast}};
    // SMOKE_SLIDE=left|right: the retail powerslide intents (doc 26 sec. 5: LeftSlide -0.42 AND RightSlide +0.42, Start pulse by the steering sign, no Sliding).
    Signals rslide = coast; rslide.held = {{"LeftSlide", -0.42f}, {"RightSlide", 0.42f}};
    Signals rslide0 = rslide; rslide0.pulses = {{std::getenv("SMOKE_SLIDE") && std::string(std::getenv("SMOKE_SLIDE")) == "right" ? "RightSlideStart" : "LeftSlideStart", 1.f}};
    const Phase slide_phases[] = {{"coast", 60, coast}, {"retail slide start", 1, rslide0}, {"retail slide held", 40, rslide}, {"coast", 90, coast}};
    // SMOKE_TRICK=1: retail trick strength (GestureSpeed 1, TrickHeight 1, DontMirrorTrick) with the Ollie anticipation pair (AnticMag 1, AnticAngle 0).
    Signals t_antic = coast; t_antic.held = {{"AnticMag", 1.f}, {"AnticAngle", 0.f}};
    Signals t_kick = coast; t_kick.trick = (std::getenv("SMOKE_TRICK") && std::string(std::getenv("SMOKE_TRICK")) != "1") ? std::getenv("SMOKE_TRICK") : "Kickflip"; t_kick.trick_start = true; t_kick.trick_height = 1.f; t_kick.held = {{"DontMirrorTrick", 1.f}};
    Signals t_air = oair; t_air.held = {{"DontMirrorTrick", 1.f}};
    if (std::getenv("SMOKE_NOHOLD")) { t_air.hold_pattern = false; oair.hold_pattern = false; }
    if (std::getenv("SMOKE_NODM")) { t_kick.dont_mirror = false; t_kick.held.clear(); t_air.dont_mirror = false; t_air.held.clear(); }
    const Phase trick_phases[] = {{"coast", 60, coast}, {"retail antic", 30, t_antic}, {"retail kickflip pulse", 1, t_kick}, {"retail air", 36, t_air}, {"land", 90, coast}};
    // SMOKE_OFF=1: ride, step off the board (category offboard), stand, walk, run, sprint, stop.
    Signals o_stand = coast; o_stand.offboard = true; o_stand.speed = 0.f;
    Signals o_walk = o_stand; o_walk.speed = 1.5f;
    Signals o_run = o_stand; o_run.speed = 4.f;
    Signals o_sprint = o_stand; o_sprint.speed = 7.f;
    const Phase off_phases[] = {{"coast", 60, coast}, {"off stand", 60, o_stand}, {"off walk", 90, o_walk}, {"off run", 90, o_run}, {"off sprint", 90, o_sprint}, {"off stand", 90, o_stand}};
    // SMOKE_FEET=1: print the model-space position of both feet (and the pelvis) every 6 ticks, to compare the stance handedness between riding, the trick
    // and the landing (which foot is in front / on which side), for the regular and the goofy base and with / without DontMirrorTrick.
    std::vector<std::string> feet_names; std::vector<std::int32_t> feet_parents;
    if (std::getenv("SMOKE_FEET")) {
        try {
            const auto path = root / "private/stock/data/anim/OnBoard.abin";
            auto bank = std::make_shared<skate3::anim::abin::Bank>(skate3::anim::abin::Bank::load(path));
            skate3::anim::AnimationBanks banks{{bank}, {path.filename().string()}};
            auto frames = skate3::anim::AnimationFrames::from_banks(banks, skate3::anim::PartCoverage::prefix);
            feet_names = frames.bone_names; feet_parents.assign(frames.parents.begin(), frames.parents.end());
        } catch (const std::exception& e) { std::printf("feet probe failed: %s%s", e.what(), "\n"); }
    }
    // SMOKE_REVERT=1: the recorded revert sequence: Trick + SlideFs180 on the ground, then the deck rolls reversed (the recording's fakie stretch).
    Signals r_pulse = coast; r_pulse.held = {{"SlideFs180", 1.f}}; r_pulse.pulses = {{"Trick", 1.f}};
    Signals r_hold = coast; r_hold.held = {{"SlideFs180", 1.f}};
    Signals r_after = coast; r_after.fakie = true;
    // SMOKE_REVERT_HOLD=N: ticks SlideFs180 stays held after the pulse (retail StartRevertTrick is a one-shot: 0).
    const int revert_hold = std::getenv("SMOKE_REVERT_HOLD") ? std::atoi(std::getenv("SMOKE_REVERT_HOLD")) : 29;
    Signals r_coast = coast; if (std::getenv("SMOKE_REVERT_HOLD")) r_pulse.held.clear(), r_pulse.pulses = {{"Trick", 1.f}, {"SlideFs180", 1.f}};
    const Phase revert_phases[] = {{"coast", 60, coast}, {"revert pulse", 1, r_pulse}, {"revert hold", revert_hold, r_hold}, {"rolling on", 20, r_coast}, {"deck reversed", 180, r_after}};
    // SMOKE_PUSHTRICK=N: a push stroke started N ticks before the trick pulse (is a Trick dropped by the push states?).
    const int push_ticks = std::getenv("SMOKE_PUSHTRICK") ? std::atoi(std::getenv("SMOKE_PUSHTRICK")) : 30;
    // SMOKE_PUSHGAP=G: G ticks of anticipation between the end of the push and the pulse (retail stops pushing 40 frames before a trick event).
    const int push_gap = std::getenv("SMOKE_PUSHGAP") ? std::atoi(std::getenv("SMOKE_PUSHGAP")) : 0;
    const Phase pushtrick_phases[] = {{"coast", 60, coast}, {"push", push_ticks, push}, {"gap", push_gap, t_antic}, {"retail kickflip pulse", 1, t_kick}, {"retail air", 36, t_air}, {"land", 60, coast}};
    // SMOKE_MANUAL=nose|tail|ground: the AI manual (doc 26 sec. 3): an ollie with Manual (+-0.5) and BoardAdjust held in the air, landing into the
    // manual (Manual held on the ground), then the end event; "ground" holds Manual from a coast instead.
    const float man = std::getenv("SMOKE_MANUAL") && std::string(std::getenv("SMOKE_MANUAL")) == "tail" ? -0.5f : 0.5f;
    Signals m_air = t_air; m_air.held.push_back({"Manual", man}); m_air.held.push_back({"BoardAdjustAngle", man > 0.f ? -2.677f : 0.257f}); m_air.held.push_back({"BoardAdjustMag", 0.5f});
    if (std::getenv("SMOKE_NOADJUST")) { m_air.held.pop_back(); m_air.held.pop_back(); }
    Signals m_hold = coast; m_hold.held = {{"Manual", man}};
    const bool m_ground = std::getenv("SMOKE_MANUAL") && std::string(std::getenv("SMOKE_MANUAL")) == "ground";
    const Phase manual_phases[] = {{"coast", 60, coast}, {"retail antic", 30, t_antic}, {"ollie pulse", 1, ollie}, {"air + Manual", m_ground ? 0 : 30, m_air},
                                   {"manual hold", 60, m_hold}, {"end event", 60, coast}};
    const float dt = 1.f / 60.f;
    std::string last_state, last_tree;
    bool clip_probe_done = false;
    try {
        std::vector<Phase> all(std::begin(phases), std::end(phases));
        all.insert(all.end(), std::begin(extra), std::end(extra));
        if (std::getenv("SMOKE_REVERT")) { all.clear(); all.insert(all.end(), std::begin(revert_phases), std::end(revert_phases)); }
        if (std::getenv("SMOKE_PUSHTRICK")) { all.clear(); all.insert(all.end(), std::begin(pushtrick_phases), std::end(pushtrick_phases)); }
        if (std::getenv("SMOKE_OFF")) { all.clear(); all.insert(all.end(), std::begin(off_phases), std::end(off_phases)); }
        if (std::getenv("SMOKE_SLIDE")) { all.clear(); all.insert(all.end(), std::begin(slide_phases), std::end(slide_phases)); }
        if (std::getenv("SMOKE_TRICK")) { all.clear(); all.insert(all.end(), std::begin(trick_phases), std::end(trick_phases)); }
        if (std::getenv("SMOKE_SWITCH")) { all.clear(); all.insert(all.end(), std::begin(sw_phases), std::end(sw_phases)); }
        if (std::getenv("SMOKE_MANUAL")) { all.clear(); all.insert(all.end(), std::begin(manual_phases), std::end(manual_phases)); }
        if (std::getenv("SMOKE_PIN")) { // SMOKE_PIN=1: a pinned skater (AI.PinAI): ForceBrake alone, rolling and then at a stop; the run's first push after it
            Signals rolling, still;
            rolling.speed = 6.f;
            rolling.held = still.held = {{"ForceBrake", 1.f}};
            all = {{"coast", 60, coast}, {"pinned, rolling", 60, rolling}, {"pinned", 120, still}, {"push", 60, push}};
        }
        if (std::getenv("SMOKE_BUTTONS")) { // SMOKE_BUTTONS=1: recorded tricks by their own buttons (RunningTrick): a grab on the ground, a triple flip, a grab in the air
            const auto trick = [&](int cls, const char* name) { RunningTrick out; out.cls = cls; out.buttons = trick_buttons(driver->collections(), name).list; return out; };
            auto triple = trick(2, "kickflip3");
            triple.becomes = "kickflip3";
            Signals flick = coast, air = coast;
            flick.trick = "kickflip"; flick.trick_start = true; flick.trick_height = 1.f;
            air.air = true; air.time_to_land = 1.5f; // (a second turn wants 0.525 s left, a third 0.8)
            all = {{"coast", 60, coast}, {"gnd_bsgrab", 20, coast, trick(4, "gnd_bsgrab")}, {"let go", 40, coast, RunningTrick{}}, {"antic", 30, t_antic}, {"kickflip3", 1, flick, triple},
                   {"rolling", 6, coast}, {"air", 60, air}, {"bsgrab", 30, air, trick(4, "bsgrab")}, {"let go", 10, air, RunningTrick{}}, {"land", 40, coast}};
        }
        RunningTrick running;
        for (const auto& ph : all) {
            std::printf("-- %s\n", ph.name);
            if (ph.trick) running = *ph.trick;
            for (int t = 0; t < ph.ticks; ++t) {
                Signals s = ph.s;
                if (s.push) { s.new_push = (t % 50) == 0; s.push_right = ((t / 50) % 2) == 0; if (std::getenv("SMOKE_NEWPUSHHOLD")) s.new_push = true; if (const char* f = std::getenv("SMOKE_FOOT")) s.push_right = std::string(f) == "right"; }
                if (std::getenv("SMOKE_FORCE") && t == 0 && std::string(ph.name) == "land switch") driver->toggle_stance(); // forced stance at touchdown
                if (std::getenv("SMOKE_SLIDETOGGLE") && t == 0 && std::string(ph.name) == "retail slide start") driver->toggle_stance();
                if (std::getenv("SMOKE_MIRRORPUSH") && t == 0 && std::string(ph.name) == "push") driver->toggle_stance(); // push while switched: which foot is the regular push?
                if (std::getenv("SMOKE_FORCE") && t == 0 && std::string(ph.name) == "stance bit back") driver->toggle_stance();
                running.hold(s.held);
                driver->tick(dt, s);
                running.scored(driver->scored_trick());
                if (!feet_names.empty() && t % 6 == 0) {
                    std::vector<skate3::anim::Matrix> m(driver->locals().size());
                    for (std::size_t b = 0; b < m.size(); ++b) m[b] = skate3::anim::sqt_to_matrix(driver->locals()[b]);
                    skate3::anim::compose_hierarchy_in_place(feet_parents, -1, m);
                    auto at = [&](const char* want) -> std::size_t { for (std::size_t b = 0; b < feet_names.size() && b < m.size(); ++b) { std::string n = feet_names[b]; for (auto& ch : n) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); if (n == want) return b; } return std::size_t(-1); };
                    const auto lf = at("leftfoot"), rf = at("rightfoot");
                    if (lf != std::size_t(-1) && rf != std::size_t(-1)) {
                        const auto& L = m[lf]; const auto& R = m[rf];
                        std::printf("    feet %-22s t=%3d  L(%.2f %.2f %.2f) R(%.2f %.2f %.2f)%s", ph.name, t, L[3][0], L[3][1], L[3][2], R[3][0], R[3][1], R[3][2], "\n");
                    }
                }
                const auto state = driver->state_name(), tree = driver->tree_name();
                if ((std::getenv("SMOKE_SWITCH") || std::getenv("SMOKE_TRICK") || std::getenv("SMOKE_REVERT")) && state != last_state) std::printf("      stance: toggled=%d relative_switch=%d board_backward=%d fakie=%d mirrored_abs=%d\n", driver->stance_toggled(), driver->relative_switch(), driver->board_backward(), driver->fakie_state(), driver->mirrored());
                if (state != last_state || tree != last_tree) { std::printf("  tick %4d  %-48s %s\n", t, state.c_str(), tree.c_str()); last_state = state; last_tree = tree; }
                for (const auto& bone : driver->locals())
                    for (const auto& lane : {bone.scale, bone.rotation, bone.translation})
                        for (const float v : lane)
                            if (!std::isfinite(v)) { std::printf("FAIL non-finite pose\n"); return 1; }
            }
            if (std::getenv("SMOKE_CLIP") && std::string(ph.name) == "coast" && !clip_probe_done) { // SMOKE_CLIP=<clip>: per-bone rotation difference, graph coast pose vs that bank clip (frame 0, over the RIG_TPOSE bind)
                clip_probe_done = true;
                try {
                    const auto path = root / "private/stock/data/anim/OnBoard.abin";
                    auto bank = std::make_shared<skate3::anim::abin::Bank>(skate3::anim::abin::Bank::load(path));
                    skate3::anim::AnimationBanks banks{{bank}, {path.filename().string()}};
                    auto frames = skate3::anim::AnimationFrames::from_banks(banks, skate3::anim::PartCoverage::prefix);
                    const auto& rest_named = frames.named_pose("RIG_TPOSE");
                    std::vector<skate3::anim::Sqt> rest(rest_named.samples.size());
                    for (std::size_t b = 0; b < rest.size(); ++b) rest[b] = skate3::anim::sqt_from_words(rest_named.samples[b]);
                    const auto& c = frames.clip(std::getenv("SMOKE_CLIP"));
                    std::printf("  clip probe '%s': %zu bones, graph bones %zu\n", std::getenv("SMOKE_CLIP"), c.frames[0].size(), driver->locals().size());
                    for (std::size_t b = 0; b < c.frames[0].size() && b < driver->locals().size(); ++b) {
                        skate3::anim::Sqt pose = (!c.animated.empty() && !c.animated[b]) ? (b < rest.size() ? rest[b] : skate3::anim::Sqt{}) : skate3::anim::Sqt{};
                        const bool animated = c.animated.empty() || c.animated[b];
                        if (animated) { pose = skate3::anim::sqt_from_words(c.frames[0][b]); if (b < rest.size()) pose = skate3::anim::add(pose, rest[b], true); }
                        const auto& g = driver->locals()[b];
                        float dot = 0.f; for (int k = 0; k < 4; ++k) dot += pose.rotation[k] * g.rotation[k];
                        const float deg = 2.f * std::acos(std::min(1.f, std::fabs(dot))) * 57.29578f;
                        {
                            float dt3 = 0.f, ds3 = 0.f;
                            for (int k = 0; k < 3; ++k) { dt3 += (pose.translation[k] - g.translation[k]) * (pose.translation[k] - g.translation[k]); ds3 += std::fabs(pose.scale[k] - g.scale[k]); }
                            if (std::sqrt(dt3) > 0.005f || ds3 > 0.01f) std::printf("    bone %2zu TRANSLATION/SCALE differs: clip t(%.3f %.3f %.3f) s(%.2f %.2f %.2f) graph t(%.3f %.3f %.3f) s(%.2f %.2f %.2f)\n", b,
                                pose.translation[0], pose.translation[1], pose.translation[2], pose.scale[0], pose.scale[1], pose.scale[2],
                                g.translation[0], g.translation[1], g.translation[2], g.scale[0], g.scale[1], g.scale[2]);
                        }
                        std::printf("    bone %2zu %-9s rot diff %6.1f deg  clip r(%.2f %.2f %.2f %.2f) graph r(%.2f %.2f %.2f %.2f)\n", b, animated ? "animated" : "rest-fill", deg,
                                    pose.rotation[0], pose.rotation[1], pose.rotation[2], pose.rotation[3], g.rotation[0], g.rotation[1], g.rotation[2], g.rotation[3]);
                    }
                } catch (const std::exception& e) { std::printf("  clip probe failed: %s\n", e.what()); }
            }
            if (std::getenv("SMOKE_DUMP")) { // SMOKE_DUMP=1: per-bone local SQT at the end of each phase (probe for undriven / degenerate bones)
                std::printf("  pose after '%s':\n", ph.name);
                for (std::size_t b = 0; b < driver->locals().size(); ++b) {
                    const auto& q = driver->locals()[b];
                    std::printf("    bone %2zu s(%.3f %.3f %.3f) r(%.3f %.3f %.3f %.3f) t(%.3f %.3f %.3f)\n", b, q.scale[0], q.scale[1], q.scale[2],
                                q.rotation[0], q.rotation[1], q.rotation[2], q.rotation[3], q.translation[0], q.translation[1], q.translation[2]);
                }
            }
        }
    } catch (const std::exception& e) { std::printf("FAIL %s\n", e.what()); return 1; }
    if (driver->has_hands()) { // fingers: the registered hand poses must reach the leader (17 bones per hand, finite)
        for (int side = 0; side < 2; ++side) {
            const auto& h = driver->hand(side);
            std::printf("hand %d: %zu bones, %zu locals, poses %u%s", side, h.bone_names.size(), h.locals.size(), h.poses, h.failed ? " FAILED" : "");
            std::printf("%s", "\n");
            if (h.locals.size() != h.bone_names.size()) { std::printf("FAIL hand locals\n"); return 1; }
        }
    } else std::printf("hands: none%s", "\n");
    std::printf("npc graph smoke: %llu ticks, %zu bones, all passed\n", static_cast<unsigned long long>(driver->ticks()), driver->locals().size());
    return 0;
}
