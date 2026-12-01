// SPDX-License-Identifier: GPL-3.0-only
// The challenge / progression / state-graph vaults of the retail db.big (and of the DLC packs), read at run time.
//
// RECOVERED layout (db.big, 508 collection vaults over one schema): data/db/challengebanks/main (challenge definitions,
// objectives, global data), data/db/progressionbanks/main, data/db/challenge_local_data/<challenge> (463: a challenge's
// local data, contest rounds, race heats / legs / gates), data/db/challenge_stategraph/<graph> (41: graphs, states,
// message handlers with their Lua bytecode). The same (class, key) occurs in several vaults (each vault carries its own
// copies of its parents, e.g. `default` / `main`, and the *_ol variants reuse keys), so a vault is its own database and a
// reference into another vault names it: AttribSysUtils::tVaultedRefSpec = Attrib::RefSpec (class u64, key u64, extra u64)
// + a pointer to the vault's file name + a word.
//
// Nothing is converted or cached on disk: vaults are parsed from the archives on first use.
#pragma once
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::assets {

class ChallengeDb {
public:
    // db.big plus the DLC packs (find_dlc_bigs order; a pack's vault of the same path replaces the base game's, a new path
    // adds a vault). Throws when db.big or its schema is missing; an unreadable pack is skipped.
    ChallengeDb(const std::filesystem::path& db_big, const std::vector<std::filesystem::path>& dlc_bigs = {});
    ~ChallengeDb();
    ChallengeDb(const ChallengeDb&) = delete;
    ChallengeDb& operator=(const ChallengeDb&) = delete;

    struct VaultInfo {
        std::string path;    // lower case, no extension: "data/db/challengebanks/main"
        std::string package; // "" for the base game, else the DLC pack's file stem
    };
    const std::vector<VaultInfo>& vaults() const { return infos_; }

    // The vault's database (parsed on first use; nullptr when there is no such vault or it does not parse).
    // `vault` is matched without case, with or without "data/db/" and an extension; a bare name such as "main.vlt" or
    // "film_univ_05" (what a tVaultedRefSpec stores) matches when exactly one vault has that file name.
    const AttribDatabase* vault(std::string_view vault) const;
    std::string vault_path(std::string_view vault) const; // the canonical path of that match, "" when none

    // A collection and where it lives.
    struct Ref {
        const AttribDatabase* db{};
        const AttribCollection* collection{};
        std::string vault;
        explicit operator bool() const { return collection != nullptr; }
    };
    Ref find(std::string_view vault, std::uint64_t class_key, std::uint64_t key) const;
    Ref find(std::string_view vault, std::string_view class_name, std::string_view name) const;

    // A reference stored in a value of `from`: `raw` is one Attrib::RefSpec (24 bytes) or AttribSysUtils::tVaultedRefSpec
    // (32 bytes: + vault name pointer into `heap`, + word). A vaulted reference resolves in the vault it names; a plain one
    // in `from`'s vault, then in the always-loaded banks (challengebanks/main, progressionbanks/main,
    // challenge_local_data_framework) (INFERRED order: TU3's Attrib database is global and the main banks are
    // always loaded; a plain reference in the retail data always resolves in one of those three).
    Ref follow(const Ref& from, std::span<const std::uint8_t> raw, std::span<const std::uint8_t> heap) const;
    // Every element of a reference value (a scalar or an array), in order; unresolved ones are returned empty.
    std::vector<Ref> follow_all(const Ref& from, const AttribValue& value) const;

    // The parent collection (same vault, else the always-loaded banks); empty at the root.
    Ref parent(const Ref& ref) const;
    // The field through `ref`'s inheritance chain (child first), nullptr when no collection of the chain has it.
    // `owner` (when given) receives the collection that supplied it: references inside the value resolve from there.
    const AttribValue* field(const Ref& ref, std::uint64_t key, Ref* owner) const;
    const AttribValue* field(const Ref& ref, std::uint64_t key) const { return field(ref, key, nullptr); }
    const AttribValue* field(const Ref& ref, std::string_view name) const { return field(ref, attrib_hash64(name)); }

    // Attrib::Blob {u32 size, u32 pointer}: its bytes in the vault's heap (empty for a null blob).
    static std::span<const std::uint8_t> blob(const AttribValue& value);
    static std::span<const std::uint8_t> blob(std::span<const std::uint8_t> raw, std::span<const std::uint8_t> heap);

private:
    struct Vault;
    std::vector<VaultInfo> infos_;
    std::vector<std::unique_ptr<Vault>> vaults_;
    std::map<std::string, std::size_t, std::less<>> by_path_;
    std::multimap<std::string, std::size_t, std::less<>> by_name_;
    std::vector<std::unique_ptr<BigArchive>> archives_;
    std::vector<std::uint8_t> schema_vlt_, schema_bin_;
    NameTable names_;
    const Vault* resolve(std::string_view vault) const;
};

} // namespace skate3::assets
