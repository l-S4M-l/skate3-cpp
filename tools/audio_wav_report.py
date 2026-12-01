#!/usr/bin/env python3
"""Level report for a PCM16 WAV written by the viewer's --audio-out wav:<path> (or any PCM16 WAV).

Usage: python -B tools/audio_wav_report.py FILE.wav [--window SECONDS] [--json OUT.json]

Prints the length, per-channel peak / RMS (dBFS) and a timeline of windowed RMS so a test can tell
which stretches of a run made sound without listening to it. Channel names follow the 5.1 order the
viewer writes (FL FR FC LFE BL BR); other layouts are numbered.
"""
from __future__ import annotations

import argparse
import array
import json
import math
import sys
import wave

NAMES_51 = ("FL", "FR", "FC", "LFE", "BL", "BR")


def db(v: float) -> float:
    return 20.0 * math.log10(v) if v > 0 else float("-inf")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("wav")
    ap.add_argument("--window", type=float, default=1.0)
    ap.add_argument("--json")
    args = ap.parse_args()

    with wave.open(args.wav, "rb") as w:
        ch, rate, width, frames = w.getnchannels(), w.getframerate(), w.getsampwidth(), w.getnframes()
        if width != 2:
            raise SystemExit(f"{args.wav}: only PCM16 is supported (sample width {width})")
        data = array.array("h")
        data.frombytes(w.readframes(frames))
    if sys.byteorder != "little":
        data.byteswap()
    frames = len(data) // ch
    names = NAMES_51 if ch == 6 else tuple(f"ch{i}" for i in range(ch))
    peak = [0] * ch
    sq = [0.0] * ch
    win = max(1, int(args.window * rate))
    timeline = []
    nonzero_frames = 0
    for start in range(0, frames, win):
        end = min(frames, start + win)
        wsq = 0.0
        wpeak = 0
        for i in range(start, end):
            base = i * ch
            any_nz = False
            for c in range(ch):
                s = data[base + c]
                a = -s if s < 0 else s
                if a:
                    any_nz = True
                if a > peak[c]:
                    peak[c] = a
                if a > wpeak:
                    wpeak = a
                f = s * s
                sq[c] += f
                wsq += f
            nonzero_frames += any_nz
        n = (end - start) * ch
        timeline.append({"t": round(start / rate, 3), "rms_db": round(db(math.sqrt(wsq / n) / 32768.0), 1) if n else None,
                         "peak_db": round(db(wpeak / 32768.0), 1)})
    report = {
        "file": args.wav, "channels": ch, "rate": rate, "frames": frames, "seconds": round(frames / rate, 3),
        "nonzero_frames": nonzero_frames,
        "channels_db": {names[c]: {"peak_db": round(db(peak[c] / 32768.0), 1),
                                   "rms_db": round(db(math.sqrt(sq[c] / frames) / 32768.0), 1) if frames else None}
                        for c in range(ch)},
        "timeline": timeline,
    }
    print(f"{args.wav}: {ch} ch {rate} Hz, {report['seconds']} s, nonzero frames {nonzero_frames}/{frames}")
    for name, v in report["channels_db"].items():
        print(f"  {name:>3}: peak {v['peak_db']:7.1f} dBFS  rms {v['rms_db']:7.1f} dBFS")
    print(f"  timeline ({args.window:g} s windows, RMS / peak dBFS):")
    for t in timeline:
        bar = "#" * max(0, int((t["rms_db"] + 90) / 3)) if t["rms_db"] not in (None, float("-inf")) else ""
        print(f"   {t['t']:8.2f}  {t['rms_db']:7}  {t['peak_db']:7}  {bar}")
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=1, default=str)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
