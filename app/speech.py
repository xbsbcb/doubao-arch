"""Continuous microphone and WAV transcription for all desktop input paths."""
from __future__ import annotations

import array
import contextlib
from collections import deque
import json
import os
from pathlib import Path
import select
import signal
import socket
import subprocess
import sys
import time
import wave

ROOT = Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT))
import local_models as models
from storage import asset, preview_available, CONFIG_HOME
LIMIT = 60 * 60
RATE = 32000  # bytes per second, signed 16-bit little endian, mono
# Short-lived recognition windows fit both the native engine and the optional
# online request. The microphone never restarts at a window boundary.
TARGET_BYTES = RATE * 75
HARD_BYTES = RATE * 100
PAUSE_BYTES = RATE * 2 // 5
DEVNULL = subprocess.DEVNULL


class Unavailable(RuntimeError):
    pass


def runtime_dir() -> Path:
    base = Path(os.environ.get('XDG_RUNTIME_DIR', f'/run/user/{os.getuid()}'))
    if not base.is_dir() or base.stat().st_uid != os.getuid() or base.stat().st_mode & 0o077:
        raise Unavailable('用户运行目录不可用')
    return base


@contextlib.contextmanager
def recognizer(online=False,hints=(),model_name=None,*,source=None,cfg=None,recent="",segmented=False):
    if online:
        # The UI's systemd service has no internet sockets. Give only this
        # explicitly selected, time-limited speech process a network connection.
        args=['/usr/bin/systemd-run','--user','--pipe','--wait','--quiet','--collect',
              '--property=RuntimeMaxSec=150s','--property=LimitCORE=0','--property=NoNewPrivileges=yes',
              '--property=UMask=0077','--property=PrivateTmp=yes',
              '--property=RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6 AF_NETLINK',
              sys.executable,'-I',str(ROOT/'seed.py')]
        proc=subprocess.Popen(args,stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                              stderr=DEVNULL,close_fds=True)
        try:yield proc
        finally:close_child(proc)
        return
    if cfg is None:cfg=preferences()
    if source is None:
        source=(models.verified(model_name,cfg.get('verified_models',{}))
                if model_name else next(iter(models.choices(cfg)),None))
    if source is None or not source.path.is_file():
        raise Unavailable('本地模型文件不可用，请重新选择')
    base=runtime_dir()
    # Imported files may need more scratch space than the login tmpfs offers.
    # Only weight caches go to disk. Audio stays in the pipe and process memory.
    if source.key in models.OPTIONAL:
        base=models.private_dir()
    required=320 if source.key=='lite' else 760
    fs=os.statvfs(base)
    if fs.f_bavail*fs.f_frsize<required*1024*1024:
        raise Unavailable('语音临时空间不足，请选择轻量版或稍后重试')
    context=b''
    if source.key=='general' and cfg.get('voice_context',True) and asset('models/context').is_dir():
        if recent:
            context=lambda:hotword_payload(voice_terms(recent)+list(hints),cfg)
        else:
            context=hotword_payload(hints,cfg)
    with models.worker(source,base,context,segmented=segmented) as proc:
        yield proc


def preferences():
    try:
        data=json.loads((CONFIG_HOME/'doubao-arch/settings.json').read_text())
        return data if isinstance(data,dict) else {}
    except (ValueError,OSError):return {}


def voice_terms(recent):
    """One local analysis only during dictation. Never pass text on argv."""
    if not isinstance(recent,str) or not 6<=len(recent.encode())<=384:return []
    try:
        result=subprocess.run([ROOT/'bin/context',ROOT/'mac/DoubaoIme-x86_64',asset('models/context')],
            input=recent.encode(),stdout=subprocess.PIPE,stderr=DEVNULL,env={'LANG':'C.UTF-8'},
            timeout=3,check=True)
        items=json.loads(result.stdout).get('items',[])
        return [t['word'] for t in items if isinstance(t,dict) and isinstance(t.get('word'),str)][:12]
    except (OSError,ValueError,subprocess.SubprocessError):
        return []


