#!/usr/bin/env python3
"""ctest no_new_private_reads: no NEW path into an ignored or machine-specific folder in the game's code (research/DEV_SETUP.md).

A fresh clone plus your own "skate 3 files" must be enough to build and run the game. Every string literal in the shipped
code that names private/, work/retail-ui, a folder beside the repository (skate 3 data, recomp build, skate 3 recomp,
xbox modding) or a user folder (Documents/Codex) is listed in tools/setup/private_reads_allowlist.txt: the inputs that still
come from converted files (DEV_SETUP.md Tier 3) or are your own files. A literal that is not in the list fails this test.
When you remove a read, run with --write to drop it from the list; never add one: read the retail files instead
(AGENTS.md "Never convert game files").

  python -B tools/setup/check_private_reads.py [--write]
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ALLOWLIST = Path(__file__).resolve().parent / "private_reads_allowlist.txt"
SCOPE = ["src", "include", "platform", "assets/src", "assets/include", "viewer/src", "viewer/include", "viewer/examples",
         "renderer/src", "renderer/include", "missions/src", "missions/include", "tools/deck_viewer", "online/src"]
SCOPE += [f"animation/{m}/{d}" for m in ("common", "data", "graph", "playback", "input", "host") for d in ("src", "include")]
SKIP = re.compile(r"(test|smoke|_vs_rust|_lab\b|probe|bench|replay_tool|clip_bank_list|listing)", re.I)
PATTERN = re.compile(r'(?:private[/\\]|"private"|work/retail-ui|skate 3 data|recomp build|skate 3 recomp|xbox modding|Documents[/\\]+Codex)', re.I)
LITERAL = re.compile(r'"(?:[^"\\\n]|\\.)*"')


def scan() -> set[str]:
    found = set()
    for top in SCOPE:
        base = ROOT / top
        if not base.is_dir():
            continue
        for f in sorted(base.rglob("*")):
            if f.suffix.lower() not in (".cpp", ".hpp", ".h", ".inl") or SKIP.search(f.name) or "tests" in f.parts:
                continue
            text = f.read_text(encoding="utf-8", errors="replace")
            for line in text.splitlines():
                stripped = line.lstrip()
                if stripped.startswith("//"):
                    continue
                for lit in LITERAL.findall(line):
                    if PATTERN.search(lit):
                        found.add(f"{f.relative_to(ROOT).as_posix()}|{lit}")
    return found


def main() -> int:
    found = scan()
    if "--write" in sys.argv:
        header = ("# tools/setup/check_private_reads.py: paths into ignored / machine-specific folders the game's code still names.\n"
                  "# Each line: file|\"literal\". These are the inputs still made by converters or kept on one PC (research/DEV_SETUP.md\n"
                  "# Tier 3) and your own files. Remove lines as reads go away (--write); never add one.\n")
        ALLOWLIST.write_text(header + "".join(sorted(f + "\n" for f in found)), encoding="utf-8", newline="\n")
        print(f"wrote {len(found)} entries to {ALLOWLIST.name}")
        return 0
    allowed = {l for l in ALLOWLIST.read_text(encoding="utf-8").splitlines() if l and not l.startswith("#")}
    new = sorted(found - allowed)
    gone = sorted(allowed - found)
    for n in new:
        print("NEW private read (read the retail files instead, research/DEV_SETUP.md): " + n)
    if gone:
        print(f"{len(gone)} allowlist entr{'y is' if len(gone) == 1 else 'ies are'} no longer in the code: run with --write to drop them")
    print(f"no_new_private_reads: {len(found)} known, {len(new)} new")
    return 1 if new else 0


if __name__ == "__main__":
    raise SystemExit(main())
