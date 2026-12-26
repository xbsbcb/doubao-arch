"""Send the physical right Alt key only, in an isolated Xvfb/niri test."""
import ctypes as c
import os,sys
assert os.environ['XDG_RUNTIME_DIR'].startswith('/tmp/doubao-niri.')
assert os.environ['NIRI_SOCKET'].startswith(os.environ['XDG_RUNTIME_DIR']+'/')
assert os.environ['XAUTHORITY']==os.environ['XDG_RUNTIME_DIR']+'/auth'
x=c.CDLL('libX11.so.6')
x.XOpenDisplay.argtypes=[c.c_char_p];x.XOpenDisplay.restype=c.c_void_p
x.XSync.argtypes=[c.c_void_p,c.c_int];x.XCloseDisplay.argtypes=[c.c_void_p]
x.XKeysymToKeycode.argtypes=[c.c_void_p,c.c_ulong];x.XKeysymToKeycode.restype=c.c_ubyte
ext=c.CDLL('libXtst.so.6');ext.XTestFakeKeyEvent.argtypes=[c.c_void_p,c.c_uint,c.c_int,c.c_ulong]
d=x.XOpenDisplay(None);assert d
key=x.XKeysymToKeycode(d,0xffea);assert key==108,key
assert sys.argv[1] in ('down','up')
assert ext.XTestFakeKeyEvent(d,key,int(sys.argv[1]=='down'),0)
x.XSync(d,0);x.XCloseDisplay(d)
