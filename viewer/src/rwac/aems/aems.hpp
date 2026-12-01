// Snd9's AEMS runtime: compiled sound "modules" in `.abk` (`ABKC`) banks, instantiated when the
// Csis class they subscribe to is created and interpreted by the "Aems Modules" timer
// (`TIMERSTAGE_BEFORECOMMANDS`, every sixth mix frame). PLAYER nodes start Skate's sample
// players (`SkateSamplePlayerFactory`), which mix to the mastering sub mix.
//
// Instances keep the native byte layout (big-endian, header included) so the bytecode's routes
// and state offsets apply unchanged. Pointer fields hold this port's identifiers instead:
// static-data pointers stay bank offsets (the static fixups are not applied), a
// `PLAYERSTATE.pModuleBank` is the bank index plus one, `pSamplePlayer` and `Class*` are arena
// indices plus one, and a `DESTROYSTATE` names its instance by index plus one.
// C++ port of skate2-audio `aems/mod.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
//
// Layout of the C++ port: the Rust module's `impl Aems` blocks are split over three headers as in
// Rust (`aems.hpp` = mod.rs, `interpret.hpp` = interpret.rs, `player.hpp` = player.rs). The class
// declares every method here; interpret.hpp and player.hpp define theirs, and this header includes
// both at its end, so including any one of the three gives the whole runtime.
#pragma once

#include <functional>

#include "../core.hpp"
#include "../csis.hpp"
#include "../rwac_math.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac::aems {

using csis::Csis;
using csis::DescKind;
using csis::Handle;
using csis::InterfaceId;
using Client = csis::Client;
namespace client = csis::client;

// Rust `Arc<[u8]>` (the bank file, shared with the `DataRef`s of its samples).
using SharedBytes = std::shared_ptr<const std::vector<std::uint8_t>>;

// `Sk8::Audio::SkateSamplePlayer` (player.hpp).
struct SamplePlayer;

// The id of the "Aems Modules" timer among the core's `TIMERSTAGE_BEFORECOMMANDS` timers.
inline constexpr std::uint32_t TIMER_ID = 0x4145'4D53;

// The instance header (`MODULEINSTANCE`): the interpreted data starts after it.
inline constexpr std::size_t INSTANCE_HEADER = 0x18;

inline std::int32_t rd32(std::span<const std::uint8_t> data, std::size_t at) {
    if (at > data.size() || data.size() - at < 4) return 0;
    return static_cast<std::int32_t>((std::uint32_t{data[at]} << 24) | (std::uint32_t{data[at + 1]} << 16) |
                                     (std::uint32_t{data[at + 2]} << 8) | std::uint32_t{data[at + 3]});
}

inline void wr32(std::span<std::uint8_t> data, std::size_t at, std::int32_t value) {
    if (at > data.size() || data.size() - at < 4) return;
    const auto bits = static_cast<std::uint32_t>(value);
    data[at] = static_cast<std::uint8_t>(bits >> 24);
    data[at + 1] = static_cast<std::uint8_t>(bits >> 16);
    data[at + 2] = static_cast<std::uint8_t>(bits >> 8);
    data[at + 3] = static_cast<std::uint8_t>(bits);
}

inline std::uint16_t rd16(std::span<const std::uint8_t> data, std::size_t at) {
    if (at > data.size() || data.size() - at < 2) return 0;
    return static_cast<std::uint16_t>((data[at] << 8) | data[at + 1]);
}

inline void wr16(std::span<std::uint8_t> data, std::size_t at, std::uint16_t value) {
    if (at > data.size() || data.size() - at < 2) return;
    data[at] = static_cast<std::uint8_t>(value >> 8);
    data[at + 1] = static_cast<std::uint8_t>(value);
}

inline std::uint8_t rd8(std::span<const std::uint8_t> data, std::size_t at) {
    return at < data.size() ? data[at] : std::uint8_t{0};
}

inline void wr8(std::span<std::uint8_t> data, std::size_t at, std::uint8_t value) {
    if (at < data.size()) data[at] = value;
}

inline float rdf(std::span<const std::uint8_t> data, std::size_t at) {
    return std::bit_cast<float>(static_cast<std::uint32_t>(rd32(data, at)));
}

inline void wrf(std::span<std::uint8_t> data, std::size_t at, float value) {
    wr32(data, at, static_cast<std::int32_t>(std::bit_cast<std::uint32_t>(value)));
}

namespace detail {
// Rust's `i32::wrapping_*` (done in unsigned and cast back).
inline std::int32_t wrapping_add(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b));
}
inline std::int32_t wrapping_sub(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) - static_cast<std::uint32_t>(b));
}
inline std::int32_t wrapping_mul(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b));
}
// `i32::wrapping_div`: truncating, i32::MIN / -1 = i32::MIN (b != 0).
inline std::int32_t wrapping_div(std::int32_t a, std::int32_t b) {
    if (a == INT32_MIN && b == -1) return INT32_MIN;
    return a / b;
}

// The bytes of a shared file (empty for none).
inline std::span<const std::uint8_t> bytes_of(const SharedBytes& bytes) {
    return bytes ? std::span<const std::uint8_t>(*bytes) : std::span<const std::uint8_t>{};
}

// `std::env::var_os(name).is_some()`.
inline bool env_set(const char* name) {
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t size = 0;
    const bool set = _dupenv_s(&value, &size, name) == 0 && value;
    std::free(value);
    return set;
#else
    return std::getenv(name) != nullptr;
#endif
}

// `crate::splicer::trace_elapsed`: seconds since the first call while `SKATE2_TRACE_AUDIO` is set (a
// diagnostic log of what plays, on stderr). (A copy of the splicer's helper, with its own start.)
inline std::optional<double> trace_elapsed() {
    static const std::optional<std::chrono::steady_clock::time_point> START =
        []() -> std::optional<std::chrono::steady_clock::time_point> {
        if (!env_set("SKATE2_TRACE_AUDIO")) return std::nullopt;
        return std::chrono::steady_clock::now();
    }();
    if (!START) return std::nullopt;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - *START).count();
}

