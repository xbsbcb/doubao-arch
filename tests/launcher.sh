#!/usr/bin/bash
# Run only on an isolated desktop created by tests/nested.sh. No user profile,
# clipboard, live launcher, or production text-input connection is accessed.
set -euo pipefail
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* && "$HOME" == "$XDG_RUNTIME_DIR/home" ]] || exit 2
out=$DBA_CHECK_DIR
trap 'kill ${noct:-} 2>/dev/null || true; wait 2>/dev/null || true' EXIT
echo 'binds { Alt+Space { spawn "noctalia" "msg" "panel-toggle" "launcher"; }; }' >> "$XDG_RUNTIME_DIR/test.kdl"
niri validate -c "$XDG_RUNTIME_DIR/test.kdl"
niri msg action load-config-file
mkdir -p "$HOME/.config/noctalia" "$HOME/.local/share/applications"
WAYLAND_DEBUG=client noctalia >"$out/noctalia.log" 2>&1 &
noct=$!
for n in {1..70};do
    if noctalia msg status >/dev/null 2>&1;then break;fi
    kill -0 "$noct" 2>/dev/null || exit 1
    sleep .1
done
noctalia msg bar-hide >/dev/null
sleep .45
export DBA_EDITOR_CASE=popup-launcher
bash tests/electron/session.sh
