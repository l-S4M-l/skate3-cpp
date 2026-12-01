#!/usr/bin/env python3
"""Prepare every audio input the C++ runtime decodes from the retail game files.

Usage: python -B tools/prepare_audio.py GAME [--vgmstream EXE] [--private DIR] [--only STEP ...]
  GAME         default.xex, the extracted Skate 3 game folder, or its data/ folder
  --vgmstream  vgmstream-cli (default: private/tools/vgmstream/vgmstream-cli.exe)
  --private    output root, must be a private/ folder (default: <repo>/private)
  --only       run just these steps (names below); default runs all

The runtime reads data/audio/audiofiles.big, data/audio/MixMapSK8.mxb and
data/big/db.big straight from the game folder. What it cannot read directly are
the decoded sample folders below; each step extracts its retail bank and decodes
it without normalising. Steps that find their output already present skip it
(their scripts decide). At the end every folder the runtime loads is checked and
<private>/game-audio/prepare-audio.json records the inputs, tools and results.

Not covered: game-audio/regions (needs the living-world region extraction, not a
retail audio archive). It is reported as missing if absent.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS))
from retail_paths import big_extract, game_data_dir  # noqa: E402

# (step, script, output relative to <private>, extra args, runtime folders it fills)
TRICK_BANKS = (
    ("flip-tricks", "Sk8_Air_Flip_Tricks.abk"), ("cloth-tricks", "Foley_Cloth.abk"),
    ("grinds", "GRINDS.abk"), ("foot-drag", "FOOT_DRAG.abk"), ("squeaks", "Brd_Squeaks.abk"),
    ("wheel-skid", "WHEEL_SKID_BANK.abk"), ("footsteps", "fstep_skateshoe1_sm.abk"),
    ("board-scrapes", "board_scrapes.abk"), ("sense-of-speed", "sense_of_speed.abk"), ("seams", "Seams_Bank.abk"),
    ("rolling-rattles", "Rolling_Rattles.abk"), ("body-slide", "Bodyslide.abk"), ("clothes-flap", "clothes_flap.abk"),
    ("treatments", "Treatments.abk"),
)
STEPS = [
    ("grains", "prepare_game_audio.py", "game-audio", [], ["game-audio/grains"]),
    ("collision", "prepare_collision_audio.py", "game-audio/collision-banks", [],
     ["game-audio/collision-banks/Skate_Collisions", "game-audio/collision-banks/Skate_Metal",
      "game-audio/collision-banks/HOM_Set_1"]),
    ("foley", "prepare_player_foley_audio.py", "game-audio", [], ["game-audio/sk8_foley"]),
    *[(name, "prepare_player_trick_audio.py", "game-audio", [bank], ["game-audio/" + name])
      for name, bank in TRICK_BANKS],
    ("board-rolling", "prepare_board_rolling_aems.py", "game-audio/board-rolling", [],
     ["game-audio/board-rolling"]),
    ("ambience", "prepare_ambience_audio.py", "game-audio/ambience", [], ["game-audio/ambience"]),
    ("startup", "prepare_startup_audio.py", "startup-audio", [], ["startup-audio/sk8_menu"]),
    ("wheels", "prepare_wheels_audio.py", "game-audio/wheels", [], ["game-audio/wheels"]),
    ("emitters", "prepare_emitter_audio.py", "game-audio/emitters", [], ["game-audio/emitters"]),
    ("music", "prepare_music_audio.py", "game-audio/music", [],
     ["game-audio/music/ipod", "game-audio/music/game", "game-audio/music/world", "game-audio/music/overlays"]),
]
EXTERNAL = {"game-audio/regions": "living-world region extraction (not a retail audio archive)"}
ARCHIVES = ("audio/audiofiles.big", "audio/grains.big", "audio/ambience.big",
            "audio/ambienceresident.big", "audio/MixMapSK8.mxb", "big/db.big",
            "audio/music/ipod.mpf", "audio/music/game.mpf", "audio/music/world.mpf", "audio/music/overlays.big")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game", type=Path)
    parser.add_argument("--vgmstream", type=Path, default=ROOT / "private/tools/vgmstream/vgmstream-cli.exe")
    parser.add_argument("--private", type=Path, default=ROOT / "private")
    parser.add_argument("--only", nargs="+", choices=[s[0] for s in STEPS])
    args = parser.parse_args()

    data = game_data_dir(args.game)
    private = args.private.resolve()
    if "private" not in {p.lower() for p in private.parts}:
        raise SystemExit("Decoded game audio must stay under a private/ folder")
    vgmstream = args.vgmstream.resolve()
    extractor = big_extract()
    for tool, label in ((vgmstream, "vgmstream-cli"), (extractor, "skate3_big_extract")):
        if not tool.is_file():
            raise SystemExit(f"Missing {label}: {tool}")

    results = []
    for name, script, out, extra, folders in STEPS:
        if args.only and name not in args.only:
            continue
        target = private / out
        target.mkdir(parents=True, exist_ok=True)
        started = time.time()
        print(f"PREPARE_AUDIO {name}: {script} -> {target}", flush=True)
        proc = subprocess.run([sys.executable, "-B", str(TOOLS / script), str(data), str(vgmstream), str(target), *extra],
                              capture_output=True, text=True)
        tail = (proc.stdout + proc.stderr).strip().splitlines()[-3:]
        results.append({"step": name, "script": script, "exit": proc.returncode,
                        "seconds": round(time.time() - started, 1), "tail": tail})
        if proc.returncode != 0:
            print(f"PREPARE_AUDIO {name} FAILED (exit {proc.returncode}):", *tail, sep="\n  ", flush=True)

    folders = {}
    for _, _, _, _, needed in STEPS:
        for rel in needed:
            path = private / rel
            files = [p for p in path.rglob("*") if p.is_file()] if path.is_dir() else []
            folders[rel] = {"files": len(files), "ok": bool(files)}
    for rel, why in EXTERNAL.items():
        path = private / rel
        folders[rel] = {"files": sum(1 for p in path.rglob("*") if p.is_file()) if path.is_dir() else 0,
                        "ok": path.is_dir() and any(path.iterdir()), "external": why}

    manifest = {
        "game_data": str(data),
        "archives": {a: sha256(data / a) for a in ARCHIVES if (data / a).is_file()},
        "default_xex_sha256": sha256(data.parent / "default.xex") if (data.parent / "default.xex").is_file() else None,
        "tools": {"vgmstream": str(vgmstream), "vgmstream_sha256": sha256(vgmstream),
                  "big_extract": str(extractor)},
        "steps": results, "folders": folders,
    }
    (private / "game-audio").mkdir(parents=True, exist_ok=True)
    (private / "game-audio" / "prepare-audio.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    missing = [rel for rel, f in folders.items() if not f["ok"]]
    failed = [r["step"] for r in results if r["exit"] != 0]
    print(f"PREPARE_AUDIO done: {len(results)} steps, failed={failed or 'none'}, missing={missing or 'none'}")
    return 1 if failed or [m for m in missing if m not in EXTERNAL] else 0


if __name__ == "__main__":
    raise SystemExit(main())