def hotword_payload(hints,cfg):
    if not cfg.get('voice_context',True):return b''
    names=[]
    configured=[w for _,w in cfg.get('phrases',[]) if isinstance(w,str)]
    for term in [*hints,*configured]:
        if not isinstance(term,str):continue
        term=term.strip()
        if not 2<=len(term)<=22 or not term.isprintable() or term in names:continue
        if not all(c.isalnum() or c in ' +#.-' for c in term):continue
        names.append(term)
        if len(names)==20:break
    if not names:return b''
    # The native prompt processor reads the top-level hotwords list.
    result={'hotwords':[{'class':'other','word':term} for term in names]}
    data=json.dumps(result,ensure_ascii=False,separators=(',',':')).encode()
    return data if len(data)<=4000 else b''


def close_child(proc: subprocess.Popen | None):
    if proc is None:
        return
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=0.5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    for stream in (proc.stdin,proc.stdout):
        if stream is not None:
            with contextlib.suppress(BrokenPipeError, OSError):
                stream.close()


def local_mic() -> subprocess.Popen:
    server = runtime_dir() / 'pulse/native'
    env = {'LANG':'C.UTF-8','PATH':'/usr/bin','HOME':str(Path.home()),
           'PULSE_SERVER':'unix:'+str(server),'XDG_RUNTIME_DIR':str(runtime_dir())}
    try:
        device = subprocess.check_output(['/usr/bin/pactl','get-default-source'],env=env,
                                         stderr=DEVNULL,text=True,timeout=2).strip()
    except (OSError,subprocess.SubprocessError) as exc:
        raise Unavailable('无法连接本机音频服务') from exc
    if not device or device.endswith('.monitor') or device.startswith('@'):
        raise Unavailable('请在系统声音设置中选择麦克风')
    return subprocess.Popen(['/usr/bin/parec','--raw','--format=s16le','--rate=16000',
              '--channels=1','--latency-msec=30','--process-time-msec=20',
              '--client-name=豆包输入法 · 语音','--stream-name=本地语音输入',
              '--device='+device],env=env,stdin=DEVNULL,stdout=subprocess.PIPE,stderr=DEVNULL)


class Preview:
    """A slow first pass must never hold up the microphone or final result."""
    def __init__(self):
        self.child=None
        self.queued=bytearray()
        self.partial=bytearray()
        try:
            self.child=subprocess.Popen([sys.executable,'-I',ROOT/'preview.py',asset('stream/zh')],
                stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=DEVNULL,
                env={'LANG':'C.UTF-8','OMP_NUM_THREADS':'1'},close_fds=True)
            for f in (self.child.stdin,self.child.stdout):os.set_blocking(f.fileno(),False)
        except OSError:self.close()

    def feed(self,chunk):
        if not self.child:return ''
        self.queued.extend(chunk)
        if len(self.queued)>RATE*4:
            self.close()
            return ''
        try:
            with contextlib.suppress(BlockingIOError):
                used=os.write(self.child.stdin.fileno(),self.queued)
                del self.queued[:used]
            with contextlib.suppress(BlockingIOError):
                data=os.read(self.child.stdout.fileno(),8192)
                if not data:self.close()
                self.partial.extend(data)
            if b'\n' in self.partial:
                *lines,remaining=self.partial.split(b'\n')
                self.partial=bytearray(remaining)
                return lines[-1].decode('utf-8',errors='replace')
        except OSError:self.close()
        return ''

    def close(self):
        close_child(self.child)
        self.child=None
        self.queued.clear()


