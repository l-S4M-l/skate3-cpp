// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== xex reader ==== Maps the player's own Xbox 360 executable (default.xex, XEX2) and its title update (default.xexp, a
// XEX2 delta patch) into the memory image the console loader makes, so the game can read the tables that only live in the
// executable (stats definitions, crossbar / scoring tables, profile.txt, the water colours). Nothing is ever run.
//
// Format (RECOVERED, matches the ReXGlue 0.10.0 loader byte for byte, research/XEX_READER.md):
//   header       "XEX2", module flags, data offset, security offset, optional headers {key, value | offset}
//   session key  AES-128 decrypt of the security info's key with the retail key (devkit key as the fallback)
//   body         AES-128-CBC (IV 0); compression none, basic (data + zero runs) or normal (SHA-1-chained blocks of LZX)
//   patch        header delta, new session keys, then SHA-1-chained blocks of delta records (zero / copy / LZX against the
//                old bytes) applied to the base image
// Written for this project from the format; no ReXGlue / Xenia / libmspack code is linked or copied.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace skate3::xex {

struct XexImage {
    std::uint32_t base_address = 0;   // where the image sits in the console's address space (0x82000000 for Skate 3)
    std::vector<std::uint8_t> bytes;  // the mapped image, image size bytes from base_address
    bool devkit_key = false;          // the body needed the devkit key (never for a retail disc)
    std::uint32_t patch_source_version = 0, patch_target_version = 0; // xex2 version words of an applied patch, else 0
};

bool looks_like_xex2(std::span<const std::uint8_t> bytes);

// Maps xex and, when patch is not empty, applies it (a delta patch for this exact executable). Throws std::runtime_error
// (message prefixed "XEX: ") on anything malformed, a block hash that does not match, or a patch for another executable.
XexImage map_xex(std::span<const std::uint8_t> xex, std::span<const std::uint8_t> patch = {});

// One LZX stream (Microsoft LZX as the Xbox 360 uses it: 32 KiB frames, no reset interval, no E8 translation) decoded to
// exactly output_size bytes. window_size is a power of two from 32 KiB to 2 MiB. reference, when given, pre-fills the end of
// the window (the delta patches' old bytes) and may be referenced by matches.
std::vector<std::uint8_t> lzx_decompress(std::span<const std::uint8_t> input, std::size_t output_size, std::uint32_t window_size,
                                         std::span<const std::uint8_t> reference = {});

// The two primitives the loader needs, public for the tests.
std::array<std::uint8_t, 20> sha1(std::span<const std::uint8_t> bytes);
class Aes128Decrypt {
public:
    explicit Aes128Decrypt(const std::uint8_t (&key)[16]);
    void block(const std::uint8_t* in, std::uint8_t* out) const;                     // ECB, one 16-byte block
    void cbc(const std::uint8_t* in, std::uint8_t* out, std::size_t size, std::uint8_t (&iv)[16]) const; // whole blocks only
    // cbc() runs the CPU's AES instructions when it has them (AES is exact: the same bytes); this is the portable table version,
    // also cbc()'s fallback (research/PERFORMANCE.md).
    void cbc_portable(const std::uint8_t* in, std::uint8_t* out, std::size_t size, std::uint8_t (&iv)[16]) const;
    static bool hardware_available();
private:
    void cbc_hardware(const std::uint8_t* in, std::uint8_t* out, std::size_t size, std::uint8_t (&iv)[16]) const;
    std::array<std::uint32_t, 44> round_keys_{};
};

} // namespace skate3::xex
