// ActionScript 2 runtime for the retail front-end movies. Each movie's frame scripts, clip
// events and __Packages class code run as authored; only objects the movies do not define
// themselves (ScreenManager, Game, Audio, FEChallengeMap, ...) come from the native host.
// Opcode operand layouts follow the native parser (_parseStream 0x829F6BC8, see
// tools/inspect_apt.py); semantics are Flash Player's AS2 rules.
#include "skate3/assets/apt_script.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <stdexcept>

namespace skate3::assets {
namespace {

constexpr double nan_value = std::numeric_limits<double>::quiet_NaN();
constexpr unsigned max_call_depth = 96;
constexpr unsigned max_steps = 2'000'000;

std::string utf8(const std::u16string& s) {
    std::string out;
    out.reserve(s.size());
    for (char16_t c : s) {
        if (c < 0x80) out.push_back(static_cast<char>(c));
        else if (c < 0x800) { out.push_back(static_cast<char>(0xc0 | (c >> 6))); out.push_back(static_cast<char>(0x80 | (c & 0x3f))); }
        else { out.push_back(static_cast<char>(0xe0 | (c >> 12))); out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3f))); out.push_back(static_cast<char>(0x80 | (c & 0x3f))); }
    }
    return out;
}

std::u16string utf16(std::string_view s) {
    std::u16string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { out.push_back(c); ++i; }
        else if ((c & 0xe0) == 0xc0 && i + 1 < s.size()) { out.push_back(static_cast<char16_t>(((c & 0x1f) << 6) | (s[i + 1] & 0x3f))); i += 2; }
        else if ((c & 0xf0) == 0xe0 && i + 2 < s.size()) {
            out.push_back(static_cast<char16_t>(((c & 0x0f) << 12) | ((s[i + 1] & 0x3f) << 6) | (s[i + 2] & 0x3f)));
            i += 3;
        } else { out.push_back(c); ++i; }
    }
    return out;
}

bool is_index(const std::string& s, std::size_t& out) {
    if (s.empty() || s.size() > 9) return false;
    std::size_t v = 0;
    for (char c : s) { if (c < '0' || c > '9') return false; v = v * 10 + static_cast<std::size_t>(c - '0'); }
    out = v;
    return true;
}

bool same(const AptValue& a, const AptValue& b) { // identity / strict equality
    using K = AptValue::Kind;
    if (a.kind != b.kind) {
        if (a.clip() && a.clip() == b.clip()) return true;
        return false;
    }
    switch (a.kind) {
    case K::undefined: case K::null: return true;
    case K::boolean: return a.boolean == b.boolean;
    case K::number: return a.number == b.number;
    case K::string: case K::path: return a.text == b.text;
    case K::instance: return a.instance == b.instance;
    case K::object: return a.object == b.object || (a.object && b.object && a.object->clip && a.object->clip == b.object->clip);
    }
    return false;
}

bool loose_equals(const AptValue& a, const AptValue& b) { // Equals2 (ECMA-262 abstract equality)
    using K = AptValue::Kind;
    const bool an = a.kind == K::undefined || a.kind == K::null, bn = b.kind == K::undefined || b.kind == K::null;
    if (an || bn) return an && bn;
    if (a.kind == b.kind || (a.clip() && b.clip())) return same(a, b);
    auto primitive = [](const AptValue& v) { return v.kind == K::number || v.kind == K::string || v.kind == K::boolean; };
    if (primitive(a) && primitive(b)) return a.to_number() == b.to_number();
    return false;
}

std::string type_of(const AptValue& v) {
    using K = AptValue::Kind;
    switch (v.kind) {
    case K::undefined: return "undefined";
    case K::null: return "null";
    case K::boolean: return "boolean";
    case K::number: return "number";
    case K::string: return "string";
    case K::instance: return v.instance && v.instance->is_text() ? "object" : "movieclip";
    case K::path: return "object";
    case K::object:
        if (v.object->clip) return v.object->clip->is_text() ? "object" : "movieclip";
        return v.object->callable() ? "function" : "object";
    }
    return "undefined";
}

} // namespace

// ------------------------------------------------------------------ value helpers

AptInstance* AptValue::clip() const {
    if (kind == Kind::instance) return instance;
    if (kind == Kind::object && object) return object->clip;
    return nullptr;
}

std::string AptScript::number_to_string(double v) {
    if (std::isnan(v)) return "NaN";
    if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
    if (v == 0.0) return "0";
    if (std::floor(v) == v && std::abs(v) < 1e15) return std::to_string(static_cast<long long>(v));
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "%.15g", v);
    return buffer;
}

std::shared_ptr<AptObject> AptScript::make_array(std::vector<AptValue> items) {
    auto a = std::make_shared<AptObject>();
    a->is_array = true;
    a->items = std::move(items);
    return a;
}

// ------------------------------------------------------------------ runtime

struct AptScript::Frame {
    AptValue self;
    std::shared_ptr<AptObject> target;     // timeline (MovieClip object) for SetVariable and Play/Stop
    std::shared_ptr<AptObject> activation; // function locals; null for frame scripts and events
    std::vector<std::shared_ptr<AptObject>> scope; // innermost first; _global is implicit
    std::vector<AptValue> registers = std::vector<AptValue>(256);
    std::vector<std::string> dictionary;
    std::vector<AptValue> stack;
    std::shared_ptr<AptObject> home; // prototype the running method was found on (for super)

    AptValue pop() {
        if (stack.empty()) return {};
        auto v = std::move(stack.back());
        stack.pop_back();
        return v;
    }
    void push(AptValue v) { stack.push_back(std::move(v)); }
    std::vector<AptValue> pop_args() {
        const auto n = pop().to_number();
        std::vector<AptValue> args;
        for (std::size_t k = 0; !std::isnan(n) && k < static_cast<std::size_t>(std::max(0.0, n)) && k < 256; ++k) args.push_back(pop());
        return args;
    }
};

AptScript::AptScript(AptPlayer& player, AptHost* host) : player_(player), host_(host) { install_builtins(); }

void AptScript::warn(std::string message) { player_.warn(std::move(message)); }

std::shared_ptr<AptObject> AptScript::new_object(std::shared_ptr<AptObject> proto) {
    auto o = std::make_shared<AptObject>();
    o->proto = proto ? std::move(proto) : object_proto_;
    return o;
}

std::shared_ptr<AptObject> AptScript::native_function(AptObject::Native fn) {
    auto f = std::make_shared<AptObject>();
    f->proto = function_proto_;
    f->native = std::move(fn);
    return f;
}

std::shared_ptr<AptObject> AptScript::object_for(AptInstance& instance) {
    if (!instance.script) {
        auto o = std::make_shared<AptObject>();
        o->proto = clip_proto_;
        o->clip = &instance;
        instance.script = o;
    }
    return instance.script;
}

