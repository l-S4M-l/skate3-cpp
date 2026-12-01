// `NFSMixMaster`, `NFSMixMap` and `NFSMixMapState` (0x829cae10-0x829d2a28). The map
// (`MixMapSK8.mxb`) describes, per mixer state (`eMAINMAPSTATES`), curves on game inputs, mix
// controls, 3D controls, event envelopes, sub channels and master channels; each state is
// instantiated once per game state object (`IDynamicMixer::GetStateCount`). Game objects write
// DMixIO input blocks and read the packed words the master channels mix into their output blocks.
//
// Native pointers become `Source` values resolved the way `GetObjectPtr` 0x829cc1f0 resolves
// them. Every array keeps the native allocation order, which is also the processing order, and
// instances index the flat `NFSMixMapState` block the way `m_pFirstInstance[n]` does (an instance
// past a state's copies reads the next state's first instance). The map bytes stay mutable because
// the native code patches records in place: `AddScaleIDs` writes the expanded scale count into each
// record's top byte and `CreateEvtMixCtls` bumps zero-length envelope stages to one frame.
//
// Negated float comparisons (`!(a < b)`) keep the PowerPC branch outcomes for unordered (NaN) operands.
//
// C++ port of skate2-audio `nicotine/map.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "shape.hpp"
#include "tables.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac::nicotine {

