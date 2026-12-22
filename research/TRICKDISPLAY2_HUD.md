# hud2/trickdisplay2 - retail runtime behaviour (Skate 3)

Source: `work/scoring/hud/data/fe/source/screens/hud2/trickdisplay2.{apt,const}` (extracted from fedata.big).
Disassembled with throwaway tools in `work/scoring/hud/`: `disasm.py` (linear opcode listing), `sym.py` (symbolic-stack pseudocode),
outputs `init_sym.txt` (INITACTION @103204 = 0x19324..0x1a38c, the whole class) and `actions_sym.txt` (all 60 frame actions).
Opcode decoding follows `assets/src/apt_script.cpp` (178/176 = call-and-discard, 157 = branch-if-true, 184 = branch-if-false, 135 = store register).
Everything below tagged CONFIRMED was read from bytecode. Frame time: 16 ms (62.5 fps).

## 0. Wiring (CONFIRMED)

- Root frame 0 action (@102944): `var screen = new trickdisplay2(this)` (`this` = movie root). INITACTION (frame 0) defines the class:
  `_global.trickdisplay2 = function(screen){...}; trickdisplay2 extends MovieClip`.
- **Almost all state is STATIC on the class object** (`trickdisplay2.mScreen`, `trickdisplay2.mForceShow` ...). Methods use `trickdisplay2.<x>` for these.
  A few flags live on the instance/prototype (read through `this`): `mRootScoreModeAnimState`, `mLastSketchy`, `mLastClean`, `mLastTimeRemainingSeconds`, `IsFrench`, `mScoreModeAnimState`.
  A native port can keep one struct; the distinction does not matter for behaviour.
- `trickdisplay2.mScreen` = the movie root clip. All "instance paths" below are relative to it (`root.`).
- Bridge namespaces: `_global.Tricks.*` (all trick/score getters) and `_global.HUDComponents.TrickDisplay_GetSequenceMultiplier`.
  (The older note in SCORING_RETAIL_DATA_S3.md that all calls are on `HUDComponents` is wrong: only the multiplier is.)
- Host-facing entry points: the screen registers itself with `_global.ScreenManager.OnLoaded(mScreen, this)` (in `RegisterScreen`, called by the constructor).
  The host then drives it via `SetState(n)` / `ScreenShow(b)` on the registered instance (ScreenManager.SetScreenState / ShowScreen).
  C++ also calls the globals `_global.TrickDisplay.RefreshTrickName`, `RefreshTrickNameOnly`, `CloseTrickDisplay`, `ContextTrickDone` (aliases set in the constructor).
  `UpdateEntityTricks` is only nulled in `Destroy`; it is never defined (CONFIRMED: no such method body).

## 1. Constructor `trickdisplay2(screen)` (CONFIRMED)

