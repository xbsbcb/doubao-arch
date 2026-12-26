"""Use the same public, rendered theme values as Noctalia's niri and GTK templates."""
from pathlib import Path
import re

from storage import CONFIG_HOME
GTK=CONFIG_HOME/'gtk-4.0/noctalia.css'
NIRI=CONFIG_HOME/'niri/noctalia.kdl'

def mix(a,b,amount):
    return '#'+''.join(f'{round(int(a[i:i+2],16)*(1-amount)+int(b[i:i+2],16)*amount):02x}' for i in (1,3,5))

def palette():
    try:
        s=GTK.read_text()
        values=dict(re.findall(r'@define-color\s+([\w-]+)\s+(#[a-fA-F0-9]{6});',s))
        base=values['window_bg_color']
        text=values['window_fg_color']
        card=values['card_bg_color']
        primary=values['accent_bg_color']
        over=values['accent_fg_color']
        if NIRI.is_file():
            m=re.search(r'\bactive-color\s+"(#[0-9a-fA-F]{6})"',NIRI.read_text())
            if m and m.group(1).lower()!=primary.lower():return None
        return {'base':base,'fg':text,'card':card,'muted':mix(base,text,.76),
                'primary':primary,'onprimary':over,'soft':mix(card,primary,.15),
                'raised':mix(card,text,.06),'outline':mix(card,text,.20),
                'highlight':mix(card,primary,.27),'warning':values['error_bg_color']}
    except (OSError,KeyError,UnicodeError):return None

def css(base_style):
    c=palette()
    if not c:return base_style
    rules={
      'base':'141923 141b28 181e2b',
      'card':'202736 202838',
      'fg':'eff4ff f4f8ff f0f5ff d8e6fc dae3f4 ced9ef c2d2f2',
      'muted':'aeb9ce b4bfd3 93a4c2 9ba9c3',
      'primary':'4266d7 6285ee 4368d9 345fb7 87a7ff a3c7ff 92e6d4 9de1cf',
      'raised':'272f40 303a50 303c55 273249',
      'soft':'344564 193a39',
      'outline':'435272 3b4762 303b50 414d64 3c4861',
      'highlight':'3b5178 344565 313c50',
      'warning':'ffc694',
    }
    replace={'#'+code:c[name] for name,group in rules.items() for code in group.split()}
    replace['#587ae2']=mix(c['primary'],c['fg'],.1)
    result=re.sub(r'#[a-fA-F0-9]{6}',lambda m:replace.get(m.group(0),m.group(0)),base_style.decode())
    result=result.replace('color: white;',f"color: {c['onprimary']};")
    result+='\n.doubao switch:checked slider { background: '+c['onprimary']+'; }\n'
    result+='.doubao stackswitcher button:checked {color: '+c['primary']+';}\n'
    return result.encode()

def signature():
    try:return (GTK.stat().st_mtime_ns,NIRI.stat().st_mtime_ns)
    except OSError:return None
