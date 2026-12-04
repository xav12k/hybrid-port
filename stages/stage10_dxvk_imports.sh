#!/usr/bin/env bash
# Stage 10: download the ready-made DXVK build (Windows dlls) and list what our Windows layer still lacks for it.
# Output: docs/dxvk_needs.txt  (functions DXVK imports that we do not have yet, grouped by dll)
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/dxvk && cd build/dxvk
V="${DXVK_VERSION:-2.6.2}"
curl -fL -o dxvk.tar.gz "https://github.com/doitsujin/dxvk/releases/download/v$V/dxvk-$V.tar.gz"
tar xzf dxvk.tar.gz
cd ../..
D="build/dxvk/dxvk-$V/x64"
ls -la "$D"
mkdir -p docs
: > build/dxvk/all_imports.txt
for f in d3d11 dxgi d3d10core; do
  [ -f "$D/$f.dll" ] || continue
  python3 -I tools/dump_imports.py "$D/$f.dll" | sed "s#^#$f.dll <- #" >> build/dxvk/all_imports.txt
done
# Which of these functions does our layer already have? Ask it.
python3 -I - <<'PY'
import re,collections
src=open('winlayer/src/winlayer.cpp').read()+open('winlayer/src/wl_crt.cpp').read()
have=set(x.lower() for x in re.findall(r'\{"kernel32\.dll!([A-Za-z0-9_@#?]+)"', src))
have|=set(x.split(':')[0].lower() for x in re.findall(r'R\("([A-Za-z0-9_:]+)"', src))
have|={"_initterm","_endthreadex"}
need=collections.defaultdict(set); total=0
for line in open('build/dxvk/all_imports.txt'):
    user,imp=line.strip().split(' <- ')
    dll,fn=imp.split('!',1)
    total+=1
    if fn.lower() in have: continue
    need[dll.lower()].add(fn)
out=[f"DXVK imports {total} functions; the layer is missing:"]
for dll in sorted(need):
    out.append(f"\n[{dll}] {len(need[dll])} missing")
    out += ["  "+n for n in sorted(need[dll])]
open('docs/dxvk_needs.txt','w').write("\n".join(out)+"\n")
print("\n".join(out))
PY
