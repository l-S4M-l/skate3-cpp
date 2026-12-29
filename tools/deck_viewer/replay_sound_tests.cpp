// ==== replay sound ==== viewer/src/replay_sound.hpp's recording (ReplaySoundTrack), on made-up times: a producer that keeps eight
// 256-frame buffers queued (as the game's streams), the game's frames marked at 60 Hz. Checked: the sound at a tick's place is the
// block rendered at that tick's time (within a block, once the queue's lead is learnt); a hold stops the clock and drops what is
// written meanwhile; a new scene's recording starts it afresh; outside the recording reads silence. And what a challenge's reel does to it.
#include "../../viewer/src/replay_sound.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace audio = skate3::viewer::audio;

static int failures = 0;
static void expect(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::printf("FAIL %s\n", what.c_str()); }
}

int main() {
    audio::ReplaySoundTrack track(48000u * 30u);
    constexpr std::size_t kBlock = 256, kQueue = 8;
    constexpr double kBlockSeconds = kBlock / 48000.0;
    std::vector<double> rendered_at; // block k (value k + 1) was rendered at rendered_at[k]
    std::vector<std::int16_t> pcm(kBlock * 2);
    const auto produce = [&](double now) {
        std::fill(pcm.begin(), pcm.end(), static_cast<std::int16_t>(rendered_at.size() + 1));
        rendered_at.push_back(now);
        track.feed(&pcm, pcm.data(), kBlock, 2, now);
    };
    // 10 s of play: frames marked at 60 Hz (ticks 0..599), the producer's queue filled at once, then a block each time one plays out
    double next_block = 0.0;
    double tick = 0;
    for (double t = 0.0; t < 10.0; t += 0.0005) {
        if (t >= tick / 60.0) track.mark(tick++, t);
        if (rendered_at.empty()) for (std::size_t i = 0; i < kQueue; ++i) produce(t);
        else if (t >= next_block) { produce(t); next_block += kBlockSeconds; }
        if (next_block == 0.0) next_block = kBlockSeconds;
    }
    for (const double at_tick : {300.0, 450.5, 590.0}) {
        const auto at = track.clock_at(at_tick);
        expect(at.has_value(), "tick " + std::to_string(at_tick) + " is on the clock");
        if (!at) continue;
        std::int16_t lr[2]{};
        track.read(static_cast<std::int64_t>(*at), lr, 1);
        const double heard = lr[0] > 0 ? rendered_at[static_cast<std::size_t>(lr[0] - 1)] : -1.0;
        expect(std::abs(heard - at_tick / 60.0) <= 1.5 * kBlockSeconds,
               "tick " + std::to_string(at_tick) + " plays the block rendered at its time (got one from " + std::to_string(heard) + " s)");
    }
    // a hold of 3 s: nothing marked, a block written then is dropped; the clock goes on one frame, not three seconds
    const auto before = track.clock_at(599.0);
    produce(12.0);
    track.mark(600, 13.0);
    const auto after = track.clock_at(600.0);
    expect(before && after && *after - *before < 48000.0 / 30.0, "a hold costs the clock a frame, not its length");
    std::int16_t lr[4]{};
    track.read(static_cast<std::int64_t>(*after) + 48000, lr, 2);
    expect(lr[0] == 0 && lr[1] == 0 && lr[2] == 0, "past the recording reads silence");
    expect(!track.clock_at(700.0) && !track.clock_at(-1.0), "ticks outside the marks are not on the clock");
    // a new scene: its recording starts at 0 again
    track.mark(0, 20.0);
    expect(!track.clock_at(300.0), "a new recording clears the old one");
    { // the treatment: untouched as recorded; a film's camera clips what is loud and takes the depth away
        const auto tone = [](double hertz, const audio::ReplayTreatment& treatment) { // the loudest sample of its second half second, 1 = full scale
            std::vector<std::int16_t> lr(48000 * 2);
            for (std::size_t i = 0; i < 48000; ++i) lr[i * 2] = lr[i * 2 + 1] = static_cast<std::int16_t>(16384.0 * std::sin(6.283185307 * hertz * static_cast<double>(i) / 48000.0));
            audio::ReplayFilter filter;
            for (std::size_t at = 0; at < 48000; at += 480) filter.apply(lr.data() + at * 2, 480, treatment);
            int most = 0;
            for (std::size_t i = 48000; i < lr.size(); ++i) most = (std::max)(most, std::abs(static_cast<int>(lr[i])));
            return most / 32768.0;
        };
        const audio::ReplayTreatment film{.08f, 1.1f, 300.f};
        expect(std::abs(tone(1000.0, {}) - .5) < .001, "a tone passes as it was recorded");
        expect(std::abs(tone(1000.0, {100.f, .1f, 0.f}) - .05) < .001, "a photo's is 20 dB lower");
        expect(std::abs(tone(1000.0, {.08f, 1.1f, 0.f}) - .088) < .001, "a film's is clipped, then raised");
        expect(tone(50.0, {100.f, 1.f, 300.f}) < .02 && tone(3000.0, {100.f, 1.f, 300.f}) > .45, "the high-pass takes the depth away and leaves the rest");
        expect(tone(3000.0, film) < .15, "a film's stays quiet");
    }
    if (failures == 0) std::printf("replay_sound_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
