# University mission entries

Checkpoint: 27 October 2026. Local implementation; no publishing authorized.

## What runs

`EntryController` discovers source-backed initial Owned objective entries near
original locators. D-pad Up opens the game-authored signup poster; A/Enter
accepts into the objective probe; B/Backspace declines. Selection is held during
confirmation. Reopening restarts the original intro; leaving plays its outro.
Confirmation holds simulation as a HOST policy. Camera/physics algorithms were
not changed. The deck viewer loads entries automatically when built with missions and the local bundle exists; --mission-inspect film_univ_05 additionally chooses that initial spawn.

Presentation is loaded from the owned frontend, including imports, original
fonts/textures/glyphs and ActionScript layout:

- `source/screens/hud2/actionoverlay2.apt`: nearby signup HUD, state1.
- `source/screens/challenge/challenge_signup.apt`: normal signup, state20.
- Original `challenge_info` objective list and panel/button controls.

The provider supplies exported mission title/description and initial Owned
objective display hints. Rewards/statistics/image/team services are unavailable;
the authored mBoards/mOnlineBonus sample sections are hidden, including 1234.
Native world signup ribbons/figures are not implemented; no substitute art added.

## Evidence

RECOVERED from supplied Skate 3 TU3 symbols and mapped code:

- cChallengeSignUpManager::PerformBBoxTests at82D53B38 tests signup entries.
- ReevaluateActivityPrereqs at82D53F70, scalar callsite82D54110..44, reads
  global field8022BA64CB8E431D and supplies it to82BD2858.
-82BD2858 is annotated ActivityUtils::GenerateLocationActivityBBox(float,
  tLocationID const&, AABBox&, cLocationManager const&). Nonpositive input falls
  back to40.0f (821EB794; scalar branch82BD2884). The input extent is replicated
  to three scalar words. Native VMX128 bounds operations remain partly undecoded.
-82D53ED8 resolves location through8255B0A8, annotated
  Attrib::Gen::challenge_global_data::Location.
- SignUpHUD::UpdateDPadUp826660F0; PlayerAcceptChallenge82D52C98;
  PlayerDeclineChallenge82D52D68. Original controller has11states; only the local
  roaming/confirmation/active subset is implemented here.

Original extents include films/photos3, OTS10, teleports3.5 and tutorial4.
INFERRED: using these as cube half extents around locator translation matches
scalar construction/name evidence; native overlap math is not fully verified.
HOST: deck point test, nearest-distance priority, exposing local source-backed
entries without career prerequisite/save gating, modal simulation hold.

S3MIS002 adds a positive float extent after each mission's five strings. All125
University definitions retain original data,348 original source predicates and
684 volumes. Not all125 are eligible source-backed signup entries, and none of
these counts is a playable-mission claim. Bundle SHA256:
bdb14228823720316a74d0060f7be414762ede2f191a390d08a6305ca1b44cdb.
Legacy S3MIS001 loads with extent0 (no signup eligibility).

Private evidence: private/missions/entry-research/ (scalar disassembly, logs,
screenshots); private/missions/entry-ui/ (original APT actions/import audit).
Base-XEX/TU3 identity/signature and annotation provenance caveats remain in
PARTIAL_DEBUG_SYMBOLS.md. Generic PPC Capstone cannot prove VMX128 semantics.

## Remaining work

Native priority and prerequisite evaluation, high/low priority controllers,
skater bounding-box overlap, career unlock/save gating, slowdown, intro/spawn,
world ribbons, mission retry/abandon and full objective scheduling/results remain
unported. Acceptance starts the existing position-only predicate probe, not a
fully admitted native mission. Missing trick/sequence/score APIs remain explicit.
The Challenge Map admission path is not connected by this change.

## Verification

Fresh root build-vulkan-debug Release/x64 ALL_BUILD succeeded using VS18 MSBuild
/m:1. Full CTest49/49 passed; after final authored reward label/icon cleanup,
both entry tests passed again. Seven original-source scenarios/12assertions and
truncated-bundle rejection pass with S3MIS002. UI tests run the owned original
APT movies and check title/objectives, sample reward absence, geometry and
open/decline/reopen/outro visibility. They are conditional on local frontend data.

