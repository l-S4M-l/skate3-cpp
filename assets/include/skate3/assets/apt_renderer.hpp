#pragma once

#include "skate3/assets/apt.hpp"
#include "skate3/assets/apt_localization.hpp"
#include "skate3/render/render_resolution.hpp"
#include "skate3/render/ui.hpp"
#include <array>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::assets {

struct AptTextureBinding { std::uint32_t slot{}, width{}, height{}; };
struct AptFontLayout { float scale_x{},scale_y{},offset_x{},offset_y{}; };
struct AptFontBinding { AptBitmapFont metrics; AptTextureBinding atlas; std::optional<AptFontLayout> native_layout; };

// SkateAptString TU3 82CA14D0: up to sixteen <B:name> insertions.
// Private markers are layout-only; the ActionScript text remains untouched.
struct AptButtonText { std::u16string text; std::map<char16_t, std::string> images; };
AptButtonText format_apt_button_text(std::u16string_view);

// Widescreen fix (render/render_resolution.hpp): the image every AptPlayer lays its stage out on, set by the host
// every frame from the internal render extent. TU3 only has 16:9 and a 4:3 mode; in 4:3 its Apt camera keeps the
// stage's 720-line scale and centres it (stage x 160..1120 shown, AptRenderingIntegration 825D3D00) and the engine
// calls main.apt SetScreenEdgeOffset("136") (825D95E0), which the movies add to / subtract from their edge-anchored
// clips (HUD mScreen._x, panel.apt's left / right placement). Any aspect does the same here: render() keeps the
// stage at the image's full height, centred (render::frame_x_scale), and hosts answer _global.Screen_EdgeOffset
// with apt_screen_edge_offset() (menus) or apt_hud_edge_offset() (gameplay HUD). Full-stage untextured shapes
// (dimmers) are widened to the whole image on wider screens. At 16:9 (the default) all of it is exactly the
// original: identical positions, offset 0.
void set_apt_screen(render::Extent internal);
render::Extent apt_screen(); // the current extent (custom-control drawing maps stage x the same way)
// Screen_EdgeOffset in stage units, extended to any aspect. RECOVERED for 16:9 (0) and 4:3 (136 = 160 - (96 - 72):
// the 160 crop less the change of main.apt's k_SafeFrameLeft 96, 7.5% of 1280, to 7.5% of the 960 shown). INFERRED:
// the same rule for any shown width V = 720 * aspect, (1280 - V) / 2 - (96 - 0.075 V), whole units as the engine
// passes them (16:10: 54; 21:9 1706 wide: -181, negative = towards the screen edges). For the gameplay HUD movies
// (trickdisplay2, hudphonelist, actionoverlay2: plain +/- offset on their edge clips), so wider screens put them at
// the screen edges. Movies read the value when they build their layout.
double apt_hud_edge_offset();
// The menus' / front end's value: TU3's own (positive below 16:9, 0 at 16:9) and 0 on wider screens, which keep the
// 16:9 layout centred. Some FE scripts only work with the offsets TU3 used: createskater moves mRotateSkater by
// -2 * offset (its parent is not moved), which a negative offset pushes off the right edge.
double apt_screen_edge_offset();
// ==== language ==== the game's language (TU3 LanguageManager::mCurrentLanguage, FELanguage.GetLanguage; Flash string compares are
// case-insensitive, the movies test lowercase names): english, french, italian, german, spanish or dutch. The boot's language select
// (FE state 47) sets it; process-wide like the LanguageManager singleton. Default english.
const std::string& apt_language();
void set_apt_language(std::string language);

struct AptMovieContext;
struct AptImportedCharacter {
    std::shared_ptr<const AptMovieContext> movie;
    std::uint32_t character_id{};
};
// One loaded movie: its authored files plus the resolved imports, texture slots and fonts.
struct AptMovieContext {
    std::shared_ptr<const AptAsset> asset;
    std::shared_ptr<const AptGeometry> geometry;
    std::map<std::int32_t, AptTextureBinding> texture_slots;
    std::map<std::string, AptFontBinding> fonts; // by bmpFont family name
    std::string fallback_font;                    // used for families without a bmpFont
    std::map<std::uint32_t, AptImportedCharacter> imports;
    const AptLocalization* localization{};
    // Optional owner for movies that outlive their frontend host during district loading.
    std::shared_ptr<const AptLocalization> localization_owner;
    // Export name of a character (registerClass binds AS2 classes to these), or empty.
    std::string_view export_name(std::uint32_t character_id) const;
};

