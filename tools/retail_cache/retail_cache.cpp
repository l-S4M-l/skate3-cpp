// SPDX-License-Identifier: GPL-3.0-only
// ==== dev setup ==== skate3/retail_cache.hpp: the files the game builds itself from the retail db.big / miscload.big.
// The builders are the bodies of the old offline tools (tools/physics_attrib_dump/{skater_profile,board_profile,camera_profile}.cpp,
// tools/anim_export/skater_rig_export.cpp, the PHYS_TPOSE step of tools/prepare_physics_profiles.py), unchanged in what they write.
#include "skate3/retail_cache.hpp"

#include "skate3/anim/animation_banks.hpp"
#include "skate3/anim/animation_frames.hpp"
#include "skate3/anim/pose_math.hpp"
#include "skate3/anim/sha256.hpp"
#include "skate3/anim/sqt.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/board_records.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/skater_drives.hpp"
#include "skate3/skater_joints.hpp"
#include "skate3/skater_profile.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <chrono>
#include <functional>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace skate3::retail_cache {
namespace fs = std::filesystem;
using assets::AttribDatabase;
using assets::AttribValue;
using assets::attrib_hash64;

namespace {
// Bump when any builder's output changes, so existing caches are rebuilt.
constexpr const char* kVersion = "retail-cache 2"; // 2: + freeplay-roster.txt

constexpr std::array<std::uint32_t, 804> kDeckSeedWords{
#include "deck_seed.inc"
};
constexpr const char* kCameraNames[]{
#include "camera_names.inc"
};
// PHYS_TPOSE: the kind-5 record of retail OnBoard.abin (SHA-256 30aa324d...) at byte 11296: a 16-word header (word 1 = 5,
// word 12 = 24 bones), then 24 bone records of 28 big-endian words. The bank stores name hashes; the names are the skater
// bones in record order (tools/prepare_physics_profiles.py PHYS_BONES).
constexpr std::size_t kPhysTposeOffset = 11296, kBoneWords = 28;
constexpr std::array<const char*, 24> kPhysBones{"SKATEBOARD_ROOT", "NECK1", "NECK", "LEFTHAND", "LEFTFOREARM", "LEFTARM",
    "LEFTSHOULDER", "RIGHTHAND", "RIGHTFOREARM", "RIGHTARM", "RIGHTSHOULDER", "SPINE3", "SPINE2", "SPINE1", "SPINE", "LEFTTOEBASE",
    "LEFTFOOT", "LEFTLEG", "LEFTUPLEG", "RIGHTTOEBASE", "RIGHTFOOT", "RIGHTLEG", "RIGHTUPLEG", "HIPS"};

std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 4 > b.size()) throw std::runtime_error("PHYS_TPOSE: OnBoard.abin is truncated");
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3];
}
void write_bytes(const fs::path& out, std::span<const char> bytes) {
    skate3::io::ofstream f(out, std::ios::binary);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!f) throw std::runtime_error("cannot write " + out.string());
}
void write_text(const fs::path& out, const std::string& text) { write_bytes(out, std::span<const char>(text.data(), text.size())); }
std::string read_text(const fs::path& in) {
    skate3::io::ifstream f(in, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// "<size> <mtime ticks>" of an input archive, for the cache manifest.
std::string stamp(const fs::path& p) {
    std::error_code ec;
    const auto size = skate3::io::file_size(p, ec);
    const auto time = skate3::io::last_write_time(p, ec).time_since_epoch().count();
    return std::to_string(size) + " " + std::to_string(time);
}
// Raw layout: each in-layout field's big-endian bytes at its own offset, appended as words (shared by the skater and board
// profiles; nothing is renamed).
template <class Append>
void append_layout(const AttribDatabase& db, const char* cls, const char* key, std::size_t size, Append&& append, std::ostream* log) {
    const auto* c = db.find_class(attrib_hash64(cls));
    const auto* col = db.find_collection(cls, key);
    if (!c || !col) throw std::runtime_error(std::string("Missing ") + cls + "/" + key);
    if (c->layout != size) throw std::runtime_error(std::string("Unexpected layout size for ") + cls);
    std::vector<unsigned char> raw(size, 0);
    for (const auto& f : c->fields) {
        if (!f.in_layout() || f.is_array()) continue;
        const auto r = db.resolve_field(*col, f.key);
        if (!r || !r->value) throw std::runtime_error(std::string("Unresolved field in ") + cls + "/" + key);
        const auto& v = r->value->raw;
        if (f.offset + v.size() > raw.size() || v.size() > f.size) throw std::runtime_error("Field outside layout");
        std::copy(v.begin(), v.end(), raw.begin() + f.offset);
    }
    if (log) *log << cls << '/' << key << " layout " << size << " bytes\n";
    for (std::size_t i = 0; i < size; i += 4)
        append(std::uint32_t(raw[i]) << 24 | std::uint32_t(raw[i + 1]) << 16 | std::uint32_t(raw[i + 2]) << 8 | raw[i + 3]);
}
bool iequal(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}
std::string hex_word(float v) {
    char buffer[9];
    std::snprintf(buffer, sizeof buffer, "%08x", std::bit_cast<std::uint32_t>(v));
    return buffer;
}
std::vector<std::string> tpose_bone_names(const std::string& text) {
    std::vector<std::string> bones;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        std::istringstream fields(line);
        std::string tag, name;
        if (fields >> tag >> name && tag == "BONE") bones.push_back(name);
    }
    if (bones.size() != 24) throw std::runtime_error("PHYS_TPOSE must have 24 bones");
    return bones;
}
} // namespace

