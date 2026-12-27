"""Reopen the candidate list at an unchanged caret and measure each row by input events."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time

assert os.environ['XDG_RUNTIME_DIR'].startswith('/tmp/doubao-niri.')
assert os.environ['NIRI_SOCKET'].startswith(os.environ['XDG_RUNTIME_DIR']+'/')
out=Path(os.environ['DBA_CHECK_DIR'])
log=out/'direct.log'
win=sys.argv[1]
fixed=os.environ['DBA_EDITOR_CASE']=='popup-fixed'
geometry=dict(line.split('=') for line in (out/'niri.geometry').read_text().splitlines() if '=' in line)
W,H=int(geometry['WIDTH']),int(geometry['HEIGHT'])
tile=next(w['layout'] for w in json.loads((out/'qa-windows.json').read_text()) if w['app_id']=='chatgpt')
gap=(H-tile['window_size'][1])//2
first=(out/'editor-text').read_text()
origins=[]


def key(*names):
    subprocess.run(['xdotool','key','--delay','52',*names],check=True)


def move(x,y):
    assert 0<=x<W and 0<=y<H,(x,y,W,H)
    start=log.stat().st_size
    subprocess.run(['xdotool','mousemove','--window',win,str(x),str(y)],check=True)
    time.sleep(.038)
    with log.open('rb') as f:
        f.seek(start)
        pts=re.findall(rb'^pointer (\d+) (\d+) row=(-?\d+)',f.read(),re.M)
    return tuple(map(int,pts[-1])) if pts else None


for turn in range(4):
    key('c','e','s')
    time.sleep(1.2 if turn==1 else .19)
    lines=log.read_text()
    rects=[tuple(map(int,v)) for v in re.findall(r'^anchor (-?\d+) (-?\d+) (\d+) (\d+)',lines,re.M) if int(v[3])>0]
    assert rects,'missing editor anchor'
    cx,cy,cw,ch=rects[-1]
    panel=re.findall(r'^popup geometry (\d+) (\d+) rows=(\d+) top=(\d+) rowh=(\d+) .*fixed=(\d+) surface_h=(\d+)',lines,re.M)
    assert panel,'missing panel bounds'
    width,height,count,top,step,placed,extent=map(int,panel[-1])
    assert count==5 and bool(placed)==fixed
    if fixed:
        x0,y0=(W-width)//2,(H-height)//2
    else:
        x0=gap+cx
        y0=gap+cy-height-max(0,cy-(H-88))
    # Find a real Wayland crossing, then verify all painted hitboxes.
    move(x0+32,y0+19)
    pt=move(x0+50,y0+29)
    assert pt is not None,(turn,x0,y0,rects[-1])
    origin=(x0+50-pt[0],y0+29-pt[1])
    assert abs(origin[0]-x0)<=1 and abs(origin[1]-y0)<=1,(origin,x0,y0)
    origins.append(origin)
    assert 0<=origin[1] and origin[1]+height<=H
    for row in range(count):
        pt=move(origin[0]+83,origin[1]+top+row*step+step//2)
        assert pt and pt[2]==row,(turn,row,pt)
    print('cycle',turn+1,'position',origin,'height',height,'all five rows reachable',flush=True)
    # No space, click or Enter: the actual edit state must not change.
    key('BackSpace','BackSpace','BackSpace')
    time.sleep(.11)
    assert (out/'editor-text').read_text()==first
    assert not move(x0+76,y0+30),'old input region remained after deleting the spelling'

assert len(set(origins))==1,origins
trace=log.read_text()
assert not re.search('^commit bytes=',trace,re.M)
assert 'horizontal=1' not in trace
if not fixed:
    assert len(re.findall(r'zwp_input_popup_surface_v2[#@]\d+\.destroy\(',trace))>=4
print('PASS same caret, four empty/retype cycles, no committed text', 'fixed' if fixed else 'anchored')