// Rust's `{:?}` of a `Vec<i32>`.
inline std::string debug_list(std::span<const std::int32_t> values) {
    std::string text = "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i) text += ", ";
        text += std::to_string(values[i]);
    }
    return text + "]";
}

// Rust's `{:?}` of a `str` (quoted, `"` and `\` escaped).
inline std::string debug_string(std::string_view value) {
    std::string text = "\"";
    for (const char c : value) {
        if (c == '"' || c == '\\') text += '\\';
        text += c;
    }
    return text + "\"";
}
} // namespace detail

// `iSNDrandom` 0x82c228c8: the six-word add-with-carry generator over `SNDIrandseed`, which
// starts at zero. Unlike `rw::math::Random`, a word's carry is "the sum is below the old word",
// which misses the carry when the added value wraps exactly.
class SndRandom {
    std::array<std::uint32_t, 6> seed{};

public:
    std::uint32_t next_u32() {
        auto& s = seed;
        const std::uint32_t old5 = s[5];
        const std::uint32_t s4 = s[4] + old5;
        const std::uint32_t carry4 = (s4 < old5 || s4 < s[4]) ? 1u : 0u;
        const std::uint32_t s3 = s[3] + s4 + carry4;
        const std::uint32_t carry3 = s3 < s[3] ? 1u : 0u;
        const std::uint32_t s2 = s[2] + s3 + carry3;
        const std::uint32_t carry2 = s2 < s[2] ? 1u : 0u;
        const std::uint32_t s1 = s[1] + s2 + carry2;
        const std::uint32_t carry1 = s1 < s[1] ? 1u : 0u;
        const std::uint32_t s0 = s[0] + s1 + carry1;
        s = {s0, s1, s2, s3, s4, old5 + 1u};
        if (s[5] != 0) return s0;
        for (std::size_t index = 4; index >= 1; --index) {
            s[index] = s[index] + 1u;
            if (s[index] != 0) return s0;
        }
        s[0] = s0 + 1u;
        return s[0];
    }
};

// `sndsintbl` 0x83016248: a quarter sine, 0..65535 over 257 entries.
inline constexpr std::array<std::uint16_t, 257> SIN_TABLE = {
    0, 402, 804, 1206, 1608, 2010, 2412, 2814, 3215, 3617, 4018, 4420, 4821, 5222, 5622, 6023,
    6423, 6823, 7223, 7623, 8022, 8421, 8819, 9218, 9616, 10013, 10410, 10807, 11204, 11600, 11995, 12390,
    12785, 13179, 13573, 13966, 14359, 14751, 15142, 15533, 15923, 16313, 16702, 17091, 17479, 17866, 18253, 18638,
    19024, 19408, 19792, 20175, 20557, 20938, 21319, 21699, 22078, 22456, 22833, 23210, 23586, 23960, 24334, 24707,
    25079, 25450, 25820, 26189, 26557, 26925, 27291, 27656, 28020, 28383, 28745, 29105, 29465, 29824, 30181, 30538,
    30893, 31247, 31600, 31952, 32302, 32651, 32999, 33346, 33692, 34036, 34379, 34721, 35061, 35400, 35738, 36074,
    36409, 36743, 37075, 37406, 37736, 38064, 38390, 38716, 39039, 39362, 39682, 40002, 40319, 40636, 40950, 41263,
    41575, 41885, 42194, 42501, 42806, 43110, 43412, 43712, 44011, 44308, 44603, 44897, 45189, 45480, 45768, 46055,
    46340, 46624, 46906, 47186, 47464, 47740, 48015, 48288, 48558, 48828, 49095, 49360, 49624, 49886, 50146, 50403,
    50660, 50914, 51166, 51416, 51665, 51911, 52155, 52398, 52639, 52877, 53114, 53348, 53581, 53811, 54040, 54266,
    54491, 54713, 54933, 55152, 55368, 55582, 55794, 56004, 56212, 56417, 56621, 56822, 57022, 57219, 57414, 57606,
    57797, 57986, 58172, 58356, 58538, 58718, 58895, 59070, 59243, 59414, 59583, 59749, 59913, 60075, 60235, 60392,
    60547, 60700, 60850, 60998, 61144, 61288, 61429, 61568, 61705, 61839, 61971, 62100, 62228, 62353, 62475, 62596,
    62714, 62829, 62942, 63053, 63162, 63268, 63371, 63473, 63571, 63668, 63762, 63854, 63943, 64030, 64115, 64197,
    64276, 64353, 64428, 64501, 64571, 64638, 64703, 64766, 64826, 64884, 64939, 64992, 65043, 65091, 65136, 65179,
    65220, 65258, 65294, 65327, 65358, 65386, 65412, 65436, 65457, 65475, 65491, 65505, 65516, 65524, 65531, 65534,
    65535,
};

// `iSNDsin` 0x82c22aa0: a 1024-step period from the quarter table.
[[nodiscard]] inline std::int32_t snd_sin(std::int32_t angle) {
    const std::int32_t quadrant = (angle >> 8) & 3;
    const auto index = static_cast<std::size_t>(angle & 0xFF);
    switch (quadrant) {
    case 0: return std::int32_t{SIN_TABLE[index]};
    case 1: return std::int32_t{SIN_TABLE[256 - index]};
    case 2: return -std::int32_t{SIN_TABLE[index]};
    default: return -std::int32_t{SIN_TABLE[256 - index]};
    }
}

