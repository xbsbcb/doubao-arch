#!/usr/bin/bash
# Only the pinned fixture weights are shared with this temporary desktop.
set -eu
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
: "${DBA_TEST_ASSETS:?set to the directory with LiteASR and the streaming model}"
mkdir -p "$XDG_DATA_HOME/doubao-arch/assets/stream"
ln -s "$(realpath "$DBA_TEST_ASSETS/model.flute")" "$XDG_DATA_HOME/doubao-arch/assets/model.flute"
ln -s "$(realpath "$DBA_TEST_ASSETS/stream/zh")" "$XDG_DATA_HOME/doubao-arch/assets/stream/zh"
exec bash tests/electron/session.sh