```
super();
S.mScreen = screen;                                  // S = trickdisplay2 class statics
root._x += _global.Screen_EdgeOffset;                // safe-zone shift
_global.TrickDisplayTrickNameOutroDone     = this.TrickNameOutroDone;   // called from root timeline frames
_global.TrickDisplayLineTimerOutroDone     = this.LineTimerOutroDone;
S.mForceShow = true;
_global.TrickDisplay = this;
_global.TrickDisplay.RefreshTrickName     = this.RefreshTrickName;
_global.TrickDisplay.CloseTrickDisplay    = this.CloseTrickDisplay;
_global.TrickDisplay.ContextTrickDone     = this.ContextTrickDone;
_global.TrickDisplay.RefreshTrickNameOnly = this.CurrentTrickModified;
root.mcTrickAnim0.._visible = false;  mcTrickAnim1, mcTrickAnim2, mcTrickAnim3  likewise
S.mLineTimerMaxPoints = _global.Tricks.GetLineTimerMaxPoints();    // stored, never read again in this movie
root.mcScoreModes.mcScore.mScoreText.labelText.autoSize = 'left';
root.mcScoreModes.mcScore.mScoreGlow.labelText.autoSize = 'left';
L = root.mcLinescoreHolder.mcLinescore;
L.mcLineTitle.text = L.mcLineGlow.text = 'ID_SCORING_HUD_LINE';   // localisation key -> "Line:" (text field resolves the key)
L.mcLineTitle.autoSize = L.mcLineGlow.autoSize = 'left';
L.labelText.text = L.labelGlow.text = '#0';
L.labelText._x = L.mcLineTitle._x + L.mcLineTitle._width;  L.labelGlow._x = L.labelText._x;
root.mcSwitch._visible = false;
if (_global.FELanguage.GetLanguage() == 'french') this.IsFrench = true;    // IsFrench is never used afterwards
this.RegisterScreen();                              // -> _global.ScreenManager.OnLoaded(root, this)
root._visible = false;
```
Initial values (executed once in INITACTION): statics `mPendingTricks=0, mTrickList=new Array(), mActiveTricksDisplayIndex=0, mNumTricksDisplayed=0,
mTargetScaleIndex=0, mTrickDisplayOpen=false, mMultiplierOpen=false, mForceShow=true, mLastSwitchState=false, mLastFakieState=false (unused),
mMaxNumContextTricks=0, mContextStatusArray=new Array(false x7), kBIGTRICK_DISTANCE=0, kBIGTRICK_POINTS=1, kBIGTRICK_NUMBER=2, kBIGTRICK_TIME=3 (defined, never referenced), maxFrames=500,
mOutroInProgress=false, mLineTimerInProgress=false`; prototype `IsFrench=false, mScoreModeAnimState=255 (unused), mRootScoreModeAnimState=255, mLastSketchy=false, mLastClean=false, mLastTimeRemainingSeconds=255`.
Note the root starts hidden (`_visible=false`, and root timeline stops via frame 21/35 actions); the root sits on frame 0 until `RefreshTrickName` plays `intro`.

## 2. SetState(state) (CONFIRMED) - the host protocol

| state | action |
|---|---|
| 1 | `this.Clear()` then falls through the remaining tests (no match) |
| 7 | `UpdateTrickScoring()` |
| 8 | `UpdateStance()` |
| 9 | `root.mcSwitch.mcTextSwitch.gotoAndPlay('empty'); root.mcSwitch._visible=false` |
| 10 | `UpdateMultiplier()` |
| 11 | `UpdateLineDisplay()` |
| 18 | `ScreenShow(true)` |
| 19 | `ScreenShow(false)` |
| 20 | `root.multiplier_mc._visible = false` |
| 21 | `root.multiplier_mc._visible = true` |
| 24 | `root.mcScoreModes.mcScore._visible = false` |
| 25 | `root.mcScoreModes.mcScore._visible = true` |
| other | ignored |

Skate 2's rewrite enum (7 TrickScoring, 10 Multiplier, 11 LineDisplay, 18 Show, 19 Hide) matches exactly; S3 adds 1, 8, 9, 20, 21, 24, 25.
20 / 21 / 24 / 25: the lessons' presentation events 49 and 50 (82578A80 sets the display's flags +141 multiplier, +143 score; the HUD's update
82666BC0 sends the states): PRESENTATION_DIRECTOR.md.

## 3. Methods

All update methods begin with `if (!S.mForceShow) return;` except UpdateStance, CloseTrickDisplay, ContextTrickDone, TrickNameOutroDone, LineTimerOutroDone, SetState.
(UpdateStance has no gate; Clear and CurrentTrickModified and RefreshTrickName and UpdateTrickNames and ContextTrickDone: Clear/CurrentTrickModified/RefreshTrickName/UpdateTrickNames/UpdateTrickScoring/UpdateLineDisplay/UpdateMultiplier are gated; ContextTrickDone/CloseTrickDisplay are not.)

### ScreenShow(bShow) (CONFIRMED)
```
S.mForceShow = bShow; root._visible = bShow;
if (bShow) this.UpdateLineDisplay();
```

### UpdateMultiplier() (CONFIRMED)
```
m = _global.HUDComponents.TrickDisplay_GetSequenceMultiplier();   // number
label = 'x1';                       // default
if (m == 1) 'x1'; else if (m == 1.5) 'x1.5'; else if (m == 2) 'x2'; else if (m == 3) 'x3';   // exact float compares; any other value keeps 'x1'
M = root.multiplier_mc;
M.multiBG_mc.gotoAndPlay(label);  M.multiTimer_mc.mFill.gotoAndPlay(label);  M.multiTimer_mc.mFillTop.gotoAndPlay(label);  M.mGlow.gotoAndPlay(label);
```
Order: multiBG_mc, mFill, mFillTop, mGlow. Each is a 20/115/150-frame clip with labels x1/x1.5/x2/x3 and a stop at the end of every step (frame actions: stop).

