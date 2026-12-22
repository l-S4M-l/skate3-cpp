// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// What a bail's victims are worth: TU3's entity scorers PedestrianWipeoutScorer 82DAF948 / 82DAFAB0, VehicleWipeoutScorer 82DAFBC0 / 82DAFD28 and
// the DMO one 82DAFFA0 / 82DAFE38. Each reads its table and its default from scoring_wipeouts/default; the kind of a person or car comes from
// livingworld_entities.ScoringEntityType -> scoring_entities.EntityType, a movable object's size class and own points from its
// livingworld_dynamicobject_characteristics record (layout +260 / +256: INFERRED fields, the only size enum 0..3 and the only int that is -1 or a
// score). research/HOM_BAIL_VISUALS.md "Hall of Meat missions".

#include "skate3/assets/game_data.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace skate3::viewer::hom {

class EntityPoints {
public:
    static EntityPoints load(const std::filesystem::path& db_big) {
        const auto shared = assets::shared_attrib_database(db_big);
        const auto& db = *shared;
        EntityPoints out;
        const auto* row = db.find_collection("scoring_wipeouts", "default");
        if (!row) throw std::runtime_error("Missing scoring_wipeouts/default");
        const auto table = [&](std::uint64_t pairs, std::uint64_t fallback) {
            Table t;
            if (const auto f = db.resolve_field(*row, pairs); f && f->value && f->value->array)
                for (const auto item : f->value->array->items)
                    if (item.size() >= 8) t.points[static_cast<int>(word(item, 0))] = word(item, 4);
            if (const auto f = db.resolve_field(*row, fallback); f && f->value && f->value->raw.size() >= 4) t.fallback = f->value->as_u32();
            return t;
        };
        out.pedestrians_ = table(0x9E620977A93D37BAull, 0x96276C7210F1FDD2ull);
        out.vehicles_ = table(0xFF1CED9B60B28CDAull, 0xFC8A190E55A10559ull);
        out.objects_ = table(0xD0E1C97AF413A1D3ull, 0xF54CF3579C22165Bull);
        const auto entities = assets::attrib_hash64("livingworld_entities"), models = assets::attrib_hash64("livingworld_models"),
                   types = assets::attrib_hash64("scoring_entities"), model = assets::attrib_hash64("Model");
        const auto linked = [&](const assets::AttribCollection& c, std::uint64_t field, std::uint64_t cls) -> const assets::AttribCollection* {
            const auto f = db.resolve_field(c, field);
            if (!f || !f->value || f->value->array || f->value->raw.size() < 16) return nullptr;
            return db.find_collection(cls, std::uint64_t(word(f->value->raw, 8)) << 32 | word(f->value->raw, 12));
        };
        for (const auto& c : db.collections()) { // the living world knows its people and cars by recipe
            if (c.class_key != entities) continue;
            const auto *m = linked(c, model, models), *t = linked(c, 0xE356ED00ABF1D7F0ull, types);
            if (!m || !t) continue;
            const auto recipe = db.resolve_field(*m, 0x62F7C585686F3371ull), type = db.resolve_field(*t, 0x8B670C504A363A7Cull);
            if (recipe && recipe->value && recipe->value->is_text() && !recipe->value->array && type && type->value && type->value->raw.size() >= 4)
                out.types_.emplace(recipe->value->text(), type->value->as_int32());
        }
        const auto props = assets::attrib_hash64("livingworld_dynamicobject_characteristics");
        for (const auto& c : db.collections()) {
            if (c.class_key != props) continue;
            const auto own = db.resolve_field(c, 0x86C688789D40C9D5ull), size = db.resolve_field(c, 0x02208F7DBD745DE4ull);
            const int points = own && own->value && own->value->raw.size() >= 4 ? own->value->as_int32() : -1;
            out.props_[c.key] = points >= 0 ? static_cast<std::uint32_t>(points)
                                            : out.objects_.of(size && size->value && size->value->raw.size() >= 4 ? size->value->as_int32() : -1);
        }
        return out;
    }
    std::uint32_t pedestrian(const std::string& recipe) const { return pedestrians_.of(type(recipe)); }
    std::uint32_t vehicle(const std::string& recipe) const { return vehicles_.of(type(recipe)); }
    std::uint32_t object(std::uint64_t characteristics) const { // the record's key; an unknown one takes the default points
        const auto it = props_.find(characteristics);
        return it == props_.end() ? objects_.fallback : it->second;
    }
    std::size_t known() const { return types_.size(); }

private:
    struct Table {
        std::map<int, std::uint32_t> points;
        std::uint32_t fallback = 0;
        std::uint32_t of(int type) const { const auto it = points.find(type); return it == points.end() ? fallback : it->second; }
    };
    static std::uint32_t word(std::span<const std::uint8_t> raw, std::size_t o) {
        return (std::uint32_t(raw[o]) << 24) | (std::uint32_t(raw[o + 1]) << 16) | (std::uint32_t(raw[o + 2]) << 8) | raw[o + 3];
    }
    int type(const std::string& recipe) const { const auto it = types_.find(recipe); return it == types_.end() ? -1 : it->second; }

    Table pedestrians_, vehicles_, objects_;
    std::map<std::string, int> types_;                  // recipe -> scoring_entities.EntityType
    std::map<std::uint64_t, std::uint32_t> props_;      // characteristics key -> points
};

} // namespace skate3::viewer::hom
