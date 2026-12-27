"""Non-secret preferences shared between native and compatibility frontends."""
from __future__ import annotations
import copy
from datetime import datetime
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from storage import CONFIG_HOME
BASE=CONFIG_HOME/'doubao-arch'
CONFIG=BASE/'settings.json'
KEYFILE=BASE/'seed-api-key'
NIRI=CONFIG_HOME/'niri'
CUSTOM=NIRI/'__custom__.kdl'
BIND_START='// BEGIN doubao-arch · user-session switch'
BIND_END='// END doubao-arch · user-session switch'
DEFAULTS={
    'keys':{'hold':'Alt_R','toggle':'Control+Alt+v','language':'Control+space','cancel':'Escape',
            'previous':'minus','next':'equal','fallback':'Super+Control+space'},
    'shift':'both','hold_ms':230,'predict':False,'context':True,'predict_ms':3500,
    'fixed_chat_panel':False,
    'font_family':'Source Han Sans CN','font_size':17,'context_entities':True,'voice_context':True,
    'offline_model':'general','voice_display':'inline','fallback_model':'general','verified_models':{},
    'vocabulary':15,'chinese_punct':True,'phrases':[],'voice':'local','cloud_consent':False,'resource':'volc.seedasr.sauc.duration',
}
LABELS={'hold':'按住说话','toggle':'点按录音','language':'中英文切换','cancel':'取消输入',
        'previous':'上一页','next':'下一页','fallback':'豆包与 Fcitx5 切换'}
KEY_NAMES={'Alt_R':'右 Alt','Alt_L':'左 Alt','Control_R':'右 Ctrl','Control_L':'左 Ctrl',
           'Shift_R':'右 Shift','Shift_L':'左 Shift','Control':'Ctrl','Super':'Super',
           'space':'空格','Escape':'Esc','minus':'−','equal':'=','comma':'，','period':'。',
           'Return':'回车','BackSpace':'退格','Page_Up':'Page Up','Page_Down':'Page Down',
           'off':'已关闭','grave':'`','slash':'/','semicolon':';','apostrophe':"'"}
SINGLE=('Alt_L','Alt_R','Control_L','Control_R','Shift_L','Shift_R','ISO_Level3_Shift')
def pretty(value):
    return ' + '.join(KEY_NAMES.get(k,k.upper() if len(k)==1 else k) for k in value.split('+'))

def load():
    content=copy.deepcopy(DEFAULTS)
    try:
        data=json.loads(CONFIG.read_text())
        if isinstance(data,dict):
            for key in content:
                if key=='keys':
                    if isinstance(data.get('keys'),dict):content['keys'].update(data['keys'])
                elif key in data:content[key]=data[key]
    except (OSError,ValueError):pass
    return content

def atomic(file,data,mode=0o600):
    file.parent.mkdir(mode=0o700,parents=True,exist_ok=True)
    fd,tmp=tempfile.mkstemp(prefix='.doubao-',dir=file.parent)
    try:
        with os.fdopen(fd,'wb') as f:
            f.write(data);f.flush();os.fsync(f.fileno())
        os.chmod(tmp,mode)
        os.replace(tmp,file)
    finally:
        if os.path.exists(tmp):os.unlink(tmp)

def parse_phrases(text):
    result=[]
    seen=set()
    for num,line in enumerate(text.splitlines(),1):
        line=line.strip()
        if not line or line.startswith('#'):continue
        pair=line.split(None,1)
        if len(pair)!=2:
            raise ValueError(f'第 {num} 行需要拼音和词语，中间用空格分隔')
        pinyin,word=pair[0].lower(),pair[1].strip()
        if not re.fullmatch("[a-z]+(?:'[a-z]+)*",pinyin) or len(pinyin)>64 or not word or len(word.encode())>240:
            raise ValueError(f'第 {num} 行的拼音或词语格式不正确')
        if (pinyin,word) not in seen:
            result.append([pinyin,word]);seen.add((pinyin,word))
    if len(result)>5000:raise ValueError('个人词典最多支持 5000 条短语')
    return result

def kdl_key(value):
    table={'Control':'Ctrl','Super':'Mod','space':'Space','Escape':'Escape'}
    return '+'.join(table.get(k,k.upper() if len(k)==1 else k) for k in value.split('+'))

def validate(prefs):
    used={}
    for field,title in LABELS.items():
        k=prefs['keys'].get(field,'')
        if k=='off':
            if field in ('language','fallback','cancel'):raise ValueError(f'「{title}」不可关闭')
            continue
        if not re.fullmatch(r'(?:(?:Control|Alt|Super|Shift)\+)*[0-9A-Za-z_]+',k):
            raise ValueError(f'请重新设置「{title}」')
        code=k.split('+')[-1]
        if code in SINGLE and field!='hold':raise ValueError('单个修饰键仅可用于按住说话，请为其他操作选择组合键')
        if field=='hold' and code.startswith('Shift_') and prefs['shift'] in ('both','left' if code=='Shift_L' else 'right'):
            raise ValueError('此 Shift 已用于切换中英文，请先调整「轻按 Shift」')
        if field=='fallback' and '+' not in k and not re.fullmatch(r'F(?:[1-9]|1[0-9]|2[0-4])',k):
            raise ValueError('桌面切换键请选择组合键或功能键')
        if '+' not in k and len(k)==1 and k.isalnum():raise ValueError('单个字母或数字会影响打字，请改用组合键')
        if k in used:raise ValueError(f'「{title}」与「{used[k]}」重复')
        if k=='Escape' and field!='cancel':raise ValueError('Esc 保留给取消操作')
        used[k]=title