Paths paths(const fs::path& root) {
    Paths p;
    p.root = root;
    p.stock_root = root / "stock";
    p.phys_tpose = root / "phys_tpose.txt";
    p.skater_profile = root / "skater-drives.s3skel";
    p.skater_rig = root / "skater-rig.s3rig";
    p.skater_parents = root / "skater-parents.s3parents";
    p.deck_seed = root / "deck.s3deck";
    p.board_profile = root / "board-v4.s3deck";
    p.camera_profile = root / "camera.s3cam";
    p.freeplay_roster = root / "freeplay-roster.txt";
    return p;
}

std::string freeplay_roster_text(const assets::AttribDatabase& db) {
    const auto marquee = assets::attrib_hash64("characters_marquee"), pros = assets::attrib_hash64("pro_skaters"), ip = assets::attrib_hash64("ip");
    constexpr std::uint64_t recipe_field = 0x6C9F05D8DBE7A492ull, enabled = 0x95E4332C22316FF9ull, label_field = 0x174B301910A902C9ull,
                            regular_field = 0xA43E91B7F8380244ull;
    const auto text = [&](const assets::AttribCollection& c, std::uint64_t field) {
        const auto f = db.resolve_field(c, field);
        return f && f->value && f->value->is_text() ? f->value->text() : std::string();
    };
    const auto flag = [&](const assets::AttribCollection& c, std::uint64_t field) {
        const auto f = db.resolve_field(c, field);
        return f && f->value && std::any_of(f->value->raw.begin(), f->value->raw.end(), [](std::uint8_t b) { return b != 0; });
    };
    struct Row { std::string recipe, line; };
    std::vector<Row> rows;
    std::vector<std::uint64_t> seen;
    for (const auto& c : db.collections()) {
        if (c.class_key != marquee || (c.parent != pros && c.parent != ip)) continue;
        if (std::find(seen.begin(), seen.end(), c.key) != seen.end()) continue;
        seen.push_back(c.key);
        const auto recipe = text(c, recipe_field);
        if (recipe.empty() || !flag(c, enabled)) continue;
        const bool initial = std::any_of(std::begin(kNewProfileCharacters), std::end(kNewProfileCharacters), [&](const char* n) { return recipe == n; });
        char key[17];
        std::snprintf(key, sizeof key, "%016llX", static_cast<unsigned long long>(c.key));
        rows.push_back({recipe, std::string(c.parent == pros ? "pro" : "other") + '|' + recipe + '|' + text(c, label_field) + '|' + (initial ? "1" : "0") + '|' +
                                    (flag(c, regular_field) ? "1" : "0") + '|' + key + '\n'});
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.recipe < b.recipe; });
    std::string out;
    for (const auto& r : rows) out += r.line;
    return out;
}

