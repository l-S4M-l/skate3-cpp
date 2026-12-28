// SPDX-License-Identifier: GPL-3.0-only
// Original Xbox 360 (Xenos) texture data as the GPU keeps it: the stored format (DXT1/3/5, DXN, 565, 8888, 8) and every
// stored mip level, untiled and byte-swapped into linear little-endian blocks for a desktop GPU (Vulkan BCn / packed formats).
//
// Layout (docs/rendering/WORLD_TEXTURES.md, research/WORLD_STREAMING_TEXTURES.md):
//  - RECOVERED from the data: an RX2 texture's BaseResource holds the base level, then the mips at fetch w5 >> 12 pages
//    (4 KiB) from its start; the sizes of all 2,735 University textures equal the layout below (skate3_xenos_textures).
//  - Xenos rules (Xenia texture_util / xenos.h, ReXGlue renderer/third_party/rexglue_shader): tiled levels are stored in
//    32 x 32-block tiles (XGAddress2DTiledOffset), each level's slice aligned to 4 KiB; mips are padded to next_pow2(base) >> level;
//    once the shorter side is 16 texels or less (packed_mips) the remaining levels share one 32 x 32-block tail tile at
//    GetPackedMipOffset positions. Checked per level: every decoded mip matches the 2x box reduction of the level above.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace skate3::assets {

struct Rx2Texture;

// Desktop formats the Xenos formats map to without re-encoding (the bytes after the fetch constant's endian swap).
enum class GpuTextureFormat : std::uint8_t {
    bc1,      // k_DXT1     -> BC1 RGBA (DXT1's 3-colour mode is transparent black, as D3D9)
    bc2,      // k_DXT2_3   -> BC2
    bc3,      // k_DXT4_5   -> BC3
    bc5,      // k_DXN      -> BC5 (R = first block, G = second)
    b5g6r5,   // k_5_6_5    -> R5G6B5_UNORM_PACK16 (R in bits 11..15)
    b8g8r8a8, // k_8_8_8_8  -> B8G8R8A8_UNORM (A in the high byte of the 32-bit word)
    r8,       // k_8        -> R8_UNORM, sampled as RRRR (the converter's replication)
};

std::uint32_t gpu_format_block_dim(GpuTextureFormat);   // 4 for BCn, else 1
std::uint32_t gpu_format_block_bytes(GpuTextureFormat); // bytes per block / texel
const char* gpu_format_name(GpuTextureFormat);

struct GpuTextureLevel {
    std::uint32_t width{}, height{};  // texels (max(base >> level, 1))
    std::size_t offset{};             // face 0 of this level in GpuTexture::data (16-byte aligned)
    std::size_t face_size{};          // tightly packed blocks of one face; face f at offset + f * face_size
};

struct GpuTexture {
    GpuTextureFormat format{};
    std::uint32_t width{}, height{}, faces = 1; // faces: 1 (2D) or 6 (cube, D3D face order as stored)
    std::vector<GpuTextureLevel> levels;        // the stored levels, mip_min..mip_max (mip_min is 0 in all data seen)
    std::vector<std::uint8_t> data;             // linear blocks, rows top-down as stored (see flip_texture_rows)
    bool rows_flipped = false;
};

// Untiles and byte-swaps every stored level (and cube face) of `texture` from its arena `rx2`. Throws std::runtime_error
// ("Xenos texture: ...") for formats / dimensions outside the list above or a payload smaller than its layout.
GpuTexture extract_xenos_texture(std::span<const std::uint8_t> rx2, const Rx2Texture& texture);

// map_writer.packed_texture stores 2D textures with their rows flipped (the converted UVs are flipped to match) and cube strips
// as decoded. This does the same to every level of an original texture, block-exactly (BC rows inside blocks too). Cubes: no-op.
void flip_texture_rows(GpuTexture&);

// Decodes one level / face to RGBA8 (rows as held). Test and fallback path; BC decoded like park_models' reference decoder.
std::vector<std::uint8_t> decode_texture_level(const GpuTexture&, std::uint32_t level, std::uint32_t face = 0);
// One block of level 0 (face 0) decoded straight from the arena (d x d RGBA texels row-major, d = the format's block size, rows
// as stored), without extracting the texture: a cheap pre-check before extract_xenos_texture + decode_texture_level.
std::vector<std::uint8_t> decode_xenos_block(std::span<const std::uint8_t> rx2, const Rx2Texture&, std::uint32_t bx, std::uint32_t by);

// ==== career story ==== A picture inside a save (a billboard photo, a team photo card): D3DFORMAT 0x1A200152 = DXT1, tiled, bytes
// swapped in pairs, the small levels packed. `rgba`: rows top down; every level is half the one before.
inline constexpr std::uint32_t kSavedDxt1 = 0x1A200152u;
std::vector<std::uint8_t> pack_saved_dxt1(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height, std::uint32_t levels);
GpuTexture unpack_saved_dxt1(std::span<const std::uint8_t> stored, std::uint32_t width, std::uint32_t height, std::uint32_t levels);

// The Xenos storage layout of one texture (exposed for tests / the inspection tool).
struct XenosLevelLayout {
    std::uint32_t width{}, height{};        // texels
    std::uint64_t offset{};                 // byte offset of face 0 in the BaseResource
    std::uint64_t face_stride{};            // bytes between faces
    std::uint32_t pitch_blocks{};           // tiled row pitch in blocks (32-aligned)
    std::uint32_t tail_x{}, tail_y{};       // packed-tail block offset (0 when not packed)
    bool packed{};
};
std::vector<XenosLevelLayout> xenos_texture_layout(const Rx2Texture& texture, std::uint64_t* end = nullptr);

} // namespace skate3::assets