void AptScript::install_builtins() {
    object_proto_ = std::make_shared<AptObject>();
    function_proto_ = std::make_shared<AptObject>();
    function_proto_->proto = object_proto_;
    array_proto_ = new_object();
    clip_proto_ = new_object();
    global_ = new_object();
    auto define = [&](const std::shared_ptr<AptObject>& on, const char* name, AptObject::Native fn) { on->props[name] = AptValue::of(native_function(std::move(fn))); };
    auto arg = [](std::span<const AptValue> a, std::size_t i) { return i < a.size() ? a[i] : AptValue{}; };
    auto clip_of = [](const AptValue& self) { return self.clip(); };

    // Object, Object.registerClass
    auto object_ctor = native_function([this](const AptValue&, std::span<const AptValue>) { return AptValue::of(new_object()); });
    object_ctor->props["prototype"] = AptValue::of(object_proto_);
    object_proto_->props["constructor"] = AptValue::of(object_ctor);
    define(object_ctor, "registerClass", [this, arg](const AptValue&, std::span<const AptValue> a) {
        const auto name = arg(a, 0).to_string();
        registered_[{loading_, name}] = arg(a, 1);
        return AptValue::of(true);
    });
    global_->props["Object"] = AptValue::of(object_ctor);

    // Array
    auto array_ctor = native_function([](const AptValue&, std::span<const AptValue> a) {
        if (a.size() == 1 && a[0].kind == AptValue::Kind::number)
            return AptValue::of(make_array(std::vector<AptValue>(static_cast<std::size_t>(std::max(0.0, a[0].number)))));
        return AptValue::of(make_array({a.begin(), a.end()}));
    });
    array_ctor->props["prototype"] = AptValue::of(array_proto_);
    global_->props["Array"] = AptValue::of(array_ctor);
    auto array_of = [](const AptValue& self) { return self.kind == AptValue::Kind::object && self.object && self.object->is_array ? self.object : nullptr; };
    define(array_proto_, "push", [array_of](const AptValue& self, std::span<const AptValue> a) {
        auto arr = array_of(self);
        if (!arr) return AptValue{};
        arr->items.insert(arr->items.end(), a.begin(), a.end());
        return AptValue::of(static_cast<double>(arr->items.size()));
    });
    define(array_proto_, "pop", [array_of](const AptValue& self, std::span<const AptValue>) {
        auto arr = array_of(self);
        if (!arr || arr->items.empty()) return AptValue{};
        auto v = arr->items.back();
        arr->items.pop_back();
        return v;
    });
    define(array_proto_, "shift", [array_of](const AptValue& self, std::span<const AptValue>) {
        auto arr = array_of(self);
        if (!arr || arr->items.empty()) return AptValue{};
        auto v = arr->items.front();
        arr->items.erase(arr->items.begin());
        return v;
    });
    define(array_proto_, "unshift", [array_of](const AptValue& self, std::span<const AptValue> a) {
        auto arr = array_of(self);
        if (!arr) return AptValue{};
        arr->items.insert(arr->items.begin(), a.begin(), a.end());
        return AptValue::of(static_cast<double>(arr->items.size()));
    });
    define(array_proto_, "join", [array_of, arg](const AptValue& self, std::span<const AptValue> a) {
        auto arr = array_of(self);
        if (!arr) return AptValue{};
        const auto sep = a.empty() ? std::string(",") : arg(a, 0).to_string();
        std::string out;
        for (std::size_t i = 0; i < arr->items.size(); ++i) { if (i) out += sep; if (!arr->items[i].is_undefined()) out += arr->items[i].to_string(); }
        return AptValue::of(out);
    });
    define(array_proto_, "splice", [array_of, arg](const AptValue& self, std::span<const AptValue> a) {
        auto arr = array_of(self);
        if (!arr) return AptValue{};
        const auto n = static_cast<long long>(arr->items.size());
        auto start = static_cast<long long>(arg(a, 0).to_number());
        if (start < 0) start = std::max(0LL, n + start);
        start = std::min(start, n);
        auto count = a.size() > 1 ? static_cast<long long>(arg(a, 1).to_number()) : n - start;
        count = std::clamp(count, 0LL, n - start);
        std::vector<AptValue> removed(arr->items.begin() + start, arr->items.begin() + start + count);
        arr->items.erase(arr->items.begin() + start, arr->items.begin() + start + count);
        if (a.size() > 2) arr->items.insert(arr->items.begin() + start, a.begin() + 2, a.end());
        return AptValue::of(make_array(std::move(removed)));
    });
    define(array_proto_, "slice", [array_of, arg](const AptValue& self, std::span<const AptValue> a) {
        auto arr = array_of(self);
        if (!arr) return AptValue{};
        const auto n = static_cast<long long>(arr->items.size());
        auto clampi = [n](long long v) { return v < 0 ? std::max(0LL, n + v) : std::min(v, n); };
        const auto s = a.empty() ? 0 : clampi(static_cast<long long>(arg(a, 0).to_number()));
        const auto e = a.size() > 1 ? clampi(static_cast<long long>(arg(a, 1).to_number())) : n;
        return AptValue::of(make_array(e > s ? std::vector<AptValue>(arr->items.begin() + s, arr->items.begin() + e) : std::vector<AptValue>{}));
    });
    define(array_proto_, "concat", [array_of](const AptValue& self, std::span<const AptValue> a) {
        auto arr = array_of(self);
        std::vector<AptValue> out = arr ? arr->items : std::vector<AptValue>{};
        for (const auto& v : a) {
            if (v.kind == AptValue::Kind::object && v.object && v.object->is_array) out.insert(out.end(), v.object->items.begin(), v.object->items.end());
            else out.push_back(v);
        }
        return AptValue::of(make_array(std::move(out)));
    });

    // MovieClip (registered classes extend it) and the TextField methods the movies call.
    auto clip_ctor = native_function([](const AptValue&, std::span<const AptValue>) { return AptValue{}; });
    clip_ctor->props["prototype"] = AptValue::of(clip_proto_);
    global_->props["MovieClip"] = AptValue::of(clip_ctor);
    auto go = [clip_of](bool play) {
        return [clip_of, play](const AptValue& self, std::span<const AptValue> a) {
            auto* c = clip_of(self);
            if (!c || a.empty()) return AptValue{};
            if (a[0].kind == AptValue::Kind::string) {
                if (c->frame_of_label(a[0].text)) c->goto_label(a[0].text, play);
                else if (const auto n = a[0].to_number(); !std::isnan(n)) c->goto_frame(static_cast<std::uint32_t>(std::max(1.0, n) - 1.0), play);
            } else {
                c->goto_frame(static_cast<std::uint32_t>(std::max(1.0, a[0].to_number()) - 1.0), play);
            }
            return AptValue{};
        };
    };
    define(clip_proto_, "gotoAndPlay", go(true));
    define(clip_proto_, "gotoAndStop", go(false));
    define(clip_proto_, "play", [clip_of](const AptValue& self, std::span<const AptValue>) { if (auto* c = clip_of(self)) c->play(); return AptValue{}; });
    define(clip_proto_, "stop", [clip_of](const AptValue& self, std::span<const AptValue>) { if (auto* c = clip_of(self)) c->stop(); return AptValue{}; });
    define(clip_proto_, "nextFrame", [clip_of](const AptValue& self, std::span<const AptValue>) { if (auto* c = clip_of(self)) c->goto_frame(c->current_frame() + 1, false); return AptValue{}; });
    define(clip_proto_, "prevFrame", [clip_of](const AptValue& self, std::span<const AptValue>) { if (auto* c = clip_of(self)) c->goto_frame(c->current_frame() ? c->current_frame() - 1 : 0, false); return AptValue{}; });
    define(clip_proto_, "getDepth", [clip_of](const AptValue& self, std::span<const AptValue>) { auto* c = clip_of(self); return c ? AptValue::of(static_cast<double>(c->depth())) : AptValue{}; });
    define(clip_proto_, "attachMovie", [this, clip_of, arg](const AptValue& self, std::span<const AptValue> a) {
        auto* c = clip_of(self);
        if (!c) return AptValue{};
        auto* made = player_.attach(*c, arg(a, 0).to_string(), arg(a, 1).to_string(), static_cast<std::int32_t>(arg(a, 2).to_number()));
        if (!made) return AptValue{};
        auto made_object = object_for(*made);
        // attachMovie(id, name, depth, initObject): the init object's properties are copied onto the clip.
        if (const auto init = arg(a, 3); init.kind == AptValue::Kind::object && init.object)
            for (const auto& [key, value] : init.object->props) set_member(AptValue::of(made_object), key, value);
        return AptValue::of(made_object);
    });
    define(clip_proto_, "removeMovieClip", [this, clip_of](const AptValue& self, std::span<const AptValue>) {
        if (auto* c = clip_of(self)) player_.remove(*c);
        return AptValue{};
    });
    define(clip_proto_, "removeTextField", [this, clip_of](const AptValue& self, std::span<const AptValue>) {
        if (auto* c = clip_of(self)) player_.remove(*c);
        return AptValue{};
    });
    // createEmptyMovieClip(name, depth): an empty sprite child (gesture_item rebuilds its symbol holder with it).
    define(clip_proto_, "createEmptyMovieClip", [this, clip_of, arg](const AptValue& self, std::span<const AptValue> a) {
        auto* c = clip_of(self);
        if (!c) return AptValue{};
        auto character = std::make_shared<AptCharacter>();
        character->kind = AptCharacter::Kind::sprite;
        auto* made = player_.create_runtime(*c, arg(a, 0).to_string(), static_cast<std::int32_t>(arg(a, 1).to_number()), std::move(character), 0.f, 0.f);
        return made ? AptValue::of(object_for(*made)) : AptValue{};
    });
    // createTextField(name, depth, x, y, width, height): a dynamic text field (the credits roll builds its lines with it).
    define(clip_proto_, "createTextField", [this, clip_of, arg](const AptValue& self, std::span<const AptValue> a) {
        auto* c = clip_of(self);
        if (!c) return AptValue{};
        auto character = std::make_shared<AptCharacter>();
        character->kind = AptCharacter::Kind::text;
        const float w = static_cast<float>(arg(a, 4).to_number()), h = static_cast<float>(arg(a, 5).to_number());
        character->text.bounds = {0.f, 0.f, std::isnan(w) ? 0.f : w, std::isnan(h) ? 0.f : h};
        character->text.height = 18.f;
        character->text.colour = 0xFFFFFFFFu;
        const float x = static_cast<float>(arg(a, 2).to_number()), y = static_cast<float>(arg(a, 3).to_number());
        auto* made = player_.create_runtime(*c, arg(a, 0).to_string(), static_cast<std::int32_t>(arg(a, 1).to_number()), std::move(character),
                                            std::isnan(x) ? 0.f : x, std::isnan(y) ? 0.f : y);
        return made ? AptValue::of(object_for(*made)) : AptValue{};
    });
    auto text_format = [clip_of, arg](const AptValue& self, std::span<const AptValue> a) {
        auto* c = clip_of(self);
        const auto format = a.size() == 1 ? arg(a, 0) : arg(a, a.size() - 1);
        if (!c || format.kind != AptValue::Kind::object || !format.object) return AptValue{};
        const auto& p = format.object->props;
        std::optional<std::string> family;
        std::optional<float> size;
        std::optional<std::uint32_t> colour;
        if (auto f = p.find("font"); f != p.end() && !f->second.is_undefined()) family = f->second.to_string();
        if (auto s = p.find("size"); s != p.end() && !s->second.is_undefined()) size = static_cast<float>(s->second.to_number());
        if (auto k = p.find("color"); k != p.end() && !k->second.is_undefined()) colour = static_cast<std::uint32_t>(k->second.to_number());
        c->set_text_format(family, size, colour);
        if (auto al = p.find("align"); al != p.end() && !al->second.is_undefined()) {
            const auto v = al->second.to_string();
            c->set_text_alignment(v == "right" ? 1u : v == "center" ? 2u : v == "justify" ? 3u : 0u);
        }
        return AptValue{};
    };
    define(clip_proto_, "setTextFormat", text_format);
    define(clip_proto_, "setNewTextFormat", text_format);
    global_->props["TextFormat"] = AptValue::of(native_function([this](const AptValue&, std::span<const AptValue>) { return AptValue::of(new_object()); }));

    // Math and the global functions.
    auto math = new_object();
    auto unary = [&](const char* name, double (*f)(double)) {
        define(math, name, [f, arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(f(arg(a, 0).to_number())); });
    };
    unary("floor", [](double v) { return std::floor(v); });
    unary("ceil", [](double v) { return std::ceil(v); });
    unary("round", [](double v) { return std::floor(v + 0.5); });
    unary("abs", [](double v) { return std::abs(v); });
    unary("sqrt", [](double v) { return std::sqrt(v); });
    unary("sin", [](double v) { return std::sin(v); });
    unary("cos", [](double v) { return std::cos(v); });
    define(math, "min", [arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(std::min(arg(a, 0).to_number(), arg(a, 1).to_number())); });
    define(math, "max", [arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(std::max(arg(a, 0).to_number(), arg(a, 1).to_number())); });
    define(math, "pow", [arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(std::pow(arg(a, 0).to_number(), arg(a, 1).to_number())); });
    define(math, "atan2", [arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(std::atan2(arg(a, 0).to_number(), arg(a, 1).to_number())); });
    define(math, "random", [](const AptValue&, std::span<const AptValue>) {
        static std::mt19937 rng(0x5ca7e3u); // deterministic: captures and tests must repeat
        return AptValue::of(std::uniform_real_distribution<double>(0.0, 1.0)(rng));
    });
    math->props["PI"] = AptValue::of(3.141592653589793);
    global_->props["Math"] = AptValue::of(math);
    define(global_, "ASSetPropFlags", [](const AptValue&, std::span<const AptValue>) { return AptValue{}; });
    define(global_, "Number", [arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(arg(a, 0).to_number()); });
    define(global_, "String", [arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(arg(a, 0).to_string()); });
    define(global_, "Boolean", [arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(arg(a, 0).to_boolean()); });
    define(global_, "int", [arg](const AptValue&, std::span<const AptValue> a) { auto r = AptValue::of(std::trunc(arg(a, 0).to_number())); r.integer = true; return r; });
    define(global_, "isNaN", [arg](const AptValue&, std::span<const AptValue> a) { return AptValue::of(std::isnan(arg(a, 0).to_number())); });
    define(global_, "parseInt", [arg](const AptValue&, std::span<const AptValue> a) {
        const auto s = arg(a, 0).to_string();
        try { return AptValue::of(static_cast<double>(std::stoll(s, nullptr, a.size() > 1 ? static_cast<int>(arg(a, 1).to_number()) : 10))); }
        catch (...) { return AptValue::of(nan_value); }
    });
    define(global_, "parseFloat", [arg](const AptValue&, std::span<const AptValue> a) {
        try { return AptValue::of(std::stod(arg(a, 0).to_string())); } catch (...) { return AptValue::of(nan_value); }
    });
}

