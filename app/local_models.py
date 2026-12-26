"""Local dictation model selection. Probes use only the bundled synthetic clip."""
from __future__ import annotations

import contextlib
from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import re
import stat
import subprocess
import tempfile
import threading

from storage import DATA, ROOT, asset
LIBRARY = DATA/'voice-models'
SAMPLE = ROOT/'dictation-test.pcm'
PRESETS = {'general': 'models/general.flute', 'lite': 'model.flute', 'pro':'models/pro.flute'}


def preset(key):
    return asset(PRESETS[key])


TITLES = {'general':'General 1.8', 'lite':'LiteASR', 'pro':'Pro 1.5', 'custom':'自选模型'}
OPTIONAL = ('custom', 'pro')
BUILTINS = ('general', 'lite')


class ModelError(ValueError):
    pass


def signature(path):
    info=path.stat()
    if not stat.S_ISREG(info.st_mode):
        raise ModelError('请选择本地模型文件')
    return [info.st_size,info.st_mtime_ns]


def runtime_signature():
    return [signature(ROOT/'bin/voice'),signature(ROOT/'mac/DoubaoIme-x86_64')]


def private_dir():
    LIBRARY.mkdir(mode=0o700,parents=True,exist_ok=True)
    info=LIBRARY.lstat()
    if not stat.S_ISDIR(info.st_mode) or info.st_uid!=os.getuid() or info.st_mode&0o077:
        raise ModelError('本地模型目录须由当前用户独占')
    return LIBRARY


def title(key,records=None):
    if key=='custom' and records:
        return records.get('custom',{}).get('name') or TITLES['custom']
    return TITLES.get(key,'本地模型')


@dataclass(frozen=True)
class Source:
    key: str
    path: Path
    sha256: str = ''


def verified(key,records):
    """A replaced model or runtime needs a fresh test. The engine checks file hashes."""
    if key in BUILTINS:
        return Source(key,preset(key)) if preset(key).is_file() else None
    if key not in OPTIONAL or not isinstance(records,dict):
        return None
    record=records.get(key)
    if not isinstance(record,dict):
        return None
    digest=record.get('sha256')
    if not isinstance(digest,str) or not re.fullmatch('[0-9a-f]{64}',digest):
        return None
    path=preset('pro') if key=='pro' else LIBRARY/(digest+'.flute')
    try:
        if key=='custom' and path.is_symlink():
            return None
        if record.get('file')!=signature(path) or record.get('engine')!=runtime_signature():
            return None
        return Source(key,path,digest if key=='custom' else '')
    except (OSError,ModelError):
        return None


def backup_key(config):
    key=config.get('fallback_model')
    return key if key in BUILTINS else 'general'


def choices(config):
    """Start with an available local model. Never switch to an online service."""
    key=config.get('offline_model','general')
    primary=verified(key,config.get('verified_models',{}))
    choices=[primary] if primary else []
    if primary and key in BUILTINS:
        return choices
    for fallback in dict.fromkeys((backup_key(config), *BUILTINS)):
        candidate=verified(fallback,{})
        if candidate:
            choices.append(candidate)
            break
    return choices


def active_key(config):
    options=choices(config)
    return options[0].key if options else None


@contextlib.contextmanager
def worker(source,base,context=b'',checking=False,segmented=False):
    """Private scratch directory and private hotword pipe, including during checks."""
    with tempfile.TemporaryDirectory(prefix='doubao-arch-',dir=base) as tmp:
        cache=Path(tmp)/'asr-cache'
        cache.mkdir(mode=0o700)
        model=cache/'model.flute'
        model.symlink_to(source.path)
        args=[ROOT/'bin/voice',ROOT/'mac/DoubaoIme-x86_64',model]
        env={'LANG':'C.UTF-8'}
        if checking:env['DBA_MODEL_CHECK']='1'
        if segmented and not checking:env['DBA_SEGMENTS']='1'
        r,w=os.pipe()
        try:
            if not callable(context):
                if context:os.write(w,context)
                os.close(w);w=-1
            args.append(str(r))
            if source.key=='custom':
                if not re.fullmatch('[0-9a-f]{64}',source.sha256):
                    raise ModelError('模型校验信息不完整，请重新选择文件')
                args.append(source.sha256)
            proc=subprocess.Popen(args,stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE if checking else subprocess.DEVNULL,
                                  env=env,close_fds=True,pass_fds=(r,))
            if callable(context):
                def deliver(fd):
                    try:
                        payload=context()
                        if payload:os.write(fd,payload)
                    except OSError:
                        pass  # the user cancelled dictation or the recognizer closed
                    finally:
                        os.close(fd)
                threading.Thread(target=deliver,args=(w,),daemon=True,name='local-voice-hints').start()
                w=-1
        finally:
            if w>=0:os.close(w)
            os.close(r)
        try:
            yield proc
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:proc.wait(timeout=1)
                except subprocess.TimeoutExpired:
                    proc.kill();proc.wait()
            for stream in (proc.stdin,proc.stdout,proc.stderr):
                if stream:
                    with contextlib.suppress(OSError):stream.close()


