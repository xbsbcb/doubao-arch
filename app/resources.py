"""User-triggered, checksum-pinned resource installation. Never called while typing."""
from __future__ import annotations

import argparse
import fcntl
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile

import lexicon
import local_models
import preferences
from storage import ASSETS, CATALOG, DICTS, asset, preview_available

MODELS = {m['variant']: m for m in json.loads((CATALOG/'models.json').read_text())}
SOURCES = json.loads((DICTS/'sources.json').read_text())
CONTEXT = json.loads((CATALOG/'context-checks.json').read_text())
PREVIEW = {
    'model.int8.onnx': '68c9c943840f7d9cf3e8a4970ba50f404feb5277f611fa82b7e72267786fa84a',
    'tokens.txt': '6fed8c6c248516f38e7faa19404b57413e8ce259f1cbc1fa4aebc86eac32fdfd',
}
GROUPS = lexicon.GROUPS
LABELS = {'common': '通用与成语', 'tech': '技术与混输', 'subject': '专业学科', 'life': '生活与地名',
          'lite': 'LiteASR', 'general': 'General 1.8', 'context': 'Context 1.1',
          'pro': 'Pro 1.5', 'preview': '实时预览'}
PRESETS = {'recommended': ('common', 'tech'), 'all': tuple(GROUPS)}


class Cancelled(RuntimeError):
    pass


def counts():
    try:
        folder = asset('vocabulary')
        data = json.loads((folder/'counts.json').read_text())
        if ((folder/'pinyin.dba').stat().st_size == data['bytes']
                and isinstance(data['groups'], dict)):
            return data
    except (ValueError, OSError, TypeError, KeyError):
        pass
    return {'entries': 0, 'groups': {}}


def installed(key):
    if key in GROUPS:
        return counts()['groups'].get(key, 0) > 0
    if key in ('context', 'preview'):
        folder, checks = (('models/context', CONTEXT) if key == 'context'
                          else ('stream/zh', PREVIEW))
        base = asset(folder)
        return all((base/f).is_file() for f in checks)
    try:
        return local_models.preset(key).stat().st_size == MODELS[key]['bytes']
    except OSError:
        return False


def files_for(groups):
    licenses = {'LICENSE'}
    if 'tech' in groups:
        licenses.add('ice-license')
    if set(groups).intersection(('tech', 'subject')):
        licenses.add('thu-LICENSE')
    return {k: item for k, item in SOURCES.items()
            if k in licenses or item['group'] in groups}


def size(key):
    if key in MODELS:
        return MODELS[key]['bytes']
    return sum(f['bytes'] for f in files_for(PRESETS.get(key, (key,))).values())


def check_digest(path, spec):
    return (path.is_file() and not path.is_symlink() and path.stat().st_size == spec['bytes']
            and lexicon.sha(path) == spec['sha256'])


def fetch(spec, path, report, check):
    """The caller supplies a trusted manifest, never a URL from preferences."""
    if check_digest(path, spec):
        report(1)
        return
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    part = path.with_name(path.name+'.part')
    if part.is_symlink():
        raise ValueError('临时下载路径异常')
    urls = spec.get('urls') or [spec['url']]
    expected = spec['bytes']
    reason = '网络连接未完成'
    for url in urls:
        check()
        # Preserve a partial download after cancellation. Restart once if
        # the server has no Range support or the resumed content fails checks.
        for attempt in range(2):
            if part.exists() and part.stat().st_size >= expected:
                if check_digest(part, spec):
                    part.replace(path)
                    report(1)
                    return
                part.unlink()
            resume = part.exists() and part.stat().st_size > 0
            args = ['/usr/bin/curl', '-q', '-fsSL', '--proto', '=https', '--proto-redir', '=https',
                    '--max-redirs', '6', '--connect-timeout', '12', '--speed-time', '40',
                    '--speed-limit', '1024', '--max-time', '3600', '--max-filesize', str(expected),
                    '--output', str(part)]
            if resume:
                args += ['-C', '-']
            with subprocess.Popen([*args, url], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) as proc:
                try:
                    while proc.poll() is None:
                        check()
                        if part.exists():
                            report(min(0.999, part.stat().st_size/expected))
                        time.sleep(.115)
                finally:
                    if proc.poll() is None:
                        proc.terminate()
                        try:
                            proc.wait(timeout=3)
                        except subprocess.TimeoutExpired:
                            proc.kill()
            check()
            if proc.returncode == 0:
                if check_digest(part, spec):
                    part.replace(path)
                    report(1)
                    return
                reason = '文件大小或 SHA-256 不符'
                part.unlink(missing_ok=True)
            elif resume and proc.returncode in (22, 33, 36, 63):
                part.unlink(missing_ok=True)
            else:
                reason = f'下载未完成（curl {proc.returncode}）'
                if proc.returncode in (22, 60):
                    break
    raise RuntimeError(f'{path.name} · {reason}，请检查网络后重试')


