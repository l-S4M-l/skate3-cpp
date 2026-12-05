// SPDX-License-Identifier: GPL-3.0-only
// A challenge as TU3 runs it, read from the retail db.big (and DLC packs) at run time: its challenges / challenge_global_data /
// challenge_local_data collections and its StateGraph's states and Lua handlers (no export, no converted file).
//
// RECOVERED layout (research/PARTY_PLAY.md "Data"):
//  - challenges (class 0x8876E0B556740E36, challengebanks/main.vlt): StateGraph = RefSpec to challenge_stategraph
//    (0x3EACD8F6F7B31F63, its own vault challenge_stategraph/<name>.vlt); GlobalData (challenge_global_data 0xA4F35B159D7432B5);
//    Hash_D7BB2B160CAF8ED6 = challenge_local_data (0x46A56ADDF284C381, vault challenge_local_data/<name>.vlt).
//  - challenge_stategraph field Hash_3CB7BA2AFC9BDE42 = the states (challenge_states 0x2DEE2B54D25C86C4): Name and
//    Hash_810394ECEFE7E48B = the handlers (challenge_messagehandlers 0x038FA43A118377A5): Name (the message) and
//    Hash_C3CD4B4183274819 = Attrib::Blob {u32 size, u32 offset into the vault's .bin} holding the Lua chunk.
#pragma once
#include "skate3/missions/challenge_runtime.hpp"
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace skate3::assets { class AttribDatabase; struct AttribCollection; struct AttribValue; }

namespace skate3::missions {

class ChallengeDatabase {
public:
    // db.big (base game) and every DLC pack the game runs with (their data/db vaults override the base ones).
    ChallengeDatabase(const std::filesystem::path& db_big, const std::vector<std::filesystem::path>& dlc_bigs);
    ~ChallengeDatabase();
    ChallengeDatabase(const ChallengeDatabase&) = delete;
    ChallengeDatabase& operator=(const ChallengeDatabase&) = delete;

    struct Challenge {
        std::string name;                  // e.g. skate_dwtn_01
        std::uint64_t key{};               // attrib key of the challenges collection
        std::string graph;                 // its StateGraph's collection name (skate, 1up ...)
        std::uint64_t graph_key{};         // its StateGraph's collection key
        std::string title_id;              // global data Title (a HAL id)
        int type = -1;                     // global data ChallengeType
        std::string start_locator;         // global data Location
        std::string world;                 // global data World (dist_downtown ...)
        std::uint64_t world_key{};         // its `world` collection key
        int source = 0;                    // where its collection was first read: 0 db.big, n the n-th DLC pack
    };
    std::optional<Challenge> challenge(std::string_view name) const;
    // Every challenges collection with a name, in the database's collection order (base vaults, then the DLC packs').
    std::vector<Challenge> challenges() const;
    ChallengeGraphCode graph(const Challenge&) const;            // throws when the graph or a handler cannot be read
    // `self` for the challenge: local data, then global data, each through its inheritance chain.
    std::shared_ptr<const ChallengeDataProvider> data(const Challenge&) const;

    const assets::AttribDatabase& attrib() const { return *db_; }
    std::vector<std::string> warnings() const { return warnings_; }
    // Field type name ("EA::Reflection::Float" ...) of a challenge field, for diagnostics.
    std::string field_type(const Challenge&, std::string_view field) const;
    // A field the challenge's records set (local data, global data, the challenge, each with its parents), nullopt when none
    // does: unlike data()->field(), never the type's default. A name the data has no string for goes as "Hash_<16 hex>".
    std::optional<ChallengeValue> set_field(const Challenge&, std::string_view field) const;
    // ==== manuals connect ==== whether manuals keep a combo going while the challenge runs (the scoring's
    // manuals_are_connectors, the players' row byte +0x74). RECOVERED (TU3 8256C840, run when a challenge activity starts):
    // when the global data sets the Bool Hash_0661A17AA0E5C774 (no name string in the data) every player's row takes it;
    // a challenge that does not set it leaves them as they are (true: the rows' reset), and the activity's end (8256CAB0)
    // sets every row back to true. Set false: the base game's plain Spot Battles (Library Exit, Wrong Hole ...) and the
    // career's Own the Spot: a landed trick banks after its landing even into a manual. Set true: the 1-Ups, Aletown Alley.
    // Not set: Session Spots, the DLC spots (Maloof Edge ...), S.K.A.T.E., Hall of Meat. nullopt = not set.
    std::optional<bool> manuals_are_connectors(const Challenge& c) const {
        const auto v = set_field(c, "Hash_0661A17AA0E5C774");
        return v ? std::optional<bool>(v->truthy()) : std::nullopt;
    }

private:
    std::unique_ptr<assets::AttribDatabase> db_;
    std::vector<std::string> warnings_;
    std::vector<std::size_t> source_ends_; // the collection count after db.big, then after each DLC pack
};

// A value of one Attrib field as the Lua binding pushes it (scalars, Text, RefSpec, locator structs, arrays with Count).
ChallengeValue challenge_value_from_attrib(const assets::AttribDatabase&, const assets::AttribValue&);
// The Lua value of a trigger volume instance id (tTriggerVolumeInstanceID +8, message.VolumeID): 16 lower-case hex digits.
std::string challenge_volume_id(std::uint64_t id);

} // namespace skate3::missions
