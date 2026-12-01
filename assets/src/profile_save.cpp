// SPDX-License-Identifier: GPL-3.0-only
// ==== saves ==== The port's player profile, one real SKATER.P (skate3/assets/profile_save.hpp).
#include "skate3/assets/profile_save.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/save_components.hpp"
#include "skate3/assets/save_icon_state.hpp"
#include "skate3/assets/stfs_package.hpp"
#include <algorithm>
#include <atomic>
#include <fstream>
#include <iostream>
#include <iterator>

namespace skate3::assets {
namespace {
MemcardChunk new_group(std::uint32_t tag) {
    MemcardChunk g;
    g.tag = tag;
    g.flags = {1, 0, 0, 0};
    return g;
}
bool is_version_group(const MemcardChunk& c) {
    return c.group() && !c.children.empty() && c.children.front().tag == kSaveVersionTag;
}
std::size_t registry_index(std::uint32_t tag) {
    const auto at = std::find(kSaveRegistry.begin(), kSaveRegistry.end(), tag);
    return static_cast<std::size_t>(at - kSaveRegistry.begin()); // kSaveRegistry.size() when not a savable
}
std::size_t table_index(std::uint32_t tag) {
    const auto table = save_component_table();
    const auto at = std::find_if(table.begin(), table.end(), [&](const SaveComponentInfo& c) { return c.tag == tag; });
    return static_cast<std::size_t>(at - table.begin());
}
} // namespace

MemcardSave make_profile_skeleton() {
    auto save = make_memcard_save(0); // GenerateSaveData: root version 0
    auto version = new_group(kSaveRegistry[0]); // SaveMemcardSaveVersion 8251A1F0: tagged with registry[0]'s hash
    auto& marker = version.children.emplace_back();
    marker.tag = kSaveVersionTag;
    marker.version = 1;
    TupleWriter w;
    w.i32(kSaveVersionValue);
    marker.tuples = std::move(w.tuples);
    save.root.children.push_back(std::move(version));
    for (const auto tag : kSaveRegistry) save.root.children.push_back(new_group(tag));
    return save;
}

void ProfileSave::open(const std::filesystem::path& dir) {
    dir_ = dir;
    path_ = dir / "SKATER.P";
    save_ = make_profile_skeleton();
    from_file_ = dirty_ = write_aside_ = false;
    problem_.clear();
    std::error_code ec;
    std::filesystem::path source = path_;
    if (!skate3::io::exists(source, ec)) source = dir / "ALIAS_SKATER";
    if (!skate3::io::exists(source, ec)) { stats_.load(*this); return; }
    try {
        skate3::io::ifstream in(source, std::ios::binary);
        std::vector<std::uint8_t> bytes = skate3::io::read_rest(in);
        save_ = decode_memcard_save(unwrap_xbox_save(std::move(bytes)));
        save_.wrapped = true; // the port writes the Xbox layout whatever it read (a PS3 SKATER.P is the same payload)
        from_file_ = true;
        // the game's loader matches the groups in registry order, lock step: a save missing one (hand-made, or written by an
        // older port) is laid out again, each group in its place, before anything is written back
        auto& top = save_.root.children;
        bool ordered = top.size() == kSaveRegistry.size() + 1 && is_version_group(top[0]);
        for (std::size_t i = 0; ordered && i < kSaveRegistry.size(); ++i) ordered = top[i + 1].tag == kSaveRegistry[i];
        if (!ordered) {
            auto fixed = make_profile_skeleton();
            auto& slots = fixed.root.children;
            std::vector<MemcardChunk> extra;
            for (auto& g : top) {
                if (is_version_group(g)) { slots[0] = std::move(g); continue; }
                const auto r = registry_index(g.tag);
                if (g.group() && r < kSaveRegistry.size() && slots[r + 1].children.empty()) slots[r + 1] = std::move(g);
                else extra.push_back(std::move(g));
            }
            for (auto& g : extra) slots.push_back(std::move(g));
            save_.root.children = std::move(slots);
            std::cout << "PROFILE_SAVE " << source.string() << ": component groups put back in the game's registry order\n";
        }
        std::cout << "PROFILE_SAVE " << source.string() << " (" << save_.root.children.size() << " component groups)\n";
    } catch (const std::exception& e) {
        problem_ = e.what();
        write_aside_ = source == path_; // never overwrite a save the port could not read
        save_ = make_profile_skeleton();
        std::cout << "PROFILE_SAVE " << source.string() << " not used: " << problem_ << '\n';
    }
    stats_.load(*this);
}

void ProfileSave::configure_statistics(StatsDefinitions definitions) {
    stats_.configure(std::move(definitions));
    stats_.load(*this);
}

MemcardChunk* ProfileSave::group(std::uint32_t group_tag) {
    for (auto& g : save_.root.children)
        if (g.tag == group_tag && g.group() && !is_version_group(g)) return &g;
    return nullptr;
}
const MemcardChunk* ProfileSave::group(std::uint32_t group_tag) const { return const_cast<ProfileSave*>(this)->group(group_tag); }
const MemcardChunk* ProfileSave::leaf(std::uint32_t group_tag, std::uint32_t tag) const {
    if (const auto* g = group(group_tag))
        for (const auto& c : g->children)
            if (c.tag == tag && !c.group()) return &c;
    return nullptr;
}

MemcardChunk& ProfileSave::ensure_component(std::uint32_t group_tag, std::uint32_t tag, std::uint32_t version) {
    auto* g = group(group_tag);
    if (!g) {
        auto& top = save_.root.children;
        const auto want = registry_index(group_tag);
        auto at = top.begin();
        if (at != top.end() && is_version_group(*at)) ++at;
        while (at != top.end() && registry_index(at->tag) <= want) ++at;
        g = &*top.insert(at, new_group(group_tag));
    }
    for (auto& c : g->children)
        if (c.tag == tag && !c.group()) return c;
    const auto want = table_index(tag);
    auto at = g->children.begin();
    while (at != g->children.end() && table_index(at->tag) <= want) ++at;
    auto& leaf = *g->children.insert(at, MemcardChunk{});
    leaf.tag = tag;
    leaf.version = version;
    return leaf;
}

std::optional<NativeUnlockChunk> ProfileSave::unlocks() const {
    const auto* c = leaf(save_tag::unlocks_group, save_tag::unlocks);
    if (!c) return std::nullopt;
    return decode_native_unlock_chunk(encode_memcard_chunk(*c));
}
void ProfileSave::set_unlocks(const NativeUnlockChunk& chunk) {
    auto& c = ensure_component(save_tag::unlocks_group, save_tag::unlocks, NativeUnlockChunk::version);
    c = decode_memcard_chunk(encode_native_unlock_chunk(chunk));
    dirty_ = true;
}
std::optional<NativeChallengeStatusChunk> ProfileSave::challenge_status() const {
    const auto* c = leaf(save_tag::career_group, save_tag::challenge_status);
    if (!c) return std::nullopt;
    return decode_native_challenge_status_chunk(encode_memcard_chunk(*c));
}
void ProfileSave::set_challenge_status(const NativeChallengeStatusChunk& chunk) {
    auto& c = ensure_component(save_tag::career_group, save_tag::challenge_status, NativeChallengeStatusChunk::version);
    c = decode_memcard_chunk(encode_native_challenge_status_chunk(chunk));
    dirty_ = true;
}
std::optional<CacBackEndData> ProfileSave::skaters() const {
    const auto* c = leaf(save_tag::cac_group, save_tag::cac);
    if (!c) return std::nullopt;
    return decode_cac_backend(*c);
}
void ProfileSave::set_skaters(const CacBackEndData& d) {
    encode_cac_backend(d, ensure_component(save_tag::cac_group, save_tag::cac, kCacVersion));
    dirty_ = true;
}

namespace {
std::atomic<std::uint64_t> g_writes{0};
std::function<void(ProfileSave&)>& before_write_hook() { static std::function<void(ProfileSave&)> hook; return hook; }
} // namespace
std::uint64_t ProfileSave::write_count() { return g_writes.load(); }
void ProfileSave::set_before_write(std::function<void(ProfileSave&)> hook) { before_write_hook() = std::move(hook); }

bool ProfileSave::write() {
    if (path_.empty()) return false;
    if (const auto& hook = before_write_hook()) hook(*this); // the savables' SaveData (TU3 825244D0)
    stats_.collect(*this);
    if (!dirty_) return false;
    auto target = path_;
    if (write_aside_) target += ".port-new";
    write_memcard_save(target, save_);
    ++g_writes;
    // No save icon here: TU3 only writes the profile (and shows the icon) for the saves its FE states and the progression ask
    // for (cMsgInitAutosave after a challenge's rewards, Edit Skater's Finish with a change, leaving Options / Music Player /
    // the team screen with a change, a cheat code); the port's other writes keep the file current and stay silent. The
    // callers of those TU3 saves call save_icon::notify_write() (research/BUGFIX_NOV20B.md 5).
    dirty_ = false;
    std::cout << "PROFILE_SAVE written " << target.string() << '\n';
    return true;
}

} // namespace skate3::assets
