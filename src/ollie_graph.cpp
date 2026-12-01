#include "skate3/ollie_graph.hpp"
#include "skate3/io/long_path.hpp"
#include <bit>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace skate3::research {
namespace {
float bits(const std::string& hex) { return std::bit_cast<float>(static_cast<std::uint32_t>(std::stoul(hex, nullptr, 16))); }
float fsel(float a, float b, float c) { return a >= 0.f ? b : c; }
std::optional<float> scalar(const std::vector<AnimationAttribute>& attributes, std::string_view name) {
    const auto key = encode_attribute_name(name);
    std::optional<float> value;
    for (const auto& a : attributes) if (a.name == key && a.kind == 0) value = std::bit_cast<float>(a.payload[0]);
    return value;
}
bool present(const std::vector<AnimationAttribute>& attributes, std::string_view name) {
    const auto key = encode_attribute_name(name);
    for (const auto& a : attributes) if (a.name == key) return true;
    return false;
}
}

HeightResult height_op(const HeightNode& n, const std::map<std::string, float>& intents, std::optional<float> from_value,
                       const TrickHeightSettings& s) {
    const auto intent = [&](const char* k) -> std::optional<float> { const auto i = intents.find(k); return i == intents.end() ? std::nullopt : std::optional<float>(i->second); };
    const float gesture = intent("GestureSpeed").value_or(0.f);   // 8258EDF0, default 0.0
    float height;
    if (n.set_to_value) height = *n.set_to_value;                    // node +68 -> +72
    else if (const auto t = intent("TrickHeight")) height = *t;      // second intent lookup
    else {
        height = from_value.value_or(0.f);                           // vtable+96 attribute lookup
        if (s.shape_by_gesture) {                                     // +1636
            if (s.gesture_is_upper_bound) {                           // +1884
                const float g = fsel(-gesture, 0.f, gesture);         // 82BAF01C fneg/fsel
                height = fsel(height - g, g, height);                 // 82BAF024/28
            } else height = gesture;
        }
    }
    const float override_value = n.manual ? gesture * 0.27f          // .rdata 820DD4C4
                               : n.grind ? gesture                    // fmr (no multiply)
                               : gesture * 0.2f;                      // .rdata 82099280
    return {height, override_value};
}

JumpAttributes finalize_jump(const std::vector<AnimationAttribute>& attributes, std::optional<float> height_override,
                             bool allow_height_override, const TrickHeightSettings& s, bool hippy_jumping) {
    JumpAttributes j;
    j.jump = present(attributes, "jump");                             // 82BDB7E4 (830C0AEC)
    j.prepare_jump = present(attributes, "PrepareJump");
    const auto trick = scalar(attributes, "TrickHeight");
    const float minimum = scalar(attributes, "MinJump").value_or(0.f);
    const float trick_height = trick.value_or(0.f);
    if (j.jump) {
        // 82BDC4FC..82BDC530: fcmpu/bgt and fcmpu/blt, so unordered selects MinJump.
        j.jump_strength = s.select_jump_extremes && !(trick_height > s.low_jump_threshold) ? minimum
                        : s.select_jump_extremes && !(trick_height < s.high_jump_threshold) ? 1.f : trick_height;
    }
    if (trick && allow_height_override && height_override && *height_override - j.jump_strength >= 0.f)
        j.jump_strength = *height_override;
    if (hippy_jumping) j.jump_strength = trick_height; // suffix: extra.flags2480 & 0x1000 -> the hippy jump strength
    return j;
}

JumpAttributes process_jump_attributes(const std::vector<AnimationAttribute>& attributes, std::optional<float>& height_override,
                                       const TrickHeightSettings& s, bool hippy_jumping) {
    const auto override_name = encode_attribute_name("JumpHeightOverride");
    for (const auto& a : attributes)
        if (a.name == override_name) height_override = std::bit_cast<float>(a.payload[0]);
    const JumpAttributes j = finalize_jump(attributes, height_override, s.allow_height_override, s, hippy_jumping);
    if (!(present(attributes, "TrickHeight") && s.allow_height_override)) height_override.reset();
    return j;
}

TrickHeightSettings trick_height_settings(const AnimMotionLayout& w) {
    const auto byte = [&](unsigned off) { return ((w.at(off / 4) >> (24 - 8 * (off % 4))) & 0xFFu) != 0; };
    const auto word = [&](unsigned off) { return std::bit_cast<float>(w.at(off / 4)); };
    return {byte(1636), byte(1884), byte(1876), word(1872), word(1880), false};
}

