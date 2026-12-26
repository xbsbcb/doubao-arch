#!/usr/bin/bash
set -eu
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
export DBA_RUNTIME="${DBA_RUNTIME:-/usr/lib/doubao-arch}"
if [[ -n ${DBA_TEST_SOURCES:-} ]]; then
    install -dm700 "$XDG_DATA_HOME/doubao-arch/assets"
    cp -R "$DBA_TEST_SOURCES" "$XDG_DATA_HOME/doubao-arch/assets/sources"
fi
"$DBA_RUNTIME/bin/check-wayland"
GTK_IM_MODULE=wayland /usr/bin/python3 -I tests/resource-ui.py