The real deck viewer ran65frames with the original signup poster and190frames
with scripted open/decline/reopen/accept. Both exited cleanly, Vulkan validation0.
The final poster screenshot was inspected. Acceptance correctly reports missing
gameplay APIs; this is not evidence of mission completion. Nearby HUD65frame smoke with --no-menu also exited cleanly, validation0;
screenshot inspected. Original prompt/glyph render, although title legibility
against bright world lighting and native placement/style still need comparison
with a retail capture. Pause opt-out and entry presentation coexist.
Initial UI test compile failed due missing viewer includes; existing viewer
target dependency fixed it. Subsequent test caught nested original sample reward
rows; all unprovided reward labels/icons/amounts were suppressed and retested.
No tests or physics code were removed. git diff --check passes.

## Challenge Map and text placement correction (27 October, later checkpoint)

User report: signup text was placed incorrectly and missions should appear on
Challenge Map. Original challenge_info APT at5F4F..68 uses labelText.maxscroll
(multiplied by authored26 plus10) to move subsequent sections below description.
The interpreter returned1 for all maxscroll queries and textHeight counted only
explicit newlines. The renderer already wrapped words, so script measurement and
rendered line count disagreed. Shared text_lines now supplies rendering,
textHeight and maximum vertical scroll measurement (line count minus visible
lines plus1, minimum1). CRLF is treated as one break. No mission text coordinates,
font size or mission-specific wrapping constants were introduced. Text scrolling
itself remains unimplemented; measurement is host Flash compatibility, not a
newly verified Xbox text-engine transcription.
CORRECTION (2026-11-11, research/CHALLENGE_MAP_PANEL.md 4): TU3's maxscroll is the
line count itself (82CA14D0 output +112 -> mnMaxScroll), lines break on bMultiline
at the full box width, and nothing is clipped to the field height (82CA2118).

Source-backed University entries now populate the original Challenge Map menu.
Selecting a row invokes original SetState20/mcChallengeInfo.SetMode3; its native
provider callbacks receive exported title/description and initial Owned objective
labels. Original CIC, Mission and FEChallengeMap calls/layout/fonts/art run as
APT scripts. Back returns to the list; the original localized Teleport option
requests that mission ID, closes the pause stack, and uses the existing HOST
locator reset to travel there. Proximity signup remains available afterward.
No native travel animation, world-map marker projection, unlock state or complete
MapListing filter hierarchy is claimed. Flat local source-backed test list is a
HOST policy and includes records awaiting career gating. Row ordering remains
catalog order, not recovered native priority.

A second shared interpreter bug blocked map navigation: arrays created by the
native Array constructor lacked Array.prototype methods. AddItem called push,
but the method was undefined and arrays stayed empty. Array lookup now falls
back to the current player's Array.prototype when no prototype was assigned,
including native/host-created arrays. Map player initialization also completes
OnLoaded after AptPlayer construction rather than dropping it while the owning
unique_ptr is still unassigned. No original APT or game file was edited.

Validation: fresh root Release/x64 ALL_BUILD succeeds, full CTest49/49 passes.
The owned-frontend regression now checks a wrapped description and nonoverlapping
following objectives, plus two map entries, navigation, matching selected details,
objective text, Back and selected-ID Teleport request. Initial integration builds
caught a shadowed local and a rename typo; corrected before successful rebuild.
The initial map test exposed the empty Array.push path; no failing check was
removed. Logs and original-action inspection: private/missions/map-research/.

Renderer verification completed: map-details190frame and map-travel310frame
runs exited cleanly with Vulkan validation_messages0. The map screenshot shows
original left mission information and original map art; the description and
objective blocks are separated. Traversing one row down selects film_univ_06;
Teleport logs that exact ID and returns to its original start locator/signup.
The map remains a local flat source-backed list; marker projections are absent.
Screenshots/logs: map-details.png, map-travel.png under the private report folder.

Corrected signup poster65frame smoke also passed/validation0. Screenshot
signup-layout.png inspected: description and Own It/objective rows no longer
overlap. Full career admission/results are still outside this correction.
