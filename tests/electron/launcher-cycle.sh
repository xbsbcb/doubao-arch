# Called inside the private Electron session after the editor has focus.
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
xdotool key --delay 52 n i h a o space
sleep .2
for span in .09 .24;do
    xdotool keydown Alt_L key space
    sleep "$span"
    xdotool keyup Alt_L
    sleep .35
    niri msg -j layers |jq -e 'any(.[]; .namespace=="noctalia-panel" and .keyboard_interactivity=="Exclusive")' >/dev/null
    xdotool key --delay 60 Shift_L a b c BackSpace d
    sleep .16
    xdotool key --delay 55 Shift_L Escape
    sleep .36
    niri msg -j focused-window |jq -e '.app_id=="chatgpt"' >/dev/null
done
python3 -I - <<'PY'
import os,re
from pathlib import Path
d=Path(os.environ['DBA_CHECK_DIR'])
events=(d/'noctalia.log').read_text()
values=re.findall(r'\.set_surrounding_text\("([a-z]*)",',events)
assert '|'.join(values).count('a|ab|abc|ab|abd')>=2,values
log=(d/'direct.log').read_text()
assert log.count('launcher backward edit')>=2
assert log.count('launcher text edit')>=8
assert log.count('keymap ready')==1 and log.count('keymap reused')>=2
print('PASS two Alt+Space transitions, abc → ab → abd, keyboard map retained')
PY
