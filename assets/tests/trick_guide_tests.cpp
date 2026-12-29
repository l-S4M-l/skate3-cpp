// SPDX-License-Identifier: GPL-3.0-only
// ==== trick guide ==== the demonstration's retail inputs, read from the user's game data at run time (trick_guide.hpp,
// research/TRICK_GUIDE.md): the DIST_TrickGuide stage (miscload.big), the ViewScene camera tracks (scene.big data/scene/ice_000.bin)
// and the clips' entry names (scene.big data/scene/trickguide/); and the stick and button pictures of the guide and of the challenges'
// tutorial callouts (db.big TrickButtonInputs).
// Usage: skate3_trick_guide_tests <game data folder (big/miscload.big, big/scene.big)>
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/assets/trick_guide.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <tuple>

using namespace skate3::assets;

namespace {
int failures = 0;
void fail(const std::string& what) {
    ++failures;
    std::cerr << "FAIL " << what << '\n';
}
bool near(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: skate3_trick_guide_tests <game data folder>\n";
        return 2;
    }
    const std::filesystem::path data = argv[1], big = data / "big";
    if (trick_guide::scene_hash(std::string(argv[0]).empty() ? "" : "ViewScene") != 0x7F298808u) fail("ViewScene hash"); // run time, not folded

    // the camera tracks: 21 takes = trickbook_camera_tracks 0..20
    std::vector<std::string> notes;
    const auto tracks = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::kViewScene, &notes);
    for (const auto& n : notes) std::cout << "note: " << n << '\n';
    if (tracks.size() != 21) fail("camera tracks: " + std::to_string(tracks.size()) + ", want 21");
    if (tracks.size() == 21) {
        const auto& t0 = tracks[0];
        if (!near(t0.length, 4.43333, 1e-4)) fail("track 0 length " + std::to_string(t0.length));
        if (t0.camera.count() != 1 || !near(t0.camera.keys[0].lens, 58.5484, 1e-3)) fail("track 0 lens");
        if (!near(trick_guide::time_scale(t0, 0.5), 0.75, 1e-6)) fail("track 0 TIME_SCALE");
        if (!t0.loop_param || !near(*t0.loop_param, 65098.0 / 65535.0, 1e-9)) fail("track 0 TrickGuideLoop boundary");
        const auto& s0 = t0.camera.intervals[0].selectors;
        if (s0.eye_space != 2 || s0.look_space != 2 || s0.eye_avatar != 5 || s0.look_avatar != 5) fail("track 0 selectors");
        // space 2, avatar 5 (TrickbookPlayerAtZeroY): the player's position with y = 0 plus the key's offset (ICE x, y, z = skate z, x, y)
        const auto pose = trick_guide::evaluate(t0, 0.5, {{1.f, 2.f, 3.f}});
        const auto& k = t0.camera.keys[0];
        if (!near(pose.eye[0], 1.f + k.eye.y, 1e-4) || !near(pose.eye[1], k.eye.z, 1e-4) || !near(pose.eye[2], 3.f + k.eye.x, 1e-4)) fail("track 0 eye");
        if (!near(pose.look[1], k.look.z, 1e-4)) fail("track 0 look");
        const auto& t3 = tracks[3]; // airs: the eye in world space, the look on Entity0 (the skater, its height kept)
        if (t3.camera.count() != 2 || t3.camera.intervals[0].selectors.eye_space != 1 || t3.camera.intervals[0].selectors.look_avatar != 7) fail("track 3 selectors");
        const auto p3 = trick_guide::evaluate(t3, 0.0, {{1.f, 2.f, 3.f}});
        if (!near(p3.eye[0], t3.camera.keys[0].eye.y, 1e-4)) fail("track 3 world eye");
        if (!near(p3.look[1], 2.f + t3.camera.keys[0].look.z, 1e-4)) fail("track 3 look keeps the skater's height");
        if (tracks[19].loop_param || tracks[19].time) fail("track 19 (ambient) has no loop and no TIME_SCALE");
        if (!tracks[18].loop_param || !near(*tracks[18].loop_param, 65031.0 / 65535.0, 1e-9)) fail("track 18 TrickGuideLoop boundary");
        for (std::size_t i = 0; i < tracks.size(); ++i)
            if (!tracks[i].cubic) fail("track " + std::to_string(i) + ": not all cubic");
    }

    // a replay's take (SPACE 3 the scene's frame, SPACE 2 around the skater): photo_anywhere_located stands 1 m over its place, whatever
    // way that is turned, and looks at the hips; Replay_Generic_Med looks at a point over the skater's feet, not over his hips
    {
        const trick_guide::Avatars around{{1.f, 2.f, 3.f}, std::array<float, 16>{0.f, 0.f, -1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 10.f, 20.f, 30.f, 1.f}};
        const auto located = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("photo_anywhere_located"));
        const auto generic = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("Replay_Generic_Med_Med"));
        if (located.empty() || generic.empty()) fail("no replay takes");
        else {
            const auto photo = trick_guide::evaluate(located[0], 0.5, around);
            if (!near(photo.eye[0], 10., 1e-3) || !near(photo.eye[1], 21., 0.01) || !near(photo.eye[2], 30., 1e-3)) fail("located photo: eye " + std::to_string(photo.eye[1]));
            if (!near(photo.look[0], 1., 1e-3) || !near(photo.look[1], 2., 1e-3) || !near(photo.look[2], 3., 1e-3)) fail("located photo: look");
            const auto replay = trick_guide::evaluate(generic[0], 0.5, around);
            if (!near(replay.eye[0], 10., 0.01) || !near(replay.eye[1], 21.47, 0.01) || !near(replay.eye[2], 30., 0.01)) fail("generic replay: eye " + std::to_string(replay.eye[1]));
            if (!near(replay.look[0], 1., 0.01) || !near(replay.look[1], 2. - 0.921 + 0.777, 0.01) || !near(replay.look[2], 3., 0.01)) fail("generic replay: look " + std::to_string(replay.look[1]));
        }
    }
    // a scene's camera: a pro's intro zooms by LENS_LENGTH_AUX, eased at both ends (TANGENT_LENS 0), with a hand shake and a near plane of its
    // own; a photo's intro ends with the camera tilted
    {
        const auto pro = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("07_ProChallenge_Dyrdek"));
        const auto photo = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("photo_indu_01"));
        if (pro.empty() || !pro[0].lens || pro[0].lens->count() != 5 || photo.empty()) fail("no intro takes");
        else {
            const auto& zoom = *pro[0].lens;
            const auto at = [&](double part) { return trick_guide::evaluate(pro[0], zoom.start(1) + part * (zoom.end(1) - zoom.start(1)), {}); };
            const auto wide = at(-1.);
            if (!near(wide.lens, 50.871, 1e-3) || !near(at(.25).lens, 50.871 + .15625 * 54.7016, 1e-2) || !near(at(1.5).lens, 105.5726, 1e-3)) fail("a pro's intro: its zoom");
            if (!near(wide.near_plane, .1964, 1e-4) || wide.shake.type != 6.f || !near(wide.shake.amplitude, 44. / 127., 1e-6) || !near(wide.shake.frequency, 58. / 127., 1e-6))
                fail("a pro's intro: near plane and shake");
            const auto last = trick_guide::evaluate(photo[0], 1., {});
            if (!near(last.dutch * 360., -17.8, .05) || !near(last.near_plane, .1476, 1e-4) || !near(last.lens, 35.5161, 1e-3) || last.shake.type != 0.f) fail("a photo's intro: its tilt");
        }
    }
    // an edited scene: the first Skate School lesson's intro is cut together from five pieces of four takes, its time jumps with each cut and it ends
    // with the last one, after half of its takes' length; its sounds run on
    {
        const auto lesson = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("tut_sksc_01"));
        const std::vector<std::size_t> order{2, 3, 0, 0, 1};
        if (lesson.size() != 4 || lesson[0].edit.size() != order.size()) fail("tut_sksc_01: its edit");
        else {
            const auto& edit = lesson[0].edit;
            for (std::size_t i = 0; i < order.size(); ++i)
                if (edit[i].track != order[i]) fail("tut_sksc_01: piece " + std::to_string(i) + " shows take " + std::to_string(edit[i].track));
            if (!near(edit[0].from, .564, .001) || !near(edit[0].to, 5.421, .001) || !near(edit[4].from, 18.788, .001) || !near(edit[4].to, 20.376, .001)) fail("tut_sksc_01: its moments");
            std::size_t piece = 0;
            double time = edit[0].from, before = 0.;
            for (int step = 0; time < edit[piece].to; ++step) {
                if (!near(lesson[0].run(piece, time), before, 1e-6)) fail("tut_sksc_01: its sounds are moved by a cut");
                time += .05;
                before += .05;
                while (lesson[0].cut(piece, time)) if (time < edit[piece].from || time > edit[piece].from + .05) fail("tut_sksc_01: a cut lands wrong");
                if (step > 1000) break;
            }
            if (piece != 4 || !near(before, 11.37, .05)) fail("tut_sksc_01: ends after " + std::to_string(before) + " s");
        }
        const auto koston = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("14_ProChallenge_Koston"));
        if (koston.size() != 2 || koston[0].edit.size() != 3 || koston[0].edit[1].track != 1 || !near(koston[0].edit[2].from, 21.799, .001)) fail("14_ProChallenge_Koston: its edit");
        // the picture: its second piece begins white (brightness 1) and clears within a fifth of a second
        else if (!koston[1].brightness || !near(koston[1].brightness->at(20.137 / koston[1].length).second[0], .92, .05) || koston[1].brightness->at(.66).second[0] != 0.f) fail("14_ProChallenge_Koston: its flash");
        // what is out of focus: a Hall of Meat's intro blurs its far background a little, a celebration nearly everything once its results are up, a photo what is
        // well behind the skater, but only as far as the picker's X asks for it
        const auto blur = [&](const char* scene, double param) {
            const auto takes = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash(scene));
            if (takes.empty()) { fail(std::string(scene) + ": no take"); return trick_guide::CameraPose{}; }
            return trick_guide::evaluate(takes[0], param, {.player = {3.f, 1.f, 4.f}});
        };
        const auto sign = blur("HOM_dwtn_01", .5), party = blur("RaceEnd_TiredSkaters", .5), photo = blur("photo_generic_mid", .5);
        if (!sign.blur || !near(sign.blur->from, 136.8, .3) || sign.blur->full != sign.blur->from || !near(sign.blur->strength, .09, .01)) fail("HOM_dwtn_01: its focus");
        if (!party.blur || !near(party.blur->from, .19, .02) || !near(party.blur->full, 2.19, .02) || !near(party.blur->strength, .2, .01)) fail("RaceEnd_TiredSkaters: its focus");
        const double away = std::hypot(photo.look[0] - photo.eye[0], photo.look[1] - photo.eye[1], photo.look[2] - photo.eye[2]);
        if (!photo.blur || !near(photo.blur->from, away / 2. + 10.07, .02) || photo.blur->strength != 0.f) fail("photo_generic_mid: its focus");
        if (blur("highlight_generic_left", .5).blur) fail("highlight_generic_left: a take without a focus blurs");
        // an Own the Spot's intro: the bloom's threshold falls into each cut, which washes the picture out, and the second shot is grey
        const auto spot = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("ots_univ_01_intro"));
        if (spot.empty() || !spot[0].bloom || !spot[0].saturate) fail("ots_univ_01_intro: its colours");
        else {
            const auto& bloom = *spot[0].bloom;
            if (!bloom.intervals[0].selectors.on || !near(bloom.value(0.).threshold, 1.4, .02) || !near(bloom.value(.0989).threshold, .601, .02) || !near(bloom.value(.1231).threshold, -.23, .05) ||
                !near(bloom.value(.1422).threshold, 1.4, .02) || bloom.value(.05).intensity != 1.f) fail("ots_univ_01_intro: its flashes");
            if (spot[0].saturate->at(.05).first[0] != 0 || spot[0].saturate->at(.2).first[0] != 1 || spot[0].saturate->at(.2).second[1] != -1.f) fail("ots_univ_01_intro: its grey shots");
        }
    }
    // the flashes of a photo: those the picker offers, and the ones that leave a copy of the skater standing (a "sequence" photo's)
    for (const auto& [scene, shots, copies] : {std::tuple{"photo_generic_mid", 8u, 0u}, std::tuple{"photo_generic_seq_wide", 0u, 8u}}) {
        const auto take = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash(scene));
        if (take.empty() || take[0].photo_marks.size() != shots || take[0].copy_marks.size() != copies) fail(std::string(scene) + ": flashes");
    }
    // a contest's opening stands for a second under each team's card, in all of its takes; a celebration opens the results and loops
    {
        const auto shows = [](const trick_guide::CameraTrack& take, int id) { return std::ranges::any_of(take.overlays, [&](const auto& o) { return o.second == id; }); };
        const auto opening = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("dom_intro"));
        if (opening.size() != 4) fail("dom_intro: " + std::to_string(opening.size()) + " takes");
        for (const auto& take : opening)
            if (take.stands.size() != 2 || take.jump || !near(take.stands[0][0], 3.22, 0.01) || !near(take.stands[1][0], 6.07, 0.01) || !near(take.stands[0][1], 1., 1e-6) ||
                !near(take.stands[1][1], 1., 1e-6) || !shows(take, 20) || !shows(take, 21)) fail("dom_intro: stands and team cards");
        const auto won = trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("Win_Med_2_SurprisedWin"));
        if (won.empty() || !won[0].stands.empty() || !won[0].jump || !near((*won[0].jump)[0], 26.79, 0.01) || !near((*won[0].jump)[1], 410. / 30., 1e-6) || !shows(won[0], 17))
            fail("Win_Med_2_SurprisedWin: results and loop");
    }

    // the scene files are the newest of the game's and its packs' (the Maloof pack's has 16 scenes more than the game's 503)
    {
        const auto& directory = trick_guide::scene_file(big / "miscboot.big", "scene");
        const auto packs = find_dlc_bigs();
        const bool maloof = std::ranges::any_of(packs, [](const auto& p) { return p.filename().string().starts_with("maloof"); });
        if (directory.size() < 16 || (directory[10] << 8 | directory[11]) < (maloof ? 519 : 503)) fail("the scene directory is not the newest one");
        if (maloof && trick_guide::load_camera_tracks(big / "scene.big", trick_guide::scene_hash("DLC_Maloof_overview_01")).size() != 1) fail("no camera take for the Maloof pack's scene");
    }

    // the clips' entries
    if (trick_guide::anim_entry("trickguide_kickflip_01") != "data/scene/trickguide/trickguide_kickflip_011.abin") fail("anim entry name");
    try {
        const BigArchive scene(big / "scene.big");
        for (const char* anim : {"trickguide_fs_noseblunt_01", "trickguide_kickflip_01", "trickguide_bindpose"})
            if (!scene.find(trick_guide::anim_entry(anim))) fail(std::string("scene.big has no clip for ") + anim);
    } catch (const std::exception& e) {
        fail(std::string("scene.big: ") + e.what());
    }

    // the pictures
    const auto db = load_attrib_database(big / "db.big");
    const auto row = [&](std::string_view name) {
        std::string out;
        const auto value = trick_input_row(trick_inputs(db, name));
        for (const auto& item : value.object->items) out += item.to_string() + ' ';
        return out.substr(0, out.find_last_not_of(' ') + 1);
    };
    if (const auto got = row("Tutorial_Bail"); got != "4  L_Trigger Plus  R_Trigger Plus  L3_Click Plus  R3_Click") fail("bail picture: " + got); // (any case)
    if (const auto got = row("kickflip"); got != "1 ollie_kickflip") fail("kickflip picture: " + got);
    if (const auto got = row("nocomply"); got != "2  A Arrow ollie") fail("no comply picture: " + got);
    if (const auto got = row(""); got != "0") fail("no picture: " + got);

    // the stage
    if (!trick_guide::set_available(big)) fail("miscload.big has no DIST_TrickGuide");
    else {
        std::size_t unresolved = 0;
        const auto map = trick_guide::load_set(big, false, &unresolved);
        if (map.materials.size() != 7 || map.geometry.indices.size() / 3 != 1122) fail("stage: " + std::to_string(map.materials.size()) + " materials, " +
                                                                                   std::to_string(map.geometry.indices.size() / 3) + " triangles");
        if (unresolved != 0) fail("stage: unresolved texture slots");
        if (map.geometry.collision.empty() || map.name != trick_guide::kSetName) fail("stage collision / name");
        // the sky.default dome (skybox1) is drawn as a sky: family 40, position and uv only (as load_world_sky), no collision
        bool dome = false;
        for (std::size_t m = 0; m < map.materials.size(); ++m)
            if (map.materials[m].retail && map.materials[m].retail->shader.starts_with("sky.")) {
                dome = true;
                if (map.materials[m].retail->family != 40) fail("stage sky: family");
                for (const auto& v : map.geometry.vertices)
                    if (v.material == m + 1 && (v.normal[0] != 0.f || v.normal[1] != 0.f || v.normal[2] != 0.f)) { fail("stage sky: vertex kept its normal"); break; }
            }
        if (!dome) fail("stage: no sky.* material");
        if (map.geometry.collision.size() >= map.geometry.indices.size() / 3) fail("stage: the dome is collision");
    }
    std::cout << (failures ? "TRICK_GUIDE_TESTS FAILED " + std::to_string(failures) : std::string("TRICK_GUIDE_TESTS OK")) << '\n';
    return failures ? 1 : 0;
}
