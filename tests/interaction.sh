#!/usr/bin/env bash
set -euo pipefail
out="$DBA_CHECK_DIR"
runtime="${DBA_RUNTIME:-$PWD/build/runtime}"
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
trap 'kill ${field:-} ${im:-} ${compat:-} 2>/dev/null||true; wait 2>/dev/null||true' EXIT
mkdir -p "$HOME/.config/doubao-arch"
printf '%s\n' '{"keys":{"language":"F8","previous":"comma","next":"period"},"predict":true,"phrases":[["ceshi","本机短语"]]}' > "$HOME/.config/doubao-arch/settings.json"
source tests/start-field.sh
sleep .25
xdotool key --delay 65 j i n t i a n space
sleep .60
if [[ ${DBA_PATH:-native} == xim ]];then
  xdotool search --onlyvisible --name 'Doubao Arch Input Panel' getwindowgeometry
fi
xdotool key --delay 75 1 Escape
sleep .15
xdotool key --delay 65 c e s h i space Escape
sleep .15
xdotool key --delay 70 F8 a b c F8 n i h a o period 1 Escape
sleep .25
python3 -I - "$out" <<'PY'
from pathlib import Path
import json,sys
d=Path(sys.argv[1])
s=(d/'xim.value').read_text() if (d/'xim.value').exists() else json.loads((d/'values').read_text())[0]
print('typed',s)
assert s=='今天下午本机短语abc泥嚎',s
print('PASS native association, phrase and changed keys')
PY
