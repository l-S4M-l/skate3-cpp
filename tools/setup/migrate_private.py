#!/usr/bin/env python3
"""Copy your own files from an older checkout's private/ folder into local/ (research/DEV_SETUP.md).

  python -B tools/setup/migrate_private.py [--repo DIR] [--dry-run]

private/ used to hold everything nobody committed: game files, files made from them, and your own machine's files.
Game files now come from "skate 3 files" (SETUP.cmd) and what is made from them is built by the game or the build.
Only your own files are left, and they belong in local/:

  private/profile/                -> local/profile/                (your save profile, SKATER.P)
  private/career-progress.s3host  -> local/career-progress.s3host
  private/audio-test-save/        -> local/audio-test-save/
  private/fps-test/               -> local/fps-test/
  private/branding/               -> local/branding/               (the exe icon; your art)
  private/online/                 -> local/online/                 (the online release key: secret, never commit)

This only COPIES. It never deletes or overwrites: an existing file in local/ is kept. Afterwards it lists what else is
in private/ so you can decide what to delete yourself (everything the build still reads from there is listed in
research/DEV_SETUP.md, Tier 3).
"""
from __future__ import annotations

import argparse
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PERSONAL = ["profile", "career-progress.s3host", "audio-test-save", "fps-test", "branding", "online"]


def copy_tree(src: Path, dest: Path, dry: bool) -> tuple[int, int]:
    copied = kept = 0
    files = [src] if src.is_file() else [p for p in src.rglob("*") if p.is_file()]
    for f in files:
        target = dest if src.is_file() else dest / f.relative_to(src)
        if target.exists():
            kept += 1
            continue
        if not dry:
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(f, target)
        copied += 1
    return copied, kept


def size_of(p: Path) -> int:
    return p.stat().st_size if p.is_file() else sum(f.stat().st_size for f in p.rglob("*") if f.is_file())


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", type=Path, default=ROOT)
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()
    private, local = a.repo / "private", a.repo / "local"
    if not private.is_dir():
        print(f"No {private}: nothing to migrate.")
        return 0
    for name in PERSONAL:
        src = private / name
        if not src.exists():
            continue
        copied, kept = copy_tree(src, local / name, a.dry_run)
        print(f"{'would copy' if a.dry_run else 'copied'} {name}: {copied} file(s)" + (f", {kept} already in local/ (kept)" if kept else ""))
    rest = sorted(p for p in private.iterdir() if p.name not in PERSONAL)
    if rest:
        print("\nStill in private/ (not copied; see research/DEV_SETUP.md for what, if anything, still reads it):")
        for p in rest:
            print(f"  {p.name}{'/' if p.is_dir() else ''}  {size_of(p) / 1e6:.1f} MB")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
