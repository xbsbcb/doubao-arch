"""Ephemeral first pass for the dictation popup. No network or audio device."""
from __future__ import annotations

import array
import os
from pathlib import Path
import re
import sys


def main():
    root=Path(__file__).resolve().parent
    sys.path.insert(0,str(root))
    from storage import asset
    base=Path(sys.argv[1]) if len(sys.argv)==2 else asset('stream/zh')
    sys.path.insert(0,str(root/'stream/python'))
    import sherpa_onnx
    rec=sherpa_onnx.OnlineRecognizer.from_zipformer2_ctc(
        tokens=str(base/'tokens.txt'),model=str(base/'model.int8.onnx'),
        num_threads=1,provider='cpu',enable_endpoint_detection=False)
    stream=rec.create_stream()
    prior=''
    while True:
        block=sys.stdin.buffer.read(3200)
        if not block:break
        pcm=array.array('h',block[:len(block)//2*2])
        stream.accept_waveform(16000,array.array('f',(v/32768.0 for v in pcm)))
        if len(block)<3200:stream.input_finished()
        while rec.is_ready(stream):
            rec.decode_stream(stream)
            draft=rec.get_result(stream).replace('<unk>','').replace('�','')
            draft=re.sub(r'\s+',' ',draft).strip()[:950]
            if draft and draft!=prior:
                os.write(1,(draft+'\n').encode())
                prior=draft


if __name__=='__main__':
    main()
