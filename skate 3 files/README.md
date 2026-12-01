# skate 3 files

Your own Skate 3 game files go here. Git ignores everything in this folder except these READMEs:
nothing from the game is ever committed. Then run `SETUP.cmd` in the repository root.

| Folder | Put in it |
|---|---|
| `ISO\` | your Skate 3 Xbox 360 disc image (`.iso`), or an extracted disc folder (the one with `default.xex`) |
| `Title Update\` | the Title Update 3 package, `TU_12K2276_000000C000000.00000000000O3`, or a bare `default.xexp` |
| `DLC\` | the Xbox DLC packages as copied off the console or USB stick (the files named by a long hash), or folders of extracted DLC `.big` files, such as Xenia's `content\0000000000000000\454108E6\00000002` folder. Optional. |

`SETUP.cmd` checks every file against the retail hashes in `tools/setup/known_files.json`. It then takes
the game's files out of the ISO, title update and DLC packages unchanged into `prepared\`, and builds the
game. `prepared\` is made by setup: never edit it, and delete it to start again.

To share one copy between several checkouts or worktrees, set the environment variable `SKATE3_FILES` to
this folder's full path. Details: `research/DEV_SETUP.md`.
