// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== contests ==== the people in the stands (research/CONTESTS.md 8). A contest round's LargeCrowdData names trigger volumes and how
// dense a crowd stands in each. The original lays a grid of places into the volume, drops each to the ground and stands one of six
// people on it, 200 at most, drawn as flat pictures that always face the camera. HOST: the port draws the people themselves (their
// low-detail models), turned to the camera.
#include "living_world.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/missions/runtime.hpp"
#include "skate3/viewer/debug_viewer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::viewer::stands_crowd {
namespace lw = living_world;

inline constexpr std::size_t kPeople = 6, kMost = 200; // 827B3CA8, 8256D030
inline constexpr std::size_t kColours = 4;             // HOST: the sets of clothes colours each of the six comes in (the original: any for everybody)

using Random = std::minstd_rand; // (small: the game's loop keeps it on its stack)
inline float chance(Random& random) { return std::uniform_real_distribution<float>(0.f, 1.f)(random); }
inline std::size_t one_of(std::size_t count, Random& random) { return std::uniform_int_distribution<std::size_t>(0, count - 1)(random); }

struct Place { missions::Point top{}, bottom{}; }; // the line its ground is looked for on

// The grid of a volume (82D5A458, cGridPositionGenerator 82D5A910): 0.25 m inside its sides, 0.88 m / density between the places, each up to a
// quarter of its cell off the middle.
inline std::vector<Place> places(const missions::Volume& volume, float density, Random& random) {
    if (density > 1.2f && density <= 100.f) density *= 0.01f; // authored as a share or in per cent
    std::vector<Place> out;
    if (!(density > 0.f)) return out;
    const float wide = 2.f * (volume.half[0] - 0.25f), deep = 2.f * (volume.half[2] - 0.25f), high = volume.half[1] - 0.25f;
    const auto cells = [&](float length) { return std::max(1, static_cast<int>(length * density / 0.88f)); };
    const int columns = cells(wide), rows = cells(deep);
    const auto within = [&](int cell, int count, float length) {
        return ((static_cast<float>(cell) + 0.25f + 0.5f * chance(random)) / static_cast<float>(count) - 0.5f) * length;
    };
    const auto at = [&](float x, float y, float z) {
        auto point = volume.center;
        for (std::size_t k = 0; k < 3; ++k) point[k] += volume.axes[0][k] * x + volume.axes[1][k] * y + volume.axes[2][k] * z;
        return point;
    };
    for (int column = 0; column < columns; ++column)
        for (int row = 0; row < rows; ++row) {
            const float x = within(column, columns, wide), z = within(row, rows, deep);
            out.push_back({at(x, high, z), at(x, -high, z)});
        }
    return out;
}

struct Person { std::string recipe, clip; std::vector<std::array<float, 4>> red, blue; }; // the colours its clothes come in

