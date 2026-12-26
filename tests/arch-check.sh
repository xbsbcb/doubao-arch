#!/usr/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
bundle="$PWD/build/raw/DoubaoIme.app/Contents/Frameworks/OimeEngine.framework/Versions/A/Resources/OimeEngineResources.bundle"
build/bin/engine "$PWD/build/mac/OimeEngine-x86_64" "$bundle" nihao | /usr/bin/python3 -I -c \
    'import json,sys; assert json.load(sys.stdin)[0][0]=="你好"'
/usr/bin/python3 -I - <<'PY'
import ast,json
from pathlib import Path
for name in Path('app').glob('*.py'):
    ast.parse(name.read_text(),filename=str(name))
models=json.loads(Path('packaging/models.json').read_text())
sources=json.loads(Path('dictionaries/sources.json').read_text())
for item in models+list(sources.values()):
    assert item['bytes'] > 0 and len(bytes.fromhex(item['sha256']))==32
    assert all(url.startswith('https://') for url in item.get('urls') or [item['url']])
assert len({item['variant'] for item in models})==5
print('PASS basic pinyin, Python syntax, model and dictionary manifests')
PY
