# Skate 3 Rust Engine / Skate 2 Rust Port: attribution

Parts of this C++ port are translations of, or were checked bit for bit against, the Skate 3 Rust Engine
(https://github.com/SK8-ENGINE/skate-3-rust-engine, "dumbad and the Skate 3 Rust Engine contributors"), read locally as
`..\skate 3 recomp` (revision 2e16697), and the Skate 3 physics fixes of the Skate 2 Rust Port 0.3.0 (Copyright (C) 2026
skate6743 and contributors), read locally as `..\skate 2 rust rewrite` (commit 54a89fa). Both are licensed GPL-3.0-only.

The branch `skate3-phys` (research/SKATE3_PHYS_REPORT.md) ported these items from the Skate 2 port's Skate 3 code, each checked
against the TU3 code where an address was available: the riding listener's NoInput / ExitGrind / AutoPump intents, the
PlayerInputData pad round trip, the foot-IK toe-normal support test, the one-tick trajectory predictor latency, the shove channel
attributes and the off-board marker-return standing start.

This repository carries no license file of its own; choosing one that is compatible with these sources is the owner's decision.
No game code, data or assets from either project are included.

## Audio core (branch `sounds`, 2026-11-13)

`viewer/src/rwac/` is a line-by-line C++ translation of the Skate 2 Rust Port's audio crates (0.3.4, commit 60c9142):
`crates/skate2-audio` (RenderWare Audio Core, plug-ins, Splicer, GrainPlayer, AEMS / Csis, Nicotine, GlobalEffects;
GPL-3.0-only, text in `skate-audio-reference-GPL-3.0.txt`) and `crates/skate2-xma` (the XMA decoder, derived from FFmpeg;
LGPL-2.1-or-later, text in `skate2-xma-LGPL-2.1.txt`; its files keep FFmpeg's copyright lines). Each translated file names
its source. research/AUDIO_CORE_PORT.md records how each part was checked against the Rust.
