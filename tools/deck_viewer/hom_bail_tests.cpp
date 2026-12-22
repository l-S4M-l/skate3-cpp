// SPDX-License-Identifier: GPL-3.0-only
// Hall of Meat bail bonus (hom_bail.hpp) on the retail scoring_wipeouts curves: a 12 m/s run-up, a 1.5 s, 10 m fall and a 6 s bail.
// Expected values worked out by hand from the curves (research/PARTY_PLAY.md section 17): bail speed curve (+2820) 750 at 10 m/s,
// 2500 at 12.5 -> 2150 at 12; drop height (+2580) 750 at 7 m, 1250 at 10.5 -> 1178 at 10 m; airtime (+2500) 750 at 1.5 s, 1250 at
// 2 s -> 766 at 91 frames; moving duration (+2980) 5000 at 6 s.
#include "hom_bail.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAILED: %s\n", what); ++failures; }
}
}

int main(int argc, char** argv) {
    if (argc < 2) { std::puts("usage: skate3_hom_bail_tests <db.big>"); return 2; }
    using namespace skate3;
    auto bonus = viewer::hom::BailBonus::load(argv[1]);
    viewer::hom::Frame f;
    f.hips = {viewer::hom::V3{1, 0, 0}, viewer::hom::V3{0, 1, 0}, viewer::hom::V3{0, 0, 1}};
    f.com_velocity = {0, 0, 12.f};
    f.filtered = scoring::FilteredState::ground;
    f.damped_com = {0, 10.f, 0};
    for (int i = 0; i < 10; ++i) bonus.update(f);
    check(bonus.bonus() == 0u || !bonus.wiping(), "no bail on the ground");
    f.filtered = scoring::FilteredState::air;
    for (int i = 0; i < 90; ++i) { f.damped_com = {0, 10.f - 10.f * static_cast<float>(i) / 90.f, 0}; bonus.update(f); }
    f.filtered = scoring::FilteredState::wipeout;
    f.damped_com = {0, 0, 0};
    f.com_velocity = {0, 0, 2.f};
    f.bones_airborne = false;
    for (int i = 0; i < 360; ++i) bonus.update(f);
    check(bonus.wiping(), "wiping out");
    const auto m = bonus.metrics();
    std::printf("hom bail: bonus %u; speed %d (%.2f m/s), drop %d (%.2f m), air %d (%.3f s), duration %d (%.2f s), rotation %d (%.1f deg)\n",
                bonus.bonus(), m.scores[0], m.values[0], m.scores[1], m.values[1], m.scores[2], m.values[2], m.scores[3], m.values[3],
                m.scores[4], m.values[4]);
    check(m.scores[0] == 2150, "bail speed score at 12 m/s");
    check(m.scores[1] >= 1177 && m.scores[1] <= 1179, "drop height score at 10 m");
    check(m.scores[2] >= 765 && m.scores[2] <= 767, "airtime score at 91 frames");
    check(m.scores[3] == 5000, "moving duration score at 6 s");
    check(m.scores[4] == 0, "no rotation");
    check(bonus.bonus() >= 2150u + 1177u + 765u + 5000u, "the bonus holds the terms");
    // 82DAF1D8's broken-bone hold: a bone reaching level 4 holds 30 ticks (the camera's slow motion), then it runs out
    std::array<assets::BailDamageLevel, assets::kBailBoneCount> levels;
    levels.fill(assets::BailDamageLevel::bruise);
    bonus.bones(levels);
    check(!bonus.broken_bone_slowmo(), "no break, no slow motion");
    levels[5] = assets::BailDamageLevel::break_part;
    int held = 0;
    for (int i = 0; i < 40; ++i) { bonus.update(f); bonus.bones(levels); held += bonus.broken_bone_slowmo() ? 1 : 0; }
    std::printf("hom bail: broken-bone slow motion held %d ticks\n", held);
    check(held == 30, "the broken-bone hold lasts 30 ticks");
    // UpdateBodyTweaks 82DAD728: the four authored tweaks; holding the gesture along one through an airborne bail scores its points once
    check(bonus.tweak_count() == 4, "four body tweaks");
    if (bonus.tweak_count() == 4) {
        auto tweaks = viewer::hom::BailBonus::load(argv[1]);
        viewer::hom::Frame t;
        t.hips = f.hips;
        t.filtered = scoring::FilteredState::air;
        t.damped_com = {0, 10.f, 0};
        for (int i = 0; i < 5; ++i) tweaks.update(t);
        t.filtered = scoring::FilteredState::wipeout;
        t.bones_airborne = true;
        const auto d = tweaks.tweak_direction(0);
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1]);
        t.gesture = {d[0] / l, d[1] / l};
        const auto frames = tweaks.tweak_frames(0);
        for (std::uint32_t i = 0; i < frames + 10; ++i) { t.damped_com[1] -= 0.05f; tweaks.update(t); }
        std::printf("hom bail: tweak 0 (%u frames, %u points): body tweak score %u, current %d\n", frames, tweaks.tweak_points(0),
                    tweaks.body_tweak_score(), tweaks.current_tweak());
        check(tweaks.body_tweak_score() == tweaks.tweak_points(0), "a held tweak scores its points once");
        check(tweaks.current_tweak() >= 0, "the held tweak is current");
        check(tweaks.bonus() >= tweaks.tweak_points(0), "the bonus holds the tweak's points");
        check(tweaks.take_news().tweak == static_cast<int>(tweaks.tweak_points(0)) && !tweaks.take_news().tweak, "the tweak is told once, with its points");
    }
    { // the entity scorers (82DAF948 / 82DAFBC0 / 82DAFE38): each thing once, 8 of a kind, its points by the retail lists, none before the bail
        using viewer::hom::Kind;
        auto hit = viewer::hom::BailBonus::load(argv[1]);
        check(hit.points(Kind::person, "male_adult_2") == 1000u && hit.points(Kind::person, "male_securityguard_1") == 500u, "a person's points");
        check(hit.points(Kind::vehicle, "taxi_sedan_01") == 1500u && hit.points(Kind::vehicle, "suv_01") == 2000u, "a vehicle's points");
        check(hit.points(Kind::prop, 0) == 0u && hit.points(Kind::prop, 3) == 1500u && hit.points(Kind::prop, 9) == 1000u, "a prop's points");
        viewer::hom::Frame h;
        h.hips = f.hips;
        h.filtered = scoring::FilteredState::ground;
        h.touching = {{Kind::person, 1, 1000}};
        hit.update(h);
        check(hit.hits(Kind::person) == 0, "a touch outside a bail is no hit");
        h.filtered = scoring::FilteredState::wipeout;
        h.bones_airborne = false;
        h.touching.clear();
        hit.update(h);
        const auto before = hit.bonus();
        h.touching = {{Kind::person, 1, 1000}, {Kind::person, 1, 1000}, {Kind::vehicle, 1, 1500}};
        for (int i = 0; i < 3; ++i) hit.update(h);
        check(hit.hits(Kind::person) == 1 && hit.hits(Kind::vehicle) == 1 && hit.hits(Kind::prop) == 0, "each thing counts once");
        check(hit.bonus() >= before + 2500u && hit.bonus() < before + 2600u, "the bonus holds the hits' points");
        const auto news = hit.take_news();
        check(news.hits[0] == std::vector<int>{1000} && news.hits[1] == std::vector<int>{1500} && news.hits[2].empty() && !news.tweak, "each hit is told with its points");
        check(hit.take_news().hits[0].empty(), "each hit is told once");
        h.touching.clear();
        for (std::uint64_t id = 0; id < 12; ++id) h.touching.push_back({Kind::prop, id, 0});
        hit.update(h);
        check(hit.hits(Kind::prop) == 8, "8 of a kind at most");
        h.touching.clear();
        h.filtered = scoring::FilteredState::ground;
        for (int i = 0; i < 20; ++i) hit.update(h);
        h.filtered = scoring::FilteredState::wipeout;
        hit.update(h);
        check(hit.hits(Kind::person) + hit.hits(Kind::vehicle) + hit.hits(Kind::prop) == 0, "the next bail starts at none");
    }
    check(bonus.heavy_landing_damage(0.f) >= 0.f && bonus.toe_scale() > 0.f, "heavy landing curve and toe scale");
    if (failures == 0) std::puts("hom bail: all passed");
    return failures == 0 ? 0 : 1;
}