// Placement colour transform, channels in RGBA order (APT stores ARGB words).
struct AptColourTransform {
    std::array<float, 4> mul{1.f, 1.f, 1.f, 1.f};
    std::array<float, 4> add{};
    static AptColourTransform from_words(std::uint32_t scale, std::uint32_t bias);
    AptColourTransform then(const AptColourTransform& inner) const; // this applied after inner
};

class AptInstance;
struct AptObject; // ActionScript object (apt_script.hpp)

// ActionScript 2 value. Objects the movies do not define themselves (`_global.ScreenManager`,
// `_global.Game`, ...) are "paths" that the host resolves.
struct AptValue {
    enum class Kind { undefined, null, boolean, number, string, instance, path, object } kind{Kind::undefined};
    bool boolean{};
    double number{};
    std::string text; // string value (UTF-8) or path
    AptInstance* instance{};
    std::shared_ptr<AptObject> object;
    // A number made from an integer (TU3: an AptInteger, not an AptFloat). Kept by copies (array items, arguments); a number
    // the script computes is a plain double. Only natives that TU3 switches on the parameter's type read it
    // (Sk8::FE::AptBaseCmdTranslator::GetParamType: 0 integer, 1 float; e.g. SwatchRenderer_SetColour 825A6038).
    bool integer{};
    static AptValue of(bool v) { AptValue r; r.kind = Kind::boolean; r.boolean = v; return r; }
    static AptValue of(double v) { AptValue r; r.kind = Kind::number; r.number = v; return r; }
    static AptValue of(int v) { AptValue r = of(static_cast<double>(v)); r.integer = true; return r; }
    static AptValue of(std::string v) { AptValue r; r.kind = Kind::string; r.text = std::move(v); return r; }
    static AptValue of(const char* v) { return of(std::string(v)); }
    static AptValue of(AptInstance* v) { AptValue r; r.kind = Kind::instance; r.instance = v; return r; }
    static AptValue of(std::shared_ptr<AptObject> v) { AptValue r; r.kind = v ? Kind::object : Kind::null; r.object = std::move(v); return r; }
    static AptValue null_value() { AptValue r; r.kind = Kind::null; return r; }
    static AptValue path(std::string v) { AptValue r; r.kind = Kind::path; r.text = std::move(v); return r; }
    bool is_undefined() const { return kind == Kind::undefined; }
    double to_number() const;
    std::string to_string() const;
    bool to_boolean() const; // SWF 7+ rules: non-empty strings are true
    AptInstance* clip() const; // the display instance an object/instance value refers to, if any
};

