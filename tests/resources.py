"""Offline resource manager checks using synthetic fixtures or installed assets."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile

root = Path(os.environ.get('DBA_RUNTIME', '/usr/lib/doubao-arch')).resolve()
with tempfile.TemporaryDirectory(prefix='doubao-check-') as temp:
    home = Path(temp)
    os.environ.update(HOME=temp, XDG_DATA_HOME=str(home/'data'), XDG_CONFIG_HOME=str(home/'config'))
    sys.path.insert(0, str(root))
    import resources as manager
    import local_models
    import preferences

    def query(key):
        return json.loads(subprocess.check_output([root/'bin/lookup',root,key]))[0][0]

    assert query('nihao') == '你好'
    empty=preferences.load()
    assert local_models.active_key(empty) is None
    settings={**empty, 'keys':{**empty['keys'],'toggle':'F8'},
              'phrases':[['ceshi','测试短语']], 'font_size':15,'vocabulary':0}
    preferences.save(settings)
    assert query('ceshi')=='测试短语'
    before=preferences.CONFIG.read_bytes()
    previous=manager.fetch
    def offline(*args):
        raise RuntimeError('offline')
    manager.fetch=offline
    try:
        manager.install(['tech'])
    except RuntimeError as exc:
        assert str(exc)=='offline'
    else:
        raise AssertionError('expected disconnected source')
    assert before==preferences.CONFIG.read_bytes()
    assert not manager.installed('tech')
    manager.fetch=previous
    print('PASS fresh profile, offline pinyin, phrases, failed download keeps preferences')