// One person of a livingworld_categorygroups record (827B3F80, 827B4BE0): a category by its weight, one of its entities, the entity's model
// or one of that model's own kinds, and one of the six spectator clips.
inline std::optional<Person> draw(const assets::AttribDatabase& db, std::uint64_t group, Random& random) {
    constexpr std::uint64_t members = 0xD5E1267E2D715124ull;
    const auto field = [&](const assets::AttribCollection* from, std::uint64_t key) -> const assets::AttribValue* {
        if (!from) return nullptr;
        const auto found = db.resolve_field(*from, key);
        return found ? found->value : nullptr;
    };
    const auto word = [](std::span<const std::uint8_t> raw, std::size_t at) {
        std::uint32_t out = 0;
        for (std::size_t k = at; k < at + 4; ++k) out = out << 8 | (k < raw.size() ? raw[k] : 0u);
        return out;
    };
    const auto named = [&](std::string_view cls, std::span<const std::uint8_t> ref) { // a RefSpec: {class, key, 0}
        return db.find_collection(assets::attrib_hash64(cls), std::uint64_t(word(ref, 8)) << 32 | word(ref, 12));
    };
    const auto* categories = field(db.find_collection(assets::attrib_hash64("livingworld_categorygroups"), group), members);
    // the record most contests name is not in the game's data: the crowd keeps its own
    if (!categories) categories = field(db.find_collection("livingworld_categorygroups", "challenge_spectators"), members);
    if (!categories || !categories->array || categories->array->items.empty()) return std::nullopt;
    const auto& list = categories->array->items;
    const auto weight = [&](std::span<const std::uint8_t> item) { return std::bit_cast<float>(word(item, 24)); };
    float left = 0.f;
    for (const auto& item : list) left += weight(item);
    left *= chance(random);
    auto chosen = list.begin();
    while (std::next(chosen) != list.end() && (left -= weight(*chosen)) >= 0.f) ++chosen;
    const auto* entities = field(named("livingworld_entitycategories", *chosen), members);
    if (!entities || !entities->array || entities->array->items.empty()) return std::nullopt;
    const auto* entity = named("livingworld_entities", entities->array->items[one_of(entities->array->items.size(), random)]);
    const auto* reference = field(entity, assets::attrib_hash64("Model"));
    const auto* model = reference ? named("livingworld_models", reference->raw) : nullptr;
    if (!model) return std::nullopt;
    std::vector<const assets::AttribCollection*> kinds;
    for (const auto& c : db.collections())
        if (c.class_key == model->class_key && c.parent == model->key) kinds.push_back(&c);
    if (!kinds.empty()) model = kinds[one_of(kinds.size(), random)];
    Person out;
    if (const auto* recipe = field(model, 0x62F7C585686F3371ull)) out.recipe = recipe->text();
    if (out.recipe.empty()) return std::nullopt;
    if (const auto* red = field(model, 0xDF76D7D773857EDBull)) out.red = red->vector4_array();
    if (const auto* blue = field(model, 0x12026E2EED18CC8Dull)) out.blue = blue->vector4_array();
    out.clip = "NPC_SPECT_CRWD0" + std::to_string(1 + one_of(6, random)) + "_N_0_CYC";
    return out;
}