@dataclass
class Candidate:
    key: str
    record: dict
    temporary: tempfile.TemporaryDirectory | None = None

    def close(self):
        if self.temporary:
            self.temporary.cleanup()
            self.temporary=None

    def install(self):
        """Publish exactly the bytes that passed the test, only after Save."""
        if self.temporary:
            pending=Path(self.temporary.name)/'candidate.flute'
            target=private_dir()/(self.record['sha256']+'.flute')
            if signature(pending)!=self.record['file']:
                raise ModelError('验证后的模型发生了变化，请重新选择文件')
            # Reuse a previously approved copy without invalidating active sessions.
            if not target.is_symlink() and target.is_file() and signature(target)==self.record['file']:
                pending.unlink()
            else:
                pending.replace(target)
            self.close()
        if not verified(self.key,{self.key:self.record}):
            raise ModelError('模型或运行库已更新，请重新验证')


def run_sample(source,base):
    """No real microphone and no personal terms, even if cloud dictation is configured."""
    clip=SAMPLE.read_bytes()
    if not clip or len(clip)%2:
        raise ModelError('未找到完整的本地语音样本')
    with worker(source,base,checking=True) as proc:
        try:
            data,status=proc.communicate(clip+bytes(8000),timeout=80)
        except subprocess.TimeoutExpired as exc:
            raise ModelError('模型验证超时') from exc
    match=re.search(rb'^load=(-?\d+)$',status,re.MULTILINE)
    if match and int(match[1]):
        code=int(match[1])
        reason='模型文件头校验失败' if code==-7003 else '运行库无法加载模型'
        raise ModelError(f'{reason}（{code}）')
    if proc.returncode==65:
        raise ModelError('文件内容或版本与校验记录不符')
    if proc.returncode:
        raise ModelError(f'语音引擎未完成验证（{proc.returncode}）')
    # Accept punctuation and spacing differences, but require intelligible speech.
    text=''.join(c for c in data.decode('utf-8',errors='replace') if c.isalnum())
    if '很高兴认识你' not in text or '今天天气很好' not in text:
        raise ModelError('未能正确识别中文样音')


def check(key,filename=None):
    """Called by a background thread. No settings are mutated in this function."""
    if key not in OPTIONAL:
        raise ModelError('请选择 Pro 或本地模型文件')
    pending=None
    try:
        base=private_dir()
        engine=runtime_signature()
        if key=='pro':
            path=preset('pro')
            name=TITLES[key]
            fingerprint=signature(path)
            # The built-in loader always enforces its own release pins.
            with path.open('rb') as f:
                digest=hashlib.file_digest(f,'sha256').hexdigest()
            source=Source(key,path)
        else:
            original=Path(filename)
            name=''.join(c for c in original.name if c.isprintable())[:128] or TITLES[key]
            pending=tempfile.TemporaryDirectory(prefix='.check-',dir=base)
            path=Path(pending.name)/'candidate.flute'
            sha=hashlib.sha256()
            with os.fdopen(os.open(original,os.O_RDONLY|os.O_NONBLOCK|os.O_CLOEXEC),'rb') as inp:
                info=os.fstat(inp.fileno())
                if not stat.S_ISREG(info.st_mode) or info.st_size<24 or inp.read(5)!=b'FLUTE':
                    raise ModelError('请选择豆包离线语音的 FLUTE 模型文件')
                inp.seek(0)
                with path.open('xb') as out:
                    while chunk:=inp.read(1024*1024):
                        sha.update(chunk);out.write(chunk)
                    out.flush();os.fsync(out.fileno())
            path.chmod(0o400)
            digest=sha.hexdigest()
            fingerprint=signature(path)
            source=Source(key,path,digest)
        run_sample(source,base)
        if signature(path)!=fingerprint or runtime_signature()!=engine:
            raise ModelError('验证期间文件发生变化，请重新验证')
        result=Candidate(key,{'name':name,'sha256':digest,'file':fingerprint,'engine':engine},pending)
        pending=None
        return result
    except FileNotFoundError as exc:
        raise ModelError('模型或校验样本不存在，请重新选择文件') from exc
    except OSError as exc:
        raise ModelError('无法读取模型或写入缓存，请检查权限和磁盘空间') from exc
    finally:
        if pending:pending.cleanup()
