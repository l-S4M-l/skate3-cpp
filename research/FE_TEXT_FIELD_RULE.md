# FE text fields: which strings are drawn (TU3 rule and the port)

13 November 2026. Target TU3 Xbox 360. Labels: R = RECOVERED from the TU3 image / a retail trace, I = INFERRED,
P = PROVISIONAL. Started from the park editor's size line (`research/park_editor/fe.md` section 12).

## 1. TU3's rule (R)

The Apt text renderer `82CA14D0` (dump `pe-save/run16/82CA14D0-r.txt`) takes the string a text field holds and

* a string that starts with `#` is a **literal**: drawn without the `#` (a lone `#` is an empty line);
* **any other** string is a **localizer id**: hashed (33 h + c, start -1) and looked up with
  `LocalizerManager::GetPackedString` `8290C1C0` (dump `pe-label14/run9`). An id the string tables do not hold gives
  `LocalizerManager::mDefaultStringFormat.mString`, which is `" "`.

So text that is neither marked nor an id is **never drawn**. That covers

* authored placeholder text left in the movies ("Title", "Sub title", "Late Backfoot Heelflip BS Half Cab", ...);
* a native that returns display text without the `#`: `SkatePark.GetCurrentItemSizeInfo` `825B64E0` (the park editor's
  "Width / Height / Depth" line; the user confirmed retail never shows it);
* a script that puts `undefined` in a field (the string "undefined" is no id).

The movies' own scripts follow the rule: where a native hands back plain text, the script adds the mark itself
(core_menu: `"#" + GetLocalizedFormatNumberString(sales)`; objectdropper: the sub-category rows "Premade (14)" from
`GetSubCategories` `825B4988` reach the field with a `#` the script prepends).

Not read (P): what TU3 does with **authored HTML markup** in a field's initial text (challengemap.apt's legend rows hold
`<p align="left"><font ...>ID_DPO_KILLEDIT</font></p>`). The Apt text record has no html flag (`apt.cpp` `read_character`)
and the port has no markup parser.

## 2. The port before 2026-11-13 (HOST)

`AptInstance::set_text` dropped a leading `#`; a script's `text` / `htmlText` assignment (`apt_script.cpp`
`set_clip_property`) and the authored text (`AptPlayer::create`) localized only strings that start with `ID_` and are in the
tables, and drew **every other string as it is**. An `ID_` key missing from the tables was drawn as the raw key (script) or
left empty (authored).

## 3. The port now

One function holds the rule: `AptInstance::set_field_text(raw, wide, origin)` (`assets/src/apt_renderer.cpp`), called for
the authored text (`origin` "initial") and for every script assignment to `text` / `htmlText` ("script"). The key lookup is
`AptLocalization::find`, which already hashes the way TU3 does, so any string can be looked up as an id.

| string source | rule that draws it |
| --- | --- |
| authored text, every movie | TU3's (section 1) |
| text a script sets, **strict host** (`AptHost::strict_field_text()` = true) | TU3's |
| text a script sets, any other host | the earlier rule (section 2) |
| text a native port writes with `set_text` | literal (unchanged) |

Strict hosts (2026-11-13): `ObjectDropperScreen` (the park editor's catalogue, FE state 53, and the open-world dropper,
state 55) and `ObjectQuickMenuScreen` (state 54). Their natives return what TU3's return, so
`GetCurrentItemSizeInfo` hands back TU3's unmarked text again and the rule blanks it.

What a script reads back from `text`: in a strict host the string the field was given (the id or the `#` literal; I: TU3
stores the string and localizes only when it draws); elsewhere exactly what it read before the change
(`AptInstance::read_back_text`), so no script of a non-strict screen runs differently.

A movie without string tables (tests, tools) draws the string as it is (HOST).

### Why the other hosts are not strict yet

Their natives hand **display text without the mark** (a port convention from before the rule was known), so TU3's rule would
blank text that retail does show. Each one needs its TU3 native read (does it return `#` + text, or an id?) before the host
can be flipped; marking the port's strings without that changes nothing on screen and can break a script that compares or
hands the string back. Section 4 is the list the audit found.

### Switches (HOST, read once per process)

* `SKATE3_TEXT_AUDIT=1`: prints `TEXT_AUDIT BLANK|LOCALIZED <origin> applied|kept <movie> <clip path> raw '..' was '..' tu3
  '..'` once per movie and string for each string the two rules show differently ("applied": TU3's rule drew it; "kept": the
  earlier rule did).
* `SKATE3_TEXT_RULE=old`: the earlier rule everywhere (A / B runs). `SKATE3_TEXT_RULE=tu3`: TU3's rule in every host (what
  flipping every host would show).

## 4. Inventory: script-set strings the port still draws by the earlier rule