def copy_checked(source, path, digest):
    path.parent.mkdir(parents=True, exist_ok=True)
    with source, path.open('xb') as out:
        shutil.copyfileobj(source, out, 1024*1024)
    if lexicon.sha(path) != digest:
        raise ValueError(f'{path.name} 校验失败')


def unpack(key, archive, dest, check):
    # Only extract listed regular data members. Never follow archive paths.
    if key == 'context':
        with zipfile.ZipFile(archive) as packed:
            for name, digest in CONTEXT.items():
                check()
                member = packed.getinfo('context_aux_model_caijian_release/'+name)
                copy_checked(packed.open(member), dest/name, digest)
    else:
        prefix = './'+MODELS[key]['file'].removesuffix('.tar.bz2')+'/'
        with tarfile.open(archive, 'r:bz2') as packed:
            for name, digest in PREVIEW.items():
                check()
                member = packed.getmember(prefix+name)
                if not member.isfile():
                    raise ValueError('预览模型格式不符')
                copy_checked(packed.extractfile(member), dest/name, digest)


def publish_tree(staged, link):
    """Versioned directories let readers keep their previous mmap during the swap."""
    link.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    if link.exists() and not link.is_symlink():
        raise RuntimeError(f'保留已有目录 {link}，请先检查其来源')
    previous = os.readlink(link) if link.is_symlink() else None
    name = 'data-'+link.name+'-'+str(time.time_ns())
    target = link.parent/name
    staged.rename(target)
    temp = link.with_name('.'+name+'.link')
    try:
        temp.symlink_to(name, target_is_directory=True)
        temp.replace(link)
    except BaseException:
        temp.unlink(missing_ok=True)
        shutil.rmtree(target, ignore_errors=True)
        raise
    if previous and Path(previous).name == previous and previous.startswith('data-'+link.name+'-'):
        shutil.rmtree(link.parent/previous, ignore_errors=True)


def apply_config(changes, mask=0):
    # Read the current preferences *after* a potentially long transfer.
    cfg = preferences.load()
    if mask:
        changes['vocabulary'] = cfg['vocabulary'] | mask
    if changes:
        preferences.save({**cfg, **changes})
    return changes


def install_model(key, report, check, activate):
    spec = MODELS[key]
    is_pack = key in ('context', 'preview')
    name = LABELS[key]
    if is_pack:
        folder, checks = (('models/context', CONTEXT) if key == 'context'
                          else ('stream/zh', PREVIEW))
        root = asset(folder)
        report('核对 '+name, 0)
        good = installed(key) and all(lexicon.sha(root/f) == h for f,h in checks.items())
    else:
        good = check_digest(local_models.preset(key), spec)
    staged = ASSETS/'downloads'/spec['file']
    if not good:
        fetch(spec, staged, lambda v: report('下载 '+name, v*.88), check)
    if not activate:
        return name+(' 已安装' if good else ' 已校验并缓存，尚未启用'), {}
    check()
    report('校验并安装 '+name, .90)
    if is_pack and not good:
        with tempfile.TemporaryDirectory(dir=ASSETS, prefix='unpack-') as tmp:
            dest = Path(tmp)/'content'
            unpack(key, staged, dest, check)
            check()
            publish_tree(dest, ASSETS/folder)
        staged.unlink(missing_ok=True)
    if not is_pack:
        source = local_models.preset(key) if good else staged
        if key != 'pro':
            report('用本地中文样音检查识别结果', .95)
            local_models.run_sample(local_models.Source(key, source), ASSETS)
        check()
        if not good:
            target = ASSETS/local_models.PRESETS[key]
            target.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            staged.replace(target)
    changes = {}
    text = name+' 已安装'
    if key == 'pro':
        text += '。当前运行库尚未通过验证，请在语音输入页手动验证。'
    elif activate:
        if key == 'context':
            changes.update(context_entities=True, voice_context=True)
        elif key == 'preview':
            if preview_available():
                changes.update(voice_display='inline')
                if not local_models.choices(preferences.load()):
                    text += '，还需下载一个离线语音模型'
            else:
                text += '。请安装 python-sherpa-onnx 后启用实时预览。'
        else:
            changes.update(offline_model=key, fallback_model=key, voice='local', cloud_consent=False)
        if changes:
            text += '，已启用'
    return text, apply_config(changes)