void AptScript::load_movie(const AptMovieContext& movie) {
    if (std::find(loaded_.begin(), loaded_.end(), &movie) != loaded_.end()) return;
    loaded_.push_back(&movie);
    for (const auto& [id, imported] : movie.imports)
        if (imported.movie) load_movie(*imported.movie);
    const auto& chars = movie.asset->characters;
    if (chars.empty() || !chars[0]) return;
    for (const auto& frame : chars[0]->frames)
        for (const auto& control : frame.controls) {
            if (control.kind != AptControl::Kind::init_action) continue;
            Frame f;
            f.self = AptValue::of(global_);
            f.target = global_;
            const auto* previous = loading_;
            loading_ = &movie;
            try { execute(movie, control.action_offset, std::string::npos, f); }
            catch (const std::exception& e) { warn("init action failed in " + movie.asset->source + ": " + e.what()); }
            loading_ = previous;
        }
}

void AptScript::run_frame_action(AptInstance& timeline, std::uint32_t offset) {
    Frame f;
    auto self = object_for(timeline);
    f.self = AptValue::of(self);
    f.target = self;
    f.scope = {self};
    try { execute(timeline.movie(), offset, std::string::npos, f); }
    catch (const std::exception& e) { warn("frame script failed in " + timeline.movie().asset->source + ": " + e.what()); }
}

