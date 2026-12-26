# Shared setup for ordinary typing in the private compositor.
export XMODIFIERS=@im=fcitx
xdotool search --name niri windowfocus
"$runtime/bin/doubao-wayland" "$runtime" >"$out/direct.log" 2>&1 &
im=$!
for n in {1..45};do grep -q 'Arch ready' "$out/direct.log" && break;sleep .05;done
grep -q 'Arch ready' "$out/direct.log" || { cat "$out/direct.log";exit 1; }
sleep .2
if [[ ${DBA_PATH:-native} == xim ]];then
  GTK_A11Y=none GDK_BACKEND=x11 GTK_IM_MODULE=xim /usr/bin/python -I tests/xim-field.py > "$out/field.log" 2>&1 &
  field=$!
  for n in {1..75};do [ -e "$out/xim.ready" ]&&break;sleep .05;done
  xdotool search --name 'Doubao XIM QA' windowfocus
else
  export GTK_IM_MODULE=wayland
  if [[ ${DBA_PATH:-native} == dbus ]];then export GTK_IM_MODULE=fcitx;fi
  /usr/bin/python -I tests/gtk-field.py > "$out/field.log" 2>&1 &
  field=$!
  for n in {1..75};do [ -e "$out/field.ready" ]&&break;sleep .05;done
fi
