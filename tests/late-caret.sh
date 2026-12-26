#!/usr/bin/bash
set -euo pipefail
out="$DBA_CHECK_DIR"
runtime="${DBA_RUNTIME:-$PWD/build/runtime}"
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
trap 'kill ${field:-} ${im:-} 2>/dev/null || true;wait 2>/dev/null || true' EXIT
proto=/usr/share/wayland-protocols
for name in xdg-shell text-input; do
    if [[ "$name" == xdg-shell ]];then
        source="$proto/stable/xdg-shell/xdg-shell.xml"
    else
        source="$proto/unstable/text-input/text-input-unstable-v3.xml"
    fi
    wayland-scanner client-header "$source" "$out/$name.h"
    wayland-scanner private-code "$source" "$out/$name.c"
    gcc -c "$out/$name.c" -o "$out/$name.o"
done
g++ -std=c++20 -O2 -I"$out" tests/late-caret.cpp "$out/xdg-shell.o" "$out/text-input.o" -lwayland-client -o "$out/test-field"
xdotool search --name niri windowfocus
DOUBAO_ARCH_TEST_EVENTS=1 "$runtime/bin/doubao-wayland" "$runtime" >"$out/direct.log" 2>&1 &
im=$!
for n in {1..70};do rg -q 'Arch ready' "$out/direct.log" && break; sleep .04;done
cd "$out"
./test-field >field.log 2>&1 &
field=$!
for n in {1..70};do rg -q '^ready' field.log && break; sleep .04;done
rg '^ready' field.log
sleep .2
xdotool key --delay 45 n i h a o
sleep .12
rg -q '^popup geometry .*rows=5 .*horizontal=0 fallback=1' direct.log
touch move-caret
for n in {1..70};do rg -q '^popup geometry .*rows=5 .*horizontal=0 fallback=0' direct.log &&break;sleep .02;done
rg '^moved' field.log
rg '^popup geometry .*rows=5 .*horizontal=0 fallback=0' direct.log |tail -1
xdotool key space
sleep .15
rg '^commit 你好$' field.log
echo 'PASS late cursor position, vertical fallback, normal full list and correct selection'
