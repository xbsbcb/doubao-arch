"""User-session switcher. Only systemd --user is used, never /etc or root."""
from __future__ import annotations
import contextlib
import fcntl
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT=Path(__file__).resolve().parent
SESSION=Path(os.environ.get("XDG_RUNTIME_DIR",f"/run/user/{os.getuid()}"))
MARK=SESSION/"doubao-arch.ready"
STATE=SESSION/"doubao-arch.previous.json"
DIRECT='doubao-arch.service'
AUTOSTART='app-org.fcitx.Fcitx5@autostart.service'
STANDALONE='doubao-arch-fcitx5.service'


def proc(args,check=False,timeout=12):
    result=subprocess.run(args,capture_output=True,text=True,timeout=timeout)
    if check and result.returncode:
        raise RuntimeError(result.stderr.strip() or '输入法服务未能启动')
    return result


def unit(*args,check=True):
    return proc(['/usr/bin/systemctl','--user',*args],check=check,timeout=18)


def active(name):
    return unit('is-active','--quiet',name,check=False).returncode==0


def fcitx_unit():
    # The XDG autostart generator is optional on wlroots desktops. Prefer its
    # service, and otherwise use the wrapper included with this package.
    if active(STANDALONE):
        return STANDALONE
    if unit('show',AUTOSTART,'-p','LoadState','--value',check=False).stdout.strip()=='loaded':
        return AUTOSTART
    return STANDALONE


def fcitx_running():
    return active(AUTOSTART) or active(STANDALONE)


def remote(*args):
    # Do not start an unconfigured D-Bus instance during handover.
    return proc(['/usr/bin/fcitx5-remote','--check',*args],timeout=3).stdout.strip()


def status():
    direct=active(DIRECT) and MARK.exists()
    fcitx=fcitx_running()
    group='Doubao' if direct else remote('-q') if fcitx else ''
    if str(ROOT) not in sys.path:sys.path.insert(0,str(ROOT))
    import preferences
    cfg=preferences.load()
    online=cfg['voice']=='seed' and cfg['cloud_consent'] is True
    from local_models import active_key, title
    from storage import asset, preview_available
    active_model=active_key(cfg)
    return {'voice_model':'seed' if online else active_model,
            'configured_model':cfg['offline_model'],
            'dictation_limit_seconds':3600,
            'voice_display':'final' if online or (cfg['voice_display'] in ('inline','preview') and not preview_available()) else cfg['voice_display'],
            'voice_label':'Seed ASR 2.0' if online else (title(active_model,cfg['verified_models']) if active_model else '尚未下载'),
            'voice_context':bool(cfg['voice_context'] and not online and active_model=='general' and asset('models/context').is_dir()),
            'keyboard_context':bool(cfg['context_entities'] and asset('models/context').is_dir()),'prediction_popup':bool(cfg['predict']),
            'mode':'doubao' if direct else 'fcitx5' if group and group!='Doubao' else 'unavailable',
            'wayland':direct,'fcitx':fcitx,'group':group,
            'im':'doubao-arch' if direct else remote('-n') if group else '',
            'login':unit('is-enabled','--quiet',DIRECT,check=False).returncode==0}


def wait_for(direct,timeout=5.0):
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        group=remote('-q')
        if group and (group=='Doubao')==direct and MARK.exists()==direct:
            if active(DIRECT)==direct and fcitx_running()!=direct:return True
        time.sleep(.09)
    return False


def save_previous():
    group=remote('-q')
    if group and group!='Doubao':
        STATE.write_text(json.dumps(dict(group=group,im=remote('-n')),ensure_ascii=False))


def recover():
    unit('stop',DIRECT,check=False)
    if MARK.exists() and not active(DIRECT):MARK.unlink()
    if not fcitx_running():unit('start',fcitx_unit())
    elif remote('-q')=='Doubao':unit('restart',fcitx_unit())
    if not wait_for(False):
        raise RuntimeError('Fcitx5 未就绪，请查看用户服务日志')
    if STATE.exists():
        try:
            previous=json.loads(STATE.read_text())
            if previous.get('group') and remote('-q')!=previous['group']:remote('-g',previous['group'])
            if previous.get('im') and remote('-n')!=previous['im']:remote('-s',previous['im'])
        except (ValueError,OSError,subprocess.SubprocessError):
            pass