void extract_stock_tree(const fs::path& miscload_big, const fs::path& stock_root) {
    const assets::BigArchive misc(miscload_big);
    std::size_t n = 0;
    for (const auto& e : misc.entries()) {
        std::string path = e.path;
        std::replace(path.begin(), path.end(), '\\', '/');
        const auto low = lower(path);
        if (!(low.starts_with("data/anim/") || low.starts_with("data/state/") || low.starts_with("data/joystick/") ||
              low.starts_with("data/camera/")))
            continue;
        if (path.find("..") != std::string::npos) throw std::runtime_error("unsafe member path in miscload.big: " + path);
        const auto out = stock_root / "private" / "stock" / fs::path(path);
        skate3::io::create_directories(out.parent_path());
        const auto bytes = misc.read(e);
        write_bytes(out, std::span<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        ++n;
    }
    if (n == 0) throw std::runtime_error("miscload.big holds no data/anim, data/state, data/joystick or data/camera members");
}

std::string phys_tpose_text(std::span<const std::uint8_t> onboard) {
    if (be32(onboard, kPhysTposeOffset + 4) != 5 || be32(onboard, kPhysTposeOffset + 48) != kPhysBones.size())
        throw std::runtime_error("OnBoard.abin has no PHYS_TPOSE record at byte 11296 (not the retail bank)");
    std::string out = "S3BONES1 " + anim::sha256_hex(onboard) + " " + std::to_string(kPhysTposeOffset) + "\n";
    for (std::size_t i = 0; i < kPhysBones.size(); ++i) {
        const std::size_t at = kPhysTposeOffset + 64 + i * kBoneWords * 4;
        out += "BONE " + std::string(kPhysBones[i]) + " " + std::to_string(at);
        for (std::size_t w = 0; w < kBoneWords; ++w) {
            char word[10];
            std::snprintf(word, sizeof word, " %08x", be32(onboard, at + w * 4));
            out += word;
        }
        out += "\n";
    }
    return out;
}

void write_skater_profile(const AttribDatabase& db, const std::string& phys_tpose, const fs::path& out, std::ostream* log) {
    std::vector<char> bytes{'S', '3', 'S', 'K', 'E', 'L', '0', '4'};
    const auto append = [&](std::uint32_t w) { for (unsigned j = 0; j < 4; ++j) bytes.push_back(static_cast<char>((w >> (j * 8)) & 255)); };
    // Bones: count, then per bone a 32-byte NUL-padded name and 28 raw words.
    std::istringstream in(phys_tpose);
    std::string line;
    if (!std::getline(in, line) || line.rfind("S3BONES1", 0) != 0) throw std::runtime_error("Expected an S3BONES1 table");
    std::vector<std::pair<std::string, std::vector<std::uint32_t>>> bones;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::istringstream w(line);
        std::string kind, name;
        std::uint64_t offset;
        w >> kind >> name >> offset;
        if (kind != "BONE" || name.size() >= 32) throw std::runtime_error("Bad bone line");
        std::vector<std::uint32_t> words(28);
        for (auto& x : words) { std::string h; w >> h; x = static_cast<std::uint32_t>(std::stoul(h, nullptr, 16)); }
        bones.emplace_back(name, words);
    }
    if (bones.size() != 24) throw std::runtime_error("PHYS_TPOSE must have 24 bones");
    append(static_cast<std::uint32_t>(bones.size()));
    for (const auto& [name, words] : bones) {
        for (unsigned i = 0; i < 32; ++i) bytes.push_back(i < name.size() ? name[i] : '\0');
        for (auto x : words) append(x);
    }
    append_layout(db, "physics_skeleton", "default", 224, append, log);
    append_layout(db, "physics_skeleton_bones", "default", 576, append, log);
    append_layout(db, "physics_skeleton_joints", "default", 440, append, log);
    append_layout(db, "physics_skeleton_drives", "default", 828, append, log);
    append_layout(db, "animation_drives", "local", 16, append, log);
    append_layout(db, "animation_drives", "root", 16, append, log);
    // Scalars read by body construction 82BE4900 outside those layouts.
    const auto scalar = [&](const char* cls, std::uint64_t key) {
        const auto* col = db.find_collection(cls, "default");
        const auto r = col ? db.resolve_field(*col, key) : std::nullopt;
        if (!r || !r->value || (r->value->raw.size() != 4 && r->value->raw.size() != 1))
            throw std::runtime_error(std::string("Unresolved scalar in ") + cls);
        // Full Bool attributes may contain one guest byte, not a padded word. Preserve native lbz at byte0 by placing it in
        // the top byte.
        append(r->value->raw.size() == 1 ? std::uint32_t(r->value->raw[0]) << 24 : r->value->as_u32());
    };
    scalar("physics_skeleton_bones", 0x07204F10DD937907ull);  // [+68] lookup 82BE4940..4970 (capsule radius scalar)
    scalar("physics_wipeout", 0x3689013D7ADBDD2Aull);         // +312, f25 at 82BE4A74
    scalar("animation", 0x6DDD9384BE03A6EAull);               // +352 inertia multiply type (82BE4EDC)
    scalar("animation", 0x425C501754441F41ull);               // +356 inertia factor (82BE4EF4/4F0C)
    scalar("physics_skeleton_joints", 0x9CF0C7C389179E4Cull); // EnforceSwingFree, 82BE6674
    scalar("physics_skeleton_joints", 0x265499FAEA27836Aull); // EnforceTwistFree, 82BE6848
    // Explicit out-of-layout drive values: collision scalar, constructor +216..228, transition +232..276, and invocation-count
    // scalar.
    constexpr std::uint64_t drive_keys[]{0x057EDDFA341F9492ull,
        0xE1A7F2DCFAB0B8D0ull, 0xF300FFD599E1709Eull, 0xF508D452B962F68Dull, 0x15A26B6143E7DF97ull,
        0x138976EAF99DF926ull, 0xC313093118C7A83Full, 0x1E6BDF62043784FCull, 0xBD3E4F132848A588ull,
        0xD7652B4B19BB4747ull, 0xC4B564DFD233CF04ull, 0x14A2DDDD0A35C267ull, 0x24D5AA7F214A901Cull,
        0x6C6CCD16A0A438ADull, 0x7379F8AB250BF611ull, 0x28446A9E25DCC04Cull, 0xB59D493B3DB372C8ull, 0xE1B89BB09D725EECull};
    for (auto key : drive_keys) scalar("physics_skeleton_drives", key);
    for (const char* name : {"Use_Drives", "DriveStrengthLocal", "DriveStrengthRootLocal"}) scalar("animation", attrib_hash64(name));
    // 82BE7C20..7EC0 copies owner+172 + part*24 from a fixed layout offset per part; require it to be PART_<bone> for that
    // part's bone.
    const auto* bones_class = db.find_class(attrib_hash64("physics_skeleton_bones"));
    for (std::size_t i = 0; i < bones.size(); ++i) {
        const auto key = attrib_hash64("PART_" + bones[i].first);
        const auto it = std::find_if(bones_class->fields.begin(), bones_class->fields.end(), [&](const auto& f) { return f.key == key; });
        if (it == bones_class->fields.end() || it->offset != skate3::research::skeleton_bone_data_offsets[i] || it->size != 24)
            throw std::runtime_error("PART_" + bones[i].first + " is not at the 82BE7860 offset");
    }
    constexpr const char* joint_names[]{"JOINT_NECK_NECK1", "JOINT_SPINE3_NECK", "JOINT_LEFT_FOREARM_HAND",
        "JOINT_LEFT_ARM_FOREARM", "JOINT_LEFT_SHOULDER_ARM", "JOINT_SPINE3_LEFT_SHOULDER",
        "JOINT_RIGHT_FOREARM_HAND", "JOINT_RIGHT_ARM_FOREARM", "JOINT_RIGHT_SHOULDER_ARM", "JOINT_SPINE3_RIGHT_SHOULDER",
        "JOINT_SPINE2_SPINE3", "JOINT_SPINE1_SPINE2", "JOINT_SPINE_SPINE1", "JOINT_HIPS_SPINE",
        "JOINT_LEFT_FOOT_TOE_BASE", "JOINT_LEFT_LEG_FOOT", "JOINT_LEFT_UPLEG_LEG", "JOINT_HIPS_LEFT_LEG",
        "JOINT_RIGHT_FOOT_TOE_BASE", "JOINT_RIGHT_LEG_FOOT", "JOINT_RIGHT_UPLEG_LEG", "JOINT_HIPS_RIGHT_LEG"};
    const auto* joint_class = db.find_class(attrib_hash64("physics_skeleton_joints"));
    for (unsigned i = 0; i < 22; ++i) {
        const auto key = attrib_hash64(joint_names[i]);
        const auto it = std::find_if(joint_class->fields.begin(), joint_class->fields.end(), [&](const auto& f) { return f.key == key; });
        if (it == joint_class->fields.end() || it->offset != skate3::research::skeleton_joint_data_offsets[i] || it->size != 20)
            throw std::runtime_error(std::string(joint_names[i]) + " is not at the 82BE7EC4 offset");
    }
    const auto* drive_class = db.find_class(attrib_hash64("physics_skeleton_drives"));
    for (unsigned part = 1; part < 24; ++part) {
        const auto key = attrib_hash64("PART_" + bones[part].first);
        const auto it = std::find_if(drive_class->fields.begin(), drive_class->fields.end(), [&](const auto& f) { return f.key == key; });
        if (it == drive_class->fields.end() || it->offset != skate3::research::skeleton_drive_data_offsets[part - 1] || it->size != 36)
            throw std::runtime_error("Drive PART_" + bones[part].first + " is not at the 82BE78C8 offset");
    }
    write_bytes(out, bytes);
}