inline constexpr std::size_t BLOCK_WORDS = 16;
// `__real_41855557` (16.66667): envelope stage lengths are stored in frames.
inline constexpr float MS_PER_FRAME = std::bit_cast<float>(0x4185'5557u);
// `__real_418553f8` (16.666): stage lengths below one frame transition instantly.
inline constexpr float INSTANT_MS = std::bit_cast<float>(0x4185'53f8u);

// `eEnvelopeStage`.
inline constexpr std::uint32_t STAGE_OFF = 0;
inline constexpr std::uint32_t STAGE_ATTACK = 1;
inline constexpr std::uint32_t STAGE_DECAY = 2;
inline constexpr std::uint32_t STAGE_SUSTAIN = 3;
inline constexpr std::uint32_t STAGE_RELEASE = 4;

// The game side of `Nicotine::IDynamicMixer`.
class MixerHost {
public:
    virtual ~MixerHost() = default;
    // `GetStateCount` (`AudioSystem` 0x824edb90): the state manager's `m_CurNumStates`.
    virtual std::int32_t state_count(std::size_t state) = 0;
    // `ConnectDMixIO` (`AudioSystem` 0x824eda60): hands the block to the game object `id` names;
    // false when no such object exists, and the block's output is then turned off.
    virtual bool connect_dmixio(std::uint32_t id) = 0;
};

// `Nicotine::DMixIO::DMX_PRESET_TYPE`.
enum class PresetType : std::int32_t {
    Volume = 0,
    Pitch = 1,
    Frequency = 2,
    Azimuth = 3,
    Depth = 4,
};

// A `Nicotine::DMixIO`.
struct DMixIoId {
    std::size_t value{};
    friend bool operator==(DMixIoId, DMixIoId) = default;
};

struct DMixIo {
    std::uint32_t id{};
    std::optional<std::size_t> input;
    std::optional<std::size_t> output;
};

// What an `int *` from `GetObjectPtr` points at.
struct Source {
    enum class Kind : std::uint8_t {
        // `DUMMYINPUT`, never written.
        Dummy,
        // A word of the DMixIO input blocks (`m_pDynMixInputBlocks`, contiguous).
        Input,
        CurveQ15,
        MixCtlDb,
        MasterOutput,
        SubOutput,
        ThreeDDb,
        ThreeDQ15,
        // `bHACKINIT`: the `st3DMixCtlProc` itself, for master channel 3D lists.
        ThreeDProc,
        EvtDb,
        EvtQ15,
    };
    Kind kind{Kind::Dummy};
    std::size_t index{};
    friend bool operator==(const Source&, const Source&) = default;
};

// `stCurveDataProc`.
struct Curve {
    std::int32_t input_id{};
    Source input;
    std::int32_t db{};
    std::int32_t q15{};
};

// The two halves of every `st*Proc`.
struct Proc {
    std::size_t shared{};
    std::size_t unique{};
};

// `stMixCtlSharedData`.
struct MixCtlShared {
    std::size_t params{};
    std::int32_t object_id{};
    std::int32_t offset{};
    std::int32_t ratio{};
};

// `stMixCtlUniqueData`.
struct MixCtlUnique {
    std::optional<std::size_t> curve;
    std::optional<std::size_t> scales;
    std::int32_t cmp_db{};
};

// `stEvtMixCtlSharedData`.
struct EvtShared {
    std::size_t params{};
    std::int32_t offset{};
    std::int32_t ratio{};
};

// `stEvtMixCtlUniqueData`. The envelope methods are defined at the end of this file.
struct EvtUnique {
    std::uint32_t stage{};
    float elapsed{};
    std::int32_t q_start{};
    float ms_start{};
    std::int32_t trigger_id{};
    Source trigger;
    std::optional<std::size_t> scales;
    std::int32_t output{};
    std::int32_t qoutput{};
    float attack{};
    float decay{};
    float sustain{};
    float release{};

    // (Parameters that the Rust names `stage`, `q_start` and `trigger` are `next_stage`, `start` and
    // `trigger_value` here, so they do not hide the members.)
    void switch_off();
    float progress(float length) const;
    void rise(std::int32_t shape);
    void fall(std::int32_t shape, bool inverted);
    void rescale(std::uint32_t next_stage, float from, float to);
    void jump(std::uint32_t next_stage, float from, float to);
    void enter(std::uint32_t next_stage, std::int32_t start);
    void update_ar(std::int32_t id, std::int32_t p0, std::int32_t p2, std::int32_t trigger_value);
    void update_asr(std::int32_t id, std::int32_t p0, std::int32_t p2, std::int32_t trigger_value);
    void update_adsr(std::int32_t id, std::int32_t p0, std::int32_t p1, std::int32_t p2, std::int32_t trigger_value);
};

// `st3DMixCtlSharedData`.
struct ThreeDShared {
    std::size_t params{};
    std::size_t state_params{};
    std::int32_t cur_cam{};
    std::int32_t prev_cam{};
    std::int32_t ms_since_cam{};
};

// `st3DMixCtlUniqueData`.
struct ThreeDUnique {
    std::int32_t inputs_id{};
    std::optional<std::size_t> inputs;
    std::int32_t azimuth{};
    std::int32_t db_rolloff{};
    std::int32_t q15_rolloff{};
    std::int32_t doppler_cents{};
    float prev_dist{};
    float prev_delta_dist{};
    std::array<std::array<float, 2>, 4> min_max{};
};

// `stMixChSharedData`.
struct SubShared {
    std::size_t params{};
    std::int32_t num_inputs{};
};

// `stMixChUniqueData`.
struct SubUnique {
    std::optional<std::size_t> inputs;
    std::int32_t output{};
};

// `stMasterMixChSharedData`.
struct MasterShared {
    std::size_t params{};
    std::int32_t num_inputs{};
    std::size_t presets{};
};

// `stMasterMixChUniqueData`.
struct MasterUnique {
    std::int32_t output_id{};
    std::optional<std::size_t> inputs;
    std::int32_t output{};
    std::optional<std::size_t> three_d;
    std::size_t outputs{};
};

// `NFSMixMapState`: one instance of a mixer state.
struct MapState {
    std::size_t state_index{};
    std::int32_t object_index{};
    std::int32_t ref_count{};
    std::size_t first{};
    std::size_t header{};
    std::size_t mix_ctls{};
    std::size_t mix_ctl_count{};
    std::size_t three_d{};
    std::size_t three_d_count{};
    std::size_t events{};
    std::size_t event_count{};
    std::size_t subs{};
    std::size_t sub_count{};
    std::size_t masters{};
    std::size_t master_count{};
    std::size_t out_arrays{};
};

inline std::int32_t clamp_db(std::int32_t value) { return std::clamp(value, -10000, 0); }

// `usize::try_from(i32)`.
inline std::optional<std::size_t> usize_from(std::int32_t value) {
    if (value < 0) return std::nullopt;
    return static_cast<std::size_t>(value);
}

// `NFSMixMap` with the `NFSMixMaster` that owns it.
class MixMap {
    std::vector<std::uint8_t> data_;
    std::int32_t map_type_{};
    std::size_t header_states_{};
    std::array<std::int32_t, 25> state_ref_count_{};
    std::array<std::array<std::int32_t, 2>, 16> curve_totals_{};
    std::size_t scale_id_count_{};
    std::vector<MapState> states_;
    std::vector<std::optional<std::size_t>> state_procs_;
    std::vector<Curve> curves_;
    std::vector<std::int32_t> scale_ids_;
    std::vector<Source> scales_;
    std::vector<MixCtlShared> mix_shared_;
    std::vector<MixCtlUnique> mix_unique_;
    std::vector<Proc> mix_procs_;
    std::vector<EvtShared> evt_shared_;
    std::vector<EvtUnique> evt_unique_;
    std::vector<Proc> evt_procs_;
    std::vector<ThreeDShared> three_d_shared_;
    std::vector<ThreeDUnique> three_d_unique_;
    std::vector<Proc> three_d_procs_;
    std::vector<SubShared> sub_shared_;
    std::vector<SubUnique> sub_unique_;
    std::vector<Proc> sub_procs_;
    std::vector<MasterShared> master_shared_;
    std::vector<MasterUnique> master_unique_;
    std::vector<Proc> master_procs_;
    std::vector<std::int32_t> sub_input_ids_;
    std::vector<Source> sub_inputs_;
    std::vector<std::int32_t> master_input_ids_;
    std::vector<Source> master_inputs_;
    std::vector<std::int32_t> output_words_;
    std::vector<std::int32_t> input_words_;
    std::vector<DMixIo> dmixio_;
    std::int32_t prev_cam_{};
    std::int32_t cur_cam_{};
    float delta_time_{};
    float ms_delta_time_{};
    std::array<float, 2> delta_time_ratio_{1.0f, 1.0f};

public:
    // `IDynamicMixer::InitMap` 0x829c9f48: `CreateMainMainMap`, then `NFSMixMaster::InitMixMap`
    // 0x829caf30 for `num_states` mixer states (`MAP_CREATE_PARAMS::NumMixStates`).
    MixMap(std::vector<std::uint8_t> data, std::size_t num_states, MixerHost& host) : data_(std::move(data)) {
        map_type_ = word(0);
        header_states_ = usize_from(word(4)).value_or(0);
        pre_process(host);
        allocate_mixer_memory();
        std::vector<std::int32_t> copies;
        copies.reserve(num_states);
        for (std::size_t state = 0; state < num_states; ++state) copies.push_back(map_state_copies(state));
        for (std::size_t state = 0; state < copies.size(); ++state) {
            const std::int32_t count = copies[state];
            for (std::int32_t object = 0; object < count; ++object) {
                create_main_map_state(state, count, object);
            }
        }
        for (std::size_t state = 0; state < num_states; ++state) {
            std::int32_t object = 0;
            while (object < (state < state_ref_count_.size() ? state_ref_count_[state] : 0)) {
                if (const auto instance = this->instance(state, object)) {
                    create_sub_mix_channels(*instance);
                    create_master_mix_channels(*instance);
                }
                object += 1;
            }
        }
        setup_state_proc_arrays();
        connect_mix_map(host);
    }

private:
    std::int32_t word(std::size_t at) const {
        if (at > data_.size() || data_.size() - at < 4) return 0;
        return static_cast<std::int32_t>((static_cast<std::uint32_t>(data_[at]) << 24) | (static_cast<std::uint32_t>(data_[at + 1]) << 16) |
                                         (static_cast<std::uint32_t>(data_[at + 2]) << 8) | static_cast<std::uint32_t>(data_[at + 3]));
    }

    void set_word(std::size_t at, std::int32_t value) {
        if (at > data_.size() || data_.size() - at < 4) return;
        const auto bits = static_cast<std::uint32_t>(value);
        data_[at] = static_cast<std::uint8_t>(bits >> 24);
        data_[at + 1] = static_cast<std::uint8_t>(bits >> 16);
        data_[at + 2] = static_cast<std::uint8_t>(bits >> 8);
        data_[at + 3] = static_cast<std::uint8_t>(bits);
    }

    std::optional<std::size_t> state_header(std::size_t state) const {
        const auto table = usize_from(word(8));
        if (!table) return std::nullopt;
        return usize_from(word(*table + 4 * state));
    }

    std::int32_t ref_count(std::int32_t state) const {
        const auto index = usize_from(state);
        return index && *index < state_ref_count_.size() ? state_ref_count_[*index] : 0;
    }

    // `GetMapStateCopies` 0x829cc100.
    std::int32_t map_state_copies(std::size_t state) const { return state >= header_states_ ? 0 : state_ref_count_.at(state); }

    // `m_pStateProcs[state]->m_pFirstInstance[object]`.
    std::optional<std::size_t> instance(std::size_t state, std::int32_t object) const {
        if (state >= state_procs_.size() || !state_procs_[state]) return std::nullopt;
        const std::size_t first = *state_procs_[state];
        const auto offset = usize_from(object);
        if (!offset || first > std::numeric_limits<std::size_t>::max() - *offset) return std::nullopt;
        const std::size_t index = first + *offset;
        if (index < states_.size()) return index;
        return std::nullopt;
    }

    // `PreProcessMixMap` 0x829cf288: the counts that size the curve and scale arrays.
    void pre_process(MixerHost& host) {
        const std::size_t limit = std::min<std::size_t>(header_states_, 25);
        for (std::size_t state = 0; state < limit; ++state) {
            state_ref_count_[state] = state_header(state) ? host.state_count(state) : 0;
        }
        std::int32_t scale_params = 0;
        for (std::size_t state = 0; state < limit; ++state) {
            const auto header = state_header(state);
            if (!header) continue;
            const std::int32_t copies = state_ref_count_[state];
            const std::int32_t mix_offset = word(*header + 4);
            if (mix_offset != -1) {
                const std::size_t base = *header + static_cast<std::size_t>(mix_offset);
                std::size_t record = base + 16;
                std::vector<std::int32_t> seen;
                const std::int32_t records = std::max(word(base), 0);
                for (std::int32_t r = 0; r < records; ++r) {
                    const std::int32_t input = word(record);
                    const std::int32_t scale_count = (word(record + 4) >> 16) & 0xF;
                    if (std::find(seen.begin(), seen.end(), input) == seen.end()) {
                        curve_totals_[static_cast<std::size_t>((input >> 24) & 0xF)][0] += copies;
                    }
                    seen.push_back(input);
                    std::int32_t scales = 0;
                    for (std::size_t k = 0; k < static_cast<std::size_t>(scale_count); ++k) {
                        const std::int32_t scale_state = (word(record + 8 + 4 * k) >> 16) & 0xFF;
                        scales += static_cast<std::size_t>(scale_state) == state ? 1 : ref_count(scale_state);
                    }
                    scale_params += copies * scales;
                    record += 4 * (static_cast<std::size_t>(scale_count) + 2);
                }
            }
            const std::int32_t event_offset = word(*header + 0x18);
            if (event_offset != -1) {
                const std::size_t base = *header + static_cast<std::size_t>(event_offset);
                std::size_t record = base + 16;
                std::int32_t scales = 0;
                const std::int32_t records = std::max(word(base), 0);
                for (std::int32_t r = 0; r < records; ++r) {
                    const std::int32_t count = (word(record + 4) >> 16) & 0xF;
                    for (std::size_t k = 0; k < static_cast<std::size_t>(count); ++k) {
                        const std::int32_t scale_state = (word(record + 24 + 4 * k) >> 16) & 0xFF;
                        scales += static_cast<std::size_t>(scale_state) == state ? 1 : ref_count(scale_state);
                    }
                    record += 4 * (static_cast<std::size_t>(count) + 6);
                }
                scale_params += copies * scales;
            }
        }
        std::int32_t curves = 0;
        for (std::size_t table = 0; table < 10; ++table) curves += curve_totals_[table][0];
        curves_.assign(usize_from(curves).value_or(0), Curve{0, Source{}, 0, 0});
        scale_ids_.assign(usize_from(scale_params).value_or(0), 0);
    }

    // `AllocateMixerMemory` 0x829cf838 (the arrays that need more than growing).
    void allocate_mixer_memory() { state_procs_.assign(header_states_, std::nullopt); }

    // `NFSMixMapState::Initialize` 0x829d1390.
    void initialize_state(std::size_t instance, std::size_t state, std::int32_t object) {
        states_[instance].state_index = state;
        states_[instance].object_index = object;
        if (object == 0) {
            states_[instance].ref_count = 1;
        } else {
            const std::size_t first = states_[instance].first;
            states_[first].ref_count += 1;
            const std::int32_t count = states_[first].ref_count;
            for (std::size_t k = 0; k < static_cast<std::size_t>(object); ++k) {
                if (first + k < states_.size()) {
                    states_[first + k].ref_count = count;
                }
            }
        }
    }

    // `CreateMainMapState` 0x829cc128 with `AddMixState` 0x829d29b8.
    void create_main_map_state(std::size_t state, [[maybe_unused]] std::int32_t copies, std::int32_t object) {
        std::size_t first{};
        if (const auto existing = state_procs_[state]) {
            first = *existing;
        } else {
            first = states_.size();
            states_.push_back(MapState{});
            state_procs_[state] = first;
            initialize_state(first, state, object);
        }
        states_[first].first = first;
        if (object == 0) {
            initialize_state(first, state, 0);
        } else {
            const std::size_t next = states_.size();
            MapState entry{};
            entry.first = first;
            states_.push_back(entry);
            initialize_state(next, state, object);
        }
        const auto header = state_header(state);
        if (!header) return;
        const std::size_t instance = first + static_cast<std::size_t>(object);
        states_[instance].header = *header;
        create_mix_ctls(instance);
        create_3d_mix_ctls(instance);
        create_evt_mix_ctls(instance);
    }

    // `GetCurveDataPtr` 0x829cbce0: one curve per distinct input id, grouped by curve table.
    std::size_t curve_data_ptr(std::int32_t id) {
        const auto table = static_cast<std::size_t>((id >> 24) & 0xF);
        std::int32_t start_total = 0;
        for (std::size_t k = 0; k < table; ++k) start_total += curve_totals_[k][0];
        const auto start = static_cast<std::size_t>(start_total);
        const auto assigned = static_cast<std::size_t>(curve_totals_[table][1]);
        for (std::size_t index = start; index < start + assigned; ++index) {
            if (index < curves_.size() && curves_[index].input_id == id) {
                return index;
            }
        }
        const std::size_t index = start + assigned;
        curve_totals_[table][1] += 1;
        const Curve curve{id, Source{}, 0, 0x7FFF};
        if (index < curves_.size()) {
            curves_[index] = curve;
        } else {
            curves_.resize(index + 1, curve);
        }
        return index;
    }

    void push_scale_id(std::size_t offset, std::int32_t id) {
        const std::size_t index = scale_id_count_ + offset;
        if (index < scale_ids_.size()) {
            scale_ids_[index] = id;
        } else {
            scale_ids_.resize(index + 1, 0);
            scale_ids_[index] = id;
        }
    }

    // Both `AddScaleIDs` overloads (0x829cbda8 mix controls, 0x829cbea0 events): ids in the
    // owner's state take its instance, ids of other states expand to one per copy of that state.
    std::optional<std::size_t> add_scale_ids(std::size_t record, std::size_t first_id, std::int32_t instance, bool event) {
        if (event && scale_id_count_ == scale_ids_.size()) {
            return std::nullopt;
        }
        const std::int32_t swing = word(record + 4);
        if ((swing & 0x1F'0000) == 0) {
            return std::nullopt;
        }
        const std::size_t start = scale_id_count_;
        const std::int32_t owner_state = (word(record) >> 16) & 0xFF;
        std::size_t added = 0;
        const auto listed = static_cast<std::size_t>((swing >> 16) & 0x1F);
        for (std::size_t k = 0; k < listed; ++k) {
            const std::int32_t id = word(first_id + 4 * k);
            const std::int32_t state = (id >> 16) & 0xFF;
            if (state == owner_state) {
                push_scale_id(added, (instance << 11) | id);
                added += 1;
            } else {
                const std::int32_t copies = ref_count(state);
                for (std::int32_t copy = 0; copy < copies; ++copy) {
                    push_scale_id(added, (copy << 11) | id);
                    added += 1;
                }
            }
        }
        const std::int32_t swing_now = word(record + 4);
        set_word(record + 4, (static_cast<std::int32_t>(added) << 24) | (swing_now & 0x00FF'FFFF));
        scale_id_count_ += added;
        return start;
    }

    // `AssignMixCtlDataPtrs` 0x829cbfd8: later instances share the last shared entry with the
    // same `MIXCTLOBJID`.
    Proc assign_mix_ctl_data_ptrs(std::size_t record, std::int32_t object, std::int32_t index) {
        std::size_t shared{};
        if (object == 0) {
            mix_shared_.push_back(MixCtlShared{});
            shared = mix_shared_.size() - 1;
        } else {
            const std::int32_t input = word(record);
            const std::int32_t key = ((input >> 16) & 0xE000) | (map_type_ << 8) | (input & 0x0FFF'0000) | index;
            std::optional<std::size_t> found;
            for (std::size_t k = mix_shared_.size(); k-- > 0;) {
                if (mix_shared_[k].object_id == key) {
                    found = k;
                    break;
                }
            }
            if (found) {
                shared = *found;
            } else {
                mix_shared_.push_back(MixCtlShared{});
                shared = mix_shared_.size() - 1;
            }
        }
        mix_unique_.push_back(MixCtlUnique{});
        return Proc{shared, mix_unique_.size() - 1};
    }

    // `nOffset`/`nRatio` of mix and event controls: a negative swing scales toward silence, a
    // positive one adds a millibel offset.
    static std::pair<std::int32_t, std::int32_t> offset_and_ratio(std::int32_t swing) {
        if ((swing & 0x8000) != 0) {
            return {0, 0x7FFF - db_to_q15(static_cast<std::int32_t>(static_cast<std::uint32_t>(swing) | 0xFFFF'0000u))};
        }
        const std::int32_t offset = swing & 0x7FFF;
        return {offset, 0x7FFF - db_to_q15(-offset)};
    }

    // `CreateMixCtls` 0x829d1548.
    void create_mix_ctls(std::size_t instance) {
        const std::size_t header = states_[instance].header;
        const std::int32_t offset = word(header + 4);
        states_[instance].mix_ctl_count = 0;
        if (offset < 0) {
            return;
        }
        const std::size_t base = header + static_cast<std::size_t>(offset);
        if (word(base) <= 0) {
            return;
        }
        states_[instance].mix_ctls = mix_procs_.size();
        const std::int32_t object = states_[instance].object_index;
        std::size_t record = base + 16;
        std::int32_t index = 0;
        while (index < word(base)) {
            const std::int32_t input = word(record);
            const std::int32_t swing_copy = word(record + 4);
            const std::size_t curve =
                curve_data_ptr(static_cast<std::int32_t>((static_cast<std::uint32_t>(input) & 0xFFFF'07FFu) | (static_cast<std::uint32_t>(object) << 11)));
            const auto scales = add_scale_ids(record, record + 8, object, false);
            const Proc proc = assign_mix_ctl_data_ptrs(record, object, index);
            mix_procs_.push_back(proc);
            const auto [ctl_offset, ratio] = offset_and_ratio(word(record + 4));
            MixCtlShared& shared = mix_shared_[proc.shared];
            shared.object_id = (map_type_ << 8) | ((input >> 16) & 0xE000) | (input & 0x0FFF'0000) | index;
            shared.params = record;
            shared.offset = ctl_offset;
            shared.ratio = ratio;
            mix_unique_[proc.unique] = MixCtlUnique{curve, scales, 0};
            states_[instance].mix_ctl_count += 1;
            index += 1;
            record += 4 * static_cast<std::size_t>((swing_copy >> 16) & 0x1F) + 8;
        }
    }

    // `Create3DMixCtls` 0x829d2388.
    void create_3d_mix_ctls(std::size_t instance) {
        const std::size_t header = states_[instance].header;
        const std::int32_t offset = word(header + 8);
        states_[instance].three_d_count = 0;
        if (offset < 0) {
            return;
        }
        const std::size_t base = header + static_cast<std::size_t>(offset);
        if (word(base) <= 0) {
            return;
        }
        states_[instance].three_d = three_d_procs_.size();
        const std::int32_t object = states_[instance].object_index;
        const std::size_t first = states_[instance].first;
        std::size_t record = base + 16;
        std::int32_t index = 0;
        while (index < word(base)) {
            std::size_t shared{};
            if (object == 0) {
                ThreeDShared entry{};
                entry.params = record;
                three_d_shared_.push_back(entry);
                shared = three_d_shared_.size() - 1;
            } else {
                shared = three_d_procs_[states_[first].three_d + static_cast<std::size_t>(index)].shared;
            }
            three_d_shared_[shared].state_params = record + 4;
            const std::size_t params = three_d_shared_[shared].params;
            const std::size_t state_params = record + 4;
            std::array<std::array<float, 2>, 4> min_max{};
            for (std::size_t quadrant = 0; quadrant < min_max.size(); ++quadrant) {
                const std::int32_t value = word(state_params + 8 + 4 * quadrant);
                min_max[quadrant] = {static_cast<float>(value & 0x7FFF), static_cast<float>((value >> 16) & 0x7FFF)};
            }
            const std::int32_t input_id = word(params);
            ThreeDUnique unique{};
            unique.inputs_id = static_cast<std::int32_t>(((static_cast<std::uint32_t>(object) << 11) & 0x1FFF'F800u) | 0x6000'0000u |
                                                         (static_cast<std::uint32_t>(input_id) & 0x1FFF'FFFFu));
            unique.inputs = std::nullopt;
            unique.azimuth = 0;
            unique.db_rolloff = 0;
            unique.q15_rolloff = 0x7FFF;
            unique.doppler_cents = 0;
            unique.prev_dist = 1.0f;
            unique.prev_delta_dist = 1.0f;
            unique.min_max = min_max;
            three_d_unique_.push_back(unique);
            three_d_procs_.push_back(Proc{shared, three_d_unique_.size() - 1});
            states_[instance].three_d_count += 1;
            index += 1;
            record += 24 * static_cast<std::size_t>((word(record) >> 24) & 0xF) + 4;
        }
    }

    // `CreateEvtMixCtls` 0x829d1e90.
    void create_evt_mix_ctls(std::size_t instance) {
        const std::size_t header = states_[instance].header;
        const std::int32_t offset = word(header + 0x18);
        states_[instance].event_count = 0;
        if (offset < 0) {
            return;
        }
        const std::size_t base = header + static_cast<std::size_t>(offset);
        if (word(base) <= 0) {
            return;
        }
        states_[instance].events = evt_procs_.size();
        const std::int32_t object = states_[instance].object_index;
        const std::size_t first = states_[instance].first;
        std::size_t record = base + 16;
        std::size_t index = 0;
        for (;;) {
            std::size_t shared{};
            if (object == 0) {
                EvtShared entry{};
                entry.params = record;
                evt_shared_.push_back(entry);
                shared = evt_shared_.size() - 1;
            } else {
                shared = evt_procs_[states_[first].events + index].shared;
            }
            const std::size_t params = evt_shared_[shared].params;
            const auto bump = [](MixMap& map, std::size_t at) {
                const std::int32_t value = map.word(at);
                if ((value & 0xFFF) == 0) {
                    map.set_word(at, value | 1);
                }
            };
            switch ((word(params) >> 24) & 0xF) {
            case 0:
            case 2:
                bump(*this, params + 0xC);
                bump(*this, params + 0x14);
                break;
            case 1:
                bump(*this, params + 0xC);
                bump(*this, params + 0x10);
                bump(*this, params + 0x14);
                break;
            default:
                break;
            }
            const auto [evt_offset, ratio] = offset_and_ratio(word(params + 4));
            evt_shared_[shared].offset = evt_offset;
            evt_shared_[shared].ratio = ratio;
            const std::int32_t trigger_id = (object << 11) | word(params + 8);
            const auto scales = add_scale_ids(params, params + 24, object, true);
            EvtUnique unique{};
            unique.stage = STAGE_OFF;
            unique.elapsed = 0.0f;
            unique.q_start = 0;
            unique.ms_start = 0.0f;
            unique.trigger_id = trigger_id;
            unique.trigger = Source{};
            unique.scales = scales;
            unique.output = 0;
            unique.qoutput = 0;
            unique.attack = 0.0f;
            unique.decay = 0.0f;
            unique.sustain = 0.0f;
            unique.release = 0.0f;
            evt_unique_.push_back(unique);
            evt_procs_.push_back(Proc{shared, evt_unique_.size() - 1});
            states_[instance].event_count += 1;
            index += 1;
            record += 4 * static_cast<std::size_t>((word(params + 4) >> 16) & 0xF) + 24;
            if (static_cast<std::int32_t>(index) >= word(base)) {
                break;
            }
        }
    }

    // `CreateSubMixChannels` 0x829d1b90.
    void create_sub_mix_channels(std::size_t instance) {
        const std::size_t header = states_[instance].header;
        const std::int32_t offset = word(header + 0xC);
        states_[instance].sub_count = 0;
        if (offset < 0) {
            return;
        }
        const std::size_t base = header + static_cast<std::size_t>(offset);
        if (word(base) <= 0) {
            return;
        }
        states_[instance].subs = sub_procs_.size();
        const std::int32_t object = states_[instance].object_index;
        const std::size_t first = states_[instance].first;
        std::size_t record = base + 16;
        std::int32_t index = 0;
        while (index < word(base)) {
            const std::int32_t id = word(record);
            std::size_t shared{};
            if (object == 0) {
                sub_shared_.push_back(SubShared{record, (id >> 16) & 0xFF});
                shared = sub_shared_.size() - 1;
            } else {
                shared = sub_procs_[states_[first].subs + static_cast<std::size_t>(index)].shared;
            }
            sub_unique_.push_back(SubUnique{std::nullopt, 0});
            sub_procs_.push_back(Proc{shared, sub_unique_.size() - 1});
            states_[instance].sub_count += 1;
            index += 1;
            record += 4 * static_cast<std::size_t>((id >> 16) & 0xFF) + 8;
        }
    }

    // `CreateMasterMixChannels` 0x829d1cd8: consecutive channels of one SFX object share its
    // 16-word output array.
    void create_master_mix_channels(std::size_t instance) {
        const std::size_t header = states_[instance].header;
        const std::int32_t offset = word(header + 0x10);
        states_[instance].master_count = 0;
        if (offset < 0) {
            return;
        }
        const std::size_t base = header + static_cast<std::size_t>(offset);
        const std::size_t arrays = output_words_.size();
        const std::size_t unique_objects = usize_from(word(base + 4)).value_or(0);
        output_words_.resize(arrays + BLOCK_WORDS * unique_objects, 0);
        states_[instance].out_arrays = arrays;
        if (word(base) <= 0) {
            return;
        }
        states_[instance].masters = master_procs_.size();
        const std::int32_t object = states_[instance].object_index;
        const std::size_t first = states_[instance].first;
        std::size_t record = base + 16;
        std::int32_t previous_object = 0;
        std::size_t array_offset = 0;
        std::int32_t index = 0;
        while (index < word(base)) {
            const std::int32_t id = word(record);
            std::size_t shared{};
            if (object == 0) {
                master_shared_.push_back(MasterShared{record, (id >> 16) & 0xFF, 0});
                shared = master_shared_.size() - 1;
            } else {
                shared = master_procs_[states_[first].masters + static_cast<std::size_t>(index)].shared;
            }
            const std::int32_t sfx_object = word(master_shared_[shared].params + 8);
            std::optional<std::size_t> shared_array;
            if (previous_object == sfx_object && arrays + array_offset >= BLOCK_WORDS) {
                shared_array = arrays + array_offset - BLOCK_WORDS;
            }
            std::size_t outputs{};
            if (shared_array) {
                outputs = *shared_array;
            } else {
                outputs = arrays + array_offset;
                array_offset += BLOCK_WORDS;
            }
            if (outputs + BLOCK_WORDS > output_words_.size()) {
                output_words_.resize(outputs + BLOCK_WORDS, 0);
            }
            master_unique_.push_back(MasterUnique{sfx_object | (object << 11), std::nullopt, -10000, std::nullopt, outputs});
            master_procs_.push_back(Proc{shared, master_unique_.size() - 1});
            previous_object = sfx_object;
            states_[instance].master_count += 1;
            index += 1;
            record += 4 * (static_cast<std::size_t>((id >> 16) & 0xFF) + 3);
        }
    }

    // The expanded input ids of a channel input list: own-state ids take the instance, other
    // states' ids one entry per copy (`InitializeSubChannels`/`InitializeMasterChannels`).
    void expand_inputs(std::span<const std::int32_t> ids, std::size_t state, std::int32_t object, std::int32_t count,
                       std::vector<std::int32_t>& out) const {
        std::int32_t done = 0;
        auto list = ids.begin();
        while (done < count) {
            if (list == ids.end()) break;
            const std::int32_t raw = *list++;
            const auto id = static_cast<std::int32_t>(static_cast<std::uint32_t>(raw) & 0xFFFF'07FFu);
            const std::int32_t id_state = (raw >> 16) & 0xFF;
            if (static_cast<std::size_t>(id_state) == state) {
                out.push_back((object << 11) | id);
                done += 1;
            } else {
                const std::int32_t copies = ref_count(id_state);
                for (std::int32_t copy = 0; copy < std::max(copies, 0); ++copy) {
                    out.push_back((copy << 11) | id);
                }
                done += copies;
            }
        }
    }

    // `InitializeSubChannels` 0x829d2610.
    void initialize_sub_channels(std::size_t instance) {
        const MapState state = states_[instance];
        const std::vector<Proc> procs(sub_procs_.begin() + static_cast<std::ptrdiff_t>(state.subs),
                                      sub_procs_.begin() + static_cast<std::ptrdiff_t>(state.subs + state.sub_count));
        for (const Proc& proc : procs) {
            const std::size_t params = sub_shared_[proc.shared].params;
            const auto listed = static_cast<std::size_t>((word(params) >> 16) & 0xFF);
            std::vector<std::int32_t> ids;
            ids.reserve(listed);
            for (std::size_t k = 0; k < listed; ++k) ids.push_back(word(params + 8 + 4 * k));
            std::int32_t count = 0;
            for (const std::int32_t id : ids) {
                count += static_cast<std::size_t>((id >> 16) & 0xFF) == state.state_index ? 1 : ref_count((id >> 16) & 0xFF);
            }
            const std::size_t start = sub_input_ids_.size();
            std::vector<std::int32_t> expanded;
            expand_inputs(ids, state.state_index, state.object_index, count, expanded);
            expanded.resize(usize_from(count).value_or(0), 0);
            sub_input_ids_.insert(sub_input_ids_.end(), expanded.begin(), expanded.end());
            sub_unique_[proc.unique].inputs = start;
            sub_shared_[proc.shared].num_inputs = count;
        }
    }

    // `InitializeMasterChannels` 0x829d2780: 3D inputs (listed first) go after the others.
    void initialize_master_channels(std::size_t instance) {
        const MapState state = states_[instance];
        std::size_t presets = state.header + static_cast<std::size_t>(word(state.header + 0x14));
        const std::vector<Proc> procs(master_procs_.begin() + static_cast<std::ptrdiff_t>(state.masters),
                                      master_procs_.begin() + static_cast<std::ptrdiff_t>(state.masters + state.master_count));
        for (const Proc& proc : procs) {
            const std::size_t params = master_shared_[proc.shared].params;
            master_shared_[proc.shared].presets = presets;
            const auto preset_count = static_cast<std::size_t>(word(presets) & 0xFF);
            const auto listed = static_cast<std::size_t>((word(params) >> 16) & 0xFF);
            std::vector<std::int32_t> ids;
            ids.reserve(listed);
            for (std::size_t k = 0; k < listed; ++k) ids.push_back(word(params + 12 + 4 * k));
            std::int32_t normal = 0;
            std::size_t three_d = 0;
            for (const std::int32_t id : ids) {
                if ((static_cast<std::uint32_t>(id) & 0xE000'0000u) == 0x8000'0000u) {
                    three_d += 1;
                } else {
                    const std::int32_t id_state = (id >> 16) & 0xFF;
                    normal += static_cast<std::size_t>(id_state) == state.state_index ? 1 : ref_count(id_state);
                }
            }
            const std::size_t start = master_input_ids_.size();
            const std::size_t split = std::min(three_d, ids.size());
            std::vector<std::int32_t> expanded;
            expand_inputs(std::span<const std::int32_t>(ids).subspan(split), state.state_index, state.object_index, normal, expanded);
            expanded.resize(usize_from(normal).value_or(0), 0);
            for (std::size_t k = 0; k < split; ++k) {
                expanded.push_back(static_cast<std::int32_t>((static_cast<std::uint32_t>(ids[k]) & 0xFFFF'07FFu) |
                                                             (static_cast<std::uint32_t>(state.object_index) << 11)));
            }
            master_input_ids_.insert(master_input_ids_.end(), expanded.begin(), expanded.end());
            master_unique_[proc.unique].inputs = start;
            master_unique_[proc.unique].three_d =
                three_d > 0 ? std::optional<std::size_t>(start + static_cast<std::size_t>(normal)) : std::nullopt;
            master_shared_[proc.shared].num_inputs = (static_cast<std::int32_t>(three_d) << 16) | normal;
            presets += 4 * (preset_count + 1);
        }
    }

    // `SetupStateProcArrays` 0x829cc820.
    void setup_state_proc_arrays() {
        for (std::size_t state = 0; state < header_states_; ++state) {
            if (!state_procs_[state]) continue;
            const std::size_t first = *state_procs_[state];
            std::int32_t object = 0;
            while (object < states_[first].ref_count) {
                const std::size_t instance = first + static_cast<std::size_t>(object);
                if (instance < states_.size()) {
                    initialize_sub_channels(instance);
                    initialize_master_channels(instance);
                }
                object += 1;
            }
        }
    }

    std::optional<std::size_t> find_dmixio(std::uint32_t key) const {
        for (std::size_t io = 0; io < dmixio_.size(); ++io) {
            if (dmixio_[io].id == key) return io;
        }
        return std::nullopt;
    }

    std::size_t allocate_input_block() {
        const std::size_t block = input_words_.size() / BLOCK_WORDS;
        input_words_.resize(input_words_.size() + BLOCK_WORDS, 0);
        return block;
    }

    void turn_off_output(std::size_t io) {
        if (const auto output = dmixio_[io].output) {
            output_words_[*output + 15] = 0;
        }
    }

    // `SETSFXID` 0x829cb738: the first output array registered for an object becomes its block.
    bool set_sfx_id(std::int32_t id, std::size_t outputs, MixerHost& host) {
        const std::uint32_t key = static_cast<std::uint32_t>(id) & 0xE0FF'FFF0u;
        if (const auto io = find_dmixio(key)) {
            if (!dmixio_[*io].output) {
                dmixio_[*io].output = outputs;
            }
            return true;
        }
        dmixio_.push_back(DMixIo{key, std::nullopt, outputs});
        if (!host.connect_dmixio(key)) {
            turn_off_output(dmixio_.size() - 1);
        }
        return true;
    }

    // `GetObjectPtr` 0x829cc1f0.
    Source object_ptr(std::int32_t signed_id, bool used_db, bool hack_init, MixerHost& host) {
        const auto id = static_cast<std::uint32_t>(signed_id);
        const auto state = static_cast<std::size_t>((id >> 16) & 0xFF);
        const auto object = static_cast<std::int32_t>((id >> 11) & 0x1F);
        const auto index = static_cast<std::size_t>(id & 0xFF);
        switch (id & 0xE000'0000u) {
        case 0x4000'0000u:
        case 0x6000'0000u: {
            const std::uint32_t key = id & 0xE0FF'FFF0u;
            std::size_t io{};
            if (const auto found = find_dmixio(key)) {
                io = *found;
            } else {
                const std::size_t block = allocate_input_block();
                dmixio_.push_back(DMixIo{key, block, std::nullopt});
                io = dmixio_.size() - 1;
                if (!host.connect_dmixio(key)) {
                    turn_off_output(io);
                }
            }
            std::size_t block{};
            if (const auto existing = dmixio_[io].input) {
                block = *existing;
            } else {
                block = allocate_input_block();
                dmixio_[io].input = block;
            }
            return Source{Source::Kind::Input, block * BLOCK_WORDS + static_cast<std::size_t>(id & 0xF)};
        }
        case 0x2000'0000u: {
            const auto instance = this->instance(state, object);
            if (!instance) return Source{};
            const MapState entry = states_[*instance];
            if ((id & 0x1000'0000u) == 0) {
                return index < entry.master_count ? Source{Source::Kind::MasterOutput, master_procs_[entry.masters + index].unique} : Source{};
            }
            if (index < entry.sub_count) {
                return Source{Source::Kind::SubOutput, sub_procs_[entry.subs + index].unique};
            }
            return Source{};
        }
        case 0x8000'0000u: {
            const auto instance = this->instance(state, object);
            if (!instance) return Source{};
            const MapState entry = states_[*instance];
            if (index >= entry.three_d_count) {
                return Source{};
            }
            const std::size_t proc = entry.three_d + index;
            const std::size_t unique = three_d_procs_[proc].unique;
            if (hack_init) {
                return Source{Source::Kind::ThreeDProc, proc};
            }
            if (used_db) {
                return Source{Source::Kind::ThreeDDb, unique};
            }
            return Source{Source::Kind::ThreeDQ15, unique};
        }
        case 0x0000'0000u: {
            const auto instance = this->instance(state, object);
            if (!instance) return Source{};
            const MapState entry = states_[*instance];
            if (index >= entry.mix_ctl_count) {
                return Source{};
            }
            const std::size_t unique = mix_procs_[entry.mix_ctls + index].unique;
            if (used_db) {
                return Source{Source::Kind::MixCtlDb, unique};
            }
            const auto curve = mix_unique_[unique].curve;
            return curve ? Source{Source::Kind::CurveQ15, *curve} : Source{};
        }
        case 0xA000'0000u: {
            const auto instance = this->instance(state, object);
            if (!instance) return Source{};
            const MapState entry = states_[*instance];
            if (index >= entry.event_count) {
                return Source{};
            }
            const std::size_t unique = evt_procs_[entry.events + index].unique;
            return used_db ? Source{Source::Kind::EvtDb, unique} : Source{Source::Kind::EvtQ15, unique};
        }
        default:
            return Source{};
        }
    }

    // `ConnectMixMap` 0x829cc518.
    void connect_mix_map(MixerHost& host) {
        for (std::size_t index = 0; index < master_procs_.size(); ++index) {
            const MasterUnique unique = master_unique_[master_procs_[index].unique];
            const bool connected = set_sfx_id(unique.output_id, unique.outputs, host);
            std::fill_n(output_words_.begin() + static_cast<std::ptrdiff_t>(unique.outputs), 15, 0);
            output_words_[unique.outputs + 15] = connected ? 1 : 0;
        }
        for (std::size_t index = 0; index < curves_.size(); ++index) {
            const std::int32_t id = curves_[index].input_id;
            curves_[index].input = object_ptr(id, false, false, host);
        }
        scales_.clear();
        scales_.reserve(scale_ids_.size());
        for (std::size_t index = 0; index < scale_ids_.size(); ++index) {
            const Source source = object_ptr(scale_ids_[index], false, false, host);
            scales_.push_back(source);
        }
        for (std::size_t index = 0; index < three_d_procs_.size(); ++index) {
            const std::size_t unique = three_d_procs_[index].unique;
            const Source source = object_ptr(three_d_unique_[unique].inputs_id, false, false, host);
            three_d_unique_[unique].inputs = source.kind == Source::Kind::Input ? std::optional<std::size_t>(source.index) : std::nullopt;
        }
        for (std::size_t index = 0; index < evt_procs_.size(); ++index) {
            const auto [shared, unique] = evt_procs_[index];
            const Source trigger = object_ptr(evt_unique_[unique].trigger_id, false, false, host);
            const std::size_t params = evt_shared_[shared].params;
            const std::int32_t p0 = word(params + 0xC), p1 = word(params + 0x10), p2 = word(params + 0x14);
            EvtUnique& entry = evt_unique_[unique];
            entry.trigger = trigger;
            entry.attack = static_cast<float>(p0 & 0xFFF) * MS_PER_FRAME;
            entry.decay = static_cast<float>((p1 >> 16) & 0xFFF) * MS_PER_FRAME;
            entry.sustain = static_cast<float>(p1 & 0xFFF) * MS_PER_FRAME;
            entry.release = static_cast<float>(p2 & 0xFFF) * MS_PER_FRAME;
        }
        sub_inputs_.clear();
        sub_inputs_.reserve(sub_input_ids_.size());
        for (std::size_t index = 0; index < sub_input_ids_.size(); ++index) {
            const Source source = object_ptr(sub_input_ids_[index], true, false, host);
            sub_inputs_.push_back(source);
        }
        master_inputs_.clear();
        master_inputs_.reserve(master_input_ids_.size());
        for (std::size_t index = 0; index < master_input_ids_.size(); ++index) {
            const Source source = object_ptr(master_input_ids_[index], true, true, host);
            master_inputs_.push_back(source);
        }
    }

    std::int32_t input_word(std::size_t index) const { return index < input_words_.size() ? input_words_[index] : 0; }

    std::int32_t read(Source source) const {
        switch (source.kind) {
        case Source::Kind::Dummy:
        case Source::Kind::ThreeDProc: return 0;
        case Source::Kind::Input: return input_word(source.index);
        case Source::Kind::CurveQ15: return curves_[source.index].q15;
        case Source::Kind::MixCtlDb: return mix_unique_[source.index].cmp_db;
        case Source::Kind::MasterOutput: return master_unique_[source.index].output;
        case Source::Kind::SubOutput: return sub_unique_[source.index].output;
        case Source::Kind::ThreeDDb: return three_d_unique_[source.index].db_rolloff;
        case Source::Kind::ThreeDQ15: return three_d_unique_[source.index].q15_rolloff;
        case Source::Kind::EvtDb: return evt_unique_[source.index].output;
        case Source::Kind::EvtQ15: return evt_unique_[source.index].qoutput;
        }
        return 0;
    }

    std::int32_t scale_product(std::optional<std::size_t> start, std::size_t count) const {
        std::int32_t scale = 0x7FFF;
        if (start) {
            for (std::size_t k = 0; k < count && *start + k < scales_.size(); ++k) {
                scale = wrapping_mul(read(scales_[*start + k]), scale) >> 15;
            }
        }
        return scale;
    }

public:
    // `NFSMixMap::ProcessMixMap` 0x829d0df8.
    void process(float dt, std::int32_t cam_state) {
        delta_time_ratio_[1] = delta_time_ratio_[0];
        delta_time_ratio_[0] = dt / F_DT_FRAME_LOCK;
        delta_time_ = dt;
        ms_delta_time_ = dt * 1000.0f;
        prev_cam_ = cur_cam_;
        cur_cam_ = cam_state;
        for (std::size_t index = 0; index < curves_.size(); ++index) {
            const Curve curve = curves_[index];
            const std::int32_t q15 = curve_output((curve.input_id >> 24) & 0xF, read(curve.input));
            curves_[index].q15 = q15;
            curves_[index].db = q15_to_db(q15);
        }
        for (std::size_t index = 0; index < mix_procs_.size(); ++index) {
            const auto [shared, unique] = mix_procs_[index];
            const MixCtlShared control = mix_shared_[shared];
            const auto curve = mix_unique_[unique].curve;
            const std::int32_t curve_q15 = curve ? curves_[*curve].q15 : 0;
            const std::int32_t q15 = 0x7FFF - (wrapping_mul(wrapping_sub(0x7FFF, curve_q15), control.ratio) >> 15);
            const std::int32_t value = wrapping_add(control.offset, q15_to_db(q15));
            const auto count = static_cast<std::size_t>((word(control.params + 4) >> 24) & 0xFF);
            const std::int32_t scale = scale_product(mix_unique_[unique].scales, count);
            mix_unique_[unique].cmp_db = wrapping_mul(scale, value) >> 15;
        }
        update_3d_mix_ctls();
        update_evt_mix_ctls();
        update_sub_channels();
        update_master_channels();
        mix_master_channels();
    }

private:
    // `Update3DMixCtls` 0x829cd9f0.
    void update_3d_mix_ctls() {
        if (cur_cam_ != prev_cam_) {
            for (std::size_t shared = 0; shared < three_d_shared_.size(); ++shared) {
                const std::size_t params = three_d_shared_[shared].params;
                const auto count = static_cast<std::size_t>((word(params) >> 24) & 0xF);
                std::int32_t cam = cur_cam_;
                for (;;) {
                    std::optional<std::size_t> found;
                    for (std::size_t k = 0; k < count; ++k) {
                        const std::size_t at = params + 4 + 24 * k;
                        if (((word(at) >> 24) & 0xF) == cam) {
                            found = at;
                            break;
                        }
                    }
                    if (found) {
                        ThreeDShared& entry = three_d_shared_[shared];
                        entry.state_params = *found;
                        entry.prev_cam = prev_cam_;
                        entry.cur_cam = cur_cam_;
                        entry.ms_since_cam = 0;
                        break;
                    }
                    if (cam == 0) {
                        break;
                    }
                    cam = 0;
                }
            }
        }
        for (std::size_t index = 0; index < three_d_procs_.size(); ++index) {
            const auto [shared, unique] = three_d_procs_[index];
            const std::size_t base = three_d_unique_[unique].inputs.value_or(std::numeric_limits<std::size_t>::max() - BLOCK_WORDS);
            const auto input = [base](const MixMap& map, std::size_t k) { return map.input_word(base + k); };
            if ((input(*this, 15) & 1) == 0) {
                ThreeDUnique& entry = three_d_unique_[unique];
                entry.db_rolloff = -10000;
                entry.q15_rolloff = 0;
                entry.azimuth = 0;
                entry.doppler_cents = 0;
                continue;
            }
            const std::size_t state_params = three_d_shared_[shared].state_params;
            const std::int32_t info = word(state_params);
            const std::int32_t curves = word(state_params + 4);
            const std::int32_t distance_source = (info >> 12) & 0xF;
            float distance{};
            switch (distance_source) {
            case 0: distance = std::bit_cast<float>(static_cast<std::uint32_t>(input(*this, 1))); break;
            case 1: distance = std::bit_cast<float>(static_cast<std::uint32_t>(input(*this, 0))); break;
            default: distance = -1.0f; break;
            }
            std::int32_t azimuth{};
            switch ((info >> 8) & 0xF) {
            case 0: azimuth = input(*this, 3); break;
            case 1: azimuth = input(*this, 2); break;
            default: azimuth = 0; break;
            }
            three_d_unique_[unique].azimuth = azimuth;
            // (`near` / `far` are `near_index` / `far_index` here: <windows.h> defines them as macros.)
            std::int32_t table{}, mix{};
            std::size_t near_index{}, far_index{};
            switch ((azimuth >> 14) & 3) {
            case 0: table = curves >> 28; mix = azimuth; near_index = 0; far_index = 1; break;
            case 1: table = curves >> 16; mix = wrapping_sub(azimuth, 0x4000); near_index = 1; far_index = 2; break;
            case 2: table = curves >> 24; mix = wrapping_sub(azimuth, 0x8000); near_index = 2; far_index = 3; break;
            default: table = curves >> 20; mix = wrapping_sub(azimuth, 0xC000); near_index = 3; far_index = 0; break;
            }
            const std::array<std::array<float, 2>, 4> min_max = three_d_unique_[unique].min_max;
            const float near_min = min_max[near_index][0], near_max = min_max[near_index][1];
            const float far_min = min_max[far_index][0], far_max = min_max[far_index][1];
            if (distance > near_max && distance > far_max) {
                ThreeDUnique& entry = three_d_unique_[unique];
                entry.db_rolloff = -10000;
                entry.q15_rolloff = 0;
                entry.doppler_cents = 0;
                continue;
            }
            float near_distance = distance;
            float far_distance = distance;
            if (near_distance < near_min) {
                near_distance = near_min;
            }
            if (far_distance < far_min) {
                far_distance = far_min;
            }
            if (near_distance > near_max) {
                near_distance = near_max;
            }
            if (far_distance > far_max) {
                far_distance = far_max;
            }
            const std::int32_t near_ratio = fctiwz((near_distance - near_min) / (near_max - near_min) * 32767.0f);
            const std::int32_t far_ratio = fctiwz((far_distance - far_min) / (far_max - far_min) * 32767.0f);
            const std::int32_t q15 = azim_shape_output(table & 0xF, {near_ratio, far_ratio}, mix);
            three_d_unique_[unique].q15_rolloff = q15;
            three_d_unique_[unique].db_rolloff = q15_to_db(q15);
            const std::int32_t speed_word = curves & 0xFFFF;
            if (speed_word == 0) {
                continue;
            }
            const auto speed = static_cast<float>(speed_word);
            const std::int32_t flags = input(*this, 15);
            std::int32_t velocity{};
            std::uint32_t flag{};
            float now{};
            if (distance_source == 1) {
                velocity = input(*this, 13);
                flag = 0x8000'0000u;
                now = std::bit_cast<float>(static_cast<std::uint32_t>(input(*this, 0)));
            } else {
                velocity = input(*this, 14);
                flag = 0x4000'0000u;
                now = std::bit_cast<float>(static_cast<std::uint32_t>(input(*this, 1)));
            }
            float cents{};
            if ((static_cast<std::uint32_t>(flags) & flag) == 0) {
                float denominator = std::bit_cast<float>(static_cast<std::uint32_t>(velocity)) + speed;
                if (!(denominator > 0.0f)) {
                    denominator = speed;
                }
                cents = static_cast<float>(cents_from_pitch_mult(speed / denominator));
            } else {
                if (base + 15 < input_words_.size()) {
                    input_words_[base + 15] = static_cast<std::int32_t>(static_cast<std::uint32_t>(flags) & ~flag);
                }
                cents = 0.0f;
            }
            ThreeDUnique& entry = three_d_unique_[unique];
            if (entry.prev_delta_dist == 0.0f) {
                entry.prev_delta_dist = 1.0f;
            }
            entry.prev_delta_dist = now > entry.prev_dist ? now - entry.prev_dist : entry.prev_dist - now;
            entry.prev_dist = now;
            const std::int32_t previous = entry.doppler_cents;
            entry.doppler_cents = wrapping_add(fctiwz((cents - static_cast<float>(previous)) * DOPPLER_SMOOTHING_FACTOR), previous);
        }
    }

    // `UpdateEvtMixCtls` 0x829ce770.
    void update_evt_mix_ctls() {
        for (std::size_t index = 0; index < evt_procs_.size(); ++index) {
            const auto [shared, unique] = evt_procs_[index];
            const std::size_t params = evt_shared_[shared].params;
            const std::int32_t id = word(params);
            const std::int32_t trigger = read(evt_unique_[unique].trigger);
            if (evt_unique_[unique].stage == STAGE_OFF && trigger == 0) {
                EvtUnique& entry = evt_unique_[unique];
                entry.elapsed = 0.0f;
                entry.q_start = 0;
                entry.ms_start = 0.0f;
                entry.stage = STAGE_OFF;
                entry.qoutput = 0;
                entry.output = ((id >> 9) & 1) != 0 ? -10000 : 0;
                continue;
            }
            const float ms = ms_delta_time_;
            const std::int32_t p0 = word(params + 0xC), p1 = word(params + 0x10), p2 = word(params + 0x14);
            EvtUnique& entry = evt_unique_[unique];
            entry.elapsed += ms;
            switch ((id >> 24) & 0xF) {
            case 0: entry.update_ar(id, p0, p2, trigger); break;
            case 1: entry.update_asr(id, p0, p2, trigger); break;
            case 3: entry.update_adsr(id, p0, p1, p2, trigger); break;
            default: break;
            }
            const auto swing = static_cast<std::int32_t>(static_cast<std::int16_t>(word(params + 4)));
            const std::int32_t offset = evt_shared_[shared].offset;
            const std::int32_t ratio = evt_shared_[shared].ratio;
            const bool db_output = ((id >> 9) & 1) != 0;
            const std::int32_t qoutput = evt_unique_[unique].qoutput;
            if (db_output) {
                evt_unique_[unique].output = q15_to_db(qoutput);
            } else if (swing > 0) {
                evt_unique_[unique].output = wrapping_add(offset, q15_to_db((wrapping_mul(qoutput, ratio) >> 15) - ratio + 0x7FFF));
            } else {
                evt_unique_[unique].output = q15_to_db(0x7FFF - (wrapping_mul(qoutput, ratio) >> 15));
            }
            const auto scales = evt_unique_[unique].scales;
            if (!scales) continue;
            const auto count = static_cast<std::size_t>((word(params + 4) >> 24) & 0xFF);
            const std::int32_t scale = scale_product(*scales, count);
            const std::int32_t output = evt_unique_[unique].output;
            evt_unique_[unique].output =
                db_output ? q15_to_db(wrapping_mul(db_to_q15(output), scale) >> 15) : wrapping_mul(output, scale) >> 15;
        }
    }

    // `UpdateSubChannels` 0x829cc8c8.
    void update_sub_channels() {
        for (std::size_t index = 0; index < sub_procs_.size(); ++index) {
            const auto [shared, unique] = sub_procs_[index];
            const auto start = sub_unique_[unique].inputs;
            if (!start) continue;
            sub_unique_[unique].output = 0;
            const auto count = static_cast<std::size_t>(sub_shared_[shared].num_inputs & 0xFF);
            for (std::size_t k = 0; k < count; ++k) {
                const std::int32_t value = *start + k < sub_inputs_.size() ? read(sub_inputs_[*start + k]) : 0;
                sub_unique_[unique].output = wrapping_add(sub_unique_[unique].output, value);
            }
            const std::int32_t swing = word(sub_shared_[shared].params + 4);
            const auto lower = static_cast<std::int32_t>(static_cast<std::uint32_t>(swing) | 0xFFFF'0000u);
            const std::int32_t upper = (swing >> 16) & 0x7FFF;
            SubUnique& entry = sub_unique_[unique];
            if (entry.output > upper) {
                entry.output = upper;
            }
            if (entry.output < lower) {
                entry.output = lower;
            }
        }
    }

    // `UpdateMasterChannels` 0x829cc990.
    void update_master_channels() {
        for (std::size_t index = 0; index < master_procs_.size(); ++index) {
            const auto [shared, unique] = master_procs_[index];
            const std::size_t outputs = master_unique_[unique].outputs;
            if ((output_words_[outputs + 15] & 1) == 0) {
                master_unique_[unique].output = -10000;
                continue;
            }
            master_unique_[unique].output = static_cast<std::int32_t>(static_cast<std::int16_t>(word(master_shared_[shared].params + 4) >> 16));
            const auto start = master_unique_[unique].inputs;
            if (!start) continue;
            const auto count = static_cast<std::size_t>(master_shared_[shared].num_inputs & 0xFF);
            for (std::size_t k = 0; k < count; ++k) {
                const std::int32_t value = *start + k < master_inputs_.size() ? read(master_inputs_[*start + k]) : 0;
                master_unique_[unique].output = wrapping_add(master_unique_[unique].output, value);
            }
        }
    }

    void pack_output(std::size_t outputs, std::int32_t slot, std::int32_t value) {
        const std::size_t word_at = outputs + static_cast<std::size_t>(slot >> 1);
        const auto shift = static_cast<std::uint32_t>((slot & 1) * 16);
        const std::uint32_t keep = 0xFFFFu << static_cast<std::uint32_t>(((slot - 1) & 1) * 16);
        if (word_at < output_words_.size()) {
            std::int32_t& target = output_words_[word_at];
            target = static_cast<std::int32_t>(((static_cast<std::uint32_t>(value) & 0xFFFFu) << shift) | (static_cast<std::uint32_t>(target) & keep));
        }
    }

    // `MixMasterChannels` 0x829cca58: each preset entry packs one 16-bit output.
    void mix_master_channels() {
        for (std::size_t index = 0; index < master_procs_.size(); ++index) {
            const auto [shared, unique] = master_procs_[index];
            const std::size_t presets = master_shared_[shared].presets;
            const std::int32_t num_inputs = master_shared_[shared].num_inputs;
            const std::size_t outputs = master_unique_[unique].outputs;
            const std::int32_t output = master_unique_[unique].output;
            const std::optional<std::size_t> three_d = master_unique_[unique].three_d;
            const std::int32_t head = word(presets);
            const std::int32_t kind = (head >> 24) & 0xF;
            if ((output_words_[outputs + 15] & 1) == 0) {
                const std::int32_t value = kind == 1 ? 0 : kind == 2 ? 25000 : -10000;
                const std::int32_t slot = (word(presets + 4) >> 26) & 0x1F;
                pack_output(outputs, slot, value);
                continue;
            }
            for (std::size_t k = 0; k < static_cast<std::size_t>(head & 0x1F); ++k) {
                const std::int32_t entry = word(presets + 4 + 4 * k);
                const std::int32_t slot = (entry >> 26) & 0x1F;
                const std::int32_t index_3d = (entry >> 21) & 0x1F;
                const auto offset = static_cast<std::int32_t>(static_cast<std::int16_t>(entry));
                const std::int32_t count_3d = (num_inputs >> 16) & 0x1F;
                std::int32_t value{};
                if (count_3d > 0 && index_3d < count_3d) {
                    std::optional<std::size_t> proc;
                    if (three_d) {
                        const std::size_t at = *three_d + static_cast<std::size_t>(index_3d);
                        if (at < master_inputs_.size() && master_inputs_[at].kind == Source::Kind::ThreeDProc) {
                            proc = master_inputs_[at].index;
                        }
                    }
                    std::optional<ThreeDUnique> control;
                    if (proc) control = three_d_unique_[three_d_procs_[*proc].unique];
                    if (control && entry < 0) {
                        value = control->azimuth & 0xFFFF;
                    } else if (control) {
                        switch (kind) {
                        case 0:
                        case 4: value = db_to_q15(clamp_db(wrapping_add(wrapping_add(control->db_rolloff, output), offset))); break;
                        case 1: {
                            const std::int32_t cents = wrapping_add(wrapping_add(control->doppler_cents, output), offset);
                            if (cents > 2400) {
                                value = 2400;
                            } else if (cents < -4800) {
                                value = 0;
                            } else {
                                value = cents;
                            }
                            break;
                        }
                        case 2: value = clamp_db(wrapping_add(output, offset)); break;
                        default: value = output; break;
                        }
                    } else {
                        value = 0;
                    }
                } else {
                    const std::int32_t sum = wrapping_add(output, offset);
                    switch (kind) {
                    case 0:
                    case 4: value = db_to_q15(clamp_db(sum)); break;
                    case 1: value = std::clamp(sum, -4800, 2400); break;
                    case 2: value = fctiwz(pitch_mult_from_cents(clamp_db(sum)) * 25000.0f); break;
                    default: value = std::clamp(sum, 0, 25000); break;
                    }
                }
                pack_output(outputs, slot, value);
            }
        }
    }

public:
    // The DMixIO linked to game object `id` (`SndBase::objectID` with the object or control kind
    // in the top bits), as `ConnectDMixIO` hands it out.
    std::optional<DMixIoId> dmixio(std::uint32_t id) const {
        if (const auto io = find_dmixio(id & 0xE0FF'FFF0u)) return DMixIoId{*io};
        return std::nullopt;
    }

    // `DMixIO::SetDMixInput(int, int)` 0x829ca318.
    void set_input(DMixIoId io, std::size_t index, std::int32_t value) {
        if (const auto block = dmixio_[io.value].input) {
            const std::size_t at = *block * BLOCK_WORDS + index;
            if (at < input_words_.size()) {
                input_words_[at] = value;
            }
        }
    }

    // `DMixIO::GetDMixInput` 0x829ca368.
    std::int32_t input(DMixIoId io, std::size_t index) const {
        const auto block = dmixio_[io.value].input;
        return block ? input_word(*block * BLOCK_WORDS + index) : 0;
    }

    // `memset(m_pDMixInputBlock, 0, 64)` (`CSTATE_Base::Detach`).
    void clear_input(DMixIoId io) {
        if (const auto block = dmixio_[io.value].input) {
            std::fill_n(input_words_.begin() + static_cast<std::ptrdiff_t>(*block * BLOCK_WORDS), BLOCK_WORDS, 0);
        }
    }

    // `DMixIO::GetDMixOutput` 0x829ca388.
    std::int32_t output(DMixIoId io, std::int32_t index, PresetType kind) const {
        const auto outputs = dmixio_[io.value].output;
        if (!outputs) return 0;
        const std::size_t at = *outputs + static_cast<std::size_t>(index >> 1);
        const std::int32_t word_value = at < output_words_.size() ? output_words_[at] : 0;
        const std::int32_t value = word_value >> ((16 * index) & 0x10);
        switch (kind) {
        case PresetType::Volume:
        case PresetType::Frequency:
        case PresetType::Depth: return value & 0x7FFF;
        case PresetType::Pitch: return int_pitch_mult_from_cents(static_cast<std::uint16_t>(value));
        case PresetType::Azimuth: return static_cast<std::int32_t>(static_cast<std::uint16_t>(value));
        }
        return 0;
    }

    // `TurnOnMixOutput` 0x829ca420 / `TurnOffMixOutput` 0x829ca408.
    void set_output_enabled(DMixIoId io, bool enabled) {
        if (const auto outputs = dmixio_[io.value].output) {
            output_words_[*outputs + 15] = enabled ? 1 : 0;
        }
    }

    bool has_output(DMixIoId io) const { return dmixio_[io.value].output.has_value(); }
};

// PC port: a state's master mix channel and preset blocks, measured.
struct MasterLayout {
    std::size_t header{};
    // The master block: its four-word head, then the channel records up to `masters_end`.
    std::size_t masters{};
    std::size_t masters_end{};
    std::size_t presets{};
    std::size_t presets_end{};
    // Each channel's `objectID`, in order.
    std::vector<std::uint32_t> objects;

    static std::optional<MasterLayout> read(std::span<const std::uint8_t> data, std::size_t state) {
        const auto checked_add = [](std::size_t a, std::size_t b) -> std::optional<std::size_t> {
            if (a > std::numeric_limits<std::size_t>::max() - b) return std::nullopt;
            return a + b;
        };
        const auto word = [&data](std::size_t at) -> std::optional<std::uint32_t> {
            if (at > data.size() || data.size() - at < 4) return std::nullopt;
            return (static_cast<std::uint32_t>(data[at]) << 24) | (static_cast<std::uint32_t>(data[at + 1]) << 16) |
                   (static_cast<std::uint32_t>(data[at + 2]) << 8) | static_cast<std::uint32_t>(data[at + 3]);
        };
        const auto offset = [&word](std::size_t at) -> std::optional<std::size_t> {
            const auto value = word(at);
            if (!value) return std::nullopt;
            return usize_from(static_cast<std::int32_t>(*value));
        };
        const auto states = offset(4);
        if (!states) return std::nullopt;
        if (state >= *states) {
            return std::nullopt;
        }
        const auto table = offset(8);
        if (!table) return std::nullopt;
        const auto entry_at = checked_add(*table, 4 * state);
        if (!entry_at) return std::nullopt;
        const auto header = offset(*entry_at);
        if (!header) return std::nullopt;
        const auto masters_field = checked_add(*header, 0x10);
        if (!masters_field) return std::nullopt;
        const auto masters_offset = offset(*masters_field);
        if (!masters_offset) return std::nullopt;
        const auto masters = checked_add(*header, *masters_offset);
        if (!masters) return std::nullopt;
        const auto presets_field = checked_add(*header, 0x14);
        if (!presets_field) return std::nullopt;
        const auto presets_offset = offset(*presets_field);
        if (!presets_offset) return std::nullopt;
        const auto presets = checked_add(*header, *presets_offset);
        if (!presets) return std::nullopt;
        const auto count = offset(*masters);
        if (!count) return std::nullopt;
        auto masters_end = checked_add(*masters, 16);
        if (!masters_end) return std::nullopt;
        std::size_t presets_end = *presets;
        std::vector<std::uint32_t> objects;
        for (std::size_t k = 0; k < *count; ++k) {
            const auto record = word(*masters_end);
            if (!record) return std::nullopt;
            const auto inputs = static_cast<std::size_t>((*record >> 16) & 0xFF);
            const auto object_at = checked_add(*masters_end, 8);
            if (!object_at) return std::nullopt;
            const auto object = word(*object_at);
            if (!object) return std::nullopt;
            objects.push_back(*object);
            masters_end = checked_add(*masters_end, 4 * (inputs + 3));
            if (!masters_end) return std::nullopt;
            const auto group = word(presets_end);
            if (!group) return std::nullopt;
            const auto next = checked_add(presets_end, 4 * (static_cast<std::size_t>(*group & 0xFF) + 1));
            if (!next) return std::nullopt;
            presets_end = *next;
        }
        if (*masters_end <= data.size() && presets_end <= data.size()) {
            return MasterLayout{*header, *masters, *masters_end, *presets, presets_end, std::move(objects)};
        }
        return std::nullopt;
    }
};

// PC port: the `objectID` each master mix channel of state `state` names, in order; `nullopt` when
// the map has no such state or its master channels do not read whole.
[[nodiscard]] inline std::optional<std::vector<std::uint32_t>> master_objects(std::span<const std::uint8_t> data, std::size_t state) {
    auto layout = MasterLayout::read(data, state);
    if (!layout) return std::nullopt;
    return std::move(layout->objects);
}

// PC port: `data` with `records` appended to state `state`'s master mix channels and `presets`
// to its preset groups: each record as its words (id, swing, `objectID`, inputs), each group as
// its words (head, entries). The state's next block follows its presets, so both blocks are
// rebuilt at the end of the map and the state header names them anew; the channel count, and
// the count of output arrays (one for each run of channels of one SFX object), grow with them.
// `nullopt` when the state does not read whole or a record or group is not one.
[[nodiscard]] inline std::optional<std::vector<std::uint8_t>> with_master_channels(std::span<const std::uint8_t> data, std::size_t state,
                                                                                 std::span<const std::span<const std::uint32_t>> records,
                                                                                 std::span<const std::span<const std::uint32_t>> presets) {
    const auto layout = MasterLayout::read(data, state);
    if (!layout) return std::nullopt;
    if (records.size() != presets.size()) {
        return std::nullopt;
    }
    for (const auto& record : records) {
        if (record.empty()) return std::nullopt;
        if (record.size() != static_cast<std::size_t>((record.front() >> 16) & 0xFF) + 3) {
            return std::nullopt;
        }
    }
    for (const auto& group : presets) {
        if (group.empty()) return std::nullopt;
        if (group.size() != static_cast<std::size_t>(group.front() & 0xFF) + 1) {
            return std::nullopt;
        }
    }
    if (layout->masters > data.size() || data.size() - layout->masters < 16) return std::nullopt;
    const auto head = data.subspan(layout->masters, 16);
    const auto head_word = [&head](std::size_t k) {
        return (static_cast<std::uint32_t>(head[4 * k]) << 24) | (static_cast<std::uint32_t>(head[4 * k + 1]) << 16) |
               (static_cast<std::uint32_t>(head[4 * k + 2]) << 8) | static_cast<std::uint32_t>(head[4 * k + 3]);
    };
    std::uint32_t arrays = head_word(1);
    std::optional<std::uint32_t> previous;
    if (!layout->objects.empty()) previous = layout->objects.back();
    for (const auto& record : records) {
        if (previous != record[2]) {
            arrays += 1;
        }
        previous = record[2];
    }
    const std::size_t total = layout->objects.size() + records.size();
    if (total > std::numeric_limits<std::uint32_t>::max()) return std::nullopt;
    const auto count = static_cast<std::uint32_t>(total);
    const auto push_word = [](std::vector<std::uint8_t>& out, std::uint32_t value) {
        out.push_back(static_cast<std::uint8_t>(value >> 24));
        out.push_back(static_cast<std::uint8_t>(value >> 16));
        out.push_back(static_cast<std::uint8_t>(value >> 8));
        out.push_back(static_cast<std::uint8_t>(value));
    };
    std::vector<std::uint8_t> out(data.begin(), data.end());
    out.resize((out.size() + 3) / 4 * 4, 0);
    const std::size_t new_masters = out.size();
    for (const std::uint32_t value : {count, arrays, head_word(2), head_word(3)}) {
        push_word(out, value);
    }
    if (layout->masters + 16 > layout->masters_end || layout->masters_end > data.size()) return std::nullopt;
    out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(layout->masters + 16), data.begin() + static_cast<std::ptrdiff_t>(layout->masters_end));
    for (const auto& record : records) {
        for (const std::uint32_t value : record) push_word(out, value);
    }
    const std::size_t new_presets = out.size();
    if (layout->presets > layout->presets_end || layout->presets_end > data.size()) return std::nullopt;
    out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(layout->presets), data.begin() + static_cast<std::ptrdiff_t>(layout->presets_end));
    for (const auto& group : presets) {
        for (const std::uint32_t value : group) push_word(out, value);
    }
    if (new_masters - layout->header > std::numeric_limits<std::uint32_t>::max()) return std::nullopt;
    if (new_presets - layout->header > std::numeric_limits<std::uint32_t>::max()) return std::nullopt;
    const auto masters_offset = static_cast<std::uint32_t>(new_masters - layout->header);
    const auto presets_offset = static_cast<std::uint32_t>(new_presets - layout->header);
    if (layout->header + 0x18 > out.size()) return std::nullopt;
    const auto put_word = [&out](std::size_t at, std::uint32_t value) {
        out[at] = static_cast<std::uint8_t>(value >> 24);
        out[at + 1] = static_cast<std::uint8_t>(value >> 16);
        out[at + 2] = static_cast<std::uint8_t>(value >> 8);
        out[at + 3] = static_cast<std::uint8_t>(value);
    };
    put_word(layout->header + 0x10, masters_offset);
    put_word(layout->header + 0x14, presets_offset);
    return out;
}

inline void EvtUnique::switch_off() {
    elapsed = 0.0f;
    ms_start = 0.0f;
    q_start = 0;
    stage = STAGE_OFF;
    qoutput = 0;
    output = 0;
}

inline float EvtUnique::progress(float length) const {
    const float span = length - ms_start;
    float t = elapsed - ms_start;
    if (span > 0.0f) {
        t /= span;
    }
    return t;
}

inline void EvtUnique::rise(std::int32_t shape) {
    const float t = progress(attack);
    const std::int32_t start = q_start;
    qoutput = wrapping_add(fctiwz(float_curve_output(shape, t) * static_cast<float>(0x7FFF - start)), start);
}

// Release (or decay toward zero) from a mirrored curve; AR uses the curve value itself, the
// other envelopes one minus it.
inline void EvtUnique::fall(std::int32_t shape, bool inverted) {
    const float t = progress(release);
    const std::int32_t start = q_start;
    const float curve = float_curve_output(shape, 1.0f - t);
    const float amount = inverted ? 1.0f - curve : curve;
    qoutput = wrapping_sub(start, fctiwz(amount * static_cast<float>(start)));
}

// Moves to `stage`, keeping the elapsed share of `from` as the share of `to` left to run.
inline void EvtUnique::rescale(std::uint32_t next_stage, float from, float to) {
    stage = next_stage;
    const float rescaled = (from - elapsed) / from * to;
    q_start = qoutput;
    ms_start = rescaled;
    elapsed = rescaled;
}

inline void EvtUnique::jump(std::uint32_t next_stage, float from, float to) {
    stage = next_stage;
    if (from < INSTANT_MS) {
        q_start = qoutput;
        ms_start = to;
        elapsed = to;
    } else {
        rescale(next_stage, from, to);
    }
}

inline void EvtUnique::enter(std::uint32_t next_stage, std::int32_t start) {
    elapsed = 0.0f;
    stage = next_stage;
    ms_start = 0.0f;
    q_start = start;
}

// `UpdateAREvent` 0x829cd7c8.
inline void EvtUnique::update_ar(std::int32_t id, std::int32_t p0, std::int32_t p2, std::int32_t trigger_value) {
    const bool retrigger = ((id >> 10) & 1) != 0;
    for (;;) {
        if (stage <= STAGE_ATTACK) {
            stage = STAGE_ATTACK;
            if (elapsed < attack) {
                if (attack == 0.0f) {
                    qoutput = 0x7FFF;
                } else {
                    rise((p0 >> 12) & 0xF);
                }
                return;
            }
            enter(STAGE_RELEASE, 0x7FFF);
            continue;
        }
        if (!(elapsed < release)) {
            switch_off();
            return;
        }
        if (trigger_value != 0 && retrigger) {
            jump(STAGE_ATTACK, release, attack);
            continue;
        }
        fall((p2 >> 12) & 0xF, false);
        return;
    }
}

// `UpdateASREvent` 0x829cd4a8.
inline void EvtUnique::update_asr(std::int32_t id, std::int32_t p0, std::int32_t p2, std::int32_t trigger_value) {
    const bool triggered = trigger_value != 0;
    const bool retrigger = ((id >> 10) & 1) != 0;
    const bool hold = ((id >> 8) & 1) != 0;
    for (;;) {
        switch (stage) {
        case STAGE_OFF:
        case STAGE_ATTACK:
            stage = STAGE_ATTACK;
            if (hold && !triggered) {
                jump(STAGE_RELEASE, attack, release);
                continue;
            }
            if (elapsed < attack) {
                if (attack == 0.0f) {
                    qoutput = 0x7FFF;
                } else {
                    rise((p0 >> 12) & 0xF);
                }
                return;
            }
            enter(STAGE_SUSTAIN, 0x7FFF);
            break;
        case STAGE_SUSTAIN:
            if (!(!triggered && hold) && (hold || !(elapsed > sustain))) {
                qoutput = 0x7FFF;
                if (hold) {
                    elapsed = 0.0f;
                }
                return;
            }
            enter(STAGE_RELEASE, 0x7FFF);
            break;
        default:
            if (!(elapsed < release)) {
                switch_off();
                return;
            }
            if (triggered && retrigger) {
                jump(STAGE_ATTACK, release, attack);
                continue;
            }
            fall((p2 >> 12) & 0xF, true);
            return;
        }
    }
}

// `UpdateADSREvent` 0x829cd058.
inline void EvtUnique::update_adsr(std::int32_t id, std::int32_t p0, std::int32_t p1, std::int32_t p2, std::int32_t trigger_value) {
    const bool triggered = trigger_value != 0;
    const bool retrigger = ((id >> 10) & 1) != 0;
    const bool hold = ((id >> 8) & 1) != 0;
    const std::int32_t level = p2 >> 16;
    for (;;) {
        switch (stage) {
        case STAGE_OFF:
        case STAGE_ATTACK:
            stage = STAGE_ATTACK;
            if (hold && !triggered) {
                jump(STAGE_RELEASE, attack, release);
                continue;
            }
            if (elapsed < attack) {
                if (attack > INSTANT_MS) {
                    rise((p0 >> 12) & 0xF);
                } else {
                    qoutput = 0x7FFF;
                }
                return;
            }
            enter(STAGE_DECAY, 0x7FFF);
            break;
        case STAGE_DECAY:
            if (!triggered && hold) {
                rescale(STAGE_RELEASE, decay, release);
                continue;
            }
            if (!(elapsed > decay)) {
                const float t = progress(decay);
                const std::int32_t start = q_start;
                const float curve = float_curve_output((p1 >> 12) & 0xF, 1.0f - t);
                qoutput = wrapping_add(fctiwz((1.0f - curve) * static_cast<float>(wrapping_sub(level, start))), start);
                return;
            }
            enter(STAGE_SUSTAIN, level);
            break;
        case STAGE_SUSTAIN:
            if (!(!triggered && hold) && (hold || !(elapsed > sustain))) {
                qoutput = level;
                if (hold) {
                    elapsed = 0.0f;
                }
                return;
            }
            enter(STAGE_RELEASE, level);
            break;
        default:
            if (!(elapsed < release)) {
                switch_off();
                return;
            }
            if (triggered && retrigger) {
                jump(STAGE_ATTACK, release, attack);
                continue;
            }
            fall((p2 >> 12) & 0xF, true);
            return;
        }
    }
}

} // namespace skate3::viewer::audio::rwac::nicotine

// `DMixIoId` derives `Hash` in the Rust.
namespace std {
template <>
struct hash<skate3::viewer::audio::rwac::nicotine::DMixIoId> {
    std::size_t operator()(skate3::viewer::audio::rwac::nicotine::DMixIoId id) const noexcept { return std::hash<std::size_t>{}(id.value); }
};
} // namespace std