// `AemsDef::Module`, parsed; its state lives here rather than in the bank bytes.
struct Module {
    // Offset of the record in the bank (the class handle is at +4).
    std::size_t offset{};
    std::int32_t id{};
    std::int16_t cur_instances{};
    std::int16_t max_instances{};
    std::uint16_t num_globals{};
    std::uint16_t num_functions{};
    std::uint8_t num_players{};
    bool class_destructor_present{};
    bool class_data_present{};
    std::uint8_t num_class_controllers{};
    // Bank offsets of the code and of the instance template (header included).
    std::size_t pcode{};
    std::size_t pdata{};
    std::size_t data_size{};
    std::size_t destroy_offset{};
    // Instance offsets of the PLAYER and ControlClass states.
    std::vector<std::size_t> player_offsets;
    std::vector<std::size_t> class_controller_offsets;
    // `moduleInstance`, head first.
    std::vector<std::size_t> instances;
};

// `AemsDef::ModuleBank`: the resident part (with the bound handles written in) and the file.
struct Bank {
    std::string name;
    std::int32_t handle{};
    std::vector<std::uint8_t> resident;
    SharedBytes file;
    // `pSnd10SampleBankHeader`: offset of the `S10A` header in `file`.
    std::optional<std::size_t> sample_bank;
    std::optional<std::string> stream_path;
    std::int32_t stream_offset{};
    std::vector<Module> modules;
};

struct Instance {
    std::size_t bank{};
    std::size_t module{};
    std::vector<std::uint8_t> data;
};

// `Snd9::CalculateAemsTimerFrequency` state.
struct TimerState {
    float min_update_rate{};
    float previous_time_to_next_call{};
    std::uint32_t skip{};
    std::uint32_t multiplier{};
    // `gAemsTimerPeriod` (milliseconds).
    float period{};
};

// A game-side Csis class object (`Csis::<Class>` = `{Class* mpClass; <Class>Struct mData}`).
// (`class` is a C++ keyword: the field is `class_`.)
struct ClassObject {
    std::uint32_t class_{};
    std::vector<std::int32_t> data;
    friend bool operator==(const ClassObject&, const ClassObject&) = default;
};

// The Csis registry and the AEMS banks, instances and sample players.
class Aems {
public:
    Csis csis;
    std::vector<std::optional<Bank>> banks;

private:
    std::int32_t bank_counter{0};

public:
    std::vector<std::optional<Instance>> instances;

private:
    // `sndaems.timerclient`, head first.
    std::vector<std::size_t> timer_list;
    SndRandom random;
    TimerState timer{};
    bool timer_registered{false};

public:
    std::vector<std::optional<SamplePlayer>> players;
    // `Snd9::Aems::GetDrySubMix`: the mastering sub mix.
    std::optional<PluginRef> dry_sub_mix;
    // `GlobalEffects::mpEnvSendSubPlugInPtrs[0]`, the reverb sub mix every sample player's wet
    // send feeds (none without `GlobalEffects`).
    std::optional<PluginRef> env_send_sub_mix;
    // TU3 (host hooks set by the audio engine): `sub_82491108` (GlobalEffects' effect sub mix `index`, switched on
    // for the local player when `local`) and the flange sub mixes (GlobalEffects mpFlangeSubPluginPtrs[patch ==
    // 0x4000]) the sample player routes to (`SkateSamplePlayerFactory::CreateInstance` 0x824A3140).
    std::function<std::optional<PluginRef>(std::int32_t index, bool local)> route_effect;
    std::function<std::optional<PluginRef>(std::int32_t patch)> flange_sub_mix;

private:
    // The game's `Csis::g<Class>Handle` globals, by class name.
    std::unordered_map<std::string, Handle> class_handles;
    // Timer passes, for the `SKATE2_TRACE_AUDIO` summary.
    std::uint32_t trace_passes{0};
    // The `RemoveModuleBankHandler` commands `BeginRemoveModuleBank` posted, by bank handle.
    std::vector<std::int32_t> pending_bank_removals;

public:
    // `Snd9::Aems::SetMinimumUpdateRate(30.0)` as `AudioCore::InitializeAudioCore` sets it.
    // (Rust `Aems::new`.)
    explicit Aems(std::optional<PluginRef> dry_sub_mix_);