### UpdateTrickScoring() (CONFIRMED)
```
info = _global.Tricks.GetGeneralInfo();     // Array, see section 4
active = info[0]; secs = info[4];
if (active > 0) {
  root.mcSwitch._visible = true;
  if (!S.mMultiplierOpen) { S.mMultiplierOpen = true; root.multiplier_mc.gotoAndPlay('all'); }
  sc = root.mcScoreModes.mcScore;
  sc.mScoreText.labelText.text = info[1];  sc.mScoreGlow.labelText.text = info[1];   // info[1] is displayed verbatim (host formats "1,234")
  root.mcScoreModes.gotoAndPlay('set');
  if (this.mRootScoreModeAnimState == 255) this.mRootScoreModeAnimState = 0;       // otherwise unused
  if (info[2] == true) {                                   // sketchy
    if (this.mLastSketchy == false) { this.mLastSketchy = true;
        sc.gotoAndPlay('sketchy'); sc.mSketchy.gotoAndPlay('sketchy');
        sc.mSketchy._x = sc.mScoreText.labelText._width; }
  } else if (info[3] == true) {                            // clean
    if (this.mLastClean == false) { this.mLastClean = true;
        sc.gotoAndPlay('clean');
        w = sc.mScoreText.labelText._width;
        sc.mCleanColor.labelText._x = sc.mCleanPale.labelText._x = sc.mCleanText.labelText._x = w; }
  }
  if (secs > 0) this.mLastTimeRemainingSeconds = secs;
  else if (this.mLastTimeRemainingSeconds != secs) { this.mLastTimeRemainingSeconds = secs;
        root.multiplier_mc.multiTimer_mc.gotoAndPlay(S.maxFrames /*500*/); }   // momentum timer ran out: jump to its last frame
} else {                                                    // sequence ended / nothing active
  if (!(secs > 0)) { root.multiplier_mc.gotoAndPlay('clearlong'); S.mMultiplierOpen = false; }
  this.Clear(); this.ResetLastClean(); this.ResetLastSketchy();
  this.mRootScoreModeAnimState = 255;
  root.mcScoreModes.gotoAndPlay('hide');
}
// line counter (always runs, both branches fall here)
L = root.mcLinescoreHolder.mcLinescore;
if (info[5] > 0) {
  L.labelText.text = L.labelGlow.text = info[6];            // host-formatted line score string
  L.labelText._x = L.mcLineTitle._x + L.mcLineTitle._width; L.labelGlow._x = L.labelText._x;
  L.mcLineTitle._visible = L.mcLineGlow._visible = L.labelText._visible = L.labelGlow._visible = true;
} else {
  L.labelText.text = L.labelGlow.text = 0;
  those four ._visible = false;
}
```
Note `mCleanColor/mCleanPale/mCleanText/mSketchy` are separate localized text sprites (keys ID_SCORING_HUD_CLEAN / ID_SCORING_HUD_SKETCHY); they sit right of the score and are slid by `_x = score text width`.
Label frames used: mcScoreModes `set` (f9..f22, stop at f22, visible=true at f9), `hide` (f23..f125, root sets `_visible=false` + stop at f125; ~1.6 s fade), mcScore `clean` (f10..f49 stop) / `sketchy` (f50..f89 stop), mSketchy `sketchy` (f10..f54 stop).
Subtle: when `active>0` and the previous call left `mcScoreModes` on 'hide' it restarts via 'set' every call (re-triggers each call, f9 sets visible).

