"""Check events from a local, private Electron contenteditable only."""
import json
import os
from pathlib import Path

assert os.environ['XDG_RUNTIME_DIR'].startswith('/tmp/doubao-niri.')
assert os.environ['NIRI_SOCKET'].startswith(os.environ['XDG_RUNTIME_DIR']+'/')
out=Path(os.environ['DBA_CHECK_DIR'])
case=os.environ.get('DBA_EDITOR_CASE','typing')
events=[json.loads(line) for line in (out/'editor-events.jsonl').read_text().splitlines()]
actual=(out/'editor-text').read_text().strip()
direct=(out/'direct.log').read_text()
prefix='会议记录「'
suffix='」结束'
if case=='typing':
    assert actual=='你好北京abc你好',actual
elif case=='chord':
    assert actual==prefix+'你好'+suffix,actual
    assert any(e['type']=='keydown' and e['key']=='j' and e.get('alt') for e in events)
elif case=='switch':
    assert actual==prefix+'a你好bc中国'+suffix,actual
elif case=='motion':
    assert actual==prefix+'你好北京'+suffix,actual
    for key in ('ArrowLeft','ArrowRight'):
        times=[e['t'] for e in events if e['type']=='keydown' and e['key']==key]
        assert len(times)>=2,(key,times)
        print(key,'first repeat in',times[1]-times[0],'ms')
    assert any('panel sent' in line for line in direct.splitlines())
elif case=='cancel':
    assert actual==prefix+'北京'+suffix,actual
    assert any(e['type']=='compositionupdate' for e in events)
else:
    if case.startswith('after'):prefix+='北京'
    if case=='empty':prefix=suffix=''
    during=(out/'during').read_text()
    assert during.strip()!=prefix+suffix,(during,actual)
    assert actual.startswith(prefix+'你好') and actual.endswith('今天天气很好。'+suffix),actual
    assert actual.count('很高兴认识你')==1 and actual.count('今天天气很好')==1,actual
    assert 'voice route=preedit chat=1' in direct
    assert 'inline committed bytes=' not in direct
    assert not any(e.get('code') in ('AltLeft','AltRight') or e['type']=='blur' for e in events)
    updated=[e for e in events if e['type']=='compositionupdate']
    assert len(updated)>=2 and sum(e['type']=='compositionend' for e in events)==1
    print('live composition updates',len(updated),'one complete final commit')
if case in ('motion','typing','switch','chord'):
    assert not any(e['type']=='compositionupdate' for e in events)
print('PASS',case)
