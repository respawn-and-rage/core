#!/bin/zsh
set -eu
project_dir="${0:A:h:h}"
engine_dir="${UE_ROOT:-/Users/Shared/Epic Games/UE_5.8}"
editor="$engine_dir/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
output_dir="$project_dir/Saved/Exports/Alleys"
alleys_flags=()
case "${1:-}" in
  1|2|3)
    output_dir="$output_dir/variant-$1"
    alleys_flags+=("-ERAlleyGraphVariant=$1")
    ;;
  "") ;;
  *) printf 'Usage: %s [1|2|3]\n' "$0" >&2; exit 2 ;;
esac
logfile="$output_dir/export.log"
mkdir -p "$output_dir"
"$editor" "$project_dir/RespawnAndRage.uproject" /Engine/Maps/Entry -nullrhi -nosound \
  -unattended -NoSplash -Multiprocess -stdout -FullStdOutLogOutput \
  '-ExecCmds=Automation RunTests EclipseRecoil.Maps.TacticalPlan.AlleyGraphLayout' \
  '-TestExit=Automation Test Queue Empty' "${alleys_flags[@]}" >"$logfile" 2>&1 || true
if ! grep -Fq 'Test Completed. Result={Success} Name={AlleyGraphLayout}' "$logfile" ||
   grep -Fq 'ER_ALLEY_GRAPH_OBJ_EXPORT_FAILED' "$logfile" ||
   [[ ! -s "$output_dir/alleys-blockout.obj" ]]; then
  tail -30 "$logfile" >&2
  exit 1
fi
printf '%s\n' "$output_dir/alleys-blockout.obj"