// Native side of the movies. Frame scripts and class code call out through this for objects
// the movies do not define; registerClass-bound classes may be replaced by native ports.
class AptHost {
public:
    virtual ~AptHost() = default;
    // Return true when a native port replaces the movie's registered ActionScript class.
    virtual bool construct(AptInstance&, std::string_view /*export_name*/) { return false; }
    // A non-undefined result replaces `new class_name(...)` (native screen class ports).
    virtual AptValue new_object(AptInstance& /*caller*/, std::string_view /*class_name*/, std::span<const AptValue>) { return {}; }
    virtual AptValue get(const AptValue& object, std::string_view member) { return AptValue::path(object.text + "." + std::string(member)); }
    virtual void call(const AptValue& /*object*/, std::string_view /*method*/, std::span<const AptValue>) {}
    // A `_global` member the movies do not define themselves (native FE objects such as
    // ScreenManager or FEChallengeMap). Undefined by default.
    virtual AptValue global(std::string_view /*name*/) { return {}; }
    // Method call on a host path that returns a value (FEChallengeMap.GetStuffMenuItems ...).
    virtual AptValue invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
        call(object, method, args);
        return {};
    }
    // Texture shown by an image_renderer component whose render clip is named `name`
    // (Game.ImageRenderer_Load binds an image to the clip's reserved index).
    virtual const AptTextureBinding* image_texture(std::string_view /*name*/) const { return nullptr; }
    // MapRenderComponent (the challenge map's native icon group, CustomControlRender 0x825D4828 -> 0x8268D960): textured
    // squares centred on stage positions, drawn in order. (anchor_x, anchor_y) is the component clip's stage translation.
    struct MapIcon { const AptTextureBinding* texture = nullptr; float x = 0.f, y = 0.f, size = 32.f; };
    virtual std::vector<MapIcon> map_icons(float /*anchor_x*/, float /*anchor_y*/) const { return {}; }
    // skate.Park's Feng Shui bars: the custom controls "FungShui" (terrain) / "FungShuiDynamic" (smackables) of objectdropper.apt,
    // drawn natively by 0x825119C8 (via CustomControlRender 0x825D4828) from (fill, extension); nullopt = not drawn.
    virtual std::optional<std::array<float, 2>> feng_shui_bar(bool /*dynamic*/) const { return std::nullopt; }
    // Other custom controls (AptRenderingIntegration::CustomControlRender 0x825D4828 dispatches on the `_type` hash), drawn
    // natively in the control's own slot of the display list: AptRenderItemCustomControl::CopyFromSprite 0x82E84768 puts the
    // control in place of its sprite and AptRenderListSet::Render 0x82E85D00 draws the render list in order, so whatever the
    // movie places above the control covers it. `place` maps the control's local units to a clip-space vertex (its world
    // matrix and the widescreen frame); `alpha` is the control's concatenated colour-scale alpha (ColourScale.a, set through
    // pfnSetColourTransform 0x825D4138). Return true when the host drew the type.
    struct CustomControlDraw {
        float alpha = 1.f;
        std::function<void(float x, float y, render::UiVertex&)> place;
        std::vector<render::UiVertex>& vertices;
        std::vector<render::UiBatch>& batches;
    };
    virtual bool custom_control(std::string_view /*type*/, const CustomControlDraw&) const { return false; }
    // Trace output from the movies.
    virtual void trace(std::string_view) {}
    // ==== FE text ==== true: every string this host's movies put in a text field is drawn by TU3's rule (AptInstance::
    // set_field_text): '#' = literal, anything else = localizer id, unknown id = blank. A host says so once each of its natives
    // that feeds a text field returns what TU3's returns (a "#" literal or an id). false (HOST, staged): text a script sets is
    // drawn as the port drew it before 2026-11-13 (unmarked text that is no "ID_" key is shown as it is), because the port's
    // natives of that screen have not been checked; the authored text follows TU3's rule in every movie either way.
    virtual bool strict_field_text() const { return false; }
};

class AptPlayer;

// A placed character: sprite/animation timelines keep their own playhead, as in Flash.
class AptInstance {
public:
    AptInstance() = default;
    AptInstance(const AptInstance&) = delete;
    AptInstance& operator=(const AptInstance&) = delete;
    ~AptInstance();
    const AptMovieContext& movie() const { return *movie_; }
    std::uint32_t character_id() const { return character_id_; }
    const AptCharacter* character() const;
    const std::string& name() const { return name_; }
    std::int32_t depth() const { return depth_; }
    AptInstance* parent() const { return parent_; }
    AptPlayer& player() const { return *player_; }

    // Child by instance name, or a dotted path of names ("mColumnAnim.mColumn.mSubcat0").
    AptInstance* child(std::string_view name) const;
    AptInstance* find(std::string_view path);
    template <class F> void for_each_child(F&& f) const { for (const auto& [d, c] : children_) f(*c); }

    // Timeline control (MovieClip.gotoAndPlay etc.). Unknown labels are ignored like Flash.
    std::uint32_t current_frame() const { return frame_; }
    std::uint32_t frame_count() const;
    bool playing() const { return playing_; }
    std::optional<std::uint32_t> frame_of_label(std::string_view) const;
    void goto_frame(std::uint32_t frame, bool play);
    void goto_label(std::string_view label, bool play);
    void play() { playing_ = true; }
    void stop() { playing_ = false; }

    // Display properties. Writing a transform property detaches it from the timeline.
    float x() const { return matrix_.tx; }
    float y() const { return matrix_.ty; }
    float xscale() const; // percent
    float yscale() const;
    void set_x(float);
    void set_y(float);
    void set_xscale(float percent);
    void set_yscale(float percent);
    float alpha() const { return colour_.mul[3] * 100.f; }
    void set_alpha(float percent);
    bool visible() const { return visible_; }
    void set_visible(bool v) { visible_ = v; }
    float width() const;  // _width: bounds in the parent's space
    float height() const;
    void set_width(float);
    const AptMatrix& matrix() const { return matrix_; }
    const AptColourTransform& colour() const { return colour_; }

