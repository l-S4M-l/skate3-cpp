// SPDX-License-Identifier: GPL-3.0-only
// TU3 Replay Editor: ICELITE take, editor cameras, FrontEndState_Replay2 + ReplayEditorBackEnd. research/REPLAY_EDITOR.md.
#include "skate3/assets/replay_editor.hpp"

#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/create_skater.hpp" // ConfirmPopup

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace skate3::assets {
namespace replay {

float length(V3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

namespace {
constexpr double kParamScale = 65535.0; // u16 interval ends (0.000015259022 = 1 / 65535)
std::uint16_t quantize(double p) { return static_cast<std::uint16_t>(std::clamp(std::lround(p * kParamScale), 0l, 65535l)); }

// ICELITETake::SetParameter 0x82C89A50: v = ((a t + b) t + c) t + d, a = -(2dv - (s0 + s1)), b = -(2 s0 - (3 dv - s1)), c = s0, d = v0.
float hermite(float v0, float v1, float s0, float s1, float t) {
    const float dv = v1 - v0;
    const float a = -(2.f * dv - (s0 + s1)), b = -(2.f * s0 - (3.f * dv - s1));
    return ((a * t + b) * t + s0) * t + v0;
}
// GetSlope 0x82C89828: a key shared with the neighbouring interval takes the non-uniform Catmull-Rom slope
// dvn * wNb + dv * wOwn (wOwn = sN / (sN + sI), wNb = sI / sN * (1 - wOwn)); a hard cut or a take end the chord dv.
// Scaled by the key's own TANGENT_* (default 1.0; the editor never writes it). CUBIC_* (per interval, default 1) is cleared neither by
// the editor nor in a scene the game plays, so the curve is always cubic.
float slope(float dv, std::optional<float> neighbour_dv, double own_size, double neighbour_size) {
    if (!neighbour_dv || own_size <= 0.0 || neighbour_size <= 0.0) return dv;
    const double own = neighbour_size / (neighbour_size + own_size);
    const double nb = own_size / neighbour_size * (1.0 - own);
    return static_cast<float>(*neighbour_dv * nb + dv * own);
}
float round_half_up(float v) { return std::floor(v + 0.5f); }

// Per-element access for the Hermite evaluation.
template <class K> constexpr int element_count();
template <> constexpr int element_count<CameraKey>() { return 8; }
template <> constexpr int element_count<TimeKey>() { return 1; }
template <> constexpr int element_count<ShakeKey>() { return 3; }
template <> constexpr int element_count<LensKey>() { return 2; }
template <> constexpr int element_count<BloomKey>() { return 2; }
template <> constexpr int element_count<FocusKey>() { return 4; }
float& element(CameraKey& k, int e) {
    switch (e) {
    case 0: return k.eye.x; case 1: return k.eye.y; case 2: return k.eye.z;
    case 3: return k.look.x; case 4: return k.look.y; case 5: return k.look.z;
    case 6: return k.dutch; default: return k.lens;
    }
}
float& element(TimeKey& k, int) { return k.scale; }
float& element(ShakeKey& k, int e) { return e == 0 ? k.type : e == 1 ? k.amplitude : k.frequency; }
float& element(LensKey& k, int e) { return e == 0 ? k.lens : k.near_plane; }
float& element(BloomKey& k, int e) { return e == 0 ? k.intensity : k.threshold; }
float& element(FocusKey& k, int e) { return e == 0 ? k.nearest : e == 1 ? k.farthest : e == 2 ? k.falloff : k.intensity; }
template <> constexpr int element_count<BrightnessKey>() { return 2; }
template <> constexpr int element_count<ContrastKey>() { return 2; }
template <> constexpr int element_count<SaturateKey>() { return 2; }
template <> constexpr int element_count<TintKey>() { return 4; }
float& element(BrightnessKey& k, int e) { return e == 0 ? k.near_value : k.far_value; }
float& element(ContrastKey& k, int e) { return e == 0 ? k.near_value : k.far_value; }
float& element(SaturateKey& k, int e) { return e == 0 ? k.near_value : k.far_value; }
float& element(TintKey& k, int e) { return e == 0 ? k.near_x : e == 1 ? k.near_y : e == 2 ? k.far_x : k.far_y; }
template <class K> float element_value(const K& k, int e) { return element(const_cast<K&>(k), e); }
// An element whose description names no CUBIC_* element (+60) runs straight from key to key (GetSlope 0x828F0990): the time scale, the
// shake, the near plane, the colours. SHAKE_TYPE (102) is its interval's, a whole number: both keys hold it here.
template <class K> bool linear_element(int) { return false; }
template <> bool linear_element<TimeKey>(int) { return true; }
template <> bool linear_element<ShakeKey>(int) { return true; }
template <> bool linear_element<LensKey>(int e) { return e == 1; }
template <> bool linear_element<BrightnessKey>(int) { return true; }
template <> bool linear_element<ContrastKey>(int) { return true; }
template <> bool linear_element<SaturateKey>(int) { return true; }
template <> bool linear_element<TintKey>(int) { return true; }
template <class K> bool integer_element(int) { return false; }
template <> bool integer_element<TimeKey>(int) { return true; }
template <> bool integer_element<ShakeKey>(int e) { return e == 0; }
template <class K> float tangent(const K&, int) { return 1.f; } // the key's TANGENT_* for this element (its description's +64)
float tangent(const CameraKey& k, int e) { return e >= 3 && e <= 5 ? k.tangent_look : k.tangent_eye; }
float tangent(const LensKey& k, int) { return k.tangent; }
float tangent(const FocusKey& k, int) { return k.tangent; }
} // namespace

template <class K, class S>
int Channel<K, S>::at(double param) const {
    for (int i = 0; i + 1 < count(); ++i)
        if (param < end(i)) return i;
    return count() - 1;
}
template <class K, class S>
bool Channel<K, S>::hard_cut_after(int i) const {
    if (i < 0 || i + 1 >= count()) return true;
    return intervals[static_cast<std::size_t>(i)].key1 != intervals[static_cast<std::size_t>(i + 1)].key0;
}
template <class K, class S>
K Channel<K, S>::value_in(int i, double param) const {
    i = std::clamp(i, 0, count() - 1);
    const auto& in = intervals[static_cast<std::size_t>(i)];
    const double s = start(i), e = end(i), size = e - s;
    const float t = size > 0.0 ? static_cast<float>(std::clamp((param - s) / size, 0.0, 1.0)) : 0.f;
    const K& k0 = keys[static_cast<std::size_t>(in.key0)];
    const K& k1 = keys[static_cast<std::size_t>(in.key1)];
    K out = k0;
    const bool shared_before = i > 0 && !hard_cut_after(i - 1), shared_after = i + 1 < count() && !hard_cut_after(i);
    for (int el = 0; el < element_count<K>(); ++el) {
        const float v0 = element_value(k0, el), v1 = element_value(k1, el), dv = v1 - v0;
        float v;
        if (linear_element<K>(el)) v = v0 + dv * t;
        else {
            std::optional<float> before, after;
            double before_size = 0.0, after_size = 0.0;
            if (shared_before) {
                const auto& p = intervals[static_cast<std::size_t>(i - 1)];
                before = element_value(k0, el) - element_value(keys[static_cast<std::size_t>(p.key0)], el);
                before_size = start(i) - start(i - 1);
            }
            if (shared_after) {
                const auto& n = intervals[static_cast<std::size_t>(i + 1)];
                after = element_value(keys[static_cast<std::size_t>(n.key1)], el) - element_value(k1, el);
                after_size = end(i + 1) - end(i);
            }
            v = hermite(v0, v1, slope(dv, before, size, before_size) * tangent(k0, el), slope(dv, after, size, after_size) * tangent(k1, el), t);
        }
        element(out, el) = integer_element<K>(el) ? round_half_up(v) : v;
    }
    return out;
}
template <class K, class S>
bool Channel<K, S>::insert(double param, bool hard, double frame_delta) {
    // ICELITETake::Insert 0x82C892D8: refused within one 30 fps frame of any boundary, 0 and 1 included.
    for (int b = 0; b <= count(); ++b) {
        const double at_b = b == 0 ? 0.0 : b == count() ? 1.0 : end(b - 1);
        if (std::abs(param - at_b) <= frame_delta) return false;
    }
    const int i = at(param);
    const K v = value(param);
    auto& in = intervals[static_cast<std::size_t>(i)];
    Interval right = in;
    const int left_end = static_cast<int>(keys.size());
    keys.push_back(v);
    int right_start = left_end;
    if (hard) { right_start = static_cast<int>(keys.size()); keys.push_back(v); } // a hard cut: two keys (ChangeSize +2 keys, +1 interval)
    right.key0 = right_start;
    in.end = quantize(param);
    in.key1 = left_end;
    intervals.insert(intervals.begin() + i + 1, right);
    return true;
}
template <class K, class S>
void Channel<K, S>::harden(int i) {
    if (i < 0 || i >= count()) return;
    auto& in = intervals[static_cast<std::size_t>(i)];
    if (i > 0 && intervals[static_cast<std::size_t>(i - 1)].key1 == in.key0) { keys.push_back(keys[static_cast<std::size_t>(in.key0)]); in.key0 = static_cast<int>(keys.size()) - 1; }
    if (i + 1 < count() && intervals[static_cast<std::size_t>(i + 1)].key0 == in.key1) { keys.push_back(keys[static_cast<std::size_t>(in.key1)]); in.key1 = static_cast<int>(keys.size()) - 1; }
}
template <class K, class S>
void Channel<K, S>::remove_boundary(int i) {
    if (i < 0 || i + 1 >= count()) return;
    auto& in = intervals[static_cast<std::size_t>(i)];
    const auto& next = intervals[static_cast<std::size_t>(i + 1)];
    in.end = next.end;
    in.key1 = next.key1;
    intervals.erase(intervals.begin() + i + 1);
}
template <class K, class S>
void Channel<K, S>::reset(const K& k) {
    keys = {k, k};
    intervals = {Interval{}};
}
template struct Channel<CameraKey, CameraSelectors>;
template struct Channel<TimeKey, NoSelectors>;
template struct Channel<ShakeKey, NoSelectors>;
template struct Channel<BrightnessKey, OverrideSelector>;
template struct Channel<ContrastKey, OverrideSelector>;
template struct Channel<SaturateKey, OverrideSelector>;
template struct Channel<TintKey, OverrideSelector>;
template struct Channel<LensKey, OverrideSelector>;
template struct Channel<BloomKey, OverrideSelector>;
template struct Channel<FocusKey, FocusSelector>;

CameraType camera_type(const CameraSelectors& s) { // GetCamera 0x82508CE8
    if (s.eye_space == 0) return s.look_avatar == 4 ? CameraType::follow : CameraType::game;
    if (s.eye_space != 1) return CameraType::tripod;
    return s.look_space == 1 ? CameraType::free : CameraType::tripod;
}

namespace {
// GetAvatarPosition 0x82681870 for an AVATAR_* value v (v == 0: the camera anchor; v >= 1: scene avatar v - 1 = 0 CenterOfBoard,
// 1 ReplayCamera, 2 ReplayLookat, 3 FocusPlayer). Orientation: identity for 1 and 2 (GetAvatarOrientation 0x826813C0);
// INFERRED identity for the skater avatars too (the editor zeroes LOOK_X / LOOK_Y, only LOOK_Z = the height offset is used).
V3 avatar_position(int v, const Avatars& a) {
    switch (v) {
    case 2: return a.replay_camera;
    case 3: return a.replay_lookat;
    default: return a.hips; // 0 / 1 / 4: the skater (INFERRED: anchor and CenterOfBoard taken at the hips)
    }
}
V3 to_world(int space, int avatar, V3 v, const Avatars& a) { return space == 1 ? v : avatar_position(avatar, a) + v; } // 0 player, 1 world (TransformToWorld 0x82C8C470)
V3 to_space(int space, int avatar, V3 w, const Avatars& a) { return space == 1 ? w : w - avatar_position(avatar, a); }
} // namespace

CameraPose evaluate_camera(const Take& take, double param, const Avatars& a, int interval) {
    const int i = interval >= 0 && interval < take.camera.count() ? interval : take.camera.at(param);
    const auto& sel = take.camera.intervals[static_cast<std::size_t>(i)].selectors;
    const CameraKey k = take.camera.value_in(i, param);
    CameraPose pose;
    pose.eye = to_world(sel.eye_space, sel.eye_avatar, k.eye, a);
    pose.look = to_world(sel.look_space, sel.look_avatar, k.look, a);
    pose.dutch = k.dutch;
    pose.lens = std::clamp(k.lens, 10.f, 500.f); // element 9 limits (ICELITEUserChannelLens::UpdateFrameEnd 0x82684C68)
    pose.avoid_static = sel.avoid_static != 0;
    return pose;
}
float lens_fov_degrees(float lens) { return 2.f * std::atan(15.960001f / lens) * 57.29578f; }

std::vector<ShakeTake> load_shake_takes(const std::filesystem::path& scene_big) {
    // ICELite.bin (little endian): u32 0x80000000, u32 size, then context sets {u32 key, u32 size, entries}; context 1000
    // ("Shake") has key 0x80000002 and one group per shake type {u32 1, u32 entry size, u32 scene hash, u32 1, take}.
    // ICELITETakeData (PlatEndianSwap 0x82C87B90, ComputeActualSize 0x82C87E80, SetDataPointers 0x82C88508): a 0x9C
    // header (f32 Length at +12, 34 x {u16 intervals, u16 keys} at +20), u16 key indexes (max(n - 2, 0) per channel),
    // u16 parameters (max(n - 1, 0)), then 4-aligned bit-packed element blocks. The shake channel 33 holds elements
    // 78..83 (QUAT_X/Y/Z, POS_X/Y/Z), 16-bit codes of floats in [-1, 1], default 0 (ICEElementDesc::Init 0x82C8E860,
    // GetRawInt 0x82C8E950 MSB first, GetValue 0x82C8EA70). Key i is frame i (UpdateShake plays 30 per second).
    std::vector<ShakeTake> takes;
    std::vector<std::uint8_t> d;
    try {
        const BigArchive big(scene_big);
        const BigEntry* e = big.find("data/scene/ICELite.bin");
        if (!e) return takes;
        d = big.read(*e);
    } catch (const std::exception&) { return takes; }
    const auto u32 = [&](std::size_t o) -> std::uint32_t {
        return o + 4 <= d.size() ? static_cast<std::uint32_t>(d[o] | d[o + 1] << 8 | d[o + 2] << 16 | static_cast<std::uint32_t>(d[o + 3]) << 24) : 0u;
    };
    const auto u16 = [&](std::size_t o) -> unsigned { return o + 2 <= d.size() ? static_cast<unsigned>(d[o] | d[o + 1] << 8) : 0u; };
    // ICEElementDesc::Init dataType 3, min -1 default 0 max 1, 16 bits (float32 maths): slots above / below the default.
    const float maxcode = 65535.f, v10 = (1.f * maxcode) / 2.f;
    float v11 = static_cast<float>(static_cast<int>(v10));
    if (v11 > v10) v11 -= 1.f;
    if (v10 - v11 >= 0.5f) v11 += 1.f;
    const float slots_hi = v11, slots_lo = maxcode - slots_hi;
    const auto decode = [&](unsigned raw) {
        const float x = static_cast<float>(raw) - slots_lo;
        if (x < 0.f && slots_lo > 0.f) return x / slots_lo;
        if (x > 0.f && slots_hi > 0.f) return x / slots_hi;
        return 0.f;
    };
    constexpr int kChannels = 34, kShakeChannel = 33, kElements = 6, kBits = 16;
    std::size_t pos = 8;
    while (pos + 8 <= d.size()) {
        const std::uint32_t key = u32(pos), size = u32(pos + 4);
        std::size_t p = pos + 8;
        const std::size_t end = std::min<std::size_t>(d.size(), pos + 8 + size);
        if (key == 0x80000002u) {
            while (p + 16 <= end) {
                const std::uint32_t esz = u32(p + 4);
                const std::size_t off = p + 16, entry_end = p + 8 + esz;
                ShakeTake take;
                std::array<unsigned, kChannels> ni{}, nk{};
                for (int c = 0; c < kChannels; ++c) { ni[static_cast<std::size_t>(c)] = u16(off + 20 + 4 * c); nk[static_cast<std::size_t>(c)] = u16(off + 22 + 4 * c); }
                const unsigned keys = nk[kShakeChannel];
                if (keys > 0) {
                    std::size_t key_idx = 0, params = 0;
                    for (int c = 0; c < kChannels; ++c) {
                        const unsigned n = ni[static_cast<std::size_t>(c)];
                        key_idx += n > 2 ? n - 2 : 0;
                        params += n > 1 ? n - 1 : 0;
                    }
                    const std::size_t p_par = (off + 0x9C + 2 * key_idx + 1) & ~std::size_t{1};
                    const std::size_t p_el = (p_par + 2 * params + 3) & ~std::size_t{3};
                    const std::size_t block = ((static_cast<std::size_t>(kBits) * keys + 31) >> 3) & ~std::size_t{3};
                    if (p_el + kElements * block <= std::min(entry_end, d.size())) {
                        take.frames.resize(keys);
                        for (int el = 0; el < kElements; ++el)
                            for (unsigned i = 0; i < keys; ++i) {
                                const std::size_t base = p_el + static_cast<std::size_t>(el) * block, bit0 = static_cast<std::size_t>(kBits) * i;
                                unsigned raw = 0;
                                for (std::size_t b = bit0; b < bit0 + kBits; ++b) raw = raw << 1 | ((d[base + (b >> 3)] >> (7 - (b & 7))) & 1u);
                                take.frames[i][static_cast<std::size_t>(el)] = decode(raw);
                            }
                    }
                }
                takes.push_back(std::move(take)); // group k = shake type k (RegisterShakeData 0x82C8A658); type 0 has no recording
                p += esz + 8;
            }
        }
        pos = pos + 8 + size;
    }
    return takes;
}

} // namespace replay

using namespace replay;

namespace {
// Movie states (replay_editor2 class constants).
enum MovieState {
    kScrubMode = 0, kFollowEditMode = 1, kTripodEditMode = 2, kEffectsMode = 4, kRefreshEffectsMenu = 5, kUpdateEffectValues = 6,
    kFreeCameraMode = 7, kMainEditMode = 9, kDefaultCameraMode = 10, kUpdateZoom = 11, kAdvancedFollowEditMode = 12,
    kAdvancedTripodEditMode = 13, kAdvancedFreeCameraEditMode = 14, kStartPlaybackReplay = 18, kStopPlaybackReplay = 19,
    kShowToggle = 21, kHideToggle = 22, kMovePlayHead = 999, kMoveStartMarker = 1000, kMoveEndMarker = 1001, kShowEditor = 1002,
    kHideEditor = 1003, kShowCursor = 1004, kHideCursor = 1005, kOverClipMarker = 1006, kOverClip = 1007, kHideClipKey = 1008,
    kOverKeyMarker = 1009
};
// ReplayEditorMode (SetCurrentEditorMode 0x82508930).
enum Mode {
    kNone = 0, kPlay = 1, kMoveStartEnd = 2, kInstantReplay = 5, kEditTimeline = 6, kEditOrbitCam = 7, kEditTripodCam = 8,
    kEditGameCam = 9, kEditFreeCam = 10, kEditSimpleEffects = 11, kEditSloMo = 12, kFrameStep = 13
};
constexpr double kTick = 1.0 / 60.0;       // FrontEndManager::Update(1666) once per GameModule::Update (60 Hz, OnUpdate dT = 16)
constexpr double kRenderRate = 30.0;       // INFERRED: UpdateCameras runs once per rendered frame (TU3 renders at 30 fps)
constexpr double kMarkerEdge = 0.0089, kMarkerEdgeHigh = 0.9911; // 825084C8: 822428EC (0.0089) / 822F8F74 (0x3F7DB8BB)
constexpr float kDegToBubble = 182.04445f; // 65536 / 360 (0x43360B61)
constexpr float kTiltLimit = 15473.f;      // +-85 degrees
// Internal edit index -> effects row id (table 0x8302CCE0): 0 Follow, 1 Tripod, 2 Free, 3 Game, 4..6 advanced, 7 Speed, 8 Shake.
// Skate.Create (sub_8250B218): the Camera tab reads 0x8302CCBC (the same first seven), Speed 0x8302CCD8 = {7}, Shake 0x8302CCDC
// = {8} (RECOVERED dwords, research/private/tu3/symbols/replay-menu/dwords.txt); tabs 3, 4, 5 are rows 9, 10, 11, tab 6 row 12.
constexpr std::array<int, 9> kRowOfIndex{0, 1, 3, 2, 4, 5, 6, 7, 8};
// The ICE channel of a Skate.Create tab (sub_82507FC8): 0 -> 0 camera, 1 -> 5 time, 2 -> 4 shake, 3 -> 18 brightness,
// 4 -> 19 contrast, 5 -> 21 saturate, else 22 tint. `f` gets that channel of the take (the stock editor stays on tab 0).
template <class T, class F>
decltype(auto) on_channel(T& take, int tab, F&& f) {
    switch (tab) {
    case 0: return f(take.camera);
    case 1: return f(take.time);
    case 2: return f(take.shake);
    case 3: return f(take.brightness);
    case 4: return f(take.contrast);
    case 5: return f(take.saturation);
    default: return f(take.tint);
    }
}
template <class C, class Set> void write_interval(C& c, int i, Set&& set) { // state 16: both keys of interval i
    if (i < 0 || i >= c.count()) return;
    const auto& in = c.intervals[static_cast<std::size_t>(i)];
    set(c.keys[static_cast<std::size_t>(in.key0)]);
    if (in.key1 != in.key0) set(c.keys[static_cast<std::size_t>(in.key1)]);
}
// The FE keycodes (Apt key table 0x83027BF0) as the movie names them.
constexpr std::array<const char*, 56> kKeyNames{
    "AptStart", "AptSelect", "AptNext", "AptPrevious", "AptOption", "AptMisc", "AptRShift1", "AptRShift2", "AptRShift3", "AptLShift1",
    "AptLShift2", "AptLShift3", "AptUp", "AptDown", "AptLeft", "AptRight", "AptDUp", "AptDDown", "AptDLeft", "AptDRight",
    "AptRStickUp", "AptRStickDown", "AptRStickLeft", "AptRStickRight", "AptLStickUp", "AptLStickDown", "AptLStickLeft", "AptLStickRight",
    "AptUpReleased", "AptDownReleased", "AptLeftReleased", "AptRightReleased", "AptDUpReleased", "AptDDownReleased", "AptDLeftReleased",
    "AptDRightReleased", "AptLStickUpReleased", "AptLStickDownReleased", "AptLStickLeftReleased", "AptLStickRightReleased",
    "AptRStickUpReleased", "AptRStickDownReleased", "AptRStickLeftReleased", "AptRStickRightReleased", "AptStartReleased",
    "AptSelectReleased", "AptNextReleased", "AptPreviousReleased", "AptOptionReleased", "AptMiscReleased", "AptRShift1Released",
    "AptRShift2Released", "AptRShift3Released", "AptLShift1Released", "AptLShift2Released", "AptLShift3Released"};
// Physical button records (input.cfg Button0..23).
enum Button { DUp, DDown, DLeft, DRight, Start, Back, LStick, RStick, LB, RB, LT, RT, A, B, X, Y, LSR, LSL, LSU, LSD, RSR, RSL, RSU, RSD, kButtons };
float smooth_scrub(float v, float target) { // 82610F18 cases 2 / 5 / 6
    v += (target - v) * 0.25f;
    v = std::clamp(v, -0.005f, 0.005f);
    if (std::abs(target) < 1e-5f && std::abs(v) <= 1e-4f) v = 0.f;
    return v;
}
// cXenonPadDevice::MapStateToButtons 0x8296D5F8: radial dead zone 0.25, rescale 1.4285715.
std::array<float, 2> stick(std::int16_t sx, std::int16_t sy) {
    const float x = sx * 3.0517578e-5f, y = sy * 3.0517578e-5f, m = std::sqrt(x * x + y * y);
    const float s = m < 0.001f ? 0.f : std::clamp((m - 0.25f) * 1.4285715f, 0.f, 1.f) / m;
    return {x * s, y * s};
}
// The button records' values for one pad read (input.cfg Button0..23).
std::array<float, kButtons> button_levels(const ReplayPad& p) {
    const auto l = stick(p.lx, p.ly), r = stick(p.rx, p.ry);
    std::array<float, kButtons> v{};
    const auto bit = [&](std::uint16_t b) { return (p.buttons & b) ? 1.f : 0.f; };
    v[DUp] = bit(0x0001); v[DDown] = bit(0x0002); v[DLeft] = bit(0x0004); v[DRight] = bit(0x0008);
    v[Start] = bit(0x0010); v[Back] = bit(0x0020); v[LStick] = bit(0x0040); v[RStick] = bit(0x0080);
    v[LB] = bit(0x0100); v[RB] = bit(0x0200); v[A] = bit(0x1000); v[B] = bit(0x2000); v[X] = bit(0x4000); v[Y] = bit(0x8000);
    v[LT] = p.left_trigger / 255.f; v[RT] = p.right_trigger / 255.f;
    v[LSR] = std::max(0.f, l[0]); v[LSL] = std::max(0.f, -l[0]); v[LSU] = std::max(0.f, l[1]); v[LSD] = std::max(0.f, -l[1]);
    v[RSR] = std::max(0.f, r[0]); v[RSL] = std::max(0.f, -r[0]); v[RSU] = std::max(0.f, r[1]); v[RSD] = std::max(0.f, -r[1]);
    return v;
}
} // namespace

ReplayEditorScreen::ReplayEditorScreen(std::shared_ptr<const AptMovieContext> movie, ReplayModel& model, bool create)
    : RetailScreen(std::move(movie), "ReplayEditor", {"FEReplayMenu"}), skate_create(create), model_(model) {
    // FE state 12 loads replay2/replay_editor2 (replay_editor3) on entry and the movie's Destroy deletes its class on exit: each open starts
    // from the authored layout (the In / Out heads at the two ends of the timeline), not where the last session left them.
    rebuild_each_open_ = true;
}

Avatars ReplayEditorScreen::avatars_now() const { return model_.avatars ? model_.avatars(take_.param) : Avatars{}; }

void ReplayEditorScreen::on_open() {
    // OnEnter 0x826102A8 + ReplayEditorBackEnd Enter 0x82508078 + OnLoaded 0x82610458 (fresh instant replay).
    take_ = Take{};
    take_.length = model_.seconds;
    CameraKey game{};
    take_.camera.reset(game); // the game camera (SetupGameCam selectors, eye / look offsets 0)
    take_.time.reset(TimeKey{});
    take_.shake.reset(ShakeKey{});
    take_.brightness.reset(BrightnessKey{});
    take_.contrast.reset(ContrastKey{});
    take_.saturation.reset(SaturateKey{});
    take_.tint.reset(TintKey{});
    // ReplayEditorBackEnd Enter 0x82508078: tab 0 (ICE channel 0). The colour values are only read from the take (ReadEffects).
    tab_ = 0;
    brightness_ = saturation_ = 0;
    contrast_ = 10;
    tint_ = {};
    tint_row_ = 0;
    // replay_mode_ is not reset: RenderMan keeps the three flags across editor sessions (EditorOn / EditorOff / 0x82508228 leave them).
    instant_ = true;
    ready_ = input_active_ = pending_orbit_edit_ = orbit_active_ = exiting_ = false;
    ui_visible_ = true;
    trigger_v_ = start_v_ = end_v_ = free_height_ = 0.f;
    cursor_v_ = 0.0;
    cam_a_ = cam_b_ = cam_c_ = cam_height_ = free_d_ = free_e_ = free_f_ = free_g_ = zoom_delta_ = 0.f;
    edit_index_ = 0;
    speed_ = 100;
    shake_ = 0;
    marker_ = 0;
    show_markers_ = camera_edit_active_ = false;
    edit_key_ = edit_interval_ = -1;
    setup_inserted_ = false;
    advanced_ = shift_ = false;
    collide_first_ = true;
    collide_prev_ = {};
    tick_clock_ = 0.0;
    previous_ = {};
    held_.fill(false);
    debounce_.fill(3);
    repeat_counter_.fill(0);
    mode_ = kNone;
    set_mode(kInstantReplay);
    last_cursor_ = -1.0;
    if (take_.length <= 0.0) { events.push_back("ReplayEditor: nothing recorded yet (skate first)"); }
    else { // OnLoaded, ST+161 == 0: param 0.98, SetupOrbitCam(false, false), EndSetup, JumpToNextKey, RefreshCursor
        take_.param = 0.98;
        if (setup_camera(CameraType::follow, false, false)) end_setup();
        jump_key(1);
    }
    ready_ = true;
    input_active_ = true; // OnLoaded: ST+177 = 1, ST+156 = 1
    refresh_cursor();
}

void ReplayEditorScreen::movie_state(int state) { if (ready()) set_state(state); else queue_state(state); }

// ---------------------------------------------------------------- backend
void ReplayEditorScreen::set_mode(int m) { // SetCurrentEditorMode 0x82508930
    const int old = mode_;
    if ((old == kPlay) != (m == kPlay)) play_sound("FE sound 0x966C1795"); // editor_transport: into and out of Play
    if (old == kMoveStartEnd) {} // posts ReturnToDefault (0x455ED8BA) to the time controller
    if (old == kInstantReplay) show_markers_ = true;
    if ((old >= kEditOrbitCam && old <= kEditFreeCam) || old == kEditSloMo) {
        end_setup();
        if (old != kEditSloMo) { // sub_82507438(BE, 0): Skate.Create applies the current tab (the Camera tab: nothing)
            if (skate_create) apply_channel(false);
            else apply_simple_effects();
        }
    }
    last_mode_ = old;
    mode_ = m;
    if (m == kPlay) { // a play from the end head rewinds to the start head (SetupScrub)
        const auto frame = [&](double p) { return static_cast<int>(p * take_.length * 30.0 + 0.0005); };
        if (frame(take_.param) >= frame(take_.end_head)) { take_.param = take_.start_head; play_sound("FE sound 0x2278DF32"); } // editor_beginning
    } else if (m == kInstantReplay) {
        show_markers_ = false;
    } else if (m == kEditSimpleEffects) {
        read_effects();
        edit_index_ = 0;
    }
}
void ReplayEditorScreen::move_cursor(double delta) { // ICELITEController::MoveCursor 0x82C7EF90
    double p = take_.param + delta;
    if (p < take_.start_head) p = take_.start_head;
    else if (p > take_.end_head) p = take_.end_head;
    take_.param = std::clamp(p, 0.0, 1.0);
}
// The marker functions read the CURRENT ICE channel (sub_82C7F3D8 / sub_82C7F4B0 / sub_82C7F440 use mCurrentChannel): the
// camera channel in the stock editor, the tab's channel with Skate.Create.
int ReplayEditorScreen::marker_at_cursor() const { // sub_825084C8: an interval start within +-0.0089 of the playhead
    return on_channel(take_, tab_, [&](const auto& c) {
        for (int i = 1; i < c.count(); ++i) {
            const double s = c.start(i);
            if (take_.param >= std::max(s - kMarkerEdge, kMarkerEdge) && take_.param <= std::min(s + kMarkerEdge, kMarkerEdgeHigh)) return i;
        }
        return -1;
    });
}
int ReplayEditorScreen::over_marker() const { // IsOverMarker 0x82508D88
    return on_channel(take_, tab_, [&](const auto& c) {
        if (c.count() <= 1) return 0;
        const int i = marker_at_cursor();
        if (i < 0) return 0;
        return c.hard_cut_after(i - 1) ? 1 : 2;
    });
}
// 0x82613988 (RECOVERED): A, RB and the key jumps first end the instant replay's follow camera if it is on (FE state +176 = 0,
// ICELITEController::EndSetup), so its temporary cut does not stay in the take when the instant replay is left.
void ReplayEditorScreen::end_orbit() {
    if (!orbit_active_) return;
    orbit_active_ = false;
    end_setup();
}
bool ReplayEditorScreen::marker_limit() const { // 0x82613500: 100 keys on the channel or 100 clips
    return on_channel(take_, tab_, [](const auto& c) { return c.live_keys() >= 100 || c.count() >= 100; });
}
void ReplayEditorScreen::jump_key(int direction) { // ICELITEAuthor::JumpToNextKey 0x82C844A8 / JumpToPreviousKey 0x82C84348
    constexpr double eps = 1e-5; // TU3's; more than a stored marker's rounding (u16), so the press after setting one leaves it
    double target = direction > 0 ? take_.end_head : take_.start_head;
    on_channel(take_, tab_, [&](const auto& c) {
        for (int i = 1; i < c.count(); ++i) {
            const double s = c.start(i);
            if (direction > 0 && s > take_.param + eps && s < target) target = s;
            if (direction < 0 && s < take_.param - eps && s > target) target = s;
        }
    });
    take_.param = std::clamp(target, take_.start_head, take_.end_head);
    marker_ = 3; // Reset
}
void ReplayEditorScreen::insert_clip_marker() { // ICELITEController::InsertKeys 0x82C7F610: a hard cut on channels 0, 5, 4 (and 1)
    const double frame = take_.length > 0.0 ? 1.0 / (take_.length * 30.0) : 1.0;
    if (skate_create) { // 0x825083E0 Skate.Create: ICELITEAuthor::Insert(hard) in the current channel only (no cursor step)
        on_channel(take_, tab_, [&](auto& c) { c.insert(take_.param, true, frame); });
        return;
    }
    if (!take_.camera.insert(take_.param, true, frame)) return;
    take_.time.insert(take_.param, true, frame);
    take_.shake.insert(take_.param, true, frame);
    move_cursor(0.0001);
}
void ReplayEditorScreen::delete_marker() { // 0x825086F0 -> ICELITEController::DeleteMarker 0x82C7FD60
    const int i = marker_at_cursor();
    if (i < 1) return;
    if (skate_create && tab_ != 0) { // Skate.Create, another channel: DeleteMarker on that channel alone (no camera reset)
        on_channel(take_, tab_, [&](auto& ch) {
            const double cut = ch.start(i);
            const bool hard = ch.hard_cut_after(i - 1);
            ch.remove_boundary(i - 1);
            if (!hard) return; // a key: RemoveCurrentKey (soft)
            const int merged = ch.at(cut - 1e-6); // a clip marker: ClearSoftMarkers both sides, then the cut goes
            const double lo = ch.start(merged), hi = ch.end(merged);
            for (int k = ch.count() - 2; k >= 0; --k)
                if (!ch.hard_cut_after(k) && ch.end(k) > lo && ch.end(k) < hi) ch.remove_boundary(k);
        });
        return;
    }
    auto& c = take_.camera;
    const double at = c.start(i);
    const bool clip = c.hard_cut_after(i - 1);
    c.remove_boundary(i - 1);
    if (!clip) return; // a key: RemoveCurrentKey (soft)
    // a clip marker: ClearSoftMarkers both sides, the merged clip becomes the game camera (SetupGameCam + EndSetup), then
    // SetCameraZoom(24), speed 100, shake off. INFERRED: the matching cut in the speed / shake channels goes with it.
    const int merged = c.at(at - 1e-6);
    double lo = c.start(merged), hi = c.end(merged);
    for (int k = c.count() - 2; k >= 0; --k)
        if (!c.hard_cut_after(k) && c.end(k) > lo && c.end(k) < hi) c.remove_boundary(k);
    const int m = c.at(lo + 1e-7);
    auto& in = c.intervals[static_cast<std::size_t>(m)];
    in.selectors = CameraSelectors{};
    c.keys[static_cast<std::size_t>(in.key0)] = CameraKey{};
    c.keys[static_cast<std::size_t>(in.key1)] = CameraKey{};
    if (skate_create) { // 0x825086F0: speed 100 and shake Off written to the channel 5 / 4 interval at the cursor (they have their own clips)
        speed_ = 100;
        shake_ = 0;
        write_interval(take_.time, take_.time.at(take_.param), [](TimeKey& k) { k.scale = 100.f; });
        write_interval(take_.shake, take_.shake.at(take_.param), [](ShakeKey& k) { k = ShakeKey{}; });
        return;
    }
    const auto merge_at = [&](auto& channel, const auto& fresh) {
        for (int k = 0; k + 1 < channel.count(); ++k)
            if (std::abs(channel.end(k) - at) < 2.0 / 65535.0) { channel.remove_boundary(k); break; }
        const auto& in2 = channel.intervals[static_cast<std::size_t>(channel.at(lo + 1e-7))];
        channel.keys[static_cast<std::size_t>(in2.key0)] = fresh;
        channel.keys[static_cast<std::size_t>(in2.key1)] = fresh;
    };
    merge_at(take_.time, TimeKey{});
    merge_at(take_.shake, ShakeKey{});
}

// ---------------------------------------------------------------- ICELITEController camera editing
const CameraSelectors& ReplayEditorScreen::edit_selectors() const {
    const auto& c = take_.camera;
    const int i = edit_interval_ >= 0 && edit_interval_ < c.count() ? edit_interval_ : c.at(take_.param);
    return c.intervals[static_cast<std::size_t>(i)].selectors;
}
CameraKey ReplayEditorScreen::edit_key_value() const {
    const auto& c = take_.camera;
    if (edit_key_ >= 0 && edit_key_ < static_cast<int>(c.keys.size())) return c.keys[static_cast<std::size_t>(edit_key_)];
    const int i = edit_interval_ >= 0 && edit_interval_ < c.count() ? edit_interval_ : c.at(take_.param);
    return c.keys[static_cast<std::size_t>(c.intervals[static_cast<std::size_t>(i)].key0)];
}
template <class F>
void ReplayEditorScreen::edit_camera_keys(F&& f) { // state 15: the current key; state 16: both keys of the interval
    auto& c = take_.camera;
    if (edit_key_ >= 0 && edit_key_ < static_cast<int>(c.keys.size())) { f(c.keys[static_cast<std::size_t>(edit_key_)]); return; }
    const int i = edit_interval_ >= 0 && edit_interval_ < c.count() ? edit_interval_ : c.at(take_.param);
    const auto& in = c.intervals[static_cast<std::size_t>(i)];
    f(c.keys[static_cast<std::size_t>(in.key0)]);
    if (in.key1 != in.key0) f(c.keys[static_cast<std::size_t>(in.key1)]);
}
void ReplayEditorScreen::to_bubble() { // 0x82C82A50
    const auto av = avatars_now();
    const auto& s = edit_selectors();
    const auto k = edit_key_value();
    const V3 d = to_world(s.eye_space, s.eye_avatar, k.eye, av) - to_world(s.look_space, s.look_avatar, k.look, av);
    constexpr float turn = 65536.f / 6.2831853f;
    bubble_spin_ = std::atan2(d.y, d.x) * turn;
    if (bubble_spin_ < 0.f) bubble_spin_ += 65536.f;
    bubble_tilt_ = std::clamp(std::atan2(d.z, std::hypot(d.x, d.y)) * turn, -kTiltLimit, kTiltLimit);
    bubble_size_ = std::max(length(d), 0.5f);
}
void ReplayEditorScreen::from_bubble() { // 0x82C82E40
    const auto av = avatars_now();
    const auto s = edit_selectors();
    const auto k = edit_key_value();
    constexpr float rad = 6.2831853f / 65536.f;
    const float sp = bubble_spin_ * rad, ti = bubble_tilt_ * rad;
    const V3 off = V3{std::cos(ti) * std::cos(sp), std::cos(ti) * std::sin(sp), std::sin(ti)} * bubble_size_;
    if (shift_) { // orbit / tripod: the eye moves about the look point
        const V3 eye = to_space(s.eye_space, s.eye_avatar, to_world(s.look_space, s.look_avatar, k.look, av) + off, av);
        edit_camera_keys([&](CameraKey& key) { key.eye = eye; });
    } else { // free: the look point moves about the eye
        const V3 look = to_space(s.look_space, s.look_avatar, to_world(s.eye_space, s.eye_avatar, k.eye, av) - off, av);
        edit_camera_keys([&](CameraKey& key) { key.look = look; });
    }
}
void ReplayEditorScreen::change_key(int index, float delta) { // ChangeKeyElementValue 0x82C826D0
    if (index == 0 || index == 1) {
        float d = delta * kDegToBubble;
        if (!shift_) d = -d;
        if (index == 0) bubble_spin_ = std::fmod(bubble_spin_ + d + 65536.f, 65536.f);
        else bubble_tilt_ = std::clamp(bubble_tilt_ + d, -kTiltLimit, kTiltLimit);
        from_bubble();
    } else if (index == -1) {
        bubble_size_ = std::clamp(bubble_size_ + delta, 0.5f, 1000.f);
        from_bubble();
    } else if (index == 2) edit_camera_keys([&](CameraKey& k) { k.eye.z += delta; });
    else if (index == 5) edit_camera_keys([&](CameraKey& k) { k.look.z += delta; });
}
void ReplayEditorScreen::strafe(float a, float b) { // ChangeKeyElementValue 3 / 4: lateral a, forward b in the bubble's yaw frame
    const float sp = bubble_spin_ * (6.2831853f / 65536.f), s = std::sin(sp), c = std::cos(sp);
    const float x = -(c * b + s * a), y = c * a - s * b; // world orientation of the space: identity (world space)
    if (shift_) edit_camera_keys([&](CameraKey& k) { k.look.x += x; k.look.y += y; });
    else edit_camera_keys([&](CameraKey& k) { k.eye.x += x; k.eye.y += y; });
    from_bubble();
}
void ReplayEditorScreen::tripod_position(float a, float b, float c) { // UpdateTripodCamPosition 0x82C80A78
    const float z = edit_key_value().look.z;
    if (c != 0.f) change_key(-1, c);
    if (a != 0.f) change_key(0, a);
    if (b != 0.f) change_key(1, b);
    edit_camera_keys([&](CameraKey& k) { k.look = {0.f, 0.f, z}; });
}
void ReplayEditorScreen::tripod_height(float d) { // UpdateTripodCamHeight 0x82C80EA0: the look point on the skater, +-1 m in all
    float off = height_offset_ + d;
    bool apply = true;
    if (off >= 1.f) { off = 1.f; apply = false; }
    if (off <= -1.f) { off = -1.f; apply = false; }
    height_offset_ = off;
    if (apply && d != 0.f) { change_key(5, d); to_bubble(); }
}
void ReplayEditorScreen::free_height(float d) { // 0x82C80DE0: eye and look rise together, +-10 m in all
    const float off = height_offset_ + d;
    if (off > 10.f || off < -10.f) return;
    height_offset_ = off;
    if (d != 0.f) { change_key(2, d); change_key(5, d); }
}
void ReplayEditorScreen::zoom(float delta) { // UpdateCameraZoom 0x82C80B48: LENS_LENGTH 24..75 mm (CLIPPING_NEAR 0.1)
    edit_camera_keys([&](CameraKey& k) { k.lens = std::clamp(k.lens + delta, 24.f, 75.f); });
}
bool ReplayEditorScreen::any_soft_markers_in_clip() const { // 0x82508828: a shared-key boundary inside the clip at the cursor (current channel)
    return on_channel(take_, tab_, [&](const auto& c) {
        const int i = c.at(take_.param);
        return (i > 0 && !c.hard_cut_after(i - 1)) || (i + 1 < c.count() && !c.hard_cut_after(i));
    });
}
void ReplayEditorScreen::clear_soft_markers() { // ClearSoftMarkers: the clip at the cursor becomes one interval
    auto& c = take_.camera;
    const int i = c.at(take_.param);
    int lo = i, hi = i;
    while (lo > 0 && !c.hard_cut_after(lo - 1)) --lo;
    while (hi + 1 < c.count() && !c.hard_cut_after(hi)) ++hi;
    for (int k = hi - 1; k >= lo; --k) c.remove_boundary(k);
}
void ReplayEditorScreen::reset_to_game_cam() { // 0x82C7FE88: LENS_LENGTH 24, CLIPPING_NEAR 0.1, TIME_SCALE 100
    edit_camera_keys([](CameraKey& k) { k.lens = 24.f; });
    const auto& t = take_.time.intervals[static_cast<std::size_t>(take_.time.at(take_.param))];
    take_.time.keys[static_cast<std::size_t>(t.key0)].scale = take_.time.keys[static_cast<std::size_t>(t.key1)].scale = 100.f;
}
bool ReplayEditorScreen::setup_camera(CameraType type, bool advanced, bool edit) { // ICELITEController::Setup*Cam
    auto& c = take_.camera;
    if (c.count() == 0 || take_.length <= 0.0) return false;
    int i = c.at(take_.param); // GetCurrentInterval (captured before the insert)
    advanced_ = advanced;
    shift_ = type == CameraType::follow || type == CameraType::tripod;
    height_offset_ = 0.f;
    if (edit) { // state 15: re-enter the key under the cursor
        const int b = marker_at_cursor();
        if (b > 0) { i = b - 1; edit_key_ = c.intervals[static_cast<std::size_t>(i)].key1; }
        else edit_key_ = c.intervals[static_cast<std::size_t>(i)].key0;
        edit_interval_ = i;
        setup_param_ = take_.param;
        setup_inserted_ = advanced; // EndSetup's advanced branch also runs after a key edit
        if (type != CameraType::game) to_bubble();
        return true;
    }
    const double frame = 1.0 / (take_.length * 30.0);
    // ICELITETake::Insert 0x82C892D8 / ChangeSize: index i stays the LEFT part [a, p], the new interval i + 1 is [p, b]; the
    // cursor stays at p on the left part's end (IsEditorOn keeps the old interval). State 16 writes the END key of the left
    // part: the new soft key (advanced) or the temporary hard cut's left key, which EndSetup spreads over the clip.
    if (!c.insert(take_.param, !advanced, frame)) { advanced_ = shift_ = false; return false; }
    if (!advanced) c.harden(i);
    edit_key_ = c.intervals[static_cast<std::size_t>(i)].key1;
    edit_interval_ = i;
    setup_param_ = take_.param;
    setup_inserted_ = true;
    // Selectors (82C7FFB8 / 82C80298 / 82C80540 / 82C807F0); SwitchEyeSpace / SwitchLookSpace keep the world position.
    const auto av = avatars_now();
    auto& sel = c.intervals[static_cast<std::size_t>(i)].selectors;
    const auto switch_eye = [&](int space, int avatar) {
        if (sel.eye_space == space && (space == 1 || sel.eye_avatar == avatar)) return false;
        const CameraSelectors old = sel;
        edit_camera_keys([&](CameraKey& k) { k.eye = to_space(space, avatar, to_world(old.eye_space, old.eye_avatar, k.eye, av), av); });
        sel.eye_space = space;
        sel.eye_avatar = avatar;
        return true;
    };
    const auto switch_look = [&](int space, int avatar) {
        if (sel.look_space == space && (space == 1 || sel.look_avatar == avatar)) return false;
        const CameraSelectors old = sel;
        edit_camera_keys([&](CameraKey& k) { k.look = to_space(space, avatar, to_world(old.look_space, old.look_avatar, k.look, av), av); });
        sel.look_space = space;
        sel.look_avatar = avatar;
        return true;
    };
    switch (type) {
    case CameraType::follow:
        switch_eye(0, 2);
        if (sel.look_space != 0) { switch_look(0, 2); edit_camera_keys([](CameraKey& k) { k.look = {}; }); }
        sel.look_avatar = 4;
        sel.orbit_avatar = 2;
        sel.avoid_static = 1;
        break;
    case CameraType::tripod: {
        switch_eye(1, sel.eye_avatar);
        sel.avoid_static = 1;
        if (sel.look_space != 0) { switch_look(0, sel.eye_avatar); edit_camera_keys([](CameraKey& k) { k.look = {}; }); }
        sel.look_avatar = 4;
        break;
    }
    case CameraType::free: {
        const bool e = switch_eye(1, sel.eye_avatar), l = switch_look(1, sel.look_avatar);
        if (e || l) sel.eye_avatar = sel.look_avatar = sel.orbit_avatar = 0;
        sel.avoid_static = 1;
        break;
    }
    case CameraType::game:
        sel.eye_space = 0;
        sel.eye_avatar = 2;
        sel.look_space = 0;
        sel.look_avatar = 3;
        sel.orbit_avatar = 2;
        sel.avoid_static = 0;
        edit_camera_keys([](CameraKey& k) { k.eye = {}; k.look = {}; });
        break;
    }
    if (type != CameraType::game) to_bubble();
    return true;
}
void ReplayEditorScreen::end_setup() { // ICELITEController::EndSetup 0x82C7F0A8
    auto& c = take_.camera;
    if (setup_inserted_ && edit_interval_ >= 0 && edit_interval_ < c.count() && edit_key_ >= 0) {
        const CameraKey e = c.keys[static_cast<std::size_t>(edit_key_)];
        const int i = edit_interval_;
        if (!advanced_) { // 82C7F0D4..: start key := E, the right part's keys := E, Delete(right); the cursor stays at p
            auto& left = c.intervals[static_cast<std::size_t>(i)];
            c.keys[static_cast<std::size_t>(left.key0)] = e;
            if (i + 1 < c.count()) {
                const auto right = c.intervals[static_cast<std::size_t>(i + 1)];
                c.keys[static_cast<std::size_t>(right.key0)] = e;
                c.keys[static_cast<std::size_t>(right.key1)] = e;
                const bool right_end_hard = c.hard_cut_after(i + 1);
                if (right_end_hard) { left.end = right.end; left.key1 = right.key1; } // one interval [a, b] with the new camera
                c.intervals.erase(c.intervals.begin() + i + 1); // a soft right end: the next interval now starts at p (the cut survives)
            }
            take_.param = setup_param_;
        } else { // 82C7F1B8..: cursor p + 0.0001; a hard clip end takes E (the pose holds to the clip's end)
            take_.param = setup_param_;
            move_cursor(0.0001);
            const int r = c.at(take_.param);
            if (c.hard_cut_after(r)) c.keys[static_cast<std::size_t>(c.intervals[static_cast<std::size_t>(r)].key1)] = e;
        }
    }
    setup_inserted_ = false;
    edit_key_ = edit_interval_ = -1;
    advanced_ = shift_ = false;
}
void ReplayEditorScreen::update_cameras(double f) { // ReplayEditorBackEnd::UpdateCameras 0x82509558 (f = render frames elapsed)
    const auto s = static_cast<float>(f);
    switch (mode_) {
    case kInstantReplay:
        if (!orbit_active_) break;
        [[fallthrough]];
    case kEditOrbitCam:
    case kEditTripodCam:
        tripod_position(cam_a_ * s, cam_b_ * s, cam_c_ * s);
        tripod_height(cam_height_ * s);
        break;
    case kEditGameCam: tripod_height(cam_height_ * s); break;
    case kEditFreeCam:
        if (free_f_ != 0.f) change_key(0, free_f_ * s);
        if (free_g_ != 0.f) change_key(1, free_g_ * s);
        if (free_d_ != 0.f || free_e_ != 0.f) strafe(free_d_ * s, free_e_ * s);
        free_height(cam_height_ * s);
        break;
    default: break;
    }
}
CameraPose ReplayEditorScreen::camera_pose(const Avatars& av) const {
    // While a Setup is open the cursor sits on the end of the edited (left) interval, which stays current (IsEditorOn 0x82C8CFE0).
    return evaluate_camera(take_, take_.param, av, edit_interval_);
}
V3 ReplayEditorScreen::resolve_collision(const CameraPose& pose, const Avatars& av) {
    // User_ICELITEWorldManager::ResolveAgainstStaticObjects 0x82683680: only cameras with AVOID_STATIC while byte_83037414 is set
    // (a camera mode / the instant replay). Otherwise the manager starts over (Reset 0x82682A40; INFERRED: when it is not used).
    if (!camera_edit_active_ || !pose.avoid_static) { collide_first_ = true; collide_prev_ = {}; return pose.eye; }
    V3 eye = pose.eye;
    bool changed = false;
    const V3 d = eye - av.hips;
    const float dist = length(d);
    if (dist > 40.f) { eye = av.hips + d * (40.f / dist); changed = true; } // kICELITEMaxCameraDistance 40.0 (0x821EB794)
    // HandleCollision 0x82682D80: nothing to do when the camera did not move (|move|^2 <= FLT_EPSILON). Two fat-line tests of
    // thickness near plane 0.1 x 1.3: (a) the previous post-collision position -> the destination, (b) hips -> destination
    // (line of sight). First frame + LOS hit: hips + (dest - hips) x max(t - 0.01, 0). Later frames + (a) hit: hold the previous
    // position and try the move without its component along the hit normal (INFERRED reading of the slide), used if clear.
    std::optional<ReplaySweepHit> los, step;
    const V3 move = eye - collide_prev_;
    const auto dot = [](V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    if (model_.sweep && dot(move, move) > 1.1920929e-07f) {
        constexpr float kFat = 0.1f * 1.3f;
        los = model_.sweep(av.hips, eye, kFat);
        if (collide_first_) {
            if (los) { eye = av.hips + (eye - av.hips) * std::max(los->fraction - 0.01f, 0.f); changed = true; }
        } else if ((step = model_.sweep(collide_prev_, eye, kFat))) {
            const V3 slide = collide_prev_ + (move - step->normal * dot(move, step->normal));
            eye = model_.sweep(collide_prev_, slide, kFat) ? collide_prev_ : slide;
            changed = true;
        }
        collide_first_ = false;
    }
    collide_prev_ = eye;
    const float hit = step ? step->fraction : los ? los->fraction : -1.f;
    static const bool debug = [] { // test hook: one line per collision-checked frame
        char* v = nullptr;
        std::size_t n = 0;
        const bool on = _dupenv_s(&v, &n, "SKATE3_REPLAY_DEBUG") == 0 && v;
        std::free(v);
        return on;
    }();
    if (debug)
        std::printf("REPLAY_COLLIDE mode %d first %d eye %.3f,%.3f,%.3f look %.3f,%.3f,%.3f hips %.3f,%.3f,%.3f hit %.3f out %.3f,%.3f,%.3f\n", mode_, static_cast<int>(collide_first_),
                    pose.eye.x, pose.eye.y, pose.eye.z, pose.look.x, pose.look.y, pose.look.z, av.hips.x, av.hips.y, av.hips.z, hit,
                    eye.x, eye.y, eye.z);
    if (!changed) return eye;
    // HandlePostCollisionOrbitCam 0x82683450 / the free camera: the keys follow the corrected eye (the camera holds at the wall).
    const bool editing = mode_ >= kEditOrbitCam && mode_ <= kEditFreeCam;
    if (editing) {
        const auto& s = edit_selectors();
        const V3 local = to_space(s.eye_space, s.eye_avatar, eye, av);
        if (camera_type(s) == CameraType::free) {
            const V3 look = to_space(s.look_space, s.look_avatar, eye + (pose.look - pose.eye), av);
            edit_camera_keys([&](CameraKey& k) { k.eye = local; k.look = look; });
        } else edit_camera_keys([&](CameraKey& k) { k.eye = local; });
        to_bubble();
    }
    return eye;
}

// ---------------------------------------------------------------- effects (stock: Speed and Shake)
void ReplayEditorScreen::read_effects() { // 0x825079A0
    const auto read_speed = [&] { speed_ = static_cast<int>(take_.time.value(take_.param).scale); }; // sub_82C80F48
    const auto read_shake = [&] {                                                                   // sub_8250A780
        const auto sh = take_.shake.value(take_.param);
        const int type = static_cast<int>(sh.type);
        shake_ = type == 3 ? (sh.amplitude < 1.f ? 1 : 2) : type == 4 ? 3 : 0; // GetShakeTypeFromClip 0x8250A828
    };
    if (!skate_create) { read_speed(); read_shake(); return; }
    // Skate.Create: only the current tab (ICELITETake::GetValueFloat of the *_NEAR element, float maths, truncated).
    switch (tab_) {
    case 1: read_speed(); break;
    case 2: read_shake(); break;
    case 3: brightness_ = static_cast<int>(take_.brightness.value(take_.param).near_value * 100.f); break;      // 56 x 100
    case 4: contrast_ = static_cast<int>(take_.contrast.value(take_.param).near_value * 10.f + 0.5f); break;   // 59 x 10 + 0.5
    case 5: saturation_ = static_cast<int>(take_.saturation.value(take_.param).near_value * 100.f); break;     // 64 x 100
    case 6: {
        const auto t = take_.tint.value(take_.param);
        tint_ = {static_cast<int>(t.near_x * 255.f), static_cast<int>(t.near_y * 255.f), static_cast<int>(t.far_y * 255.f),
                 static_cast<int>(t.far_x * 255.f)}; // R 65, G 66, B 69, A 68
        break;
    }
    default: break;
    }
}
void ReplayEditorScreen::apply_channel(bool soft) {
    // 0x82507438 Skate.Create branch. On a clip marker nothing; on a key (IsOverMarker 2) the value goes on the interval at the
    // cursor (the soft Insert sub_82C7FF50 fails there, so the setter's plain path runs: state 16 = both keys of the interval).
    // Off the markers: `soft` (A with soft keys in the clip, or X "Create Key") inserts a soft key first (sub_82C7FF50 =
    // ICELITEAuthor::Insert(false), mbAdvanced); a failed insert writes nothing. Otherwise the clip's interval takes the value.
    // INFERRED (the advanced path of 0x82C82490 / 0x82C81750 copies keys through ICELITEAuthor states 15 / 16, not decoded):
    // after a soft insert the new key takes the value, and so does the end key of the part after it when that part ends at a
    // hard cut (the value holds to the clip's end); the part before ramps into it.
    if (tab_ == 0) return;
    const int over = over_marker();
    if (over == 1) return;
    const double frame = take_.length > 0.0 ? 1.0 / (take_.length * 30.0) : 1.0;
    const auto put = [&](auto& c, auto&& set) {
        if (over == 0 && soft) {
            if (!c.insert(take_.param, false, frame)) return;
            const int right = c.at(take_.param);
            if (right < 1) return;
            set(c.keys[static_cast<std::size_t>(c.intervals[static_cast<std::size_t>(right)].key0)]);
            if (c.hard_cut_after(right)) set(c.keys[static_cast<std::size_t>(c.intervals[static_cast<std::size_t>(right)].key1)]);
            return;
        }
        write_interval(c, c.at(take_.param), set);
    };
    const auto put_override = [&](auto& c, auto&& set) { // the colour setters also set the interval's *_OVERRIDE element to 1
        put(c, set);
        auto& in = c.intervals[static_cast<std::size_t>(c.at(take_.param))];
        in.selectors.on = 1;
        if (over == 0 && soft) { const int r = c.at(take_.param); if (r > 0) c.intervals[static_cast<std::size_t>(r - 1)].selectors.on = 1; }
    };
    switch (tab_) {
    case 1: put(take_.time, [&](TimeKey& k) { k.scale = static_cast<float>(speed_); }); break;     // 0x82C82490 TIME_SCALE
    case 2:
        if (shake_ <= 3) { // 0x8250A6E8 -> 0x82C81E98
            static constexpr std::array<ShakeKey, 4> kShakes{ShakeKey{0.f, 0.f, 0.f}, ShakeKey{3.f, 0.35f, 0.35f}, ShakeKey{3.f, 1.f, 1.f}, ShakeKey{4.f, 1.f, 1.f}};
            put(take_.shake, [&](ShakeKey& k) { k = kShakes[static_cast<std::size_t>(shake_)]; });
        }
        break;
    case 3: { const float v = static_cast<float>(brightness_) * 0.01f; put_override(take_.brightness, [&](BrightnessKey& k) { k.near_value = k.far_value = v; }); break; } // 0x82C81750
    case 4: { const float v = static_cast<float>(contrast_) * 0.1f; put_override(take_.contrast, [&](ContrastKey& k) { k.near_value = k.far_value = v; }); break; }       // 0x82C810A8
    case 5: { const float v = static_cast<float>(saturation_) * 0.01f; put_override(take_.saturation, [&](SaturateKey& k) { k.near_value = k.far_value = v; }); break; } // 0x82C813B0
    default: { // 0x82C81AC8 (R, G, B, A) / 255 -> 65, 66, 69, 68
        const float r = static_cast<float>(tint_[0]) * 0.003921569f, g = static_cast<float>(tint_[1]) * 0.003921569f;
        const float b = static_cast<float>(tint_[2]) * 0.003921569f, a = static_cast<float>(tint_[3]) * 0.003921569f;
        put_override(take_.tint, [&](TintKey& k) { k.near_x = r; k.near_y = g; k.far_y = b; k.far_x = a; });
        break;
    }
    }
}
void ReplayEditorScreen::apply_simple_effects() { // 0x82507438 stock branch: only when the cursor is not on a marker
    if (over_marker() != 0) return;
    {
        const auto& in = take_.time.intervals[static_cast<std::size_t>(take_.time.at(take_.param))];
        take_.time.keys[static_cast<std::size_t>(in.key0)].scale = take_.time.keys[static_cast<std::size_t>(in.key1)].scale = static_cast<float>(speed_);
    }
    if (shake_ <= 3) { // 0x8250A6E8: Off (0, 0, 0), Low (Jog 3, 0.35, 0.35), Medium (3, 1, 1), High (RunFast 4, 1, 1)
        static constexpr std::array<ShakeKey, 4> kShakes{ShakeKey{0.f, 0.f, 0.f}, ShakeKey{3.f, 0.35f, 0.35f}, ShakeKey{3.f, 1.f, 1.f}, ShakeKey{4.f, 1.f, 1.f}};
        const auto& in = take_.shake.intervals[static_cast<std::size_t>(take_.shake.at(take_.param))];
        take_.shake.keys[static_cast<std::size_t>(in.key0)] = take_.shake.keys[static_cast<std::size_t>(in.key1)] = kShakes[static_cast<std::size_t>(shake_)];
    }
}
int ReplayEditorScreen::footage_seconds() const { // CalculateFootageLengthInSeconds 0x8250B590
    // TU3 sums whole 30 fps editor frames: each interval's ends are (int)(Length * p * 30 + 0.0005) in float maths, the
    // interval counts when end >= the start-head frame and start <= the end-head frame, both ends are clamped to those
    // integer head frames, and (end - start) / (time scale * 0.01) is truncated per interval; the total is rounded once.
    // (The port summed fractional parameters, so several clips lost up to a frame each.) The per-interval time scale is
    // sub_82C81008 (not read; TIME_SCALE keys are equal within an interval, read at its middle; the 0.01 floor is HOST).
    const auto& t = take_.time;
    const auto frame = [&](double p) {
        return static_cast<int>(static_cast<float>(static_cast<float>(take_.length) * static_cast<float>(p)) * 30.f + 0.0005f);
    };
    const int start_head = frame(take_.start_head), end_head = frame(take_.end_head);
    std::int64_t total = 0;
    for (int i = 0; i < t.count(); ++i) {
        int lo = frame(t.start(i)), hi = frame(t.end(i));
        if (!(hi >= start_head && lo <= end_head)) continue;
        lo = std::max(lo, start_head);
        hi = std::min(hi, end_head);
        const float speed = t.value_in(i, 0.5 * (t.start(i) + t.end(i))).scale * 0.01f;
        total += static_cast<std::int64_t>(static_cast<float>(hi - lo) / std::max(speed, 0.01f));
    }
    return static_cast<int>(static_cast<float>(total) * 0.033333335f + 0.5f);
}
int ReplayEditorScreen::camera_edit_index() const { // GetCameraEditIndex 0x8250A8E8
    const auto type = camera_type(take_.camera.intervals[static_cast<std::size_t>(take_.camera.at(take_.param))].selectors);
    const bool advanced = any_soft_markers_in_clip();
    switch (type) {
    case CameraType::follow: return advanced ? 4 : 0;
    case CameraType::tripod: return advanced ? 5 : 1;
    case CameraType::free: return advanced ? 6 : 3;
    default: return 2;
    }
}
int ReplayEditorScreen::selected_row() const { // sub_8250B218
    if (!skate_create) return kRowOfIndex[static_cast<std::size_t>(std::clamp(edit_index_, 0, 8))];
    switch (tab_) {
    case 0: return kRowOfIndex[static_cast<std::size_t>(std::clamp(edit_index_, 0, 6))]; // 0x8302CCBC
    case 1: return 7;                                                                    // 0x8302CCD8 [0]
    case 2: return 8;                                                                    // 0x8302CCDC [0]
    case 3: return 9;
    case 4: return 10;
    case 5: return 11;
    default: return tab_ == 6 ? 12 : 13;
    }
}

// ---------------------------------------------------------------- FrontEndState_Replay2
void ReplayEditorScreen::refresh_cursor() { // 0x826144C0
    movie_state(kMovePlayHead);
    if (instant_ || mode_ == kInstantReplay) return;
    const int previous = marker_;
    if (take_.param > kMarkerEdge && take_.param < kMarkerEdgeHigh) {
        if (mode_ != kPlay) {
            const int m = over_marker();
            marker_ = m;
            if (m != previous) movie_state(m == 0 ? kOverClip : m == 2 ? kOverKeyMarker : kOverClipMarker);
        } else {
            marker_ = 0;
            if (previous != 0) movie_state(kHideClipKey);
        }
    } else {
        marker_ = 4;
        if (previous != 4) movie_state(kHideClipKey);
    }
}
void ReplayEditorScreen::return_to_timeline() { // 0x82615648 (INFERRED: the mode the take was played from, playback stopped)
    if (mode_ == kPlay) movie_state(kStopPlaybackReplay);
    set_mode(instant_ ? kInstantReplay : kEditTimeline);
    refresh_cursor();
}
void ReplayEditorScreen::show_hide_ui(bool shown) { ui_visible_ = shown; movie_state(shown ? kShowEditor : kHideEditor); } // 0x82615560
void ReplayEditorScreen::show_cursor(bool shown) { movie_state(shown ? kShowCursor : kHideCursor); }                      // 0x826155E8
void ReplayEditorScreen::open_popup(std::vector<std::string> options, std::string description, std::function<void(int)> chosen, bool cancelable) {
    trigger_v_ = start_v_ = end_v_ = 0.f; // a popup zeroes every velocity (OnUpdate 82610F18)
    cursor_v_ = 0.0;
    cam_a_ = cam_b_ = cam_c_ = cam_height_ = free_d_ = free_e_ = free_f_ = free_g_ = zoom_delta_ = 0.f;
    if (!popup_screen) { if (chosen) chosen(static_cast<int>(options.size()) - 1); return; } // no popup movie: the last option (Yes)
    popup_screen->description = std::move(description);
    popup_screen->options = std::move(options);
    popup_screen->cancelable = cancelable;
    popup_screen->chosen = std::move(chosen);
    popup_screen->open();
}
void ReplayEditorScreen::show_marker_limit() { // 0x82613598
    play_sound("FE sound 0x2F2CAED4"); // core_error
    open_popup({"ID_COMMON_OK"}, "ID_REPLAY_EDITOR_NO_MORE_MARKERS", nullptr, false);
}
void ReplayEditorScreen::open_help() { // 0x82613ED8: FE state 13 (replay_help)
    trigger_v_ = 0.f;
    cursor_v_ = 0.0;
    if (help_screen) { play_sound("FE sound 0xD713694E"); help_screen->open(); } // editor_help
}
void ReplayEditorScreen::enable_camera(CameraType type, bool advanced, bool overwrite, bool edit) {
    camera_edit_active_ = true; // byte_83037414
    const auto zero = [&] { cam_a_ = cam_b_ = cam_c_ = cam_height_ = free_d_ = free_e_ = free_f_ = free_g_ = zoom_delta_ = 0.f; free_height_ = 0.f; };
    if (overwrite && !edit) { // ClearSoftMarkers; a plain clip of the type; ResetToGameCam (lens 24, speed 100); EndSetup merges the cut
        clear_soft_markers();
        zero();
        if (setup_camera(type, false, false)) { reset_to_game_cam(); end_setup(); }
    }
    zero();
    if (!setup_camera(type, advanced, edit)) return;
    switch (type) {
    case CameraType::follow: set_mode(kEditOrbitCam); movie_state(advanced ? kAdvancedFollowEditMode : kFollowEditMode); break;
    case CameraType::tripod: set_mode(kEditTripodCam); movie_state(advanced ? kAdvancedTripodEditMode : kTripodEditMode); break;
    case CameraType::free: set_mode(kEditFreeCam); movie_state(advanced ? kAdvancedFreeCameraEditMode : kFreeCameraMode); break;
    case CameraType::game: set_mode(kEditGameCam); movie_state(kDefaultCameraMode); break;
    }
    movie_state(kUpdateZoom);
}
void ReplayEditorScreen::set_new_camera(bool overwrite) { // 0x82614330
    switch (selected_row()) {
    case 0: enable_camera(CameraType::follow, false, overwrite, false); break;
    case 1: enable_camera(CameraType::tripod, false, overwrite, false); break;
    case 2: enable_camera(CameraType::free, false, overwrite, false); break;
    case 3: enable_camera(CameraType::game, false, overwrite, false); break;
    case 4: enable_camera(CameraType::follow, true, overwrite, false); break;
    case 5: enable_camera(CameraType::tripod, true, overwrite, false); break;
    case 6: enable_camera(CameraType::free, true, overwrite, false); break;
    default: break;
    }
    refresh_cursor();
}
void ReplayEditorScreen::check_camera_overwrite() { // 0x82614148
    const int sel = selected_row();
    const auto cam = camera_type(take_.camera.intervals[static_cast<std::size_t>(take_.camera.at(take_.param))].selectors);
    bool overwrite = false, same = true;
    if (sel <= 3) overwrite = static_cast<int>(cam) != sel || any_soft_markers_in_clip();
    else if (sel <= 6) {
        const auto want = sel == 4 ? CameraType::follow : sel == 5 ? CameraType::tripod : CameraType::free;
        if (cam != want) { same = false; overwrite = true; }
    }
    if (marker_limit() && !same) { show_marker_limit(); return; }
    if (overwrite && (take_.camera.count() != 1 || cam != CameraType::game)) {
        open_popup({"ID_COMMON_NO", "ID_COMMON_YES"}, "ID_REPLAY_EDITOR_REPLACE_CAMERA_DESC", [this](int option) { // OverwriteCameraCallback 0x826142F8
            if (option == 1) set_new_camera(true);
            refresh_cursor();
        }, false);
        return;
    }
    set_new_camera(overwrite);
    refresh_cursor();
}

void ReplayEditorScreen::key(int k) { // ReceiveInput 0x826127B8
    if (!input_active_ || !ready_ || exiting_) return;
    if (k >= 0 && k < static_cast<int>(kKeyNames.size())) if (const auto code = keys(kKeyNames[static_cast<std::size_t>(k)])) update_input(code); // also to the movie (SetScreenInput)
    switch (mode_) {
    case kPlay:
        if (k < 3 || k > 11) return;
        if (k == 3) { return_to_timeline(); show_hide_ui(true); timeline_key(k); return; }
        if (k == 4 || k == 5 || k == 8 || k == 9) return;
        if (k == 6) { return_to_timeline(); return; }                     // RB: pause
        if (k == 7 || k == 10) { return_to_timeline(); timeline_key(k); return; }
        play_sound("FE sound 0xF61571A2"); show_hide_ui(!ui_visible_); refresh_cursor(); return; // L3 (and the rest of 3..11): show / hide (editor_l3_button, only while it plays)
    case kMoveStartEnd:
        if (k == 53) { set_mode(kEditTimeline); movie_state(kShowToggle); show_cursor(true); } // LB released
        return;
    case kInstantReplay: case kEditTimeline: timeline_key(k); return;
    case kEditOrbitCam: case kEditTripodCam: case kEditGameCam: case kEditFreeCam: case kEditSloMo:
        if (k == 0 && mode_ != kEditSloMo) { play_sound("FE sound 0xEA167A71"); open_help(); return; } // core_a_button, then the help's
        if (k == 2) { // A: commit the camera for the clip
            play_sound("FE sound 0x4D7CCC1F"); // editor_edit_commit
            if (mode_ != kEditTimeline) { set_mode(kEditTimeline); movie_state(kShowToggle); }
            camera_edit_active_ = false;
            movie_state(kMainEditMode);
            refresh_cursor();
        }
        return;
    case kEditSimpleEffects: if (skate_create) effects_key_create(k); else effects_key(k); return; // ReceiveInput case 11
    case kFrameStep:
        if (k == 5) return_to_timeline();
        else if (k == 7) cursor_v_ = 1.0;
        else if (k == 10) cursor_v_ = -1.0;
        return;
    default: return;
    }
}
void ReplayEditorScreen::timeline_key(int k) { // ProcessEditTimeLineInput 0x82612C28 (instant replay: 0x82613988)
    if (pending_orbit_edit_ && k != 46) return;
    if (k == 11) { show_hide_ui(!ui_visible_); return; }
    if (!ui_visible_) {
        if (k == 6) { set_mode(kPlay); movie_state(kStartPlaybackReplay); }
        // The editor menu 0x82614F38 is X in the edit timeline (0x82612C28 case 5) but Back in the instant replay (0x82613988
        // case 1: SetState 19, show UI, sound 0x5B9C9313; X is not handled there), in both variants; B is 0x82614E58 in both.
        // FE cues: editor_x_button 0x5B9C9313, editor_b_button 0x73920FA7 (0x82612C28).
        else if (k == (mode_ == kInstantReplay ? 1 : 5)) { movie_state(kStopPlaybackReplay); show_hide_ui(true); play_sound("FE sound 0x5B9C9313"); editor_menu(); }
        else if (k == 3) { movie_state(kStopPlaybackReplay); show_hide_ui(true); play_sound("FE sound 0x73920FA7"); quit_or_menu(); }
        return;
    }
    switch (k) {
    case 0: open_help(); return;
    case 3: play_sound("FE sound 0x73920FA7"); quit_or_menu(); return; // B (editor_b_button): Skate.Create the quit popup; stock the editor menu (the quit popup when it is empty)
    case 5: // X (editor_x_button): Skate.Create the editor menu (0x82612C28 / 0x82613988 case 5); stock TakePhoto 0x826147C8, which needs a signed-in
        play_sound("FE sound 0x5B9C9313");
        if (skate_create) editor_menu(); // saved profile (CanSaveMedia false here)
        return;
    case 6: end_orbit(); if (mode_ != kPlay) set_mode(kPlay); movie_state(kStartPlaybackReplay); return; // RB: play
    default: break;
    }
    if (mode_ == kInstantReplay) { // 0x82613988: A leaves the instant replay for the edit timeline
        if (k == 2) {
            end_orbit();
            instant_ = false;
            set_mode(kEditTimeline);
            movie_state(kMainEditMode);
            play_sound("FE sound 0xDFFAA0FE"); // editor_a_button
            marker_ = -1;
            refresh_cursor();
        } else if (k == 18 || k == 19) { // D-pad left / right, on the press: the key jumps (no markers yet, so the clip's start / end)
            end_orbit();
            play_sound(k == 18 ? "FE sound 0xD7C5D294" : "FE sound 0x6845CADE"); // editor_left_marker / editor_right_marker
            jump_key(k == 18 ? -1 : 1);
            refresh_cursor();
        }
        return;
    }
    switch (k) {
    case 2: { // A
        if (over_marker() == 2) { // on a key: jump onto it; the Camera channel edits it when A is released
            play_sound("FE sound 0xDFFAA0FE"); // editor_a_button
            const int b = marker_at_cursor();
            if (b > 0) take_.param = on_channel(take_, tab_, [&](const auto& c) { return c.start(b); });
            marker_ = 3;
            refresh_cursor();
            if (tab_ == 0) { pending_orbit_edit_ = true; return; }
            set_mode(kEditSimpleEffects); // Skate.Create, another channel: the effects panel at the key (0x82614DC8)
            movie_state(kHideToggle);
            movie_state(kEffectsMode);
            return;
        }
        if (marker_at_cursor() != -1 || take_.param <= kMarkerEdge || take_.param >= kMarkerEdgeHigh) { play_sound("FE sound 0x2F2CAED4"); return; } // buzz: core_error
        play_sound("FE sound 0xEA314C92"); // editor_edit_clip
        set_mode(kEditSimpleEffects);
        movie_state(kHideToggle); // 0x82614DC8
        movie_state(kEffectsMode);
        return;
    }
    case 4: // Y (Skate.Create): the next channel tab, 0..6 wrapping (sub_82507FC8 makes its ICE channel current), SetState 23
        if (!skate_create) return;
        play_sound("FE sound 0xC23E714F"); // core_y_button
        tab_ = tab_ == 6 ? 0 : tab_ + 1;
        movie_state(23); // kUpdateMode: mModeText = GetModeText() (OnUpdate's RefreshCursor follows on the next tick)
        return;
    case 9: show_cursor(false); set_mode(kMoveStartEnd); play_sound("FE sound 0xD7C5D294"); return; // LB: move the start / end heads (editor_left_marker)
    case 32: // D-pad up released: delete the clip / key marker (0x82613650)
        play_sound(over_marker() != 0 ? "FE sound 0xEF922B96" : "FE sound 0x2F2CAED4"); // editor_up_marker / core_error
        if (over_marker() != 0) {
            const bool clip = over_marker() == 1;
            open_popup({"ID_COMMON_NO", "ID_COMMON_YES"}, clip ? "ID_REPLAY_EDITOR_DELETE_CLIP_DESC" : "ID_REPLAY_EDITOR_DELETE_KEY_DESC",
                       [this](int option) { if (option == 1) { delete_marker(); refresh_cursor(); } }, false);
        }
        return;
    case 33: // D-pad down released: a clip marker
        if (marker_at_cursor() != -1 || take_.param <= kMarkerEdge || take_.param >= kMarkerEdgeHigh) { play_sound("FE sound 0x2F2CAED4"); return; } // core_error
        if (marker_limit()) { show_marker_limit(); return; }
        play_sound("FE sound 0x0CEBD1E8"); // editor_down_marker
        if (any_soft_markers_in_clip()) {
            open_popup({"ID_COMMON_NO", "ID_COMMON_YES"}, "ID_REPLAY_EDITOR_POPUP_CLIPMARKER",
                       [this](int option) { if (option == 1) insert_clip_marker(); refresh_cursor(); }, false); // InsertClipNearSoftKeysCallback
            return;
        }
        insert_clip_marker();
        refresh_cursor();
        return;
    case 34: play_sound("FE sound 0xD7C5D294"); jump_key(-1); refresh_cursor(); return; // D-pad left released (editor_left_marker)
    case 35: play_sound("FE sound 0x6845CADE"); jump_key(1); refresh_cursor(); return;  // D-pad right released (editor_right_marker)
    case 46: // A released: edit the key the A press jumped to
        if (!pending_orbit_edit_) return;
        pending_orbit_edit_ = false;
        switch (camera_type(take_.camera.intervals[static_cast<std::size_t>(take_.camera.at(take_.param))].selectors)) {
        case CameraType::follow: enable_camera(CameraType::follow, true, false, true); break;
        case CameraType::tripod: enable_camera(CameraType::tripod, true, false, true); break;
        case CameraType::free: enable_camera(CameraType::free, true, false, true); break;
        case CameraType::game: break;
        }
        return;
    default: return;
    }
}
void ReplayEditorScreen::effects_key(int k) { // 0x82612038 (stock)
    switch (k) {
    case 0: play_sound("FE sound 0xEA167A71"); open_help(); return; // core_a_button, then the help's
    case 2: if (selected_row() != 7 && selected_row() != 8) { play_sound("FE sound 0xEA167A71"); check_camera_overwrite(); } return; // core_a_button
    case 3:
        apply_simple_effects();
        if (mode_ != kEditTimeline) { movie_state(kShowToggle); set_mode(kEditTimeline); camera_edit_active_ = false; }
        movie_state(kMainEditMode);
        play_sound("FE sound 0x4CC8B818"); // core_b_button
        refresh_cursor();
        return;
    case 12: if (--edit_index_ < 0) edit_index_ = 8; movie_state(kRefreshEffectsMenu); play_sound("FE sound 0xFE21DBE9"); return; // 0x8250AA78, core_nav_up
    case 13: if (++edit_index_ >= 9) edit_index_ = 0; movie_state(kRefreshEffectsMenu); play_sound("FE sound 0x64259AC2"); return; // 0x8250A9C8, core_nav_down
    case 14: case 15: { // 0x8250ADF8 / 0x8250AB28: Speed -+10 (10..100), Shake cycles Off / Low / Medium / High
        const int d = k == 15 ? 1 : -1;
        if (selected_row() == 7) speed_ = std::clamp(speed_ + 10 * d, 10, 100);
        else if (selected_row() == 8) shake_ = (shake_ + d + 4) % 4;
        else return;
        play_sound(d > 0 ? "FE sound 0x1C45EA28" : "FE sound 0xB4997B49"); // core_nav_right / core_nav_left
        movie_state(kUpdateEffectValues);
        return;
    }
    default: return;
    }
}

void ReplayEditorScreen::effects_key_create(int k) { // 0x82612328 (Skate.Create)
    const auto to_timeline = [this] { // mode 6 (+ SetState 21) unless already there, SetState 9, RefreshCursor
        if (mode_ != kEditTimeline) { movie_state(kShowToggle); set_mode(kEditTimeline); camera_edit_active_ = false; }
        movie_state(kMainEditMode);
        refresh_cursor();
    };
    const auto step_tint = [](int v, int d) { // 25 * (int)((v +- 25) * 0.04 + 0.5), 0..250
        const int s = 25 * static_cast<int>(static_cast<float>(v + 25 * d) * 0.04f + 0.5f);
        return std::clamp(s, 0, 250);
    };
    switch (k) {
    case 0: play_sound("FE sound 0xEA167A71"); open_help(); return; // core_a_button, then the help's
    case 2: // A: a camera row asks about the overwrite; Speed / Shake / colour rows apply (a soft key first when the clip has some)
        if (over_marker() == 1) return;
        play_sound("FE sound 0xEA167A71"); // core_a_button
        if (selected_row() > 6) { apply_channel(any_soft_markers_in_clip()); to_timeline(); }
        else check_camera_overwrite(); // 0x82614430
        return;
    case 3: to_timeline(); play_sound("FE sound 0x4CC8B818"); return; // B: back without applying (core_b_button)
    case 5: { // X "Create Key": Speed and the colour rows (not Shake) apply with a new soft key
        const int row = selected_row();
        if (row != 8 && row > 6) { play_sound("FE sound 0x55E36C95"); apply_channel(true); to_timeline(); } // core_x_button
        return;
    }
    case 12: case 13: { // Up / Down: the tint row on the Tint tab (SetState 24 kRefreshTint), else the row (SetState 5)
        const int d = k == 13 ? 1 : -1;
        play_sound(d > 0 ? "FE sound 0x64259AC2" : "FE sound 0xFE21DBE9"); // core_nav_down / core_nav_up
        if (tab_ == 6) {
            tint_row_ += d;
            if (tint_row_ < 0) tint_row_ = 3;
            if (tint_row_ > 3) tint_row_ = 0;
            movie_state(24);
            return;
        }
        edit_index_ += d; // 0x8250A9C8 / 0x8250AA78: Camera wraps 0..6, Speed / Shake stay 0, the colour tabs go down unchecked (Up)
        if (d > 0) { if (edit_index_ >= (tab_ == 0 ? 7 : tab_ == 1 || tab_ == 2 ? 1 : 0)) edit_index_ = 0; }
        else if (tab_ == 0) { if (edit_index_ < 0) edit_index_ = 6; }
        else if ((tab_ == 1 || tab_ == 2) && edit_index_ < 0) edit_index_ = 0;
        movie_state(kRefreshEffectsMenu);
        return;
    }
    case 14: case 15: { // Left / Right: 0x8250ADF8 / 0x8250AB28, then SetState 6 (kUpdateEffectValues) either way
        const int d = k == 15 ? 1 : -1;
        if (tab_ != 0) play_sound(d > 0 ? "FE sound 0x1C45EA28" : "FE sound 0xB4997B49"); // core_nav_right / core_nav_left (the Camera tab has no value)
        switch (tab_) {
        case 1: speed_ = d > 0 ? std::min(speed_ + 10, 100) : std::max(speed_ - 10, 10); break;
        case 2: shake_ += d; if (shake_ >= 4) shake_ = 0; if (shake_ < 0) shake_ = 3; break;
        case 3: brightness_ = std::clamp(brightness_ + 20 * d, -100, 100); break;
        case 4: contrast_ = std::clamp(contrast_ + 2 * d, 10, 30); break;
        case 5: saturation_ = std::clamp(saturation_ + 10 * d, 0, 100); break;
        case 6: if (tint_row_ >= 0 && tint_row_ <= 3) tint_[static_cast<std::size_t>(tint_row_)] = step_tint(tint_[static_cast<std::size_t>(tint_row_)], d); break;
        default: break;
        }
        movie_state(kUpdateEffectValues);
        return;
    }
    default: return;
    }
}

void ReplayEditorScreen::quit_popup() { // ID_COMMON_WARNING_TITLE / ID_REPLAY_EDITOR_QUIT No / Yes, callback 0x82616798
    open_popup({"ID_COMMON_NO", "ID_COMMON_YES"}, "ID_REPLAY_EDITOR_QUIT", [this](int option) {
        if (option != 1) return;
        exiting_ = true; // Flow message 145
        if (model_.exit_editor) model_.exit_editor();
    }, true);
}
void ReplayEditorScreen::quit_or_menu() { // 0x82614E58
    if (skate_create) quit_popup();
    else editor_menu();
}
void ReplayEditorScreen::editor_menu() { // 0x82614F38 (title ID_REPLAYEDITOR_TITLE, description "#", cancellable, callback 0x82616270)
    // Option ids (dword_830672C0; labels 0x8302732C..): 1 Upload / 2 Save Replay need a signed-in saved profile (CanSaveMedia; the
    // port has none, HOST), 3 Take Photo the same; Skate.Create adds (offline) 4 Replay Mode, 5 Reset Current Channel, 6 Reset
    // Timeline; the stock editor ends with 7 Exit, or shows the quit popup when it has nothing else to offer.
    if (!skate_create) { quit_popup(); return; }
    open_popup({"ID_REPLAY_EDITOR_REPLAY_MODE", "ID_REPLAY_EDITOR_RESET_TIMELINE_CURRENT_CHANNEL", "ID_REPLAY_EDITOR_RESET_TIMELINE"}, "#",
               [this](int option) {
        switch (option) {
        case 0: // 4: the Replay Mode popup (callback 0x82615728: each pick flips its flag and posts it to the renderer)
            open_popup({"ID_REPLAY_EDITOR_REPLAY_MODE_GREENSCREEN", "ID_REPLAY_EDITOR_REPLAY_MODE_PLAYER_VISIBLE", "ID_REPLAY_EDITOR_REPLAY_MODE_SKATERS_VISIBLE"},
                       "ID_REPLAY_EDITOR_REPLAY_MODE", [this](int pick) {
                if (pick < 0 || pick > 2) return;
                auto& flag = replay_mode_[static_cast<std::size_t>(pick)];
                flag = !flag;
                static constexpr const char* kNames[3]{"green screen", "player visible", "skaters visible"};
                events.push_back(std::string("ReplayEditor: Replay Mode ") + kNames[pick] + (flag ? " on" : " off"));
            }, true);
            return;
        case 1: case 2: { // 5 / 6: confirm, No reopens the menu (0x82615F40 / 0x82615FA0), Yes resets (0x82C7F728)
            const bool all = option == 2;
            open_popup({"ID_COMMON_NO", "ID_COMMON_YES"},
                       all ? "ID_REPLAY_EDITOR_RESET_TIMELINE_CONFRIM" : "ID_REPLAY_EDITOR_RESET_TIMELINE_CURRENT_CHANNEL_CONFIRM",
                       [this, all](int yes) {
                if (yes == 0) editor_menu();
                else if (yes == 1) reset_channels(all);
            }, false);
            return;
        }
        default: return; // cancelled (-1): +168 = -1, nothing else
        }
    }, true);
}
void ReplayEditorScreen::reset_channels(bool all) { // 0x82C7F728
    // Each key of the channel is deleted (ICELITETake::Delete per key), then at parameter 0 ICELITETake::Insert(soft) and the
    // playhead goes back. INFERRED: that leaves one interval with the element defaults (the game camera on channel 0).
    const auto fresh = [&](int tab) {
        switch (tab) {
        case 0: take_.camera.reset(CameraKey{}); break;
        case 1: take_.time.reset(TimeKey{}); break;
        case 2: take_.shake.reset(ShakeKey{}); break;
        case 3: take_.brightness.reset(BrightnessKey{}); break;
        case 4: take_.contrast.reset(ContrastKey{}); break;
        case 5: take_.saturation.reset(SaturateKey{}); break;
        default: take_.tint.reset(TintKey{}); break;
        }
    };
    if (all) for (int t = 0; t <= 6; ++t) fresh(t);
    else fresh(tab_);
}

void ReplayEditorScreen::pad(const ReplayPad& p, double seconds) {
    if (!is_open()) return;
    const bool popup_open = popup_screen && popup_screen->is_open();
    const bool help_open = help_screen && help_screen->is_open();
    if (popup_open || help_open) { // the popup / help state has the pad (FE keys 2 A, 3 B, 12 / 13 up / down)
        FeScreen* top = popup_open ? static_cast<FeScreen*>(popup_screen) : static_cast<FeScreen*>(help_screen);
        const auto edge = [&](std::uint16_t bit) { return (p.buttons & bit) && !(previous_.buttons & bit); };
        if (edge(0x1000)) top->input(FeInput::select);
        if (edge(0x2000) && top->input(FeInput::back)) top->close();
        if (edge(0x0001)) top->input(FeInput::up);
        if (edge(0x0002)) top->input(FeInput::down);
        if (edge(0x0004)) top->input(FeInput::left);
        if (edge(0x0008)) top->input(FeInput::right);
        previous_ = p;
        // cInputPad::Update runs on the pad whichever state has the focus: the editor's button records follow the pad while the
        // popup / help has it, so the press that answers or closes it is not a new press for the editor on the next tick
        // (B closing the help used to open the Quit popup, A confirming Delete clip went on into the effects menu).
        tick_clock_ += seconds;
        for (int n = 0; tick_clock_ >= kTick && n < 8; ++n) { tick_clock_ -= kTick; update_buttons(p); }
        if (tick_clock_ > kTick) tick_clock_ = 0.0;
        return;
    }
    // Fixed 60 Hz FE / BE ticks (digital keys, OnUpdate's per-tick analogue state).
    tick_clock_ += seconds;
    for (int n = 0; tick_clock_ >= kTick && n < 8; ++n) { tick_clock_ -= kTick; tick(p); }
    if (tick_clock_ > kTick) tick_clock_ = 0.0;
    previous_ = p;
    if (!input_active_ || !ready_ || exiting_ || take_.length <= 0.0) return;
    // Continuous application of the per-tick (60 Hz) and per-render-frame (30 Hz) steps, so the take moves at display rate.
    // ==== bug-scan ==== the stick-driven steps are per tick: cap them at the 8 ticks the loop above runs, so a long hitch
    // (window drag, stall) cannot scrub the cursor / heads or swing an editing camera by seconds of input at once.
    // Play below advances in real time (AdvanceAnimation uses the frame's dT).
    const double input_seconds = std::min(seconds, 8.0 * kTick);
    const double ticks = input_seconds / kTick, frames = input_seconds * kRenderRate;
    if ((mode_ == kInstantReplay || mode_ == kEditTimeline) && cursor_v_ != 0.0) { move_cursor(cursor_v_ * ticks); refresh_cursor(); }
    if (mode_ == kMoveStartEnd) {
        if (start_v_ != 0.f) { // MoveStartHeadFrame 0x82509D68: start <= end - 0.1, the playhead follows
            take_.start_head = std::clamp(std::min(take_.start_head + start_v_ * ticks, take_.end_head - 0.1), 0.0, 1.0);
            take_.param = take_.start_head;
            movie_state(kMoveStartMarker);
        } else if (end_v_ != 0.f) { // MoveEndHeadFrame 0x82509E78: end >= start + 0.1
            take_.end_head = std::clamp(std::max(take_.end_head + end_v_ * ticks, take_.start_head + 0.1), 0.0, 1.0);
            take_.param = take_.end_head;
            movie_state(kMoveEndMarker);
        }
        refresh_cursor();
    }
    if (zoom_delta_ != 0.f && mode_ >= kEditOrbitCam && mode_ <= kEditFreeCam) { zoom(static_cast<float>(zoom_delta_ * ticks)); movie_state(kUpdateZoom); }
    update_cameras(frames);
    if (mode_ == kPlay) { // ICELITEAuthor::AdvanceAnimation 0x82C85950: param += mSimTime / Length * dT, mSimTime = clamp(TIME_SCALE * 0.01, 0.01, 1)
        const float sim = std::clamp(take_.time.value(take_.param).scale * 0.01f, 0.01f, 1.f);
        take_.param = std::min(take_.param + sim / take_.length * seconds, take_.end_head);
        refresh_cursor();
        const auto frame = [&](double q) { return static_cast<int>(q * take_.length * 30.0 + 0.0005); };
        if (frame(take_.param) >= frame(take_.end_head)) { camera_edit_active_ = false; return_to_timeline(); } // OnUpdate mode 1
    }
}

void ReplayEditorScreen::hold_buttons(const ReplayPad& p) {
    // cInputPad's button records are global (0x82966F30), not per FE state: a button already down when state 12 is pushed (Back,
    // or A on the Start hub row) has no new press edge in the editor; it only reports its release.
    const auto v = button_levels(p);
    for (int b = 0; b < kButtons; ++b) {
        const auto i = static_cast<std::size_t>(b);
        if (v[i] > 0.5f) { held_[i] = true; debounce_[i] = 3; repeat_counter_[i] = 24; }
    }
    if (p.buttons != 0) {
        char text[64];
        std::snprintf(text, sizeof text, "ReplayEditor: buttons 0x%04X already down at open (no press edge)", static_cast<unsigned>(p.buttons));
        events.push_back(text);
    }
    previous_ = p;
}

ReplayEditorScreen::ButtonEdges ReplayEditorScreen::update_buttons(const ReplayPad& p) {
    // cInputPad::Update 0x82966F30 per button record.
    const auto l = stick(p.lx, p.ly), r = stick(p.rx, p.ry);
    ButtonEdges e;
    auto& v = e.value;
    const auto bit = [&](std::uint16_t b) { return (p.buttons & b) ? 1.f : 0.f; };
    v[DUp] = bit(0x0001); v[DDown] = bit(0x0002); v[DLeft] = bit(0x0004); v[DRight] = bit(0x0008);
    v[Start] = bit(0x0010); v[Back] = bit(0x0020); v[LStick] = bit(0x0040); v[RStick] = bit(0x0080);
    v[LB] = bit(0x0100); v[RB] = bit(0x0200); v[A] = bit(0x1000); v[B] = bit(0x2000); v[X] = bit(0x4000); v[Y] = bit(0x8000);
    v[LT] = p.left_trigger / 255.f; v[RT] = p.right_trigger / 255.f;
    v[LSR] = std::max(0.f, l[0]); v[LSL] = std::max(0.f, -l[0]); v[LSU] = std::max(0.f, l[1]); v[LSD] = std::max(0.f, -l[1]);
    v[RSR] = std::max(0.f, r[0]); v[RSL] = std::max(0.f, -r[0]); v[RSU] = std::max(0.f, r[1]); v[RSD] = std::max(0.f, -r[1]);
    auto& pressed = e.pressed;
    auto& released = e.released;
    auto& repeat = e.repeat;
    for (int b = 0; b < kButtons; ++b) {
        const auto i = static_cast<std::size_t>(b);
        const bool now = v[i] > 0.5f;
        if (debounce_[i] < 3) ++debounce_[i];
        else if (now != held_[i]) { held_[i] = now; pressed[i] = now; released[i] = !now; debounce_[i] = 0; }
        if (held_[i]) {
            if (repeat_counter_[i] == 0) { repeat[i] = true; repeat_counter_[i] = 24; }
            else if (--repeat_counter_[i] == 0) { repeat[i] = true; repeat_counter_[i] = 12; }
        } else repeat_counter_[i] = 0;
    }
    return e;
}

void ReplayEditorScreen::tick(const ReplayPad& p) {
    // cInputPad::Update 0x82966F30 per button record + the Apt key commands (FrontEndManager poll 0x825DFDC8).
    const auto l = stick(p.lx, p.ly), r = stick(p.rx, p.ry);
    const auto edges = update_buttons(p);
    const auto& pressed = edges.pressed;
    const auto& released = edges.released;
    const auto& repeat = edges.repeat;
    const auto& v = edges.value;
    std::array<bool, 56> fire{};
    const std::array<int, 12> press_of{Start, Back, A, B, Y, X, RB, RT, RStick, LB, LT, LStick};
    for (std::size_t k = 0; k < 12; ++k) fire[k] = pressed[static_cast<std::size_t>(press_of[k])];
    const std::array<int, 4> dpad{DUp, DDown, DLeft, DRight}, ls{LSU, LSD, LSL, LSR}, rs{RSU, RSD, RSL, RSR};
    for (std::size_t d = 0; d < 4; ++d) {
        const auto dp = static_cast<std::size_t>(dpad[d]), lsd = static_cast<std::size_t>(ls[d]), rsd = static_cast<std::size_t>(rs[d]);
        fire[12 + d] = repeat[lsd] || repeat[dp];
        fire[16 + d] = repeat[dp];
        fire[20 + d] = repeat[rsd];
        fire[24 + d] = repeat[lsd];
        fire[28 + d] = released[lsd] || released[dp];
        fire[32 + d] = released[dp];
        fire[36 + d] = released[lsd];
        fire[40 + d] = released[rsd];
    }
    for (std::size_t k = 0; k < 12; ++k) fire[44 + k] = released[static_cast<std::size_t>(press_of[k])];
    for (int k = 0; k < 56; ++k) if (fire[static_cast<std::size_t>(k)]) key(k);

    // OnUpdate 0x82610F18 (the analogue part).
    if (!input_active_ || !ready_ || exiting_ || pending_orbit_edit_) return;
    if ((popup_screen && popup_screen->is_open()) || (help_screen && help_screen->is_open())) return;
    const bool dpu = v[DUp] > 0.5f, dpd = v[DDown] > 0.5f, dpl = v[DLeft] > 0.5f, dpr = v[DRight] > 0.5f; // cInput::GetState 74..77
    const auto clamp = [](float x, float lim) { return std::clamp(x, -lim, lim); };
    switch (mode_) {
    case kPlay: camera_edit_active_ = false; refresh_cursor(); break;
    case kMoveStartEnd:
        start_v_ = smooth_scrub(start_v_, l[0] * 0.005f);
        end_v_ = start_v_ != 0.f ? 0.f : smooth_scrub(end_v_, r[0] * 0.005f);
        break;
    case kInstantReplay:
    case kEditTimeline: {
        camera_edit_active_ = mode_ == kInstantReplay;
        trigger_v_ = smooth_scrub(trigger_v_, (v[RT] - v[LT]) * 0.005f);
        cursor_v_ = trigger_v_;
        if (mode_ == kInstantReplay) { // the one-shot follow camera of the instant replay (sticks while not scrubbing)
            const bool input = l[1] != 0.f || r[0] != 0.f || r[1] != 0.f || dpu || dpd || dpl || dpr;
            const bool in_range = take_.param > kMarkerEdge && take_.param < kMarkerEdgeHigh;
            if (trigger_v_ == 0.f && in_range && input && !orbit_active_) {
                orbit_active_ = true;
                cam_a_ = cam_b_ = cam_c_ = cam_height_ = 0.f;
                if (!setup_camera(CameraType::follow, false, false)) orbit_active_ = false;
            } else if (trigger_v_ != 0.f && orbit_active_) { orbit_active_ = false; end_setup(); }
            if (orbit_active_) {
                cam_a_ = clamp(r[0] * 2.5f, 3.f); cam_b_ = clamp(r[1] * 2.5f, 3.f); cam_c_ = -clamp(l[1], 0.2f);
                cam_height_ = dpu ? 0.01f : dpd ? -0.01f : 0.f;
            }
        }
        refresh_cursor();
        break;
    }
    case kEditOrbitCam:
    case kEditTripodCam: { // 82610C08 / inline: degrees per render frame, metres per frame
        const bool gate = mode_ == kEditTripodCam || (take_.param > kMarkerEdge && take_.param < kMarkerEdgeHigh);
        cam_a_ = gate ? clamp(r[0] * 2.5f, 3.f) : 0.f;
        cam_b_ = gate ? clamp(r[1] * 2.5f, 3.f) : 0.f;
        cam_c_ = gate ? -clamp(l[1], 0.2f) : 0.f;
        cam_height_ = dpu ? 0.01f : dpd ? -0.01f : 0.f;
        zoom_delta_ = dpr ? 0.5f : dpl ? -0.5f : 0.f;
        break;
    }
    case kEditGameCam: zoom_delta_ = dpr ? 0.5f : dpl ? -0.5f : 0.f; cam_height_ = 0.f; break;
    case kEditFreeCam: {
        free_g_ = clamp(r[1] * 2.5f, 0.8f) * 2.f;
        free_f_ = clamp(r[0] * 2.5f, 0.8f) * 2.f;
        free_e_ = clamp(l[1], 0.2f);
        free_d_ = clamp(l[0], 0.2f);
        zoom_delta_ = dpr ? 0.5f : dpl ? -0.5f : 0.f;
        free_height_ = clamp(free_height_ + (dpu ? 0.015f : dpd ? -0.015f : 0.f), 0.2f);
        cam_height_ = free_height_;
        free_height_ *= 0.6f;
        break;
    }
    case kEditSloMo: { // SimUpdate 825071B8 case 12: TIME_SCALE +-1 % per tick, 3..100
        const int d = l[1] >= 0.2f ? 1 : l[1] <= -0.2f ? -1 : 0;
        const auto& in = take_.time.intervals[static_cast<std::size_t>(take_.time.at(take_.param))];
        const float now = take_.time.keys[static_cast<std::size_t>(in.key0)].scale + static_cast<float>(d);
        if (now > 2.f && now <= 100.f) take_.time.keys[static_cast<std::size_t>(in.key0)].scale = take_.time.keys[static_cast<std::size_t>(in.key1)].scale = now;
        break;
    }
    case kFrameStep: { // GetFrameDelta 0x82C7EF20: half a 30 fps frame per step
        if (cursor_v_ != 0.0) { move_cursor((cursor_v_ < 0.0 ? -0.5 : 0.5) / (take_.length * 30.0)); cursor_v_ = 0.0; refresh_cursor(); }
        break;
    }
    default: break;
    }
}

void ReplayEditorScreen::update(double seconds) {
    RetailScreen::update(seconds);
    if (popup_screen && popup_screen->is_open()) popup_screen->update(seconds);
    if (help_screen && help_screen->is_open()) help_screen->update(seconds);
    // No head-position states here: the movie places mReplayIn / mReplayOut at GetCursorOffset() = GetPlayheadPosition() x 817
    // (it ignores its argument), so kMoveStartMarker / kMoveEndMarker are only right while the playhead sits on the head.
    // TU3 sends them only straight after MoveStart/EndHeadFrame (OnUpdate 0x82610F18: states 1000 / 1001), as pad() does.
}

void ReplayEditorScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    RetailScreen::render(v, b); // the timeline bands and markers are drawn inside it, at mCustomRender (custom_control)
    if (help_screen && help_screen->is_open()) help_screen->render(v, b);
    if (popup_screen && popup_screen->is_open()) popup_screen->render(v, b);
}

bool ReplayEditorScreen::custom_control(std::string_view type, const CustomControlDraw& d) const {
    // mCustomRender (root depth 1, stage (228.5, 53)) sets `_type = 'CustomTimeline'` in its load event; CustomControlRender
    // 0x825D4828 sends that type to 0x82509B80: DrawHardCuts 0x82508E08 then DrawMarkers 0x82509298, both in the control's
    // local units (x = parameter x 817), when the take is live and BE+0x23C (UI shown) is set; the markers also need BE+0x23D
    // (show markers). Drawn in the control's slot of the display list, so mReplay (depth 3: the In / Out heads, playhead,
    // bottom line and ticks) covers the bands and markers, as in TU3.
    if (type != "CustomTimeline") return false;
    if (!ui_visible_ || take_.length <= 0.0) return true;
    const auto quad = [&](float x0, float y0, float x1, float y1, const std::array<float, 4>& c, std::uint32_t tex) {
        const auto first = static_cast<std::uint32_t>(d.vertices.size());
        const auto put = [&](float x, float y, float u, float w) {
            render::UiVertex vert;
            d.place(x, y, vert);
            vert.uv[0] = u; vert.uv[1] = w;
            for (int k = 0; k < 4; ++k) vert.colour[k] = c[static_cast<std::size_t>(k)];
            vert.texture = tex;
            d.vertices.push_back(vert);
        };
        put(x0, y0, 0, 0); put(x1, y0, 1, 0); put(x1, y1, 1, 1);
        put(x0, y0, 0, 0); put(x1, y1, 1, 1); put(x0, y1, 0, 1);
        d.batches.push_back({first, 6, false});
    };
    // Both draw the CURRENT channel's intervals (sub_82C7F3D8 / sub_82C7F4B0); the camera colours only on tab 0 (BE+620), the
    // other Skate.Create tabs draw white bands (r = g = b = 1.0, DrawHardCuts 0x82508E08: `v14 = tab == 0`).
    const int over = marker_at_cursor(); // sub_825084C8: -1 when the playhead is not on a marker
    on_channel(take_, tab_, [&](const auto& c) {
        const int current = c.at(take_.param);
        constexpr std::uint32_t untextured = 0xFFFFFFFFu; // the Apt renderer's solid fill (apt_renderer.cpp)
        for (int i = 0; i < c.count(); ++i) { // DrawHardCuts: clip bands, camera tab colours, dim / lit
            const double lo = std::max(c.start(i), take_.start_head), hi = std::min(c.end(i), take_.end_head);
            if (hi <= lo) continue;
            // Lit (0.85, else 0.65): the clip holding the playhead, only while the playhead is off every marker and the editor
            // is not in the instant replay (mode 5): `over == -1 && s >= curS && e <= curE && BE+0x30 != 5`.
            const bool lit = over == -1 && i == current && mode_ != kInstantReplay;
            std::array<float, 4> col{1.f, 1.f, 1.f, lit ? 0.85f : 0.65f};
            if (tab_ == 0) {
                switch (camera_type(take_.camera.intervals[static_cast<std::size_t>(i)].selectors)) {
                case CameraType::follow: col = lit ? std::array<float, 4>{0.74f, 0.74f, 0.19f, 0.85f} : std::array<float, 4>{0.41f, 0.41f, 0.19f, 0.65f}; break;
                case CameraType::tripod: col = lit ? std::array<float, 4>{0.29f, 0.54f, 0.65f, 0.85f} : std::array<float, 4>{0.12f, 0.28f, 0.36f, 0.65f}; break;
                case CameraType::free: col = lit ? std::array<float, 4>{0.52f, 0.72f, 0.36f, 0.85f} : std::array<float, 4>{0.27f, 0.40f, 0.15f, 0.65f}; break;
                case CameraType::game: col = lit ? std::array<float, 4>{0.53f, 0.53f, 0.53f, 0.85f} : std::array<float, 4>{0.30f, 0.30f, 0.35f, 0.65f}; break;
                }
            }
            col[3] *= d.alpha; // ColourScale.a (EnableTimeline sets mCustomRender._alpha 0 in the effects menu)
            if (col[3] > 0.f) quad(static_cast<float>(lo * 817.0), 3.f, static_cast<float>(hi * 817.0), 30.f, col, untextured);
        }
        if (marker_textures && show_markers_) { // DrawMarkers: white (ONES), not scaled by ColourScale (the renderer skips alpha 0)
            const bool editing = mode_ >= kEditOrbitCam && mode_ <= kEditFreeCam;
            for (int i = 1; i < c.count(); ++i) {
                if (editing && i == over) continue; // the marker being edited is not drawn
                const bool clip = c.hard_cut_after(i - 1), glow = i == over;
                const auto* t = marker_textures(clip ? (glow ? "replay:marker_glow" : "replay:marker_default") : (glow ? "replay:key_glow" : "replay:key_default"));
                if (!t) continue;
                // Quad (x - 6.5, 0) (x + 6.5, 0) (x + 6.5, 51) (x - 6.5, 51) with the UVs (0, 0) (1, 0) (1, 1) (0, 1) of 0x8309A770
                // (static initialiser 0x82F72488).
                const float x = static_cast<float>(c.start(i) * 817.0) - 0.5f;
                quad(x - 6.5f, 0.f, x + 6.5f, 51.f, {1.f, 1.f, 1.f, 1.f}, t->slot);
            }
        }
    });
    return true;
}

std::optional<AptValue> ReplayEditorScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Game" && method == "IsDemo") return AptValue::of(false);
    if (object != "FEReplayMenu") return std::nullopt;
    const double len = take_.length;
    const auto frames = [&](double p) { return static_cast<int>(len * p * 30.0 + 0.0005); }; // 30 fps editor frames
    if (method == "GetCursorPosition") return AptValue::of(frames(take_.param));
    if (method == "GetPlayheadPosition") return AptValue::of(take_.param);
    if (method == "GetFrameCount") return AptValue::of(frames(1.0));
    if (method == "GetStartHeadPosition") return AptValue::of(frames(take_.start_head));
    if (method == "GetEndHeadPosition") return AptValue::of(frames(take_.end_head));
    if (method == "GetEditIndex") return AptValue::of(edit_index_);
    if (method == "GetSimpleSpeedSetting") return AptValue::of(speed_);
    if (method == "IsFilmDLCInstalled") return AptValue::of(false); // the "filmpack" unlockable (GetMaxPhotos 0x8250B340)
    if (method == "GetWaterMarkStatus") return AptValue::of(2);     // Enter 0x82508078: logo_watermark_pro
    if (method == "GetShakeCamType") return AptValue::of(shake_);
    if (method == "GetCameraZoomString") { // FormatString("ID_REPLAYEDITOR_ZOOM", element value) (825ADE90)
        const float lens = edit_key_value().lens;
        char buf[16];
        std::snprintf(buf, sizeof buf, lens == std::floor(lens) ? "%.0f" : "%.1f", lens);
        const std::string s = buf;
        const std::u16string values[] = {std::u16string(s.begin(), s.end())};
        return text(u"#" + format_custom(localize ? localize("ID_REPLAYEDITOR_ZOOM") : std::u16string(u"{0}"), values));
    }
    if (method == "CanDisplayShowHide") return AptValue::of(mode_ == kPlay || mode_ == kInstantReplay || mode_ == kEditTimeline);
    if (method == "GetCurrentCameraEditIndex") return AptValue::of(camera_edit_index());
    if (method == "GetEncodedLength") {
        const auto seconds = std::to_string(footage_seconds());
        const std::u16string values[] = {std::u16string(seconds.begin(), seconds.end())};
        return text(u"#" + format_custom(localize ? localize("ID_REPLAY_EDITOR_LENGTH") : std::u16string(u"{0}"), values));
    }
    if (method == "IsEncodedLengthValid") return AptValue::of(footage_seconds() <= 60);
    if (method == "IsInstantReplayMode") return AptValue::of(instant_);
    if (method == "UpdateReplayEditorReady") { ready_ = true; return AptValue{}; }
    if (method == "Ready") { if (ready_) input_active_ = true; return AptValue{}; }
    if (method == "RefreshCursor") { refresh_cursor(); return AptValue{}; }
    if (method == "CanSaveMedia") return AptValue::of(false); // HOST: no signed-in saved profile for photos / saved replays / upload
    if (method == "GetHelpMode") return AptValue::of(help_mode_value());
    // ==== replay-camera-menu ==== the channel natives (ReplayMenuCmdTranslator::Initialize 0x825AD800) that replay_editor3 reads
    if (method == "GetMode") return AptValue::of(tab_);                                  // 0x825AE470: BE+620
    if (method == "GetModeText") {                                                      // 0x825AE3A0: the key (the text field localises it)
        static constexpr const char* kText[7]{"ID_REPLAYEDITOR_CHANNEL_CAMERA", "ID_REPLAYEDITOR_CHANNEL_SPEED", "ID_REPLAYEDITOR_CHANNEL_SHAKE",
                                              "ID_REPLAYEDITOR_CHANNEL_BRIGHTNESS", "ID_REPLAYEDITOR_CHANNEL_CONTRAST", "ID_REPLAYEDITOR_CHANNEL_SATURATE",
                                              "ID_REPLAYEDITOR_CHANNEL_TINT"};
        return AptValue::of(std::string(tab_ >= 0 && tab_ <= 6 ? kText[tab_] : (tab_ < 10 ? kText[6] : "#N/A")));
    }
    if (method == "GetModeValue") return AptValue::of(tab_ == 3 ? brightness_ : tab_ == 4 ? contrast_ : tab_ == 5 ? saturation_ : -1); // 0x825AE070
    if (method == "GetModeSliderValue") // 0x825AE0B8 (C integer division)
        return AptValue::of(tab_ == 3 ? brightness_ / 20 + 5 : tab_ == 4 ? (contrast_ - 10) / 2 : tab_ == 5 ? saturation_ / 10 : 2);
    if (method == "GetCurrentTint") return AptValue::of(tint_row_); // 0x825AE120: BE+640
    if (method == "GetCurrentTintValue") return AptValue::of(tint_row_ >= 0 && tint_row_ <= 3 ? tint_[static_cast<std::size_t>(tint_row_)] : -1); // 0x825AE138
    const auto snap = [](int& v) { v = 25 * static_cast<int>(static_cast<float>(v) * 0.04f + 0.5f); return v / 25; }; // stores the snapped value
    if (method == "GetCurrentSliderTintValue") // 0x825AE190 -> 0x8250B0B8
        return AptValue::of(tint_row_ >= 0 && tint_row_ <= 3 ? snap(tint_[static_cast<std::size_t>(tint_row_)]) : -1);
    if (method == "GetRedTintValue") return AptValue::of(snap(tint_[0]));   // 0x825AE1C0
    if (method == "GetGreenTintValue") return AptValue::of(snap(tint_[1])); // 0x825AE238
    if (method == "GetBlueTintValue") return AptValue::of(snap(tint_[2]));  // 0x825AE2B0
    if (method == "GetAlphaTintValue") return AptValue::of(snap(tint_[3])); // 0x825AE328
    if (method == "IsOverMarker") return AptValue::of(over_marker() != 0);
    if (method == "AnySoftMarkersInClip") return AptValue::of(any_soft_markers_in_clip());
    (void)args;
    return std::nullopt;
}

int ReplayEditorScreen::help_mode_value() const { // 0x82613FE8 -> replay_help kInstantReplayMode 0 .. kAdvancedFreeCameraEditMode 9
    const int sel = selected_row();
    switch (mode_) {
    case kEditTimeline: return 1;
    case kEditOrbitCam: return sel == 4 ? 7 : 3;
    case kEditTripodCam: return sel == 5 ? 8 : 5;
    case kEditGameCam: return 4;
    case kEditFreeCam: return sel == 6 ? 9 : 6;
    case kEditSimpleEffects: return 2;
    default: return 0;
    }
}

// ---------------------------------------------------------------- replay_help (FE state 13)
// replay_help's constructor reads mMode = FEReplayMenu.GetHelpMode() once, and its Destroy deletes the class: the movie
// is loaded per open (ScreenManager OpenScreen / DestroyScreen), so each open shows the current mode's pages.
ReplayHelpScreen::ReplayHelpScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "ReplayHelp", {"FEReplayMenu"}) {
    rebuild_each_open_ = true;
}
bool ReplayHelpScreen::on_input(FeInput in) {
    if (in == FeInput::back) { play_sound("FE sound 0x4CC8B818"); return true; } // B: back to the editor (0x82616B40; core_b_button)
    // A: the movie has no UpdateInput (ScreenManager.UpdateInput would find nothing); its only way to NextHelpPage is
    // SetState(0) (replay_help.apt 0x19B4), so the native state sends SetScreenState(0) (0x82616B40); the movie plays that sound.
    if (in == FeInput::select) set_state(0);
    return false;
}
std::optional<AptValue> ReplayHelpScreen::native(std::string_view object, std::string_view method, std::span<const AptValue>) {
    if (object == "FEReplayMenu" && method == "GetHelpMode") return AptValue::of(help_mode ? help_mode() : 0);
    return std::nullopt;
}

} // namespace skate3::assets
