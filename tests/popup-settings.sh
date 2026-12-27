#!/usr/bin/bash
set -eu
[[ "$XDG_RUNTIME_DIR" == /tmp/doubao-niri.* && "$NIRI_SOCKET" == "$XDG_RUNTIME_DIR"/* ]] || exit 2
export GTK_IM_MODULE=wayland
"$(cat "$DBA_RUNTIME/python-path")" -I - <<'PY'
import os,sys
from pathlib import Path
sys.path.insert(0,os.environ['DBA_RUNTIME'])
import panel,preferences
from gi.repository import GLib
old=panel.Window.__init__
done=[]
cfg=preferences.load()
cfg.update(offline_model='general',font_size=15,context_entities=False,voice_context=False)
cfg['keys']['toggle']='F8'
preferences.save(cfg)
def check(w,app):
    old(w,app)
    def verify():
        try:
            w.tabs.set_visible_child_name('appearance')
            sw=w.toggles['fixed_chat_panel']
            assert sw.get_active() is False
            for flag in (True,False):
                sw.set_active(flag)
                w.save()
                cfg=preferences.load()
                assert cfg['fixed_chat_panel'] is flag, w.info.get_text()
                assert cfg['keys']['toggle']=='F8' and cfg['font_size']==15 and cfg['offline_model']=='general'
            done.append(True)
        finally:w.w.close()
        return False
    GLib.timeout_add(330,verify)
panel.Window.__init__=check
panel.run()
assert done
print('PASS GTK appearance switch: default follows, enable and disable persist, previous settings intact')
PY
