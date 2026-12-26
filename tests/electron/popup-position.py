"""Check actual pointer hitboxes on our private niri. No pixel capture."""
from pathlib import Path
import json,os,re,subprocess,sys,time
assert os.environ['XDG_RUNTIME_DIR'].startswith('/tmp/doubao-niri.')
assert os.environ['NIRI_SOCKET'].startswith(os.environ['XDG_RUNTIME_DIR']+'/')
out=Path(os.environ['DBA_CHECK_DIR'])
mode=os.environ['DBA_EDITOR_CASE']
log=out/'direct.log'
desktop={s.split('=')[0]:int(s.split('=')[1]) for s in (out/'niri.geometry').read_text().splitlines() if '=' in s}
lines=log.read_text()
rect=[tuple(map(int,v))for v in re.findall(r'^anchor (-?\d+) (-?\d+) (\d+) (\d+)',lines,re.M)if int(v[3])>0]
assert rect,'no valid caret rectangle supplied to the compositor before first selection'
cx,cy,cw,ch=rect[-1]
width,height,count,top,step=map(int,re.findall(r'^popup geometry (\d+) (\d+) rows=(\d+) top=(\d+) rowh=(\d+)',lines,re.M)[-1])
assert count==5
if mode=='popup-launcher':
    current=lines.rsplit('focus active=1',1)[-1]
    assert 'horizontal=1' not in lines
    assert re.search(r'^anchor [0-9]+ [0-9]+ [0-9]+ [1-9]',current,re.M),current[-800:]
    assert 'rows=5' in current and 'fallback=0' in current
timings=[int(t) for t in re.findall(r'^typed duration_us=(\d+)',lines,re.M)]
def move(x,y):
    start=log.stat().st_size
    subprocess.run(['xdotool','mousemove','--window',sys.argv[1],str(x),str(y)],check=True)
    time.sleep(.05)
    with log.open('rb') as f:
        f.seek(start)
        pts=re.findall(rb'^pointer (\d+) (\d+) row=(-?\d+)',f.read(),re.M)
    return tuple(map(int,pts[-1])) if pts else None
# The nested desktop has one tiled window. Find one actual crossing,
# then use its reported surface-local coordinates to recover the origin.
x=min(cx+60,desktop['WIDTH']-10)
origin=None
for y in range(desktop['HEIGHT']-12,8,-46):
    pt=move(x,y)
    if pt:
        # A crossing may be reported with the previous pointer coordinates.
        # Make a small move inside the surface and use its motion event.
        probe_y=y-6
        confirmed=move(x+5,probe_y)
        if confirmed and confirmed[0]==pt[0]+5:
            origin=(x+5-confirmed[0],probe_y-confirmed[1])
            break
assert origin,('no reachable popup',rect[-1])
x0,y0=origin
assert 0<=y0 and y0+height<=desktop['HEIGHT'],(origin,width,height)
above=mode!='popup-top'
# This single full-height test tile has symmetric gaps. Get the client-area
# origin from the actual tile and editor; a Wayland-local caret alone omits
# both the top gap and the editor window's client-side decorations.
tile=next(w['layout'] for w in json.loads((out/'qa-windows.json').read_text()) if w['app_id']=='chatgpt')
editor=[item for item in map(json.loads,(out/'editor-events.jsonl').read_text().splitlines())
        if item['type']=='geometry'][-1]
window_height=tile['window_size'][1]
title_height=window_height-editor['inner'][1]
caret_top=(desktop['HEIGHT']-window_height)/2+title_height+editor['caret'][1]
caret_bottom=caret_top+editor['caret'][3]
if above:
    assert y0+height<=caret_top+1,(origin,height,caret_top)
    assert desktop['HEIGHT']-(y0+height)>=64,(origin,height,desktop['HEIGHT'])
else:
    assert y0>=caret_bottom-1,(origin,height,caret_bottom)
print('geometry',mode,'origin',origin,'caret',rect[-1],'extent',width,height,'key_callbacks_us',timings)
for row in range(count):
    point=move(x0+83,y0+top+row*step+step//2)
    assert point and point[2]==row,(row,point,origin)
# Check a real selection from the last line, the one previously clipped.
subprocess.run(['xdotool','click','1'],check=True)
time.sleep(.22)
name=Path(os.environ.get('DBA_RUNTIME',Path.cwd()/'build/runtime')).resolve()
choices=json.loads(subprocess.check_output([name/'bin/lookup',name,'ces' if mode=='popup-launcher' else 'nihao']))
actual=(out/'editor-text').read_text()
prefix={'popup-reflow':'会议记录「北京','popup-launcher':'会议记录「你好'}.get(mode,'会议记录「')
assert actual==prefix+choices[4][0]+'」结束',actual
print('PASS',mode,'all five rows visible and selectable, fifth result',choices[4][0])
