#!/usr/bin/env bash
# Run an entirely private niri instance, nested in a private X virtual display.
set -euo pipefail
cd "$(dirname "$0")/.."
export DBA_PROJECT=$PWD
export DBA_RUNTIME="${DBA_RUNTIME:-/usr/lib/doubao-arch}"
umask 077
unset WAYLAND_DISPLAY DISPLAY NIRI_SOCKET SESSION_MANAGER XDG_SEAT XDG_SESSION_ID XDG_VTNR DESKTOP_STARTUP_ID DBUS_SESSION_BUS_ADDRESS       GTK_IM_MODULE QT_IM_MODULE XMODIFIERS GTK_PATH GTK_EXE_PREFIX GTK_DATA_PREFIX GDK_BACKEND WINIT_UNIX_BACKEND       LD_LIBRARY_PATH LD_PRELOAD PYTHONHOME PYTHONPATH GDK_PIXBUF_MODULE_FILE GSETTINGS_SCHEMA_DIR       __GLX_VENDOR_LIBRARY_NAME LIBVA_DRIVER_NAME GBM_BACKEND VK_ICD_FILENAMES __EGL_VENDOR_LIBRARY_FILENAMES       QT_PLUGIN_PATH QT_QPA_PLATFORM WAYLAND_SOCKET XDG_DATA_DIRS XDG_CONFIG_DIRS XKB_CONFIG_ROOT
unset GTK_IM_MODULE_FILE GI_TYPELIB_PATH GIO_EXTRA_MODULES GIO_MODULE_DIR GTK_MODULES GTK3_MODULES
export PATH=/usr/bin
export GTK_A11Y=none GIO_USE_VFS=local XDG_SESSION_TYPE=x11 XDG_CURRENT_DESKTOP=niri XDG_RUNTIME_DIR="$(mktemp -d /tmp/doubao-niri.XXXXXXXX)"
export HOME="$XDG_RUNTIME_DIR/home" XAUTHORITY="$XDG_RUNTIME_DIR/auth" LANG=C.UTF-8
export XDG_CONFIG_HOME="$HOME/.config" XDG_CACHE_HOME="$HOME/.cache" XDG_DATA_HOME="$HOME/.local/share" XDG_STATE_HOME="$HOME/.local/state"
mkdir -p "$HOME" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" "$XDG_STATE_HOME"
export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json __GLX_VENDOR_LIBRARY_NAME=mesa
ulimit -c 0
export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe GSK_RENDERER=cairo NIRI_DISABLE_SYSTEM_MANAGER_NOTIFY=1
export DISPLAY=":$((350+RANDOM%15000))"
touch "$XAUTHORITY"
xauth -f "$XAUTHORITY" add "$DISPLAY" . "$(mcookie)"
mkdir -p build/checks
run="$(mktemp -d "$PWD/build/checks/run-XXXXXXXX")"
export DBA_CHECK_DIR="$run"
echo "Checking private niri in $run"
cleanup_nested() {
    if [[ -n ${xpid:-} ]];then kill "$xpid" 2>/dev/null||:; wait "$xpid" 2>/dev/null||:; fi
    if [[ -n ${XDG_RUNTIME_DIR:-} && "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* ]]; then
        python3 -I -c 'import sys,shutil;shutil.rmtree(sys.argv[1],ignore_errors=True)' "$XDG_RUNTIME_DIR"
    fi
}
trap cleanup_nested EXIT
nested_geometry=1280x800
if [[ ${DBA_TEST_LAYOUT:-} == laptop ]];then nested_geometry=1920x1080; fi
"${DBA_XVFB:-/usr/bin/Xvfb}" "$DISPLAY" -nolisten tcp -noreset -auth "$XAUTHORITY" -screen 0 "${nested_geometry}x24" > "$run/xvfb.log" 2>&1 &
xpid=$!
for n in {1..40};do xdpyinfo > /dev/null 2>&1 && break; sleep 0.05;done
xdpyinfo > /dev/null || { cat "$run/xvfb.log";exit 1; }
export DBA_TEST_COMMAND="${1:-tests/interaction.sh}"
dbus-run-session -- bash -eu -c '
    echo "hotkey-overlay { skip-at-startup; }" > "$XDG_RUNTIME_DIR/test.kdl"
    echo "animations { off; }" >> "$XDG_RUNTIME_DIR/test.kdl"
    if [[ ${DBA_TEST_LAYOUT:-} == laptop ]];then
        echo "prefer-no-csd" >> "$XDG_RUNTIME_DIR/test.kdl"
        echo "layout { gaps 12; default-column-width { proportion 0.5; }; }" >> "$XDG_RUNTIME_DIR/test.kdl"
        echo "window-rule { geometry-corner-radius 12; clip-to-geometry true; }" >> "$XDG_RUNTIME_DIR/test.kdl"
    fi
    niri -c "$XDG_RUNTIME_DIR/test.kdl" > "$DBA_CHECK_DIR/niri.log" 2>&1 &
    npid=$!
    trap "kill $npid 2>/dev/null || :; wait $npid 2>/dev/null || :" EXIT
    for n in {1..120};do [ -S "$XDG_RUNTIME_DIR/wayland-1" ] && break; if ! kill -0 "$npid" 2>/dev/null;then break;fi; sleep 0.05;done
    if [ ! -S "$XDG_RUNTIME_DIR/wayland-1" ];then tail -22 "$DBA_CHECK_DIR/niri.log";exit 1;fi
    export WAYLAND_DISPLAY=wayland-1
    export NIRI_SOCKET=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -name "niri.*.sock" |head -1)
    export GDK_BACKEND=wayland XDG_SESSION_TYPE=wayland
    if [[ ${DBA_TEST_LAYOUT:-} == laptop ]];then
        win=$(xdotool search --name niri |head -1)
        xdotool windowsize "$win" 1920 1080
        sleep .3
    fi
    bash "$DBA_TEST_COMMAND"
'
