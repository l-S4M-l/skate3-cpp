# Create-A-Skater (Edit Skaters > Edit Skater), TU3 FrontEndState_CaC

Date: 2026-10-31. Goal (user): implement all of Edit Skater 1:1. Labels: **V** verified in TU3 code / data, **I** inferred,
**HOST** a port stand-in. Image: `private/menu/tu3-mapped.bin` (base 0x82000000). Decompiles: a copy of the partial-symbol DB
(`research/private/tu3/symbols/sk83_tu3-cas.i64`, scripts `cas_dump.py` / `cas_dump2.py`, output `cas*/`); the supplied
struct/enum types are from another build and misname fields, so `this` is retyped to `char *` (`cas_dump2.py`) and offsets are
mapped by hand (below). Working notes / generated tables: `research/private/cas/` (ctor stores, option table, decompile
extracts). Data export: `tools/cas/cas_export.py` -> `private/menu/cas/`.

## Front-end state (V)

- `Sk8::FE::FrontEndState_CaC`: vtable 0x82303940 (OnEnter 0x825FB0F8, OnUpdate 0x825FBAE8, OnLeave 0x825FB1D0, ReceiveInput
  0x825FC7E8, OnMenuSelect 0x825FE3C0, OnMenuHilight 0x825FEDB8), ctor 0x825F4B98 (builds the option table), SetScreenState
  0x82600AF8, PushScreenState 0x82600780, PopToScreenState 0x82600820, PopScreenState 0x826008C0, back 0x825FC768 (stack of
  one -> Finish 0x82603290, else pop), CAC_OnThumbnailSelect 0x825FD9F0.
- Natives: GameCmdTranslator::Initialize 0x825A3070 registers the `CAC_*` set (handler names there are shifted by one; the
  addresses that answer each name are in research/private/cas). GetNumItems 0x825A7308, GetTitleText 0x825A7190 (menu 10 ->
  the option's title, menu 30 on a deck -> ID_CUSTOM_EDITDECK, else the menu record's title), GetFilterText "#",
  GetInfoPanelType 0x825A74F0 (banner state 1 "petes", 2 "blurb", Merchandise: thumbnails -> part status / remove "blurb",
  else "noblurb"), IsPartNew 0x825A7600 (NewFilter), GetBannerType 0x825A7988 (0 slappys, 1 petes, else none),
  ButtonHelpTextA 0x825A7A08 (record c: 0 "#", 1 ID_COMMON_SELECT except the main menu's truck / wheel rows, 2
  ID_COMMON_ACCEPT), ButtonHelpTextB 0x825A7B28 (record d: 0 "#", 1 ID_CAC_EXIT, 2 ID_COMMON_BACK, 3
  ID_CAC_CHANGE_GRAPHIC), GetReceiptBalance "", GetColours 0x825A77D8 (3 floats per colour, the cac_colour swatch).
- Option table (this+64, 48 bytes each: title, description, sub-menu, filter object, item type, morph key, camera key, body
  key): 115 options; menu records 0x8302FA10 + 48 m (name, title, movie layout = SetState value, banner, A-text c, B-type d,
  current index +24, window +28, options vector +32), 37 menus, static option lists at 0x83026778 (12 ints per menu, -1
  terminated). Both tables are compiled into `assets/src/create_skater.cpp` (generated from the image).
- Menus: 0 Shops, 1 Merchandise, 2 Accessories (Glasses, Wrist, Necklaces, Rings), 3 Skateboards (Decks, Trucks, Wheels),
  4/5 upper / lower tattoo regions, 6 tattoo categories (dynamic 21+i), 7/8 tattoo adjust, 9 Piercings (not reachable in
  retail), 10 part thumbnails, 11 tattoo thumbnails, 12 graphic categories, 13/14 brand / team graphics, 15 Edit Skater
  (Body Mods, Merchandise, Edit Style, Trucks, Wheels), 16 Edit Style (4 gestures, Stance, Style, Posture), 17 Body Mods
  (Gender, Skin, Hair, Body Shape, Facial Presets, Face Modification, Facial Hair (male only), Upper / Lower Body Tattoo),
  18 Skin, 19 Body Shape, 20 Hair, 21 Facial Hair, 22 Face Modification (Eyes, Brow, Nose, Jaw, Mouth, Chin), 23..28 their
  sliders, 29 Facial Presets, 30 Edit Clothing (Color / Style / graphic rows, dynamic), 31 Filters, 32 Brand filters,
  33 shirt graphic location, 34..36 shirt / board / hat graphic adjust. Movie layouts: 0 list, 1 thumbs, 2 style, 3 morph,
  4 scale, 5 tattoo, 6 thumbscustom; movie SetState 50 UpdateItemValue, 52 UpdateWallet, 53 UpdateThumbnailIcon.
- Value rows (ReceiveInput, left / right): trucks / wheels +-0.1 clamped 0..1 (labels < 0.35 loose / soft, <= 0.75 medium,
  else tight / hard; integer value round(v*10)); gestures cycle the unlocked list (37 gestures, table this+6192: name key +
  animation key); posture / style 0..3 wrap; stance toggles; hair / facial hair / brow style cycle the filtered part list
  (bald = remove for males); presets cycle cac_presets of the gender; wear style cycles alternates; colour rows step the zone's
  colours clamped (not wrapped). Morph rows (OnUpdate): held stick X / D-pad past cac_fe_morph_settings threshold 0.1 move the
  normalized value by 0.01 per 60 Hz tick, clamp 0..1, ApplyMorph; Body Shape Size drives fat above 0.5 and thin below
  (0x825FB5B8). LT / RT turn the skater (sub_82536818). Part thumbnails preview the highlighted part on the 32nd tick
  (the dT 16 sum passes 500). Timing: "Input timing" below.
- Labels: HALifyString = upper case, spaces to underscores: ID_CAC_HAIRSTYLE_<HairStyle>, ID_CAC_FACIAL_HAIR_<style>,
  ID_CAC_EYEBROW_<style>, ID_CAC_SKINTONE_<SkinNormal>, ID_CAC_WEAR_STYLE_OPTION_<n>; gender row ID_CAC_CHOOSE_GENDER_MALE /
  FEMALE.

## Part database (V)

