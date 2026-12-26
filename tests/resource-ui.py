"""Exercise GTK download controls on the private test compositor only."""
import json
import os
from pathlib import Path
import sys
import traceback

assert os.environ['XDG_RUNTIME_DIR'].startswith('/tmp/doubao-niri.')
sys.path.insert(0,os.environ['DBA_RUNTIME'])
import panel,preferences as prefs,resources
from gi.repository import GLib
result=Path(os.environ['DBA_CHECK_DIR'])/'resources.result'
original=panel.Window.__init__


def run(self, app):
    original(self,app)
    def check():
        if self.download_stop:return True
        try:
            assert resources.installed('tech'),self.download_info.get_text()
            assert self.groups[2].get_active()
            assert self.groups[2].get_sensitive()
            assert not self.groups[4].get_sensitive()
            assert self.download_rows['tech'].get_label()=='已启用'
            cfg=prefs.load()
            assert cfg['vocabulary']==2 and cfg['keys']['toggle']=='F8'
            assert cfg['phrases']==[['nihao','你好世界']]
            assert self.draft.get_text()=='草稿保留'
            self.nav.select_row(self.navrows['pinyin'])
            self.groups[2].set_active(False)
            self.save()
            assert not prefs.load()['vocabulary'], self.info.get_text()
            self.open_downloads()
            self.download_rows['tech'].emit('clicked')
            GLib.timeout_add(100,check_again)
        except BaseException:
            result.write_text(traceback.format_exc())
            self.w.close()
        return False
    def check_again():
        if self.download_stop:return True
        try:
            assert self.groups[2].get_active() and prefs.load()['vocabulary']==2
            assert self.download_rows['tech'].get_label()=='已启用'
            assert self.tabs.get_visible_child_name()=='downloads'
            result.write_text('PASS first-run GTK download, index, enable, disable, re-enable and preserved settings')
        except BaseException:
            result.write_text(traceback.format_exc())
        self.w.close()
        return False
    def start():
        try:
            assert self.tabs.get_visible_child_name()=='downloads'
            assert not resources.installed('lite')
            assert self.download_rows['pro'].get_label()=='仅下载'
            assert self.download_rows['lite'].get_sensitive()
            self.draft.set_text('草稿保留')
            self.download_rows['tech'].emit('clicked')
            assert self.stop_button.get_visible()
            GLib.timeout_add(200,check)
        except BaseException:
            result.write_text(traceback.format_exc())
            self.w.close()
        return False
    GLib.timeout_add(300,start)


prefs.save({**prefs.load(),'keys':{**prefs.load()['keys'],'toggle':'F8'},
           'phrases':[['nihao','你好世界']],'vocabulary':0})
panel.Window.__init__=run
panel.run()
print(result.read_text())
assert result.read_text().startswith('PASS')