    // Dynamic text fields.
    bool is_text() const;
    const std::u16string& text() const { return text_; }
    void set_text(std::u16string);
    void set_text(std::string_view ascii);
    // ==== FE text ==== The string a text field holds, shown as the game shows it: `raw` is what the movie authored (the
    // character's initial text) or what its script assigned to `text` / `htmlText`; `wide` the same text decoded.
    // TU3's Apt text renderer 82CA14D0 (RECOVERED): a string that starts with '#' is a literal, drawn without the '#'; ANY
    // other string is the localizer id it hashes to (33 h + c from -1 -> LocalizerManager::GetPackedString 8290C1C0), and an
    // id the string tables do not hold gives LocalizerManager::mDefaultStringFormat, " ". So unmarked text that is not an id
    // is never drawn: authored placeholders, and natives that return text without the '#'.
    // `origin` ("initial" / "script") names the path in the SKATE3_TEXT_AUDIT trace. HOST: a movie without string tables
    // (tests, tools) draws the string as it is.
    void set_field_text(std::string_view raw, const std::u16string& wide, std::string_view origin);
    // The field's own string, which a script reads back from `text` / `htmlText`: TU3 keeps the string the field was given (the
    // id, or the '#' literal) and applies the localization and the '#' rule only when it draws. So a script that copies one
    // field's text into another copies the id, not the words. Only in a strict host's movies (AptHost::strict_field_text);
    // nullopt everywhere else: the script reads `read_back_text`.
    const std::optional<std::string>& field_string() const { return field_string_; }
    // What `text` reads back when the field holds no field_string: the text the port's earlier rule showed (so a movie whose
    // host is not strict yet runs its script exactly as before), which is the drawn text unless TU3's rule blanked or
    // localized the authored text.
    const std::u16string& read_back_text() const { return legacy_read_ ? *legacy_read_ : text_; }
    // HOST switch SKATE3_TEXT_RULE, read once per process, for A / B runs: "old" = the port's earlier rule everywhere (also for
    // authored text), "tu3" = TU3's rule in every host's movies (what flipping every host to strict would show).
    enum class TextRule { staged, old, tu3 };
    static TextRule text_rule();
    void set_text_colour(std::uint32_t rgb);
    // AS2 TextField autoSize: preserve the selected horizontal anchor as text changes.
    void set_auto_size(std::string_view mode);
    std::string_view auto_size()const{return auto_size_;}
    void set_auto_size_left(bool v) { set_auto_size(v?"left":"none"); }
    bool auto_size_left() const { return auto_size_=="left"; }
    // TextField.wordWrap: the authored flag until a script sets it (popup/sk8popup turns it on for its createTextField body).
    bool word_wrap() const;
    void set_word_wrap(bool v) { word_wrap_ = v; }
    // TextField.multiline: the authored flag until a script sets it (AptCIH::EnsureStringAllocated 82E59760 passes it as
    // AptAllocateStringParameters.bMultiline, flag bit 0; wordWrap is bit 1).
    bool multiline() const;
    void set_multiline(bool v) { multiline_ = v; }
    // TextFormat.align (0 left, 1 right, 2 center, 3 justify, as the authored field's alignment) once setTextFormat gives one.
    std::uint32_t text_alignment() const;
    void set_text_alignment(std::uint32_t a) { text_alignment_ = a; }
    float text_width() const; // laid-out width of the current text, without gutters
    float text_height() const; // TextField.textHeight
    std::vector<std::u16string> text_lines() const; // shared measured/rendered wrapping
    unsigned text_max_scroll() const;
    unsigned text_scroll() const { return (std::min)(text_scroll_,text_max_scroll()); }
    void set_text_scroll(unsigned value) { text_scroll_=(std::max)(1u,(std::min)(value,text_max_scroll())); }
    // TextField.setTextFormat: font family, size (pixels) and colour overrides.
    void set_text_format(std::optional<std::string> family, std::optional<float> size, std::optional<std::uint32_t> rgb);
    void set_name(std::string name) { name_ = std::move(name); }
    float rotation() const; // degrees
    void set_rotation(float degrees);

    // Timeline variables (DefineLocal) and the attached native class port.
    std::map<std::string, AptValue> variables;
    std::shared_ptr<void> native;
    // The instance's ActionScript object (MovieClip / registered class), created by the player.
    std::shared_ptr<AptObject> script;
    std::shared_ptr<AptCharacter> synthetic_; // createEmptyMovieClip / createTextField: a character made at run time

private:
    friend class AptPlayer;
    friend class AptScript;
    struct Bounds { float x0, y0, x1, y1; bool empty = true; void add(float x, float y); };
    Bounds local_bounds() const;
    const AptFontBinding* font() const;
    float text_scale(bool vertical=false) const;

