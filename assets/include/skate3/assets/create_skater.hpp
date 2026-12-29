// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Edit Skaters > Edit Skater: TU3's Create-A-Skater front end (Sk8::FE::FrontEndState_CaC, FE state 15) run on the retail
// cas/createskater movie, with the part database, record, filters and menu tables it uses. Evidence and addresses:
// research/CREATE_A_SKATER.md. Data, read at run time: the part database (createacharacter.big + DLC, cas_sources.hpp) and the
// Attrib collections (db.big, AttribDb below); the thumbnails private/menu/cas/thumbs/ (tools/cas/cas_export.py).
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/assets/retail_screen.hpp"
#include "skate3/assets/save_cac.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>

namespace skate3::assets {
struct CasDb;
struct CasSources;
class AttribDatabase;
// db.big's schema + skatercollections vault (game_data.hpp load_attrib_database) with both summary reports' names
// (skaterschema_ and skatercollections_summaryreport.txt): the database AttribDb reads its collections and names from.
AttribDatabase load_cas_attrib_database(const std::filesystem::path& db_big);
}

namespace skate3::assets::cac {

// Sk8::CAC::PARTSLOT (CACPartDB::mPartSlotNames 0x82FCA0A0).
enum Slot : int {
    arm, leg, hair, rostral, torso, feet, accessory, equipment, skeleton, organ, misc, skate_board, skate_truck, skate_wheel, beard,
    pants, underwear, sock, hat, belt, glasses, wrist_item, inner_torso, outer_torso, piercings, jewellery, slot_count
};
const char* slot_name(int slot);
// The u8 fields after ComponentType (CACPart +36..+68, CACPart::SetUp 0x82DDE1B8); 1 set, 0 clear, 0xFF missing.
enum Flag : int { is_colourizable, is_default, is_default_wear_style, is_layered_type, is_logoable, is_necklace_removed, is_skinned,
                  is_tattoo_viewing_choice, is_used_in_game, flag_count };
// The u16 string fields (CACPart +72 + 4 * field), ids into PartDb::strings; 0xFFFF missing.
enum Field : int {
    alternate_material_name, arm_model_required, arm_model_type, cost_category, costume_id, deck_colour, description_id, dlc_id,
    eyebrow_colour, eyebrow_style, eye_colour, facial_hair_colour, facial_hair_style, gender, hairline_shadow_colour,
    hairline_shadow_style, hair_model_type, hair_style, hat_orientation, hat_type, inner_cut_type, inner_cut_type_required,
    leg_model_required, leg_model_type, location, manufacturer_id, material_variant_name, model_name, outer_torso_material,
    outer_torso_model, requires_hairline_shadow_style, requires_hair_model_type, requires_removal_of_components,
    requires_sock_style, skin_normal, skin_tone, sock_style, sponsor_unlock, style_subcategory, supports_wrist_item,
    tattoo_category, top_type, unlock, wear_style, field_count
};
constexpr std::uint16_t missing16 = 0xFFFF;
constexpr std::uint8_t missing8 = 0xFF;

struct Part {
    int index = -1, slot = 0;
    std::string model, material;            // asset ids (hex), the build's selection
    std::uint32_t cost = 0xFFFFFFFFu;       // 0xFFFFFFFF missing
    std::array<std::uint8_t, flag_count> flags{};
    std::array<std::uint16_t, field_count> fields{};
    std::array<std::array<float, 4>, 5> stamp{}; // StampBorderConstraint, StampUVConstraintQ1..Q4
    std::string thumbnail;                  // "<gender>/<slot>/<model>_<material>" ('*' = the skater's gender: GetThumbnailPath)
    bool flag(Flag f) const { return flags[f] != 0 && flags[f] != missing8; }
};

// Sk8::CAC::CACPartDB over the authored part database.
class PartDb {
public:
    bool load(const std::filesystem::path& parts_txt);
    // ==== DLC ==== the same rows straight from a parsed cas_db (tools/cas/cas_export.py's export order and fields: comp -> mod ->
    // LOD 0 matvar; the model's cas ud overlaid by the material's non-empty ones), e.g. the newest DLC database (cas_sources.hpp).
    // mounted: the cas_db versions present (0 base, 10, 12, 15 ...), loaded: the one this database is (GetParts' DlcID check).
    // Not TU3's table: the .xml lists two pedestrian_low variants the game has no part for, in another order, and spells some
    // values differently ("on" / "no" where TU3 has "1" / "0"); Edit Skater uses load_recipe.
    bool load(const CasDb& db, std::vector<int> mounted = {0}, int loaded = 0);
    // CACPartDB::Initialize 0x82DDC668 over the binary cas_db .recipe TU3 loads (CasSources::part_recipe): its string container
    // and part table (RawPartDataV6 records in the game's order: slot, then model and material descending), with the load-time
    // part hacks (sub_82DDD2F8). Throws on a malformed file. research/CREATE_A_SKATER.md "Part database".
    bool load_recipe(std::span<const std::uint8_t> recipe, std::vector<int> mounted = {0}, int loaded = 0);
    // CASSimManager::GetParts 0x825368A8 / sub_825806C8: a part with a DlcID is listed only when a cas_db of that version is
    // mounted and it is not above the loaded one (DlcID 1 and 4 parts of the DLC databases never are: no pack ships them).
    bool dlc_owned(const Part&) const;
    std::vector<Part> parts;
    std::array<std::vector<int>, slot_count> by_slot;
    const std::string& string(std::uint16_t id) const; // GetString ("" for missing)
    std::uint16_t index(std::string_view text) const;  // CACDBStringContainer::GetIndex (missing16 if absent)
    const std::string& text(const Part& p, Field f) const { return string(p.fields[f]); }
    const Part* find(std::string_view model, std::string_view material) const;
    enum Gender { male, female, unisex };
    Gender gender(const Part&) const; // GetGender: "female" / "male", anything else unisex
    std::uint16_t wear_style_group(const Part&) const; // GetWearStyleGroupID: StyleSubcategory (hats: their material variant)
    std::vector<int> wear_style_parts(const Part&) const; // GetAllPartsInWearStyleGroup
    bool empty() const { return parts.empty(); }
private:
    void clear();
    void add(Part p);
    std::uint16_t intern(const std::string& v);
    std::vector<std::string> strings_;
    std::unordered_map<std::string, std::uint16_t> ids_;
    std::unordered_map<std::string, int> by_id_;
    std::vector<int> mounted_{0};
    int loaded_ = 0;
};

// The cac_* / sponsor attribute collections the screen reads, from the game's own vault (db.big data/db/skatercollections) at run
// time. Each field value is the text tools/cas/cas_export.py wrote for it from the converted collections.jsonl (numbers as Python
// repr, vectors comma joined, refs "class:KEY:name", arrays '|' joined; cas_attrib.cpp), so every reader parses what it did.
// Collection and field names are looked up by their Attrib key (attrib_hash64 of the name, or a "Hash_%016X" name): a name the
// vault's strings do not spell still resolves. Fields are stored under their "Hash_%016X" key.
struct Collection { std::string cls, key, name, parent; std::map<std::string, std::string, std::less<>> fields; };
class AttribDb {
public:
    // The collections of the classes the screen reads, in vault order (TU3's own Attrib database; nothing converted).
    bool load(const AttribDatabase&);
    bool load_db_big(const std::filesystem::path& db_big); // load_cas_attrib_database(db_big), then load()
    // The old export (tools/cas/cas_export.py from collections.jsonl): only the comparison test reads it now.
    bool load(const std::filesystem::path& attrib_txt);
    const Collection* find(std::string_view cls, std::string_view name) const;
    const Collection* by_key(std::string_view cls, std::uint64_t key) const;
    std::vector<const Collection*> of_class(std::string_view cls) const; // vault order
    // The field, following the parent chain like Attrib inheritance ("" when no level has it).
    std::string field(const Collection&, std::string_view name) const;
    const std::vector<Collection>& all() const { return all_; }
    static std::uint64_t key_of(std::string_view name);   // attrib_hash64(name), or the key a "Hash_%016X" name spells
    static std::string field_key(std::string_view name);  // "Hash_%016X" of key_of(name)
    static const std::vector<std::string_view>& classes(); // the classes read (cas_export.py CLASSES)
private:
    void index();
    std::vector<Collection> all_;
    std::unordered_map<std::string, std::size_t> by_key_;  // "cls\n<key in decimal>" -> first such collection
};

// One colour of a cac_colour family (the swatch the movie draws and the base / highlight the character shader takes).
struct Colour { std::string name, value; std::array<float, 4> swatch{}; std::array<float, 3> base{}, highlight{}; int order = 0; };

// Sk8::CAC::CACRecord: what the player's skater wears and does (private/cas/record.txt).
struct Record {
    bool male = true;                                  // +8240
    std::string body = "average";                      // +8241 the body (skin normal) name SetSkinNormal stores
    std::array<int, slot_count> installed{};           // part index per slot (+23328), -1 none
    float truck = .7f, wheel = .7f;                    // +8196 / +8200 (0..1); a fresh record's 0.7 (sub_82519538, InitializePlayer 0x8253D470)
    // +8208 (1 regular, 0 goofy: GetStringValue 0x82600118), +8212, +8216; a fresh record is goofy, style 3 (CACRecord reset
    // sub_82DDE700; sub_82519538 sets no stance after it)
    int stance = 0, style = 3, posture = 0;
    std::array<int, 4> gestures{0, 1, 2, 3};           // +8220..+8232 (gesture table indices)
    std::array<float, 21> morphs{};                    // raw morph values per MORPH_ZONE (cac_morph_params range)
    std::array<std::string, 13> colours;               // COLOURIZED_SLOT (0..12) -> cac_colour name ("" = the zone default)
    // Character::Customizations (+23780): the texture stamps, one per KEY (0 hat, 1 shirt, 2 board, 3 upper tattoo, 4 lower
    // tattoo; max 5), and the tattoo block per ZONE SLOT (0 shirt, 1 upper tattoo, 2 lower tattoo, 3 board, 4 hat): location
    // (-1 none; shirt / upper 0 front, 1 back, 2 left arm, 3 right arm; lower 0 left leg, 1 right leg; board / hat 0) and
    // placement {Rotate (rad), Scale, TranslateX, TranslateY}; isTopless (+112) while no outer torso is worn.
    struct Stamp { // path = the Misc part's MaterialVariantName, material its id
        int key = -1;
        std::string path, material;
        bool operator==(const Stamp&) const = default;
    };
    std::vector<Stamp> stamps;
    std::array<int, 5> locations{-1, -1, -1, -1, -1};
    std::array<std::array<float, 4>, 5> placements{};  // not reset by Customizations::Initialize (U initial contents)
    bool topless = false;
    const Stamp* stamp(int key) const { for (const auto& s : stamps) if (s.key == key) return &s; return nullptr; }
    void set_stamp(int key, std::string path, std::string material); // SetStampInformation (replace, or append below 5)
    void remove_stamp(int key) { std::erase_if(stamps, [key](const Stamp& s) { return s.key == key; }); } // RemoveStamp
    Record() { installed.fill(-1); placements.fill({0.f, 1.f, -1.f, -1.f}); }
    bool load(const std::filesystem::path&, const PartDb&);
    void save(const std::filesystem::path&, const PartDb&) const;
};

// ==== saves ==== One CACRecord of the profile save (save_cac.hpp) as the editor's Record and back
// (research/SAVE_SKATER_TEAM_GRAPHICS.md section 3). record_from_save leaves out what a Record cannot hold: parts missing from the
// part database (DLC / promo ids), online-graphic stamps (their path is a URL), colour ids missing from attrib; zones 19 and 20
// of `defaults`' morphs (not saved) stay. record_to_save writes only the fields that differ from record_from_save(save), so
// everything else (those ids, the recipe, thumbnail, closet, the rendered colours of unchanged slots, stale bytes) stays as read
// and an unedited record writes back byte for byte. A newly worn part joins the slot's owned list (the port owns every part).
// Returns true when something the recipe is built from changed (parts, colours, morphs, stamps, placements, gender): the stored
// recipe (what the game renders) is then rebuilt with build_cac_recipe (save_cac_recipe.hpp; CasSession::save_record does it).
Record record_from_save(const CacRecordData&, const PartDb&, const AttribDb&, const Record& defaults = {});
bool record_to_save(const Record&, CacRecordData&, const PartDb&, const AttribDb&);

} // namespace skate3::assets::cac