void AptScript::on_created(AptInstance& instance, const AptPlacement& placement) {
    auto self = object_for(instance);
    // Clip events live in the placing movie's bytecode (the parent's).
    const AptMovieContext* placing = instance.parent() ? &instance.parent()->movie() : &instance.movie();
    auto run_events = [&](std::uint32_t mask) {
        for (const auto& e : placement.events) {
            if (!(e.triggers & mask)) continue;
            Frame f;
            f.self = AptValue::of(self);
            f.target = self;
            f.scope = {self};
            try { execute(*placing, e.action_offset, std::string::npos, f); }
            catch (const std::exception& ex) { warn(std::string("clip event failed: ") + ex.what()); }
        }
    };
    // INFERRED from Flash's ClipEventFlags byte order: 0x40000 construct, 0x200 initialize, 0x1 load.
    constexpr std::uint32_t construct_event = 0x40000, initialize_event = 0x200, load_event = 0x1;
    const auto exported = instance.movie().export_name(instance.character_id());
    if (!exported.empty() && host_ && host_->construct(instance, exported)) {
        run_events(construct_event | initialize_event | load_event);
        return;
    }
    AptValue ctor;
    if (!exported.empty()) {
        if (auto it = registered_.find({&instance.movie(), std::string(exported)}); it != registered_.end()) ctor = it->second;
    }
    if (ctor.kind == AptValue::Kind::object && ctor.object && ctor.object->callable()) {
        const auto proto = member_of(ctor, "prototype", nullptr);
        if (proto.kind == AptValue::Kind::object && proto.object) self->proto = proto.object;
        run_events(construct_event);
        run_events(initialize_event);
        try { invoke(ctor.object, AptValue::of(self), {}, self->proto); }
        catch (const std::exception& e) { warn("constructor " + std::string(exported) + " failed: " + e.what()); }
        run_events(load_event);
        return;
    }
    run_events(construct_event | initialize_event | load_event);
}

void AptScript::on_destroyed(AptInstance& instance) {
    if (instance.script) instance.script->clip = nullptr;
}

// ------------------------------------------------------------------ members

AptValue AptScript::clip_property(AptInstance& i, const std::string& name, bool& found) {
    found = true;
    if (name.empty() || name[0] != '_') {
        if (i.is_text()) {
            // the field's own string (the id or the '#' literal it was given), not the words drawn for it: AptInstance::field_string
            if (name == "text" || name == "htmlText") return AptValue::of(i.field_string() ? *i.field_string() : utf8(i.read_back_text()));
            if (name == "textWidth") return AptValue::of(static_cast<double>(i.text_width()));
            if (name == "textHeight") return AptValue::of(static_cast<double>(i.text_height()));
            if (name == "autoSize") return AptValue::of(std::string(i.auto_size()));
            if (name == "wordWrap") return AptValue::of(i.word_wrap());
            if (name == "multiline") return AptValue::of(i.multiline());
            if (name == "maxscroll") return AptValue::of(static_cast<double>(i.text_max_scroll()));
            if (name == "scroll") return AptValue::of(static_cast<double>(i.text_scroll()));
        }
        found = false;
        return {};
    }
    if (name == "_x") return AptValue::of(static_cast<double>(i.x()));
    if (name == "_y") return AptValue::of(static_cast<double>(i.y()));
    if (name == "_xscale") return AptValue::of(static_cast<double>(i.xscale()));
    if (name == "_yscale") return AptValue::of(static_cast<double>(i.yscale()));
    if (name == "_alpha") return AptValue::of(static_cast<double>(i.alpha()));
    if (name == "_visible") return AptValue::of(i.visible());
    if (name == "_width") return AptValue::of(static_cast<double>(i.width()));
    if (name == "_height") return AptValue::of(static_cast<double>(i.height()));
    if (name == "_rotation") return AptValue::of(static_cast<double>(i.rotation()));
    if (name == "_name") return AptValue::of(i.name());
    if (name == "_currentframe") return AptValue::of(static_cast<double>(i.current_frame() + 1));
    if (name == "_totalframes" || name == "_framesloaded") return AptValue::of(static_cast<double>(i.frame_count()));
    if (name == "_parent") return i.parent() ? AptValue::of(object_for(*i.parent())) : AptValue{};
    if (name == "_target") {
        std::string path;
        for (const AptInstance* at = &i; at && at->parent(); at = at->parent()) path = "/" + at->name() + path;
        return AptValue::of(path.empty() ? std::string("/") : path);
    }
    found = false;
    return {};
}

bool AptScript::set_clip_property(AptInstance& i, const std::string& name, const AptValue& value) {
    if (name.empty()) return false;
    if (name[0] != '_') {
        if (!i.is_text()) return false;
        if (name == "text" || name == "htmlText") {
            // TU3's text renderer 82CA14D0: '#' marks a literal, any other string is a localizer id (AptInstance::set_field_text)
            const auto s = value.to_string();
            i.set_field_text(s, utf16(s), "script");
            return true;
        }
        if (name == "textColor") { i.set_text_colour(static_cast<std::uint32_t>(value.to_number())); return true; }
        if (name == "scroll") { const auto n=value.to_number();if(std::isfinite(n))i.set_text_scroll(static_cast<unsigned>(std::clamp(n,1.0,static_cast<double>(i.text_max_scroll()))));return true; }
        if (name == "wordWrap") { i.set_word_wrap(value.to_boolean()); return true; }
        if (name == "multiline") { i.set_multiline(value.to_boolean()); return true; }
        if (name == "autoSize") {
            i.set_auto_size(value.kind==AptValue::Kind::boolean?(value.boolean?"left":"none"):value.to_string());
            return true;
        }
        return false;
    }
    const auto n = static_cast<float>(value.to_number());
    if (name == "_visible") { i.set_visible(value.to_boolean()); return true; }
    static constexpr std::string_view geometry[] = {"_x", "_y", "_xscale", "_yscale", "_alpha", "_width", "_height", "_rotation"};
    const bool is_geometry = std::find(std::begin(geometry), std::end(geometry), name) != std::end(geometry);
    if (is_geometry && std::isnan(n)) return true; // Flash ignores NaN geometry writes
    if (name == "_x") i.set_x(n);
    else if (name == "_y") i.set_y(n);
    else if (name == "_xscale") i.set_xscale(n);
    else if (name == "_yscale") i.set_yscale(n);
    else if (name == "_alpha") i.set_alpha(n);
    else if (name == "_width") i.set_width(n);
    else if (name == "_height") { const float h = i.height(); if (h > 0.f) i.set_yscale(i.yscale() * n / h); }
    else if (name == "_rotation") i.set_rotation(n);
    else if (name == "_name") i.set_name(value.to_string());
    else return false;
    return true;
}

AptValue AptScript::member_of(const AptValue& object, const std::string& name, std::shared_ptr<AptObject>* home) {
    using K = AptValue::Kind;
    switch (object.kind) {
    case K::string: {
        if (name == "length") return AptValue::of(static_cast<double>(utf16(object.text).size()));
        auto arg = [](std::span<const AptValue> a, std::size_t i) { return i < a.size() ? a[i] : AptValue{}; };
        if (name == "toUpperCase" || name == "toLowerCase") {
            const bool upper = name == "toUpperCase";
            return AptValue::of(native_function([upper](const AptValue& self, std::span<const AptValue>) {
                auto t = self.to_string();
                for (auto& c : t) c = static_cast<char>(upper ? std::toupper(static_cast<unsigned char>(c)) : std::tolower(static_cast<unsigned char>(c)));
                return AptValue::of(t);
            }));
        }
        if (name == "charAt" || name == "substr" || name == "substring" || name == "indexOf" || name == "slice") {
            return AptValue::of(native_function([name, arg](const AptValue& self, std::span<const AptValue> a) {
                const auto u = utf16(self.to_string());
                const auto len = static_cast<long long>(u.size());
                if (name == "indexOf") {
                    const auto at = u.find(utf16(arg(a, 0).to_string()), a.size() > 1 ? static_cast<std::size_t>(std::max(0.0, arg(a, 1).to_number())) : 0);
                    return AptValue::of(at == std::u16string::npos ? -1.0 : static_cast<double>(at));
                }
                long long start = static_cast<long long>(arg(a, 0).to_number());
                if (name == "charAt") return AptValue::of(start >= 0 && start < len ? utf8(u.substr(static_cast<std::size_t>(start), 1)) : std::string());
                if (name == "substr") {
                    if (start < 0) start = std::max(0LL, len + start);
                    start = std::min(start, len);
                    const auto count = a.size() > 1 ? std::clamp(static_cast<long long>(arg(a, 1).to_number()), 0LL, len - start) : len - start;
                    return AptValue::of(utf8(u.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(count))));
                }
                long long end = a.size() > 1 ? static_cast<long long>(arg(a, 1).to_number()) : len;
                if (name == "slice") { // String.slice: negative positions count from the end, no swap (challenge/throwdownresults "#5".slice(1))
                    if (start < 0) start += len;
                    if (end < 0) end += len;
                    start = std::clamp(start, 0LL, len);
                    end = std::clamp(end, 0LL, len);
                    return AptValue::of(end > start ? utf8(u.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start))) : std::string());
                }
                start = std::clamp(start, 0LL, len);
                end = std::clamp(end, 0LL, len);
                if (end < start) std::swap(start, end);
                return AptValue::of(utf8(u.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start))));
            }));
        }
        return {};
    }
    case K::path: return host_ ? host_->get(object, name) : AptValue{};
    case K::instance: return object.instance ? member_of(AptValue::of(object_for(*object.instance)), name, home) : AptValue{};
    case K::object: break;
    default: return {};
    }
    auto o = object.object;
    if (!o) return {};
    if (o->is_super) {
        for (auto p = o->proto; p; p = p->proto)
            if (auto it = p->props.find(name); it != p->props.end()) { if (home) *home = p; return it->second; }
        return {};
    }
    if (o->clip) {
        bool found = false;
        auto v = clip_property(*o->clip, name, found);
        if (found) return v;
    }
    if (o->is_array) {
        if (name == "length") return AptValue::of(static_cast<double>(o->items.size()));
        std::size_t index = 0;
        if (is_index(name, index)) return index < o->items.size() ? o->items[index] : AptValue{};
    }
    if (auto it = o->props.find(name); it != o->props.end()) { if (home) *home = o; return it->second; }
    if (name == "__proto__") return AptValue::of(o->proto);
    if (o->clip) if (auto* child = o->clip->child(name)) return AptValue::of(object_for(*child));
    // Arrays created by native Array(), host providers and slice/splice also
    // need the current player's Array.prototype methods (not only InitArray).
    for (auto p = o->proto ? o->proto : (o->is_array ? array_proto_ : nullptr); p; p = p->proto)
        if (auto it = p->props.find(name); it != p->props.end()) { if (home) *home = p; return it->second; }
    if (o == global_ && host_) return host_->global(name);
    return {};
}

