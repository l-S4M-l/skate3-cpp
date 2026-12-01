// SPDX-License-Identifier: GPL-3.0-only
// Challenge definitions and their state graphs, read from the retail vaults at run time (assets::ChallengeDb).
//
// RECOVERED record shapes (db.big, field names by attrib hash where no string is known):
//   challenges              Name, GlobalData (RefSpec -> challenge_global_data, main bank),
//                           D7BB2B160CAF8ED6 (tVaultedRefSpec -> challenge_local_data in data/db/challenge_local_data/<id>),
//                           StateGraph (tVaultedRefSpec -> challenge_stategraph in data/db/challenge_stategraph/<graph>)
//   challenge_stategraph    Name, 3CB7BA2AFC9BDE42 (RefSpec[] -> challenge_states). A derived graph (photo_skate2 from
//                           objectives_shared, hall_of_meat from turn_based_uniform ...) authors its own complete list, so
//                           the child's list is the graph's (the parents' are not merged in).
//   challenge_states        Name, 810394ECEFE7E48B (RefSpec[] -> challenge_messagehandlers)
//   challenge_messagehandlers  Name (the message), 6931057318D2132E (u32 message id), C3CD4B4183274819 (Attrib::Blob: the
//                           Lua chunk `function h_<key>(self, message, vars, sharedvars, globalvars)`)
#pragma once
#include "skate3/assets/challenge_db.hpp"
#include "skate3/missions/state_graph.hpp"
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::challenge {

inline constexpr std::string_view kMainBank = "data/db/challengebanks/main";
inline constexpr std::uint64_t kFieldLocalData = 0xD7BB2B160CAF8ED6ull;
inline constexpr std::uint64_t kFieldGraphStates = 0x3CB7BA2AFC9BDE42ull;
inline constexpr std::uint64_t kFieldStateHandlers = 0x810394ECEFE7E48Bull;
// The progression graphs (progression_stategraph / progression_state / progression_handler, the career's actions) have the
// same shape; their state list (same field key) and handler list hold ClassRefSpec elements, and the handler list's key is:
inline constexpr std::uint64_t kFieldProgressionStateHandlers = 0x2CCC81EDC5EC2AAAull;
inline constexpr std::uint64_t kFieldHandlerMessageId = 0x6931057318D2132Eull;
inline constexpr std::uint64_t kFieldHandlerChunk = 0xC3CD4B4183274819ull;

// A challenge definition and the records its state graph reads through `self` (TU3: the graph's data containers).
struct ChallengeRecords {
    std::string id;
    assets::ChallengeDb::Ref definition, global_data, local_data, graph;
};
// The vaults that hold `challenges` records: the main bank, then each DLC pack's own bank (RECOVERED from the packs:
// data/db/challengebanks/dlc_mmcn, dlc_play, dlc_player1, dlc_dwgh and data/db/dlc_creator).
std::vector<std::string> challenge_banks(const assets::ChallengeDb& db);
// The `challenges` record `id` (main bank first, then the packs') with its references resolved; nullopt when there is none.
std::optional<ChallengeRecords> find_challenge(const assets::ChallengeDb& db, std::string_view id);
// Every `challenges` record name (templates, online and debug records included), bank by bank in vault order, each once.
std::vector<std::string> challenge_ids(const assets::ChallengeDb& db);

// The graph's states and handlers. Handler chunks point into the vault (valid while `db` lives). Records that do not
// resolve are skipped and named in `problems` when given.
missions::GraphDef load_graph(const assets::ChallengeDb& db, const assets::ChallengeDb::Ref& graph, std::vector<std::string>* problems = nullptr);

} // namespace skate3::challenge