def install_groups(keys, report, check, activate):
    groups = set(keys)
    existing = {k for k in GROUPS if installed(k)}
    mask = sum(GROUPS[key] for key in groups)
    if not groups.issubset(existing):
        selected = files_for(groups | existing)
        source = ASSETS/'sources'
        total = sum(item['bytes'] for item in selected.values())
        done = 0
        for filename, item in selected.items():
            check()
            def update(ratio):
                report('下载词库 · '+Path(filename).name, .65*(done+ratio*item['bytes'])/total)
            fetch(item, source/filename, update, check)
            done += item['bytes']
        if not activate:
            return '词库源文件已校验并缓存，尚未启用', {}
        with tempfile.TemporaryDirectory(dir=ASSETS, prefix='lex-') as tmp:
            dest = Path(tmp)/'vocabulary'
            dest.mkdir()
            meta = lexicon.compile_index(selected, source, dest,
                lambda label, fraction: report(label, .65+.34*fraction), check)
            check()
            if not all(meta['groups'].get(key, 0) for key in groups | existing):
                raise ValueError('词库内容不完整，已保留原索引')
            publish_tree(dest, ASSETS/'vocabulary')
    check()
    changes = apply_config({}, mask if activate else 0)
    return f"词库已{'配置' if activate else '下载'}，共 {counts()['entries']:,} 条", changes


def install(keys, report=lambda *_: None, check=lambda: None, activate=True):
    keys = list(dict.fromkeys(x for key in keys for x in PRESETS.get(key, (key,))))
    if not keys or not (all(x in GROUPS for x in keys) or (len(keys)==1 and keys[0] in MODELS)):
        raise ValueError('请选择一个模型，或一组词库')
    ASSETS.mkdir(mode=0o700, parents=True, exist_ok=True)
    if ASSETS.is_symlink() or ASSETS.stat().st_uid != os.getuid() or ASSETS.stat().st_mode & 0o077:
        raise ValueError('资源目录须由当前用户独占，权限为 0700')
    with (ASSETS/'install.lock').open('a') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError('另一个下载任务正在运行') from None
        report('正在准备', 0)
        check()
        if keys[0] in MODELS:
            result = install_model(keys[0], report, check, activate)
        else:
            result = install_groups(keys, report, check, activate)
        report(result[0], 1)
        return result


def main(argv):
    parser = argparse.ArgumentParser(prog='doubao-arch resources')
    parser.add_argument('action', choices=['list','get','install'])
    parser.add_argument('items', nargs='*', metavar='RESOURCE')
    args = parser.parse_args(argv)
    if args.action == 'list':
        for key in (*MODELS, *GROUPS):
            print(f"{key:10} {size(key)/1048576:7.1f} MiB  {LABELS[key]}  {'已安装' if installed(key) else '可下载'}")
        return 0
    current = None
    def progress(label, fraction):
        nonlocal current
        if label != current:
            print(label, file=sys.stderr, flush=True)
            current = label
    try:
        install(args.items, progress, activate=args.action=='install')
        return 0
    except (OSError, ValueError, RuntimeError, ImportError, zipfile.BadZipFile, tarfile.TarError) as exc:
        print(str(exc), file=sys.stderr)
        return 1
