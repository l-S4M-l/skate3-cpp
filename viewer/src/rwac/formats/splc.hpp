// Splicer banks (`SPLC` version 3, `SpliceManager::LoadSpliceBank` 0x82a7cd08 /
// `AddToContainer` 0x82a7bf60). Big-endian.
// C++ port of skate2-audio `formats/splc.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace skate3::viewer::audio::rwac {

// `Splicer::SPLICE_SampleRef` (72 bytes).
struct SampleRef {
    std::uint16_t sample_index{};
    std::int8_t splice_type{};
    std::uint8_t voice_type{};
    float volume{};
    float pitch{};
    float time_stretch{};
    float az{};
    float offset{};
    float seek_point{};
    float duration{};
    float fade_in{};
    float fade_out{};
    std::uint8_t fade_curve_types{};
    float rnd_vol{};
    float rnd_pitch{};
    float rnd_offset{};
    float pitch_weighting{};
    std::uint8_t priority{};
    std::uint8_t roll_off_type{};
    float probability_of_playing{};
    bool lfe_only{};

    bool operator==(const SampleRef&) const = default;
};

// `Splicer::SPLICE_SampleCluster`: one layer of a splice, a choice among sample refs.
struct SampleCluster {
    // `meRandomizationField`: the selection state `GenerateRandomIndex` keeps in the bank.
    std::uint32_t randomization_field{};
    std::uint8_t randomization_type{};
    std::vector<SampleRef> refs;

    bool operator==(const SampleCluster&) const = default;
};

// `Splicer::SPLICE_Data` (36 bytes).
struct SpliceData {
    std::uint32_t name_hash{};
    std::uint16_t splice_index{};
    std::int8_t splice_type{};
    float volume{};
    float pitch{};
    float rnd_pitch{};
    float rnd_vol{};
    float duration{};
    std::uint8_t voice_type{};
    std::vector<SampleCluster> clusters;

    bool operator==(const SpliceData&) const = default;
};

// `Splicer::SPLICE_SpliceClusters` (72 bytes): a random choice among splices.
struct SpliceCluster {
    // `muRandomHistory`: the selection state `GenerateRandomIndex` keeps in the bank.
    std::uint32_t random_history{};
    std::vector<std::uint16_t> splice_indices;
    std::uint8_t randomization_type{};

    bool operator==(const SpliceCluster&) const = default;
};

// `SpliceContainer::TableOfContentsEntry`.
struct TocEntry {
    std::int32_t sample_data{};
    std::int32_t seek_table{};
    std::uint32_t hash{};

    bool operator==(const TocEntry&) const = default;
};

// Rust `SplcError { Magic, Version(i32), Truncated }`.
struct SplcError {
    enum class Kind : std::uint8_t { Magic, Version, Truncated };
    Kind kind{Kind::Truncated};
    // The version of `Version(i32)`; 0 for the other kinds.
    std::int32_t version{};

    static SplcError magic() { return SplcError{Kind::Magic, 0}; }
    static SplcError version_error(std::int32_t v) { return SplcError{Kind::Version, v}; }
    static SplcError truncated() { return SplcError{Kind::Truncated, 0}; }

    bool operator==(const SplcError&) const = default;
};

struct SpliceBank;

// Rust `Result<SpliceBank, SplcError>`.
using SpliceBankResult = std::variant<SpliceBank, SplcError>;

struct SpliceBank {
    std::string identifier;
    std::vector<SpliceData> splices;
    std::vector<SpliceCluster> clusters;
    std::vector<TocEntry> toc;
    // The whole file; sample data starts at `sample_base`.
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    std::size_t sample_base{};

    // Parses a bank; `splice_type` is the slot it loads into (written into every sample ref,
    // as `AddToContainer` does).
    static SpliceBankResult parse(std::shared_ptr<const std::vector<std::uint8_t>> bytes, std::int8_t splice_type);
};

namespace splc_detail {

// The `?` of the Rust reader: a failed read throws its SplcError up to `SpliceBank::parse`.
struct Reader {
    const std::vector<std::uint8_t>& data;

