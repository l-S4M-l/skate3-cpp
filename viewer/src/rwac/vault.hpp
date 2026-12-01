// Attribute vault access for the audio code. The game reads `Attrib::Instance`s of the `aud_*`
// classes in `data\db\skater.vlt`; inheritance and layout defaults follow the native
// `Instance::GetAttributePointer`.
// C++ port of skate2-audio `vault.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
//
// Only the `Vault` / `Collection` reads the global effects and SFXObj_SkateBoard (`bytes`, `text`) need are ported.
// Wispp's `AttribSource`
// (the host's reader behind the vault) is not: this vault reads the port's own attribute database
// (`skate3::assets::AttribDatabase`, loaded from the retail db.big at run time) directly. A missing
// collection or attribute returns the native `DefaultDataArea` value, 0 / false, as the Rust does.
// The Rust `Vault::bool` is `boolean` here (C++ cannot name a method `bool`).
#pragma once

#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/game_data.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// One attribute collection.
struct Collection {
    std::uint64_t class_key{};
    std::uint64_t collection_key{};
    friend bool operator==(const Collection&, const Collection&) = default;
};

// Vault access with the native `DefaultDataArea` fallbacks.
class Vault {
    std::shared_ptr<const skate3::assets::AttribDatabase> source_;

    // `Attrib::Instance::GetAttributePointer`: element `index` of attribute `key` (its
    // definition-sized bytes), nullopt for a null pointer (missing collection or attribute, or an
    // index past the array). A scalar ignores the index, as `Collection::GetData` does.
    std::optional<std::span<const std::uint8_t>> attribute(Collection collection, std::uint64_t key, std::uint32_t index) const {
        if (!source_) return std::nullopt;
        const auto* found = source_->find_collection(collection.class_key, collection.collection_key);
        if (!found) return std::nullopt;
        std::optional<skate3::assets::AttribResolvedField> resolved;
        try {
            resolved = source_->resolve_field(*found, key);
        } catch (const std::exception&) {
            // A cyclic or broken parent chain: the reader cannot resolve it; read it as missing.
            return std::nullopt;
        }
        if (!resolved || !resolved->value) return std::nullopt;
        const auto& value = *resolved->value;
        if (value.array) {
            if (index >= value.array->items.size()) return std::nullopt;
            return value.array->items[index];
        }
        auto bytes = value.raw;
        // An inline entry holds its value at the start of the entry's word.
        if (value.def && value.def->size < bytes.size()) bytes = bytes.first(value.def->size);
        return bytes;
    }

    std::uint32_t word(Collection collection, std::uint64_t key, std::uint32_t index) const {
        const auto bytes = attribute(collection, key, index);
        if (!bytes || bytes->size() < 4) return 0;
        return (std::uint32_t((*bytes)[0]) << 24) | (std::uint32_t((*bytes)[1]) << 16) | (std::uint32_t((*bytes)[2]) << 8) |
               std::uint32_t((*bytes)[3]);
    }

public:
    // No source: every read is its `DefaultDataArea` value.
    Vault() = default;
    explicit Vault(std::shared_ptr<const skate3::assets::AttribDatabase> source) : source_(std::move(source)) {}

    // The retail db.big's skater vault (`load_attrib_database`).
    [[nodiscard]] static Vault load(const std::filesystem::path& db_big) {
        return Vault(skate3::assets::shared_attrib_database(db_big));
    }

    // A 4-byte attribute read as `f32` (0.0 from `DefaultDataArea`).
    [[nodiscard]] float f32(Collection collection, std::uint64_t key) const {
        return std::bit_cast<float>(word(collection, key, 0));
    }

    [[nodiscard]] float f32_at(Collection collection, std::uint64_t key, std::uint32_t index) const {
        return std::bit_cast<float>(word(collection, key, index));
    }

    [[nodiscard]] std::int32_t i32(Collection collection, std::uint64_t key) const {
        return static_cast<std::int32_t>(word(collection, key, 0));
    }

    [[nodiscard]] std::int32_t i32_at(Collection collection, std::uint64_t key, std::uint32_t index) const {
        return static_cast<std::int32_t>(word(collection, key, index));
    }

    // A `bool` attribute (first byte; false from `DefaultDataArea`).
    [[nodiscard]] bool boolean(Collection collection, std::uint64_t key) const {
        const auto bytes = attribute(collection, key, 0);
        return bytes && !bytes->empty() && (*bytes)[0] != 0;
    }

    // Element `index` of attribute `key` as `size` bytes, zero-padded (Rust `Vault::bytes`; all zero from
    // `DefaultDataArea`).
    [[nodiscard]] std::vector<std::uint8_t> bytes(Collection collection, std::uint64_t key, std::uint32_t index, std::size_t size) const {
        std::vector<std::uint8_t> out;
        if (const auto found = attribute(collection, key, index)) out.assign(found->begin(), found->end());
        out.resize(size, 0);
        return out;
    }

    // A `char*` attribute's string (Rust `Vault::text`; nullopt for a missing attribute).
    [[nodiscard]] std::optional<std::string> text(Collection collection, std::uint64_t key) const {
        if (!source_) return std::nullopt;
        const auto* found = source_->find_collection(collection.class_key, collection.collection_key);
        if (!found) return std::nullopt;
        std::optional<skate3::assets::AttribResolvedField> resolved;
        try {
            resolved = source_->resolve_field(*found, key);
        } catch (const std::exception&) {
            return std::nullopt;
        }
        if (!resolved || !resolved->value || !resolved->value->is_text()) return std::nullopt;
        return resolved->value->text();
    }

    [[nodiscard]] bool has_collection(Collection collection) const {
        return source_ && source_->find_collection(collection.class_key, collection.collection_key) != nullptr;
    }

    // Word `index` of the collection's layout (`mLayoutPtr`), 0 when missing (`DefaultDataArea`).
    // (Not used by the global effects; `reverb.rs` `VerbInit` reads its presets this way.)
    [[nodiscard]] std::uint32_t layout_word(Collection collection, std::uint32_t index) const {
        if (!source_) return 0;
        const auto* found = source_->find_collection(collection.class_key, collection.collection_key);
        if (!found || found->layout == 0) return 0;
        // The layout lives in the collections .bin its layout-backed values point into.
        for (const auto& value : found->values) {
            if (value.source != skate3::assets::AttribValueSource::Layout) continue;
            const std::size_t at = std::size_t{found->layout} + 4 * std::size_t{index};
            if (at + 4 > value.heap.size()) return 0;
            return (std::uint32_t(value.heap[at]) << 24) | (std::uint32_t(value.heap[at + 1]) << 16) |
                   (std::uint32_t(value.heap[at + 2]) << 8) | std::uint32_t(value.heap[at + 3]);
        }
        return 0;
    }

    [[nodiscard]] float layout_f32(Collection collection, std::uint32_t index) const {
        return std::bit_cast<float>(layout_word(collection, index));
    }
};

} // namespace skate3::viewer::audio::rwac
