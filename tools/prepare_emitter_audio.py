#!/usr/bin/env python3
"""Decode the retail world sound-emitter banks for the native C++ emitter host.
Usage: python -B tools/prepare_emitter_audio.py GAME_DATA VGMSTREAM_CLI OUTPUT_ROOT
GAME_DATA contains audio/audiofiles.big. OUTPUT_ROOT (private/game-audio/emitters) must stay under private/.

Every AEMS bank in audiofiles.big whose Csis interface exports the class `c_emitter` (the map's .ems sound emitters
and the region random sets post it; TU3 CSTATEMGR_Emitter) is decoded slot by slot, exactly like
prepare_player_trick_audio.py: OUTPUT_ROOT/<bank stem>/<slot>.wav, slot indices preserved, no normalising. The banks
themselves stay in the archive at run time.
"""
from __future__ import annotations

import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import prepare_player_trick_audio as trick  # noqa: E402  (s10a_slots / snr_at)


def big_entries(path: Path) -> list[str]:
    """audiofiles.big is an EA "EB" archive: list it with skate3_big_extract --list."""
    proc = subprocess.run([str(trick.EXTRACT), str(path), "--list"], check=True, capture_output=True, text=True)
    return [line.strip() for line in proc.stdout.splitlines() if line.strip()]


def read_entry(path: Path, entry: str, scratch: Path) -> bytes:
    out = scratch / "entry.bin"
    subprocess.run([str(trick.EXTRACT), str(path), entry, str(out)], check=True, stdout=subprocess.DEVNULL)
    return out.read_bytes()


def classes(bank: bytes) -> list[str]:
    """The Csis interface's class names (kind 1)."""
    u32 = lambda o: struct.unpack_from(">I", bank, o)[0]
    at = u32(0x38)
    out = []
    for i in range(u32(at)):
        e = at + 4 + 12 * i
        name_at, kind = u32(e + 4), u32(e + 8)
        if kind >> 24 != 1 or name_at + 4 >= len(bank):
            continue
        end = bank.index(b"\0", name_at + 4)
        out.append(bank[name_at + 4:end].decode("latin1"))
    return out


def main() -> None:
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    game, vgmstream, out = (Path(v).resolve() for v in sys.argv[1:4])
    if "private" not in {part.lower() for part in out.parts}:
        raise SystemExit("Decoded game audio must stay under private/")
    archive = game / "audio" / "audiofiles.big"
    if not archive.is_file() or not vgmstream.is_file():
        raise SystemExit(f"missing input: archive={archive.is_file()} vgmstream={vgmstream.is_file()}")
    out.mkdir(parents=True, exist_ok=True)
    decoded_banks = skipped = 0
    with tempfile.TemporaryDirectory(prefix="skate3-emitter-banks-") as read_scratch:
        for name in big_entries(archive):
            if not name.lower().endswith(".abk"):
                continue
            bank = read_entry(archive, name, Path(read_scratch))
            if bank[:4] != b"ABKC":
                continue
            try:
                names = classes(bank)
            except (struct.error, ValueError):
                continue
            if "c_emitter" not in names and "c_emitter_utility" not in names:
                continue
            stem = Path(name).stem
            target = out / stem
            digest = hashlib.sha256(bank).hexdigest()
            manifest_path = target / "manifest.json"
            if manifest_path.is_file():
                try:
                    if json.loads(manifest_path.read_text(encoding="utf-8")).get("bank_sha256") == digest:
                        skipped += 1
                        continue
                except ValueError:
                    pass
            trick.BANK = Path(name).name
            try:
                slots = trick.s10a_slots(bank)
            except ValueError as e:
                print(f"EMITTER_AUDIO skip {stem}: {e}", flush=True)
                continue
            target.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(prefix="skate3-emitters-") as scratch_name:
                scratch = Path(scratch_name)
                files = []
                for slot, start, end, _c, _r, _f in slots:
                    (scratch / f"{slot:04d}.snr").write_bytes(bank[start:end])
                    files.append(f"{slot:04d}.snr")
                subprocess.run([str(vgmstream), "-i", "-o", "?f.wav", *files], cwd=scratch,
                               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                manifest = {"bank": f"data/audio/{Path(name).name}", "bank_sha256": digest, "decoder": "vgmstream-cli",
                            "classes": names, "samples": []}
                for slot, _start, _end, channels, rate, frames in slots:
                    source = scratch / f"{slot:04d}.snr.wav"
                    with wave.open(str(source), "rb") as wav:
                        actual = (wav.getnchannels(), wav.getframerate(), wav.getsampwidth(), wav.getnframes())
                    if actual != (channels, rate, 2, frames):
                        raise SystemExit(f"{stem} slot {slot}: decoded {actual}, expected {(channels, rate, 2, frames)}")
                    (target / f"{slot}.wav").write_bytes(source.read_bytes())
                    manifest["samples"].append({"slot": slot, "channels": channels, "rate": rate, "frames": frames})
                manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
            decoded_banks += 1
            print(f"EMITTER_AUDIO {stem}: {len(slots)} slots", flush=True)
    print(f"EMITTER_AUDIO decoded={decoded_banks} unchanged={skipped} banks to {out}")


if __name__ == "__main__":
    main()
