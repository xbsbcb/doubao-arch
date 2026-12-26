#!/usr/bin/env bash
set -euo pipefail
out="$DBA_CHECK_DIR"
runtime="${DBA_RUNTIME:-$PWD/build/runtime}"
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
trap 'kill ${field:-} ${im:-} ${compat:-} 2>/dev/null||true; wait 2>/dev/null||true' EXIT
mkdir -p "$HOME/.config/doubao-arch"
printf '%s\n' '{"keys":{"toggle":"F8"},"predict":false,"vocabulary":15,"context":true,"phrases":[["gd","编辑器"]],"voice":"local"}' > "$HOME/.config/doubao-arch/settings.json"
source tests/start-field.sh
sleep .24
xdotool key --delay 42 j i n t i a n space
sleep .68
if [[ ${DBA_PATH:-native} == xim ]] && xdotool search --onlyvisible --name 'Doubao Arch Input Panel' >/dev/null;then
 echo 'FAIL panel still visible after committing 今天'; exit 2
fi
xdotool key --delay 42 1 2 period 5 space g o d o t space g d s c r i p t space g d space
sleep .28
python3 -I - "$out" <<'PY'
from pathlib import Path
import json,sys
d=Path(sys.argv[1])
s=(d/'xim.value').read_text() if (d/'xim.value').exists() else json.loads((d/'values').read_text())[0]
print('typed',s)
assert s=='今天12.5 GodotGDScript编辑器',s
print('PASS normal typing, no follow-up digit interception, new vocabulary and personal priority')
PY
