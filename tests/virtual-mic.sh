#!/usr/bin/env bash
# This file is sourced only from a private niri/DBus test session.
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
export PIPEWIRE_RUNTIME_DIR="$XDG_RUNTIME_DIR"
export PULSE_SERVER="unix:$XDG_RUNTIME_DIR/pulse/native"
unset PIPEWIRE_REMOTE PULSE_SOURCE PULSE_SINK
pipewire > "$out/pw.log" 2>&1 &
pw=$!
for n in {1..80}; do [ -S "$XDG_RUNTIME_DIR/pipewire-0" ] && break;sleep 0.05;done
# policy does not activate ALSA, Bluetooth or camera monitors.
wireplumber --profile=policy > "$out/wp.log" 2>&1 &
wp=$!
pipewire-pulse > "$out/pulse.log" 2>&1 &
pulse=$!
for n in {1..80};do pactl info >/dev/null 2>&1 && break; sleep .05;done
pactl load-module module-null-sink sink_name=qa_speech rate=16000 channels=1 channel_map=mono
pactl load-module module-remap-source master=qa_speech.monitor source_name=qa_input channels=1 master_channel_map=mono channel_map=mono
sleep .5
pactl set-default-source qa_input
pactl set-default-sink qa_speech
[[ "$(pactl get-default-source)" = qa_input ]]
pactl list short sources
