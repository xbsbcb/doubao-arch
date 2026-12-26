#!/usr/bin/bash
# The service's children share its cgroup. Restart the user's normal input method
# only after the native daemon has released the Wayland seat and toolkit names.
set -eu
marker="$XDG_RUNTIME_DIR/doubao-arch.ready"
if [[ -e "$marker" ]]; then
    unlink "$marker"
    if /usr/bin/systemctl --user is-active --quiet graphical-session.target; then
        unit=app-org.fcitx.Fcitx5@autostart.service
        if [[ $(/usr/bin/systemctl --user show -p LoadState --value "$unit") != loaded ]]; then
            unit=doubao-arch-fcitx5.service
        fi
        /usr/bin/systemctl --user --no-block start "$unit"
    fi
fi