Found by `SKATE3_TEXT_AUDIT=1` over the scripted hidden runs of section 5 ("kept" lines). Each is display text a port native
(or the host's data) hands to the movie unmarked; retail shows the text, so TU3's native must hand it over as `#` + text or as
an id (I, from the rule; the TU3 natives are not read). Flipping the host to strict needs each of these marked first.

| movie / field | example | port source | host |
| --- | --- | --- | --- |
| `hud2/trickdisplay2.apt` `mcLinescoreHolder/mcLinescore/labelText` | `0` | line score value | `TrickDisplayScreen` |
| `hud2/actionoverlay2.apt` `mSignup/label` | `PCU Tour` | challenge sign-up label | mission entry overlay |
| `controls/panel.apt` `mContent/panel/panelTitle/titleText`, `controls/challenge_info.apt` `mChallengeInfo/mHeader/labelText`, `mDescription/labelText`, `mObjectives/mOwnedObjectives/mObjectiveN/labelText` | `PCU Tour`, "Now that you are back on your board, ...", `Stay within 300.0 ft` | challenge sign-up panel: name, description, objectives | mission entry overlay |
| `hud2/hudobjective2.apt` `mHUD/mTitle/labelTitle`, `mHUD/mObjectives/mObjectiveN/mText/labelText` | `PCU Tour`, `Stay within 300.0 ft` | challenge HUD title and objectives | `HudObjectiveScreen` |
| `main/tiploader.apt` `mTips/mStats/mStatsText/mStatN/statValue` | `01:08.01 s`, `18.0 ft` | loading-screen stat values | `LoadingScreen` |
| `map/challengemap.apt` `mcStuffPanel/mFrame/mInfo/descriptionText` | "Get schooled by Coach Frank, ..." | category description | `ChallengeMapScreen` |
| `controls/menu_part_text_hilite.apt` under `mcStuffPanel` (challenge map rows) | `Training (1)` | `GetStuffMenuItems` (`sub_8262E040`; the "%s (%d)" format is `sub_8262DE10`) | `ChallengeMapScreen` |
| `controls/menu_part_text_hilite.apt` / `menu_picker.apt` under `mSpawnSkater` | `Cuz`, `Seb`, header `Other Skaters:` | skater list rows | `SpawnSkaterScreen` |
| `controls/highlight_selector.apt` `mParkSetup/mContent/mLot/mSubtitle/TEXTLABEL` (and Template) | `undefined` | no lot / template name when Park Setup is opened outside a park (port gap, shows "undefined") | `ParkSetupScreen` |

In the strict park editor screens the only difference left is an `ID_` key the string tables do not hold (the unmounted-DLC
test rows `ID_SKATEPARK_OBJECT_DANNYWAYBRANDEDDLCBILLBOARD`, help text `ID_CAP_PACK_DWGH_DLC_TEST`): the earlier rule drew
the raw key, TU3's rule draws a blank.

Hosts the scripted runs do not reach (so nothing is known about their strings): `EndChallengeScreen`, `RewardSummaryScreen`,
`HudTimerScreen`, `HudDistanceScreen`, `HudTutorialScreen`, `KilledItScreen`, `CreditsScreen`, `ImportSkaterScreen`,
`VideoCalibrationScreen`, `WelcomeSetupScreen`, `PhoneListScreen`, `SaveIndicator`, `ReplayHelpScreen`.

## 5. Checked (2026-11-13, test build `park-editor-ui`)

25 hidden muted scripted runs, each under three rules (`SKATE3_TEXT_RULE=old`, the default staged rule, `=tu3`), one
screenshot at the end of each and the audit trace: the HUD with the trick analyzer / the manual meter, two challenges
(`--mission-inspect ftl_univ_02`, `film_univ_05`: sign-up panel, objective HUD), the pause crossbar, the challenge map with its
legend, Game Settings, Trick Guide, Music Player, Extras, Skate Profile, My Career Team, Replay Editor, Park Setup, Party Play,
My Parks (browser), Save Park (text entry), Create-A-Skater, Skate With, Free Play options, four park editor sessions
(catalogue, quick menu, the locked-item popup, manipulate) and the open-world dropper.

* **Old rule against the staged rule: no text differs on any screen.** 20 screenshots are pixel-identical, Skate With differs
  by 2 pixels; the other four differ only by the manual-meter bar (the meter run saved that setting into the test profile, so
  the runs after it draw the bar).
* The staged rule applied to 75 authored strings (all placeholders or markup, none of them visible before: a script replaces
  them or their clip is hidden) and to 10 script-set strings, all in the strict park editor screens: the size line
  ("Width:18.0 ft Height:2.2 ft Depth:18.0 ft", now blank as in retail) and the two unknown `ID_` keys of the unmounted-DLC
  test. 35 script-set strings were kept on the earlier rule (section 4).
* The challenge sign-up panel (`challenge_info.apt`, whose authored placeholders "Gameplay Difficulty: Medium", "Activities
  Completed: 10/20", "1234", "Gamertag" are among the 75): a screenshot while the panel is up is pixel-identical under the old
  and the staged rule (name, description, "Own it:", the objective), so none of them was being shown.
* TU3's rule everywhere (`=tu3`) blanks real text on the unconverted screens: the challenge map's selected row, the Skate With
  list, the sign-up prompt's challenge name. It also removes Park Setup's "undefined" lines. That is why those hosts are not
  strict yet.
* Tools (session notes folder, not in the repo): `park-editor-ui-textaudit.ps1` (the runs), `park-editor-ui-cmpshots.py` (the
  screenshot comparison), `park-editor-ui-textaudit-{old,staged,tu3}.txt` (the audit lines).
