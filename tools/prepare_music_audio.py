#!/usr/bin/env python3
"""Decode the retail Skate 3 music into private/game-audio/music for the C++ music runtime.

Usage: python -B tools/prepare_music_audio.py DATA VGMSTREAM OUTPUT [--only SET ...]
  DATA       the game's data/ folder (or the extracted game folder / default.xex)
  VGMSTREAM  the pinned vgmstream-cli r2117 (private/tools/vgmstream/vgmstream-cli.exe)
  OUTPUT     a folder under private/ (tools/prepare_audio.py passes <private>/game-audio/music)

RECOVERED data layout (2026-11-10): audio/music/{game,world,ipod}.mpf are EA PathFinder 5.3 projects ("PFDx" 05 03)
over the streams {Game,World,Ipod}_Stream.mus: EA SNR/SNS, XMA2, 44.1 kHz stereo. vgmstream exposes each MPF's
stream segments as subsongs (ipod 1380 x ~9.5 s, game 1074, world 5725); a song is a run of consecutive segments.
Each set is decoded subsong by subsong, without looping (-i), to OUTPUT/<set>/NNNNN.wav (PCM16, native rate,
no normalisation). audio/music/overlays.big (BIG4) holds the stinger .snr files (challenge song endings,
Chase_Scratch, Cymbal_Overlay): extracted to OUTPUT/overlays/ and decoded beside them.
OUTPUT/manifest.json records the source hashes, decoder hash, and each WAV's subsong, frames, rate and hash.
Which segment belongs to which song and when it plays comes from the MPF itself (read at run time).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import subprocess
import sys
import wave
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from retail_paths import game_data_dir  # noqa: E402

SETS = {"ipod": ("ipod.mpf", "Ipod_Stream.mus"), "game": ("game.mpf", "Game_Stream.mus"),
        "world": ("world.mpf", "World_Stream.mus")}


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def stream_count(vgm: Path, mpf: Path) -> int:
    out = subprocess.run([str(vgm), "-m", str(mpf)], capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        if line.startswith("stream count:"):
            return int(line.split(":")[1])
    raise SystemExit(f"vgmstream reports no stream count for {mpf}")


def wav_info(path: Path) -> dict:
    with wave.open(str(path), "rb") as w:
        return {"channels": w.getnchannels(), "rate": w.getframerate(), "frames": w.getnframes(), "width": w.getsampwidth()}


def big4_entries(path: Path):
    data = path.read_bytes()
    if data[:4] not in (b"BIG4", b"BIGF"):
        raise SystemExit(f"{path}: not a BIG4 archive")
    count, header = struct.unpack(">II", data[8:16])
    p = 16
    for _ in range(count):
        off, size = struct.unpack(">II", data[p:p + 8]); p += 8
        end = data.index(b"\0", p); name = data[p:end].decode("latin1"); p = end + 1
        if off + size > len(data):
            raise SystemExit(f"{path}: entry {name} out of bounds")
        yield name, data[off:off + size]


def decode_set(vgm: Path, music: Path, out: Path, name: str) -> dict:
    mpf_name, mus_name = SETS[name]
    mpf, mus = music / mpf_name, music / mus_name
    count = stream_count(vgm, mpf)
    target = out / name
    target.mkdir(parents=True, exist_ok=True)
    have = sorted(target.glob("*.wav"))
    if len(have) != count:
        for f in have:
            f.unlink()
        subprocess.run([str(vgm), "-i", "-s", "1", "-S", "0", "-o", str(target / "?05s.wav"), str(mpf)],
                       check=True, capture_output=True)
    files = []
    for i in range(1, count + 1):
        wav = target / f"{i:05d}.wav"
        if not wav.is_file():
            raise SystemExit(f"{name}: subsong {i} was not decoded")
        info = wav_info(wav)
        if info["width"] != 2 or info["frames"] == 0:
            raise SystemExit(f"{wav}: not PCM16 audio")
        files.append({"subsong": i, "file": f"{name}/{wav.name}", **info, "sha256": sha256(wav)})
    print(f"MUSIC {name}: {count} segments, {sum(f['frames'] for f in files) / 44100 / 60:.1f} min", flush=True)
    return {"mpf": mpf_name, "mpf_sha256": sha256(mpf), "mus": mus_name, "mus_sha256": sha256(mus),
            "segments": count, "files": files}


def decode_overlays(vgm: Path, music: Path, out: Path) -> dict:
    big = music / "overlays.big"
    target = out / "overlays"
    target.mkdir(parents=True, exist_ok=True)
    items = []
    for name, payload in big4_entries(big):
        snr = target / name
        snr.write_bytes(payload)
        wav = snr.with_suffix(".wav")
        proc = subprocess.run([str(vgm), "-i", "-o", str(wav), str(snr)], capture_output=True, text=True)
        entry = {"name": name, "bytes": len(payload), "sha256": hashlib.sha256(payload).hexdigest()}
        if proc.returncode == 0 and wav.is_file():
            entry.update(wav_info(wav)); entry["wav_sha256"] = sha256(wav)
        else:
            entry["decode_error"] = (proc.stdout + proc.stderr).strip().splitlines()[-1:] or ["failed"]
        items.append(entry)
    ok = sum(1 for i in items if "frames" in i)
    print(f"MUSIC overlays: {ok}/{len(items)} decoded", flush=True)
    return {"archive": "overlays.big", "sha256": sha256(big), "entries": items}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("data", type=Path)
    ap.add_argument("vgmstream", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--only", nargs="+", choices=[*SETS, "overlays"])
    args = ap.parse_args()
    data = game_data_dir(args.data)
    out = args.output.resolve()
    if "private" not in {p.lower() for p in out.parts}:
        raise SystemExit("Decoded music must stay under a private/ folder")
    music = data / "audio" / "music"
    vgm = args.vgmstream.resolve()
    manifest_path = out / "manifest.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8")) if manifest_path.is_file() else {}
    manifest.update({"decoder": "vgmstream-cli r2117", "decoder_sha256": sha256(vgm)})
    sets = manifest.setdefault("sets", {})
    for name in SETS:
        if not args.only or name in args.only:
            sets[name] = decode_set(vgm, music, out, name)
    if not args.only or "overlays" in args.only:
        manifest["overlays"] = decode_overlays(vgm, music, out)
    out.mkdir(parents=True, exist_ok=True)
    manifest_path.write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
