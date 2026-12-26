#!/usr/bin/bash
# A disposable Firefox profile and editable file on the private niri display.
set -euo pipefail
out="$DBA_CHECK_DIR"
runtime="${DBA_RUNTIME:-$PWD/build/runtime}"
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
trap 'kill ${field:-} ${im:-} ${pw:-} ${pulse:-} ${wp:-} 2>/dev/null || true;wait 2>/dev/null||true' EXIT
source tests/virtual-mic.sh
mkdir -p "$HOME/.config/doubao-arch" "$HOME/firefox-test"
printf '%s\n' '{"keys":{"hold":"Alt_R","toggle":"F8"},"voice":"local","offline_model":"lite","voice_display":"inline","predict":false,"voice_context":false,"context_entities":false}' >"$HOME/.config/doubao-arch/settings.json"
cat >"$HOME/firefox-test/user.js" <<'PREFS'
user_pref("browser.shell.checkDefaultBrowser", false);
user_pref("browser.startup.page", 0);
user_pref("browser.startup.homepage", "about:blank");
user_pref("browser.startup.firstrunSkipsHomepage", true);
user_pref("browser.aboutwelcome.enabled", false);
user_pref("browser.startup.homepage_override.mstone", "ignore");
user_pref("browser.newtabpage.enabled", false);
user_pref("browser.tabs.warnOnClose", false);
user_pref("datareporting.policy.dataSubmissionEnabled", false);
user_pref("datareporting.healthreport.uploadEnabled", false);
user_pref("browser.startup.blankWindow", false);
user_pref("toolkit.telemetry.enabled", false);
user_pref("network.captive-portal-service.enabled", false);
user_pref("network.connectivity-service.enabled", false);
user_pref("network.proxy.type", 1);
user_pref("network.proxy.http", "127.0.0.1");
user_pref("network.proxy.http_port", 9);
user_pref("network.proxy.ssl", "127.0.0.1");
user_pref("network.proxy.ssl_port", 9);
PREFS
xdotool search --name niri windowfocus
DOUBAO_ARCH_TEST_EVENTS=1 "$runtime/bin/doubao-wayland" "$runtime" >"$out/direct.log" 2>&1 &
im=$!
for n in {1..80};do grep -q 'Arch ready' "$out/direct.log" &&break; sleep .04;done
MOZ_ENABLE_WAYLAND=1 GTK_IM_MODULE=wayland /usr/bin/firefox --no-remote --new-instance --profile "$HOME/firefox-test" --offline "file://$PWD/tests/electron/editor.html?mode=firefox" >"$out/firefox.log" 2>&1 &
field=$!
title(){
 niri msg -j windows | python3 -I -c 'import json,sys; print(next((x["title"] for x in json.load(sys.stdin) if (x["title"] or "").startswith("QA / ")), ""))'
}
for n in {1..75};do [[ "$(title)" == *'会议记录「」结束'* ]]&&break; kill -0 "$field" 2>/dev/null||break;sleep .1;done
echo "started $(title)"
[[ "$(title)" == *'会议记录「」结束'* ]] || { tail -5 "$out/firefox.log";exit 1; }
sleep .35
xdotool key --delay 61 b e i j i n g space
sleep .35
echo "typed $(title)"
[[ "$(title)" == *'会议记录「北京」结束'* ]]
xdotool key F8
sleep .6
[[ "$(pactl get-default-source)" == qa_input ]]
paplay --device=qa_speech --raw --format=s16le --rate=16000 --channels=1 "$runtime/dictation-test.pcm"
sleep .25
echo "during $(title)"
xdotool key F8
for n in {1..50};do [[ "$(title)" == *'今天天气很好。'* ]]&&break;sleep .1;done
echo "final $(title)"
[[ "$(title)" == *'会议记录「北京你好'*'今天天气很好。」结束'* ]]
echo 'PASS Firefox local rich text and F8'
