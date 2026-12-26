"""Opt-in Seed ASR 2.0 client. Only PCM is accepted on stdin, only text on stdout.

This process is launched for explicitly enabled cloud sessions only. The local
keyboard and local recognizer never import this module or read API credentials.
"""
from __future__ import annotations
import gzip
import json
import os
from pathlib import Path
import struct
import sys
import threading
import time
import uuid

ROOT=Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT))
from storage import CONFIG_HOME
BASE=CONFIG_HOME/'doubao-arch'
URL='wss://openspeech.bytedance.com/api/v3/sauc/bigmodel_nostream'
RESOURCES=('volc.seedasr.sauc.duration','volc.seedasr.sauc.concurrent')

def request(data, first=False, last=False):
    content=gzip.compress(data,compresslevel=3,mtime=0)
    kind=0x10 if first else (0x22 if last else 0x20)
    return bytes([0x11,kind,0x11 if first else 0x01,0])+struct.pack('>I',len(content))+content

def unpack(buf):
    if not isinstance(buf,bytes) or len(buf)<8:raise ValueError('invalid ASR response')
    kind=buf[1]>>4; flags=buf[1]&15
    offset=(buf[0]&15)*4
    if kind==15:raise RuntimeError('ASR service error')
    if kind!=9:return None,False
    if flags&1:offset+=4
    if flags&4:offset+=4
    count=struct.unpack_from('>I',buf,offset)[0]
    data=buf[offset+4:offset+4+count]
    if len(data)!=count:raise ValueError('short ASR result')
    if (buf[2]&15)==1:data=gzip.decompress(data)
    obj=json.loads(data) if data else {}
    if obj.get('code') not in (None,0,1000,20000000):raise RuntimeError('ASR request rejected')
    result=obj.get('result',{})
    if isinstance(result,list):result=result[0] if result else {}
    return result.get('text') or '',bool(flags&2)

def recognize(source,key,resource,connector):
    ident=str(uuid.uuid4())
    headers={'X-Api-Key':key,'X-Api-Resource-Id':resource,
             'X-Api-Request-Id':ident,'X-Api-Connect-Id':ident}
    # Never add surrounding text or the user's phrase dictionary to this request.
    config={'user':{'uid':ident},'audio':{'format':'pcm','codec':'raw','rate':16000,'bits':16,'channel':1},
            'request':{'model_name':'bigmodel','enable_itn':True,'enable_punc':True,
                       'enable_ddc':True,'show_utterances':False,'result_type':'full'}}
    with connector(URL,additional_headers=headers,proxy=None,open_timeout=7,close_timeout=1,
                   max_size=4*1024*1024,compression=None) as ws:
        ws.send(request(json.dumps(config,separators=(',',':')).encode(),first=True))
        error=[];done=threading.Event();latest=['']
        def read_answers():
            try:
                while not done.is_set():
                    text,final=unpack(ws.recv(timeout=18))
                    if text:latest[0]=text
                    if final:break
            except Exception as exc:error.append(type(exc).__name__)
            finally:done.set()
        reader=threading.Thread(target=read_answers,daemon=True)
        reader.start()
        piece=source.read(6400)
        end=time.monotonic()+130
        while piece and not done.is_set():
            if time.monotonic()>end:raise TimeoutError
            following=source.read(6400)
            ws.send(request(piece,last=not following))
            piece=following
        if not done.wait(15):raise TimeoutError
        if error:raise RuntimeError('ASR transport failed')
        return latest[0].strip()

def main():
    os.umask(0o077)
    cfg=json.loads((BASE/'settings.json').read_text())
    if cfg.get('voice')!='seed' or not cfg.get('cloud_consent'):return 64
    if cfg.get('resource') not in RESOURCES:return 64
    keyfile=BASE/'seed-api-key'
    if not keyfile.is_file() or keyfile.is_symlink() or keyfile.stat().st_mode&0o077:return 65
    key=keyfile.read_text().strip()
    if not key or not key.isascii() or any(ch.isspace() for ch in key):return 65
    sys.path.insert(0,str(ROOT/'online-py'))
    from websockets.sync.client import connect
    try:
        result=recognize(sys.stdin.buffer,key,cfg['resource'],connect)
    except Exception:return 75
    sys.stdout.buffer.write(result.encode())
    return 0
if __name__=='__main__':
    try:code=main()
    except Exception:code=70
    raise SystemExit(code)
