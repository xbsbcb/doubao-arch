"""Generate version-specific import and relocation tables from the verified Intel slice."""
import hashlib, json, subprocess, struct, sys
from pathlib import Path
path=Path(sys.argv[1])
raw=path.read_bytes()
expected="b05c786ded5f8d81307d17141f622401ff76cad793ed4befad0d5fd16610f3e8"
voice='DoubaoIme' in path.name
base=2**32 if voice else 0
if voice: expected='ad9e22a6c5e2b4fccaa4ec7d654281997354809b49ce117e26b3654cdbd61c91'
if hashlib.sha256(raw).hexdigest()!=expected: raise SystemExit('Unsupported OimeEngine build')
def rows(what):
    text=subprocess.check_output(['llvm-objdump','--macho','--'+what,path],text=True)
    return [s.split() for s in text.splitlines()[4:] if s.strip()]
rebases=[int(r[2],16) for r in rows('rebase')]
imports=[(int(r[2],16),int(r[4]),r[5],r[6]) for r in rows('bind')]
imports += [(int(r[2],16),0,r[3],r[4]) for r in rows('lazy-bind')]
covered=set(rebases)|{e[0] for e in imports}
assert (len(rebases),len(imports))==((85428,12431) if voice else (16147,2599))
assert all(int(r[2],16) in covered for r in rows('weak-bind'))
high=0x19bf000 if voice else 0x899000
low=0x188d000 if voice else 0x866000
assert all(low<=off-base<high for off in covered)
rebases=[k-base for k in rebases]
imports=[(slot-base,add,lib,sym) for slot,add,lib,sym in imports]
print('// Derived at build time by tools/layout.py from an unmodified release.')
print('constexpr const char *imageSha = "'+expected+'";')
print('constexpr uint32_t relocs[] = {')
for i in range(0,len(rebases),12):
    print(','.join(map(hex,rebases[i:i+12]))+',')
print('};\nconstexpr Import imports[] = {')
for slot,addend,library,name in imports:
    print('{%s,%s,%s,%s},'%(hex(slot),addend,json.dumps(library),json.dumps(name)))
print('};')
