#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/generated build/bin
for protocol in input-method-unstable-v2 virtual-keyboard-unstable-v1 wlr-layer-shell-unstable-v1 xdg-shell; do
    file="protocols/$protocol.xml"
    if [[ "$protocol" == xdg-shell ]];then file=/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml;fi
    dest="build/generated/$protocol"
    wayland-scanner client-header "$file" "$dest.h"
    wayland-scanner private-code "$file" "$dest.c"
    gcc -O2 -fPIC -c "$dest.c" -o "$dest.o"
done
flags=(wayland-client wayland-cursor xkbcommon pangocairo libsystemd json-c xcb-imdkit xkbcommon-x11 cairo-xcb xcb-randr)
g++ -std=c++20 -O2 -g -fno-omit-frame-pointer -Wall -Wextra -Wno-unused-parameter -Wformat=2 -Werror=return-type \
    -Ibuild/generated -Idesktop desktop/*.cpp build/generated/*.o $(pkg-config --cflags --libs "${flags[@]}") \
    -o build/bin/doubao-wayland
