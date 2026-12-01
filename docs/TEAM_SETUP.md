# Teammate setup

Since 2026-11-17 a fresh clone plus your own Skate 3 files is everything a developer needs: nobody passes files around
outside GitHub. The steps are in the [README](../README.md#developer-setup-from-a-fresh-clone); the design, the inventory
of what used to be private and what is still to do is [research/DEV_SETUP.md](../research/DEV_SETUP.md).

In short:

1. Install Visual Studio 2022 (C++), the Vulkan SDK 1.3+ and Python 3.10+.
2. Put your Skate 3 ISO (or extracted disc folder), the TU3 title update and any DLC packages in `skate 3 files\`.
3. Run `SETUP.cmd`: it checks the files by hash, takes them out of their containers unchanged, fetches the pinned
   ReXGlue SDK and disassembler source, then builds and tests the `game` preset.
4. Play with `VIEW_SKATER.cmd`.

What changed for people who used the old private build-input bundle (`MAKE_PACK.cmd`, `tools/private_build_bundle.py`):

- The retail `.big` files come from your own ISO and DLC packages (`skate 3 files\prepared`), not from a shared zip.
- `src/generated` (the TU3 physics transcriptions, the native world / shadow shaders) is made by the build in
  `build\<preset>\generated` from your `default.xex` + TU3 and `shaders_final.big`; `SETUP_NATIVE_SHADERS.cmd` is only
  needed for the character shader (Tier 3 in DEV_SETUP.md).
- The stock animation tree, `board-v4.s3deck`, `skater-drives.s3skel`, the rig / parents and `camera.s3cam` are built
  by the game at startup from your `db.big` / `miscload.big` (`local\cache\retail`). The deck viewer's first argument
  `retail` uses that board profile.
- Lua 5.1.5 is in git (`third_party/lua-5.1.5`).
- Your own files (saves, profile, career progress, the exe icon, the online release key) go in `local\`:
  `python -B tools/setup/migrate_private.py` copies them over from an old `private\`.
- `MAKE_PACK.cmd` is gone. `tools/private_build_bundle.py` stays only for old checkouts.

Still converted and so not yet in a clean clone (the features run without them, each a follow-up to port): the visible
default skater, board and character shading, missions and career data, the living world, menu lists, the HUD trick names,
music and ambience. `tools/setup/private_reads_allowlist.txt` lists every remaining read; the ctest
`no_new_private_reads` fails on a new one.
