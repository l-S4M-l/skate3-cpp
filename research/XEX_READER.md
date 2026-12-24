# The in-repo XEX2 reader (default.xex + TU3 default.xexp)

Status: **IMPLEMENTED on branch `xex-reader`** (2026-11-18, worktree `..\skate3-xex-reader`). Replaces the ReXGlue SDK
(`rexruntime.dll`, 9.9 MB, plus the 44 MB SDK download) at run time and in setup, and the converted 18 MB
`private/menu/tu3-mapped.bin` the playtest shipped. The user asked why the build had `rexruntime.dll` (2026-11-17); it was
only ever used as a loader: decrypt, decompress and patch the player's own executable so the game can read the tables that
live only in it.

## What it is

`xex/` (library `skate3_xex`, header `skate3/xex/xex_image.hpp`), written for this project from the format, no third-party
code linked or copied:

- `map_xex(xex, patch)`: the XEX2 header and optional headers, the session key (AES-128 decrypt of the security info's key
  with the retail key, the devkit key as the console's fallback), the body (AES-128-CBC with a zero IV; compression none,
  basic or normal = SHA-1-chained blocks of LZX chunks), then the delta patch: the header delta, the new wrapped keys
  (the patched base key unwraps the update's key and must unwrap `image_key_source` to the original session key), and the
  SHA-1-chained blocks of delta records (zero fill / copy / LZX against the old bytes as the window reference).
- `lzx_decompress`: Microsoft LZX as the 360 uses it (32 KiB frames, no reset interval, no E8 translation), verbatim /
  aligned / uncompressed blocks, the pretree length deltas carried across blocks, the 16-bit frame re-alignment, a
  reference window for the delta records.
- `sha1`, `Aes128Decrypt`: FIPS 180-4 / FIPS 197 (the S-box is generated, not typed).

Layouts and the order of the patch steps follow the ReXGlue loader (`skate 3 recomp\.local\reference-rexglue\src\system\
xex_module.cpp`, Xenia-derived, BSD), read as a reference only; the LZX decoder follows the format (libmspack, which
ReXGlue links, is LGPL and was not used). The loader's quirks are kept so the output is byte-identical: the digest of the
base's RSA signature is only a warning (other disc editions carry other signatures over the same code), the image key check
is what ties the update to the executable, two zero bytes may be read past the end of an LZX stream, a match may not cross
a block or frame end.

## Proof (RECOVERED, 2026-11-18)

Your own files (`skate 3 files\prepared\game\default.xex` c4872d72..., `prepared\tu3\default.xexp`):

| | |
|---|---|
| base address / size | 0x82000000 / 0x11B0000 (base image without the update 0x1130000) |
| patch versions | source 0x00000003 -> target 0x00000303 |
| image SHA-256 | `f4aa113eb541bfba03dbc108cf5ab43f58c965b20fa3b82f9c40938a0ad841c4` |
| body (from 0x82001000) | `2a7153ddae54d06b9b79fca45364c2607e48a1a6b240562fdbdbeec6d544eb84` |
| time | about 230 ms (Release) |

Byte-identical to the image ReXGlue 0.10.0 maps (`build\game\generated\tu3\tu3-mapped.bin` made by the SDK dumper on
2026-11-17), which the research notes have quoted as the "candidate mapped image" since October. The second disc edition
(`skate 2 pc\Skate_3\Skate_3.iso`, media ID 5C087C2C, default.xex `1db39496...`) maps with the same TU3 to the **same** image,
full hash included.

**The `740f1780...` hash** that `tools/setup/known_files.json` recorded before is the old `private/menu/tu3-mapped.bin`
from an older ReXGlue. It differs from the raw image in 34 bytes of the first page (0x5E0-0x7EF): the kernel variable-import
slots, where that loader wrote its own guest addresses (`FFCAB000`...) and `0xD0xxBEEF` markers for unimplemented
variables. They are loader state, not game data; ReXGlue 0.10.0 in tool mode leaves them raw. `known_files.json` now
records the raw image (`sha256` f4aa113e, `body_sha256` unchanged); `generate_tu3_code.py` checks both.

Checks: `ctest -R xex_reader` (`skate3_xex_tests`: SHA-1 / SHA-256 / AES vectors, hand-made LZX streams, your files against
`known_files.json`), `ctest -R retail_stats_tu3` (`skate3_retail_stats_tests BIG XEX XEXP`: the game's own path, stats
definitions, crossbar and frontend files from the mapped image).

## What uses it

- The game (`tools/deck_viewer/retail_tu3.cpp` `load_tu3_image`, main.cpp "TU3 original executable mapped"): stats
  definitions, crossbar tables (pause_menu_host), ScoreModule scorable table, the living-world / mission-leader scorable names
  (`challenge_ai_lines.hpp load_scorables`), the iPod / DJ song tables (`music_system.hpp`), the water colours
  (`retail_cache::write_water`). It finds `default.xex` beside the game data (`<game>\default.xex` for `<game>\data\big`;
  in the ISO playtest `<iso>\default.xex` inside the mounted disc), then setup's prepared copy, and the update as a
  `default.xexp` beside it, `game_files::default_xexp()` (the playtest's title update, else setup's prepared copy), or the
  TU3 STFS package. `--exe-image` still
  takes an image file for research builds. Nothing reads `private/menu/tu3-mapped.bin` any more.
- The build's TU3 code generation (`skate3_xex_dump` -> `tools/setup/generate_tu3_code.py`): the image is a build-folder
  input for the listings only.
- Setup no longer downloads the SDK zip (`tools/setup/deps.json`); it still fetches ReXGlue's `thirdparty/disasm` source,
  which `skate3_ppc_listing` (the TU3 listings for the physics transcriptions) is built from.

## Playtest

The ISO playtest (research/ISO_PLAYTEST.md, merged into this branch from main 8ff56b3) reads `default.xex` straight from the
mounted ISO. The title update sits next to it: `gamedata\TU_12K2276_000000C000000.00000000000O3` (the package as it comes off
the console, 1.7 MB) or a bare `gamedata\default.xexp`; a title-update package in `gamedata\DLC\` is found too
(playtest_layout.hpp `title_update_xexp`, content type 0xB0000). `tools/make_playtest.py` links it from
`skate 3 files\Title Update` (`--title-update PATH` to pick another). `private/menu/tu3-mapped.bin` (18 MB) left
tools/playtest_files.txt. No title update = a message box at start. The playtest exe links skate3_retail_tu3 (the static C++
runtime is fine: no DLL).

## Only Title Update 3 (2026-12-08)

A tester's build 584196 stopped at start with "Stats: truncated TU3 image": the image mapped, but its stats tables pointed
outside it. Any Skate 3 title update passes the image key check (it is the disc executable's key), so another update maps
another executable whose tables are elsewhere. The title update's delta descriptor says which executable it makes
(`xex::patch_versions`, header only): TU3 is **0.0.0.3 -> 0.0.3.3** (`xex::kSkate3Tu3`, xex_reader checks it against your
TU3). Now:

- `playtest_layout.hpp title_update_xexp` skips a title update that does not make 0.0.3.3 (note "title update X skipped:
  it makes game version ..."), in gamedata and in DLC\; the game says why and asks for Title Update 3 again.
- `load_tu3_image` refuses it with the same reason (dev setups, `--title-update`).
- A failure in the first table read (`StatsDefinitions::from_tu3`, e.g. a modified default.xex) now names the files the
  executable was made from and asks for an unmodified disc image + TU3.

Not covered: the launcher's own Game Files check (`launcher/backend/game_files.py is_title_update`) still takes any Skate 3
title-update package; the game's prompt catches it at start.

## Not done here

- `private/menu/freeplay-roster.txt` (`tools/cas/export_freeplay_roster.py`, the native new-profile seed flags) is still a
  converted file made from the image; the same reader could feed it at run time.
- Research tools that read an image file (`tools/menus/export_menu_data.py`, `tools/livingworld/aipath_data.py`,
  `tools/listing_interpreter`, `physics_debug_demo --exe-image`) are unchanged.
- `tools/recomp_trace_mod` hooks the recomp's own `rexruntime.dll`; that is the recomp, not this build.
