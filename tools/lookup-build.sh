#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
g++ -std=c++20 -O2 -Idesktop tools/lookup.cpp desktop/{client,vocabulary,settings}.cpp \
    $(pkg-config --cflags --libs json-c glib-2.0 xkbcommon) -o build/bin/lookup