// The six people of a loaded district and the stands they are in now.
class Stands {
public:
    // Draws them. `model`: a recipe's model file, empty when there is none. Returns the instances the viewer has to load for the crowd.
    template <class Model>
    std::vector<DebugViewerOptions::CrowdActor> load(const assets::AttribDatabase& db, std::uint64_t group, Random& random, Model&& model) {
        std::vector<std::filesystem::path> files;
        for (int tries = 0; tries < 60 && kinds_.size() < kPeople; ++tries) {
            auto person = draw(db, group, random);
            if (!person || std::any_of(kinds_.begin(), kinds_.end(), [&](const Kind& k) { return k.person.recipe == person->recipe && k.person.clip == person->clip; })) continue;
            const std::filesystem::path file = model(person->recipe);
            if (file.empty()) continue;
            files.push_back(file);
            Kind kind{std::move(*person)};
            kind.started = 60.f * chance(random);
            kind.colours.fill({{1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}});
            const auto colour = [&](const std::vector<std::array<float, 4>>& from, std::size_t start, std::size_t k, std::array<float, 3>& to) {
                if (!from.empty()) std::copy_n(from[(start + k) % from.size()].begin(), 3, to.begin());
            };
            const auto red = random(), blue = random();
            for (std::size_t k = 0; k < kColours; ++k) { colour(kind.person.red, red, k, kind.colours[k].first); colour(kind.person.blue, blue, k, kind.colours[k].second); }
            kinds_.push_back(std::move(kind));
        }
        std::vector<DebugViewerOptions::CrowdActor> out;
        if (kinds_.empty()) return out;
        std::cout << "STANDS people:";
        for (const auto& kind : kinds_) std::cout << ' ' << kind.person.recipe << ' ' << kind.person.clip;
        std::cout << std::endl;
        // every pair of a person and a set of colours is a look of its own
        for (std::size_t i = 0; i < kMost; ++i) out.push_back({files[kind_of(i)], static_cast<int>(1 + kind_of(i) * kColours + colours_of(i))});
        return out;
    }
    void bind(const DebugViewer& viewer, const lw::ClipBank& bank) {
        bank_ = &bank;
        first_ = viewer.extra_actor_count(); // the crowd's instances follow the other actors'
        for (std::size_t k = 0; k < kinds_.size(); ++k) {
            const auto i = first_ + k;
            kinds_[k].binding = lw::Binding::make(bank, viewer.extra_actor_joint_names(i), viewer.extra_actor_joint_parents(i), viewer.extra_actor_inverse_bind(i), "PEDESTRIAN_RIG_TPOSE", "Hips");
            kinds_[k].clip = &bank.clip(kinds_[k].person.clip);
        }
    }
    // The crowds that are in the stands from now on (none: they are empty). `ground`: the surface a place's line meets.
    template <class Ground>
    void fill(DebugViewer& viewer, const std::vector<std::pair<missions::Volume, float>>& crowds, Random& random, Ground&& ground) {
        for (std::size_t i = 0; i < spots_.size(); ++i) viewer.set_extra_actor_poses(first_ + i, {});
        spots_.clear();
        std::size_t asked = 0;
        for (const auto& [volume, density] : crowds)
            for (const auto& place : places(volume, density, random)) {
                ++asked;
                if (spots_.size() == kMost) continue;
                if (const std::optional<missions::Point> at = ground(place)) spots_.push_back(*at);
            }
        std::shuffle(spots_.begin(), spots_.end(), random);
        fresh_ = true;
        if (asked) std::cout << "STANDS " << crowds.size() << " crowds: " << spots_.size() << " of " << asked << " places taken" << std::endl;
    }
    // Every person is posed in one of three frames, not while behind the camera.
    void update(DebugViewer& viewer, double seconds) {
        if (spots_.empty() || !bank_) return;
        std::vector<std::vector<anim::Sqt>> locals;
        std::vector<std::vector<render::Mat4>> globals;
        for (const auto& kind : kinds_) {
            const float length = bank_->period(*kind.clip);
            locals.push_back(bank_->sample(*kind.clip, length > 0.f ? static_cast<float>(std::fmod(seconds + kind.started, length)) : 0.f, false, true));
            globals.push_back(bank_->globals(locals.back()));
        }
        const auto& camera = viewer.camera();
        const auto ahead = camera.forward();
        ++frame_;
        for (std::size_t i = 0; i < spots_.size(); ++i) {
            const auto& at = spots_[i];
            const float x = camera.position.x - at[0], z = camera.position.z - at[2];
            if (!fresh_ && ((i + frame_) % 3 || x * ahead.x + z * ahead.z > 2.f)) continue;
            const auto& kind = kinds_[kind_of(i)];
            const float heading = bank_->lateral_x() ? std::atan2(x, z) : std::atan2(-z, x); // the clip's own forward to the camera
            viewer.set_extra_actor_poses(first_ + i, kind.binding.palette(lw::yaw_matrix(heading, at[0], at[1], at[2]), globals[kind_of(i)], &locals[kind_of(i)]));
            if (fresh_) viewer.set_extra_actor_look(first_ + i, kind.colours[colours_of(i)].first, kind.colours[colours_of(i)].second, 1.f);
        }
        fresh_ = false;
    }

private:
    struct Kind {
        Person person;
        float started = 0.f; // its clip's time
        std::array<std::pair<std::array<float, 3>, std::array<float, 3>>, kColours> colours{};
        lw::Binding binding;
        const anim::ClipFrames* clip = nullptr;
    };
    std::size_t kind_of(std::size_t instance) const { return instance % kinds_.size(); }
    std::size_t colours_of(std::size_t instance) const { return instance / kinds_.size() % kColours; }
    std::vector<Kind> kinds_;
    std::vector<missions::Point> spots_;
    const lw::ClipBank* bank_ = nullptr;
    std::size_t first_ = 0, frame_ = 0;
    bool fresh_ = false;
};

} // namespace skate3::viewer::stands_crowd
