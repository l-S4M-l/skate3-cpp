// SPDX-License-Identifier: GPL-3.0-only
// Convenience loaders over the user's own extracted disc data folder (the one
// containing big/ and content/). Nothing here caches or writes game bytes.
#pragma once
#include "skate3/assets/attrib_vlt.hpp"
#include <filesystem>
#include <memory>
#include <vector>

namespace skate3::assets {

// Loads data/db/skaterschema.{vlt,bin} + skatercollections.{vlt,bin} from db.big,
// seeding names from skaterschema_summaryreport.txt when present.
AttribDatabase load_attrib_database(const std::filesystem::path& db_big);
// HOST performance (research/PERFORMANCE.md): the same database, parsed once per process and shared read-only (AttribDatabase's
// const members keep no caches, so any thread may read it). Keyed by the file's absolute path, size and write time; the first
// caller parses while later callers (any thread) wait for it. A failed parse is not kept (the next call tries again).
std::shared_ptr<const AttribDatabase> shared_attrib_database(const std::filesystem::path& db_big);
// The same, then every data/db/**/*.vlt (+ .bin) collection vault of the DLC packs (their own skaterschema excluded), in the given
// order: the database TU3 runs with those packs installed (DLC park lots, park categories, worlds). Unreadable packs are skipped.
AttribDatabase load_attrib_database_with_dlc(const std::filesystem::path& db_big, const std::vector<std::filesystem::path>& dlc_bigs);

} // namespace skate3::assets
