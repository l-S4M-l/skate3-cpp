#pragma once

#include "skate3/assets/apt_renderer.hpp"
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::assets {

// ==== names without case ==== TU3's Apt compares every name without case (RECOVERED): a member, a method, a variable and a
// child clip are all looked up through AptNativeHash::Lookup 82E81968 -> EAStringC::CalculateHashValue 82E63868 (folds 'A'..'Z'
// to lower case before hashing) and AptNativeHash::HashFindKey 82E82070 (EAStringC::EqualNoCaseHash); AptNativeHash::Set
// 82E81710 compares with EqualNoCase; AptValue::findChild 82E61D88 and AptActionInterpreter::getVariable 82E69E18 use the
// same Lookup. The retail movies rely on it: objectquickmenu clears the Cursor Speed slider's "#TBD SUBTITLE" placeholder
// with `mCursorSpeed.SetSubTitle("#")` while controls/highlight_slider defines `SetSubtitle`. (AptInstance::child already
// matches clip names this way.) The first spelling a name is stored under is the one an enumeration returns.
struct AptNameLess {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept {
        const auto fold = [](char c) { return static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c + 32 : c); };
        const std::size_t n = a.size() < b.size() ? a.size() : b.size();
        for (std::size_t i = 0; i < n; ++i)
            if (const auto x = fold(a[i]), y = fold(b[i]); x != y) return x < y;
        return a.size() < b.size();
    }
};

// ActionScript 2 object: plain objects, arrays, functions (bytecode or native), prototypes
// and the MovieClip objects that wrap display instances.
struct AptObject {
    std::map<std::string, AptValue, AptNameLess> props;
    std::shared_ptr<AptObject> proto; // __proto__
    AptInstance* clip{};              // MovieClip/TextField binding; cleared when the instance dies

    bool is_array = false;
    std::vector<AptValue> items;

    // Bytecode function (DefineFunction / DefineFunction2).
    struct Code {
        const AptMovieContext* movie{};
        std::size_t start{}, length{};
        bool v2{};
        std::uint32_t flags{};
        std::vector<std::pair<std::uint8_t, std::string>> params; // (register, name); register 0 = by name
        std::vector<std::string> dictionary;                     // constant pool in effect at definition
        std::vector<std::shared_ptr<AptObject>> scope;           // scope chain at definition
    };
    std::shared_ptr<const Code> code;
    using Native = std::function<AptValue(const AptValue& self, std::span<const AptValue> args)>;
    Native native;

    // `super` objects: method lookups start at `proto`, calls run `super_ctor`, both on `bound_this`.
    bool is_super = false;
    std::shared_ptr<AptObject> super_ctor;
    AptValue bound_this;

    bool callable() const { return code || native; }
};

// The per-player ActionScript runtime: _global, the builtin classes the front-end movies use,
// registerClass bindings, and a bytecode interpreter for frame scripts, clip events and class code.
class AptScript {
public:
    AptScript(AptPlayer&, AptHost*);
    AptScript(const AptScript&) = delete;
    AptScript& operator=(const AptScript&) = delete;

    // Runs every init action of the movie and its imports once (class definitions, registerClass).
    void load_movie(const AptMovieContext&);
    void run_frame_action(AptInstance& timeline, std::uint32_t offset);
    // A placed instance: bind its registered class (or MovieClip), run clip events and the constructor.
    void on_created(AptInstance&, const AptPlacement&);
    void on_destroyed(AptInstance&);

    std::shared_ptr<AptObject> object_for(AptInstance&);
    AptValue get_member(const AptValue& object, const std::string& name);
    void set_member(const AptValue& object, const std::string& name, const AptValue& value);
    AptValue call_method(const AptValue& object, const std::string& name, std::span<const AptValue> args);
    AptValue call(const AptValue& function, const AptValue& self, std::span<const AptValue> args);

    const std::shared_ptr<AptObject>& global() const { return global_; }
    static std::shared_ptr<AptObject> make_array(std::vector<AptValue> items);
    static std::string number_to_string(double);

private:
    struct Frame;
    AptValue execute(const AptMovieContext&, std::size_t start, std::size_t end, Frame&);
    AptValue invoke(const std::shared_ptr<AptObject>& fn, const AptValue& self, std::span<const AptValue> args,
                    const std::shared_ptr<AptObject>& home);
    AptValue construct(const AptValue& ctor, std::span<const AptValue> args);
    AptValue lookup(const std::string& name, Frame&);
    void assign(const std::string& name, const AptValue& value, Frame&);
    AptValue member_of(const AptValue& object, const std::string& name, std::shared_ptr<AptObject>* home);
    std::shared_ptr<AptObject> new_object(std::shared_ptr<AptObject> proto = {});
    std::shared_ptr<AptObject> native_function(AptObject::Native);
    AptValue clip_property(AptInstance&, const std::string& name, bool& found);
    bool set_clip_property(AptInstance&, const std::string& name, const AptValue& value);
    void install_builtins();
    void warn(std::string);

    AptPlayer& player_;
    AptHost* host_;
    std::shared_ptr<AptObject> global_, object_proto_, function_proto_, array_proto_, clip_proto_;
    std::map<std::pair<const AptMovieContext*, std::string>, AptValue> registered_; // registerClass
    std::vector<const AptMovieContext*> loaded_;
    const AptMovieContext* loading_{};
    unsigned depth_ = 0;
};

} // namespace skate3::assets
