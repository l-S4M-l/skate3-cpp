#!/bin/bash
# One hidden muted run per case of a sweep folder (cases.tsv from sweep.py make), then the analysis.
#   OUT=<log dir> PROFILE=<scratch profile copy> run_sweep.sh EXE PREFIX CASEDIR [extra viewer args]
exe="$1"; prefix="$2"; dir="$(cd "$3" && pwd)"; shift 3
here="$(cd "$(dirname "$0")" && pwd)"
while IFS=$'\t' read -r name owner variant spawn yaw dirs n slope; do
  bash "$here/run_case.sh" "$exe" "$prefix$name" "$dir/$name.txt" --advance-ticks 0 --spawn "$spawn" --spawn-yaw "$yaw" \
    --pos-trace 1 --grind-friction-trace "$@"
done < "$dir/cases.tsv"
python -B "$here/sweep.py" analyse "$dir" "$OUT" "$prefix"
