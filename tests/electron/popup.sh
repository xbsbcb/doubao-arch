# Only under tests/nested.sh. Measure popup geometry by Wayland pointer events.
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
niri msg -j outputs >"$out/outputs.json"
nwin=$(xdotool search --name niri |head -1)
xdotool getwindowgeometry --shell "$nwin" >"$out/niri.geometry"
if [[ ${DBA_EDITOR_CASE:-} == popup-repeat || ${DBA_EDITOR_CASE:-} == popup-fixed ]];then
    python3 -I tests/electron/popup-repeat.py "$nwin"
    return 0
fi
if [[ "${DBA_WAIT_IDLE:-0}" == 1 ]];then
    sleep 34
    test -z "$(cat "/proc/$im/task/$im/children")" || { echo 'Keyboard still active';exit 1; }
fi
if [[ "${DBA_EDITOR_CASE:-}" == popup-reflow ]];then
    xdotool key --delay 48 b e i j i n g space
    for i in {1..35};do
        rg -q '"type":"relayout"' "$out/editor-events.jsonl" && break
        sleep .02
    done
    rg -q '"type":"relayout"' "$out/editor-events.jsonl"
fi
if [[ ${DBA_EDITOR_CASE:-} == popup-launcher ]];then
    source tests/electron/launcher-cycle.sh
    xdotool key --delay 58 c e s
else
    xdotool key --delay 65 n i h a o
fi
sleep .22
python3 -I tests/electron/popup-position.py "$nwin"
