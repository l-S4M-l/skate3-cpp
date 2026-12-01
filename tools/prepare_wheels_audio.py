#!/usr/bin/env python3
"""Decode the retail wheel-spin samples (data/audio/wheels.big) for the C++ SFXObj_Wheels port.

Usage: python -B tools/prepare_wheels_audio.py DATA VGMSTREAM OUTPUT
  DATA      the game's data/ folder (or the extracted game folder / default.xex)
  VGMSTREAM the pinned vgmstream-cli r2117
  OUTPUT    a folder under private/ (tools/prepare_audio.py passes <private>/game-audio/wheels)

RECOVERED: wheels.big (EB archive, read with skate3_big_extract) holds Whls_spins_Jump_1.snr / .sek and Whls_spins_Man_1.snr / .sek, named by the
db.big aud_general `wheels` collection; TU3 plays the .snr from an offset found through the .sek seek table.
Each .snr is decoded without looping to OUTPUT/<name>.wav (PCM16, native rate); a manifest records the hashes.
"""
from __future__ import annotations

import hashlib
import json
import subprocess
import sys
import wave
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from retail_paths import game_data_dir  # noqa: E402
from retail_paths import big_extract  # noqa: E402

NAMES = ("Whls_spins_Jump_1.snr", "Whls_spins_Jump_1.sek", "Whls_spins_Man_1.snr", "Whls_spins_Man_1.sek")


def main() -> int:
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    data = game_data_dir(Path(sys.argv[1]))
    vgm = Path(sys.argv[2]).resolve()
    out = Path(sys.argv[3]).resolve()
    if "private" not in {p.lower() for p in out.parts}:
        raise SystemExit("Decoded wheel audio must stay under a private/ folder")
    out.mkdir(parents=True, exist_ok=True)
    archive = data / "audio" / "wheels.big"
    items = []
    extract = big_extract()
    for name in NAMES:
        target = out / name
        subprocess.run([str(extract), str(archive), name, str(target)], check=True, stdout=subprocess.DEVNULL)
        payload = target.read_bytes()
        entry = {"name": name, "bytes": len(payload), "sha256": hashlib.sha256(payload).hexdigest()}
        if name.lower().endswith(".snr"):
            wav = target.with_suffix(".wav")
            subprocess.run([str(vgm), "-i", "-o", str(wav), str(target)], check=True, capture_output=True)
            with wave.open(str(wav), "rb") as w:
                entry.update({"channels": w.getnchannels(), "rate": w.getframerate(), "frames": w.getnframes()})
            print(f"WHEELS {name}: {entry['frames'] / entry['rate']:.2f} s, {entry['channels']} ch", flush=True)
        items.append(entry)
    (out / "manifest.json").write_text(json.dumps({"archive": "audio/wheels.big", "entries": items}, indent=1), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