namespace skate3::assets {

class ProfileSave;
struct CasDb;

// Everything the Edit Skater screen and the viewer share across the CAS set's reloads (process lifetime).
struct CasSession {
    cac::PartDb parts;
    cac::AttribDb attrib;
    cac::Record record, undo;               // the record being edited and the part-undo point (RestoreToLastUndoPoint)
    cac::Record started_with;               // the player's as it was read (a player who never saved a skater has it nowhere else)
    std::array<float, 21> morph_undo{};     // RestoreMorphsToLastUndoPoint
    // ==== gender switch ==== CACRecord's closet (two outfits, 0 male / 1 female: StoreCurrentOutfitInCloset 0x82DDF3A0,
    // SwitchToOutfit 0x82DDF428): the outfit each gender last wore in this session, as whole records (the switch takes their parts,
    // colours, morphs, stamps, body, stance and style). HOST: the profile's own closet bytes are kept as read, not mapped here.
    // ==== closet ==== (HOST, ported from the Community Edition, user 2026-12-10: "switching genders now just sometimes resets the
    // skater completely", "put TS in cpp") TU3 keeps the closet in the save, so the other gender's outfit comes back after a
    // restart; the port kept it for the process only, so the first switch of a run gave InitializePlayer's new skater. The player's
    // other-gender outfit is now written on every save_record (closet_file: closet-male.txt / closet-female.txt, the record's own
    // text format) and read back by load_closet.
    // (ported from the Community Edition, user 2026-12-14: "it still fully resets your skater if you haven't been on the other
    // gender for awhile", "Yes, port it") It was still lost two ways here: Customize Teammate emptied the in-memory closet and the
    // player's next save removed the file; and the file was beside record_path, which in a player's install is the game's working
    // folder (gamedata\cache\files), not their save. Now: the file is beside the profile save; an empty entry is read from its
    // file (back at slot 0, before a gender switch); a save never removes the other gender's file.
    std::array<std::optional<cac::Record>, 2> closet;
    std::filesystem::path closet_file(bool male) const; // beside the profile save, else (no profile) beside record_path
    bool load_closet();                     // the other gender's kept outfit into its empty closet entry (true: the entry holds one)
    void save_closet() const;               // the other gender's outfit to its closet file; the worn gender's file removed
    std::array<float, 21> default_morphs{}; // cac_morph_params defaults (CASMorphParams::GetDefaultSetting), InitializePlayer's
    int preview = -1;                       // CASSimManager::PreviewItem part (-1 none)
    std::uint64_t camera_key = 0xAD454A0ECD0E2EDFull; // SetCACCameraPresentationState (cac_camera key), "standing"
    std::uint64_t body_key = 0xAD454A0ECD0E2EDFull;   // CASSimManager+16 (cac_body state)
    float rotation = 0.f;                   // skater turn (LT / RT, sub_82536818)
    int gesture_request = -1;               // PlayGestureAnimation (gesture table index)
    std::uint64_t revision = 0;             // bumped whenever the built skater would differ
    // FrontEndState_CaC+6144 (the pending swap op, set by WearPart / RemovePart / SetColourForZone ..., cleared by FECASCallback
    // 0x825FAAF0 once the new skater is displayed): until then ReceiveInput takes every key, OnUpdate skips the turn / morph /
    // adjust rows and a preview fire is dropped. The host reports the revision on screen.
    std::uint64_t swap_revision = 0, shown_revision = 0;
    bool swapping() const { return swap_revision > shown_revision; }
    std::vector<const cac::Collection*> brands; // FrontEndState_CaC+6128: the leaf sponsor collections by key (ctor GetCollections)
    bool loaded = false, dirty = false, active = false;
    // data_dir: the thumbnails (thumbs/); record_path: the readable mirror of the record. db_big: the game's db.big the Attrib
    // collections come from (find_cas_game_file("big/db.big") at the first ensure_loaded when empty).
    std::filesystem::path data_dir = "private/menu/cas", record_path = "private/cas/record.txt", db_big;
    // ==== saves ==== The profile save the player's skater lives in (CAC slot 0, research/SAVE_SKATER_TEAM_GRAPHICS.md), set by
    // the host before the first ensure_loaded. Without one (or without a skater in it) the record comes from record_path, else
    // from private/cas/profile.txt once (the default skater); record_path is still written on Finish as a readable mirror.
    ProfileSave* profile = nullptr;
    // The part database (cas_db) the host's live skater reads: with it, Finish also rebuilds the record's recipe (what the game
    // renders, save_cac_recipe.hpp) whenever the look changed; without it the old recipe stays.
    std::shared_ptr<const CasDb> recipe_db;
    // ==== DLC ==== the game's part data with the DLC packs (cas_sources.hpp): when set (or open_sources gives it at the first
    // ensure_loaded) the part database is the cas_db TU3 picks (the newest DLC one), and recipe_db defaults to it. Without it
    // ensure_loaded fails (the converted private/menu/cas/parts.txt is no longer read).
    std::shared_ptr<const CasSources> sources;
    std::function<std::shared_ptr<const CasSources>()> open_sources;
    // UnlockablesBackEndCore::IsUnlocked 0x82503AE0 for Edit Skater's unlock filters: the PORT POLICY code-gated unlocks
    // (cas_unlock_policy.hpp), the DLC's .unlock grants, then the profile's granted unlocks (SKATER.P 0xDC90B828).
    bool unlocked(std::uint32_t category, std::string_view name) const;
    // ==== career story ==== what the profile has been given so far: with it the clothes the story has not given yet are locked and
    // the ones it gave since the last visit are "new". HOST: the host sets it for the career only, Free Play has everything.
    std::optional<NativeUnlockChunk> career_unlocks;
    bool locked(const cac::Part&) const; // LockedFilter 0x825F46C8
    bool is_new(const cac::Part&) const; // NewFilter 0x825F4160
    bool from_save = false;                 // the record was read from the profile's CAC slot 0
    bool ensure_loaded();                   // parts + attrib + record (above)
    // ==== career story ==== the CAC slot being edited (0 the player, 1..4 the teammates). TU3 FrontEndState_CaC +6004 is the slot
    // and works live on record 0x8309A800 + 23904 x slot (teammate-rows-report.md); the New Teammate screen's Customize row edits
    // slot t. switch_slot reads that slot's record (after ensure_loaded); save_record then writes it back (the readable mirror
    // record_path and the CAS statistics stay the player's). False when a teammate's slot holds no skater.
    int cac_slot = 0;
    bool switch_slot(int s);
    bool saved() const;                     // the player has saved a skater (profile slot 0 or record_path)
    void save_record();                     // Finish: record_path, then the profile's slot 0 (SKATER.P written)
    cac::Record built(bool going_into_game = false) const; // record + preview, corrected (CASAssembler::Correct 0x8253F648)
    std::string colour_value(int colour_slot) const;       // the record colour's value string (CASColourHelper::GetCASColourName)
    std::string profile_text(bool going_into_game = false) const; // tools/cas/cas_build.py input for built()
    // ==== Call Skater ==== another CAC slot of the profile (1..4: the teammates, research/CALL_SKATER.md) as profile text, built
    // like profile_text(true) for slot 0 (TU3 loads any of the five records as a playable skater, research/SAVE_SKATER_TEAM_GRAPHICS.md
    // 2.3); nullopt without a profile, before ensure_loaded or when the slot holds no skater (IsCharacterValid 0x82519BD0).
    std::optional<std::string> slot_profile_text(int slot) const;
    // ==== retail direct ==== the profile text of any CAC record, built as slot_profile_text builds a slot's (TU3's new-player recipe:
    // the default skater); nullopt before ensure_loaded or when the record holds no skater the part database can build.
    std::optional<std::string> record_text(const CacRecordData& data) const;
    std::vector<cac::Colour> colours_for_zone(int colour_slot) const; // CASColourHelper::GetColoursAvailableForZone
    // ==== gender switch ==== the colour InitializePlayer gives a COLOURIZED_SLOT: its zone's (GetColourZoneForComponent 0x82541310:
    // slots 3..5 are the skin zone 2) default cac_colour (cac_colour_zone Hash_74DF44D2C52AFC68); "" when the zone has none.
    std::string default_colour(int colour_slot) const;
    void set_colour(int colour_slot, const std::string& name); // CASSimManager::SetColourForZone 0x82538060 (eye / board parts)
    struct Gesture { const char* label; std::uint64_t animation; const char* clip; };
    static const std::array<Gesture, 37>& gestures(); // FrontEndState_CaC+6192 (ctor 0x825F4B98)
    // FrontEndState_CaC's own fields, kept here so a reload of the set (a rebuilt skater) resumes the screen where it was.
    struct FeState {
        struct Menu { int current = 0, window = 0; std::vector<int> options; };
        std::vector<int> stack;                  // +5840 the menu stack
        std::array<Menu, 37> menus{};            // gCACMenu records: current / window index, options
        int banner = 0;                          // +6012: 0 Merchandise, 1 Body Mods, 2 Edit Skater
        int part_filter = 0, extra_filter = 0;   // +6028 option filter, +6036 the Filters menu choice
        std::uint16_t brand = 0xFFFF;            // the brand filter's sponsor name (+5260+16, a part string id)
        const char* thumbs_title = "";           // +6024
        std::vector<int> parts;                  // +6040 (-2 = the remove entry, +6788)
        std::vector<int> stamps;                 // +6112 the stamp list (Misc parts; -2 = the remove entry +6792)
        int tattoo_category = 0;                 // the Tattoo Categories row (cac_tattoo_category_order index)
        int tattoo_lower = 0;                    // +6064: 0 upper, 1 lower tattoo flow
        int stamp_zone = -1;                     // +6104 the selected cac_stamp_zone, as its zone slot (0 shirt .. 4 hat)
        // tattoo preview (0x825FB718 / 0x825FB8C8): the shirt taken off (+5860) / the pants swapped for shorts (+5861) and
        // what they carried (+5864.. the shirt graphic, +5944 / +5960 the parts)
        bool shirt_hidden = false, pants_swapped = false;
        int saved_torso = -1, saved_pants = -1, saved_shirt_location = -1;
        std::optional<cac::Record::Stamp> saved_shirt_stamp;
        std::array<float, 4> saved_shirt_placement{};
        int current_part = -1;                   // +6056
        int wear_index = 0, selector_index = 0;  // +6060, +6152
        std::array<int, 4> gesture_slots{};      // +6156..+6168
        std::vector<int> gesture_list;           // +6172
        int preset = 0;                          // the preset instance (+7200) number: 0 custom
    } fe;
};

// StateManagerFrontEnd::OpenPopup (sPopupInfo: title, description, options, select callback) on the retail popup/sk8popup
// movie: Popup.GetDescription / GetNumOptions / GetOption / IsPopupCancelable, the option picked with Game.OnMenuSelect.
class ConfirmPopup final : public RetailScreen {
public:
    explicit ConfirmPopup(std::shared_ptr<const AptMovieContext>);
    std::string description;               // ID_ key
    std::vector<std::string> options;      // ID_ keys
    std::function<void(int)> chosen;       // the option, -1 when cancelled with B
    // sPopupInfo::mIsCancellable (ctor 0x82D0B0B0 default 0; IsPopupCancelable 0x825AA1C8): false shows only "A Select" and B does nothing
    bool cancelable = false;
    void update(double seconds) override;
protected:
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    bool armed_ = false, shown_ = false;
};

class CreateSkaterScreen final : public RetailScreen {
public:
    CreateSkaterScreen(std::shared_ptr<const AptMovieContext>, CasSession&);
    ConfirmPopup* popup_screen = nullptr; // the host's sk8popup (drawn over this screen while a popup is open)
    // (the colour rows' swatches: RetailScreen::solid_texture)
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const override;
    std::function<void()> finished; // B at the top level confirmed (Finish 0x82603290): the record is saved
    bool resume = false;            // the CAS set reloaded with a rebuilt skater: keep the menu where it was
protected:
    void on_prepare() override;
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
public:
    void update(double seconds) override;
    // OnUpdate's held inputs, per frame (shoulders = LB - RB; sticks -1..1, up / right positive)
    void analog(float left_x, float dpad_x, float left_trigger, float right_trigger, float left_y = 0.f, float right_x = 0.f,
                float right_y = 0.f, float shoulders = 0.f);
    struct Popup { std::string title, text; std::vector<std::string> options; std::function<void(int)> chosen; };
    std::optional<Popup> popup;     // an open StateManagerFrontEnd popup (shown on popup_screen)
    void popup_choice(int option);
    void show_popup(Popup);
    void save_and_leave(); // Finish once confirmed
private:
    using Menu = CasSession::FeState::Menu;
    int top() const { return stack_.empty() ? 15 : stack_.back(); } // the movie asks before OnEnter: EditSkaterMain
    int option_at(int menu, int index) const;
    void push(int menu);            // 0x82600780
    void pop_to(int menu);          // 0x82600820
    void pop();                     // PopScreenState 0x826008C0
    void set_screen_state(int menu); // SetScreenState 0x82600AF8
    void update_parts_list();       // 0x82603480
    void sort_parts(std::vector<int>&) const; // SortPartList 0x826035F0
    bool accept(int filter, const cac::Part&) const;
    bool filter_slot(int filter, int slot) const;
    std::string part_status(int part) const; // GetPartStatus 0x825FF5E8
    std::string item_text(int index) const;
    std::string description(int index) const;
    std::string option_type(int index) const;
    std::string thumbnail(int index) const;
    std::string string_value(int index) const;
    int integer_value(int index) const;
    int colour_slot(int option) const; // sub_82603E98
    int colour_index(int option) const;
    void step_value(int option, int direction); // ReceiveInput left / right
    void select(int index);          // OnMenuSelect 0x825FE3C0
    void select_thumbnail(int index); // CAC_OnThumbnailSelect 0x825FD9F0
    void back();                     // 0x825FC768
    void finish();                   // Finish 0x82603290
    void wear(int part);             // CASSimManager::WearPart
    void remove(int slot, bool discard); // CASSimManager::RemovePart
    void apply_morph(int zone, float normalized);
    float morph_value(int zone) const; // normalized 0..1
    void changed(bool appearance = true, bool swap = true); // swap: a part / colour commit (CasSession::swap_revision); morphs are live
    std::vector<int> wear_alternates(int part) const; // GetWearStyleAlternates
    std::vector<int> stamp_parts(bool brand, bool team, bool tattoo, const cac::Collection* category) const; // sub_8253E4D8
    std::vector<const cac::Collection*> presets() const; // the leaf cac_presets
    bool preset_male(const cac::Collection&) const;
    int preset_number(const cac::Collection&) const;  // Hash_0DF636FBCE4D41B0 (0 custom)
    bool stamp_menu(int menu) const { return menu == 11 || menu == 13 || menu == 14; } // tattoo / brand / team graphic thumbnails
    int adjust_zone(int menu) const;  // the zone slot an adjust screen (7 / 8 / 34 / 35 / 36) edits, -1 for other menus
    void begin_tattoo(bool lower, int option); // sub_825FE0E0 / sub_825FE280
    void show_location(int zone);     // the zone's camera / body for its location (0x83044528.. / 0x830445C8..)
    void set_placement(int zone, const std::array<float, 4>&); // sub_82536FA0
    void default_placement(int zone); // the region's table defaults (0x830442B8)
    void adjust_stamp(int zone, int axis, float delta); // sub_82536C40 -> 0x82C2E698
    void toggle_shirt();              // sub_825FB718
    void toggle_pants();              // sub_825FB8C8
    CasSession& s_;
    // the FE state's fields (CasSession::FeState)
    std::vector<int>& stack_ = s_.fe.stack;
    std::array<Menu, 37>& menus_ = s_.fe.menus;
    int& banner_ = s_.fe.banner;
    int& part_filter_ = s_.fe.part_filter;
    int& extra_filter_ = s_.fe.extra_filter;
    const char*& thumbs_title_ = s_.fe.thumbs_title;
    std::vector<int>& parts_ = s_.fe.parts;
    std::vector<int>& stamps_ = s_.fe.stamps;
    int& current_part_ = s_.fe.current_part;
    int& wear_index_ = s_.fe.wear_index;
    int& selector_index_ = s_.fe.selector_index;
    std::array<int, 4>& gesture_slots_ = s_.fe.gesture_slots;
    std::vector<int>& gesture_list_ = s_.fe.gesture_list;
    int& preset_ = s_.fe.preset;
    bool preview_pending_ = false; double preview_timer_ = 0.0; // +7232 / +7236
    bool morph_sound_ = false;       // +6785
};

} // namespace skate3::assets