    // `new Csis::<Class>(...)`: `Class::CreateInstance(&g<Class>Handle, &mData, &mpClass)`, binding
    // the handle (`ClassHandle::Set(&<Class>Id)`) and retrying when it fails.
    ClassObject create_object(std::string_view name, std::vector<std::int32_t> data);
    // PC port: [`Self::create_object`] of the class `name` the interface subscribed as `system`
    // declares, not the first loaded interface's class of that name.
    ClassObject create_object_in(std::string_view system, std::string_view name, std::vector<std::int32_t> data);
    // `Csis::Class::SetMemberData(mpClass, &mData)` when the class exists.
    void set_member_data(const ClassObject& object);
    // `Class::Release(mpClass)` and `Csis::System::Free`.
    void release_object(ClassObject object);
    // `Csis::System::Subscribe` of a loaded `.csi`.
    bool subscribe_interface(std::string_view name, std::span<const std::uint8_t> file);
    // PC port: a second game's `.csi` behind every loaded one ([`Csis::subscribe_last`]).
    bool subscribe_interface_last(std::string_view name, std::span<const std::uint8_t> file);
    // PC port: whether an interface was subscribed under `name`.
    [[nodiscard]] bool has_interface(std::string_view name) const;
    // `SNDAEMS_addmodulebank` 0x82c1b7d0 and `SNDAEMSI_resolvemodulebank` 0x82c1b478: bind the
    // interface handles, subscribe each module's constructor client to its class, point the
    // PLAYER states at the bank and start the timer with the first bank. Returns the handle.
    std::optional<std::int32_t> add_module_bank(AudioCore& core, std::string_view name, SharedBytes file);
    // `Snd9::Aems::BeginRemoveModuleBank` 0x82c18f50: each module's constructor client leaves
    // its class and its instances are destroyed (head first); the bank leaves the list when the
    // posted `RemoveModuleBankHandler` 0x82c18e80 runs on the next audio frame. -10 when no
    // bank has the handle.
    std::int32_t begin_remove_module_bank(AudioCore& core, std::int32_t handle);
    // `Snd9::Aems::IsModuleBankRemoved` 0x82c19090: no bank in the list has the handle.
    [[nodiscard]] bool is_module_bank_removed(std::int32_t handle) const;
    // `Csis::Class::CreateInstanceFast` 0x829b2ad0: a new `ClassData` (refcount 1), every
    // constructor client in order, then the member data to the update clients.
    std::pair<std::int32_t, std::uint32_t> class_create(Handle& handle, std::span<const std::int32_t> member_data);
    // The game's `if (CreateInstance(&handle, ...) < 0) { handle.Set(&Id); CreateInstance(...); }`.
    std::uint32_t class_create_named(Handle& handle, std::string_view name, std::span<const std::int32_t> member_data);
    // `Csis::ClassData::SendParameters` 0x829b1f78 (`SetMemberData`).
    void send_parameters(std::uint32_t class_id, std::span<const std::int32_t> member_data);
    // `Csis::Class::ReleaseFast` 0x829b2358: the destructor clients, then the creator's
    // reference.
    void class_release(std::uint32_t class_id);
    // `Csis::Function::CallFast` 0x829b2910.
    std::int32_t function_call(Handle& handle, std::span<const std::int32_t> parameters);
    // `Csis::GlobalVariable::SetFast` 0x829b2c88: clients hear only a change.
    std::int32_t global_set(Handle& handle, std::int32_t value);
    // `SNDAEMSI_timerupdate` 0x82c1b3f0: every `n`-th call (`CalculateAemsTimerFrequency`
    // 0x82c19118), every instance in timer-list order.
    void timer_update(AudioCore& core, float time_to_next_call);
    // Instances alive (for diagnostics).
    [[nodiscard]] std::size_t instance_count() const;

private:
    // mod.rs
    void remove_pending_banks(AudioCore& core);
    void call_function_client(const Client& c, std::span<const std::int32_t> parameters);
    const Module* module(std::size_t bank, std::size_t module_index) const;
    void create_module_instance(std::uint32_t class_id, std::size_t bank_index, std::size_t module_index);
    Handle instance_handle(std::size_t instance, std::size_t at) const;
    void set_instance_handle(std::size_t instance, std::size_t at, Handle handle);
    void destroy_instance(AudioCore& core, std::size_t slot);
    void calculate_timer_frequency(float tick);

    // interpret.rs
    std::span<const std::uint8_t> data(std::size_t slot) const;
    std::span<std::uint8_t> data_mut(std::size_t slot);
    std::span<const std::uint8_t> bank_bytes(std::size_t slot) const;
    void interpret(AudioCore& core, std::size_t slot);
    std::pair<std::int32_t, bool> execute(AudioCore& core, std::size_t slot, std::uint8_t op, std::size_t at);
    std::int32_t call_function_node(std::size_t slot, std::size_t at);
    std::int32_t control_class_node(std::size_t slot, std::size_t at);
    std::int32_t set_global_node(std::size_t slot, std::size_t at);
    std::int32_t random_shuffle(std::size_t slot, std::size_t at);
    std::int32_t random_weighted(std::size_t slot, std::size_t at);
    std::int32_t table(std::size_t slot, std::size_t at);

    // player.rs
    const SamplePlayer* player(std::uint32_t id) const;
    SamplePlayer* player_mut(std::uint32_t id);
    void release_player(AudioCore& core, std::uint32_t id);
    void pause_player(AudioCore& core, std::uint32_t id);
    void unpause_player(AudioCore& core, std::uint32_t id);
    void player_set_input(AudioCore& core, std::uint32_t id, std::uint8_t input, std::int32_t value);
    std::array<std::int32_t, 11> player_outputs(const AudioCore& core, std::uint32_t id) const;
    std::optional<std::uint32_t> create_sample_player(AudioCore& core, DataRef sample, std::int32_t priority,
                                                      std::array<std::int32_t, 6> azimuths,
                                                      std::span<const std::pair<std::uint8_t, std::int32_t>> inputs);
    std::uint32_t player_play(AudioCore& core, std::size_t slot, std::size_t at, std::size_t entry);
    std::span<const std::uint8_t> data_of(std::size_t slot) const;
    void reset_player_outputs(AudioCore& core, std::size_t slot, std::size_t at);
    std::int32_t player_update(AudioCore& core, std::size_t slot, std::size_t at);
    std::int32_t player_node(AudioCore& core, std::size_t slot, std::size_t at);
    std::span<const std::uint8_t> bank_bytes_of(std::size_t slot) const;
};

} // namespace skate3::viewer::audio::rwac::aems

#include "interpret.hpp"
#include "player.hpp"