void write_skater_rig(const fs::path& stock_root, const std::string& phys_tpose, const fs::path& rig_out, const fs::path& parents_out) {
    using namespace skate3::anim;
    const auto banks = AnimationBanks::load(stock_root);
    const auto frames = AnimationFrames::from_banks(banks);
    const auto bones = tpose_bone_names(phys_tpose);
    const auto& bind = frames.named_pose("RIG_TPOSE");
    if (bind.samples.size() != frames.parents.size()) throw std::runtime_error("RIG_TPOSE size mismatch");
    std::vector<Matrix> globals;
    globals.reserve(bind.samples.size());
    for (const auto& words : bind.samples) globals.push_back(sqt_to_matrix(sqt_from_words(words)));
    compose_hierarchy_in_place(frames.parents, 0, globals);
    const auto find = [&](const std::string& name) {
        for (std::size_t i = 0; i < frames.bone_names.size(); ++i)
            if (iequal(frames.bone_names[i], name)) return i;
        throw std::runtime_error("bone " + name + " not in the bank hierarchy");
    };
    std::vector<std::size_t> indices;
    for (const auto& b : bones) indices.push_back(find(b));
    std::string out = "S3RIG01\nREFERENCE RIG_TPOSE\nSOURCE " + frames.source_sha256 + "\n";
    std::string parents = "S3PAREN01\nSOURCE " + frames.source_sha256 + "\n";
    for (std::size_t part = 0; part < bones.size(); ++part) {
        const auto index = indices[part];
        out += "PART " + std::to_string(part) + " " + bones[part] + " " + std::to_string(index);
        for (const auto& row : globals[index])
            for (const float v : row) out += " " + hex_word(v);
        out += "\n";
        std::int32_t parent = frames.parents[index], physical = -1;
        std::size_t visited = 0;
        while (parent != -1) {
            const auto ancestor = static_cast<std::size_t>(parent);
            if (parent < 0 || ancestor >= frames.parents.size() || visited >= frames.parents.size())
                throw std::runtime_error("invalid/cyclic hierarchy");
            const auto hit = std::find(indices.begin(), indices.end(), ancestor);
            if (hit != indices.end()) { physical = static_cast<std::int32_t>(hit - indices.begin()); break; }
            parent = frames.parents[ancestor];
            ++visited;
        }
        parents += "PART " + std::to_string(part) + " " + bones[part] + " " + std::to_string(physical) + "\n";
    }
    write_text(rig_out, out);
    write_text(parents_out, parents);
}

