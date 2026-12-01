#!/usr/bin/env python3
"""Decode the retail AEMS flip-trick sample slots for the native C++ player.

Usage: python -B tools/prepare_player_trick_audio.py GAME_DATA VGMSTREAM_CLI OUTPUT_ROOT [BANK]
GAME_DATA contains audio/audiofiles.big. OUTPUT_ROOT must stay under private/.

The ABK and its S10A directory stay in the original archive at runtime. This
preparation extracts each used S10A slot as a standalone SNR, decodes it without
normalizing, and writes private/game-audio/<bank-family>/<slot>.wav. Slot indices
are preserved, including gaps, so the C++ AEMS Player can use the bank's actual
sample-group selections.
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

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from retail_paths import big_extract  # noqa: E402
EXTRACT = big_extract()
BANK = "Sk8_Air_Flip_Tricks.abk"


def u32(data: bytes, at: int) -> int:
    if at < 0 or at + 4 > len(data):
        raise ValueError("truncated ABK/S10A data")
    return struct.unpack_from(">I", data, at)[0]


def snr_at(data: bytes, offset: int) -> tuple[int, int, int, int] | None:
    """Return (end, channels, rate, frames) for a valid RAM SNR stream."""
    if offset < 0 or offset + 16 > len(data):
        return None
    header = u32(data, offset)
    version, codec = header >> 28, (header >> 24) & 0xF
    channels, rate = ((header >> 18) & 0x3F) + 1, header & 0x3FFFF
    if version > 1 or codec != 3 or not 8000 <= rate <= 48000 or channels > 8:
        return None
    flags = u32(data, offset + 4)
    kind, looped, frames = flags >> 30, (flags >> 29) & 1, flags & 0x1FFFFFFF
    if kind != 0 or frames == 0:
        return None
    cursor = offset + (12 if looped else 8)
    decoded = 0
    while decoded < frames:
        if cursor + 8 > len(data):
            return None
        block = u32(data, cursor)
        flag, size = block >> 24, block & 0xFFFFFF
        block_frames = u32(data, cursor + 4)
        if flag not in (0x00, 0x80) or size <= 8 or cursor + size > len(data) or block_frames == 0:
            return None
        decoded += block_frames
        cursor += size
        if flag == 0x80:
            break
    if decoded != frames:
        return None
    return cursor, channels, rate, frames


def s10a_slots(data: bytes) -> list[tuple[int, int, int, int, int, int]]:
    if len(data) < 0x24 or data[:4] != b"ABKC":
        raise ValueError(f"{BANK} is not an ABKC bank")
    base = u32(data, 0x20)
    if base + 12 > len(data) or data[base:base + 4] != b"S10A":
        raise ValueError(f"{BANK} has no S10A sample directory")
    capacity = u32(data, base + 8)
    if capacity > (len(data) - base - 12) // 4:
        raise ValueError(f"{BANK} has an invalid S10A capacity ({capacity})")
    result = []
    for slot in range(capacity):
        relative = u32(data, base + 12 + 4 * slot)
        if relative == 0xFFFFFFFF:
            break
        start = base + relative
        stream = snr_at(data, start)
        if stream is None:
            raise ValueError(f"{BANK} S10A slot {slot} has no valid SNR stream at {start:#x}")
        end, channels, rate, frames = stream
        result.append((slot, start, end, channels, rate, frames))
    if not result:
        raise ValueError(f"{BANK} S10A directory has no used sample slots")
    return result


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> None:
    global BANK
    if len(sys.argv) not in (4, 5):
        raise SystemExit(__doc__)
    game, vgmstream, out = (Path(value).resolve() for value in sys.argv[1:4])
    BANK = sys.argv[4] if len(sys.argv) == 5 else BANK
    if BANK not in ("Sk8_Air_Flip_Tricks.abk", "Foley_Cloth.abk", "GRINDS.abk", "FOOT_DRAG.abk", "Brd_Squeaks.abk", "WHEEL_SKID_BANK.abk", "fstep_skateshoe1_sm.abk", "board_scrapes.abk",
                    "sense_of_speed.abk", "Seams_Bank.abk", "Rolling_Rattles.abk", "Bodyslide.abk", "clothes_flap.abk",
                    "Treatments.abk"):
        raise SystemExit(f"unsupported player AEMS bank: {BANK}")
    if "private" not in {part.lower() for part in out.parts}:
        raise SystemExit("Decoded game audio must stay under private/")
    archive = game / "audio" / "audiofiles.big"
    if not archive.is_file() or not EXTRACT.is_file() or not vgmstream.is_file():
        raise SystemExit(f"missing input: archive={archive.is_file()} extractor={EXTRACT.is_file()} vgmstream={vgmstream.is_file()}")

    target_name = {"Sk8_Air_Flip_Tricks.abk": "flip-tricks", "Foley_Cloth.abk": "cloth-tricks",
                   "GRINDS.abk": "grinds", "FOOT_DRAG.abk": "foot-drag", "Brd_Squeaks.abk": "squeaks",
                   "WHEEL_SKID_BANK.abk": "wheel-skid", "fstep_skateshoe1_sm.abk": "footsteps",
                   "board_scrapes.abk": "board-scrapes",
                   "sense_of_speed.abk": "sense-of-speed", "Seams_Bank.abk": "seams", "Rolling_Rattles.abk": "rolling-rattles",
                   "Bodyslide.abk": "body-slide", "clothes_flap.abk": "clothes-flap",
                   "Treatments.abk": "treatments"}.get(BANK)
    if target_name is None:
        raise SystemExit(f"no output-directory mapping for {BANK}")
    target = out / target_name
    target.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="skate3-flip-tricks-") as scratch_name:
        scratch = Path(scratch_name)
        extracted = scratch / BANK
        subprocess.run([str(EXTRACT), str(archive), f"data/audio/{BANK}", str(extracted)],
                       check=True, stdout=subprocess.DEVNULL)
        bank = extracted.read_bytes()
        slots = s10a_slots(bank)
        names = []
        for slot, start, end, _channels, _rate, _frames in slots:
            name = f"{slot:04d}.snr"
            (scratch / name).write_bytes(bank[start:end])
            names.append(name)
        subprocess.run([str(vgmstream), "-i", "-o", "?f.wav", *names], cwd=scratch,
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        manifest = {"bank": f"data/audio/{BANK}", "bank_sha256": sha256(bank),
                    "decoder": "vgmstream-cli", "samples": []}
        for slot, _start, _end, channels, rate, frames in slots:
            source = scratch / f"{slot:04d}.snr.wav"
            with wave.open(str(source), "rb") as wav:
                actual = (wav.getnchannels(), wav.getframerate(), wav.getsampwidth(), wav.getnframes())
            expected = (channels, rate, 2, frames)
            if actual != expected:
                raise SystemExit(f"{BANK} slot {slot}: decoded {actual}, expected {expected}")
            destination = target / f"{slot}.wav"
            destination.write_bytes(source.read_bytes())
            manifest["samples"].append({"slot": slot, "channels": channels, "rate": rate,
                                        "frames": frames, "sha256": sha256(destination.read_bytes())})
            print(f"PLAYER_TRICK_AUDIO slot={slot} channels={channels} rate={rate} frames={frames}", flush=True)
        manifest_path = target / "manifest.json"
        manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"PLAYER_TRICK_AUDIO decoded={len(slots)} samples to {target}")


if __name__ == "__main__":
    main()