def use_direct():
    if active(DIRECT) and MARK.exists():
        if not fcitx_running() and wait_for(True,timeout=.8):return
        # Complete a one-time handover from older dual-daemon installations.
        recover()
    if not os.environ.get('WAYLAND_DISPLAY'):
        raise RuntimeError('直连模式需要 Wayland 会话')
    if (ROOT/'bin/check-wayland').exists():
        probe=proc([ROOT/'bin/check-wayland'],timeout=4)
        if probe.returncode:
            raise RuntimeError('桌面缺少 input-method-v2 或 virtual-keyboard-v1，已保留当前输入法')
    # Verify the actual newly installed keyboard before releasing the seat.
    probe=proc([ROOT/'bin/engine',ROOT/'mac/OimeEngine-x86_64',ROOT/'dict','nihao'],check=True,timeout=5)
    if json.loads(probe.stdout)[0][0]!='你好': raise RuntimeError('本地拼音自检未通过')
    if remote('-q') and not fcitx_running():
        raise RuntimeError('请先退出由其他程序启动的输入法，再选择豆包直连')
    save_previous()
    try:
        for service in (AUTOSTART,STANDALONE):
            if active(service):
                unit('stop',service)
        # All clients of the old input-method must be gone before binding a new one.
        for _ in range(40):
            if not remote('-q'):break
            time.sleep(.05)
        else: raise RuntimeError('原有输入法仍在使用 Wayland 席位')
        unit('start',DIRECT)
        if not wait_for(True) or not active(DIRECT):raise RuntimeError('输入法接口未能就绪')
    except BaseException:
        recover()
        raise


def switch(target):
    with open(SESSION/'doubao-arch.lock','a') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX)
        if target=='toggle':target='fcitx5' if active(DIRECT) and MARK.exists() else 'doubao'
        if target=='fcitx5':
            recover()
        elif target=='doubao':
            use_direct()
        else:raise ValueError('未知模式')
        current=status()
        if current['mode']!=target:raise RuntimeError('输入法切换未能完成')
        return current


def notify(body):
    with contextlib.suppress(OSError,subprocess.TimeoutExpired):
        proc(['/usr/bin/notify-send','--app-name=豆包输入法','--icon=doubao-arch',
              '--expire-time=2100','输入法切换',body],timeout=3)


def main():
    os.umask(0o077)
    command=sys.argv[1] if len(sys.argv)>1 else 'panel'
    if command=='status':
        print(json.dumps(status(),ensure_ascii=False))
    elif command in ('fcitx5','doubao','toggle'):
        try:
            current=switch(command)
        except Exception as e:
            if '--quiet' not in sys.argv:notify('切换未完成，请打开豆包输入法查看状态')
            print(str(e),file=sys.stderr);return 1
        if '--quiet' not in sys.argv:notify('已启用豆包' if current['wayland'] else '已恢复 Fcitx5')
        print(json.dumps(current,ensure_ascii=False))
    elif command=='transcribe' and len(sys.argv)==3:
        os.execv(sys.executable,[sys.executable,'-I',str(ROOT/'speech.py'),'--wav',sys.argv[2]])
    elif command=='predict' and len(sys.argv)==3:
        os.execv(ROOT/'bin/engine',['engine',str(ROOT/'mac/OimeEngine-x86_64'),str(ROOT/'dict'),'~'+sys.argv[2]])
    elif command=='query' and len(sys.argv)==3:
        os.execv(ROOT/'bin/lookup',['lookup',str(ROOT),sys.argv[2]])
    elif command=='panel':
        sys.path.insert(0,str(ROOT))
        from panel import run
        return run()
    elif command=='resources':
        sys.path.insert(0,str(ROOT))
        import resources
        return resources.main(sys.argv[2:])
    elif command=='login' and len(sys.argv)>=3 and sys.argv[2] in ('on','off'):
        if sys.argv[2]=='on' and (ROOT/'bin/check-wayland').exists():
            if proc([ROOT/'bin/check-wayland'],timeout=4).returncode:
                raise SystemExit('当前桌面未提供直连协议，已保留原有登录设置')
        unit('enable' if sys.argv[2]=='on' else 'disable', DIRECT)
        print(json.dumps(status(),ensure_ascii=False))
    elif command=='uninstall' and (ROOT/'rollback.py').is_file():
        os.execv(sys.executable,[sys.executable,'-I',str(ROOT/'rollback.py')])
    else:
        print('可用命令  panel | status | toggle | doubao | fcitx5 | query 拼音 | predict 词语 | transcribe 音频.wav | resources list|get|install | login on|off')
        return 64
    return 0


if __name__=='__main__':
    raise SystemExit(main())
