#!/usr/bin/bash
# Only run under tests/nested.sh. Simulate a slow reply for prefixes and the final spelling.
set -euo pipefail
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
source_runtime="${DBA_RUNTIME:-$PWD/build/runtime}"
test_runtime="$XDG_RUNTIME_DIR/typing-runtime"
mkdir -p "$test_runtime/bin"
for name in dict mac python-path;do
    ln -s "$(realpath "$source_runtime/$name")" "$test_runtime/$name"
done
for name in doubao-wayland context;do
    ln -s "$(realpath "$source_runtime/bin/$name")" "$test_runtime/bin/$name"
done
ln -s "$(realpath "$source_runtime/bin/engine")" "$test_runtime/bin/real-engine"
install -m755 tests/electron/slow-engine.py "$test_runtime/bin/engine"
DBA_RUNTIME="$test_runtime" DBA_EDITOR_CASE=typing bash tests/electron/session.sh
python3 -I - <<'PY'
import os
from pathlib import Path
import re

log = (Path(os.environ['DBA_CHECK_DIR'])/'direct.log').read_text()
measured = [int(t) for t in re.findall(r'^typed duration_us=(\d+)', log, re.M)]
assert len(measured) >= 14, measured
assert (Path(os.environ['XDG_RUNTIME_DIR'])/'engine-delays').is_file()
assert 'spelling shown while querying' in log, 'spelling feedback was held up by the lookup'
assert 'selection awaiting candidates' in log, 'no pending selection exercised'
# The old input handler spent at least 70 ms waiting on each of these keys.
assert max(measured) < 60000, measured
print('PASS asynchronous candidate delays', *(round(t / 1000, 2) for t in measured[:2]), 'ms')
PY