AptValue AptScript::get_member(const AptValue& object, const std::string& name) { return member_of(object, name, nullptr); }

void AptScript::set_member(const AptValue& object, const std::string& name, const AptValue& value) {
    std::shared_ptr<AptObject> o;
    if (object.kind == AptValue::Kind::object) o = object.object;
    else if (object.kind == AptValue::Kind::instance && object.instance) o = object_for(*object.instance);
    if (!o) return;
    if (o->clip && set_clip_property(*o->clip, name, value)) return;
    if (o->is_array) {
        std::size_t index = 0;
        if (name == "length") { o->items.resize(static_cast<std::size_t>(std::max(0.0, value.to_number()))); return; }
        if (is_index(name, index)) { if (index >= o->items.size()) o->items.resize(index + 1); o->items[index] = value; return; }
    }
    if (name == "__proto__") { o->proto = value.kind == AptValue::Kind::object ? value.object : nullptr; return; }
    o->props[name] = value;
}

// ------------------------------------------------------------------ calls

AptValue AptScript::call(const AptValue& function, const AptValue& self, std::span<const AptValue> args) {
    if (function.kind != AptValue::Kind::object || !function.object || !function.object->callable()) return {};
    return invoke(function.object, self, args, nullptr);
}

AptValue AptScript::call_method(const AptValue& object, const std::string& name, std::span<const AptValue> args) {
    if (object.kind == AptValue::Kind::path) return host_ ? host_->invoke(object, name, args) : AptValue{};
    std::shared_ptr<AptObject> home;
    const auto fn = member_of(object, name, &home);
    if (fn.kind == AptValue::Kind::object && fn.object && fn.object->callable()) {
        const bool super_call = object.kind == AptValue::Kind::object && object.object && object.object->is_super;
        return invoke(fn.object, super_call ? object.object->bound_this : object, args, home);
    }
    if (fn.kind == AptValue::Kind::path && host_) return host_->invoke(object, name, args);
    return {}; // Flash ignores calls to undefined methods
}

AptValue AptScript::invoke(const std::shared_ptr<AptObject>& fn, const AptValue& self, std::span<const AptValue> args,
                           const std::shared_ptr<AptObject>& home) {
    if (fn->native) return fn->native(self, args);
    if (!fn->code) return {};
    if (depth_ >= max_call_depth) throw std::runtime_error("ActionScript call depth exceeded");
    const auto& code = *fn->code;
    Frame f;
    f.self = self;
    f.activation = new_object();
    f.scope.reserve(code.scope.size() + 1);
    f.scope.push_back(f.activation);
    f.scope.insert(f.scope.end(), code.scope.begin(), code.scope.end());
    for (const auto& s : code.scope) if (s && s->clip) { f.target = s; break; }
    if (!f.target && self.kind == AptValue::Kind::object && self.object && self.object->clip) f.target = self.object;
    f.dictionary = code.dictionary;
    f.home = home ? home : nullptr;
    // super: the prototype above the one the running function came from, and its constructor.
    auto make_super = [&]() {
        auto s = std::make_shared<AptObject>();
        s->is_super = true;
        s->bound_this = self;
        std::shared_ptr<AptObject> base = home;
        if (!base) { const auto p = member_of(AptValue::of(fn), "prototype", nullptr); if (p.kind == AptValue::Kind::object) base = p.object; }
        if (base) {
            s->proto = base->proto;
            if (auto c = base->props.find("__constructor__"); c != base->props.end() && c->second.kind == AptValue::Kind::object) s->super_ctor = c->second.object;
        }
        return AptValue::of(s);
    };
    auto arguments = AptValue::of(make_array({args.begin(), args.end()}));
    if (code.v2) {
        std::uint32_t r = 1;
        const auto flags = code.flags;
        if ((flags & 1u) && !(flags & 2u)) f.registers[r++] = self;
        if ((flags & 4u) && !(flags & 8u)) f.registers[r++] = arguments;
        if ((flags & 16u) && !(flags & 32u)) f.registers[r++] = make_super();
        if (flags & 64u) f.registers[r++] = player_.root().script ? AptValue::of(player_.root().script) : AptValue::of(object_for(player_.root()));
        if (flags & 128u) {
            auto* c = self.clip();
            f.registers[r++] = c && c->parent() ? AptValue::of(object_for(*c->parent())) : AptValue{};
        }
        if (flags & 256u) f.registers[r++] = AptValue::of(global_);
        if (!(flags & 2u)) f.activation->props["this"] = self;
        if (!(flags & 8u)) f.activation->props["arguments"] = arguments;
        if (!(flags & 32u)) f.activation->props["super"] = make_super();
    } else {
        f.activation->props["this"] = self;
        f.activation->props["arguments"] = arguments;
        f.activation->props["super"] = make_super();
    }
    for (std::size_t k = 0; k < code.params.size(); ++k) {
        const auto value = k < args.size() ? args[k] : AptValue{};
        if (code.v2 && code.params[k].first) f.registers[code.params[k].first] = value;
        else f.activation->props[code.params[k].second] = value;
    }
    ++depth_;
    struct Leave { unsigned& d; ~Leave() { --d; } } leave{depth_};
    return execute(*code.movie, code.start, code.start + code.length, f);
}

AptValue AptScript::construct(const AptValue& ctor, std::span<const AptValue> args) {
    if (ctor.kind != AptValue::Kind::object || !ctor.object || !ctor.object->callable()) return {};
    const auto proto = member_of(ctor, "prototype", nullptr);
    if (ctor.object->native) {
        auto made = ctor.object->native(AptValue{}, args);
        if (made.kind == AptValue::Kind::object) return made;
    }
    auto obj = new_object(proto.kind == AptValue::Kind::object ? proto.object : object_proto_);
    obj->props["constructor"] = ctor;
    auto result = invoke(ctor.object, AptValue::of(obj), args, obj->proto);
    return result.kind == AptValue::Kind::object ? result : AptValue::of(obj);
}

