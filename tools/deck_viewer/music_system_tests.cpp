// The music system on the game's own files, heard by nobody: which song plays when around a story challenge (research/CAREER_STORY.md 69), and what the
// Music Player and Off make of it. And when a contest's crowd is heard (research/CONTESTS.md 8).
#include "../../viewer/src/crowd_audio.hpp"
#include "../../viewer/src/mixmap_runtime.hpp"
#include "../../viewer/src/music_system.hpp"
#include "../../viewer/src/story_mix.hpp"
#include "retail_tu3.hpp"

#include <cmath>

int main(int argc, char** argv) {
    using namespace skate3::viewer;
    using Music = audio::MusicSystem;
    if (argc != 4) { std::cerr << "usage: skate3_music_system_tests <game data> <default.xex> <default.xexp>\n"; return 2; }
    try {
        audio::AudioOut::get().configure("null");
        const std::filesystem::path data = argv[1];
        const auto image = load_tu3_image(argv[2], argv[3]);
        Music music({}, data / "audio" / "music", data / "big" / "db.big", image, [](std::string_view) { return std::optional<std::u16string>{}; });
        skate3::assets::GameSettings settings;
        bool ok = true;
        const auto expect = [&](bool right, const char* what) { if (!right) { std::cout << "WRONG: " << what << '\n'; ok = false; } };
        const auto wait = [&](float seconds) { for (int i = std::lround(seconds * 60.f); i > 0; --i) { music.sync_player(settings); music.update(1.f / 60.f, 32767); } };
        const auto world = [&] { return music.vol_type() == 5 && music.playing(); };
        const auto own = [&] { return music.vol_type() == 7 && music.playing(); }; // the challenge's

        wait(0.1f);
        expect(world() && !music.quiet(), "the world's song");
        auto song = music.playing_song_id();
        music.mission_music(3, false); // a film: signed up for, begun, tried again, finished
        wait(2.f);
        expect(world() && music.quiet() && music.playing_song_id() == song, "the world's song goes on unheard while the film is set up");
        music.mission_running();
        wait(0.1f);
        expect(own() && !music.quiet(), "the film's song begins with its run");
        song = music.playing_song_id();
        music.mission_running();
        wait(0.1f);
        expect(own() && music.playing_song_id() == song, "a Retry keeps it");
        music.restart_song();
        expect(own() && music.playing_song_id() == song, "Restart Song is the same one");
        music.next_song();
        expect(own() && music.playing_song_id() != song, "Next Track is another");
        music.stop_mission_music();
        wait(3.3f);
        expect(own() && music.quiet(), "it fades out");
        wait(0.1f);
        expect(world() && !music.quiet(), "the world has a new one");
        song = music.playing_song_id();
        music.mission_music(0, false);
        wait(0.1f);
        expect(world() && !music.quiet() && music.playing_song_id() == song, "and keeps it when the film is gone");

        music.mission_music(3, false); // a lesson, restarted in the pause menu, then given up
        music.mission_running();
        wait(0.1f);
        song = music.playing_song_id();
        music.mission_restarted();
        wait(1.f);
        expect(world() && music.quiet(), "a lesson's Restart ends its song");
        music.mission_running();
        wait(0.1f);
        expect(own() && music.playing_song_id() != song, "the next run has another");
        music.mission_music(0, false);
        wait(3.5f);
        expect(world() && !music.quiet(), "a lesson given up");

        music.mission_music(3, true); // a photo fades faster
        music.mission_running();
        wait(0.1f);
        song = music.playing_song_id();
        music.stop_mission_music();
        wait(2.8f);
        expect(own() && music.quiet(), "a photo's song fades out");
        wait(0.1f);
        expect(world() && !music.quiet(), "a photo's end");
        music.mission_restarted(); // (one that is no magazine cover: its end page comes after its song has ended)
        wait(1.f);
        expect(world() && music.quiet(), "a photo's Retry");
        music.mission_running();
        wait(0.1f);
        expect(own() && !music.quiet() && music.playing_song_id() != song, "it has another song");
        music.mission_music(0, false);
        wait(3.1f);
        expect(world() && !music.quiet(), "a photo given up");

        song = music.playing_song_id(); // the lots' ambassador has music of its own, most scenes have not
        music.scene_track(6045);
        wait(0.1f);
        expect(world() && !music.quiet(), "a cutscene leaves the world's song alone");
        music.scene_track(6046);
        wait(2.4f);
        expect(world() && music.quiet() && music.playing_song_id() == song, "the ambassador's fades it out");
        wait(0.2f);
        expect(world() && !music.quiet(), "and the next one begins");

        music.set_zone(std::pair{skate3::assets::attrib_hash64("all_licensed"), 0.f});
        wait(0.1f);
        expect(music.vol_type() == 4 && music.playing(), "a skate park's list has a volume of its own");
        music.set_zone(std::nullopt);
        wait(0.1f);
        expect(world(), "and not outside it");

        const auto contest = [&] { music.challenge_trigger(Music::Challenge::countdown); music.challenge_trigger(Music::Challenge::start); music.mission_running(); };
        music.mission_music(1, false);
        wait(1.f);
        expect(world() && music.quiet(), "silence before a contest");
        contest();
        wait(0.1f);
        expect(music.vol_type() == 2 && music.playing() && !music.quiet(), "a contest's song");
        song = music.playing_song_id();
        music.contest_replay(false);
        music.challenge_trigger(Music::Challenge::over);
        wait(0.1f);
        expect(!music.playing() && !music.loading(), "a round's end stops it");
        music.contest_replay(true);
        wait(0.1f);
        expect(music.playing() && music.playing_song_id() == song, "its best moments have the same song");
        music.contest_replay(false);
        wait(0.1f);
        expect(!music.playing() && music.loading(), "and end it");
        contest();
        wait(0.1f);
        expect(music.playing() && !music.loading(), "the next round's song");
        music.mission_restarted();
        expect(music.playing() && music.loading(), "a contest's Restart fades it out");
        contest();
        expect(music.playing() && !music.loading(), "until its first round begins again");
        music.mission_music(0, false);
        music.challenge_trigger(Music::Challenge::exit);
        wait(0.1f);
        expect(world() && !music.quiet(), "a contest's end");

        music.mission_music(2, false); // a race: a song of its own, and on the next beat after its end a cymbal
        music.race_trigger(Music::Race::countdown);
        wait(0.1f);
        expect(music.vol_type() == 1 && music.playing() && !music.quiet() && music.race_controller() == 77, "a race's song");
        music.set_zone(std::nullopt, 0.f, true);
        wait(0.1f);
        expect(music.race_controller() == 0, "a fall takes the drive out of it at once");
        music.set_zone(std::nullopt, 60.f);
        wait(5.f);
        const int drive = music.race_controller();
        wait(0.5f);
        expect(std::abs(music.race_controller() - drive - 30) <= 1, "back up by one a tick once the first five seconds are over");
        music.mission_restarted();
        expect(!music.playing(), "a race's Restart stops its song");
        music.race_trigger(Music::Race::countdown);
        wait(0.1f);
        music.race_trigger(Music::Race::win);
        for (int i = 0; i < 300 && music.stats().overlays == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        expect(music.stats().overlays == 1, "the cymbal");
        music.mission_music(0, false);
        music.race_trigger(Music::Race::exit);
        wait(0.1f);
        expect(world() && !music.quiet(), "a race's end");

        settings.music_mode = 2; // the Music Player's songs go on in every challenge
        wait(0.1f);
        song = music.playing_song_id();
        music.mission_music(1, false);
        contest();
        wait(1.f);
        music.race_trigger(Music::Race::start);
        music.mission_music(3, false);
        music.mission_running();
        wait(1.f);
        expect(music.vol_type() == 6 && music.playing() && !music.quiet() && music.playing_song_id() == song, "the Music Player's song goes on");
        settings.music_mode = 1;
        wait(0.1f);
        expect(own(), "World music again in the middle of a film");

        settings.music_mode = 0; // Off: nothing brings the music back
        wait(0.1f);
        music.fe_state(audio::FeMusicState::loading);
        music.fe_state(audio::FeMusicState::in_game);
        wait(0.1f);
        expect(!music.playing(), "Off after a loading screen");
        music.mission_music(1, false);
        contest();
        music.mission_music(3, false);
        music.mission_running();
        wait(4.f);
        expect(!music.playing(), "Off in a challenge");
        settings.music_mode = 1;
        music.mission_music(0, false);
        wait(3.5f);
        expect(world() && !music.quiet(), "World music again");

        skate3::io::ifstream file(data / "audio" / "MixMapSK8.mxb", std::ios::binary);
        const std::vector<std::uint8_t> bytes = skate3::io::read_rest(file);
        auto mixer = audio::MixMapRuntime::from_bytes(bytes);
        constexpr auto object = audio::mixmap_keys::obj(0, 1, 0);
        for (std::size_t input = 1; input <= 4; ++input) mixer.set_input(audio::mixmap_keys::master, input, 32767);
        for (const std::size_t input : {0u, 5u, 9u}) mixer.set_input(object, input, 32767);
        const auto levels = [&](std::int32_t slider) {
            mixer.set_input(audio::mixmap_keys::master, 1, slider);
            for (int i = 0; i < 120; ++i) mixer.tick(1.f / 60.f);
            std::vector<std::int32_t> of;
            for (const auto output : audio::mixmap_keys::MUSIC_VOLUME) of.push_back(mixer.level(object, output));
            return of;
        };
        const auto loud = levels(32767), half = levels(16384), silent = levels(0);
        std::cout << "levels:";
        for (std::size_t type = 0; type < loud.size(); ++type) {
            std::cout << ' ' << loud[type];
            expect(loud[type] > 5000 && std::abs(half[type] * 2 - loud[type]) < loud[type] / 50 && silent[type] < 10, "every kind of music follows the Music slider");
        }
        std::cout << '\n';
        mixer.set_input(object, 8, 32767); // (MusicSystem::loading)
        const auto restarted = levels(32767);
        expect(restarted[2] == 0 && restarted[1] == loud[1] && restarted[7] == loud[7], "a restarted contest's song fades out, no other kind of music");
        mixer.set_input(object, 8, 0);

        // what the story does to the mixer (story_mix.hpp, research/CAREER_STORY.md 71)
        mixer.set_input(audio::mixmap_keys::master, 1, 32767);
        const auto settle = [&](const audio::StoryMix& mix) {
            audio::story_inputs(mix, [&](std::uint32_t key, std::size_t input, std::int32_t value) { mixer.set_input(key, input, value); });
            for (int i = 0; i < 300; ++i) mixer.tick(1.f / 60.f);
        };
        const auto decibels = [&](std::uint32_t slot, std::uint32_t which, std::size_t output) {
            return 20.f * std::log10(static_cast<float>((std::max)(1, mixer.level(audio::mixmap_keys::obj(slot, which), output))) / 32767.f);
        };
        const auto about = [&](float value, float wanted, const char* what) { if (std::abs(value - wanted) > 0.15f) std::cout << what << ": " << value << " for " << wanted << '\n'; expect(std::abs(value - wanted) <= 0.15f, what); };
        mixer.set_input_f32(audio::mixmap_keys::ctl(1, 2), 1, 1.f); // the board, a metre from the camera
        mixer.set_input(audio::mixmap_keys::ctl(1, 2), 15, 1);
        settle({});
        about(decibels(0, 0, 2), -9.f, "an announcer");
        about(decibels(0, 6, 0), -4.f, "a recording");
        about(decibels(0, 6, 11), -5.f, "a pro's line");
        constexpr std::array<float, 12> tracks{-6.f, -6.f, -7.f, -4.f, -3.f, -3.f, -6.f, -6.f, -4.f, -6.f, -5.f, -3.f};
        for (std::size_t kind = 0; kind < tracks.size(); ++kind) about(decibels(0, 6, audio::kNisTrackOutput[kind]), tracks[kind], "a scene's sound track");
        const float outside = decibels(0, 2, 0), contest_songs = decibels(0, 1, 5), board = decibels(1, 1, 7);
        const std::int32_t pitch = mixer.pitch_4096(audio::mixmap_keys::obj(1, 0), 3);
        settle({.announcer = true, .contest = true});
        about(decibels(0, 2, 0), outside - 3.f, "the world while an announcer speaks");
        about(decibels(0, 1, 5), contest_songs - 3.f, "the Music Player in a contest");
        settle({.scene = audio::nis_kind(18, false, 55)});
        expect(board > -10.f && decibels(1, 1, 7) < -60.f && decibels(0, 1, 5) < -60.f, "a story scene silences the board and the Music Player");
        settle({.lesson_time = 1, .speed = 0.5f});
        expect(std::abs(mixer.pitch_4096(audio::mixmap_keys::obj(1, 0), 3) - pitch * 0.7071f) < pitch / 100.f, "half the speed, half an octave lower");
        settle({});
        expect(mixer.pitch_4096(audio::mixmap_keys::obj(1, 0), 3) == pitch && std::abs(decibels(1, 1, 7) - board) < 0.1f, "and everything as before");
        expect(audio::nis_kind(4, true, 7) == 7 && audio::nis_kind(4, true, 8) == 6 && audio::nis_kind(4, true, 31) == 1 && audio::nis_kind(25, true, 8) == 6 && audio::nis_kind(25, false, 8) == 3
                   && audio::nis_kind(27, false, 19) == 10 && audio::nis_kind(1, false, 55) == 11, "the kinds of cutscenes");

        struct Mixer { // what the crowd asks of the game's
            audio::MixMapRuntime& map;
            void mix_input(std::uint32_t key, std::size_t input, std::int32_t value) { map.set_input(key, input, value); }
            void mix_input_f32(std::uint32_t key, std::size_t input, float value) { map.set_input_f32(key, input, value); }
            std::int32_t mix_level(std::uint32_t key, std::size_t output) { return map.level(key, output); }
            std::int32_t mix_raw(std::uint32_t key, std::size_t output) { return map.raw(key, output); }
            std::int32_t mix_pitch(std::uint32_t key, std::size_t output) { return map.pitch_4096(key, output); }
        } mix{mixer};
        const auto audiofiles = data / "audio" / "audiofiles.big", db_big = data / "big" / "db.big";
        std::vector<audio::EmitterRecord> places;
        audio::load_map_emitters(*skate3::assets::shared_attrib_database(db_big), skate3::assets::BigArchive(audiofiles), "University", nullptr, nullptr, nullptr, &places);
        audio::CrowdAudio crowd(audiofiles, db_big);
        const std::array<float, 3> spot{304.9f, 10.3f, 415.3f}; // street_univ_01's
        int samples = 0;
        const auto heard = [&](float seconds, int points = 0, bool falling = false) { // how loud it has been
            auto& engine = audio::rwac::AudioEngine::get();
            std::array<float, audio::rwac::FRAME_SAMPLES * 2> out{};
            double sum = 0;
            for (int tick = 0; tick < std::lround(seconds * 60.f); ++tick) {
                crowd.player(tick == 0 ? points : 0, falling, false);
                crowd.update(places, spot, {0.f, 0.f, 1.f}, spot, 1.f / 60.f, mix);
                mixer.tick(1.f / 60.f);
                const auto guard = engine.lock();
                for (samples += 800; samples >= static_cast<int>(audio::rwac::FRAME_SAMPLES); samples -= static_cast<int>(audio::rwac::FRAME_SAMPLES)) {
                    engine.render_stereo(out);
                    for (const float s : out) sum += static_cast<double>(s) * s;
                }
            }
            return std::sqrt(sum / (seconds * 96000.));
        };
        constexpr double kLoud = .004, kQuiet = .0002;
        const auto cheers = [&](const char* what, float seconds = 2.f, int points = 0, bool falling = false) { // and dies away
            const double loud = heard(seconds, points, falling);
            heard(6.f);
            const double after = heard(.5f);
            if (loud < kLoud || after > kQuiet) std::cout << what << ": " << loud << ", after it " << after << '\n';
            expect(loud > kLoud && after < kQuiet, what);
        };
        const auto silent_at = [&](const char* what, int points) { const double loud = heard(2.f, points); if (loud > kQuiet) std::cout << what << ": " << loud << '\n'; expect(loud < kQuiet, what); };
        expect(places.size() == 20, "the University's crowd places");
        silent_at("no crowd without a contest", 500);
        crowd.load(skate3::assets::attrib_hash64("small_crowd_pro_besttrick"), {3, 4, 2}, 32u, 32u);
        crowd.scene(14);
        silent_at("a contest's first scene", 0);
        crowd.countdown();
        cheers("the opening cheer");
        silent_at("a small trick", 5);
        cheers("a good line", 2.f, 400);
        cheers("a fall", 2.f, 0, true);
        crowd.other(400);
        cheers("another skater's line");
        crowd.countdown();
        cheers("the second round's opening cheer");
        cheers("a good line in it", 2.f, 400);
        crowd.countdown(); // (a third round would be somewhere else)
        heard(8.f);
        silent_at("a line where no crowd stands in this round", 400);
        crowd.restart();
        silent_at("a Restart", 0);
        crowd.countdown();
        heard(1.f);
        cheers("a good line after it", 2.f, 400);
        crowd.unload(mix);
        silent_at("a contest's crowd is gone with it", 400);
        crowd.load(skate3::assets::attrib_hash64("xgames_besttrick"), {6, 7, 8}, 4u, 4u); // an arena: it is everywhere, and murmurs
        crowd.countdown();
        heard(9.f);
        const double murmur = heard(1.f), roar = heard(2.f, 1250);
        std::cout << "an arena murmurs " << murmur << " and roars " << roar << '\n';
        expect(murmur > kLoud && roar > murmur * 1.5, "an arena");
        crowd.unload(mix);
        heard(2.f);
        silent_at("an arena's crowd is gone", 400);

        std::cout << "music around a challenge, and a contest's crowd: " << (ok ? "ok" : "WRONG") << std::endl;
        return ok ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << "music system tests: " << e.what() << '\n';
        return 1;
    }
}
