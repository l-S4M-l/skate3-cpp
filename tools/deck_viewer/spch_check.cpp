// SPDX-License-Identifier: GPL-3.0-only
// skate3_spch_check: read-only check of the speech projects' event databases and banks (spch_speech.hpp) against the
// game's own archives. Prints counts, and for a mission speech id the sentence drawn and each sample's decode result.
// Never writes game bytes.
//
//   skate3_spch_check <data dir> [--language english] [--mission ID [--parm INDEX:MASK ...] [--draws N]]
//   skate3_spch_check <data dir> --reactions    what the game's own voice lines ask for (challenge_reactions.hpp) against what there is
#include "challenge_reactions.hpp"
#include "spch_speech.hpp"

#include "skate3/assets/challenge_db.hpp"
#include "skate3/assets/trick_guide.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace skate3::viewer;

namespace {
// ==== career story ==== a line, its words (parameters 2 to 5) and who has a sentence for them: of the announcers 1 Cuz, 2 Cyrus; of the camera man's
// lines 1 the camera man, 2 Reda, 4 the Skate Coach
struct Ask { int id; std::array<std::uint32_t, 4> words; std::uint32_t speakers; const char* pro = nullptr; };

int check_reactions(const std::filesystem::path& data) {
    const spch_speech::Project camera(data / "audio" / "english" / "cameramanspeech.big", "cameraman"), announcer(data / "audio" / "english" / "announcerspeech.big", "announcer");
    const skate3::assets::ChallengeDb game(data / "big" / "db.big");
    const auto* db = game.vault("data/db/skatercollections");
    if (!db) { std::printf("REACTIONS: no records\n"); return 1; }
    int wrong = 0;
    const auto expect = [&](bool ok, const std::string& what) { if (!ok) { ++wrong; std::printf("REACTIONS: %s\n", what.c_str()); } };
    const auto limits = reactions::read_limits(*db);
    expect(limits && (*limits)[reactions::line_announcer] == 200.f && (*limits)[reactions::air_height] > 1.9f && (*limits)[reactions::remind_line] == 8533.f, "the thresholds are not read");
    const auto trick = [&](const char* name) { return reactions::read_trick(*db, name); };
    const auto named = [&](const char* name) { const auto t = trick(name); return std::array<std::uint32_t, 4>{t.name, t.name_two}; };
    expect(trick("fingerflip_class").finger_flip && trick("latekickflip").late_flip && trick("stalegrab_down").held && !trick("stalegrab").held && trick("fs_smith").side == 1 && trick("bs_smith").side == 2 && trick("kickflip").tier,
           "the tricks are not read");
    std::vector<Ask> announcers{{412, {}, 3}, {414, {}, 3}, {427, {}, 3}, {431, {}, 3}, {432, {}, 3}, {445, {}, 3}, {487, {}, 3}, {490, {}, 3}, {320, {}, 3}, {321, {}, 3}, {479, {}, 3}, {348, {}, 3},
        {453, {}, 2}, {456, {}, 1}, {475, {}, 1}, {477, {}, 1}, {441, {}, 1}, {419, {1}, 2}, {419, {0}, 0}, {314, {1}, 2}, {314, {2}, 3}, {314, {4}, 2}, {478, {1}, 1}, {452, {1}, 3}, {454, {1}, 3}, {472, {1}, 3},
        {473, {1}, 3}, {496, {9}, 3}, {496, {10}, 3}, {496, {12}, 3}, {426, {0, 1}, 3}, {489, {0, 1}, 2}, {411, {0, 0, 1}, 3}, {450, {0, 1, 1}, 3}, {450, {0, 4, 1}, 3}, {480, {0, 4}, 2},
        // a trick by its name, landed and failed
        {443, named("grind5050"), 3}, {443, named("kickflip"), 2}, {443, named("hardflip"), 1}, {443, named("stalegrab"), 1}, {471, named("kickflip"), 2}, {471, named("hardflip"), 0},
        // a pro by its name; of two teams the right one, and what else the round wants to hear
        {411, {}, 3, "chris_haslam"}, {411, {}, 3, "eric_koston"}, {411, {}, 3, "lizard_king"}, {411, {}, 1, "darren_navarette"}, {411, {}, 1, "colin_mckay"}, {411, {}, 2, "brayden_szafranski"},
        {411, {}, 2, "mike_carroll"}, {450, {0, 0, 1}, 3, "mike_carroll"}, {450, {0, 0, 4}, 2, "chris_cole"}, {450, {0, 0, 1}, 0, "chris_cole"}, {450, {0, 0, 0x100}, 2, "eric_koston"},
        {426, {0, 0, 0, 1}, 3, "chris_cole"}, {426, {0, 0, 0, 4}, 3, "chris_cole"}, {426, {}, 0, "chris_cole"}, {480, {}, 1, "danny_way"}};
    for (const std::uint32_t size : {1u, 2u, 4u})
        for (const int id : {417, 422, 347, 313, 315, 451, 488}) announcers.push_back({id, {size}, 3});
    for (const std::uint32_t size : {1u, 2u, 4u}) for (const int id : {440, 476}) announcers.push_back({id, {size}, 1});
    for (const int id : {451, 488}) announcers.push_back({id, {8}, 3});
    for (const std::uint32_t team : {0x1u, 0x20u, 0x40u, 0x80u}) announcers.push_back({499, {team}, team == 1u ? 3u : 1u});
    for (const std::uint32_t team : {0x2u, 0x4u, 0x8u, 0x10u, 0x100u, 0x200u}) for (const int id : {499, 498}) announcers.push_back({id, {team, 1}, 2});
    for (const auto& [sponsor, who] : {std::pair{1u, 1u}, {2u, 3u}, {4u, 1u}, {0x10u, 2u}}) announcers.push_back({433, {sponsor}, who});
    const std::vector<Ask> camera_man{{701, {}, 3}, {702, {4}, 7}, {702, {}, 0}, {703, {}, 3}, {704, {}, 1}, {705, {~0u}, 3}, {705, {}, 0}, {712, {}, 3}, {713, {}, 3}, {716, {}, 3}, {817, {}, 3}, {818, {}, 3},
        {835, {}, 7}, {837, {}, 7}, {1002, {}, 2}, {1005, {}, 2}, {1014, {}, 2}, {101, {1}, 3}, {101, {2}, 3}, {101, {4}, 3}, {104, {1}, 3}, {104, {2}, 3}, {104, {4}, 3}, {104, {8}, 2}};
    std::mt19937 random(12345u);
    std::size_t asked = 0;
    for (const auto* asks : {&std::as_const(announcers), &camera_man})
        for (const auto& ask : *asks)
            for (const std::uint32_t who : {1u, 2u, 4u}) {
                if (who == 4u && asks == &announcers) continue;
                const auto& project = asks == &announcers ? announcer : camera;
                std::array<std::uint32_t, 8> parameters{0u, who, ask.words[0], ask.words[1], ask.words[2], ask.words[3]};
                if (ask.id == 101 || ask.id == 104) std::swap(parameters[1], parameters[2]);
                const bool said = !(ask.pro ? project.pick_named(ask.id, 34 + static_cast<int>(who), ask.pro, random, parameters) : project.pick(ask.id, parameters, random)).empty();
                expect(said == ((ask.speakers & who) != 0), "line " + std::to_string(ask.id) + (ask.pro ? " about " + std::string(ask.pro) : "") + ", first word " + std::to_string(ask.words[0]) + ", speaker " +
                    std::to_string(who) + (said ? ": has a sentence" : ": no sentence"));
                ++asked;
            }
    // the pros of the story's 1-Ups: the letter just given, how far ahead, how hard; nothing without it
    const spch_speech::Project cast(data / "audio" / "english" / "maincastspeech.big", "maincast");
    for (const int pro : {1, 2, 18, 19})
        for (const auto& [line, word, ending] : {std::tuple{1223, 1u, "_1"}, std::tuple{1205, 4u, "_high"}, std::tuple{1207, 1u, "_easy"}, std::tuple{1215, 2u, "_medm"}, std::tuple{1216, 4u, "_hard"}}) {
            const auto said = cast.pick_speaker(line, pro, random, std::array<std::uint32_t, 4>{0u, 0u, 0u, word});
            expect(!said.empty() && said.front().bank.ends_with(ending) && cast.pick_speaker(line, pro, random, std::array<std::uint32_t, 4>{}).empty(), "line " + std::to_string(line) + " of " + std::to_string(pro) +
                " says " + (said.empty() ? "nothing" : said.front().bank));
            ++asked;
        }
    // the cutscenes: the announcers' cheer, the pros' talk at a race's start and after a win, and the recordings, found by who speaks and id, with the sound tracks of post.big
    const spch_speech::Project street(data / "audio" / "english" / "livingworldspeech.big", "livingworld");
    for (const int who : {1, 2}) expect(!announcer.pick(491, std::array<std::uint32_t, 2>{0u, static_cast<std::uint32_t>(who)}, random).empty(), "announcer " + std::to_string(who) + " does not cheer");
    for (const int line : {901, 910}) {
        for (const int pro : {3, 4, 7, 15, 28}) expect(!cast.pick_speaker(line, pro, random).empty(), "line " + std::to_string(line) + " of " + std::to_string(pro) + ": no sentence");
        for (int voice = 89; voice <= 96; ++voice) expect(!street.pick_speaker(line, voice, random).empty(), "line " + std::to_string(line) + " of the street voice " + std::to_string(voice) + ": no sentence");
    }
    nis_speech::Bank recordings(data / "audio" / "english" / "nis.big");
    for (const auto& [speaker, id] : {std::pair{36, 7253}, {36, 7257}, {36, 7279}, {35, 7331}, {31, 5000}, {30, 8533}, {99, 6046}, {99, 9104}}) expect(recordings.has(speaker, id), "no recording " + std::to_string(speaker) + '_' + std::to_string(id));
    for (const auto& [speaker, id] : {std::pair{39, 5000}, {99, 7253}, {35, 7279}}) expect(!recordings.has(speaker, id), "a recording " + std::to_string(speaker) + '_' + std::to_string(id));
    for (const auto& [track, channels] : {std::pair{9104, 5u}, {9126, 6u}, {9112, 3u}}) {
        const auto clip = recordings.decode(99, track);
        expect(clip && clip->channels == channels && clip->peak > .01f, "the sound track " + std::to_string(track) + " does not play");
        if (clip) std::printf("  sound track %s: %u channels, %.1f s, peak %.2f\n", clip->name.c_str(), clip->channels, clip->frames() / static_cast<double>(clip->rate), clip->peak);
    }
    // the subtitles: every scene's list names its texts by their hash
    {
        const skate3::assets::BigArchive lists(std::filesystem::path(data) / "fe" / "subtitles" / "subtitles.big");
        const auto* cardiel = lists.find("02_prochallenge_cardiel.sub");
        const auto rows = cardiel ? lists.read(*cardiel) : std::vector<std::uint8_t>{};
        const auto text = skate3::assets::trick_guide::scene_hash("SUBTITLE_NIS_99_6328_PRO-PHIL-NIS_1_10");
        expect(lists.entries().size() == 186 && rows.size() == 56 && rows[0] == 43 && rows[1] == 0 && (std::uint32_t(rows[4]) | std::uint32_t(rows[5]) << 8 | std::uint32_t(rows[6]) << 16 | std::uint32_t(rows[7]) << 24) == text,
               "the first words of John Cardiel's scene, after 4.3 s");
    }
    // how loud each voice is to be
    const spch_speech::VoiceLevels levels(*db);
    for (const auto& [kind, who, park, wanted] : {std::tuple{3u, 35, false, 1.1f}, {3u, 36, false, 1.25f}, {3u, 35, true, .9f}, {3u, 36, true, 1.f}, {2u, 40, false, 1.2f}, {2u, 30, false, 1.1f}, {2u, 31, false, 1.f},
             {4u, 31, false, .85f}, {4u, 14, false, .43f}, {4u, 36, false, 1.15f}, {0u, 14, false, .68f}, {0u, 1, false, .75f}, {4u, 104, false, 1.f}})
        expect(std::abs(levels.of(kind, who, park) - wanted) < 1e-4f, "voice " + std::to_string(who) + " of kind " + std::to_string(kind) + ": " + std::to_string(levels.of(kind, who, park)));
    // the gates' own words: the round's result is not said after solo rounds, "watch this replay" is said in one, a trick's praise in a film but not in free skate
    const spch_speech::TuningTable tuning(*db);
    const auto tune = [&](int type, const spch_speech::Project& project, int id) { const auto events = project.events_of(id); return events.empty() ? spch_speech::Tuning{} : tuning.get(type, events.front()); };
    const auto praise = tune(2, camera, 101).blocked_types;
    const auto blocked = [&](std::uint32_t type) { return std::find(praise.begin(), praise.end(), type) != praise.end(); };
    expect(tune(3, announcer, 425).not_solo && tune(3, announcer, 425).not_with_target && tune(2, camera, 712).in_replay && !tune(2, camera, 702).in_replay && blocked(55) && blocked(9) && !blocked(7), "the tuning is not read");
    std::printf("REACTIONS: %zu lines asked for, %d wrong\n", asked, wrong);
    return wrong ? 1 : 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: skate3_spch_check <data dir> [--language english] [--mission ID [--parm INDEX:MASK ...] [--draws N]]\n");
        return 2;
    }
    const std::filesystem::path data = argv[1];
    std::string language = "english";
    if (argc > 2 && std::string(argv[2]) == "--reactions") {
        try { return check_reactions(data); }
        catch (const std::exception& error) { std::printf("REACTIONS: %s\n", error.what()); return 1; }
    }
    int mission = -1, draws = 3;
    std::vector<std::uint32_t> parameters(8, 0u);
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--language" && i + 1 < argc) language = argv[++i];
        else if (arg == "--mission" && i + 1 < argc) mission = std::atoi(argv[++i]);
        else if (arg == "--draws" && i + 1 < argc) draws = std::atoi(argv[++i]);
        else if (arg == "--parm" && i + 1 < argc) {
            const std::string spec = argv[++i];
            const auto colon = spec.find(':');
            if (colon == std::string::npos) continue;
            const auto index = static_cast<std::size_t>(std::atoi(spec.substr(0, colon).c_str()));
            if (index < parameters.size()) parameters[index] = static_cast<std::uint32_t>(std::strtoul(spec.substr(colon + 1).c_str(), nullptr, 0));
        }
    }
    int failed = 0;
    std::mt19937 random(12345u);
    for (const char* project : {"cameraman", "announcer", "livingworld", "maincast"}) {
        try {
            const spch_speech::Project p(data / "audio" / language / (std::string(project) + "speech.big"), project);
            std::printf("SPCH %s: %zu events, %zu banks, %zu mission ids\n", project, p.events(), p.banks(), p.missions());
            if (mission < 0) continue;
            const auto events = p.events_of(mission);
            if (events.empty()) continue;
            for (const auto id : events)
                if (const auto* e = p.event(id)) std::printf("  mission %d -> event %u: %zu sentences, %zu row contexts\n", mission, id, e->sentences.size(), e->context_parameters.size());
            for (int d = 0; d < draws; ++d) {
                const auto samples = p.pick(mission, parameters, random);
                if (samples.empty()) { std::printf("  draw %d: no sentence allows these parameters\n", d); continue; }
                for (const auto& sample : samples) {
                    const auto clip = p.decode(sample);
                    if (!clip) { std::printf("  draw %d: %s @%u codec %d: not decodable\n", d, sample.bank.c_str(), sample.offset, spch_speech::Project::codec(sample)); continue; }
                    std::printf("  draw %d: %s @%u codec %d: %u ch %u Hz %.2f s peak %.3f\n", d, sample.bank.c_str(), sample.offset, spch_speech::Project::codec(sample), clip->channels,
                                clip->rate, clip->frames() / static_cast<double>(clip->rate), clip->peak);
                }
            }
        } catch (const std::exception& error) {
            std::printf("SPCH %s: FAILED: %s\n", project, error.what());
            ++failed;
        }
    }
    return failed ? 1 : 0;
}