class Window:
    """A bounded input to one model invocation, independent of the mic lifetime."""
    def __init__(self):
        self.audio=bytearray()
        self.lead=b''
        self.size=self.quiet=self.sent=0
        self.sealed=False
        self.draft=''
        self.silent_tail=0

    def append(self,data):
        self.size+=len(data)
        values=array.array('h',data)
        peak=max(map(abs,values),default=0) if data.count(0)!=len(data) else 0
        self.quiet=self.quiet+len(data) if peak<=240 else 0
        if not self.audio:
            # Keep 20 ms of lead-in so low-energy consonants are not clipped.
            if peak<=32:
                self.lead=(self.lead+data)[-RATE//50:]
                return peak
            onset=next(i for i,v in enumerate(values) if abs(v)>32)*2
            self.audio.extend((self.lead+data[:onset])[-RATE//50:])
            self.lead=b''
            data=data[onset:]
        # Do not spend minutes decoding pure digital silence. Real room tone
        # and soft speech are preserved. The recording clock always advances.
        self.silent_tail=self.silent_tail+len(data) if peak==0 else 0
        if self.silent_tail<=RATE*2:self.audio.extend(data)
        return peak

    def boundary(self):
        return self.size>=HARD_BYTES or (self.size>=TARGET_BYTES and self.quiet>=PAUSE_BYTES)

    def seal(self):
        if not self.sealed and self.audio:
            self.audio.extend(bytes(RATE//4))
        self.sealed=True


def pieces(text,limit=2700):
    """Whole code points only, leaving room for the Wayland message header."""
    while len(text.encode())>limit:
        part=text.encode()[:limit].decode('utf-8','ignore')
        yield part
        text=text[len(part):]
    if text:yield text


class Transcript:
    """Separate confirmed text from the current, replaceable preview."""
    def __init__(self,mode,send):
        self.mode=mode
        self.send=send
        self.confirmed=''
        self.committed=False
        self.previous=''

    def deliver(self,text,kind='D'):
        for part in pieces(text):
            self.send(kind,part)
            self.committed=True

    def draft(self,windows):
        if self.mode not in ('inline','preview'):return
        current=''.join(w.draft for w in windows)
        if self.mode=='preview':
            text=(self.confirmed+current)[-96:]
        else:
            # Keep older recognized windows editable until the protocol's
            # preedit budget approaches its limit. Never freeze at 950 chars.
            if self.confirmed and len((self.confirmed+current).encode())>2600:
                self.deliver(self.confirmed,'B')
                self.confirmed='';self.previous=''
            text=current.encode()[:2800].decode('utf-8','ignore')
            text=self.confirmed+text
        if text and text!=self.previous:
            self.send('P',text)
            self.previous=text

    def accept(self,value):
        if self.mode=='segments':
            self.deliver(value)
        else:self.confirmed+=value

    def complete(self):
        # Long final-only dictation can exceed both the compositor and IPC
        # limits. Only the last message ends the current keyboard session.
        parts=list(pieces(self.confirmed))
        for part in parts[:-1]:
            self.deliver(part,'B' if self.mode=='inline' else 'D')
        if parts:self.send('F',parts[-1])
        elif self.committed:self.send('T')
        else:self.send('F','')


class Recognition:
    """One ASR worker at a time. The next window can fill while this one drains."""
    def __init__(self,cfg,online,hints,recent,transcript):
        self.cfg=cfg
        self.online=online
        self.hints=hints
        self.recent=recent
        self.transcript=transcript
        self.segmented=transcript.mode=='segments'
        self.stack=contextlib.ExitStack()
        self.proc=None
        self.source=None
        self.alternatives=[]
        self.output=bytearray()
        self.final_text=None
        self.draining=None
        self.preferred=None

    def close(self):
        self.stack.close()
        self.proc=None
        self.draining=None

    def start(self,window,retrying=False):
        self.close()
        if not retrying:
            self.alternatives=[None] if self.online else models.choices(self.cfg)
            if self.preferred is not None:
                self.alternatives=[self.preferred]
        self.output.clear()
        self.final_text=None
        window.sent=0
        while self.alternatives:
            self.source=self.alternatives.pop(0)
            try:
                self.proc=self.stack.enter_context(recognizer(
                    online=self.online,hints=self.hints,source=self.source,cfg=self.cfg,
                    recent=self.recent,segmented=self.segmented))
                if retrying:self.preferred=self.source
                os.set_blocking(self.proc.stdin.fileno(),False)
                return
            except (Unavailable,models.ModelError,OSError):
                if not self.alternatives:raise
                retrying=True
        raise Unavailable('离线语音引擎不可用')

    def retry(self,window,reason):
        if not self.alternatives:raise Unavailable(reason)
        # Rewind just this window. Do not replay earlier speech or initiate
        # online recognition as a fallback.
        self.start(window,True)

    def poll_handles(self,window,now):
        if not self.proc:return [],[]
        if self.draining is not None and now-self.draining>35:
            self.retry(window,'识别等待超时，请检查语音模型')
        if window.sealed and self.draining is None:self.draining=now
        p=self.proc
        writable=[]
        if not p.stdin.closed:
            if window.sent<len(window.audio):writable=[p.stdin]
            elif window.sealed:p.stdin.close()
        return [p.stdout],writable

    def write(self,window):
        try:
            data=memoryview(window.audio)[window.sent:window.sent+16384]
            window.sent+=os.write(self.proc.stdin.fileno(),data)
        except BlockingIOError:pass
        except BrokenPipeError:self.retry(window,'语音服务已中断，请检查模型设置')

    def read(self,window):
        p=self.proc
        data=os.read(p.stdout.fileno(),16384)
        if data:
            self.output.extend(data)
            if self.segmented:
                while b'\n' in self.output:
                    row,_,self.output=self.output.partition(b'\n')
                    value=json.loads(row[1:])
                    if not isinstance(value,str) or len(value.encode())>16000:
                        raise Unavailable('语音结果格式错误')
                    if row[:1]==b'D' and value:
                        self.transcript.deliver(value)
                        # Nothing already delivered may be repeated.
                        self.alternatives.clear()
                    elif row[:1]==b'F':self.final_text=value
            if len(self.output)>100000:raise Unavailable('单段语音结果过长')
            return None
        if p.wait(timeout=2)!=0 or not window.sealed or window.sent<len(window.audio):
            self.retry(window,'在线识别失败，请检查服务权限、密钥和网络' if self.online else '离线语音引擎不可用')
            return None
        if self.segmented and self.final_text is None:raise Unavailable('没有收到完整的分段结果')
        value=self.final_text if self.segmented else self.output.decode('utf-8').strip()
        self.close()
        return value


def on_key(control: socket.socket, capture=local_mic):
    """The same one-hour capture path handles toggle and press-to-talk."""
    def send(kind: str,text: str=''):
        control.sendall((kind+text).encode('utf-8'))

    mic=preview=worker=transcript=None
    try:
        cfg=preferences()
        online=cfg.get('voice')=='seed' and cfg.get('cloud_consent') is True
        control.settimeout(2)
        packet=control.recv(8192)
        control.settimeout(None)
        if not packet.startswith(b'H'):raise InterruptedError
        payload={} if online or not cfg.get('voice_context',True) else json.loads(packet[1:])
        hints=payload.get('terms',[]) if isinstance(payload,dict) else payload
        recent=payload.get('recent','') if isinstance(payload,dict) else ''
        if not isinstance(hints,list):hints=[]
        if online and not (CONFIG_HOME/'doubao-arch/seed-api-key').is_file():
            raise Unavailable('请在语音输入页配置豆包语音 API Key')
        if not online and not models.choices(cfg):
            raise Unavailable('请在设置的「资源下载」中安装语音模型')
        mode='final' if online else cfg.get('voice_display','inline')
        if mode in ('inline','preview') and not preview_available():
            mode='final'
        transcript=Transcript(mode,send)
        worker=Recognition(cfg,online,hints,recent,transcript)
        mic=capture()
        started=last_audio=update=time.monotonic()
        total=peak=0
        last_byte=b''
        stopping=False
        windows=deque([Window()])
        if mode in ('inline','preview'):preview=Preview()
        worker.start(windows[0])
        send('R',mode)
        while True:
            now=time.monotonic()
            if not stopping and (now-started>=LIMIT or total>=RATE*LIMIT):stopping=True
            if stopping and mic is not None:
                close_child(mic);mic=None
                if total<RATE//5:raise Unavailable('录音时间太短')
                if windows:windows[-1].seal()
                send('S')
                if preview:preview.close();preview=None
            # No empty ASR processes during long pauses. The input socket,
            # microphone, shortcuts and elapsed time belong to the session.
            while windows and windows[0].sealed and not windows[0].audio:
                worker.close()
                windows.popleft()
            if not windows and stopping:
                transcript.complete()
                return
            if windows and not worker.proc and windows[0].audio:worker.start(windows[0])
            inputs=[control];writable=[]
            if mic is not None:
                if now-last_audio>4:raise Unavailable('麦克风没有返回音频')
                inputs.append(mic.stdout)
            if worker.proc:
                outputs,writable=worker.poll_handles(windows[0],now)
                inputs+=outputs
            ready,out,_=select.select(inputs,writable,[],0.08)
            if control in ready:
                cmd=control.recv(16)
                if cmd!=b'S':raise InterruptedError
                stopping=True
                continue
            if worker.proc and worker.proc.stdout in ready:
                value=worker.read(windows[0])
                if value is not None:
                    windows.popleft()
                    transcript.accept(value)
                    if not stopping and mode in ('inline','preview'):transcript.draft(windows)
            if out and worker.proc and worker.proc.stdin in out:
                worker.write(windows[0])
            if mic is None or mic.stdout not in ready:continue
            chunk=os.read(mic.stdout.fileno(),6400)
            if not chunk:raise Unavailable('麦克风已断开')
            now=last_audio=time.monotonic()
            chunk=(last_byte+chunk)[:RATE*LIMIT-total]
            last_byte=chunk[len(chunk)//2*2:]
            chunk=chunk[:len(chunk)//2*2]
            total+=len(chunk)
            while chunk:
                if not windows or windows[-1].sealed:
                    windows.append(Window())
                    if mode in ('inline','preview'):preview=Preview()
                current=windows[-1]
                n=min(len(chunk),HARD_BYTES-current.size)
                packet,chunk=chunk[:n],chunk[n:]
                peak=max(peak,current.append(packet))
                if preview:
                    draft=preview.feed(packet)
                    if draft:
                        current.draft=draft
                        transcript.draft(windows)
                if current.boundary():
                    current.seal()
                    if preview:preview.close();preview=None
                    # A pause behind a draining worker is only elapsed time.
                    # Never queue empty recognition jobs or let them displace speech.
                    if not current.audio and len(windows)>1:windows.pop()
                if len(windows)>3:raise Unavailable('识别进度落后，请检查本地模型')
            if now>=update:
                elapsed=min(LIMIT,int(now-started))
                send('L',f'{elapsed} {min(8,max(0,peak.bit_length()-6))}')
                peak=0
                update=now+0.14
    except InterruptedError:
        pass
    except (BrokenPipeError,ConnectionResetError):
        with contextlib.suppress(OSError):send('E','语音服务已中断，请检查模型设置')
    except Exception as exc:
        # A later worker failure must not discard completed windows. Never
        # attempt this after explicit cancellation or a lost input context.
        with contextlib.suppress(OSError):
            if transcript and transcript.confirmed:
                transcript.deliver(transcript.confirmed,'B' if transcript.mode=='inline' else 'D')
            send('E',str(exc) if isinstance(exc,Unavailable) else '语音输入未能启动')
    finally:
        close_child(mic)
        if preview:preview.close()
        if worker:worker.close()


def transcribe_window(pcm,cfg):
    sources=models.choices(cfg)
    if not sources:raise Unavailable('请先下载离线语音模型')
    for i,source in enumerate(sources):
        try:
            with recognizer(source=source,cfg=cfg) as proc:
                data=proc.communicate(pcm,timeout=135)[0]
                if proc.returncode:raise Unavailable(f'语音识别进程返回 {proc.returncode}')
                return data.decode('utf-8').strip()
        except (Unavailable,models.ModelError,OSError,subprocess.TimeoutExpired):
            if i+1==len(sources):raise


def transcribe_stream(chunks):
    cfg=preferences()
    current=Window()
    total=0
    text=[]
    for chunk in chunks:
        total+=len(chunk)
        if total>LIMIT*RATE or len(chunk)%2:
            raise ValueError('需要不超过 1 小时的单声道 PCM16 音频')
        while chunk:
            n=min(len(chunk),HARD_BYTES-current.size,6400)
            current.append(chunk[:n]);chunk=chunk[n:]
            if current.boundary():
                current.seal()
                if current.audio:text.append(transcribe_window(current.audio,cfg))
                current=Window()
    current.seal()
    if current.audio:text.append(transcribe_window(current.audio,cfg))
    return ''.join(text)


def transcribe(pcm:bytes)->str:
    return transcribe_stream(memoryview(pcm)[i:i+6400].tobytes() for i in range(0,len(pcm),6400))


def main():
    os.umask(0o077)
    if sys.argv[1:]==['--control']:
        def cancel(*args):
            raise InterruptedError
        signal.signal(signal.SIGTERM,cancel)
        signal.signal(signal.SIGHUP,cancel)
        with socket.socket(fileno=0) as control:
            on_key(control)
        return
    if len(sys.argv)==3 and sys.argv[1]=='--wav':
        with wave.open(sys.argv[2],'rb') as source:
            if (source.getnchannels(),source.getsampwidth(),source.getframerate())!=(1,2,16000):
                raise ValueError('需要单声道、16 kHz、16 位 PCM WAV 文件')
            if source.getnframes()>LIMIT*16000:raise ValueError('音频最长 1 小时')
            print(transcribe_stream(iter(lambda:source.readframes(3200),b'')))
        return
    raise SystemExit('用法  doubao-arch transcribe 文件.wav')


if __name__ == '__main__':
    main()
