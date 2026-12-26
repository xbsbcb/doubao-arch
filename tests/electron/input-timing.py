"""Measure the private typing fixture, from IM key receipt to surface commit or DOM event."""
from pathlib import Path
import json
import os
import re

out = Path(os.environ['DBA_CHECK_DIR'])
assert os.environ['XDG_RUNTIME_DIR'].startswith('/tmp/doubao-niri.')
log = (out/'direct.log').read_text()
popup = re.search(r'get_input_popup_surface\(.*?, (wl_surface[#@]\d+)\)', log)[1]
arrows, paints, keys = [], [], []
pending = None
for line in log.splitlines():
    stamp = re.match(r'\[(\d+):(\d+):(\d+\.\d+)\]', line)
    if not stamp:
        continue
    ms = (int(stamp[1])*3600 + int(stamp[2])*60 + float(stamp[3]))*1000
    down = re.search(r'keyboard_grab_v2[#@]\d+\.key\(\d+, \d+, (\d+), 1\)', line)
    if down:
        code = int(down[1])
        if len(keys) < 5:
            keys.append(code)
            pending = ms
        if code in (105,106):
            arrows.append(ms)
    if pending is not None and f'{popup}.commit()' in line:
        paints.append(round((ms-pending) % 86400000, 2))
        pending = None
assert keys == [49,23,35,30,24] and len(paints) == 5, (keys, paints)
events = [json.loads(line) for line in (out/'editor-events.jsonl').read_text().splitlines()]
dom = [e['t'] for e in events if e['type']=='keydown' and e['key'] in ('ArrowLeft','ArrowRight')]
assert len(dom) == len(arrows) == 4
# Date.now has whole milliseconds. Compare at the same precision, in UTC.
delivery = [(e-int(s)) % 86400000 for e,s in zip(dom,arrows)]
assert all(t < 1000 for t in delivery), delivery
print('PASS key to first popup commit (ms)', paints, 'arrow to Electron keydown (ms)', delivery)