    template<std::size_t N> std::array<std::uint8_t, N> bytes(std::size_t at) const {
        if (at > data.size() || data.size() - at < N) throw SplcError::truncated();
        std::array<std::uint8_t, N> out{};
        std::memcpy(out.data(), data.data() + at, N);
        return out;
    }
    std::uint8_t u8(std::size_t at) const { return bytes<1>(at)[0]; }
    std::uint16_t u16(std::size_t at) const {
        const auto b = bytes<2>(at);
        return static_cast<std::uint16_t>((static_cast<std::uint32_t>(b[0]) << 8) | b[1]);
    }
    std::int32_t i32(std::size_t at) const { return static_cast<std::int32_t>(u32(at)); }
    std::uint32_t u32(std::size_t at) const {
        const auto b = bytes<4>(at);
        return (static_cast<std::uint32_t>(b[0]) << 24) | (static_cast<std::uint32_t>(b[1]) << 16) |
               (static_cast<std::uint32_t>(b[2]) << 8) | static_cast<std::uint32_t>(b[3]);
    }
    float f32(std::size_t at) const { return std::bit_cast<float>(u32(at)); }
};

inline SampleRef sample_ref(const Reader& r, std::size_t at) {
    return SampleRef{
        .sample_index = r.u16(at),
        .splice_type = static_cast<std::int8_t>(r.u8(at + 2)),
        .voice_type = r.u8(at + 3),
        .volume = r.f32(at + 0x04),
        .pitch = r.f32(at + 0x08),
        .time_stretch = r.f32(at + 0x0C),
        .az = r.f32(at + 0x10),
        .offset = r.f32(at + 0x14),
        .seek_point = r.f32(at + 0x18),
        .duration = r.f32(at + 0x1C),
        .fade_in = r.f32(at + 0x20),
        .fade_out = r.f32(at + 0x24),
        .fade_curve_types = r.u8(at + 0x28),
        .rnd_vol = r.f32(at + 0x2C),
        .rnd_pitch = r.f32(at + 0x30),
        .rnd_offset = r.f32(at + 0x34),
        .pitch_weighting = r.f32(at + 0x38),
        .priority = r.u8(at + 0x3C),
        .roll_off_type = r.u8(at + 0x3D),
        .probability_of_playing = r.f32(at + 0x40),
        .lfe_only = r.u8(at + 0x44) != 0,
    };
}

// `String::from_utf8_lossy`: each maximal invalid subpart becomes U+FFFD.
inline std::string from_utf8_lossy(const std::uint8_t* s, std::size_t n) {
    static constexpr char REPLACEMENT[] = "\xEF\xBF\xBD";
    std::string out;
    std::size_t i = 0;
    while (i < n) {
        const std::uint8_t b = s[i];
        if (b < 0x80) {
            out.push_back(static_cast<char>(b));
            ++i;
            continue;
        }
        std::size_t width = 0;
        std::uint8_t lo = 0x80, hi = 0xBF; // range of the second byte
        if (b >= 0xC2 && b <= 0xDF) width = 2;
        else if (b == 0xE0) { width = 3; lo = 0xA0; }
        else if ((b >= 0xE1 && b <= 0xEC) || b == 0xEE || b == 0xEF) width = 3;
        else if (b == 0xED) { width = 3; hi = 0x9F; }
        else if (b == 0xF0) { width = 4; lo = 0x90; }
        else if (b >= 0xF1 && b <= 0xF3) width = 4;
        else if (b == 0xF4) { width = 4; hi = 0x8F; }
        if (width == 0) {
            out += REPLACEMENT;
            ++i;
            continue;
        }
        std::size_t j = i + 1;
        bool valid = true;
        for (std::size_t k = 1; k < width; ++k, ++j) {
            const std::uint8_t first = k == 1 ? lo : 0x80;
            const std::uint8_t last = k == 1 ? hi : 0xBF;
            if (j >= n || s[j] < first || s[j] > last) {
                valid = false;
                break;
            }
        }
        if (valid) {
            out.append(reinterpret_cast<const char*>(s + i), width);
        } else {
            out += REPLACEMENT;
        }
        i = j;
    }
    return out;
}

} // namespace splc_detail

