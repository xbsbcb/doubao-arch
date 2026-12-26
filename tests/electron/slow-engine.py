#!/usr/bin/python3
"""A private regression fixture that delays genuine pinyin and selection replies."""
import os
from pathlib import Path
import socket
import subprocess
import sys
import time

runtime_dir = Path(os.environ['XDG_RUNTIME_DIR'])
assert runtime_dir.name.startswith('doubao-niri.') and runtime_dir.parent == Path('/tmp')
assert Path(__file__).is_relative_to(runtime_dir)
engine = Path(__file__).with_name('real-engine')
if sys.argv[-1] != '--serve':
    os.execv(engine, [engine, *sys.argv[1:]])

source, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
with child:
    worker = subprocess.Popen([engine, *sys.argv[1:]], stdin=child)
try:
    with socket.socket(fileno=0) as desktop, source:
        queries = 0
        while request := desktop.recv(65536):
            source.sendall(request)
            reply = source.recv(65536)
            queries += 1
            if queries > 27 and request.split(b'\t', 1)[0] in (b'n', b'ni', b'nihao'):
                time.sleep(0.070)
                with (runtime_dir/'engine-delays').open('a') as evidence:
                    evidence.write('70 ms\n')
            desktop.sendall(reply)
finally:
    worker.wait(timeout=2)