- TU3 CACPart (CACPart::SetUp 0x82DDE1B8, raw record from 0): u64 model +0, u64 material +8, u32 cost +16, five float4
  (StampBorderConstraint, StampUVConstraintQ1..Q4) +20..+99, u8 ComponentType +100 then nine u8 flags (case-insensitive
  alphabetical: IsColourizable, IsDefault, IsDefaultWearStyle, IsLayeredType, IsLogoable, IsNecklaceRemoved, IsSkinned,
  IsTattooViewingChoice, IsUsedInGame; 0xFF missing), 44 u16 string ids (alphabetical, AlternateMaterialName ..
  WearStyle; 0xFFFF missing). CACPart pointer offsets: +32 slot, +36..+68 flags, +72 + 4 k string field k. Checked against
  GetThumbnailPath (Gender +124, MaterialVariantName +176, ModelName +180), the hair lookup (HairStyle +140) and skin tone
  (SkinNormal +208).
- Source (corrected 2026-11-11, research/CAS_PART_TABLE.md): TU3 reads the part table from the binary
  content/createacharacter.big recipe/createacharacter/cas_db_*.recipe (CACPartDB::Initialize 0x82DDC668: the character-recipe
  schema, then a string container and 4593 RawPartDataV6 records, sorted by slot then model / material id descending, then
  the part hacks sub_82DDD2F8). The authored .xml twin (comp -> mod -> lod 0 matvar = 4595 rows; model `ud` + material `ud`
  fields) has two more rows TU3 has no part for (pedestrian_low materials: the white "Stripes" jacket bug), authoring order,
  and "on" / "off" / "no" where the table has "1" / "0". The port reads the .recipe (PartDb::load_recipe); the .xml rows
  (PartDb::load(CasDb)) are the fallback and the comparison in cas_dlc_tests.
