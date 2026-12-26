"""Isolated XIM text entry for legacy X11 clients."""
import os
from pathlib import Path
import gi
gi.require_version('Gtk','3.0')
from gi.repository import Gtk,GLib
assert os.environ['XDG_RUNTIME_DIR'].startswith('/tmp/doubao-niri.')
out=Path(os.environ['DBA_CHECK_DIR'])
w=Gtk.Window(title='Doubao XIM QA')
w.set_default_size(640,180)
entry=Gtk.Entry();entry.connect('changed', lambda e:(out/'xim.value').write_text(e.get_text()))
w.add(entry)
w.show_all()
entry.grab_focus()
if os.environ.get('DBA_OUTPUT')=='inline':
    entry.set_text('会议记录「」结束');entry.set_position(5)
    def marked(widget,value):
        if value:(out/'preedit.seen').write_text(str(len(value)))
    entry.connect('preedit-changed',marked)
w.connect('destroy',Gtk.main_quit)
GLib.timeout_add(320,lambda:(out/'xim.ready').touch())
Gtk.main()