def binding_text(value):
    return (BIND_START+'\nbinds {\n    '+kdl_key(value)
            +' repeat=false hotkey-overlay-title="切换豆包与 Fcitx5" { spawn "doubao-arch" "toggle"; }\n}\n'+BIND_END)

def change_global(value,old):
    # Distribution installs export an opt-in binding. Never assume a user's
    # niri config includes a particular file, or rewrite another compositor.
    if not CUSTOM.is_file() or BIND_START not in CUSTOM.read_text():
        atomic(BASE/'shortcut.kdl', (binding_text(value)+'\n').encode())
        return
    raw=CUSTOM.read_text()
    prior=binding_text(old)
    legacy=prior.replace('"doubao-arch"', '"'+str(Path.home()/'.local/bin/doubao-arch')+'"')
    if raw.count(legacy)==1:prior=legacy
    if raw.count(prior)!=1:raise ValueError('niri 快捷键区块已由其他程序改动，请检查 __custom__.kdl')
    next_text=raw.replace(prior,binding_text(value),1)
    backup=Path.home()/'Backups'/('doubao-arch-keys-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
    backup.mkdir(mode=0o700,parents=True)
    atomic(backup/'__custom__.kdl',raw.encode())
    mode=CUSTOM.stat().st_mode&0o777
    # Validate in a sibling tree, then change exactly the block we own.
    with tempfile.TemporaryDirectory(prefix='doubao-config-') as name:
        import shutil
        clone=Path(name)/'niri'
        shutil.copytree(NIRI,clone,symlinks=True)
        atomic(clone/'__custom__.kdl',next_text.encode(),mode)
        result=subprocess.run(['/usr/bin/niri','validate','-c',clone/'config.kdl'],capture_output=True,timeout=5)
        if result.returncode:raise ValueError('niri 已占用或不支持该组合键，请换一个')
    if CUSTOM.read_text()!=raw:raise ValueError('niri 配置刚刚发生了变化，请重试')
    atomic(CUSTOM,next_text.encode(),mode)
    try:subprocess.run(['/usr/bin/niri','msg','action','load-config-file'],capture_output=True,timeout=4,check=True)
    except (OSError,subprocess.SubprocessError):
        atomic(CUSTOM,raw.encode(),mode)
        raise ValueError('niri 未能加载快捷键，已恢复原设置')

def save(prefs,key=''):
    validate(prefs)
    from local_models import verified, BUILTINS
    if prefs.get('voice_display','inline') not in ('inline','preview','segments','final'):
        raise ValueError('请选择听写上屏方式')
    if prefs.get('fallback_model','general') not in BUILTINS:
        raise ValueError('请选择内置后备模型')
    if prefs.get('offline_model') not in BUILTINS and not verified(prefs.get('offline_model'),prefs.get('verified_models',{})):
        raise ValueError('请先在语音输入页验证这个模型')
    family=prefs.get('font_family','')
    if not isinstance(family,str) or not family or len(family.encode())>140 or any(c in family for c in ('\n','\r','"','\x00','\\')):
        raise ValueError('请选择一个本机字体')
    if not 12<=int(prefs.get('font_size',17))<=34:raise ValueError('字号范围为 12–34 像素')
    if prefs.get('voice')=='seed' and prefs.get('cloud_consent') is not True:
        raise ValueError('请确认是否允许在线传输语音')
    if prefs.get('voice')!='seed':prefs['cloud_consent']=False
    old=load()
    if prefs.get('voice')=='seed' and not (key.strip() or KEYFILE.is_file()):
        raise ValueError('在线识别需要豆包语音 API Key，请填写后再保存')
    BASE.mkdir(mode=0o700,parents=True,exist_ok=True)
    if key.strip() and (not key.strip().isascii() or any(c.isspace() for c in key.strip())):
        raise ValueError('API Key 格式不正确，请检查是否包含空格')
    data=(json.dumps(prefs,ensure_ascii=False,indent=2)+'\n').encode()
    if len(data)>1000000:raise ValueError('词典文件过大，请减少条目')
    if old['keys']['fallback']!=prefs['keys']['fallback']:
        change_global(prefs['keys']['fallback'],old['keys']['fallback'])
    elif not (BASE/'shortcut.kdl').exists() and 'niri' in os.environ.get('XDG_CURRENT_DESKTOP','').lower():
        atomic(BASE/'shortcut.kdl',(binding_text(prefs['keys']['fallback'])+'\n').encode())
    if CONFIG.exists():atomic(BASE/'settings.previous.json',CONFIG.read_bytes())
    if key.strip():atomic(KEYFILE,key.strip().encode())
    atomic(CONFIG,data)