### UpdateLineDisplay() (CONFIRMED)
```
t = _global.Tricks.GetLineTimeRemaining();      // seconds (float)
sc = _global.Tricks.GetLineScore();             // fetched but unused (dead)
f = Math.floor(t * 60) - 30;  clamp f to [0, S.maxFrames];     // maxFrames = 500
frame = S.maxFrames - f;                        // 500 - clamp
if (t > 0) {
  if (!S.mMultiplierOpen) { S.mMultiplierOpen = true; root.multiplier_mc.gotoAndPlay('all'); }
  root.mcLinescoreHolder.gotoAndPlay('show');
  root.mcLinescoreHolder.mcLinescore.mcLine.labelText.text = 0;  // mcLine does not exist as an instance => no-op (dead code)
  root.mcLinescoreHolder.mcLinescore.mcLine.labelGlow.text = 0;
  root.multiplier_mc.multiTimer_mc.gotoAndPlay(frame);          // 1-based frame number; goto_frame(frame-1), min 1
}
// no else: hiding is done by LineTimerOutroDone
```
Timer semantics: `multiTimer_mc` (501 frames) is a ring/bar that plays out in real time; setting it to frame `500 - (t*60-30)` places it so it reaches its end (frame 498, label `end`, which calls `_global.TrickDisplayLineTimerOutroDone()`) when `t` hits ~0.
So the timeline position is seeded with the remaining time and then free-runs at 62.5 fps (host must re-seed each update; UpdateLineDisplay is host-called on line-score change, see Skate 2 notes). 

### UpdateStance() (CONFIRMED structure; field meaning UNKNOWN)
```
s = _global.Tricks.GetCurrentTrickStance();   A = s[0]; B = s[1]; C = s[3];     (s[2] unused)
sw = root.mcSwitch;
if (!A && !B)           { sw.mcTextSwitch.gotoAndPlay('empty'); sw._visible = false; return; }
if (A && B)             { sw.mcTextSwitch.gotoAndPlay(C ? 'fakie'  : 'switch'); sw._visible = true; }
else if (!A && B)       { sw.mcTextSwitch.gotoAndPlay(C ? 'switch' : 'fakie');  sw._visible = true; }
else /* A && !B */      { sw.mcTextSwitch.gotoAndPlay('empty'); /* _visible unchanged */ }
```
mcTextSwitch labels: `switch` (f0..f8 stop), `fakie` (f9..f19 stop), `empty` (f20..f29 stop). (Skate 2 hints: stance flags were regular/fakie/nollie; exact mapping of A/B/C UNKNOWN - the host just returns three bools; implement the truth table above.) Also SetState(9) forces the hidden/empty state.
Also `root.mcSwitch` text/localised words are inside the timeline (`switch`/`fakie` art), nothing is set by script.

### RefreshTrickName() (CONFIRMED) - `_global.TrickDisplay.RefreshTrickName`
```
if (!S.mForceShow) return;
if (!S.mTrickDisplayOpen) { root._visible = true; root.gotoAndPlay('intro'); }   // root intro f1..f21, stops at f21
S.mTrickDisplayOpen = true;
m = _global.Tricks.GetCurrentTrickMetrics();     // Array: m[0] = trick name string; m[3] == true => "not counted"/suppress
if (m[3] == true) { this.Clear(); return; }
S.mTrickList[S.mPendingTricks] = m[0];  S.mPendingTricks++;
_global.TrickDisplay.UpdateTrickNames();
```
(Note: UpdateTrickNames is called through `_global.TrickDisplay`, which is `this`.)

### UpdateTrickNames() (CONFIRMED) - 3-slot ring of `mcTrickAnim0..2` (mcTrickAnim3 is never used)
```
if (!S.mForceShow) return;
if (S.mPendingTricks > 0) {
  a = S.mActiveTricksDisplayIndex;
  S.mTargetScaleIndex = a;
  slot(a) = root['mcTrickAnim' + a];
  slot(a).mcTrickName.mcText.labelText.text = S.mTrickList[0];
  slot(a).gotoAndPlay('0');                       // label '0' f1: sets _visible=true, plays f1..f7, stop at f7 (holds)
  if (S.mNumTricksDisplayed > 0) { p = (a-1 <0 ? a+2 : a-1); root['mcTrickAnim'+p].gotoAndPlay('0-1');  // f102..f116 slide/shrink, stop at f116
       if (S.mNumTricksDisplayed > 1) { q = (p-1 <0 ? p+2 : p-1); root['mcTrickAnim'+q].gotoAndPlay('1-2'); } } // f175..f189, stop at f189
  S.mNumTricksDisplayed = min(S.mNumTricksDisplayed + 1, 2);
  S.mActiveTricksDisplayIndex = (a + 1 > 2) ? 0 : a + 1;
  S.mPendingTricks--;
  for (i = 0; i <= S.mPendingTricks; i++) S.mTrickList[i] = S.mTrickList[i+1];   // shift queue down
}
```
Slot timeline (char 5, 260 f): `0` f1-f7, `0Outro` f8-f101 (at f101: stop, `_global.TrickDisplayTrickNameOutroDone()`, `_visible=false`), `0-1` f102-f116, `1Outro` f117-f174 (f174 stop + invisible),
`1-2` f175-f189, `2Outro` f190-f259 (f259 stop + invisible). Slot f0: `_visible=false; stop()`. Name text: `mcTrickName.mcText.labelText` (Futura Shadow 22pt, left).