ClipLibrary ClipLibrary::read(const std::string& path) {
    skate3::io::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot read clip library " + path);
    std::string line;
    if (!std::getline(in, line) || line != "S3CLIPS1") throw std::runtime_error("Bad clip library header");
    ClipLibrary lib;
    ClipRecord* current = nullptr;
    while (std::getline(in, line)) {
        std::istringstream w(line); std::string kind; w >> kind;
        if (kind == "TREE") {
            std::string type; PhaseBlendRecord b; std::size_t n; w >> type >> b.name >> b.parameter >> n;
            if (type != "PHASEBLEND") throw std::runtime_error("Unsupported tree " + type);
            b.children.resize(n); for (auto& c : b.children) w >> c;
            lib.blends[b.name] = b;
        } else if (kind == "CLIP") {
            ClipRecord c; std::string fps, frames, base, flags; std::size_t n;
            w >> c.name >> fps >> frames >> base >> flags >> n;
            c.fps = bits(fps); c.frames = bits(frames); c.base_speed = bits(base); c.flags = static_cast<std::uint32_t>(std::stoul(flags, nullptr, 16));
            current = &(lib.clips[c.name] = c);
        } else if (kind == "ATTR") {
            if (!current) throw std::runtime_error("Attribute before clip");
            std::string name, begin, end; unsigned k; std::size_t n;
            w >> name >> k >> begin >> end >> n;
            ClipAttribute a; a.name = encode_attribute_name(name); a.kind = static_cast<std::uint8_t>(k); a.begin = bits(begin); a.end = bits(end);
            a.payload.resize(n); for (auto& x : a.payload) { std::string h; w >> h; x = static_cast<std::uint32_t>(std::stoul(h, nullptr, 16)); }
            current->attributes.push_back(a);
        } else if (!kind.empty()) throw std::runtime_error("Bad clip library record " + kind);
    }
    return lib;
}

OllieRunner::OllieRunner(const ClipLibrary& library, TrickHeightSettings settings) : library_(library), settings_(settings) {}

const ClipRecord& OllieRunner::select(const std::string& tree) const {
    std::string name = tree;
    for (unsigned depth = 0; depth < 8; ++depth) {
        if (const auto c = library_.clips.find(name); c != library_.clips.end()) return c->second;
        const auto b = library_.blends.find(name);
        if (b == library_.blends.end() || b->second.children.empty()) throw std::runtime_error("Missing animation " + name);
        // PROVISIONAL: TRICKHEIGHT selects the low (first) or high (last) child;
        // TILT_X selects the middle (untilted) child. Blending is not ported.
        const auto& ch = b->second.children;
        if (b->second.parameter == "TILT_X") name = ch[ch.size() / 2];
        else name = height_.height >= 0.5f ? ch.back() : ch.front();
    }
    throw std::runtime_error("Animation tree too deep: " + tree);
}

void OllieRunner::start(const std::map<std::string, float>& intents, float antic_strength) {
    // Ollie.Takeoff.FromAntic: PlayAnimation B_OLLIE_G; SetTrickHeight from AnticStrength.
    HeightNode node; node.from = encode_attribute_name("AnticStrength");
    height_ = height_op(node, intents, antic_strength, settings_);
    clip_ = &select("B_OLLIE_G");
    clock_ = ClipClock::from_clip(clip_->frames, clip_->fps, clip_->base_speed, clip_->flags);
    state_ = "Takeoff.FromAntic";
}

JumpAttributes OllieRunner::tick(float dt) {
    if (!clip_) return {};
    clock_.previous_time = clock_.time; clock_.loops_since_evaluation = 0; // commit before advancing (host order)
    add_time(clock_, dt);
    // WillExpire InTime=0.05: Takeoff -> LeftGround (B_OLLIE_A, sequence).
    if (state_ == "Takeoff.FromAntic" && clock_.length - clock_.time < 0.05f) {
        clip_ = &select("B_OLLIE_A");
        clock_ = ClipClock::from_clip(clip_->frames, clip_->fps, clip_->base_speed, clip_->flags);
        state_ = "LeftGround";
    } else if (state_ == "LeftGround" && clock_.length - clock_.time < 0.05f) state_ = "InAir";
    // PROVISIONAL mask: currently active timed attributes (status 5) plus untimed;
    // the mask 82BDA0D0 passes to 82D25E30 is not yet confirmed.
    auto attributes = clip_attributes(clock_, clip_->attributes, 0x05);
    // SetTrickHeight rename="TrickHeight" (graph-created attribute) and the
    // authored MinJump (MIN_JUMP 0.0) accompany the trick.
    AnimationAttribute th; th.name = encode_attribute_name("TrickHeight"); th.kind = 0; th.status = 4; th.payload[0] = std::bit_cast<std::uint32_t>(height_.height);
    attributes.push_back(th);
    if (state_ == "Takeoff.FromAntic") { AnimationAttribute pj; pj.name = encode_attribute_name("PrepareJump"); pj.status = 4; attributes.push_back(pj); }
    return finalize_jump(attributes, height_.jump_height_override, settings_.allow_height_override, settings_);
}
}