std::vector<std::uint8_t> deck_seed() {
    std::vector<std::uint8_t> out{'S', '3', 'D', 'E', 'C', 'K', '0', '1'};
    for (const auto w : kDeckSeedWords)
        for (unsigned j = 0; j < 4; ++j) out.push_back(static_cast<std::uint8_t>((w >> (j * 8)) & 255));
    return out;
}

void write_board_profile(const AttribDatabase& db, std::vector<std::uint8_t> seed, const fs::path& out, std::ostream* log) {
    using namespace skate3::research;
    const auto value = [&](const char* cls, const char* name) -> const AttribValue& {
        const auto* c = db.find_collection(cls, "default");
        if (!c) throw std::runtime_error(std::string("Missing collection ") + cls);
        const auto v = db.resolve_field(*c, name);
        if (!v || !v->value) throw std::runtime_error(std::string("Missing attribute ") + cls + "." + name);
        return *v->value;
    };
    const auto number = [&](const char* c, const char* n) { return value(c, n).as_float(); };
    const auto boolean = [&](const char* c, const char* n) {
        const auto& v = value(c, n);
        if (v.raw.empty()) throw std::runtime_error("Empty boolean");
        return v.raw.front() != 0;
    };
    BoardSettings s;
    s.deck_mid_length = number("physicsdeck", "DeckMidLength"); s.wheel_x_distance = number("physicswheels", "WheelXDist");
    s.truck_z_front = number("physicstrucks", "TruckZPosFront"); s.truck_z_back = number("physicstrucks", "TruckZPosBack");
    s.truck_y = number("physicstrucks", "TruckYPos"); s.truck_axis_degrees = number("physicstrucks", "TruckRotationAxisAngle");
    s.truck_twist_velocity_degrees = number("physicstrucks", "TruckTwistLimit"); s.truck_twist_angle_degrees = number("physicstrucks", "TruckTwistAngle");
    s.wheel_swing_velocity_degrees = number("physicswheels", "WheelSwingLimit");
    s.wheel_radius = number("physicswheels", "WheelRadius"); s.wheel_mass = number("physicswheels", "WheelMass");
    s.mass_factor = number("physics_world", "SkateboardMassFactor"); s.truck_mass = number("physicstrucks", "TruckMass");
    s.truck_radius_scalar = number("physicstrucks", "RadiusScalar"); s.truck_half_height_scalar = number("physicstrucks", "HalfHeightScalar");
    s.truck_collisions = boolean("physicstrucks", "TruckEnableVolumeCollisions"); s.linear_truck_drives = boolean("physicstrucks", "UseTruckDrives");
    s.hard_linear_drives = boolean("physicsdeck", "UseHardDrives");
    s.angular_displacement = number("physicstrucks_drives", "Angular_Hard_Displacement");
    s.angular_damping = number("physicstrucks_drives", "Angular_Hard_Damping");
    s.angular_strength = number("physicstrucks_drives", "Angular_Hard_Strength");
    const auto bits = [](float x) { return std::bit_cast<std::uint32_t>(x); };
    s.wheel_material = {bits(number("physicswheels", "WheelStaticFriction")), bits(number("physicswheels", "WheelDynamicFriction")),
                        bits(number("physicswheels", "WheelRestitution"))};
    s.truck_material = {bits(number("physicstrucks", "TruckStaticFriction")), bits(number("physicstrucks", "TruckDynamicFriction")),
                        bits(number("physicstrucks", "TruckRestitution"))};
    std::vector<char> bytes(seed.begin(), seed.end());
    if (bytes.size() < 8 || std::string_view(bytes.data(), 8) != "S3DECK01") throw std::runtime_error("Expected a legacy deck profile");
    bytes[7] = '4';
    const auto append = [&](std::uint32_t w) { for (unsigned j = 0; j < 4; ++j) bytes.push_back(static_cast<char>((w >> (j * 8)) & 255)); };
    // Solver iterations = Simulation+176, written by 82763E00: 50 for owner mode 3, else 25. Callers 8275DF14..30 pass mode 3
    // when the owner byte +16 is 0 (the state observed live); the constructor 82AE4A30 default is also 50. RWMaxIterations is
    // never read into +176.
    const std::uint32_t iterations = 50;
    for (unsigned j = 0; j < 4; ++j) bytes[bytes.size() - 4 + j] = static_cast<char>((iterations >> (j * 8)) & 255);
    // Physics/default layout +0x20 recovered in TRIANGLE_FEATURES.md.
    const auto tolerance = value("physics", "TriangleEdgeCullingTolerance").as_u32();
    for (unsigned j = 0; j < 4; ++j) bytes[bytes.size() - 20 + j] = static_cast<char>((tolerance >> (j * 8)) & 255);
    for (auto w : pack_board_settings(s)) append(w);
    // S3DECK03: raw layouts for the ollie pop kernel 82D93618. S3DECK04: slot-292 trick-height settings, INFERRED
    // anim_motion/jumping (layout match).
    append_layout(db, "physics_jump", "default", 460, append, log);
    for (const char* key : {"easy", "normal", "hardcore", "motorized", "test"}) append_layout(db, "physics_mode", key, 112, append, log);
    append_layout(db, "anim_motion", "jumping", 1960, append, log);
    write_bytes(out, bytes);
}