### CurrentTrickModified() = `RefreshTrickNameOnly` (CONFIRMED)
```
if (!S.mForceShow) return;
i = S.mActiveTricksDisplayIndex - 1; if (i < 0) i += 3;      // most recently started slot
root['mcTrickAnim'+i].mcTrickName.mcText.labelText.text = _global.Tricks.GetCurrentTrickName();   // string
```

### Clear() (CONFIRMED) - plays the name-slot outros
```
if (!S.mForceShow) return;
i = S.mTargetScaleIndex;
if (root['mcTrickAnim'+i]._visible == true) gotoAndPlay('0Outro');
i = (i-1 <0 ? i+2 : i-1);  if (that slot visible) gotoAndPlay('1Outro');
i = (i-1 <0 ? i+2 : i-1);  if (that slot visible) gotoAndPlay('2Outro');
S.mOutroInProgress = true;
```
(The decrement is applied unconditionally in sequence; each of the three slots gets outro matching its age.)

### TrickNameOutroDone() (CONFIRMED) - called from slot frame 101 of `0Outro`
`S.mOutroInProgress = false; S.mNumTricksDisplayed = 0;`

### LineTimerOutroDone() (CONFIRMED) - called from `multiTimer_mc` frame 498 (label `end`)
```
root.mcLinescoreHolder.gotoAndPlay('hide');      // f15..f29, stop at f29 (hides line counter)
S.mLineTimerInProgress = false;
root.multiplier_mc.gotoAndPlay('clear');         // f20..f42 stop (multiplier collapse)
S.mMultiplierOpen = false;
```
(`multiTimer_mc` f498 only calls `TrickDisplayLineTimerOutroDone` then stop; f500 stop.)

### CloseTrickDisplay() (CONFIRMED)
`if (S.mTrickDisplayOpen) root._visible = false; S.mTrickDisplayOpen = false;`   (root timeline is left where it is; `outro` label f22 is never played by this script - UNKNOWN who plays it, likely hudbase)

### ContextTrickDone() (CONFIRMED) - the "big trick" context list (bigTrick_mc0..6)
```
d = _global.Tricks.TrickDisplay_GetAllTrickData();      // Array, flat
S.mMaxNumContextTricks = d[0];
for (i = 0; i < S.mMaxNumContextTricks; i++) {
  on = d[i*2 + 1];            // truthy => entry is active
  if (on) {
     if (!S.mContextStatusArray[i]) root['bigTrick_mc'+i].gotoAndPlay('intro');   // f14 -> idle f29 -> stop f42
     root['bigTrick_mc'+i].dmo1_mc.title.text = d[i*2 + 2];                       // label string (e.g. "Gap: ..." text provided by host)
  } else if (S.mContextStatusArray[i] == true) {
     root['bigTrick_mc'+i].gotoAndPlay('outro');                                   // f43..f71, stop f72
  }
  S.mContextStatusArray[i] = on;
}
```
Max 7 entries (instances bigTrick_mc0..6 at x=122, y=404-32*i). `moveup` (f73..f81) is never triggered by script. `kBIGTRICK_*` constants (0..3) are defined but unused here (UNKNOWN: possibly host-side indices).

### Destroy(), RegisterScreen() (CONFIRMED)
Destroy nulls the `_global.TrickDisplay*` hooks and deletes statics. RegisterScreen = `_global.ScreenManager.OnLoaded(S.mScreen, this)`.
ResetLastClean: `this.mLastClean=false`; ResetLastSketchy: `this.mLastSketchy=false`.

## 4. Bridge API the host must provide

