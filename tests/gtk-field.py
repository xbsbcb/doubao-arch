"""Disposable text fields, only started on the private display by tests/nested.sh."""
import json,os,sys
from pathlib import Path
import gi
gi.require_version('Gtk','4.0')
from gi.repository import Gtk, Gdk, GLib
log=Path(os.environ['DBA_CHECK_DIR'])
loop=GLib.MainLoop()
Gtk.init()
w=Gtk.Window(title='Doubao offline QA')
w.set_default_size(750,420)
box=Gtk.Box(orientation=Gtk.Orientation.VERTICAL,spacing=20)
w.set_child(box)
entries=[Gtk.Entry(),Gtk.Entry(),Gtk.Entry()]
entries[1].set_visibility(False)
entries[1].set_input_purpose(Gtk.InputPurpose.PASSWORD)
entries[2].set_input_purpose(Gtk.InputPurpose.NUMBER)
def save(*_):
    tmp=log/'values.tmp'
    tmp.write_text(json.dumps([entries[0].get_text(),len(entries[1].get_text()),entries[2].get_text()],ensure_ascii=False))
    tmp.replace(log/'values')
for t in entries:
    t.connect('changed',save)
    box.append(t)
def control():
    p=log/'action'
    if p.exists():
        cmd=p.read_text().strip()
        p.unlink()
        if cmd=='exit':loop.quit();return False
        if cmd=='clear':entries[0].set_text('')
        if cmd.startswith('focus '): entries[int(cmd.split()[1])].grab_focus()
        if cmd=='blur':w.set_focus(None)
        if cmd=='hide': w.set_visible(False)
        if cmd=='show': w.present();entries[0].grab_focus()
        save()
        (log/'action.done').write_text(cmd)
    return True
def active():
    entries[0].grab_focus()
    if os.environ.get('DBA_OUTPUT')=='inline':
        entries[0].set_text('会议记录「」结束')
        entries[0].set_position(5)
        text=entries[0].get_delegate()
        def marked(widget,value):
            if value:(log/'preedit.seen').write_text(str(len(value)))
        text.connect('preedit-changed',marked)
    save();(log/'field.ready').touch()
    return False
GLib.timeout_add(25,control)
GLib.timeout_add(250,active)
w.connect('close-request',lambda w:loop.quit())
w.present()
loop.run()