AptValue AptScript::lookup(const std::string& name, Frame& f) {
    if (name == "this") return f.self;
    if (name == "_global") return AptValue::of(global_);
    if (name == "_root" || name == "_level0") return AptValue::of(object_for(player_.root()));
    if (name == "_parent") {
        auto* c = f.target ? f.target->clip : nullptr;
        return c && c->parent() ? AptValue::of(object_for(*c->parent())) : AptValue{};
    }
    for (const auto& s : f.scope) {
        if (!s) continue;
        if (auto it = s->props.find(name); it != s->props.end()) return it->second;
        if (s->clip) if (auto* child = s->clip->child(name)) return AptValue::of(object_for(*child));
        for (auto p = s->proto; p; p = p->proto)
            if (auto it = p->props.find(name); it != p->props.end()) return it->second;
    }
    if (auto it = global_->props.find(name); it != global_->props.end()) return it->second;
    return host_ ? host_->global(name) : AptValue{};
}

void AptScript::assign(const std::string& name, const AptValue& value, Frame& f) {
    for (const auto& s : f.scope)
        if (s && s->props.contains(name)) { set_member(AptValue::of(s), name, value); return; }
    if (f.target) set_member(AptValue::of(f.target), name, value);
    else if (f.activation) f.activation->props[name] = value;
    else global_->props[name] = value;
}

// ------------------------------------------------------------------ interpreter