| call (namespace) | args | returns | used by |
|---|---|---|---|
| `Tricks.GetLineTimerMaxPoints()` | - | number (stored, unused) | ctor |
| `Tricks.GetGeneralInfo()` | - | Array of 7 (below) | UpdateTrickScoring |
| `Tricks.GetLineTimeRemaining()` | - | float seconds (<=0 = no line timer) | UpdateLineDisplay |
| `Tricks.GetLineScore()` | - | number (result unused) | UpdateLineDisplay |
| `Tricks.GetCurrentTrickStance()` | - | Array: [0]=bool A, [1]=bool B, [3]=bool C | UpdateStance |
| `Tricks.GetCurrentTrickName()` | - | string | CurrentTrickModified |
| `Tricks.GetCurrentTrickMetrics()` | - | Array: [0]=trick-name string, [3]=bool suppress | RefreshTrickName |
| `Tricks.TrickDisplay_GetAllTrickData()` | - | Array `[count, on0, text0, on1, text1, ...]` | ContextTrickDone |
| `HUDComponents.TrickDisplay_GetSequenceMultiplier()` | - | number 1 / 1.5 / 2 / 3 (exact compare) | UpdateMultiplier |
| `FELanguage.GetLanguage()` | - | string ('french' sets unused flag) | ctor |
| `Screen_EdgeOffset` (global number) | - | x offset added to root._x | ctor |

`GetGeneralInfo()` array (CONFIRMED indices; semantic labels INFERRED):
- `[0]` number: "sequence active" gate (>0 shows score, switch icon and opens multiplier; <=0 runs the end-of-sequence branch). Probably trick count or sequence score.
- `[1]` string: formatted sequence score for the big text ("1,234" thousands-separated, formatted by host: translator has GetFormattedCurrentSequenceScore). Assigned verbatim.
- `[2]` bool: sketchy landing flag.  `[3]` bool: clean landing flag.  (sketchy takes priority.)
- `[4]` number: momentum/multiplier timer seconds remaining (<=0 => timer exhausted).
- `[5]` number: line active gate (>0 shows the "Line:" counter).  `[6]` string: formatted line score (assigned verbatim next to the "Line:" title).
`Tricks.GetFormatLineScore`, `GetFormattedCurrentSequenceScore` exist in the TU3 TrickDisplayCmdTranslator (see SCORING_RETAIL_DATA_S3.md 6.1) and are the likely sources of `[1]`/`[6]` - UNKNOWN whether GetGeneralInfo calls them (INFERRED yes).

Host-to-movie calls (what the native HUD must invoke): `RefreshTrickName()` (new trick landed/queued), `RefreshTrickNameOnly()` (name changed), `CloseTrickDisplay()`, `ContextTrickDone()` (big-trick list changed),
`SetState(7|8|9|10|11|18|19|20|21|24|25|1)`, `ScreenShow(bool)`. Host change detection (Skate 2 `trick_display_hud.rs`, INFERRED same in S3): 10 when multiplier changes, 11 when line score changes (or line timer passed max the previous frame), 7 when score/trick count/stance flags change, 18/19 for show/hide.

## 5. Native-port recipe (using AptInstance::goto_label / set_text)

Instances by path from the root: `mcScoreModes/mcScore/{mScoreText,mScoreGlow}/labelText`, `mcScoreModes/mcScore/{mCleanColor,mCleanPale,mCleanText}/labelText`, `mcScoreModes/mcScore/mSketchy`,
`mcLinescoreHolder/mcLinescore/{labelText,labelGlow,mcLineTitle,mcLineGlow}`, `mcSwitch/mcTextSwitch`, `multiplier_mc/{multiBG_mc,multiTimer_mc/{mFill,mFillTop},mGlow}`,
`mcTrickAnim0..2/mcTrickName/mcText/labelText`, `bigTrick_mc0..6/dmo1_mc/title`.
Timeline hooks that must be honoured by the player or emulated: root f21 stop, f35 stop+hide; slot f101 callback -> TrickNameOutroDone (reset mNumTricksDisplayed=0), slot f174/f259 hide; multiTimer f498 callback -> LineTimerOutroDone; other frame actions are plain `stop()`; mcScoreModes f0/f125 and slot f0 set `_visible=false`; mcScoreModes f1/f9 set `_visible=true`.
Text field `autoSize='left'` on score/line fields means `_width` after `set_text` is the measured text width (needed for mSketchy/mClean* x offsets and labelText x next to the "Line:" title).