namespace skate3::viewer::audio::rwac::aems {

inline Aems::Aems(std::optional<PluginRef> dry_sub_mix_)
    : csis(),
      banks(),
      bank_counter(0),
      instances(),
      timer_list(),
      random(),
      timer{30.0f, 0.0f, 0, 0, 0.0f},
      timer_registered(false),
      players(),
      dry_sub_mix(dry_sub_mix_),
      env_send_sub_mix(std::nullopt),
      class_handles(),
      trace_passes(0),
      pending_bank_removals() {}

inline ClassObject Aems::create_object(std::string_view name, std::vector<std::int32_t> data) {
    const auto found = class_handles.find(std::string(name));
    Handle handle = found != class_handles.end() ? found->second : Handle{};
    const auto class_id = class_create_named(handle, name, data);
    class_handles.insert_or_assign(std::string(name), handle);
    if (const auto elapsed = detail::trace_elapsed()) {
        std::fprintf(stderr, "%9.3f aems create %.*s class %u instances %zu data %s\n", *elapsed, static_cast<int>(name.size()),
                     name.data(), class_id, instance_count(), detail::debug_list(data).c_str());
    }
    return ClassObject{class_id, std::move(data)};
}

inline ClassObject Aems::create_object_in(std::string_view system, std::string_view name, std::vector<std::int32_t> data) {
    const auto key = std::string(system) + "|" + std::string(name);
    const auto found = class_handles.find(key);
    Handle handle = found != class_handles.end() ? found->second : Handle{};
    auto [result, class_id] = class_create(handle, data);
    if (result < 0) {
        if (const auto crcs = csis.find_in(system, DescKind::Class, name)) {
            csis.set_handle(handle, DescKind::Class, InterfaceId{name, crcs->first, crcs->second});
        }
        class_id = class_create(handle, data).second;
    }
    class_handles.insert_or_assign(key, handle);
    if (const auto elapsed = detail::trace_elapsed()) {
        std::fprintf(stderr, "%9.3f aems create %.*s %.*s class %u instances %zu data %s\n", *elapsed, static_cast<int>(system.size()),
                     system.data(), static_cast<int>(name.size()), name.data(), class_id, instance_count(),
                     detail::debug_list(data).c_str());
    }
    return ClassObject{class_id, std::move(data)};
}

inline void Aems::set_member_data(const ClassObject& object) {
    if (object.class_ != 0) send_parameters(object.class_, object.data);
}

inline void Aems::release_object(ClassObject object) {
    if (object.class_ != 0) class_release(object.class_);
}

inline bool Aems::subscribe_interface(std::string_view name, std::span<const std::uint8_t> file) {
    return csis.subscribe(name, file).has_value();
}

inline bool Aems::subscribe_interface_last(std::string_view name, std::span<const std::uint8_t> file) {
    return csis.subscribe_last(name, file).has_value();
}

inline bool Aems::has_interface(std::string_view name) const { return csis.has_system(name); }

inline std::optional<std::int32_t> Aems::add_module_bank(AudioCore& core, std::string_view name, SharedBytes file_bytes) {
    const auto file = detail::bytes_of(file_bytes);
    if (file.size() < 4) return std::nullopt;
    if (std::memcmp(file.data(), "ABKC", 4) != 0) return std::nullopt;
    bank_counter = detail::wrapping_add(bank_counter, 1);
    if (bank_counter < 0) bank_counter = 1;
    const auto handle = bank_counter;
    const auto resident_size = static_cast<std::size_t>(rd32(file, 0x18));
    const auto module_offset = static_cast<std::size_t>(rd32(file, 0x1C));
    const auto sfx_offset = rd32(file, 0x20);
    const auto interface_offset = static_cast<std::size_t>(rd32(file, 0x38));
    const auto num_modules = rd16(file, 0x0A);
    if (resident_size > file.size()) return std::nullopt;
    std::vector<std::uint8_t> resident(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(resident_size));
    const auto bank_index = banks.size();
    // Interface references: {handleOffset, IDOffset, type}, ID = {systemCrc, interfaceCrc, name}.
    const auto num_refs = static_cast<std::size_t>(std::max(rd32(file, interface_offset), 0));
    for (std::size_t index = 0; index < num_refs; ++index) {
        const auto at = interface_offset + 4 + 12 * index;
        const auto handle_at = static_cast<std::size_t>(rd32(file, at));
        const auto id_at = static_cast<std::size_t>(rd32(file, at + 4));
        DescKind kind;
        switch (rd8(file, at + 8)) {
        case 0: kind = DescKind::Global; break;
        case 1: kind = DescKind::Class; break;
        default: kind = DescKind::Function; break;
        }
        if (id_at + 4 > file.size()) return std::nullopt;
        const auto tail = file.subspan(id_at + 4);
        const auto name_end = std::find(tail.begin(), tail.end(), std::uint8_t{0});
        if (name_end == tail.end()) return std::nullopt;
        // (Rust: `String::from_utf8_lossy`; the names are ASCII.)
        const std::string interface_name(tail.begin(), name_end);
        const InterfaceId id{interface_name, static_cast<std::int16_t>(rd16(file, id_at)), static_cast<std::int16_t>(rd16(file, id_at + 2))};
        Handle bound{static_cast<std::uint32_t>(rd32(resident, handle_at)), rd32(resident, handle_at + 4)};
        csis.set_handle(bound, kind, id);
        wr32(resident, handle_at, static_cast<std::int32_t>(bound.private_));
        wr32(resident, handle_at + 4, bound.key);
    }
    std::vector<Module> modules;
    modules.reserve(std::size_t{num_modules});
    std::size_t at = module_offset;
    for (std::size_t index = 0; index < std::size_t{num_modules}; ++index) {
        const auto num_players = rd8(file, at + 0x24);
        const auto num_class_controllers = rd8(file, at + 0x27);
        const auto pdata = static_cast<std::size_t>(rd32(file, at + 0x2C));
        std::vector<std::size_t> player_offsets;
        for (std::size_t i = 0; i < std::size_t{num_players}; ++i)
            player_offsets.push_back(static_cast<std::size_t>(rd32(file, at + 0x3C + 4 * i)));
        std::vector<std::size_t> class_controller_offsets;
        for (std::size_t i = 0; i < std::size_t{num_class_controllers}; ++i)
            class_controller_offsets.push_back(static_cast<std::size_t>(rd32(file, at + 0x3C + 4 * (std::size_t{num_players} + i))));
        for (const auto player_offset : player_offsets) wr32(resident, pdata + player_offset, static_cast<std::int32_t>(bank_index) + 1);
        Handle class_handle{static_cast<std::uint32_t>(rd32(resident, at + 4)), rd32(resident, at + 8)};
        csis.subscribe_client(class_handle, client::ModuleConstructor{bank_index, index});
        wr32(resident, at + 4, static_cast<std::int32_t>(class_handle.private_));
        wr32(resident, at + 8, class_handle.key);
        Module parsed;
        parsed.offset = at;
        parsed.id = rd32(file, at);
        parsed.cur_instances = static_cast<std::int16_t>(rd16(file, at + 0x1C));
        parsed.max_instances = static_cast<std::int16_t>(rd16(file, at + 0x1E));
        parsed.num_globals = rd16(file, at + 0x20);
        parsed.num_functions = rd16(file, at + 0x22);
        parsed.num_players = num_players;
        parsed.class_destructor_present = rd8(file, at + 0x25) != 0;
        parsed.class_data_present = rd8(file, at + 0x26) != 0;
        parsed.num_class_controllers = num_class_controllers;
        parsed.pcode = static_cast<std::size_t>(rd32(file, at + 0x28));
        parsed.pdata = pdata;
        parsed.data_size = static_cast<std::size_t>(rd32(file, at + 0x30));
        parsed.destroy_offset = static_cast<std::size_t>(rd32(file, at + 0x34));
        parsed.player_offsets = std::move(player_offsets);
        parsed.class_controller_offsets = std::move(class_controller_offsets);
        modules.push_back(std::move(parsed));
        at += 0x3C + 4 * (std::size_t{num_players} + std::size_t{num_class_controllers});
    }
    const bool first = std::none_of(banks.begin(), banks.end(), [](const std::optional<Bank>& bank) { return bank.has_value(); });
    Bank bank;
    bank.name = std::string(name);
    bank.handle = handle;
    bank.resident = std::move(resident);
    bank.file = std::move(file_bytes);
    if (sfx_offset != 0) bank.sample_bank = static_cast<std::size_t>(sfx_offset);
    bank.stream_path = std::nullopt;
    bank.stream_offset = 0;
    bank.modules = std::move(modules);
    banks.push_back(std::move(bank));
    if (first && !timer_registered) {
        core.add_before_commands_timer(TIMER_ID);
        timer_registered = true;
    }
    return handle;
}

inline std::int32_t Aems::begin_remove_module_bank(AudioCore& core, std::int32_t handle) {
    const auto found = std::find_if(banks.begin(), banks.end(), [&](const std::optional<Bank>& bank) { return bank && bank->handle == handle; });
    if (found == banks.end()) return -10;
    const auto bank_index = static_cast<std::size_t>(found - banks.begin());
    const auto modules = banks[bank_index] ? banks[bank_index]->modules.size() : 0;
    for (std::size_t module_index = 0; module_index < modules; ++module_index) {
        const auto* parsed = module(bank_index, module_index);
        if (!parsed) continue;
        const auto offset = parsed->offset;
        const auto module_instances = parsed->instances;
        if (!banks[bank_index]) continue;
        Handle class_handle{static_cast<std::uint32_t>(rd32(banks[bank_index]->resident, offset + 4)),
                            rd32(banks[bank_index]->resident, offset + 8)};
        csis.unsubscribe_client(class_handle, client::ModuleConstructor{bank_index, module_index});
        if (banks[bank_index]) {
            wr32(banks[bank_index]->resident, offset + 4, static_cast<std::int32_t>(class_handle.private_));
            wr32(banks[bank_index]->resident, offset + 8, class_handle.key);
        }
        for (const auto slot : module_instances) destroy_instance(core, slot);
    }
    pending_bank_removals.push_back(handle);
    return csis::OK;
}

inline bool Aems::is_module_bank_removed(std::int32_t handle) const {
    return std::none_of(banks.begin(), banks.end(), [&](const std::optional<Bank>& bank) { return bank && bank->handle == handle; });
}

// `Snd9::RemoveModuleBankHandler` 0x82c18e80 for each posted removal: the bank leaves the
// list, and the timer stops when no bank is left.
inline void Aems::remove_pending_banks(AudioCore& core) {
    const auto removals = std::exchange(pending_bank_removals, {});
    for (const auto handle : removals) {
        const auto found = std::find_if(banks.begin(), banks.end(), [&](const std::optional<Bank>& bank) { return bank && bank->handle == handle; });
        if (found != banks.end()) *found = std::nullopt;
    }
    if (timer_registered && std::none_of(banks.begin(), banks.end(), [](const std::optional<Bank>& bank) { return bank.has_value(); })) {
        core.remove_before_commands_timer(TIMER_ID);
        timer_registered = false;
    }
}

inline std::pair<std::int32_t, std::uint32_t> Aems::class_create(Handle& handle, std::span<const std::int32_t> member_data) {
    const auto valid = csis.validate(handle);
    if (!valid) return {valid.error, 0};
    const auto desc = *valid.desc;
    const auto class_id = csis.alloc_class(desc);
    const auto clients = csis.descs[desc].clients;
    for (const auto& c : clients) {
        if (const auto* constructor = std::get_if<client::ModuleConstructor>(&c))
            create_module_instance(class_id, constructor->bank, constructor->module);
    }
    send_parameters(class_id, member_data);
    return {csis::OK, class_id};
}

inline std::uint32_t Aems::class_create_named(Handle& handle, std::string_view name, std::span<const std::int32_t> member_data) {
    const auto [result, class_id] = class_create(handle, member_data);
    if (result >= 0) return class_id;
    if (const auto crcs = csis.find(DescKind::Class, name)) {
        csis.set_handle(handle, DescKind::Class, InterfaceId{name, crcs->first, crcs->second});
    }
    return class_create(handle, member_data).second;
}

inline void Aems::send_parameters(std::uint32_t class_id, std::span<const std::int32_t> member_data) {
    const auto* data = csis.class_(class_id);
    if (!data) return;
    const auto clients = data->update_clients;
    for (const auto& c : clients) call_function_client(c, member_data);
}

inline void Aems::class_release(std::uint32_t class_id) {
    const auto* data = csis.class_(class_id);
    if (!data) return;
    const auto clients = data->destroy_clients;
    for (const auto& c : clients) {
        if (const auto* destructor = std::get_if<client::Destructor>(&c)) {
            if (destructor->instance < instances.size() && instances[destructor->instance])
                wr32(instances[destructor->instance]->data, destructor->state + 0x10, 1);
        }
    }
    csis.drop_class_ref(class_id);
}

inline std::int32_t Aems::function_call(Handle& handle, std::span<const std::int32_t> parameters) {
    const auto valid = csis.validate(handle);
    if (!valid) return valid.error;
    const auto clients = csis.descs[*valid.desc].clients;
    if (clients.empty()) return csis::ERROR_NO_CLIENTS;
    for (const auto& c : clients) call_function_client(c, parameters);
    return csis::OK;
}

inline std::int32_t Aems::global_set(Handle& handle, std::int32_t value) {
    const auto valid = csis.validate(handle);
    if (!valid) return valid.error;
    const auto desc = *valid.desc;
    if (csis.descs[desc].value == value) return csis::OK;
    csis.descs[desc].value = value;
    const auto clients = csis.descs[desc].clients;
    const std::array<std::int32_t, 1> parameters{value};
    for (const auto& c : clients) call_function_client(c, parameters);
    return csis::OK;
}

// The `FunctionClient` callbacks: `SNDAEMSI_SetGlobalVariable` 0x82c18b78,
// `SNDAEMSI_SetClassData` 0x82c18b98 and `CsisFunctionCallback` 0x82c18bd8.
inline void Aems::call_function_client(const Client& c, std::span<const std::int32_t> parameters) {
    const auto parameter = [&](std::size_t i) { return i < parameters.size() ? parameters[i] : 0; };
    const auto instance_of = [&](std::size_t instance) -> Instance* {
        return instance < instances.size() && instances[instance] ? &*instances[instance] : nullptr;
    };
    if (const auto* global = std::get_if<client::Global>(&c)) {
        if (auto* instance = instance_of(global->instance)) wr32(instance->data, global->state + 0x18, parameter(0));
    } else if (const auto* class_data = std::get_if<client::ClassData>(&c)) {
        if (auto* instance = instance_of(class_data->instance)) {
            const auto count = std::size_t{rd8(instance->data, class_data->state + 0x10)};
            for (std::size_t i = 0; i < count; ++i) wr32(instance->data, class_data->state + 0x14 + 4 * i, parameter(i));
        }
    } else if (const auto* function = std::get_if<client::Function>(&c)) {
        if (auto* instance = instance_of(function->instance)) {
            const auto count = std::size_t{rd8(instance->data, function->state + 0x18)};
            for (std::size_t i = 0; i < count; ++i) wr32(instance->data, function->state + 0x1C + 4 * i, parameter(i));
            wr8(instance->data, function->state + 0x19, 1);
        }
    }
    // client::ModuleConstructor, client::Destructor: nothing.
}

inline const Module* Aems::module(std::size_t bank, std::size_t module_index) const {
    if (bank >= banks.size() || !banks[bank]) return nullptr;
    const auto& modules = banks[bank]->modules;
    return module_index < modules.size() ? &modules[module_index] : nullptr;
}

// `SNDAEMSI_CreateModuleInstance` 0x82c18c20: copy the template, fill the destroy state,
// link the instance (head of the module's list and of the timer list), then subscribe its
// states: the class destructor, the globals (which hear their value at once), the class
// data and the functions.
inline void Aems::create_module_instance(std::uint32_t class_id, std::size_t bank_index, std::size_t module_index) {
    const auto* parsed = module(bank_index, module_index);
    if (!parsed) return;
    if (parsed->cur_instances >= parsed->max_instances) return;
    const auto pdata = parsed->pdata;
    const auto size = parsed->data_size;
    const auto destroy = parsed->destroy_offset;
    const auto destructor = parsed->class_destructor_present;
    const auto num_globals = parsed->num_globals;
    const auto class_data = parsed->class_data_present;
    const auto num_functions = parsed->num_functions;
    if (!banks[bank_index]) return;
    const auto& resident = banks[bank_index]->resident;
    if (pdata > resident.size() || resident.size() - pdata < size) return;
    std::vector<std::uint8_t> instance_data(resident.begin() + static_cast<std::ptrdiff_t>(pdata),
                                            resident.begin() + static_cast<std::ptrdiff_t>(pdata + size));
    std::size_t slot = 0;
    while (slot < instances.size() && instances[slot]) ++slot;
    wr32(instance_data, destroy, static_cast<std::int32_t>(module_index));
    wr32(instance_data, destroy + 4, static_cast<std::int32_t>(slot) + 1);
    wr32(instance_data, destroy + 8, static_cast<std::int32_t>(class_id));
    Instance instance{bank_index, module_index, std::move(instance_data)};
    if (slot == instances.size()) {
        instances.push_back(std::move(instance));
    } else {
        instances[slot] = std::move(instance);
    }
    if (banks[bank_index] && module_index < banks[bank_index]->modules.size()) {
        auto& list = banks[bank_index]->modules[module_index].instances;
        list.insert(list.begin(), slot);
    }
    timer_list.insert(timer_list.begin(), slot);
    std::size_t state = INSTANCE_HEADER;
    if (destructor) {
        csis.subscribe_class(class_id, client::Destructor{slot, state}, true);
        state += 0x14;
    }
    for (std::uint16_t i = 0; i < num_globals; ++i) {
        auto handle = instance_handle(slot, state);
        if (csis.subscribe_client(handle, client::Global{slot, state}) == csis::OK) {
            const auto desc = static_cast<std::size_t>(handle.private_) - 1;
            const std::array<std::int32_t, 1> value{csis.descs[desc].value};
            call_function_client(client::Global{slot, state}, value);
        }
        set_instance_handle(slot, state, handle);
        state += 0x1C;
    }
    if (class_data) {
        csis.subscribe_class(class_id, client::ClassData{slot, state}, false);
        const auto outputs = instances[slot] ? std::size_t{rd8(instances[slot]->data, state + 0x10)} : std::size_t{0};
        state += 4 * (outputs + 5);
    }
    for (std::uint16_t i = 0; i < num_functions; ++i) {
        auto handle = instance_handle(slot, state);
        csis.subscribe_client(handle, client::Function{slot, state});
        set_instance_handle(slot, state, handle);
        const auto parameters = instances[slot] ? std::size_t{rd8(instances[slot]->data, state + 0x18)} : std::size_t{0};
        state += 4 * (parameters + 7);
    }
    if (banks[bank_index] && module_index < banks[bank_index]->modules.size()) {
        auto& cur = banks[bank_index]->modules[module_index].cur_instances;
        cur = static_cast<std::int16_t>(cur + 1);
    }
}

inline Handle Aems::instance_handle(std::size_t instance, std::size_t at) const {
    if (!instances[instance]) return Handle{};
    const auto& data = instances[instance]->data;
    return Handle{static_cast<std::uint32_t>(rd32(data, at)), rd32(data, at + 4)};
}

inline void Aems::set_instance_handle(std::size_t instance, std::size_t at, Handle handle) {
    if (!instances[instance]) return;
    auto& data = instances[instance]->data;
    wr32(data, at, static_cast<std::int32_t>(handle.private_));
    wr32(data, at + 4, handle.key);
}

// `SNDAEMSI_updatedestroy` 0x82c174f8 for a triggered DESTROY: unlink, unsubscribe the states
// in creation order, release every sample player and controlled class, free.
inline void Aems::destroy_instance(AudioCore& core, std::size_t slot) {
    if (!instances[slot]) return;
    const auto bank_index = instances[slot]->bank;
    const auto module_index = instances[slot]->module;
    const auto* found = module(bank_index, module_index);
    if (!found) return;
    const Module parsed = *found;
    const auto class_id = static_cast<std::uint32_t>(rd32(instances[slot]->data, parsed.destroy_offset + 8));
    if (banks[bank_index] && module_index < banks[bank_index]->modules.size())
        std::erase(banks[bank_index]->modules[module_index].instances, slot);
    std::erase(timer_list, slot);
    std::size_t state = INSTANCE_HEADER;
    if (parsed.class_destructor_present) {
        csis.unsubscribe_class(class_id, client::Destructor{slot, state}, true);
        state += 0x14;
    }
    for (std::uint16_t i = 0; i < parsed.num_globals; ++i) {
        auto handle = instance_handle(slot, state);
        csis.unsubscribe_client(handle, client::Global{slot, state});
        set_instance_handle(slot, state, handle);
        state += 0x1C;
    }
    if (parsed.class_data_present) {
        csis.unsubscribe_class(class_id, client::ClassData{slot, state}, false);
        const auto outputs = instances[slot] ? std::size_t{rd8(instances[slot]->data, state + 0x10)} : std::size_t{0};
        state += 4 * (outputs + 5);
    }
    for (std::uint16_t i = 0; i < parsed.num_functions; ++i) {
        auto handle = instance_handle(slot, state);
        csis.unsubscribe_client(handle, client::Function{slot, state});
        set_instance_handle(slot, state, handle);
        const auto parameters = instances[slot] ? std::size_t{rd8(instances[slot]->data, state + 0x18)} : std::size_t{0};
        state += 4 * (parameters + 7);
    }
    for (const auto player_offset : parsed.player_offsets) {
        const auto id = instances[slot] ? rd32(instances[slot]->data, player_offset + 8) : 0;
        if (id != 0) {
            release_player(core, static_cast<std::uint32_t>(id));
            if (instances[slot]) wr32(instances[slot]->data, player_offset + 8, 0);
        }
    }
    for (const auto controller : parsed.class_controller_offsets) {
        const auto controlled = instances[slot] ? rd32(instances[slot]->data, controller + 8) : 0;
        if (controlled != 0) class_release(static_cast<std::uint32_t>(controlled));
    }
    if (banks[bank_index] && module_index < banks[bank_index]->modules.size()) {
        auto& cur = banks[bank_index]->modules[module_index].cur_instances;
        cur = static_cast<std::int16_t>(cur - 1);
    }
    instances[slot] = std::nullopt;
}

inline void Aems::timer_update(AudioCore& core, float time_to_next_call) {
    // The frame's commands run after its timers; a removed bank has no instances left, so
    // unlinking it first changes nothing.
    if (!pending_bank_removals.empty()) remove_pending_banks(core);
    if (time_to_next_call != timer.previous_time_to_next_call) calculate_timer_frequency(time_to_next_call);
    timer.skip = timer.skip - 1u;
    if (timer.skip != 0) return;
    timer.skip = timer.multiplier;
    const auto list = timer_list;
    for (const auto slot : list) {
        if (slot < instances.size() && instances[slot]) interpret(core, slot);
    }
    trace_passes = trace_passes + 1u;
    if (trace_passes % 32 == 0) {
        if (const auto elapsed = detail::trace_elapsed()) {
            std::string modules = "[";
            bool first = true;
            for (const auto& instance : instances) {
                if (!instance) continue;
                const std::string bank = banks[instance->bank] ? banks[instance->bank]->name : std::string("?");
                const auto module_id = banks[instance->bank] ? banks[instance->bank]->modules[instance->module].id : 0;
                if (!first) modules += ", ";
                first = false;
                modules += detail::debug_string(bank + "#" + std::to_string(module_id));
            }
            modules += "]";
            const auto live = static_cast<std::size_t>(std::count_if(players.begin(), players.end(), [](const auto& p) { return p.has_value(); }));
            std::fprintf(stderr, "%9.3f aems players %zu instances %s\n", *elapsed, live, modules.c_str());
        }
    }
}

inline void Aems::calculate_timer_frequency(float tick) {
    const float limit = 1.0f / timer.min_update_rate;
    timer.previous_time_to_next_call = tick;
    float sum = 0.0f;
    std::uint32_t count = 0;
    for (;;) {
        sum += tick;
        count += 1;
        if (!(sum + tick < limit)) break;
    }
    timer.multiplier = count;
    timer.skip = count;
    timer.period = (static_cast<float>(count) * tick) * 1000.0f;
}

inline std::size_t Aems::instance_count() const {
    return static_cast<std::size_t>(std::count_if(instances.begin(), instances.end(), [](const auto& i) { return i.has_value(); }));
}

} // namespace skate3::viewer::audio::rwac::aems