- Thumbnails: `fe\cas\<gender>\<slot>\<ModelName>_<MaterialVariantName>` lower case (feet use the skater's gender), from
  big/fedynamic.big (2099 RX2, uniform size); `fe\cas\general\remove` for the remove entry; tattoos `fe\cas\tattoo\`, logos
  `fe/cas/logos/logo_object_<name>`.
- DLC (2026-11-03, R; `assets/cas_sources.hpp`, side-session notes `cas-dlc.md`): the DLC packs ship cumulative copies of the
  database (`cas_db_xfd1ca62f_010` Danny Way, `_012` After Dark, `_015` Skate.Create; 5096 parts, a strict superset of `_000`) plus
  their part RX2s, textures, `data/fe/cas` thumbnails and English strings. TU3 globs `cas_db*.recipe` over every device and loads
  the newest (sub_8257F9B8); GetParts hides a part whose DlcID names a version no mounted file has (sub_825806C8: DlcID 1 and 4,
  72 parts, are never shown). The viewer builds PartDb from that XML at runtime (equal to parts.txt row for row for `_000`), reads
  parts / textures / thumbnails from base + DLC bigs and chains the packs' strings after the base localization.
- PORT POLICY (not retail): the promotion-code items (Dr Pepper Cans hat and tees, Window Shades / Robot glasses, EA caps,
  Kensington socks, Planet Earth deck, the Emerica / etnies promo shoes) are always unlocked: `assets/cas_unlock_policy.hpp`.

## Filters (V, vtables 0x82304308..0x82304710)

GetParts (CASSimManager 0x825368A8): parts of every slot the filter affects (AffectsSlot = slot test), skip DLC parts not
owned, Accept, skip IsUsedInGame, then PruneWearStyles. UpdatePartsList (0x82603480) ANDs the option filter, the gender filter
(Male Parts = not female, Female Parts = not male), Special Filter (0x825F33A0: hide cac_throwback_pack_inventory /
cac_dlc_first_gear_pack_inventory unless granted as CLOTHING_SPONSOR or CLOTHING_UNLOCK), Hidden When Locked (0x825F35A8,
cac_hidden_unlocks: CLOTHING_SPONSOR cac_promo_drpepper1, cac_promo_ps3_invite; the port grants these two by PORT POLICY) and
the Filters menu choice. Unlock = UnlockablesBackEndCore::IsUnlocked 0x82503AE0 (category, FNV-1 of the name; the save's
grants or a DLC .unlock file's). Slot filters accept IsUsedInGame unset; TShirts = TopType tshirt /
ls_tshirt; Button Shirts / Hoodies / Jackets / Sweaters = TopType buttonshirt / hoody / jacket / sweater; Socks = SockStyle !=
tiny; Hair Style = HairModelType full; Eyebrow / Facial Hair Style = heads matching the current head's Gender, SkinTone,
HairlineShadowColour / Style and FacialHairStyle (brow) or EyebrowStyle (facial hair), males never style7; piercings by
Location; New / Owned / Locked / DLC / brand (ManufacturerID == sponsor) as named.

### Locks and "new" marks (R, 2026-12-25, story audit; the career's clothes)

- 2,570 of the base database's 3,057 clothes, board parts and accessories carry an `Unlock` (part +240, category CLOTHING_UNLOCK 5:
  the board-sales groups `cac_unlock_bs_group1..22`) or a `SponsorUnlock` name (+220, CLOTHING_SPONSOR 6). LockedFilter 0x825F46C8: a part with a name is
  locked until ONE of its names is unlocked (0x82503AE0: the profile, then the packs; Time is Money gives nearly all of them, the
  eight `cac_dlc_unlock_dwmc_*` groups only come with Danny Way's challenges).
- GetPartStatus 0x825FF5E8: what is worn, or another wear style of it, is "owned"; else "locked", else "dlc", else "none". It is the
  thumbnail's icon and the info panel; a locked part's panel says what gives it (CAC_GetItemUnlockHALID 0x825FF3E0:
  `ID_<NAME>_UNLOCK` in capitals, the `Unlock` name first, e.g. "Sell 25,000 boards").
- A on a locked thumbnail (0x825FD9F0): the refusal sound 2F2CAED4 and nothing else; popup 0x11E (buy the pack) only for a part of a
  pack that is not there, which the port does not list. A locked part is still previewed on the skater. A elsewhere EA167A71 (value
  menus 0x825FE3C0 and thumbnails; a list's own picker plays it), B 4CC8B818 (0x825FC768).
- "New" (CAC_IsPartNew 0x825A7600, the New filter 0x825F4160): one of the part's names has a profile record whose mIsNew is set
  (0x82503B60; a pack's grant is never new). Shutdown 0x82603358 clears the byte of every record of categories 5 and 6, so an item is
  new until Edit Skater is left.
- Port: `CasSession::career_unlocks` (the session's unlocks) with `locked` / `is_new`. HOST: it is set in the career only, Free Play has
  every piece open; what a skater wears stays open to edit; the promotion-code items stay open everywhere (PORT POLICY). Until
  2026-12-25 nothing was ever locked or new. Test: cas_dlc_tests.

## Cameras, bodies, colours, morphs, presets (V data, cac_* collections)

- cac_camera (47): position, look-at point (both get the set offset 0x830B7D10 = (0, 200, 0), static init 0x82F728B0,
  in CasCamera::SetTargetState 0x82531868; the cac_body position gets it too), a third value, FOV, shadow settings; the option table's camera key selects one
  (hat, chest, legs, feet, face, wrist_left, skateboard, skatetruck, skatewheel, body, head, eyes, brow, nose, jaw, mouth,
  chin, tattoo regions, custom shirt locations; default / standing elsewhere). cac_body (69): the pose (CAS_Stand, ...),
  position -1, 0, -7.05 and turn (Hash_4591287983616615; standing / front 260, left_arm 181.9, ...) of the skater in the set.
  Port: the deck viewer turns the skater by (turn - 260) degrees for the current body key on top of LT / RT (the sign
  checked by the left-arm tattoo screen showing that arm; HOST: no blend between bodies).
- cac_colour (56, family = parent default_<zone>): swatch RGBA, base RGB, highlight RGB, value string (e.g. skin light /
  dark), sort order. cac_colour_zone (11): COLOURIZED_SLOT and default colour.
- cac_morph_params (20): zone, target order, target name (fat, thin, local_*), range 0..0.5 default 0.25. 
- cac_presets: per gender ID_CAC_PRESET_NN, eye / skin colour refs and normalized morph values. The Facial Presets row
  (ReceiveInput, R) uses the leaf presets (GetCollections): the number Hash_0DF636FBCE4D41B0 moves by +-1 clamped to 0..the
  gender's highest (no wrap); 0 (custom) calls RestoreToLastUndoPoint (parts and colours; morphs stay); otherwise
  sub_82604208 applies Hash_9FC1E6E6BACC7ECB morphs except global_fat / global_thin, then SetColourForZone for every
  Hash_08C2C7A755AF4140 (cac_colour_zone, cac_colour) pair (eye colour swaps the eye part, skin re-tones).

## Colours (V)

- COLOURIZED_SLOT 0..12 (13 slots): 0 hat, 1 hair, 2 skin (head), 3 skin2 (arms), 4 skin3 (legs), 5 skin4 (bare torso), 6 eye,
  7 eyebrow, 8 facial hair, 9 top, 10 sock, 11 skateboard, 12 bottom. GetColourZoneForComponent 0x82541310 maps 3..5 to the
  skin zone 2; cac_colour_zone gives each zone its default colour (Hash_74DF44D2C52AFC68, e.g. red_clothing) and colour family
  (Hash_9EE25A772ECA5BD4). GetColourForZone 0x825388B8: the record's colour, else the zone default.
- SetColourForZone 0x82538060: eye (6) swaps the eye part (CACPartDB::GetAlternateEyeColourPartID 0x82DDC078: the first Organ
  part of the current Gender whose EyeColour string = the colour's value string); skateboard (11) installs
  GetAlternateBoardColourPartID 0x82DDC160 (the first SkateBoard part with IsLogoable set, IsUsedInGame clear and DeckColour =
  the value string; kInvalidPartID when none); every other zone calls Customizations::SetColourization(base, highlight, part).
  Hair (1) also sets key 8 (facial hair) with no part.
- The parts a colour tints (the record's apply-to parts the recipe's rgb blocks carry): CASAssembler::CorrectColours 0x8253FFA8
  and CorrectHair 0x82540538 (SetCustomColourApplyToPartID 0x82DDFBB0): 1 the hair part; 2 / 3 / 4 the head / arms / legs
  unconditionally; 5 the outer torso if IsSkinned (+60), else the inner torso if IsSkinned; 9 the outer torso if IsColourizable
  (+36) and not IsSkinned; 10 socks, 12 pants, 0 hat if IsColourizable. (CASPlayerInitializer::GetPartIDForColourSlot 0x8253D110,
  used when a player loads, also requires IsColourizable on hair / head / arms / legs - which only 4 female hair parts have; the
  default recipe's blocks match CorrectColours, so the port uses that.) Data check: the default skater's recipe blocks 1/2/3 =
  hair / head / arms with medium_brown_hair / skin_light_2 base and highlight.
- Render: i_modulateColor1 = cac_colour base (Hash_97462E6ABC78A423), i_modulateColor2 = highlight (Hash_BC3B0D9B2DB64358)
  (I: same-name binding as Skate 2; the default recipe's base / highlight equal the instance_modulate_colors the default banks
  carry). Parts without a colour take white.
- Port: CasSession::set_colour (SetColourForZone part swaps), colour_target / zone_colour (CorrectColours), profile `tint
  <slot> base highlight` lines; tools/cas/cas_build.py writes them into each part's native profile and the GLB base factor.

## Native shading for every part (HOST pipeline, V against the shipped banks)

Each CAS model's RX2 names its shader (`character.<variant>`); VLT `material_character <variant>` gives the effect and m_params
(as tools/export_character_inputs.py does for the default skater). 12 effects occur over the CAS models: cac_cloth, cac_face,
cac_hair, cacstamp_shift, cacstamp_skin, defaultcharacter (the default skater's) plus cac_alpha, cac_cloth_ropa, cacstamp_cloth,
cac_hair_ropa, character_skin, cacstamp_cloth_ropa (livingworld_stamp on one model is left out). tools/generate_character_shader.py
`--extra-programs ... --programs-meta private/character-native-programs.json` translates all 12 (the 6 existing programs are
byte-identical, the default sidecar regenerates byte-identical); cas_build.py `part_profiles` makes a bank per selected part with
generate_character_shader.make_bank and the part's decoded textures. Rebuilding the default skater's 10 parts this way reproduces
private/character-native.s3matx bit for bit (banks and textures).

## Stamps: tattoos, brand / team graphics (V unless marked; full spec with addresses in the side-session notes `cas-stamps-spec.md`)

- Data: stamps are the Misc-slot parts (440: 170 tattoos with TattooCategory 1..3, the rest logo_object graphics).
  sub_8253E4D8(brand, team, tattoo, category) walks GetParts(10) by MaterialVariantName: RemovePlaceholderStamps 0x8253EC90
  drops "logoEmpty"; "logo_" only in brand lists, "team_logo_" only in team lists; tattoo lists keep TattooCategory = the
  category's number (Hash_C283F7484D8204B6), or no category when the category's Hash_4E26F3294AAED961 is set (category1);
  other lists drop "tattoo_"; "team_brand_logo_" never. Brand list sorted by MaterialVariantName (comparator 0x82535188);
  tattoo list gets the remove placeholder first. Thumbnails "fe/cas/logos/logo_object_%s" (0x8223AE60); descriptions: tattoo
  -> ID_CAC_PART_<MODEL>_<VARIANT> (sub_8253DEA0), brand / team -> ID_CUSTOM_LOGO for every entry (0x825FF160 quirk).
- Record (Customizations +23780): one stamp per KEY (0 hat, 1 shirt, 2 board, 3 upper tattoo, 4 lower tattoo; path =
  MaterialVariantName, the Misc material id, the target part), and per ZONE SLOT (0 shirt, 1 upper, 2 lower, 3 board, 4 hat)
  a location (-1 none) and a placement {Rotate, Scale, TranslateX, TranslateY}; isTopless while no outer torso is worn.
  Correct's tail 0x8253F9D0 drops keys 0..2 whose part is missing or not IsLogoable. Default placements per region
  [male, female] at 0x830442B8, location -> region tables 0x83044438.., cameras / bodies per location 0x83044528.. /
  0x830445C8.. (all in assets/src/create_skater.cpp).
- Flows: Body Mods > Upper / Lower Body Tattoo (menus 4 / 5) -> region (a placed tattoo asks ID_CAC_*_TATTOO_CHANGE_
  CONFIRMATION) -> sets zone, location, sentinel {0, 1, -1, -1}, camera / body, takes the shirt off (saving its graphic) or
  swaps the pants for the white retro shorts (the Tattoo Pants filters match no part, so the fallback ids) -> categories (6)
  -> tattoos (11): placeholder removes, else ApplyStamp -> table default -> adjust 7 / 8. Edit Clothing (30) on an
  IsLogoable part: 100 (shirt) -> location (33, table default) -> 12, or 103 -> 12; 101 / 102 -> brand / team (13 / 14) ->
  ApplyStamp -> adjust 34 / 35 / 36 (board / hat take location 0 and the default there); 104 removes. Adjust screens: A
  keeps (Merchandise; tattoos: Body Mods with shirt / pants back), B back to the list, key 4 (Y, the movie's "Reset") table
  default, key 5 (X) shirt / pants toggle (the spec's X / Y labels were swapped; the host maps Y -> 4, X -> 5); per frame LB - RB rotate x0.01, L-stick Y scale x-0.1 (max 15), R-stick translate x-0.005 / x0.005, then the fit
  test (the stamp's StampBorderConstraint corners, through the inverse of the transform below, inside the part's
  StampUVConstraintQn rectangle) with the translation pushed back (+0.001) and Scale grown x1.001 until it fits (I: the
  push-back's sign bookkeeping).
- Render: CharacterEntity::CreateCopyFromComponents 0x82C25AE0 gives the stamped part the stamp material's "decal" texture
  (i_decal); the cacstamp vertex programs compute the decal coordinate from the second UV set with i_customGraphic (c190 /
  c191, a 2 x 3 affine). SkaterPresEntity 0x82784B88 stores each zone's placement and builds it with 0x82C2E3A8, run
  concretely (research/private/tu3/vmx_run.py, with the rw swizzle table its static initializer 0x82F83480 fills):
  U = s (cos r u - sin r v) + 0.5, V = 2 s (sin r u + cos r v) + 0.5 with u = x + tx - 0.5, v = y + ty - 0.5 (matches the
  game function to 1e-6 over varied inputs). Port: as TU3, the part's i_decal is the stamp sheet itself and the decal
  coordinate is i_customGraphic x the second UV. The cacstamp pixel programs sample i_decal at interpolant o0.zw (all four
  translated programs), so map.frag puts the mapped coordinate there for a stamped part (bank word 12 = zone slot + 1),
  clamped half a texel inside the sheet. The map comes from the frame (FrameParams::cas_graphics, which the set fills from
  the record every frame, so the adjust screens move / scale / rotate it live with no rebuild) or, outside the set, from the
  bank (words 20..25, the placement it was built with; tools/cas/cas_build.py custom_graphic). Choosing another stamp still
  rebuilds (a new texture), as TU3 loads its sheet.
- Gameplay D-pad gestures (side-session notes `cas-gameplay-gestures.md`): the record's four ids {Up, Down, Left, Right}
  (+8220..+8232) reach CharacterGesture::Update 0x82BAA320 through ISkaterAnim +56; the port already has the node
  (animation/host/src/motion/gesture.cpp, B_GSTR_<NAME>_<BOTH|RIGHT|LEFT>_<INTO|CYC|OUT> from OnBoard.abin) and the D-pad intents,
  and now feeds the selections from the record (GraphSkater::set_gesture_selections) with force_brake_bypass true
  (sub_82594AA8: no FE state 55 / 27 in play). The Down slot scatters pedestrians for 180 s in TU3 (Living World, not ported).
- Shaders: cacstamp_skin multiplies the skin by lerp(1, decal.rgb, decal.a) (the tattoo sheets are opaque, ink on white);
  cacstamp_cloth / cacstamp_shift blend lerp(base, decal.rgb, decal.a) (logo sheets have transparent edges); so the bake
  repeats the sheet's edge texels outside the stamp (I: a clamped sampler), which is neutral for both. The held deck is
  the viewer's articulated retail board (private/retail-board/board.s3skater) dressed with the build's Retail_SkateBoard
  bank; tools/retail_board_export.py now also exports the deck's second UV so its graphic lands (both deck models share the
  primary UV layout; only skateboard_stampable has the stamp chart).

## Gestures, posture, gender in the set (V / I)

- PlayGestureAnimation 0x82604AD0 runs from OnMenuHilight on the four gesture rows and when a row's gesture changes. The clips
  are data/anim/cac_<gender>_<gesture>.abin in miscload.big (CAC hierarchy, 131 bones; bones 0..65 have CAS_STAND's parents);
  the shipped axe files have no clip (nothing plays). Three of the port's table clip names were wrong (getouttheway,
  getoutahere, thumbsdown). Port: tools/cas/bake_gestures.py bakes them to CASC clips; the deck viewer plays one once over the
  CAS_Stand loop, then the loop resumes (HOST: switched, not blended). The gesture clips animate SKATEBOARD_ROOT but park it
  at a fixed (0.651, -1.0, 0) in the CAC frame in every frame (the cac_viewer banks' parked board track), a metre under the
  floor, so the held deck leaves view while a gesture plays and returns with the loop (the port follows the authored track;
  I: TU3 shows the same).
- The set's waiting loop is cac_edit_<gender> CAS_STAND (Character::CASAnimationManager::LoadBaseAnims 82532E58 requests
  cac_edit_male / cac_edit_female), not cac_viewer_*: its right hand grips the held board and SKATEBOARD_ROOT is authored in
  the grip, so the deck is root x SKATEBOARD_ROOT global x inverse(board root bind) with no hand offset (Drifty's
  research/CREATE_A_CHARACTER_POSES_AND_FINGER_ANIMATION.md, merged from origin/main 0b5e024). The port bakes both with
  tools/cas/bake_cas_clip.py --bank-path <game>/data/anim/cac_edit_<gender>.abin (CASC v2, 66 bones); the earlier
  cac_viewer clip left the hand open beside a hand-tuned deck. Gestures (the same 66 CAC bones) and the posture poses
  layer over it; the cac_body turn and LT / RT turn the presentation root and the held deck together.
- Camera FOV: the cac_camera FOV is not a tan-lens angle. The native projection (827FFDD0..D8, 82802BDC..C84) scales y by
  1 / (fov radians x 2 / pi), so the host lens is 2 atan(fov / 90) (35 -> 42.5 deg); the per-menu shots used the raw value
  before and framed too tight (the "face-high" close-ups).
- Twist / helper joints: the CAS clips animate bones 0..65 only; the sleeves and shoulders of the clothing skin to the
  presentation helper joints (LeftArmTwist, RightArmTwist, ...), which TU3 derives every frame from their drivers (82474A80,
  the same pass the gameplay skater uses). The viewer runs that pass on the CAS pose too (drivers' local rotations from the
  CAS globals); copying the arm matrix rigidly instead made a pose-dependent flap on the Customizable Tee's sleeve.
- Posture: sub_82539688 maps record posture (+8216) 1 / 2 / 3 / other to cac_posture posture_stiff / posture_slouch / posture_buff
  / posture_normal and posts it to the CAS skater (message 32 with the body key). cac_posture names CAS_Stand_Stiff / _Slouch /
  _Buff: whole 501-frame waiting loops in the same cac_edit_<gender> bank (CAS_STAND_STIFF / _SLOUCH / _BUFF), each with its
  own held-board grip. Port: the set swaps the loop live (tools/cas/bake_cas_clip.py --clip CAS_STAND_<V> ->
  private/cas/cas_edit_<gender>_<stiff|slouch|buff>.clip). The earlier port layered the gesture files' POSTURE_*_POSE over
  CAS_STAND, which pulled the hand off the board (the user saw it with Hunched); those poses now apply over a gesture only (I).
- Camera: a new state's cac_camera cuts (the user: retail snaps between menus; the earlier 5% per frame blend was a guess).
- Female records show cac_viewer_female's CAS_STAND (pose + loop baked like the male's). The female heads carry a second
  material loop with one fixed material ("lambert1") and global_ethnicity_* morph targets: TU3 names neither a material for that
  loop nor any ethnicity morph (no such string in the image), so cas_build.py passes the fixed material and leaves those morphs
  at 0.

## Brand filters (menu 32) (V)

The FE ctor fills +6128 with AttribSysUtils::GetCollections(sponsor) 0x828DA0D8: the LEAF sponsor collections (a set difference
of keys minus parent keys), sorted by 64-bit collection key (96 brands; default / misc / truck / shoe / wheel / board drop out).
GetNumItems 0x825A7308 (menu 32: that list), GetItemText 0x825FF018 (menu 32: the sponsor's halId), OnMenuSelect 0x825FE4EC (the
brand filter object +5260 takes the sponsor key and the part-string index of its name, becomes the Filters choice, then
PopToScreenState(10)); the filter accepts parts whose ManufacturerID equals that name. GetSponsorLogoFileName 0x825FFA38
(menu 10, not the remove entry): the part's ManufacturerID ("no_brand" when empty) -> sub_82604070, the first brand of that
list whose name field equals it (case-sensitive) -> its logo path field (Hash_FF4850A86FD9E4C9,
"fe\source\images\sponsor_logos\<x>"), else "no_image". The host loads those RX2s (work/retail-ui/authored/source/images/
sponsor_logos, all 96 present) into two pooled UI slots. (I) Menus 31 / 32 are not reachable in
retail: no option has sub-menu 31, ReceiveInput has no key for it, and GetFilterText answers "#" (the filter tab stays hidden).

## The record in gameplay (V; trace in the side-session notes `cas-equipment-feed.md`)

- Records: 5 at 0x8309A800 + 23904 x slot; the CAS edits one in place (sub_825FAFF0 -> CASSimManager::Startup 0x82535D10);
  CACBackEnd::LoadData / SaveData 0x82519878 / 0x825199B8 persist them raw. A fresh record: CACRecord reset sub_82DDE700
  (stance 0, style 3, posture 0, male 1), then sub_82519538 / InitializePlayer 0x8253D470 set truck = wheel = 0.7.
- Character::PlayerLoaderImpl::ApplyPlayerAttributes 0x827D8450 is the only reader; it runs at game start, after
  Create-A-Skater exits (OnSimCharacterLoaded 0x827D8338) and on a difficulty change (sub_8260DE60). It copies into the
  player's Sk8::BE::PlayersBackEnd entry (global 0x83067068, 7 x 168 bytes from +16; the human player is index 0, I):
  truck (+8196) and wheel (+8200) unchanged to entry +144 / +148, stance as a regular flag (+8208 == 1) to +104, style raw
  to +108, male to +105, hat to +152.
- Physics: sub_82593640 (0x82593988 / 94) copies the entry's truck / wheel into AnimOut +10788 / +10792 and
  PhysicalPlayerHiLOD::ProcessAnimOut 0x82DB5BE0 into ProcessedPhysIn +2760 (truck tightness: SpeedWobble / steering tilt)
  / +2764 (wheel hardness: slide friction, straighten); an Actor with an AI controller (type != 4) uses 0.7 (0x821161AC).
  No clamp or remap on the way (the 0..1 clamp is the FE edit).
- Animation: Sk8::GetCACSettings 0x82590B50 (from Actor::Actor / Actor::Reload) -> SkaterAnim::Initialize 0x82B97E38:
  NaturalStance = (regular flag == 0), so record 1 = regular; for a custom skater style 0 = no style call, 1 Loose,
  2 Gonzo, 3 and above Aggressive (a pro takes its own name). Posture 1 / 2 / 3 -> 0 / 1 / 2 goes to SkaterAnim +15000
  (Initialize, and the live path sub_82B987A0 via the subobject at +14960, +40). Its consumer sub_82B984C8 (a virtual,
  vtable entry 0x8231E120) emits SetSQTById(min(+14992 + posture, +14996)) + AddSQT only while the byte at +15004 is set,
  and that byte is written only by the constructor 82B973C8 (0) and sub_82B984C8 itself (0): a scan of every D-form store
  at 14992..15004, of addi forming those addresses and of 64-bit stores finds no other writer, so the posture pose never
  applies in gameplay (V by scan; posture shows only on the CAS skater, message 32). The four gestures go to SkaterAnim
  +15228..+15240 (subobject +268..+280); their readers are a x33 field hash (82B98AA0) and a block copy (82BA9E20).
- Stance of a fresh record: the reset sub_82DDE700 stores 0 and nothing else writes record +8208 except the Edit Style
  toggle (ReceiveInput 0x825FD1C0..E8) and Unpack; GetStringValue 0x82600118 labels 0 ID_CAC_STANCE_GOOFY (0x822025A4) and
  1 ID_CAC_STANCE_REGULAR: a new TU3 record is goofy until edited.
- Port: main.cpp samples the session's record at spawn (each map load, so after Create-A-Skater and a reload): truck ->
  GraphSkater::set_truck_tightness (Processed2760), wheel -> Processed2764, and for a custom skater (not a pro from the
  picker) stance and style -> GraphSkater::set_customisation. HOST: only once a record has been saved (private/cas/
  record.txt); the port has no new-career flow, so without one the default skater keeps the old defaults. Record defaults
  follow a fresh TU3 record (goofy, style 3, truck = wheel = 0.7). Posture needs nothing in gameplay (above). Not ported:
  the live "Default" style call.

## Input timing, navigation, the exit popup (V; full trace in the side-session notes `cas-input-timing.md`)

- Tick: GameModule::Update 0x826D78B0 calls `FrontEndManager::Update(1666)` once per 60 Hz game tick, and
  StateManagerFrontEndBase::Update 0x82D0A158 calls every state's OnUpdate with the constant dT 16. Nothing in CaC's OnUpdate
  scales by time, so every held-input effect is a constant step per tick. Port: main.cpp runs `cas_analog` from a 1/60 s
  accumulator, and the `stick=` test hook counts ticks.
- Turn: LT / RT (byte / 255, no dead zone, used when >= 0.02) post cMsgPresCASCharacterRotate 0x9870ECF8. Its handler 0x8253B618
  adds `value * rate`, where the rate is cac_body `Hash_165367CDE7FF6727` (0.1 rad for every body). At full trigger that is
  6 rad/s. The port previously applied 0.05 per rendered frame.
- Adjust screens (menus 7 / 8 / 34..36): LB - RB times 0.01, L-stick Y times -0.1, R-stick X times -0.005, R-stick Y times
  0.005, once per tick, each gated on |v| > 0.01.
- Sticks: cXenonPadDevice::MapStateToButtons 0x8296D5F8 applies a radial dead zone,
  `s = m < 0.001 ? 0 : clamp((m - 0.25) * 1.4285715, 0, 1) / m`, to both sticks before any FE read. The port's version is
  PauseMenuHost::fe_stick.
- Navigation: input.cfg defines `AptUp = LStickU.repeat || DPadU.repeat` (likewise Down / Left / Right), each with its own pad
  record. cInputPad::Update 0x82966F30, once per tick, works as follows:
  - held is value > 0.5;
  - a change locks the record for 3 polls;
  - repeat pulses on the press poll, 24 polls later, then every 12.
  A / B / X / Y / shoulders / Start are pressed edges only. Port: PauseMenuHost::fe_directions, for every FE screen. HOST:
  the park editor's place mode keeps the stick for its cursor.
- Exit popup (Finish 0x82603290): an sPopupInfo with the constructor defaults (0x82D0B0B0), so mStyle 0 = popup/sk8popup.swf and
  mIsCancellable = 0. sk8popup's Refresh then adds no B Cancel button, only "A Select", and B does nothing. The port's
  ConfirmPopup::cancelable defaults to false. The body field is `wordWrap + multiline + autoSize 'center'` at width 500, so the
  sentence wraps onto two lines. The field is `createTextField('body', 1, 390, 100, 500, 1)`, and the movie spaces its picker
  by `maxscroll * bodyLineHeight`, so maxscroll counts wrapped lines against that 1 px height (retail's spacing fits two
  lines). Port (apt_script / apt_renderer):
  - script `wordWrap` and TextFormat `align` are instance state;
  - a wrapped autoSize field keeps its width;
  - maxscroll counts the wrapped lines.
  The movie's own dim ramps over 23 frames (intro). The user's side-by-side capture shows retail fully dimmed (141 -> 7) on the
  frame the port's ramp began. The port therefore runs the intro to IntroComplete within the popup's first update. I: the
  retail mechanism was not traced. Retail's final dim (about 7) is darker than the movie's 0xE5 alpha gives (about 14).
- APT instance names resolve without case: controls/highlight_category places `mArrowRight` and its script drives
  `mArrowright`. AptInstance::child falls back to a case-insensitive match, which brings back the Edit Style row arrows.
- A clip a script renamed is still found by its placement name (I, from retail). controls/image_renderer's Init sets
  `this.mRenderComponent._name` to its reserved image index each time it is initialised; Create-A-Skater's thumbnails run
  Destroy (DeleteThumbBrowser) and Init again on every visit. AptInstance keeps `placed_name_` as the last lookup fallback.
- Shadows in the set: each cac_camera's rendering collection (`Hash_241CC15BA939C1BA`: csm_cas_body by default, csm_cas_head /
  face / hat / ...). Details are in the side-session notes cas-set-rendering.md. The port loads them for location "cas"
  (retail_shadows.cpp) and switches on the camera (DebugViewer::set_shadow_collection).

## The skater from its parts (in place; 2026-11-01)

TU3 builds the CAS character from components (CharacterEntity::CreateCopyFromComponents 0x82C25AE0) and swaps parts on it
in place; the port did a Python rebuild (old project worker -> glTF -> tools/glb_to_skater.py, about 2 s) and then reloaded
the whole set with a new menu host. That reload was the freeze, it delayed and reordered the hover previews, and its
`open_cas` (crossbar toggled on, then `open_screen` making it play its leave) was the "test menu" flash.

The port now works as follows:
- **Reading the parts:** `assets/cas_parts.hpp` reads the part data straight from the game's
  `data/content/createacharacter.big`:
  - the cas_db recipe XML (`cas_db.cpp`: `<comp>/<mod>/<lod idx=0 arenaid>/<matinst>/<matvar>`, `<mat type>/<sp chn>`);
  - each part model's RX2 (`cas_part_geometry.cpp`: skin, bones, dense morph targets);
  - each material's texture RX2s, plus the per-part native bank (`cas_part_material.cpp`).
- **Assembling:** `tools/deck_viewer/cas_live_skater.hpp` caches parts, textures and banks for the process and assembles on
  a worker thread.
- **Showing:** `DebugViewer::replace_character` swaps the skater in the running scene (`DebugViewerOptions::live_character`):
  - It re-uploads the set, board and skater with the pipelines reused.
  - The new skin is renumbered onto the live joint table by name.
  - Joints the host has not posed ride on their parent.
- **Morphs:** a morph-only change sets the new positions at once (`set_character_positions`).
- **Gender switch:** this still reloads the set, because the set's animation and posture loops are per gender.
- **Opening:** `open_cas` opens Edit Skater with no crossbar (`PauseFrontEnd::open_screen_alone`).
- **Finish:** writes the player's skater from the same assembly (`save_skater_model` / `save_material_maps`).
- **No fallback (2026-11-11):** the Python build (`tools/cas/cas_build.py` through the old recomp project's venv) is no longer
  run. It only ran when the live builder was not ready, i.e. without createacharacter.big / db.big / shaders_final.big, which
  the Python build needed as well. Without the live builder Edit Skater now keeps the skater it entered with, releases its input
  and logs `CAS revision N not built`; Finish logs `CAS final build failed (no live builder ...)`.

## Runtime data (2026-11-11, branch cas-retail-direct)

Edit Skater and the Free Play skater picker read every input from the game's own files at run time. Nothing is converted
first. The table lists what replaced each converted file, the reader, and how it was checked against the file it replaces.

| Input | Read from (retail) | Reader | Replaces (converted, no longer read) | Check |
| --- | --- | --- | --- | --- |
| Attrib collections: the 18 classes of cas_export.py `CLASSES` (cac_* tables, sponsor, camera_shots) | `data/big/db.big` skaterschema + skatercollections vault, both summary reports for names | `assets/src/cas_attrib.cpp` `AttribDb::load(AttribDatabase)` | `private/menu/cas/attrib.txt` (cas_export.py from `private/mission-data/collections.jsonl`) | `skate3_cas_retail_tests`: 612 collections in vault order, all 612 named, 13,496 fields with identical text; 33 ms |
| Part database | `data/content/createacharacter.big` + DLC packs | `cas_sources.cpp` (unchanged); since 2026-11-11 the part table from the chosen `.recipe` (`PartDb::load_recipe`, research/CAS_PART_TABLE.md) | `private/menu/cas/parts.txt` fallback dropped: `ensure_loaded` fails without the cas_db | `memcard_save_tests` CasSession checks now run on the cas_db; `cas_dlc_tests` compares the `.recipe` table with the `.xml` rows |
| The set (DIST_CreateSakter) | `data/big/miscload.big` `data/content/world/models/DIST_CreateSakter.rx2` + `_Textures.rx2` | `assets/src/cas_set.cpp` `load_cas_set` (the water / sky-scenery reader `load_world_model_map`) | `private/cas/CreateSkater.skate` (pack_createskater.py) | `skate3_cas_retail_tests`: 7 materials (retail blocks, bindings, parameters), 17 textures (every texel of the RGBA decode), 170 vertices bit-identical, 309 indices; 13 ms |
| Waiting loop CAS_STAND, posture loops CAS_STAND_STIFF / _SLOUCH / _BUFF | `data/anim/cac_edit_<gender>.abin` (loose on the disc), else the same retail file under `--anim-assets` `private/stock/data/anim` | `tools/deck_viewer/cas_bank.hpp` `CasBank::clip` (skate3_anim_data `AnimationFrames`, new `PartCoverage::leading`) | `private/cas/cas_edit_<gender>[_<posture>].clip` (bake_cas_clip.py) | `skate3_cas_bank_tests`: 8 loops x 33,132 SQTs bit-identical, parents and bone names equal |
| Gestures | `miscload.big` `data/anim/gesture/cac_<gender>_<gesture>.abin` | `CasBank::clip` (the file's one clip, bound to CAC_MALE / CAC_FEMALE) | `private/menu/cas/gestures/*.clip` (+ the extracted `.abin`; bake_gestures.py) | 90 files, 88 with a clip (the two axe files have none, as before), 374,682 SQTs bit-identical |
| Posture poses (layered on a gesture) | `miscload.big` `cac_<gender>_wave.abin` POSTURE_STIFF_POSE / _SLOUCH_ / _BUFF_ | `CasBank::pose` | `private/menu/cas/gestures/posture_<gender>.casp` | 2 x 198 SQTs bit-identical |

Labels:
- RECOVERED: the data layouts (vault records, RX2 model / texture records, ABIN parts).
- HOST, kept for parity with the converted files (not TU3 behaviour):
  - Attrib value text. Numbers are Python repr, vectors comma joined, refs `class:KEY:name`. The readers parse this text, so
    it is rebuilt by cas_export.py's rules.
  - The set's placement. It moves from (-3.5, 200, -7) to the origin and turns 90 degrees about +Y.
  - The set's render-only collision (its visible triangles) and the converter's texture / material names.
  - Clip bones: the bakers' first 66 bones, with identity for bone 0 and for bones a clip does not animate.
- INFERRED: `PartCoverage::leading`. The CAS banks' clips have 16 parts against the hierarchy's 17. Hierarchy part 10 (12
  bones from bone 70) has no clip part, so clip parts 10..15 do not line up positionally. Decoding stops at the first part that
  does not line up. Bones 0..69 come from parts 0..8, as the reference decoder's positional placement gave them. TU3's
  part-id matching for the later parts is not traced (nothing reads those bones).

Choices:
- **Set frames.** The set keeps the packer's face-averaged normals and zero frames (`CasSetOptions::retail_frames = false`)
  so it looks as before. The packer decoded no RX2 frames, and the set never had a `.s3frames` sidecar. With `true` the
  environment.default / .decal / environmentsimple meshes take the RX2 frames a district reads. That is closer to TU3 but
  changes the set's shading: check it against retail footage before switching.
- **Set textures.** These are the stored originals (format and mips), like the world districts. With `--no-world-textures`
  they are the RGBA decode the packed file held. The captures below compare both.

Captures (2026-11-11). Setup:
- Two scratch copies of the playtest's `_internal` (the playtest itself untouched) under the session scratchpad, outside the
  repo tree, so no "skate 3 data" folder up the tree is found.
- "before" keeps the converted files and runs main's build (build-main, 8878408).
- "after" has `private/cas/{CreateSkater.skate, CreateSkater.source.json, *.clip, *.sqt}`, `private/menu/cas/{attrib.txt,
  parts.txt, gestures/}` removed (the playtest has no collections.jsonl) and runs this branch.
- Both use a copy of the playtest save, `--hidden --no-controller --mute-audio --menu-screen MyCareerTeam`, scripted
  `--menu-input`, and `--screenshot` (fixed 1/60 s scene steps).

Results (1600x900):

| Screen | Default (stored set textures) | `--no-world-textures` (RGBA, as packed) |
| --- | --- | --- |
| Edit Skater main (set, saved skater, held board, waiting loop) | 61.0% of pixels differ, max 57: the set's wall / floor texels (BCn decode + mips) and what shows through the translucent menu (panel: 1,055 px, max 3) | 0 of 1,440,000 differ |
| Body Mods > Body Shape (Size morph row) | 60.8%, max 57, the set | 0 differ |
| Merchandise > T-Shirts (part list, brand panel, hover preview built in place: revision 1) | 56.9%, max 7, the set | 0 differ |

- The "after" logs show CAS_ATTRIB (612 from `private\game-data\big/db.big`), CAS_SET (miscload.big, 0 unresolved slots),
  CAS_ANIM (the stock copy of cac_edit_male.abin) and `CAS showing revision N in place`.
- Every run shut down clean with 0 validation messages.
- Not covered: a morph value change. The scripted `pad=right/N` hold does not reach the morph rows, which read the left stick
  X or the held D-pad. The morph table itself is field-identical by test.

Game data lookup:
- The set and gestures come from `--game-data`'s miscload.big, else `assets::find_cas_game_file`.
- `find_cas_game_file` searches, in order: the folder of `--game-data`; the folder of the createacharacter.big in use;
  `private/game-data`, `../game_data[/data]` and `../data`; then `skate 3 data/game/data` up from the working folder.
- The playtest's `private/game-data` has no `anim/` folder, so it finds `cac_edit_<gender>.abin` in the installation's stock
  folder (`--anim-assets`). That copy is the same retail file, SHA-256 `9a0e7d01...` for the male bank (see
  CREATE_A_CHARACTER_POSES_AND_FINGER_ANIMATION.md).

Not changed here:
- The item thumbnails (`private/menu/cas/thumbs`, from fedynamic.big by cas_export.py). The cas-skater-photo session may move
  them.
- `private/cas/profile.txt` (cas_setup.py's default skater). It is used only when neither the save nor record.txt has a
  skater. CACRecord::Init's own defaults are not recovered.
- The offline scripts (cas_export.py, pack_createskater.py, bake_*.py, cas_build.py) remain in tools/cas. The runtime no
  longer needs their outputs.

## Port

`assets/include/skate3/assets/create_skater.hpp`, `assets/src/create_skater.cpp`: PartDb, AttribDb, Record, CasSession and
CreateSkaterScreen (the FE state). Locked clothes: "Locks and new marks" above. The skater is assembled in place ("The skater
from its parts" above).

## Closet kept between runs (2026-12-10, ported from the Community Edition)

User (on the Community Edition): "switching genders now just sometimes resets the skater completely", then "put TS in cpp". CE main
65e37ed4; the same code here.

- Within a run the switch is right (the CE check: a cap came back after male -> female -> male). TU3 keeps the closet (CACRecord's two
  outfits, StoreCurrentOutfitInCloset 0x82DDF3A0 / SwitchToOutfit 0x82DDF428) IN THE SAVE, so the other gender's look comes back after a
  restart; the port kept CasSession::closet for the process only (the save's closet bytes are kept as read, not mapped), so the first
  switch of a run gave InitializePlayer's new skater of that gender.
- Now (HOST): save_record writes the player's other-gender outfit beside record_path (`closet-male.txt` / `closet-female.txt`,
  Record::save's own text format; the worn gender's file is removed) and ensure_loaded reads it back into the closet (CAS_CLOSET log
  line); a body part the file names that the run has not takes that gender's default part. Teammate slots (cac_slot != 0) are left as
  they were.
- Checked on the CE (same session code): a scratch playtest layout, run 1 male -> female with a red cap -> male -> Finish wrote
  closet-female.txt; run 2, a new process, male -> female gave the capped female. Test: memcard_save_tests "closet" (runs with its
  --cas data).

## The held board's trucks (HOST, 2026-12-07; user: "truck falls to the side in edit skater it shouldnt")

- The skater sets (Edit Skater, Swap Skater, the Free Play / Call Skater pickers) draw the board in the hand from the board's
  physics bodies as they were when the set loaded (main.cpp `scene_board_rest`), turned onto the hand. board_skin_poses leans each
  truck by its axle (the two wheel bodies) against the deck; wheels that had not settled level leaned a truck for the whole visit,
  most with Loose trucks (the rig's lean gain). A held board has no ground to lean on: `DebugViewer::set_board_at_rest(true)` in the
  sets makes board_skin_poses draw the trucks as built (no lean, no compression). Riding is unchanged.
- Checked: Edit Skater with the "My version" profile (Loose trucks): the old build's lower truck leaned to the side, the new build's
  trucks are square to the deck; rendering_tests "A board at rest keeps its trucks as built"; ctest 247/247.
