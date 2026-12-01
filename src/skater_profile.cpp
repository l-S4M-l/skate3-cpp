#include "skate3/skater_profile.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace skate3::research {
namespace {
float f(std::uint32_t w) { return std::bit_cast<float>(w); }
}
std::array<float, 3> PhysicsBoneRecord::size() const { return {f(words[8]), f(words[9]), f(words[10])}; }
std::array<float, 4> PhysicsBoneRecord::rotation() const { return {f(words[12]), f(words[13]), f(words[14]), f(words[15])}; }
std::array<float, 3> PhysicsBoneRecord::translation() const { return {f(words[16]), f(words[17]), f(words[18])}; }

SkaterProfile SkaterProfile::read(const std::filesystem::path& path) {
    skate3::io::ifstream in(path, std::ios::binary);
    char magic[8]{};
    if (!in.read(magic, 8) || (std::string_view(magic, 8) != "S3SKEL02" && std::string_view(magic, 8) != "S3SKEL03" && std::string_view(magic, 8) != "S3SKEL04")) throw std::runtime_error("Bad skater profile header");
    const auto word = [&] {
        unsigned char b[4];
        if (!in.read(reinterpret_cast<char*>(b), 4)) throw std::runtime_error("Truncated skater profile");
        return std::uint32_t(b[0]) | std::uint32_t(b[1]) << 8 | std::uint32_t(b[2]) << 16 | std::uint32_t(b[3]) << 24;
    };
    SkaterProfile p;
    const auto count = word();
    if (count != 24) throw std::runtime_error("Skater profile must hold 24 PHYS_TPOSE bones");
    for (std::uint32_t i = 0; i < count; ++i) {
        PhysicsBoneRecord b;
        char name[32]{};
        if (!in.read(name, 32)) throw std::runtime_error("Truncated bone name");
        b.name.assign(name, strnlen(name, 32));
        for (auto& w : b.words) w = word();
        p.bones.push_back(std::move(b));
    }
    for (auto& w : p.skeleton) w = word();
    for (auto& w : p.skeleton_bones) w = word();
    for (auto& w : p.skeleton_joints) w = word();
    for (auto& w : p.skeleton_drives) w = word();
    for (auto& w : p.animation_drives_local) w = word();
    for (auto& w : p.animation_drives_root) w = word();
    p.capsule_radius_scalar = word();
    p.ragdoll_inverse_mass_factor = word();
    p.inertia_multiply_type = word();
    p.inertia_factor = word();
    if (std::string_view(magic, 8) != "S3SKEL02") p.joint_free_modes = std::array{word(), word()};
    if (std::string_view(magic, 8) == "S3SKEL04") {
        p.drive_attributes.emplace();for(auto& w:*p.drive_attributes)w=word();
    }
    if (in.peek() != std::char_traits<char>::eof()) throw std::runtime_error("Trailing data in skater profile");
    return p;
}

std::array<std::uint32_t, 6> SkaterProfile::bone_data(std::size_t part) const {
    if (part >= 24) throw std::out_of_range("Skeleton bone part");
    std::array<std::uint32_t, 6> r{};
    std::copy_n(skeleton_bones.begin() + skeleton_bone_data_offsets[part] / 4, 6, r.begin());
    return r;
}

int SkaterProfile::bone_index(const std::string& name) const {
    const auto lower = [](std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
    const auto key = lower(name);
    for (std::size_t i = 0; i < bones.size(); ++i) if (lower(bones[i].name) == key) return static_cast<int>(i);
    return -1;
}
}
