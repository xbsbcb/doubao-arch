#!/usr/bin/bash
# Offline build. makepkg or the caller provides both checksum-pinned inputs.
set -euo pipefail
export LC_ALL=C.UTF-8
archive=$(realpath "$1")
wheel=$(realpath "$2")
cd "$(dirname "$0")/.."
[[ $(uname -m) == x86_64 ]]
printf '%s  %s\n' 146c819062d4301190762a06a77a3b245ef4412a74f604a36c35a785892db6d8 "$archive" \
    d53b1e8ad2cdb815fb2cb604ed3123372f5a28c6f447571244aca36fc62a286f "$wheel" |sha256sum -c -
mkdir -p build/{bin,mac,raw,lexicon-python}
bsdtar -xOf "$archive" 'DoubaoImeInstaller_v1010305.app/Contents/Resources/DoubaoIme.zip' >build/inner.zip
mac=DoubaoIme.app/Contents
framework="$mac/Frameworks/OimeEngine.framework/Versions/A"
bsdtar -xf build/inner.zip -C build/raw "$mac/MacOS/DoubaoIme" "$framework/OimeEngine" "$framework/Resources/OimeEngineResources.bundle"
llvm-lipo -thin x86_64 "build/raw/$mac/MacOS/DoubaoIme" -output build/mac/DoubaoIme-x86_64
llvm-lipo -thin x86_64 "build/raw/$framework/OimeEngine" -output build/mac/OimeEngine-x86_64
/usr/bin/python3 -I tools/layout.py build/mac/OimeEngine-x86_64 >build/layout.inc
/usr/bin/python3 -I tools/layout.py build/mac/DoubaoIme-x86_64 >build/voice-layout.inc
bsdtar -xf "$wheel" -C build/lexicon-python pypinyin
bsdtar -xOf "$wheel" 'pypinyin-0.55.0.dist-info/licenses/LICENSE.txt' >build/LICENSE.pypinyin
# The original Intel libraries use libc++ ABI. No private copy of libc++ is shipped.
for name in engine voice context;do
    opt=()
    if [[ "$name" != engine ]];then opt=(-DDBA_VOICE);fi
    clang++ "${opt[@]}" -std=c++20 -O2 -fno-omit-frame-pointer -Wall -Wextra -Wno-unused-parameter \
        -stdlib=libc++ -Ibuild src/darwin.cpp src/isolation.cpp "src/$name.cpp" -Wl,--no-as-needed \
        -lc++ -lc++abi -lcrypto -ljson-c -lseccomp -lm -ldl -pthread -o "build/bin/$name"
done
tools/wayland-build.sh
tools/lookup-build.sh
gcc -O2 tools/check-wayland.c -o build/bin/check-wayland -lwayland-client
# Pro and imported voice models must pass a local check without using the microphone.
espeak-ng --stdout -v cmn -s 135 '你好，很高兴认识你，今天天气很好。' | \
    ffmpeg -nostdin -loglevel error -y -f wav -i pipe:0 -af apad=pad_dur=0.4 -ar 16000 -ac 1 -f s16le build/dictation-test.pcm