    AptPlayer* player_{};
    const AptMovieContext* movie_{};
    std::uint32_t character_id_{};
    std::uint32_t placed_id_{}; // id in the parent's movie before import resolution
    std::uint64_t born_tick_{};
    AptInstance* parent_{};
    std::string name_;
    std::string placed_name_; // the name its placement / createEmptyMovieClip gave it; a script's _name leaves it (child)
    std::int32_t depth_{}, clip_depth_{};
    AptMatrix matrix_;
    AptColourTransform colour_;
    float ratio_{};
    bool visible_ = true, script_matrix_ = false, script_colour_ = false;
    std::uint32_t frame_{};
    bool playing_ = true;
    std::map<std::int32_t, std::unique_ptr<AptInstance>> children_;
    std::u16string text_;
    std::optional<std::string> field_string_; // set_field_text, strict host: the string the field was given (what `text` reads back)
    std::optional<std::u16string> legacy_read_; // set_field_text, other hosts: what `text` reads back when it is not the drawn text
    bool literal_blank_line_ = false;
    unsigned text_scroll_ = 1;
    std::optional<std::uint32_t> text_colour_;
    std::optional<std::string> font_family_;
    std::optional<float> font_size_;
    std::string auto_size_="none";
    std::optional<bool> word_wrap_;
    std::optional<bool> multiline_;
    std::optional<std::uint32_t> text_alignment_;
    void resize_text_anchor(float previous_width);
};

class AptScript;

// Retained APT movie: owns the instance tree, advances timelines one frame per tick and
// emits UI triangles. Class code is not interpreted; registerClass-bound classes are
// native ports supplied by the host.
class AptPlayer {
public:
    AptPlayer(std::shared_ptr<const AptMovieContext> root, AptHost* host);
    AptPlayer(const AptPlayer&) = delete;
    AptPlayer& operator=(const AptPlayer&) = delete;
    ~AptPlayer();

    AptInstance& root() { return *root_; }
    const AptMovieContext& movie() const { return *movie_; }
    std::uint32_t milliseconds_per_frame() const;
    void advance();       // one timeline tick for every playing instance, then frame scripts
    void flush_actions(); // run frame scripts queued by gotos since the last flush
    // Appends this movie's triangles; positions map the movie stage onto clip space.
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;

    // Diagnostics: unsupported features met while playing (masks, unknown opcodes...).
    const std::vector<std::string>& warnings() const { return warnings_; }

    // ActionScript entry points for the host: read a timeline variable (`screen` on the root),
    // call a method on a script value (screen.SetState(n)), and MovieClip.attachMovie.
    AptValue variable(AptInstance& timeline, std::string_view name);
    AptValue global_member(std::string_view name); // _global.<name> as the movies set it (e.g. _global.MeterForManualing)
    AptValue global_object(); // _global itself (call_method(global_object(), "Chyron_Display", ...) runs a _global function)
    AptValue call_method(const AptValue& object, std::string_view method, std::span<const AptValue> args);
    AptInstance* attach(AptInstance& parent, std::string_view linkage, std::string name, std::int32_t depth);
    // MovieClip.createEmptyMovieClip / createTextField: a child with a run-time character (an empty sprite, or a
    // dynamic text field of the given box at x, y in the parent).
    AptInstance* create_runtime(AptInstance& parent, std::string name, std::int32_t depth, std::shared_ptr<AptCharacter>, float x, float y);
    void remove(AptInstance& instance);
    AptHost* host() const { return host_; }

private:
    friend class AptInstance;
    friend class AptScript;
    std::unique_ptr<AptInstance> create(AptInstance* parent, const AptMovieContext&, const AptPlacement&);
    void apply_frame(AptInstance&, std::uint32_t frame);
    void rebuild_to(AptInstance&, std::uint32_t frame);
    void enter(AptInstance&, std::uint32_t frame, bool run_actions);
    void advance(AptInstance&);
    void queue_actions(AptInstance&, std::uint32_t frame);
    void run_action(AptInstance&, std::uint32_t offset);
    void warn(std::string);
    void emit(const AptInstance&, const AptMatrix&, const AptColourTransform&,
              std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;

    std::shared_ptr<const AptMovieContext> movie_;
    AptHost* host_{};
    std::unique_ptr<AptScript> script_;
    std::unique_ptr<AptInstance> root_;
    struct Pending { AptInstance* instance; std::uint32_t offset; };
    std::vector<Pending> pending_;
    Pending running_{nullptr, 0}; // the frame action being run (a goto to its own frame does not queue it again)
    std::vector<std::string> warnings_;
    std::uint64_t tick_ = 1;
    bool destroying_ = false;
};

} // namespace skate3::assets