AptValue AptScript::execute(const AptMovieContext& movie, std::size_t start, std::size_t end, Frame& f) {
    const auto& bytes = movie.asset->bytes;
    const auto& constants = movie.asset->constants;
    if (end > bytes.size()) end = bytes.size();
    std::size_t p = start;
    auto align = [&] { p = (p + 3) & ~std::size_t{3}; };
    auto u32 = [&](std::size_t o) -> std::uint32_t {
        if (o + 4 > bytes.size()) throw std::runtime_error("operand outside movie");
        return (std::uint32_t{bytes[o]} << 24) | (std::uint32_t{bytes[o + 1]} << 16) | (std::uint32_t{bytes[o + 2]} << 8) | bytes[o + 3];
    };
    auto cstring = [&](std::size_t o) {
        std::string s;
        while (o < bytes.size() && bytes[o]) s.push_back(static_cast<char>(bytes[o++]));
        return s;
    };
    auto constant = [&](std::uint32_t index) -> AptValue {
        if (index >= constants.size()) return {};
        const auto& c = constants[index];
        if (c.kind == AptConstant::Kind::number) return AptValue::of(c.number);
        return AptValue::of(c.text);
    };
    auto dict = [&](std::size_t index) { return index < f.dictionary.size() ? f.dictionary[index] : std::string(); };
    auto timeline = [&]() -> AptInstance* {
        if (f.target && f.target->clip) return f.target->clip;
        return f.self.clip();
    };
    auto branch = [&](std::int32_t d) { p = static_cast<std::size_t>(static_cast<std::int64_t>(p) + d); };
    // Typed numbers (TU3's Apt keeps AptInteger apart from AptFloat, and natives such as SwatchRenderer_SetColour 825A6038 switch
    // on it): a result is an integer when every operand is one (AptValue::integer). INFERRED: + - * % and the conversions keep the
    // type, / gives a float; the port's values are doubles either way, only the flag differs.
    auto is_integer = [](const AptValue& v) { return v.kind == AptValue::Kind::number && v.integer; };
    auto typed = [](double v, bool integer) { auto r = AptValue::of(v); r.integer = integer; return r; };
    auto binary_number = [&](auto op, bool keeps_integer = false) {
        const auto b = f.pop(), a = f.pop();
        f.push(typed(op(a.to_number(), b.to_number()), keeps_integer && is_integer(a) && is_integer(b)));
    };
    auto to_int = [](double v) -> std::int32_t {
        if (std::isnan(v) || std::isinf(v)) return 0;
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<long long>(std::trunc(std::fmod(v, 4294967296.0)))));
    };
    auto compare_less = [&](const AptValue& a, const AptValue& b) -> AptValue {
        if (a.kind == AptValue::Kind::string && b.kind == AptValue::Kind::string) return AptValue::of(a.text < b.text);
        const auto x = a.to_number(), y = b.to_number();
        if (std::isnan(x) || std::isnan(y)) return {};
        return AptValue::of(x < y);
    };
    auto define_function = [&](bool v2) {
        align();
        const auto name = cstring(u32(p));
        const auto count = u32(p + 4);
        auto code = std::make_shared<AptObject::Code>();
        code->movie = &movie;
        code->v2 = v2;
        code->dictionary = f.dictionary;
        code->scope = f.scope;
        if (v2) {
            code->flags = u32(p + 8);
            const auto params = u32(p + 12);
            code->length = u32(p + 16);
            for (std::uint32_t k = 0; k < count; ++k)
                code->params.emplace_back(static_cast<std::uint8_t>(u32(params + k * 8)), cstring(u32(params + k * 8 + 4)));
            p += 28;
        } else {
            const auto params = u32(p + 8);
            code->length = u32(p + 12);
            for (std::uint32_t k = 0; k < count; ++k) code->params.emplace_back(std::uint8_t{0}, cstring(u32(params + k * 4)));
            p += 24;
        }
        code->start = p;
        p += code->length;
        auto fn = std::make_shared<AptObject>();
        fn->proto = function_proto_;
        fn->code = std::move(code);
        auto prototype = new_object();
        prototype->props["constructor"] = AptValue::of(fn);
        fn->props["prototype"] = AptValue::of(prototype);
        if (name.empty()) f.push(AptValue::of(fn));
        else if (f.activation) f.activation->props[name] = AptValue::of(fn);
        else assign(name, AptValue::of(fn), f);
    };
    auto call_function = [&](const AptValue& fn, std::vector<AptValue> args) -> AptValue {
        if (fn.kind == AptValue::Kind::object && fn.object && fn.object->callable()) return invoke(fn.object, AptValue{}, args, nullptr);
        if (fn.kind == AptValue::Kind::path && host_) {
            const auto dot = fn.text.rfind('.');
            return host_->invoke(AptValue::path(dot == std::string::npos ? std::string() : fn.text.substr(0, dot)),
                                 dot == std::string::npos ? fn.text : fn.text.substr(dot + 1), args);
        }
        return {};
    };
    auto new_named = [&](const std::string& name, std::vector<AptValue> args) -> AptValue {
        if (host_) {
            if (auto* caller = timeline()) {
                auto native = host_->new_object(*caller, name, args);
                if (!native.is_undefined()) return native;
            }
        }
        const auto ctor = lookup(name, f);
        if (ctor.kind == AptValue::Kind::object) return construct(ctor, args);
        warn("ActionScript: new " + name + " is not defined (" + movie.asset->source + ")");
        return {};
    };
    auto call_method_named = [&](const AptValue& obj, const AptValue& name_value, std::vector<AptValue> args) -> AptValue {
        if (name_value.is_undefined() || (name_value.kind == AptValue::Kind::string && name_value.text.empty())) {
            // Calling the object itself: super(...) runs the superclass constructor on `this`.
            if (obj.kind == AptValue::Kind::object && obj.object && obj.object->is_super) {
                if (obj.object->super_ctor) return invoke(obj.object->super_ctor, obj.object->bound_this, args, obj.object->proto);
                return {};
            }
            if (obj.kind == AptValue::Kind::object && obj.object && obj.object->callable()) return invoke(obj.object, AptValue{}, args, nullptr);
            return {};
        }
        return call_method(obj, name_value.to_string(), args);
    };

    for (unsigned steps = 0; p < end && p < bytes.size(); ++steps) {
        if (steps > max_steps) throw std::runtime_error("ActionScript step limit");
        const auto at = p;
        const auto op = bytes[p++];
        switch (op) {
        case 0: return {}; // End
        case 4: if (auto* t = timeline()) t->goto_frame(t->current_frame() + 1, false); break;
        case 5: if (auto* t = timeline()) t->goto_frame(t->current_frame() ? t->current_frame() - 1 : 0, false); break;
        case 6: if (auto* t = timeline()) t->play(); break;
        case 7: if (auto* t = timeline()) t->stop(); break;
        case 10: binary_number([](double a, double b) { return a + b; }, true); break;
        case 11: binary_number([](double a, double b) { return a - b; }, true); break;
        case 12: binary_number([](double a, double b) { return a * b; }, true); break;
        case 13: binary_number([](double a, double b) { return a / b; }); break;
        case 63: binary_number([](double a, double b) { return std::fmod(a, b); }, true); break;
        case 14: { const auto b = f.pop().to_number(); const auto a = f.pop().to_number(); f.push(AptValue::of(a == b)); break; }
        case 15: { const auto b = f.pop().to_number(); const auto a = f.pop().to_number(); f.push(AptValue::of(a < b)); break; }
        case 16: { const auto b = f.pop().to_boolean(); const auto a = f.pop().to_boolean(); f.push(AptValue::of(a && b)); break; }
        case 17: { const auto b = f.pop().to_boolean(); const auto a = f.pop().to_boolean(); f.push(AptValue::of(a || b)); break; }
        case 18: f.push(AptValue::of(!f.pop().to_boolean())); break;
        case 19: { const auto b = f.pop().to_string(); const auto a = f.pop().to_string(); f.push(AptValue::of(a == b)); break; }
        case 20: f.push(AptValue::of(static_cast<double>(utf16(f.pop().to_string()).size()))); break;
        case 21: { // SubString(string, index, count), 1-based
            const auto count = static_cast<long long>(f.pop().to_number());
            const auto index = static_cast<long long>(f.pop().to_number());
            const auto s = utf16(f.pop().to_string());
            const auto from = std::clamp(index - 1, 0LL, static_cast<long long>(s.size()));
            f.push(AptValue::of(utf8(s.substr(static_cast<std::size_t>(from), static_cast<std::size_t>(std::max(0LL, count))))));
            break;
        }
        case 23: f.pop(); break;
        case 24: f.push(typed(std::trunc(f.pop().to_number()), true)); break;
        case 28: { const auto name = f.pop().to_string(); f.push(lookup(name, f)); break; }
        case 29: { const auto value = f.pop(); assign(f.pop().to_string(), value, f); break; }
        case 114: assign(f.pop().to_string(), AptValue::of(0.0), f); break; // PushZeroSetVar: name = 0 (musicplayertest's loop counters)
        case 32: { f.pop(); warn("SetTarget2 is not supported (" + movie.asset->source + ")"); break; }
        case 33: { const auto b = f.pop().to_string(); const auto a = f.pop().to_string(); f.push(AptValue::of(a + b)); break; }
        case 34: case 35: { // GetProperty / SetProperty by index
            static const char* const names[] = {"_x", "_y", "_xscale", "_yscale", "_currentframe", "_totalframes", "_alpha", "_visible",
                                                "_width", "_height", "_rotation", "_target", "_framesloaded", "_name"};
            AptValue value;
            if (op == 35) value = f.pop();
            const auto index = static_cast<std::size_t>(f.pop().to_number());
            const auto target_name = f.pop();
            AptValue target = target_name.to_string().empty() ? (f.target ? AptValue::of(f.target) : f.self) : lookup(target_name.to_string(), f);
            if (index < std::size(names)) {
                if (op == 34) f.push(member_of(target, names[index], nullptr));
                else set_member(target, names[index], value);
            } else if (op == 34) f.push({});
            break;
        }
        case 38: { const auto v = f.pop(); if (host_) host_->trace(v.to_string()); break; }
        case 42: throw std::runtime_error("ActionScript throw: " + f.pop().to_string());
        case 48: { const auto n = f.pop().to_number(); static std::mt19937 rng(0x5ca7e3u); f.push(AptValue::of(n > 0 ? static_cast<double>(rng() % static_cast<std::uint32_t>(n)) : 0.0)); break; }
        case 52: f.push(AptValue::of(0.0)); break; // getTimer: no wall clock inside captures
        case 58: { // Delete(object, name)
            const auto name = f.pop().to_string();
            const auto obj = f.pop();
            bool removed = false;
            if (obj.kind == AptValue::Kind::object && obj.object) removed = obj.object->props.erase(name) > 0;
            f.push(AptValue::of(removed));
            break;
        }
        case 59: { // Delete2(name)
            const auto name = f.pop().to_string();
            bool removed = false;
            for (const auto& s : f.scope) if (s && s->props.erase(name)) { removed = true; break; }
            f.push(AptValue::of(removed));
            break;
        }
        case 60: { // DefineLocal
            const auto value = f.pop();
            const auto name = f.pop().to_string();
            if (f.activation) f.activation->props[name] = value;
            else if (f.target) set_member(AptValue::of(f.target), name, value);
            else global_->props[name] = value;
            break;
        }
        case 65: { // DefineLocal2
            const auto name = f.pop().to_string();
            auto& where = f.activation ? f.activation : f.target;
            if (where && !where->props.contains(name)) where->props[name] = {};
            break;
        }
        case 61: case 91: { // CallFunction / CallFuncAndPop
            const auto name = f.pop().to_string();
            auto args = f.pop_args();
            auto result = call_function(lookup(name, f), std::move(args));
            if (op == 61) f.push(std::move(result));
            break;
        }
        case 62: return f.pop(); // Return
        case 64: { const auto name = f.pop().to_string(); auto args = f.pop_args(); f.push(new_named(name, std::move(args))); break; }
        case 66: { // InitArray
            const auto n = static_cast<std::size_t>(std::max(0.0, f.pop().to_number()));
            std::vector<AptValue> items;
            for (std::size_t k = 0; k < n && k < 65536; ++k) items.push_back(f.pop());
            auto arr = make_array(std::move(items));
            arr->proto = array_proto_;
            f.push(AptValue::of(arr));
            break;
        }
        case 67: { // InitObject
            const auto n = static_cast<std::size_t>(std::max(0.0, f.pop().to_number()));
            auto o = new_object();
            for (std::size_t k = 0; k < n && k < 65536; ++k) { const auto value = f.pop(); o->props[f.pop().to_string()] = value; }
            f.push(AptValue::of(o));
            break;
        }
        case 68: f.push(AptValue::of(type_of(f.pop()))); break;
        case 69: { const auto v = f.pop(); auto* c = v.clip(); bool found = false; f.push(c ? clip_property(*c, "_target", found) : AptValue{}); break; }
        case 70: case 85: { // Enumerate / Enumerate2
            const auto v = f.pop();
            const auto obj = op == 70 ? lookup(v.to_string(), f) : v;
            f.push(AptValue::null_value());
            if (obj.kind == AptValue::Kind::object && obj.object) {
                if (obj.object->is_array) for (std::size_t k = 0; k < obj.object->items.size(); ++k) f.push(AptValue::of(std::to_string(k)));
                for (const auto& [k, value] : obj.object->props) f.push(AptValue::of(k));
            }
            break;
        }
        case 71: { // Add2
            const auto b = f.pop(), a = f.pop();
            if (a.kind == AptValue::Kind::string || b.kind == AptValue::Kind::string)
                f.push(AptValue::of(a.to_string() + b.to_string()));
            else f.push(typed(a.to_number() + b.to_number(), is_integer(a) && is_integer(b)));
            break;
        }
        case 72: { const auto b = f.pop(), a = f.pop(); f.push(compare_less(a, b)); break; }
        case 103: { const auto b = f.pop(), a = f.pop(); f.push(compare_less(b, a)); break; }
        case 73: { const auto b = f.pop(), a = f.pop(); f.push(AptValue::of(loose_equals(a, b))); break; }
        case 102: { const auto b = f.pop(), a = f.pop(); f.push(AptValue::of(same(a, b))); break; }
        case 74: { const auto v = f.pop(); f.push(typed(v.to_number(), is_integer(v))); break; }
        case 75: f.push(AptValue::of(f.pop().to_string())); break;
        case 76: { auto v = f.stack.empty() ? AptValue{} : f.stack.back(); f.push(std::move(v)); break; }
        case 77: if (f.stack.size() >= 2) std::swap(f.stack[f.stack.size() - 1], f.stack[f.stack.size() - 2]); break;
        case 78: { const auto name = f.pop().to_string(); const auto obj = f.pop(); f.push(member_of(obj, name, nullptr)); break; }
        case 79: { const auto value = f.pop(); const auto name = f.pop().to_string(); const auto obj = f.pop(); set_member(obj, name, value); break; }
        case 80: { const auto v = f.pop(); f.push(typed(v.to_number() + 1.0, is_integer(v))); break; }
        case 81: { const auto v = f.pop(); f.push(typed(v.to_number() - 1.0, is_integer(v))); break; }
        case 82: case 93: { // CallMethod / CallMethodPop
            const auto name = f.pop();
            const auto obj = f.pop();
            auto args = f.pop_args();
            auto result = call_method_named(obj, name, std::move(args));
            if (op == 82) f.push(std::move(result));
            break;
        }
        case 83: { // NewMethod
            const auto name = f.pop();
            const auto obj = f.pop();
            auto args = f.pop_args();
            const auto ctor = name.is_undefined() || name.to_string().empty() ? obj : member_of(obj, name.to_string(), nullptr);
            f.push(construct(ctor, args));
            break;
        }
        case 84: { // InstanceOf
            const auto ctor = f.pop();
            const auto obj = f.pop();
            const auto proto = member_of(ctor, "prototype", nullptr);
            bool result = false;
            std::shared_ptr<AptObject> o = obj.kind == AptValue::Kind::object ? obj.object : (obj.clip() ? object_for(*obj.clip()) : nullptr);
            if (o && proto.kind == AptValue::Kind::object)
                for (auto p2 = o->proto; p2 && !result; p2 = p2->proto) result = p2 == proto.object;
            f.push(AptValue::of(result));
            break;
        }
        case 86: case 112: f.push(f.self); break;
        case 88: case 113: f.push(AptValue::of(global_)); break;
        case 89: f.push(AptValue::of(0.0)); break;
        case 90: f.push(AptValue::of(1.0)); break;
        case 96: { const auto b = to_int(f.pop().to_number()); const auto a = to_int(f.pop().to_number()); f.push(AptValue::of(static_cast<double>(a & b))); break; }
        case 97: { const auto b = to_int(f.pop().to_number()); const auto a = to_int(f.pop().to_number()); f.push(AptValue::of(static_cast<double>(a | b))); break; }
        case 98: { const auto b = to_int(f.pop().to_number()); const auto a = to_int(f.pop().to_number()); f.push(AptValue::of(static_cast<double>(a ^ b))); break; }
        case 99: { const auto n = to_int(f.pop().to_number()) & 31; const auto a = to_int(f.pop().to_number()); f.push(AptValue::of(static_cast<double>(static_cast<std::int32_t>(static_cast<std::uint32_t>(a) << n)))); break; }
        case 100: { const auto n = to_int(f.pop().to_number()) & 31; const auto a = to_int(f.pop().to_number()); f.push(AptValue::of(static_cast<double>(a >> n))); break; }
        case 101: { const auto n = to_int(f.pop().to_number()) & 31; const auto a = static_cast<std::uint32_t>(to_int(f.pop().to_number())); f.push(AptValue::of(static_cast<double>(a >> n))); break; }
        case 105: { // Extends(subclass, superclass)
            const auto superclass = f.pop();
            const auto subclass = f.pop();
            if (subclass.kind != AptValue::Kind::object || !subclass.object) break;
            auto proto = new_object();
            const auto super_proto = member_of(superclass, "prototype", nullptr);
            proto->proto = super_proto.kind == AptValue::Kind::object ? super_proto.object : object_proto_;
            proto->props["__constructor__"] = superclass;
            proto->props["constructor"] = subclass;
            subclass.object->props["prototype"] = AptValue::of(proto);
            break;
        }
        case 115: f.push(AptValue::of(true)); break;
        case 116: f.push(AptValue::of(false)); break;
        case 117: case 118: f.push({}); break;
        case 119: p += 4; break; // TraceStart
        case 129: { align(); const auto frame = u32(p); p += 4; if (auto* t = timeline()) t->goto_frame(frame, false); break; }
        case 140: { align(); const auto label = cstring(u32(p)); p += 4; if (auto* t = timeline()) t->goto_label(label, false); break; }
        case 159: { // GotoFrame2
            align();
            const auto flags = u32(p);
            p += 4;
            const auto frame = f.pop();
            if (auto* t = timeline()) {
                const bool play = (flags & 1u) != 0;
                if (frame.kind == AptValue::Kind::string && t->frame_of_label(frame.text)) t->goto_label(frame.text, play);
                else t->goto_frame(static_cast<std::uint32_t>(std::max(1.0, frame.to_number()) - 1.0), play);
            }
            break;
        }
        case 135: { align(); const auto r = u32(p); p += 4; f.registers[r & 255u] = f.stack.empty() ? AptValue{} : f.stack.back(); break; }
        case 185: f.push(f.registers[bytes[p++]]); break;
        case 136: case 150: {
            align();
            const auto count = u32(p), table = u32(p + 4);
            p += 8;
            if (op == 136) f.dictionary.clear();
            for (std::uint32_t k = 0; k < count; ++k) {
                const auto value = constant(u32(table + k * 4));
                if (op == 136) f.dictionary.push_back(value.to_string());
                else f.push(value);
            }
            break;
        }
        case 142: define_function(true); break;
        case 155: define_function(false); break;
        case 153: { align(); const auto d = static_cast<std::int32_t>(u32(p)); p += 4; branch(d); break; }
        case 157: { align(); const auto d = static_cast<std::int32_t>(u32(p)); p += 4; if (f.pop().to_boolean()) branch(d); break; }
        case 184: { align(); const auto d = static_cast<std::int32_t>(u32(p)); p += 4; if (!f.pop().to_boolean()) branch(d); break; }
        case 161: { align(); f.push(AptValue::of(cstring(u32(p)))); p += 4; break; }
        case 162: f.push(AptValue::of(dict(bytes[p++]))); break;
        case 163: { const auto k = (std::size_t{bytes[p]} << 8) | bytes[p + 1]; p += 2; f.push(AptValue::of(dict(k))); break; }
        case 164: { align(); const auto name = cstring(u32(p)); p += 4; f.push(lookup(name, f)); break; }
        case 165: { align(); const auto name = cstring(u32(p)); p += 4; const auto obj = f.pop(); f.push(member_of(obj, name, nullptr)); break; }
        // PushString<op>: push the operand string, then run <op> (SetVariable / SetMember take it as the value).
        case 166: { align(); const auto value = AptValue::of(cstring(u32(p))); p += 4; assign(f.pop().to_string(), value, f); break; }
        case 167: { align(); const auto value = AptValue::of(cstring(u32(p))); p += 4; const auto name = f.pop().to_string(); set_member(f.pop(), name, value); break; }
        case 174: f.push(lookup(dict(bytes[p++]), f)); break;
        case 175: { const auto obj = f.pop(); f.push(member_of(obj, dict(bytes[p++]), nullptr)); break; }
        case 176: { const auto name = dict(bytes[p++]); auto args = f.pop_args(); call_function(lookup(name, f), std::move(args)); break; }
        case 178: { const auto name = dict(bytes[p++]); const auto obj = f.pop(); auto args = f.pop_args(); call_method(obj, name, args); break; }
        case 180: { f.push(AptValue::of(static_cast<double>(std::bit_cast<float>(u32(p))))); p += 4; break; }
        case 181: f.push(typed(static_cast<double>(static_cast<std::int8_t>(bytes[p++])), true)); break; // push byte / short / long: integers
        case 182: { const auto v = static_cast<std::int16_t>((bytes[p] << 8) | bytes[p + 1]); p += 2; f.push(typed(static_cast<double>(v), true)); break; }
        case 183: { f.push(typed(static_cast<double>(static_cast<std::int32_t>(u32(p))), true)); p += 4; break; }
        default:
            warn("unsupported ActionScript opcode " + std::to_string(op) + " at 0x" + [&] { char b[16]; std::snprintf(b, sizeof b, "%zx", at); return std::string(b); }() +
                 " in " + movie.asset->source);
            return {};
        }
    }
    return {};
}

} // namespace skate3::assets