void write_camera_profile(AttribDatabase& db, const fs::path& out_path, std::ostream* log) {
    for (const char* name : kCameraNames) db.names().add(name);
    std::ostringstream out;
    out << "S3CAM01\n";
    std::size_t lines = 0;
    for (const char* cls : {"camera_shots", "camera", "camera_tracker", "camera_lag_profile", "camera_compass", "camera_positioner",
                            "camera_droppredictor", "camera_shake"}) {
        const auto* c = db.find_class(attrib_hash64(cls));
        if (!c) throw std::runtime_error(std::string("Missing class ") + cls);
        for (const auto& col : db.collections()) {
            if (col.class_key != c->key) continue;
            const std::string name = db.name(col.key);
            auto fields = db.resolve_all(col);
            std::sort(fields.begin(), fields.end(), [](const auto& a, const auto& b) {
                const auto ao = a.value->def ? a.value->def->offset : 0, bo = b.value->def ? b.value->def->offset : 0;
                return ao != bo ? ao < bo : a.value->field < b.value->field;
            });
            out << "C " << cls << ' ' << name << '\n';
            for (const auto& r : fields) {
                const auto& v = *r.value;
                const unsigned off = v.def ? v.def->offset : 0;
                char head[96];
                if (db.name(v.type) == "Attrib::RefSpec") {
                    const auto rs = v.refspec();
                    out << "R " << cls << ' ' << name << ' ' << off << ' ' << db.name(v.field) << ' ' << db.name(rs.class_key) << ' '
                        << db.name(rs.key) << '\n';
                } else if (!v.is_text() && !v.raw.empty()) {
                    std::snprintf(head, sizeof head, "F %s %s %u %s", cls, name.c_str(), off, db.name(v.field).c_str());
                    out << head;
                    for (std::size_t i = 0; i < v.raw.size(); i += 4) {
                        char w[16];
                        if (v.raw.size() - i >= 4) std::snprintf(w, sizeof w, " %02x%02x%02x%02x", v.raw[i], v.raw[i + 1], v.raw[i + 2], v.raw[i + 3]);
                        else std::snprintf(w, sizeof w, " %02x", v.raw[i]);
                        out << w;
                    }
                    out << '\n';
                } else continue;
                ++lines;
            }
        }
    }
    // The old tool wrote through a text-mode std::ofstream: "\n" became "\r\n" on Windows. Keep the bytes the same.
    std::string text = out.str();
#ifdef _WIN32
    std::string crlf;
    crlf.reserve(text.size() + text.size() / 32);
    for (const char ch : text) { if (ch == '\n') crlf += '\r'; crlf += ch; }
    text.swap(crlf);
#endif
    write_text(out_path, text);
    if (log) *log << "camera profile: " << lines << " fields\n";
}

