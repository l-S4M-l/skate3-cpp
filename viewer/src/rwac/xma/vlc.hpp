// Variable length codes built from code lengths in tree order, as FFmpeg's
// `ff_vlc_init_from_lengths` (libavcodec/vlc.c) assigns them: the first code is all zeros
// and every later code is the previous one plus one unit of the previous length.
// C++ port of skate2-xma `src/vlc.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). The skate2-xma crate itself is LGPL-2.1-or-later, like
// the FFmpeg code it derives from:
// Copyright (c) 2000-2002 Fabrice Bellard, 2002-2004 Michael Niedermayer
// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once

#include "bits.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac::xma {

inline constexpr std::uint32_t PRIMARY_BITS = 10;

class Vlc {
    struct Code {
        std::uint32_t code;
        std::uint8_t len;
        std::int32_t symbol;
    };

    std::vector<Code> codes_;
    // Indexed by the next `PRIMARY_BITS` bits: the code index + 1, or 0 for a longer code.
    std::vector<std::uint16_t> primary_;

public:
    // `entries`: (length, symbol) pairs in tree order.
    static Vlc from_lengths(const std::vector<std::pair<std::uint8_t, std::int32_t>>& entries, std::int32_t offset) {
        Vlc vlc;
        std::uint64_t code = 0;
        for (const auto& [len, symbol] : entries) {
            if (len == 0) continue;
            vlc.codes_.push_back(Code{static_cast<std::uint32_t>(code), len, symbol + offset});
            code += std::uint64_t{1} << (32 - std::uint32_t{len});
        }
        vlc.primary_.assign(std::size_t{1} << PRIMARY_BITS, 0);
        for (std::size_t index = 0; index < vlc.codes_.size(); ++index) {
            const auto& entry = vlc.codes_[index];
            if (std::uint32_t{entry.len} <= PRIMARY_BITS) {
                const auto first = static_cast<std::size_t>(entry.code >> (32 - PRIMARY_BITS));
                const std::size_t span = std::size_t{1} << (PRIMARY_BITS - std::uint32_t{entry.len});
                for (std::size_t slot = first; slot < first + span; ++slot)
                    vlc.primary_[slot] = static_cast<std::uint16_t>(index + 1);
            }
        }
        return vlc;
    }

    // `get_vlc2`: the symbol, or -1 without consuming bits for a code outside the tree.
    std::int32_t decode(BitReader& reader) const {
        const std::uint32_t peek = reader.show_bits32();
        const std::uint16_t slot = primary_[static_cast<std::size_t>(peek >> (32 - PRIMARY_BITS))];
        std::size_t index;
        if (slot != 0) {
            index = static_cast<std::size_t>(slot - 1);
        } else {
            const auto after = static_cast<std::size_t>(
                std::partition_point(codes_.begin(), codes_.end(), [&](const Code& entry) { return entry.code <= peek; }) -
                codes_.begin());
            if (after == 0) return -1;
            index = after - 1;
        }
        const Code entry = codes_[index];
        const std::uint64_t span = std::uint64_t{1} << (32 - std::uint32_t{entry.len});
        if (std::uint64_t{peek} >= std::uint64_t{entry.code} + span) return -1;
        reader.skip_bits(std::size_t{entry.len});
        return entry.symbol;
    }
};

} // namespace skate3::viewer::audio::rwac::xma