## 6. Differences vs Skate 2 / open items
- Skate 2 state enum {7,10,11,18,19} matches; S3 adds 1 (Clear), 8 (UpdateStance), 9 (hide switch), 20/21 (multiplier visibility), 24/25 (score visibility).
- No scripted use of `outro` (root f22) / `moveup` / `hold` / `cleared` labels: UNKNOWN (host or hudbase).
- Meaning of stance flags A/B/C, exact `GetGeneralInfo[0]` and `[5]` source quantities: UNKNOWN (need the PPC translators at 0x825C2700..0x825C2BA0 to confirm). `GetAllTrickData`: section 8.
- Unused/dead in this movie: `kBIGTRICK_*`, `mLineTimerMaxPoints` read, `IsFrench`, `mScoreModeAnimState`, `mLastSwitchState`, `mLastFakieState`, `mcLine.*` writes, `GetLineScore` result, `mcTrickAnim3`.

## 7. Landing-grade colours (CLEAN / SKETCHY) and the APT colour bias (2026-11-08, branch trick-cleans)
- Timeline tints (RECOVERED from trickdisplay2.apt placements): mcScore (char 17) `mCleanColor` scale 00000000 bias 00009FC7
  (cyan), `mCleanPale` scale 007F7F7F bias 00009FC7, `mCleanText` scale 00FFFFFF; mSketchy (char 16) d1/d3/d5 bias 00C71313
  (red) with scale FF000000 / FF535353 / FFA8A8A8 from its `sketchy` frame f10; mcScore `sketchy` f50..f79 tweens mScoreText
  from scale FF000000 bias 00FEC7B3 (pale salmon) to scale FFFFFFFF bias 0 (white).
- RECOVERED: TU3 decodes the bias bytes UNSIGNED. sub_825D4138 (the APT render-info hook that writes
  Sk8::FE::AptRenderingIntegration::ColourScale 830B8610 and ColourTranslate 830B8630) reads the scale word (+4) and the
  translate word (+0xC) with srwi 24 / lbz / lbz / clrlwi 24 (all zero-extending, no extsb), converts each with fcfid and
  multiplies by flt_82140F5C = 0.0039215689 (1/255); both words map ARGB -> RGBA the same way. AptDisplayList::placeObjectNCXForm
  82E7AE98 wraps both words in the same AptColorHelper class, and AptColorHelperTemplate<255>::SetValuef 82E874D0 clamps writes
  to 0..255, so a negative bias cannot exist.
- The port decoded the bias as int8 (apt_renderer.cpp signed_channel), so every byte >= 0x80 became negative: CLEAN cyan and
  SKETCHY red rendered black / dark teal and the sketchy score flash went black then dark blue (user clip "broken text.mp4",
  6.6-6.7 s: "170 SKETCHY" black, then blue). Fixed in AptColourTransform::from_words. Other movies with bias bytes >= 0x80
  (same fix applies): hudcentral (143 placements), hudobjective2 (40, FEFEFE white flash), centralhud (29), unlock (10, 8A8A8A),
  leaderboardhud (5), homscoring (4), manualmeter (3, 4193BF), controls/panel (1, BFB59D); every one is a plausible colour only
  when read unsigned.

## 8. Big-trick popups and the live manual distance (2026-11-09, branch manual-distance)
User playtest 2026-11-08: "manual distance should count up not after landing". RECOVERED from TU3 (IDA copy
`research/private/tu3/symbols/sk83_tu3-manualdist.i64`, script `manualdist_dump.py`, dumps in `manualdist/`):
- Per-tick producer. `GroundCollector::FillPhysOut` 82DAB5E8 (every tick the ground collector is current) writes Scoring2
  +0x3C = the manual arc distance (collector +0x3F0 TimedArcLengthScorable, distance +0x404), +0x40 its time, +0x44 / +0x48
  the powerslide arc, then calls `GroundCollector::UpdateScoreThresholds` 82DAB588: type 0 (manual) = fsel(+0x3C - +0x4C),
  type 2 (powerslide) = fsel(+0x44 - +0x50). +0x4C / +0x50 are written only by `EndCurrentManual` 82DAA868 /
  `EndCurrentPowerslide` (the finished length, on the tick the trick ends); `UpdateManual` then zeroes the arc (82DAABD4).
  `GroundCollector::Exit` 82DAA2D8 ends the manual and calls UpdateScoreThresholds too (82DAA434).
