#!/usr/bin/bash
set -euo pipefail
out="$DBA_CHECK_DIR"
runtime="${DBA_RUNTIME:-$PWD/build/runtime}"
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
trap 'kill ${field:-} ${im:-} ${pw:-} ${pulse:-} ${wp:-} ${play:-} 2>/dev/null||true; wait 2>/dev/null||true' EXIT
case "${DBA_EDITOR_CASE:-typing}" in
 typing|motion|chord|switch|popup-*) ;;
 *) source tests/virtual-mic.sh;;
esac
mkdir -p "$HOME/.config/doubao-arch"
printf '%s\n' '{"keys":{"hold":"Alt_R","toggle":"F8","language":"Control+space"},"hold_ms":230,"shift":"both","voice":"local","voice_display":"inline","context_entities":false,"voice_context":false,"predict":false,"offline_model":"lite","font_family":"思源黑体 CN","font_size":15,"vocabulary":15}' >"$HOME/.config/doubao-arch/settings.json"
if [[ ${DBA_EDITOR_CASE:-} == popup-fixed ]];then
    sed -i 's/^{/{"fixed_chat_panel":true,/' "$HOME/.config/doubao-arch/settings.json"
fi
xdotool search --name niri windowfocus
trace=()
if [[ ${DBA_TIMING:-} == 1 && ${DBA_EDITOR_CASE:-typing} == typing ]] ||
   [[ ${DBA_EDITOR_CASE:-} == popup-repeat || ${DBA_EDITOR_CASE:-} == popup-fixed ]];then
    trace=(WAYLAND_DEBUG=client)
fi
env "${trace[@]}" DOUBAO_ARCH_TEST_EVENTS=1 "$runtime/bin/doubao-wayland" "$runtime" >"$out/direct.log" 2>&1 &
im=$!
for n in {1..80};do grep -q 'Arch ready' "$out/direct.log" &&break; sleep .05;done
grep -q 'Arch ready' "$out/direct.log" || { tail -5 "$out/direct.log";exit 1; }
unset ELECTRON_RUN_AS_NODE ELECTRON_NO_ASAR ELECTRON_OZONE_PLATFORM_HINT
export XMODIFIERS=@im=fcitx GTK_IM_MODULE='' QT_IM_MODULE=''
"${DBA_ELECTRON:-/usr/lib/electron43/electron}" --disable-gpu --disable-dev-shm-usage --ozone-platform=wayland --enable-wayland-ime --wayland-text-input-version=3 --class=chatgpt --user-data-dir="$HOME/qa-profile" "$PWD/tests/electron/editor.js" >"$out/editor.log" 2>&1 &
field=$!
for n in {1..135};do [[ -e "$out/editor.ready" ]]&&break;kill -0 "$field" 2>/dev/null ||break;sleep .06;done
[[ -e "$out/editor.ready" ]] || { tail -8 "$out/editor.log"; tail -5 "$out/direct.log";exit 1; }
for n in {1..48};do
  niri msg -j windows >"$out/qa-windows.json"
  if grep -q '"is_focused":true' "$out/qa-windows.json" && grep -q 'focus active=1' "$out/direct.log";then break;fi
  sleep .08
done
grep -q 'focus active=1' "$out/direct.log" || { cat "$out/direct.log";exit 2; }
python3 -I - <<'QAPY'
import socket,json,os
from pathlib import Path
s=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
s.connect(os.environ['NIRI_SOCKET']);s.sendall(b'"FocusedWindow"\n');s.shutdown(socket.SHUT_WR)
data=json.loads(s.makefile('rb').readline())
win=data['Ok']['FocusedWindow']
print('niri app id',win.get('app_id'),flush=True)
QAPY
sleep .2
if [[ ${DBA_EDITOR_CASE:-typing} == popup-* ]];then
  source tests/electron/popup.sh
  exit 0
elif [[ ${DBA_EDITOR_CASE:-typing} == motion ]];then
  xdotool key --delay 59 n i h o Left a Right space
  sleep .35
  xdotool key --delay 47 b e i j i n g Left Right space
  sleep .3
  xdotool keydown Left
  sleep .7
  xdotool keyup Left
  sleep .18
  xdotool keydown Right
  sleep .7
  xdotool keyup Right
  sleep .4
elif [[ ${DBA_EDITOR_CASE:-typing} == chord ]];then
  python3 -I tests/electron/right-alt.py down
  xdotool key --delay 43 j
  python3 -I tests/electron/right-alt.py up
  sleep .2
  xdotool key --delay 52 n i h a o space
  sleep .3
elif [[ ${DBA_EDITOR_CASE:-typing} == switch ]];then
  xdotool key --delay 58 Shift_L a Shift_R n i h a o space
  sleep .25
  xdotool key --delay 56 Shift_R b c Shift_L z h o n g g u o space
  sleep .4
elif [[ ${DBA_EDITOR_CASE:-typing} == typing ]];then
  xdotool key --delay 58 n i h a o space b e i j i n g space
  sleep .35
  xdotool key --delay 62 Left Left Right Right
  sleep .2
  xdotool key --delay 65 Shift_L a b c Shift_L n i h a o space
  sleep .45
else
  [[ "$(pactl get-default-source)" == qa_input ]]
  if [[ $DBA_EDITOR_CASE == after* || $DBA_EDITOR_CASE == cancel ]];then
    xdotool key --delay 61 b e i j i n g space
    sleep .4
    xdotool key Left Right
    sleep .3
  fi
  if [[ $DBA_EDITOR_CASE == *hold ]];then python3 -I tests/electron/right-alt.py down;else xdotool key F8;fi
  sleep .7
  paplay --device=qa_speech --raw --format=s16le --rate=16000 --channels=1 "$runtime/dictation-test.pcm"
  sleep .24
  cp "$out/editor-text" "$out/during"
  if [[ $DBA_EDITOR_CASE == cancel ]];then
    xdotool key Escape
    sleep .5
  else
    if [[ $DBA_EDITOR_CASE == *hold ]];then python3 -I tests/electron/right-alt.py up;else xdotool key F8;fi
    for n in {1..65};do grep -q '今天天气很好' "$out/editor-text" && break;sleep .07;done
    sleep .12
  fi
fi
echo "result $(cat "$out/editor-text")"
python3 -I tests/electron/check.py
if (( ${#trace[@]} ));then python3 -I tests/electron/input-timing.py;fi