bool write_water(std::span<const std::uint8_t> image, const fs::path& out) {
    constexpr std::uint32_t base = 0x82000000u;
    struct Slice { std::uint32_t va, size; const char* sha; };
    constexpr Slice slices[]{{0x830118D8u, 360, "61bf7349e54e80728f1ea090738445f14a45f62de7891a1b2e445c2f1f8cedac"},
                             {0x83011A40u, 2880, "5dff5c61a6f9a4fcb002d9d808a653309660229d9efc94fe4c468355ba7efb58"}};
    std::vector<char> bytes{'S', '3', 'W', 'A', 'T', 'E', 'R', '1'};
    for (const auto& s : slices) {
        const std::size_t at = s.va - base;
        if (at + s.size > image.size()) return false;
        const auto slice = image.subspan(at, s.size);
        if (anim::sha256_hex(slice) != s.sha) return false;
        bytes.insert(bytes.end(), slice.begin(), slice.end());
    }
    skate3::io::create_directories(out.parent_path());
    write_bytes(out, bytes);
    return true;
}

Paths ensure(const fs::path& game_big_dir, const fs::path& root, std::ostream& log) {
    const auto misc = game_big_dir / "miscload.big", db_big = game_big_dir / "db.big";
    if (!skate3::io::is_regular_file(misc) || !skate3::io::is_regular_file(db_big))
        throw std::runtime_error("the game files have no " + (game_big_dir / "{db,miscload}.big").string() + " (run SETUP.cmd)");
    const std::string manifest = std::string(kVersion) + "\nmiscload " + stamp(misc) + "\ndb " + stamp(db_big) + "\n";
    const auto current = [&](const fs::path& dir) {
        std::error_code ec;
        return skate3::io::is_regular_file(dir / "manifest.txt", ec) && read_text(dir / "manifest.txt") == manifest;
    };
    if (current(root)) return paths(root);

    const auto started = std::chrono::steady_clock::now();
    log << "RETAIL_CACHE building " << root.string() << " from " << game_big_dir.string() << '\n';
    // Build into a folder of our own, then swap it in: two game instances starting at once each build, one wins.
    const auto tid = std::hash<std::thread::id>{}(std::this_thread::get_id());
    const auto stamp_now = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path work = root.parent_path() / (root.filename().string() + ".build-" + std::to_string(tid ^ static_cast<std::size_t>(stamp_now)));
    skate3::io::remove_all(work);
    skate3::io::create_directories(work);
    try {
        const auto p = paths(work);
        extract_stock_tree(misc, p.stock_root);
        const auto onboard_path = p.stock_root / "private/stock/data/anim/OnBoard.abin";
        std::vector<std::uint8_t> onboard;
        {
            skate3::io::ifstream f(onboard_path, std::ios::binary);
            onboard.assign(std::istreambuf_iterator<char>(f), {});
        }
        const auto tpose = phys_tpose_text(onboard);
        write_text(p.phys_tpose, tpose);
        auto db = assets::load_attrib_database(db_big);
        write_skater_profile(db, tpose, p.skater_profile);
        write_skater_rig(p.stock_root, tpose, p.skater_rig, p.skater_parents);
        auto seed = deck_seed();
        write_bytes(p.deck_seed, std::span<const char>(reinterpret_cast<const char*>(seed.data()), seed.size()));
        write_board_profile(db, std::move(seed), p.board_profile);
        write_camera_profile(db, p.camera_profile);
        write_text(p.freeplay_roster, freeplay_roster_text(db));
        write_text(work / "manifest.txt", manifest);
    } catch (...) {
        std::error_code ec;
        skate3::io::remove_all(work, ec);
        throw;
    }
    // Swap in. Another process may have finished first: then its (identical) cache stays.
    std::error_code ec;
    // A virus scanner looking at the new files can refuse the rename for a moment (seen once in a parallel build): retry ~3 s.
    for (int attempt = 0; attempt < 30 && !current(root); ++attempt) {
        if (attempt) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        skate3::io::remove_all(root, ec);
        skate3::io::create_directories(root.parent_path(), ec);
        skate3::io::rename(work, root, ec);
    }
    skate3::io::remove_all(work, ec);
    if (!current(root)) throw std::runtime_error("could not install the retail cache at " + root.string());
    log << "RETAIL_CACHE built in "
        << std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() << " s\n";
    return paths(root);
}

} // namespace skate3::retail_cache