inline SpliceBankResult SpliceBank::parse(std::shared_ptr<const std::vector<std::uint8_t>> bytes, std::int8_t splice_type) {
    using splc_detail::Reader;
    using splc_detail::sample_ref;
    try {
        const Reader r{*bytes};
        if (r.bytes<4>(0) != std::array<std::uint8_t, 4>{'S', 'P', 'L', 'C'}) {
            return SplcError::magic();
        }
        const std::int32_t version = r.i32(4);
        if (version != 3) {
            return SplcError::version_error(version);
        }
        const auto meta_size = static_cast<std::size_t>(std::max(r.i32(8), 0));
        const auto num_splices = static_cast<std::size_t>(std::max(r.i32(12), 0));
        const auto num_clusters = static_cast<std::size_t>(std::max(r.i32(16), 0));
        const auto num_loops = static_cast<std::size_t>(std::max(r.i32(20), 0));
        const auto num_samples = static_cast<std::size_t>(std::max(r.i32(24), 0));
        std::string identifier;
        {
            const auto raw = r.bytes<32>(28);
            identifier = splc_detail::from_utf8_lossy(raw.data(), raw.size());
            while (!identifier.empty() && identifier.back() == '\0') identifier.pop_back();
        }
        const std::size_t meta = 60;
        std::size_t cursor = meta + 36 * num_splices + 72 * num_clusters + 24 * num_loops;
        std::vector<SpliceData> splices;
        splices.reserve(num_splices);
        for (std::size_t i = 0; i < num_splices; ++i) {
            const std::size_t at = meta + 36 * i;
            const auto count = static_cast<std::size_t>(r.u8(at + 7));
            std::vector<SampleCluster> clusters;
            clusters.reserve(count);
            for (std::size_t c = 0; c < count; ++c) {
                const std::uint32_t randomization_field = r.u32(cursor + 4);
                const auto refs_count = static_cast<std::size_t>(r.u8(cursor + 8));
                const std::uint8_t randomization_type = r.u8(cursor + 9);
                std::vector<SampleRef> refs;
                refs.reserve(refs_count);
                for (std::size_t k = 0; k < refs_count; ++k) {
                    SampleRef sample = sample_ref(r, cursor + 12 + 72 * k);
                    sample.splice_type = splice_type;
                    refs.push_back(sample);
                }
                cursor += 12 + 72 * refs_count;
                clusters.push_back(SampleCluster{randomization_field, randomization_type, std::move(refs)});
            }
            splices.push_back(SpliceData{
                .name_hash = r.u32(at),
                .splice_index = r.u16(at + 4),
                .splice_type = splice_type,
                .volume = r.f32(at + 8),
                .pitch = r.f32(at + 0x0C),
                .rnd_pitch = r.f32(at + 0x10),
                .rnd_vol = r.f32(at + 0x14),
                .duration = r.f32(at + 0x18),
                .voice_type = r.u8(at + 0x1C),
                .clusters = std::move(clusters),
            });
        }
        std::vector<SpliceCluster> clusters;
        clusters.reserve(num_clusters);
        for (std::size_t i = 0; i < num_clusters; ++i) {
            const std::size_t at = meta + 36 * num_splices + 72 * i;
            const std::size_t count = std::min(static_cast<std::size_t>(r.u8(at + 0x44)), std::size_t{32});
            std::vector<std::uint16_t> splice_indices;
            splice_indices.reserve(count);
            for (std::size_t k = 0; k < count; ++k) splice_indices.push_back(r.u16(at + 4 + 2 * k));
            clusters.push_back(SpliceCluster{
                .random_history = r.u32(at),
                .splice_indices = std::move(splice_indices),
                .randomization_type = r.u8(at + 0x45),
            });
        }
        std::size_t toc_at = 60 + meta_size;
        toc_at += (4 - toc_at % 4) % 4;
        std::vector<TocEntry> toc;
        toc.reserve(num_samples);
        for (std::size_t i = 0; i < num_samples; ++i) {
            const std::size_t at = toc_at + 12 * i;
            toc.push_back(TocEntry{.sample_data = r.i32(at), .seek_table = r.i32(at + 4), .hash = r.u32(at + 8)});
        }
        std::size_t sample_base = toc_at + 12 * num_samples;
        sample_base += (4 - sample_base % 4) % 4;
        return SpliceBank{std::move(identifier), std::move(splices), std::move(clusters), std::move(toc), std::move(bytes), sample_base};
    } catch (const SplcError& error) {
        return error;
    }
}

} // namespace skate3::viewer::audio::rwac
