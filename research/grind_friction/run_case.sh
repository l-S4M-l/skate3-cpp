#!/bin/bash
# Hidden, muted, Easy viewer run of one grind script (research/GRIND_FRICTION.md). Run from anywhere.
#   OUT=<log dir> PROFILE=<scratch copy of private/profile> run_case.sh EXE NAME SCRIPT [extra viewer args...]
# Writes $OUT/NAME.log. Never point PROFILE at private/profile itself: the run may save into it.
exe="$1"; name="$2"; script="$3"; shift 3
repo="$(cd "$(dirname "$0")/../.." && pwd)"
: "${OUT:?set OUT to a log folder}"; : "${PROFILE:?set PROFILE to a scratch copy of private/profile}"
mkdir -p "$OUT"
cd "$repo" || exit 1
map="../recomp build/data/installations/eca3010fa39e4723a617c970ef0e0190/maps/University.skate"
"$exe" private/board-v4.s3deck "$map" --physical-skater --no-vsync --no-menu --no-controller --hidden --mute-audio --physics-mode easy \
  --script-input "$script" --frames 3 --profile-dir "$PROFILE" --career-progress-save "$OUT/career.s3host" "$@" > "$OUT/$name.log" 2>&1
echo "$name exit $? $(grep -m1 'SCRIPT_DONE' "$OUT/$name.log" | cut -c1-160)"