- `Nursary::UpdateScoreThreshold` 82DAC710: Scoring2 +0x3808 + 8 * type = {f32 value = fsel(value - v, value, v), u8 v > big,
  u8 v > huge}; big / huge from the scoring2_general ScoreThresholdDataSet record at index `type` (+4 / +8).
- Every tick starts at zero: sub_82DE53F0, called by `PhysicalPlayerHiLOD::Update5_ProcessOutput` (and TeleportPlayerNow),
  memcpys the default PhysOut (static at 830CE238, built by sub_82F92980) over the live one; Scoring2 (PhysOut +0x3C) is
  0x3950 bytes. `PhysOut_Scoring2::SetResetValues` 82DE43C0 is the only code that clears +0x3808 (loop of 15). So the
  thresholds are per tick, not a running maximum.
- `Sk8::Physics::BigTrickUpdate` 82773418 (from `PhysOutModule_Hud::Update` 82775328, every tick): for each of the 15 types
  the highest reached level (huge 1, big 0) calls `TricksBackEnd::AddBigTrick(type, level, value)` 82501A70, if the
  "trickdisplay" HUD instance's +140 byte is set.
- `AddBigTrick`: nothing while 3 big tricks are up (+0x100). An entry of the same type gets timer 2000 and takes a larger
  level / measurement (dirty +0x21C); otherwise the first free of the 7 slots gets {type 0, index, level, measurement, 2000}.
  Slot layout (40 bytes from +0x104): +0 list type (0 big, 1 context), +4 entity type, +8 isEntity, +0xC count, +0x10 context
  type, +0x14 index, +0x18 achievement, +0x1C measurement, +0x20 slotFull, +0x24 timer ms. Context entities:
  `UpdateContextTrickLanded` 82501B90 (at most 3, +0xFC; the same entity group restarts its 2000 ms).
- Ageing: `sub_82500EB0` (TricksBackEnd vtable +0x14) from `FrontEndManager::Update` 825D8B50, which `GameModule::Update`
  calls with 0x682 -> 1666 / 100 = 16 ms per game tick. Each full slot loses 16 ms and is freed at <= 0 (125 ticks).
  While the list is dirty, `dword_830CEBD0` counts updates; on the 16th it calls eASCall 4 = `_global.TrickDisplay.ContextTrickDone`
  (table 8302C608) and resets. So a growing manual refreshes the movie text every 16 ticks (256 ms).
- Text: `sMethod_TrickDisplay_GetAllTrickData` 825C2B80 builds [7, slotFull, text ...]; big tricks call sub_82501FD0 =
  LocalizerManager::FormatString(ID_SCORETHRESHOLDTYPE_<type>, measurement) (types 4 / 5 ID_COMMON_METRIC_TIME_FLOAT, type 10
  (int) measurement). "{0:distance.1}" goes to `FEBackEnd::ProcessDistance` 824FE848: ProfileBackEnd +0xA8 (units) != 0 ->
  metres x 3.0 and ID_COMMON_METRIC_NEW_FEET, else metres and ID_COMMON_METRIC_DISTANCE, "%s %s", 1 decimal.
- Result: a manual shows "Manual <distance>" once it passes the big threshold, the number climbs while it is held (every
  16 ticks), the entry keeps its largest value and stays 125 ticks (2 s) after the manual ends, then plays its outro.
- Port (tools/deck_viewer/score_feed.hpp): the list, AddBigTrick, UpdateContextTrickLanded, the 16 ms ageing, the 16-update
  ContextTrickDone cadence and ProcessDistance; ScoreState::ground_manual_distance / ground_powerslide_distance carry +0x3C /
  +0x44. NOT ported: the air thresholds every airborne tick (AirCollector::UpdateScoreThresholds 82DA9920 from FillPhysOut,
  gated by +0x95E) and the sequence size every tick (ScoreModule::FillPhysOut 82DA4428, count + 0.1): those are still fed on
  the tick the metric finishes. GrabTime / AirTime (4 / 5) are never fed. INFERRED: the HUD +140 gate is always set, English
  number grouping ',' every 3 digits, printf rounding, BigTrickUpdate before the back-end update within a tick.
