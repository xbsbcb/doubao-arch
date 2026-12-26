"""Compile selected, verified dictionaries into a read-only Pinyin index."""
from __future__ import annotations
from array import array
from collections import Counter
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import sqlite3
import struct
import sys
import tempfile
from storage import DICTS, ROOT

sys.path.insert(0, str(ROOT/'lexicon-python'))
GROUPS={'common':1,'tech':2,'subject':4,'life':8}
pattern=re.compile(r"[a-z]{3,64}")
han=re.compile(r'[\u3400-\u9fff]{2,22}')
def sha(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def records(name,path,group,check):
    if name.startswith('thu-'):
        from pypinyin import lazy_pinyin
    with path.open(encoding='utf-8-sig') as f:
        for i,row in enumerate(f):
            if not i%2048:check()
            if not row.strip() or row.startswith(('#','---','...',' ')):continue
            parts=row.strip().split('\t')
            if len(parts)<2:continue
            word=parts[0].strip()
            extra=False
            if name=='desktop':
                code,word=word.lower(),parts[1].strip()
                weight=180 if re.search(r'[A-Za-z]',word) else 157
                extra=True
            elif name.startswith('thu-'):
                if not han.fullmatch(word) or not parts[1].strip().isdigit():continue
                code=''.join(lazy_pinyin(word)).lower()
                weight=75+min(53,int(math.log2(1+int(parts[1]))*2.7))
            elif name=='ice-mixed.txt':
                code=parts[1].strip().lower()
                weight=98
                extra=True
            else:
                if not han.fullmatch(word):continue
                syllables=parts[1].strip().lower().split()
                if len(syllables)!=len(word): continue
                code=''.join(syllables)
                freq=parts[2].split('#')[0].strip() if len(parts)>2 else ''
                freq=int(freq) if freq.isdigit() else 0
                if len(word)==2 and not freq and group!='common':continue
                if name.endswith('/composite.dict.yaml') and not freq and len(word)<4:continue
                weight={'base':62,'ext':47,'composite':42,'computer':90,'exthot':68,'idiom':63,
                        'inputmethod':86,'shulihua':62,'industry_product':52}.get(path.name.split('.')[0],38)
                weight+=min(72,int(math.log2(1+freq)*4))
            if not pattern.fullmatch(code) or not (2<=len(word)<=48):continue
            if len(word.encode())>200 or not word.isprintable() or (not extra and len(code)<4):continue
            if code.startswith('www') and name!='desktop':continue
            yield code,word,weight,GROUPS[group]
def compile_db(db, selected, source, destination, progress, check):
    db.executescript("""
        PRAGMA temp_store=FILE;
        PRAGMA journal_mode=OFF;
        PRAGMA synchronous=OFF;
        PRAGMA cache_size=-100000;
        CREATE TABLE entry(code TEXT, word TEXT, score INTEGER, mask INTEGER,
                           PRIMARY KEY(code,word)) WITHOUT ROWID;
    """)
    merge = """INSERT INTO entry VALUES(?,?,?,?) ON CONFLICT(code,word)
               DO UPDATE SET score=max(score,excluded.score), mask=mask|excluded.mask"""
    for i,(name,item) in enumerate(selected.items()):
        check()
        path=source/name
        if item['group']=='license':
            shutil.copyfile(path,destination/(name+'.txt'))
            continue
        progress('建立索引 · '+path.name, i/len(selected))
        db.executemany(merge,records(name,path,item['group'],check))
    if any(v['group']=='tech' for v in selected.values()):
        db.executemany(merge,records('desktop',DICTS/'desktop.tsv','tech',check))
    db.commit()

def write_table(db, dest, check):
    assert sys.byteorder=='little'
    outfile=dest/'pinyin.dba'
    offsets=array('I')
    counts=Counter()
    count=0
    with tempfile.TemporaryFile(dir=dest) as output:
        previous=None; k=0
        for code,word,score,mask in db.execute('SELECT code,word,score,mask FROM entry ORDER BY code,score DESC,word'):
            if not count%4096:check()
            if previous!=code:
                previous=code;offsets.append(output.tell());output.write(code.encode('ascii')+b'\0');k=0
            if k>=28:continue
            data=word.encode()
            output.write(bytes((mask,score,len(data)))+data)
            k+=1;count+=1
            for group,bit in GROUPS.items():
                if mask&bit: counts[group]+=1
        offsets.append(output.tell())
        output.seek(0)
        with outfile.with_suffix('.new').open('wb') as target:
            target.write(struct.pack('<8sII',b'DBALEX1\0',len(offsets)-1,count))
            offsets.tofile(target)
            shutil.copyfileobj(output,target)
        os.replace(outfile.with_suffix('.new'),outfile)
    meta={'entries':count,'codes':len(offsets)-1,'groups':dict(counts),'sha256':sha(outfile),
          'bytes':outfile.stat().st_size,'keys':'full pinyin, unique per (code,word)'}
    (dest/'counts.json').write_text(json.dumps(meta,indent=2,ensure_ascii=False)+'\n')
    return meta


def compile_index(selected, source, destination, progress, check):
    with tempfile.TemporaryDirectory(prefix='index-', dir=destination) as work:
        db=sqlite3.connect(Path(work)/'words.db')
        try:
            compile_db(db, selected, source, destination, progress, check)
            progress('合并同音词并去重', 0.93)
            counts=write_table(db, destination, check)
        finally:
            db.close()
    (destination/'sources.json').write_text(json.dumps(selected,indent=2)+'\n')
    return counts
