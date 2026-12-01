#!/bin/bash
# A/B with ONE exe: the default (TU3's material mode replaces the released board's material) vs --host-caveman-materials (old).
# Compares the STATE / GRIND / POS / WIPEOUT lines up to SCRIPT_DONE for each case and prints IDENTICAL or the first difference.
#   OUT=<log dir> PROFILE=<scratch copy of private/profile> ab_caveman_materials.sh EXE
exe="$1"
here="$(cd "$(dirname "$0")" && pwd)"; repo="$(cd "$here/../.." && pwd)"
mk="--marker-preset 306.8,74.55,-435.662,23.92"
cases=(
 "caveman_planter|$here/caveman_planter.txt|--advance-ticks 60 --spawn 274.6,73.09,-451.3 --spawn-yaw 43"
 "offboard_air_mount|$repo/tools/deck_viewer/scripts/offboard_air_mount.txt|--advance-ticks 60"
 "offboard_drop_pickup|$repo/tools/deck_viewer/scripts/offboard_drop_pickup.txt|--advance-ticks 60"
 "offboard_gestures|$repo/tools/deck_viewer/scripts/offboard_gestures.txt|--advance-ticks 60"
 "offboard_gestures_roll|$repo/tools/deck_viewer/scripts/offboard_gestures_roll.txt|--advance-ticks 60"
 "offboard_grind_runout|$repo/tools/deck_viewer/scripts/offboard_grind_runout.txt|--advance-ticks 60"
 "offboard_jump|$repo/tools/deck_viewer/scripts/offboard_jump.txt|--advance-ticks 60"
 "offboard_throw_mount|$repo/tools/deck_viewer/scripts/offboard_throw_mount.txt|--advance-ticks 60"
 "offboard_walk_remount|$repo/tools/deck_viewer/scripts/offboard_walk_remount.txt|--advance-ticks 60"
 "runmount_8434|$repo/research/skate3_phys/runmount_182128_8434.txt|--spawn 331.040,70.842,-385.950 --spawn-yaw 142.00 $mk"
 "runmount_2300|$repo/research/skate3_phys/runmount_182128_2300.txt|--spawn 184.593,67.684,-380.492 --spawn-yaw -55.48 $mk"
 "ride_ollie_kickflip|$repo/tools/deck_viewer/scripts/ride_ollie_kickflip.txt|--advance-ticks 60"
 "grind_ledge|$repo/tools/deck_viewer/scripts/grind_ledge.txt|--advance-ticks 60"
 "wipeout_bad_landing|$repo/tools/deck_viewer/scripts/wipeout_bad_landing.txt|--advance-ticks 60"
 "boneless|$repo/tools/deck_viewer/scripts/boneless.txt|--advance-ticks 60"
 "manual_roll|$repo/tools/deck_viewer/scripts/manual_roll.txt|--advance-ticks 60"
 "rail1923|$repo/research/skate3_phys/rail1923_side178.txt|--advance-ticks 60 --spawn 331.2,70.0,-352 --spawn-yaw -3.7"
)
for c in "${cases[@]}"; do
  IFS='|' read -r name script args <<< "$c"
  for v in fix old; do
    x=""; [ $v = old ] && x="--host-caveman-materials"
    bash "$here/run_case.sh" "$exe" "ab-$name-$v" "$script" $args --pos-trace 1 --grind-friction-trace $x > /dev/null
    awk '/SCRIPT_DONE/{print; exit} /^(STATE tick|GRIND tick|POS tick|WIPEOUT tick)/{print}' "$OUT/ab-$name-$v.log" > "$OUT/ab-$name-$v.flt"
  done
  if cmp -s "$OUT/ab-$name-fix.flt" "$OUT/ab-$name-old.flt"; then echo "$name: IDENTICAL"
  else echo "$name: DIFFER from line $(cmp "$OUT/ab-$name-fix.flt" "$OUT/ab-$name-old.flt" | sed -E 's/.*line ([0-9]+).*/\1/')"; fi
done
