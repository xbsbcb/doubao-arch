#!/usr/bin/bash
# Check the existing controller without asking Wayland for a second seat.
set -eu
if /usr/bin/fcitx5-remote --check -q 2>/dev/null | /usr/bin/grep -q .; then
    echo "An input method is still running. Use doubao-arch doubao for a coordinated switch." >&2
    exit 1
fi
